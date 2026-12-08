#include "dolly_inventory_engine.h"
#include "dolly_format.h"
#include <stdio.h>
#include <string.h>

static const char *mbr_type_name(uint8_t type) {
    switch(type) {
    case 0x01: return "FAT12";
    case 0x04: return "FAT16 (<32 MiB)";
    case 0x05: return "Extended (CHS)";
    case 0x06: return "FAT16";
    case 0x07: return "HPFS / NTFS / exFAT";
    case 0x0b: return "FAT32";
    case 0x0c: return "FAT32 (LBA)";
    case 0x0e: return "FAT16 (LBA)";
    case 0x0f: return "Extended (LBA)";
    case 0x11: return "Hidden FAT12";
    case 0x14: return "Hidden FAT16 (<32 MiB)";
    case 0x16: return "Hidden FAT16";
    case 0x17: return "Hidden HPFS / NTFS";
    case 0x1b: return "Hidden FAT32";
    case 0x1c: return "Hidden FAT32 (LBA)";
    case 0x1e: return "Hidden FAT16 (LBA)";
    case 0x27: return "Windows recovery";
    case 0x42: return "Windows dynamic disk";
    case 0x76: return "Amiga RDB container";
    case 0x82: return "Linux swap / Solaris";
    case 0x83: return "Linux filesystem";
    case 0x85: return "Linux extended";
    case 0x8e: return "Linux LVM";
    case 0xa5: return "FreeBSD";
    case 0xa6: return "OpenBSD";
    case 0xa9: return "NetBSD";
    case 0xab: return "Apple boot";
    case 0xaf: return "Apple HFS / HFS+";
    case 0xef: return "EFI System Partition";
    case 0xfd: return "Linux RAID";
    default:   return "Unknown";
    }
}
static const char *mbr_role(const DollyNativePartition *part) {
    if(!part->mbr_container)return "Primary";
    return part->mbr_type==0x76u?"RDB container":"Extended";
}
static void dos_type_ascii(char ascii[17],uint32_t type) {
    unsigned i,used=0;
    for(i=0;i<4u;++i) {
        unsigned byte=(unsigned)((type>>(24u-8u*i))&0xffu);
        if(byte>=32u && byte<=126u && byte!='\\')
            ascii[used++]=(char)byte;
        else if(byte<10u) {
            ascii[used++]='\\';
            ascii[used++]=(char)('0'+byte);
        } else {
            static const char hex[]="0123456789ABCDEF";
            ascii[used++]='\\';
            ascii[used++]='x';
            ascii[used++]=hex[byte>>4u];
            ascii[used++]=hex[byte&15u];
        }
    }
    ascii[used]='\0';
}
static const char *rdb_filesystem_name(uint32_t type) {
    switch(type) {
    case 0x444f5300ul: return "OldFileSystem";
    case 0x444f5301ul: return "FastFileSystem";
    case 0x444f5302ul: return "OldFileSystem (international)";
    case 0x444f5303ul: return "FastFileSystem (international)";
    case 0x444f5304ul: return "OldFileSystem (directory cache)";
    case 0x444f5305ul: return "FastFileSystem (directory cache)";
    case 0x444f5306ul: return "OldFileSystem (long filenames)";
    case 0x444f5307ul: return "FastFileSystem (long filenames)";
    case 0x53465300ul: return "SmartFileSystem";
    case 0x53465302ul: return "SmartFileSystem 2";
    case 0x50465300ul:
    case 0x50465301ul: return "ProfessionalFileSystem";
    case 0x50465302ul: return "ProfessionalFileSystem 2";
    case 0x50465303ul: return "ProfessionalFileSystem 3";
    case 0x50445300ul:
    case 0x50445301ul:
    case 0x50445302ul: return "ProfessionalFileSystem (direct SCSI)";
    case 0x50445303ul: return "ProfessionalFileSystem 3 (SCSI)";
    case 0x4d534400ul: return "CrossDOS (MS-DOS FAT)";
    default: return "Unknown filesystem type";
    }
}

static void format_chs_number(char text[11],uint32_t value) {
    if(value)snprintf(text,11,"%lu",(unsigned long)value);
    else strcpy(text,"?");
}

int dolly_inventory_diagnostic_header(const DollyInventoryHeader *h) {
    if(!h || !h->emit || !h->driver || !h->device || !h->size || !h->ata)return 0;
    char line[DOLLY_INVENTORY_HEADER_BYTES],geometry[112],capacity[160];
    if(h->driver[0])
        snprintf(line,sizeof(line),"Driver: %s  |  Unit %lu",h->driver,(unsigned long)h->unit);
    else strcpy(line,"Driver: Unavailable");
    h->emit(h->context,line);
    snprintf(line,sizeof(line),"Device Name: %s",h->device);
    h->emit(h->context,line);
    strcpy(geometry,"CHS not reported");
    strcpy(capacity,"Not queried");
    const DollyMediaGeometry *g=h->geometry;
    if(g) {
        const char *source=g->capacity_source==DOLLY_GEOMETRY_TRACKDISK?"TD":"SCSI";
        snprintf(capacity,sizeof(capacity),"%s | %lu B/sector | %lu sectors (%s)",h->size,
                 (unsigned long)g->block_bytes,(unsigned long)g->block_count,source);
        if(g->physical_sector_bytes) {
            const size_t used=strlen(capacity);
            snprintf(capacity+used,sizeof(capacity)-used," | %lu B physical",
                     (unsigned long)g->physical_sector_bytes);
        }
        if(g->cylinders || g->heads || g->sectors_per_track) {
            char cylinders[11],heads[11],spt[11];
            format_chs_number(cylinders,g->cylinders);
            format_chs_number(heads,g->heads);
            format_chs_number(spt,g->sectors_per_track);
            snprintf(geometry,sizeof(geometry),"Cyl: %s | Heads: %s | SPT: %s (%s)",
                     cylinders,heads,spt,source);
        }
    }
    snprintf(line,sizeof(line),"Geometry: %s",geometry);
    h->emit(h->context,line);
    snprintf(line,sizeof(line),"Capacity: %s",capacity);
    h->emit(h->context,line);
    snprintf(line,sizeof(line),"ATA IDENTIFY: %s",h->ata);
    h->emit(h->context,line);
    return 1;
}

int dolly_inventory_diagnostic_row(const DollyInventoryPartitionText *request) {
    if(!request || !request->partition || !request->emit || !request->number)return 0;
    const DollyNativePartition *p=request->partition;
    char line[88];
    if(p->is_rdb)
        snprintf(line,sizeof(line),"%lu: %s%s",(unsigned long)request->number,
                 p->outside_media?"! ":"",p->label);
    else
        snprintf(line,sizeof(line),"MBR Partition (%s) %lu",
                 p->mbr_type==0x76u?"RDB":mbr_role(p),(unsigned long)p->mbr_slot);
    request->emit(request->context,line);
    return 1;
}

int dolly_inventory_diagnostic_details(const DollyInventoryPartitionText *request) {
    if(!request || !request->partition || !request->emit)return 0;
    const DollyNativePartition *p=request->partition;
    DollyInventoryLine emit=request->emit;
    void *context=request->context;
    char line[DOLLY_INVENTORY_DETAIL_BYTES];
    snprintf(line,sizeof(line),"Partition: %s",p->label);
    emit(context,line);
    if(p->is_rdb) {
        if(p->outside_media) {
            emit(context,"Outside capacity reported by driver");
            char last[21];
            dolly_format_decimal(last,(p->start_bytes+p->length_bytes)/512u-1u);
            snprintf(line,sizeof(line),"Last LBA: %s",last);
            emit(context,line);
        }
        if(p->dos_type_present) {
            char ascii[17];
            dos_type_ascii(ascii,p->dos_type);
            snprintf(line,sizeof(line),"DosType: 0x%08lx  %s",(unsigned long)p->dos_type,ascii);
        } else strcpy(line,"DosType: unavailable");
        emit(context,line);
        emit(context,p->dos_type_present?
                  rdb_filesystem_name(p->dos_type):"Filesystem type unavailable");
        if(p->boot_priority_present)
            snprintf(line,sizeof(line),"BootPri: %ld",(long)p->boot_priority);
        else strcpy(line,"BootPri: unavailable");
        emit(context,line);
        snprintf(line,sizeof(line),"Bootable: %s | Automount: %s",
                p->rdb_bootable?"Yes":"No",p->rdb_automount?"Yes":"No");
        emit(context,line);
        if(p->max_transfer_present)
            snprintf(line,sizeof(line),"MaxTransfer: 0x%08lx",
                    (unsigned long)p->max_transfer);
        else strcpy(line,"MaxTransfer: unavailable");
        emit(context,line);
        if(p->dma_mask_present)
            snprintf(line,sizeof(line),"Mask: 0x%08lx",(unsigned long)p->dma_mask);
        else strcpy(line,"Mask: unavailable");
        emit(context,line);
        snprintf(line,sizeof(line),"FS block: %lu B, SPB: %lu",
                (unsigned long)p->fs_block_bytes,
                (unsigned long)p->sectors_per_block);
        emit(context,line);
        snprintf(line,sizeof(line),"Cylinders: %lu - %lu",
                (unsigned long)p->low_cyl,
                (unsigned long)p->high_cyl);
        emit(context,line);
    } else {
        unsigned long first=(unsigned long)(p->start_bytes/512u);
        unsigned long count=(unsigned long)(p->length_bytes/512u);
        snprintf(line,sizeof(line),"Role: %s | Active: %s",mbr_role(p),p->mbr_active?"Yes":"No");
        emit(context,line);
        snprintf(line,sizeof(line),"Type 0x%02lx: %s",(unsigned long)p->mbr_type,
                mbr_type_name(p->mbr_type));
        emit(context,line);
        snprintf(line,sizeof(line),"First LBA: %lu",first);
        emit(context,line);
        snprintf(line,sizeof(line),"Last LBA: %lu",first+(count-1u));
        emit(context,line);
        snprintf(line,sizeof(line),"Sectors: %lu",count);
        emit(context,line);
        emit(context,p->mbr_container?
                  "Contents not scanned":"Type declared by MBR");
    }
    if(p->length_bytes<1048576u)
        snprintf(line,sizeof(line),"Size: %lu B",(unsigned long)p->length_bytes);
    else
        snprintf(line,sizeof(line),"Size: %lu MiB",
                (unsigned long)(p->length_bytes/1048576u));
    emit(context,line);
    return 1;
}
