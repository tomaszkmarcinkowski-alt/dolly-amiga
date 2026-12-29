#include "dolly_disk_vet.h"
#include "dolly_amiga_partition_scan.h"
#include "dolly_partition_readout.h"
#include "dolly_amiga_physical_catalog.h"
#include "dolly_amiga_destructive.h"
#include "dolly_amiga_source.h"
#include "dolly_amiga_write.h"
#include "dolly_amiga_retry_settings.h"
#include "dolly_amiga_read_request.h"
#include "dolly_checksum.h"
#include "dolly_rdb_rebuild.h"
#include "dolly_amiga_transfer.h"
#include "dolly_surface_log.h"
#include <exec/devices.h>
#include <stdlib.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <devices/trackdisk.h>
#include <dos/dosextens.h>
#include <devices/scsidisk.h>
#include <proto/exec.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define BLK 512u
#define RDB_END 0xfffffffful

static ULONG be32(const UBYTE *p) {
    return ((ULONG)p[0]<<24)|((ULONG)p[1]<<16)|
           ((ULONG)p[2]<<8)|(ULONG)p[3];
}
static ULONG le32(const UBYTE *p) {
    return (ULONG)p[0]|((ULONG)p[1]<<8)|
           ((ULONG)p[2]<<16)|((ULONG)p[3]<<24);
}
static int mul_checked(uint64_t a,uint64_t b,uint64_t *out) {
    if(b && a>UINT64_MAX/b)return 0;
    *out=a*b;
    return 1;
}
static int add_checked(uint64_t a,uint64_t b,uint64_t *out) {
    if(a>UINT64_MAX-b)return 0;
    *out=a+b;
    return 1;
}
typedef struct Reader {
    struct IOExtTD *io;
    UBYTE *buffer;
    uint64_t total_bytes;
    ULONG base_lba;
    int unreadable;
    const UBYTE *snapshot;
    ULONG snapshot_bytes;
} Reader;
static int load_sector(Reader *r,ULONG relative_lba) {
    uint64_t lba=(uint64_t)r->base_lba+(uint64_t)relative_lba;
    uint64_t pos=lba*BLK;
    struct IOStdReq *io;
    if(r->snapshot) {
        if(pos>r->snapshot_bytes || BLK>r->snapshot_bytes-pos)return 0;
        memcpy(r->buffer,r->snapshot+(size_t)pos,BLK);
        return 1;
    }
    io=&r->io->iotd_Req;
    if(pos>r->total_bytes || BLK>r->total_bytes-pos ||
       pos>0xfffffffful)return 0;
    if(dolly_amiga_read_request(io,CMD_READ,pos,r->buffer,BLK,
        dolly_amiga_retry_limit(),NULL)!=DOLLY_BLOCK_OK) {
        r->unreadable=1;
        return 0;
    }
    return 1;
}
static int checksum(const UBYTE *buf,ULONG minimum) {
    ULONG words=be32(buf+4),sum=0,i;
    if(words<minimum || words>BLK/4u)return 0;
    for(i=0;i<words;++i)sum+=be32(buf+4u*i);
    return sum==0;
}
static void safe_label(char *dest,const UBYTE *src,unsigned len) {
    unsigned i;
    if(len>31u)len=31u;
    for(i=0;i<len;++i) {
        UBYTE ch=src[i];
        dest[i]=(ch>=33u && ch<=126u)?(char)ch:'_';
    }
    dest[len]='\0';
}
static void dos_name(char *dest,ULONG dos) {
    unsigned i;
    for(i=0;i<3u;++i) {
        UBYTE ch=(UBYTE)(dos>>(24u-8u*i));
        dest[i]=(ch>=33u && ch<=126u)?(char)ch:'?';
    }
    dest[3]=(char)((dos&0xfful)<10u?'0'+(dos&0xfful):'?');
    dest[4]='\0';
}
static int scan_rdb(Reader *r,DollyNativePartitionMap *out,
                    ULONG base_lba,ULONG scan_limit) {
    ULONG block,head=RDB_END,header_block=RDB_END;
    ULONG seen[DOLLY_PART_MAX];
    ULONG reserved_lo=0,reserved_hi=0;
    int backup_range_ok=0,reserved_range_ok=0;
    unsigned used=0,i,j;
    r->base_lba=base_lba;
    for(block=0;block<scan_limit;++block) {
        if(!load_sector(r,block)) {
            strcpy(out->status,"RDB read failed");
            return -1;
        }
        if(memcmp(r->buffer,"RDSK",4)!=0)continue;
        if(!checksum(r->buffer,19u) || be32(r->buffer+16)!=BLK) {
            strcpy(out->status,"Invalid RDB header or checksum");
            return -1;
        }
        head=be32(r->buffer+28);
        header_block=block;
        if(base_lba==0 && be32(r->buffer+4)>=39u) {
            ULONG offset;
            reserved_lo=be32(r->buffer+128);
            reserved_hi=be32(r->buffer+132);
            reserved_range_ok=reserved_lo<=block && block<=reserved_hi &&
                reserved_hi<=0xfffffffful/BLK &&
                ((uint64_t)reserved_hi+1u)*BLK<=r->total_bytes;
            backup_range_ok=reserved_range_ok && be32(r->buffer+152)<=reserved_hi;
            for(offset=24u;offset<=36u;offset+=4u) {
                ULONG link=be32(r->buffer+offset);
                if(link!=RDB_END && (link<reserved_lo || link>reserved_hi))
                    backup_range_ok=0;
            }
        }
        break;
    }
    if(header_block==RDB_END)return 0;
    while(head!=RDB_END) {
        ULONG next,envwords,blockwords,heads,spt,low,high,dos;
        uint64_t cyl_bytes,begin,length,end;
        DollyNativePartition *p;
        char type[5],label_copy[40];
        if(used>=DOLLY_PART_MAX) {
            strcpy(out->status,"Too many RDB partitions");
            return -1;
        }
        for(j=0;j<used;++j)if(seen[j]==head) {
            strcpy(out->status,"Cycle in RDB PART chain");
            return -1;
        }
        seen[used++]=head;
        if(head<reserved_lo || head>reserved_hi)backup_range_ok=0;
        if(!load_sector(r,head) || memcmp(r->buffer,"PART",4)!=0) {
            strcpy(out->status,"Invalid RDB PART block");
            return -1;
        }
        envwords=be32(r->buffer+128);
        if(envwords<11u || envwords>95u ||
           !checksum(r->buffer,33u+envwords)) {
            strcpy(out->status,"Invalid RDB PART checksum");
            return -1;
        }
        next=be32(r->buffer+16);
        blockwords=be32(r->buffer+132);
        heads=be32(r->buffer+140);
        spt=be32(r->buffer+148);
        low=be32(r->buffer+164);
        high=be32(r->buffer+168);
        dos=envwords>=16u?be32(r->buffer+192):0ul;
        if(!heads || !spt || blockwords<BLK/4u ||
           blockwords%(BLK/4u)!=0 || blockwords>8192ul || high<low) {
            strcpy(out->status,"Invalid RDB geometry");
            return -1;
        }
        if(!mul_checked(heads,spt,&cyl_bytes) ||
           !mul_checked(cyl_bytes,blockwords,&cyl_bytes) ||
           !mul_checked(cyl_bytes,4u,&cyl_bytes) ||
           !mul_checked(low,cyl_bytes,&begin) ||
           !add_checked((uint64_t)base_lba*BLK,begin,&begin) ||
           !mul_checked((uint64_t)high-(uint64_t)low+1u,
                        cyl_bytes,&length) || !add_checked(begin,length,&end)) {
            strcpy(out->status,"RDB partition geometry overflows byte range");
            return -1;
        }
        p=&out->parts[out->count++];
        memset(p,0,sizeof(*p));
        if(end>r->total_bytes) {
            p->outside_media=1;
            backup_range_ok=0;
        }
        if(p->outside_media && !out->rdb_capacity_mismatch) {
            char last_lba[21],media_lbas[21];
            dolly_surface_log_decimal(last_lba,end/BLK-1u);
            dolly_surface_log_decimal(media_lbas,r->total_bytes/BLK);
            snprintf(out->status,sizeof(out->status),
                     "RDB #%u outside media: end LBA %s, disk %s sectors",
                     used,last_lba,media_lbas);
            out->rdb_capacity_mismatch=1;
        }
        safe_label(p->label,r->buffer+37,r->buffer[36]);
        if(!p->label[0])sprintf(p->label,"RDB %lu",(unsigned long)out->count);
        p->is_rdb=1;
        p->rdb_overlaps_reserved=(unsigned char)(reserved_range_ok &&
            begin<((uint64_t)reserved_hi+1u)*BLK && end>(uint64_t)reserved_lo*BLK);
        p->rdb_bootable=(unsigned char)((be32(r->buffer+20)&1u)!=0);
        p->rdb_automount=(unsigned char)((be32(r->buffer+20)&2u)==0);
        p->start_bytes=begin;p->length_bytes=length;
        p->descriptor_block=head;
        p->low_cyl=low;p->high_cyl=high;
        p->rdb_heads=heads;
        p->rdb_blocks_per_track=spt;
        p->rdb_sector_origin=be32(r->buffer+136);
        p->fs_block_bytes=blockwords*4u;
        p->sectors_per_block=be32(r->buffer+144);
        p->reserved_blocks=be32(r->buffer+152);
        p->preallocated_blocks=be32(r->buffer+156);
        p->dos_type=dos;
        /* de_TableSize is the last available DosEnvec index.
         * Never show absent optional fields as literal zeroes. */
        p->dos_type_present=(unsigned char)(envwords>=16u);
        p->boot_priority_present=(unsigned char)(envwords>=15u);
        p->max_transfer_present=(unsigned char)(envwords>=13u);
        p->dma_mask_present=(unsigned char)(envwords>=14u);
        if(p->boot_priority_present)
            p->boot_priority=(int32_t)be32(r->buffer+188);
        if(p->max_transfer_present)
            p->max_transfer=be32(r->buffer+180);
        if(p->dma_mask_present)
            p->dma_mask=be32(r->buffer+184);
        if(envwords>=12u) {
            p->io_hints.present|=DOLLY_IO_BUF_MEM;
            p->io_hints.buffer_memory=be32(r->buffer+176);
        }
        if(p->max_transfer_present) {
            p->io_hints.present|=DOLLY_IO_MAX_TRANSFER;
            p->io_hints.max_transfer=p->max_transfer;
        }
        if(p->dma_mask_present) {
            p->io_hints.present|=DOLLY_IO_MASK;
            p->io_hints.mask=p->dma_mask;
        }
        dos_name(type,dos);
        strcpy(label_copy,p->label);
        char amount[DOLLY_PARTITION_CAPACITY_BYTES];
        dolly_partition_capacity(amount,length);
        /* DosType is RDB filesystem metadata, not a filesystem
         * signature verified from partition contents.
         */
        snprintf(p->summary,sizeof(p->summary),
                "%s | %s | %s%s | Cyl%lu-%lu Blk%lu SPB%lu",
                label_copy,amount,p->dos_type_present?type:"DosType n/a",
                dos==0x444f5301ul?"(FFS)":
                dos==0x444f5300ul?"(OFS)":"",
                (unsigned long)low,(unsigned long)high,
                (unsigned long)p->fs_block_bytes,
                (unsigned long)p->sectors_per_block);
        head=next;
    }
    /* Do not accept a partition covering RDB metadata blocks. */
    for(i=0;i<out->count;++i) {
        DollyNativePartition *part=&out->parts[i];
        uint64_t metadata=((uint64_t)base_lba+
                           (uint64_t)header_block)*BLK;
        if(part->start_bytes<((uint64_t)reserved_hi+1u)*BLK)
            backup_range_ok=0;
        if(metadata>=part->start_bytes &&
           metadata-part->start_bytes<part->length_bytes) {
            strcpy(out->status,"Partition overlaps RDB header");
            return -1;
        }
        for(j=0;j<used;++j) {
            metadata=((uint64_t)base_lba+(uint64_t)seen[j])*BLK;
            if(metadata>=part->start_bytes &&
               metadata-part->start_bytes<part->length_bytes) {
                strcpy(out->status,"Partition overlaps RDB PART");
                return -1;
            }
        }
    }
    /* Fail closed if RDB partitions overlap one another. */
    for(i=0;i<out->count;++i)
        for(j=i+1u;j<out->count;++j) {
            DollyNativePartition *a=&out->parts[i],*b=&out->parts[j];
            if(a->start_bytes<b->start_bytes+b->length_bytes &&
               b->start_bytes<a->start_bytes+a->length_bytes) {
                strcpy(out->status,"Overlapping RDB partitions");
                return -1;
            }
        }
    if(!out->rdb_capacity_mismatch)strcpy(out->status,"RDB");
    out->format=DOLLY_NATIVE_PARTITION_RDB;
    out->rdb_header_block=header_block;
    if(backup_range_ok)out->rdb_backup_blocks=reserved_hi+1u;
    return 1;
}
static int scan_mbr(Reader *r,DollyNativePartitionMap *out,int inventory) {
    unsigned i,j;
    int primary_only=1;
    r->base_lba=0;
    if(!load_sector(r,0)) {
        strcpy(out->status,"MBR read failed");return 0;
    }
    if(r->buffer[510]!=0x55u || r->buffer[511]!=0xaau) {
        if(!load_sector(r,1))strcpy(out->status,"GPT header check failed");
        else if(!memcmp(r->buffer,"EFI PART",8))strcpy(out->status,"GPT unsupported");
        else {
            strcpy(out->status,"No recognized RDB/MBR");
            out->no_partition_table=1;
        }
        return 0;
    }
    for(i=0;i<4u;++i) {
        const UBYTE *p=r->buffer+446+16u*i;
        int container=p[4]==0x05u || p[4]==0x0fu ||
                      p[4]==0x85u || p[4]==0x76u;
        ULONG first=le32(p+8),count=le32(p+12);
        uint64_t begin=(uint64_t)first*BLK;
        uint64_t length=(uint64_t)count*BLK;
        DollyNativePartition *part;
        char label_copy[40];
        if(!p[4] && !first && !count)continue;
        if(p[4]==0xeeu) {
            strcpy(out->status,"Protective MBR / GPT unsupported");
            return 0;
        }
        if(container && !inventory) {
            strcpy(out->status,"Extended or nested RDB MBR unsupported here");
            return 0;
        }
        if(!p[4] || !first || !count || (p[0]!=0 && p[0]!=0x80) ||
           begin>r->total_bytes ||
           length>r->total_bytes-begin) {
            strcpy(out->status,"Invalid MBR partition entry");
            return 0;
        }
        part=&out->parts[out->count++];
        memset(part,0,sizeof(*part));
        sprintf(part->label,"MBR %lu",(unsigned long)(i+1u));
        strcpy(label_copy,part->label);
        part->mbr_type=p[4];
        part->mbr_slot=(UBYTE)(i+1u);
        part->mbr_active=(UBYTE)(p[0]==0x80u);
        part->mbr_container=(UBYTE)container;
        if(container)primary_only=0;
        part->start_bytes=begin;part->length_bytes=length;
        char amount[DOLLY_PARTITION_CAPACITY_BYTES];
        dolly_partition_capacity(amount,length);
        snprintf(part->summary,sizeof(part->summary),"%s | %s | Type %02lx | LBA %lu+%lu",
                 label_copy,amount,(unsigned long)p[4],(unsigned long)first,
                 (unsigned long)count);
    }
    for(i=0;i<out->count;++i)
        for(j=i+1u;j<out->count;++j) {
            DollyNativePartition *a=&out->parts[i],*b=&out->parts[j];
            if(a->start_bytes<b->start_bytes+b->length_bytes &&
               b->start_bytes<a->start_bytes+a->length_bytes) {
                strcpy(out->status,"Overlapping MBR partitions");
                return 0;
            }
        }
    strcpy(out->status,out->count?"MBR":"Empty MBR");
    if(out->count) {
        out->format=DOLLY_NATIVE_PARTITION_MBR;
        out->mbr_backup_available=(unsigned char)primary_only;
    }
    return out->count>0;
}
static int has_mbr_entries(const UBYTE *sector) {
    return sector[510]==0x55u && sector[511]==0xaau &&
           (sector[450]!=0 || sector[466]!=0 ||
            sector[482]!=0 || sector[498]!=0);
}

typedef struct BackupExport {
    BPTR file;
    ULONG blocks,exported;
} BackupExport;

static int scan_device(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionMap *out,
          DollyNativePartitionFormat expected,BackupExport *backup,int inventory) {
    struct MsgPort *port=NULL;
    struct IOExtTD *io=NULL;
    Reader r;
    LONG rc;
    int opened=0,ok=0,rs;
    if(!out)return 0;
    memset(out,0,sizeof(*out));
    strcpy(out->status,"Not scanned");
    if(!driver || !dolly_media_supports_512(geometry) || geometry->block_count<16u ||
       strcmp(driver,"trackdisk.device")==0) {
        strcpy(out->status,"Partition scan requires 512 B sectors");
        return 0;
    }
    memset(&r,0,sizeof(r));
    r.total_bytes=geometry->block_count*(uint64_t)geometry->block_bytes;
    port=CreateMsgPort();
    if(!port)goto finish;
    io=(struct IOExtTD *)CreateIORequest(port,sizeof(*io));
    if(!io)goto finish;
    rc=OpenDevice((STRPTR)driver,unit,(struct IORequest *)io,0);
    if(rc)goto finish;
    opened=1;
    r.io=io;
    r.buffer=(UBYTE *)AllocMem(BLK,MEMF_CHIP|MEMF_CLEAR);
    if(!r.buffer)goto finish;
    rs=scan_rdb(&r,out,0ul,16ul);
    if(rs==1) {
        /* Reject ambiguous hybrid RDB and MBR media until a full
         * collision audit can account for both partition schemes.
         */
        if(!load_sector(&r,0ul)) {
            strcpy(out->status,"Cannot verify RDB/MBR coexistence");
        } else if(has_mbr_entries(r.buffer)) {
            strcpy(out->status,"Hybrid RDB/MBR unsupported");
        } else ok=1;
    } else if(rs==0)ok=scan_mbr(&r,out,inventory);
    if(ok && backup) {
        ULONG blocks=expected==DOLLY_NATIVE_PARTITION_MBR?1u:out->rdb_backup_blocks;
        ok=out->format==expected && blocks && blocks==backup->blocks;
        for(ULONG block=0;ok && block<blocks;++block) {
            /* For MBR the parser leaves validated LBA 0 in the buffer. */
            ok=(expected==DOLLY_NATIVE_PARTITION_MBR || load_sector(&r,block)) &&
                Write(backup->file,r.buffer,BLK)==BLK;
            if(ok)++backup->exported;
        }
    }
finish:
    if(opened)CloseDevice((struct IORequest *)io);
    if(r.buffer)FreeMem(r.buffer,BLK);
    if(io)DeleteIORequest((struct IORequest *)io);
    if(port)DeleteMsgPort(port);
    if(!ok) {
        out->count=0;
        out->format=DOLLY_NATIVE_PARTITION_NONE;
        out->rdb_backup_blocks=0;
        out->rdb_capacity_mismatch=0;
        out->mbr_backup_available=0;
    }
    if(!opened)strcpy(out->status,"Device open failed");
    return ok;
}
int dolly_amiga_partition_scan(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionMap *out) {
    return scan_device(driver,unit,geometry,out,DOLLY_NATIVE_PARTITION_NONE,0,0);
}
int dolly_amiga_inventory_scan(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionMap *out) {
    return scan_device(driver,unit,geometry,out,DOLLY_NATIVE_PARTITION_NONE,0,1);
}
int dolly_amiga_partition_backup(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionFormat format,
          ULONG blocks,BPTR file,ULONG *exported) {
    DollyNativePartitionMap *map;
    BackupExport backup={file,blocks,0};
    int ok;
    *exported=0;
    if(!file || (format!=DOLLY_NATIVE_PARTITION_RDB &&
                 format!=DOLLY_NATIVE_PARTITION_MBR))return 0;
    map=AllocMem(sizeof(*map),MEMF_PUBLIC);
    if(!map)return 0;
    ok=scan_device(driver,unit,geometry,map,format,&backup,0);
    *exported=backup.exported;
    FreeMem(map,sizeof(*map));
    return ok;
}

/* Validate the snapshot with the same bounded parser as Inventory. Only
 * RDSK/PART sectors may change, and only at their existing locations. */
static int restore_maps_match(const DollyNativePartitionMap *old,
                              const DollyNativePartitionMap *replacement) {
    unsigned i;
    if(!old->rdb_backup_blocks || old->rdb_backup_blocks!=replacement->rdb_backup_blocks ||
       old->rdb_header_block!=replacement->rdb_header_block ||
       old->count!=replacement->count)return 0;
    for(i=0;i<old->count;++i)
        if(old->parts[i].descriptor_block!=replacement->parts[i].descriptor_block ||
           old->parts[i].start_bytes!=replacement->parts[i].start_bytes ||
           old->parts[i].length_bytes!=replacement->parts[i].length_bytes ||
           old->parts[i].dos_type_present!=replacement->parts[i].dos_type_present)return 0;
    return 1;
}

static int restore_unit_idle(const char *driver,ULONG unit,const struct IOStdReq *io,
                             unsigned *open_count) {
    if(dolly_amiga_unit_registered(driver,unit)!=0 || !io->io_Device)return 0;
    unsigned current=io->io_Device->dd_Library.lib_OpenCnt;
    if(!current || current>*open_count)return 0;
    *open_count=current;
    return 1;
}

typedef struct RdbUnitCheck {
    const char *driver;
    ULONG unit;
    struct IOStdReq *request;
    unsigned open_count;
} RdbUnitCheck;

static int rdb_unit_idle(void *context) {
    RdbUnitCheck *check=context;
    return restore_unit_idle(check->driver,check->unit,check->request,&check->open_count);
}

static int restore_sector_matches(Reader *reader,ULONG block,const UBYTE *expected) {
    unsigned i;
    /* A read that reports success without filling the DMA buffer must fail. */
    for(i=0;i<BLK;++i)reader->buffer[i]=expected[i]^0xffu;
    return load_sector(reader,block) && memcmp(reader->buffer,expected,BLK)==0;
}

static DollyBlockReadResult read_rdb_snapshot(void *context,uint64_t offset,void *data,size_t bytes) {
    const Reader *reader=context;
    if(offset>reader->snapshot_bytes || bytes>reader->snapshot_bytes-offset)
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    memcpy(data,reader->snapshot+(size_t)offset,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void keep_rdb_snapshot(void *context) {(void)context;}

DollyRdbStatus dolly_amiga_rdb_snapshot_handler(DollyBlockSource *live,const DollyNativeRdbEdit *edit,
                                                DollyRdbHandler *handler) {
    DollyBlockSource *snapshot;
    Reader reader={.snapshot=edit->snapshot,.snapshot_bytes=edit->snapshot_bytes};
    if(dolly_block_open_backend(dolly_block_size(live),read_rdb_snapshot,keep_rdb_snapshot,
                                &reader,&snapshot)!=DOLLY_BLOCK_OK)return DOLLY_RDB_READ_ERROR;
    const DollyRdbStatus status=dolly_rdb_find_handler(snapshot,edit->header_block,
                                                       edit->plan.after.dos_type,handler);
    dolly_block_close(snapshot);
    return status;
}

static const char *update_rdb(struct Window *parent,const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,ULONG blocks,BPTR backup,
          BPTR image_lock,BPTR recovery_lock,DollyRdbRecoverySink save_recovery,void *context,
          DollyRdbRestoreResult *result,const DollyNativeRdbEdit *edit) {
    struct MsgPort *port=NULL;
    struct IOExtTD *request=NULL;
    DollyNativePartitionMap *old=NULL,*replacement=NULL;
    DollyAmigaWriteTarget target;
    DollyMediaGeometry live={0};
    Reader reader={0};
    UBYTE *bytes=NULL,*current=NULL;
    const UBYTE *previous=NULL;
    ULONG size,i,header=RDB_END,layout_block=RDB_END,changed=0;
    unsigned pass,open_count;
    int opened=0;
    char unit_name[112],size_text[48],warning[160];
    const char *failure="Restore RDB requires an offline ROM scsi.device unit with 512 B sectors.";
    memset(result,0,sizeof(*result));
    if(!parent || !driver || !geometry || (!edit && (!backup || !image_lock)) || !recovery_lock || !save_recovery ||
       !dolly_media_supports_512(geometry) || blocks<16 || blocks>DOLLY_RDB_RESTORE_MAX_BLOCKS ||
       blocks>geometry->block_count || strcmp(driver,"scsi.device")!=0 ||
       !dolly_amiga_probe_rom_scsi(unit))return failure;
    size=blocks*BLK;
    if(edit && (!edit->snapshot || edit->snapshot_bytes!=size))
        return "Cannot verify the reviewed destination RDB snapshot.";
    failure="Cannot verify current target capacity.";
    if(!dolly_amiga_device_query(driver,unit,unit_name,sizeof(unit_name),size_text,
                                 sizeof(size_text),&live,1,NULL,0) ||
       !dolly_media_supports_512(&live) ||
       live.block_count!=geometry->block_count ||
       live.block_count>UINT64_MAX/BLK)return failure;
    failure="Not enough memory or could not open the target.";
    old=calloc(1,sizeof(*old));replacement=calloc(1,sizeof(*replacement));
    bytes=malloc(size);
    if(!edit)current=malloc(size);
    previous=edit?edit->snapshot:current;
    port=CreateMsgPort();
    reader.buffer=AllocMem(BLK,MEMF_CHIP|MEMF_PUBLIC);
    if(!old || !replacement || !bytes || !previous || !port || !reader.buffer)goto out;
    request=(struct IOExtTD *)CreateIORequest(port,sizeof(*request)+128u);
    if(!request || OpenDevice((STRPTR)driver,unit,(struct IORequest *)request,0))goto out;
    opened=1;
    reader.io=request;
    reader.total_bytes=live.block_count*BLK;
    target=(DollyAmigaWriteTarget){&request->iotd_Req,reader.buffer,BLK,
        reader.total_bytes,0,size,BLK,BLK,0x00fffffe,2,0,dolly_amiga_retry_limit()};
    failure="Backup size or read error. Expected the complete reserved RDB area.";
    if(!edit && (Read(backup,bytes,size)!=(LONG)size || Read(backup,reader.buffer,1)!=0))goto out;
    if(edit) {
        failure="Destination RDB changed or could not be reread since the layout plan was reviewed.";
        if(!dolly_amiga_rdb_snapshot_matches(&target,previous,size))goto out;
    } else {
        failure="Cannot read current RDB sectors.";
        for(i=0;i<blocks;++i) {
            if(!load_sector(&reader,i))goto out;
            memcpy(current+i*BLK,reader.buffer,BLK);
        }
    }
    failure="Restore RDB cannot be used with a hybrid RDB/MBR.";
    if(has_mbr_entries(previous) || (!edit && has_mbr_entries(bytes)))goto out;
    reader.snapshot_bytes=size;
    reader.snapshot=previous;
    failure="Current RDB is invalid or exceeds the backup area.";
    if(scan_rdb(&reader,old,0,16)!=1 || old->rdb_backup_blocks!=blocks)goto out;
    if(edit) {
        failure="Destination RDB or PART changed since the layout plan was reviewed.";
        if(edit->header_block!=old->rdb_header_block || edit->descriptor_block>=blocks)goto out;
        memcpy(bytes,previous,size);
        memcpy(bytes+edit->descriptor_block*BLK,edit->plan.replacement,BLK);
    }
    reader.snapshot=bytes;
    failure="Replacement RDB is invalid, or partition extents differ.";
    if(scan_rdb(&reader,replacement,0,16)!=1 || !restore_maps_match(old,replacement))goto out;
    failure="Only existing RDSK/PART metadata may change in this build.";
    for(i=0;i<blocks;++i) {
        const UBYTE *a=previous+i*BLK,*b=bytes+i*BLK;
        ++result->compared;
        if(memcmp(a,b,BLK)==0) {
            ++result->identical;
            continue;
        }
        if(memcmp(a,b,4)!=0)goto out;
        if(memcmp(a,"RDSK",4)==0 && i==old->rdb_header_block) {
            /* Keep physical geometry, reserved bounds, and top-level links. */
            if(header!=RDB_END || be32(a+4)<39u || be32(b+4)<39u ||
               memcmp(a+12,b+12,148)!=0 ||
               memcmp(a+216,b+216,BLK-216)!=0)goto out;
            header=i;
        } else {
            unsigned part;
            for(part=0;part<old->count;++part)
                if(old->parts[part].descriptor_block==i)break;
            if(part==old->count || memcmp(a,"PART",4)!=0 ||
               !checksum(a,45) || !checksum(b,45) ||
               be32(a+16)!=be32(b+16))goto out;
            const DollyNativePartition *before=&old->parts[part],*after=&replacement->parts[part];
            if(before->dos_type!=after->dos_type || before->sectors_per_block!=after->sectors_per_block) {
                DollyRdbCopyPlan check;
                const DollyRdbCopyLayout desired={after->dos_type,after->fs_block_bytes,
                    after->sectors_per_block,after->rdb_sector_origin,after->reserved_blocks,
                    after->preallocated_blocks};
                failure="A layout change must be limited to one PART with an unchanged byte extent.";
                if(layout_block!=RDB_END || !after->dos_type_present ||
                   dolly_rdb_plan_copy_layout(a,before->start_bytes,before->length_bytes,&desired,&check) ||
                   memcmp(b,check.replacement,BLK))goto out;
                layout_block=i;
            } else if(memcmp(a+132,b+132,32)!=0)goto out;
        }
        ++changed;
    }
    if((layout_block!=RDB_END && changed!=1u) || (edit && layout_block!=edit->descriptor_block))
        goto out;
    if(!changed)goto success;
    snprintf(warning,sizeof(warning),"Restore RDB on %s / Unit %lu.\n"
        "Reserved range: LBA 0-%lu. Partition extents stay the same.",
        driver,(unsigned long)unit,(unsigned long)(blocks-1));
    failure=edit?"Cannot take the destination unit offline.":"Restore RDB cancelled.";
    if(!edit && !dolly_amiga_confirm_destructive(parent,layout_block==RDB_END?warning:
        "Restore a previous partition layout. Its DosType or block size will change. "
        "The current filesystem may become inaccessible. Confirm that the backup matches the data."))goto out;
    if(!dolly_amiga_prepare_rdb_unmount(parent,driver,unit,reader.total_bytes,
                                       image_lock,recovery_lock))goto out;
    open_count=request->iotd_Req.io_Device->dd_Library.lib_OpenCnt;
    reader.snapshot=NULL;
    if(edit) {
        failure="The destination became busy or its RDB changed before the recovery copy was saved.";
        if(!restore_unit_idle(driver,unit,&request->iotd_Req,&open_count) ||
           !dolly_amiga_rdb_snapshot_matches(&target,previous,size) ||
           !restore_unit_idle(driver,unit,&request->iotd_Req,&open_count))goto out;
    }
    failure="Could not save the current RDB as the recovery copy.";
    if(!save_recovery(context,previous,size))goto out;
    result->recovery_saved=1;
    if(layout_block!=RDB_END) {
        RdbUnitCheck check={driver,unit,&request->iotd_Req,open_count};
        const DollyRdbCommitResult commit=dolly_amiga_commit_rdb_part(&target,previous,
            size,layout_block,bytes+layout_block*BLK,rdb_unit_idle,&check);
        result->written_verified=commit.part_verified;
        result->final_check_started=commit.part_verified;
        result->final_verified=commit.final_verified;
        switch(commit.status) {
        case DOLLY_RDB_COMMIT_VERIFIED: goto success;
        case DOLLY_RDB_COMMIT_ROLLED_BACK:
            failure="PART write or verification failed. The original RDB was restored and verified.";
            break;
        case DOLLY_RDB_COMMIT_RECOVERY_REQUIRED:
            failure="PART write or verification failed. Rollback could not be confirmed. Keep the recovery copy.";
            break;
        case DOLLY_RDB_COMMIT_BUSY_OR_CHANGED:
            failure="The destination became busy or its RDB changed. No RDB sectors written.";
            break;
        case DOLLY_RDB_COMMIT_FLUSH_UNAVAILABLE:
            failure="The target driver did not accept CMD_UPDATE. No RDB sectors written.";
            break;
        default:
            failure="The driver rejected the PART write before submission.";
            break;
        }
        goto out;
    }
    failure="Target changed or became busy. Restore stopped before writing.";
    if(!restore_unit_idle(driver,unit,&request->iotd_Req,&open_count))goto out;
    for(i=0;i<blocks;++i)
        if(!restore_sector_matches(&reader,i,previous+i*BLK))goto out;
    if(!restore_unit_idle(driver,unit,&request->iotd_Req,&open_count))goto out;
    /* Qualify UPDATE before the first modification. Readback is mandatory. */
    request->iotd_Req.io_Command=CMD_UPDATE;
    request->iotd_Req.io_Flags=0;
    request->iotd_Req.io_Error=0;
    request->iotd_Req.io_Length=0;
    request->iotd_Req.io_Data=NULL;
    request->iotd_Req.io_Offset=0;
    request->iotd_Req.io_Actual=0;
    failure="The target driver did not accept CMD_UPDATE. No RDB sectors written.";
    if(DoIO((struct IORequest *)request) || request->iotd_Req.io_Error)goto out;
    for(pass=0;pass<2;++pass)
        for(i=0;i<blocks;++i) {
            if((pass==1)!=(i==header) || !memcmp(previous+i*BLK,bytes+i*BLK,BLK))
                continue;
            failure="Target became busy during Restore RDB. Restore stopped.\n"
                    "The RDB may be partially updated. Keep the recovery copy.";
            if(!restore_unit_idle(driver,unit,&request->iotd_Req,&open_count))goto out;
            failure="RDB write or verification failed. The RDB may be partially updated.\n"
                    "Use the recovery copy from an independent recovery environment.";
            if(dolly_amiga_write_batch(&target,(uint64_t)i*BLK,bytes+i*BLK,BLK,1)
                    !=DOLLY_WRITE_VERIFIED)goto out;
            ++result->written_verified;
        }
    failure="Final RDB verification failed. Keep the recovery copy.";
    result->final_check_started=1;
    for(i=0;i<blocks;++i) {
        if(!restore_sector_matches(&reader,i,bytes+i*BLK))goto out;
        ++result->final_verified;
    }
success:
    failure=NULL;
out:
    if(opened)CloseDevice((struct IORequest *)request);
    if(request)DeleteIORequest((struct IORequest *)request);
    if(port)DeleteMsgPort(port);
    if(reader.buffer)FreeMem(reader.buffer,BLK);
    free(current);free(bytes);free(replacement);free(old);
    return failure;
}

const char *dolly_amiga_restore_rdb(struct Window *parent,const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,ULONG blocks,BPTR backup,
          BPTR image_lock,BPTR recovery_lock,DollyRdbRecoverySink save_recovery,void *context,
          DollyRdbRestoreResult *result) {
    return update_rdb(parent,driver,unit,geometry,blocks,backup,image_lock,
                      recovery_lock,save_recovery,context,result,NULL);
}

const char *dolly_amiga_apply_rdb_layout(struct Window *parent,const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,ULONG blocks,const DollyNativeRdbEdit *edit,
          BPTR recovery_lock,DollyRdbRecoverySink save_recovery,void *context,
          DollyRdbRestoreResult *result) {
    return update_rdb(parent,driver,unit,geometry,blocks,0,0,
                      recovery_lock,save_recovery,context,result,edit);
}

static int recovery_path_unused(STRPTR path) {
    BPTR lock=Lock(path,ACCESS_READ);
    if(lock) {
        UnLock(lock);
        return 0;
    }
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}

BPTR dolly_amiga_lock_rdb_drawer(const char *path) {
    char drawer[256];
    const size_t prefix=(size_t)((const char *)FilePart((STRPTR)path)-path);
    if(prefix>=sizeof(drawer))return 0;
    memcpy(drawer,path,prefix);
    drawer[prefix]=0;
    return Lock((STRPTR)drawer,ACCESS_READ);
}

static int pick_rdb_file(struct Window *window,int save,const char *title,const char *name,char path[256]) {
    if(!AslBase)return 0;
    struct FileRequester *fr=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASL_FuncFlags,(ULONG)(save?FILF_SAVE:0),ASLFR_Window,(ULONG)window,
        ASLFR_TitleText,(ULONG)title,ASLFR_InitialFile,(ULONG)name,
        TAG_DONE);
    int ok=0;
    if(!fr)return 0;
    if(AslRequest(fr,NULL)) {
        const char *drawer=fr->fr_Drawer?(const char *)fr->fr_Drawer:"";
        const char *name=(const char *)fr->fr_File;
        if(strlen(drawer)<256 && name && *name && !strpbrk(name,":/") &&
           strcmp(name,".") && strcmp(name,"..")) {
            strcpy(path,drawer);
            ok=AddPart((STRPTR)path,(STRPTR)name,256)!=0;
        }
    }
    FreeAslRequest(fr);
    return ok;
}
int dolly_amiga_pick_rdb_file(struct Window *window,int save,char path[256]) {
    return pick_rdb_file(window,save,save?"Save current RDB recovery copy":"Select RDB backup",
                         save?"dolly-rdb-recovery.bin":"dolly-rdb.bin",path);
}
int dolly_amiga_pick_undo_file(struct Window *window,int save,char path[256]) {
    return pick_rdb_file(window,save,save?"Save RDB recovery copy":"Select RDB recovery copy",
                         "dolly-rdb-recovery.rdu",path);
}
int dolly_amiga_pick_named_rdb_save(struct Window *window,const char *title,
                                  const char *name,char path[256]) {
    return pick_rdb_file(window,1,title,name,path);
}

int dolly_amiga_pick_named_backup_open(struct Window *window,const char *title,
                                      const char *name,char path[256]) {
    return pick_rdb_file(window,0,title,name,path);
}

static int save_rdb_recovery(const char *path,const void *data,ULONG bytes,struct MsgPort *durable) {
    static const char drawer[]=".dolly-rdb",temporary[]=".dolly-rdb/data";
    BPTR lock,handle;
    int ok=0;
    if(!recovery_path_unused((STRPTR)path))return 0;
    lock=CreateDir((STRPTR)drawer);
    if(!lock)return 0;
    UnLock(lock);
    handle=Open((STRPTR)temporary,MODE_NEWFILE);
    if(handle) {
        ok=Write(handle,(APTR)data,bytes)==(LONG)bytes && (!durable || Flush(handle));
        if(!Close(handle))ok=0;
        if(ok) {
            UBYTE buffer[BLK];
            const UBYTE *expected=data;
            handle=Open((STRPTR)temporary,MODE_OLDFILE);
            ok=handle!=0;
            for(ULONG off=0;ok && off<bytes;off+=BLK)
                ok=Read(handle,buffer,BLK)==BLK && memcmp(buffer,expected+off,BLK)==0;
            if(ok)ok=Read(handle,buffer,1)==0;
            if(handle && !Close(handle))ok=0;
        }
        if(ok)ok=recovery_path_unused((STRPTR)path) &&
                 Rename((STRPTR)temporary,(STRPTR)path);
        if(ok && durable) {
            /* Force directory and data updates to the backup handler
             * before allowing the offline unit to change. Reopen by
             * its final name and compare after that barrier. */
            ok=DoPkt(durable,ACTION_FLUSH,0,0,0,0,0)!=0;
            if(ok) {
                unsigned char buffer[BLK];
                const unsigned char *expected=data;
                handle=Open((STRPTR)path,MODE_OLDFILE);
                ok=handle!=0;
                for(ULONG off=0;ok && off<bytes;off+=BLK)
                    ok=Read(handle,buffer,BLK)==BLK && !memcmp(buffer,expected+off,BLK);
                if(ok)ok=Read(handle,buffer,1)==0;
                if(handle && !Close(handle))ok=0;
            }
        }
    }
    if(!ok)DeleteFile((STRPTR)temporary);
    DeleteFile((STRPTR)drawer);
    return ok;
}

int dolly_amiga_save_rdb_recovery(void *context,const void *data,ULONG bytes) {
    const DollyRdbRecoveryFile *file=context;
    if(!file || !file->drawer || !file->path || !data || !bytes || bytes%BLK)return 0;
    const char *name=(const char *)FilePart((STRPTR)file->path);
    if(!*name || strpbrk(name,":/") || !strcmp(name,".") || !strcmp(name,".."))return 0;
    /* Use the drawer lock checked by the mount guard, even if an assign
     * in the original path was changed while the requester was open. */
    BPTR previous=CurrentDir(file->drawer);
    int ok=save_rdb_recovery(name,data,bytes,NULL);
    (void)CurrentDir(previous);
    return ok;
}
int dolly_amiga_save_durable_vet_journal(const DollyRdbRecoveryFile *file,const void *data,ULONG bytes) {
    if(!file || !file->drawer || !file->path || !data || !bytes || bytes%BLK)return 0;
    const char *name=(const char *)FilePart((STRPTR)file->path);
    if(!*name || strpbrk(name,":/") || !strcmp(name,".") || !strcmp(name,".."))return 0;
    struct MsgPort *handler=((const struct FileLock *)BADDR(file->drawer))->fl_Task;
    if(!handler)return 0;
    BPTR previous=CurrentDir(file->drawer);
    const int ok=save_rdb_recovery(name,data,bytes,handler);
    (void)CurrentDir(previous);
    return ok;
}


typedef struct RebuildDevice {
    DollyAmigaWriteTarget target;
    RdbUnitCheck check;
} RebuildDevice;

static int rebuild_idle(void *context) {
    return rdb_unit_idle(&((RebuildDevice *)context)->check);
}
static int rebuild_read(void *context,uint64_t offset,void *data,size_t bytes) {
    RebuildDevice *d=context;
    unsigned char *bounce=d->target.bounce;
    const unsigned char *expected=data;
    for(size_t i=0;i<bytes;++i)bounce[i]=expected[i]^0xffu;
    const DollyBlockReadResult r=dolly_amiga_write_target_read(&d->target,offset,data,bytes);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==bytes;
}
static int rebuild_flush(void *context) {
    struct IOStdReq *io=((RebuildDevice *)context)->target.request;
    io->io_Command=CMD_UPDATE;io->io_Flags=0;io->io_Error=0;
    io->io_Length=0;io->io_Data=NULL;io->io_Offset=0;io->io_Actual=0;
    return !DoIO((struct IORequest *)io) && !io->io_Error;
}
static int rebuild_write(void *context,uint64_t offset,const void *data,size_t bytes) {
    RebuildDevice *d=context;
    return rebuild_idle(d) &&
           dolly_amiga_write_batch(&d->target,offset,data,bytes,1)==DOLLY_WRITE_VERIFIED;
}

const char *dolly_amiga_write_rebuilt_rdb(struct Window *parent,const char *driver,ULONG unit,
        DollyBlockSource *image,uint32_t fingerprint,const DollyRdbRebuild *draft,BPTR recovery_lock,
        DollyRdbRecoverySink save,void *context,int (*poll)(void *,uint64_t),void *poll_context,int *submitted) {
    enum { BATCH=16*1024 };
    struct MsgPort *port=NULL;
    struct IOExtTD *request=NULL;
    UBYTE *compare=NULL,*buffer=NULL,*dma=NULL;
    int opened=0;
    char name[96],size[44],warning[340];
    DollyMediaGeometry media={0};
    RebuildDevice d={0};
    DollyChecksum checksum_state;
    const char *failure="Recovered RDB writing requires an offline ROM scsi.device unit, 512-byte sectors and standard 32-bit I/O.";
    *submitted=0;
    if(!parent || !driver || !image || !draft || !draft->original ||
        !recovery_lock || !save || draft->disk_bytes!=dolly_block_size(image) ||
        draft->disk_bytes>UINT32_MAX || strcmp(driver,"scsi.device") ||
        dolly_amiga_unit_registered(driver,unit)!=0 || !dolly_amiga_probe_rom_scsi(unit))return failure;
    failure="Target capacity or sector size differs from the surveyed image.";
    if(!dolly_amiga_device_query(driver,unit,name,sizeof(name),size,sizeof(size),&media,1,NULL,0) ||
       !dolly_media_supports_512(&media) || media.block_count!=draft->disk_bytes/BLK)return failure;
    failure="The offline device could not be opened or allocated a DMA buffer.";
    port=CreateMsgPort();
    if(port)request=(struct IOExtTD *)CreateIORequest(port,sizeof(*request)+128u);
    dma=AllocMem(BATCH,MEMF_CHIP|MEMF_PUBLIC);
    compare=malloc(BATCH);buffer=malloc(BATCH);
    if(!request || !dma || !compare || !buffer ||
       OpenDevice((STRPTR)driver,unit,(struct IORequest *)request,0))goto done;
    opened=1;
    struct IOStdReq *io=&request->iotd_Req;
    d.check=(RdbUnitCheck){driver,unit,io,io->io_Device->dd_Library.lib_OpenCnt};
    d.target=(DollyAmigaWriteTarget){io,dma,BATCH,draft->disk_bytes,0,
        (uint64_t)draft->sectors*BLK,BLK,BATCH,0x00fffffe,2,0,dolly_amiga_retry_limit()};
    snprintf(warning,sizeof(warning),"Write reconstructed RDB to %s / Unit %lu (%.50s)?\n"
             "The full disk must match the source image. %u metadata sectors will be written. "
             "A recovery copy is required. Partitions will not be enabled for boot or automount.",
             driver,(unsigned long)unit,name,draft->count);
    failure="Write cancelled. No sectors written.";
    if(!dolly_amiga_confirm_destructive(parent,warning))goto done;
    /* No implicit dismount: the recovery source and backup may live on a
     * different partition of the same unit. Require no registrations at all. */
    failure="Raw target does not exactly match the scanned image. No sectors written.";
    dolly_checksum_init(&checksum_state);
    for(uint64_t off=0;off<draft->disk_bytes;) {
        const size_t n=draft->disk_bytes-off>BATCH?BATCH:(size_t)(draft->disk_bytes-off);
        if(poll && !poll(poll_context,off/BLK)) {
            failure="Comparison cancelled. No sectors written.";goto done;
        }
        const DollyBlockReadResult r=dolly_block_read(image,off,buffer,n);
        if(r.status!=DOLLY_BLOCK_OK || r.bytes_read!=n ||
           dolly_checksum_update(&checksum_state,buffer,n)!=0)goto done;
        memcpy(compare,buffer,n);
        if(!rebuild_idle(&d) || !rebuild_read(&d,off,compare,n) || memcmp(compare,buffer,n))goto done;
        off+=n;
    }
    failure="The source image changed after the survey. No sectors written.";
    if(dolly_checksum_final(&checksum_state)!=fingerprint)goto done;
    failure="The target became busy or its original RDB prefix changed. No sectors written.";
    if(!rebuild_idle(&d) || !dolly_amiga_rdb_snapshot_matches(&d.target,draft->original,draft->sectors*BLK))goto done;
    failure="Could not save and verify the original RDB prefix. No sectors written.";
    if(!save(context,draft->original,draft->sectors*BLK))goto done;
    const DollyRdbRebuildIO backend={&d,rebuild_idle,rebuild_read,rebuild_flush,rebuild_write};
    const DollyRdbRebuildWrite result=dolly_rdb_rebuild_write(draft,&backend);
    *submitted=result!=DOLLY_REBUILD_NO_WRITE;
    failure=result==DOLLY_REBUILD_WRITTEN?NULL:
        result==DOLLY_REBUILD_KEEP_BACKUP?
        "Write or verification failed. The target may be partially changed. Keep the recovery copy; do not mount it.":
        "The target changed, became busy or rejected CMD_UPDATE. No RDB sectors written.";
done:
    if(opened)CloseDevice((struct IORequest *)request);
    if(request)DeleteIORequest((struct IORequest *)request);
    if(port)DeleteMsgPort(port);
    if(dma)FreeMem(dma,BATCH);
    free(compare);free(buffer);
    return failure;
}

/* The unit is opened exactly once, before the survey. Neither a requester nor
 * the verification/write path can replace the request with a different unit. */
enum { RDB_DISK_BATCH=16*1024 };
struct DollyScannedRdbDisk {
    RebuildDevice disk;
    struct MsgPort *port;
    struct IOExtTD *request;
    UBYTE *dma;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG change_number;
    uint64_t vet_sector[DOLLY_VET_BITMAP_MAX_PAGES+1];
    unsigned vet_count;
    int opened,have_change_number,invalidated,rdb_write;
    UBYTE identity[28];
#ifdef DOLLY_QA_STOCK_TRANSACTION
    int (*qa_inhibited)(void);
#endif
};

static int scanned_disk_offline(const char *driver,ULONG unit,int (*qa_inhibited)(void)) {
#ifdef DOLLY_QA_STOCK_TRANSACTION
    if(qa_inhibited)return qa_inhibited();
#else
    (void)qa_inhibited;
#endif
    return dolly_amiga_unit_registered(driver,unit)==0;
}

static int disk_change_number(DollyScannedRdbDisk *d,ULONG *number) {
    struct IOStdReq *io=&d->request->iotd_Req;
    io->io_Command=TD_CHANGENUM;
    io->io_Flags=0;io->io_Error=0;io->io_Length=0;io->io_Offset=0;
    io->io_Data=NULL;io->io_Actual=0;
    if(DoIO((struct IORequest *)io) || io->io_Error)return 0;
    *number=io->io_Actual;
    return 1;
}

static int scanned_disk_idle(void *context) {
    DollyScannedRdbDisk *d=context;
    RdbUnitCheck *c=&d->disk.check;
    ULONG current;
    /* A newly registered unit, changed driver open count, or media change
     * invalidates this entire session. A later idle result cannot revive it. */
    if(d->invalidated || !c->request->io_Device ||
       c->request->io_Device->dd_Library.lib_OpenCnt!=c->open_count ||
       !scanned_disk_offline(c->driver,c->unit,
#ifdef DOLLY_QA_STOCK_TRANSACTION
                             d->qa_inhibited
#else
                             NULL
#endif
                            ) ||
       (d->have_change_number &&
        (!disk_change_number(d,&current) || current!=d->change_number))) {
        d->invalidated=1;
        return 0;
    }
    return 1;
}

static int disk_scsi_read(DollyScannedRdbDisk *d,UBYTE operation,UWORD length,ULONG bytes) {
    struct IOStdReq *io=&d->request->iotd_Req;
    struct SCSICmd sc={0};
    UBYTE *cdb=d->dma+64;
    memset(d->dma,0,80);
    cdb[0]=operation;
    if(operation==0x12)cdb[4]=(UBYTE)bytes; /* INQUIRY allocation length */
    sc.scsi_Data=(UWORD *)d->dma;sc.scsi_Length=bytes;
    sc.scsi_Command=cdb;sc.scsi_CmdLength=length;sc.scsi_Flags=SCSIF_READ;
    io->io_Command=HD_SCSICMD;io->io_Flags=0;io->io_Error=0;
    io->io_Length=sizeof(sc);io->io_Data=&sc;io->io_Offset=0;io->io_Actual=0;
    return !DoIO((struct IORequest *)io) && !io->io_Error &&
           !sc.scsi_Status && sc.scsi_Actual>=bytes;
}

static int scanned_disk_media(DollyScannedRdbDisk *d,UBYTE identity[28],uint64_t *size) {
    if(!disk_scsi_read(d,0x12,6,36) || d->dma[0]!=0 ||
       (d->dma[1]&0x80u))return 0; /* plain fixed direct-access disk only */
    memcpy(identity,d->dma+8,28);
    if(!disk_scsi_read(d,0x25,10,8) || be32(d->dma+4)!=BLK)return 0;
    *size=((uint64_t)be32(d->dma)+1u)*BLK;
    return *size<=UINT32_MAX && *size>=16u*BLK;
}

int dolly_amiga_recheck_scanned_rdb_disk(DollyScannedRdbDisk *d) {
    UBYTE identity[28];
    uint64_t size;
    if(!scanned_disk_idle(d) || !scanned_disk_media(d,identity,&size) ||
       size!=d->disk.target.capacity || memcmp(identity,d->identity,sizeof(identity))) {
        d->invalidated=1;
        return 0;
    }
    return scanned_disk_idle(d);
}

/* BlockSource also accepts partial sectors. Use full native sectors in DMA
 * memory and copy just the requested range into the parser's buffer. */
static DollyBlockReadResult read_scanned_disk(void *context,uint64_t offset,void *data,size_t bytes) {
    DollyScannedRdbDisk *d=context;
    UBYTE *out=data;
    size_t done=0;
    while(done<bytes) {
        const size_t within=(size_t)(offset%BLK);
        size_t n=bytes-done;
        if(n>RDB_DISK_BATCH-within)n=RDB_DISK_BATCH-within;
        const size_t transfer=(within+n+BLK-1u)/BLK*BLK;
        if(!scanned_disk_idle(d))return (DollyBlockReadResult){DOLLY_BLOCK_EDEVICE,done};
        memset(d->dma,0,transfer);
        DollyBlockReadResult r=dolly_amiga_write_target_read(&d->disk.target,
                                            offset-within,d->dma,transfer);
        if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done};
        memcpy(out+done,d->dma+within,n);
        done+=n;offset+=n;
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}

static void keep_scanned_disk(void *context) { (void)context; }

void dolly_amiga_close_scanned_rdb_disk(DollyScannedRdbDisk *d) {
    if(!d)return;
    if(d->opened)CloseDevice((struct IORequest *)d->request);
    if(d->request)DeleteIORequest((struct IORequest *)d->request);
    if(d->port)DeleteMsgPort(d->port);
    if(d->dma)FreeMem(d->dma,RDB_DISK_BATCH);
    free(d);
}

static const char *open_scanned_disk(const char *driver,ULONG unit,int rdb_write,int (*qa_inhibited)(void),
                              DollyScannedRdbDisk **session,DollyBlockSource **source) {
    *session=NULL;*source=NULL;
    if(!driver || !*driver || strlen(driver)>=DOLLY_PHYS_DRIVER_LEN)
        return "Invalid disk driver name.";
    if((rdb_write && strcmp(driver,"scsi.device")) ||
       !scanned_disk_offline(driver,unit,qa_inhibited))
        return rdb_write?
            "Choose an offline ROM scsi.device unit with no registered AmigaDOS partitions.":
            "Choose an offline disk unit with no registered AmigaDOS partitions.";
    DollyScannedRdbDisk *d=calloc(1,sizeof(*d));
    if(!d)return "Not enough memory to open the selected disk.";
    const char *why="Could not open the selected disk or allocate a safe DMA buffer.";
    d->port=CreateMsgPort();
    if(d->port)d->request=(struct IOExtTD *)CreateIORequest(d->port,sizeof(*d->request)+128u);
    d->dma=AllocMem(RDB_DISK_BATCH,MEMF_CHIP|MEMF_PUBLIC);
    if(!d->request || !d->dma ||
       dolly_dma_check_buffer((uintptr_t)d->dma,RDB_DISK_BATCH,0x00fffffe,2)!=DOLLY_DMA_OK ||
       OpenDevice((STRPTR)driver,unit,(struct IORequest *)d->request,0))goto fail;
    d->opened=1;
    struct IOStdReq *io=&d->request->iotd_Req;
    why=rdb_write?
        "Cannot verify a fixed ROM scsi.device disk with 512-byte sectors below 4 GiB.":
        "Cannot verify a fixed disk with 512-byte sectors below 4 GiB.";
    uint64_t size;
    if((rdb_write && !dolly_amiga_is_rom_scsi_request((struct IORequest *)io)) ||
       !scanned_disk_media(d,d->identity,&size))goto fail;
    /* The selector's driver string is temporary; the same opened request
     * and actual selected name must be used for all later mount checks. */
    strcpy(d->driver,driver);
    d->rdb_write=rdb_write;
#ifdef DOLLY_QA_STOCK_TRANSACTION
    d->qa_inhibited=qa_inhibited;
#endif
    d->disk.check=(RdbUnitCheck){d->driver,unit,io,io->io_Device->dd_Library.lib_OpenCnt};
    const uint64_t max_prefix=(uint64_t)DOLLY_RDB_PLACEMENT_MAX_SECTORS*BLK;
    d->disk.target=(DollyAmigaWriteTarget){io,d->dma,RDB_DISK_BATCH,size,0,
        size<max_prefix?size:max_prefix,BLK,RDB_DISK_BATCH,0x00fffffe,2,0,dolly_amiga_retry_limit()};
    d->have_change_number=disk_change_number(d,&d->change_number);
    if(!scanned_disk_idle(d)) {
        why="The selected disk is no longer offline or changed while opening.";
        goto fail;
    }
    if(dolly_block_open_backend(size,read_scanned_disk,keep_scanned_disk,d,source)!=DOLLY_BLOCK_OK) {
        why="Could not allocate the disk reader.";
        goto fail;
    }
    *session=d;
    return NULL;
fail:
    dolly_amiga_close_scanned_rdb_disk(d);
    return why;
}

const char *dolly_amiga_open_scanned_rdb_disk(const char *driver,ULONG unit,
                               DollyScannedRdbDisk **session,DollyBlockSource **source) {
    return open_scanned_disk(driver,unit,1,NULL,session,source);
}

const char *dolly_amiga_open_scanned_vet_disk(const char *driver,ULONG unit,
                               DollyScannedRdbDisk **session,DollyBlockSource **source) {
    return open_scanned_disk(driver,unit,0,NULL,session,source);
}

#ifdef DOLLY_QA_STOCK_TRANSACTION
/* Private mounted test only. Production offline policy is unchanged. */
const char *dolly_qa_open_inhibited_vet_disk(const char *driver,ULONG unit,
        int (*inhibited)(void),DollyScannedRdbDisk **session,DollyBlockSource **source) {
    return open_scanned_disk(driver,unit,0,inhibited,session,source);
}
#endif

static int scanned_disk_read_verify(void *context,uint64_t offset,void *data,size_t bytes) {
    DollyScannedRdbDisk *d=context;
    return scanned_disk_idle(d) && rebuild_read(&d->disk,offset,data,bytes);
}
static int scanned_disk_flush(void *context) {
    DollyScannedRdbDisk *d=context;
    return scanned_disk_idle(d) && rebuild_flush(&d->disk);
}
static int scanned_disk_write(void *context,uint64_t offset,const void *data,size_t bytes) {
    DollyScannedRdbDisk *d=context;
    return d->rdb_write && scanned_disk_idle(d) &&
           dolly_amiga_write_batch(&d->disk.target,offset,data,bytes,1)==DOLLY_WRITE_VERIFIED;
}
void dolly_amiga_scanned_rdb_io(DollyScannedRdbDisk *d,DollyRdbRebuildIO *io) {
    *io=(DollyRdbRebuildIO){d,scanned_disk_idle,scanned_disk_read_verify,scanned_disk_flush,scanned_disk_write};
}

/* Only explicitly allowed Disk Vet sectors outside the RDB prefix.
 * Each individual target is frozen to exactly one sector. */
static int scanned_vet_write(void *context,uint64_t offset,const void *data,size_t bytes) {
    DollyScannedRdbDisk *d=context;
    unsigned i=0;
    while(i<d->vet_count && d->vet_sector[i]!=offset)++i;
    if(bytes!=BLK || i==d->vet_count || offset%BLK ||
       offset<DOLLY_RDB_PLACEMENT_MAX_SECTORS*BLK ||
       !scanned_disk_idle(d))return 0;
    DollyAmigaWriteTarget target=d->disk.target;
    target.start=offset;
    target.length=BLK;
    return dolly_amiga_write_batch(&target,0,data,bytes,1)==DOLLY_WRITE_VERIFIED;
}

void dolly_amiga_scanned_vet_io(DollyScannedRdbDisk *d,uint64_t offset,struct DollyVetSectorIO *io) {
    d->vet_count=1;d->vet_sector[0]=offset;
    *io=(DollyVetSectorIO){d,scanned_disk_idle,scanned_disk_flush,
                          scanned_disk_read_verify,scanned_vet_write};
}

void dolly_amiga_scanned_bitmap_io(DollyScannedRdbDisk *d,const DollyVetBitmapJournal *j,
                                  DollyVetSectorIO *io) {
    d->vet_count=0;
    if(j && j->count<=DOLLY_VET_BITMAP_MAX_PAGES) {
        d->vet_sector[d->vet_count++]=j->root.offset;
        for(unsigned i=0;i<j->count;++i)d->vet_sector[d->vet_count++]=j->page[i].offset;
    }
    *io=(DollyVetSectorIO){d,scanned_disk_idle,scanned_disk_flush,
                          scanned_disk_read_verify,scanned_vet_write};
}
