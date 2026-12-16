#include "dolly_dos_args.h"
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "dolly_dly_reader.h"
#include "dolly_dly_writer.h"
#include "dolly_apple_media.h"
#include "dolly_hfs_audit.h"
#include "dolly_hfs_plus.h"
#include "dolly_hfs_plus_catalog.h"
#include "dolly_hfs_standard_layout.h"
#include "dolly_hfs_standard_writer.h"
#include "dolly_mac_system.h"
#include "dolly_ffs_analyze.h"
#include "dolly_unformat_snapshot.h"
#include <time.h>
#include "dolly_allocation_probe.h"
#include "dolly_sfs_live_census.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <share.h>
#include <windows.h>
#include <winioctl.h>
#include <bcrypt.h>
#else
#include <unistd.h>
#include <sys/file.h>
#endif

enum { SECTOR = 512, BATCH = 16384, PATH_CAP = 4096, DEFAULT_PART = 524288 };

static const char *name_start(const char *path) {
    const char *name=path;
    while(*path) {
        if(*path=='/'
#ifdef _WIN32
           || *path=='\\' || *path==':'
#endif
          )name=path+1;
        ++path;
    }
    return name;
}

static int member_name(char path[PATH_CAP],const char *prefix,size_t length,uint32_t index) {
    int count;
    if(length>=PATH_CAP)return 0;
    memcpy(path,prefix,length);
    count=index?snprintf(path+length,PATH_CAP-length,".%03" PRIu32,index):
                snprintf(path+length,PATH_CAP-length,".dly");
    return count>0 && (size_t)count<PATH_CAP-length;
}

static FILE *open_new_file(const char *path,int readback) {
    int fd;
    FILE *file;
#ifdef _WIN32
    fd=_open(path,(readback?_O_RDWR:_O_WRONLY)|_O_CREAT|_O_EXCL|_O_BINARY,_S_IREAD|_S_IWRITE);
    if(fd<0)return NULL;
    file=_fdopen(fd,readback?"w+b":"wb");
    if(!file)_close(fd);
#else
    fd=open(path,(readback?O_RDWR:O_WRONLY)|O_CREAT|O_EXCL,0666);
    if(fd<0)return NULL;
    file=fdopen(fd,readback?"w+b":"wb");
    if(!file)close(fd);
#endif
    if(!file)remove(path);
    return file;
}

static FILE *new_file(const char *path) {
    return open_new_file(path,0);
}

static int enable_sparse(FILE *file) {
#ifdef _WIN32
    HANDLE handle=(HANDLE)_get_osfhandle(_fileno(file));
    DWORD bytes;
    return handle!=INVALID_HANDLE_VALUE &&
           DeviceIoControl(handle,FSCTL_SET_SPARSE,NULL,0,NULL,0,&bytes,NULL)!=0;
#else
    /* Unwritten extents read as zero on POSIX. Physical allocation
     * still depends on the destination filesystem. */
    (void)file;
    return 1;
#endif
}

static int seek_sparse(FILE *file,uint64_t position) {
    if(position>INT64_MAX)return 0;
#ifdef _WIN32
    return _fseeki64(file,(int64_t)position,SEEK_SET)==0;
#else
    return (uint64_t)(off_t)position==position &&
           fseeko(file,(off_t)position,SEEK_SET)==0;
#endif
}

static int make_directory(const char *path) {
#ifdef _WIN32
    return _mkdir(path)==0;
#else
    return mkdir(path,0777)==0;
#endif
}

static void remove_directory(const char *path) {
#ifdef _WIN32
    (void)_rmdir(path);
#else
    (void)rmdir(path);
#endif
}

static int new_set_id(uint64_t *id) {
#ifdef _WIN32
    return BCryptGenRandom(NULL,(PUCHAR)id,sizeof(*id),BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0 && *id;
#else
    FILE *random=fopen("/dev/urandom","rb");
    int ok;
    if(!random)return 0;
    ok=fread(id,1,sizeof(*id),random)==sizeof(*id) && *id;
    fclose(random);
    return ok;
#endif
}

static int write_bytes(void *context,const void *data,size_t bytes) {
    return fwrite(data,1,bytes,(FILE *)context)==bytes;
}

static int seek_output(void *context,uint32_t offset) {
    /* The DOLY writer bounds every part to the signed 32-bit range. */
    return fseek((FILE *)context,(long)offset,SEEK_SET)==0;
}

static int split(const char *input,const char *directory,uint32_t per_part,int fast) {
    char prefix[PATH_CAP],path[PATH_CAP];
    const char *name=name_start(input),*dot=strrchr(name,'.');
    const size_t stem=dot && dot!=name?(size_t)(dot-name):strlen(name);
    DollyBlockSource *source=NULL;
    DollyDlySetInfo set={0};
    unsigned char buffer[BATCH],packed[BATCH];
    uint64_t bytes,parts,offset=0;
    uint32_t made=0;
    int length,ok=0;
    length=snprintf(prefix,sizeof(prefix),"%s/%.*s",directory,
                    (int)(stem<PATH_CAP?stem:0),name);
    if(!stem || stem>=PATH_CAP || length<0 || (size_t)length>=sizeof(prefix)) {
        fprintf(stderr,"Output path is too long or missing a filename.\n");
        return 0;
    }
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open input: %s\n",input);
        return 0;
    }
    bytes=dolly_block_size(source);
    if(!bytes || bytes%SECTOR) {
        fprintf(stderr,"Input must be a nonempty RAW/HDF with whole 512-byte sectors.\n");
        goto done;
    }
    if(bytes>=12u && dolly_block_read(source,0,buffer,12).status==DOLLY_BLOCK_OK &&
       !memcmp(buffer,"FORM",4) && !memcmp(buffer+8,"DOLY",4)) {
        fprintf(stderr,"Input is IFF DOLY. Decode it with join before splitting.\n");
        goto done;
    }
    set.sectors=bytes/SECTOR;
    parts=(set.sectors-1u)/per_part+1u;
    if(parts>UINT32_MAX || !member_name(path,prefix,(size_t)length,(uint32_t)(parts-1u))) {
        fprintf(stderr,"Too many parts or output path too long.\n");
        goto done;
    }
    set.parts=(uint32_t)parts;
    set.sectors_per_part=per_part;
    set.sector_bytes=SECTOR;
    if((parts>1 && !new_set_id(&set.set_id)) || !make_directory(directory)) {
        fprintf(stderr,"Cannot create a new output directory or set identifier: %s\n",directory);
        goto done;
    }
    while(made<set.parts) {
        DollyDlyWriter writer;
        uint64_t sectors=(bytes-offset)/SECTOR,remaining;
        FILE *file;
        int part_ok;
        if(sectors>per_part)sectors=per_part;
        remaining=sectors*SECTOR;
        if(!member_name(path,prefix,(size_t)length,made) || !(file=new_file(path)))break;
        ++made;
        set.part=made;
        part_ok=dolly_dly_init(&writer,offset/SECTOR,sectors,SECTOR,BATCH) &&
            (!fast || dolly_dly_compress(&writer,DOLLY_DLY_PACKBITS,packed,NULL,seek_output)) &&
            (set.parts>1?dolly_dly_begin_set(&writer,write_bytes,file,&set):
                         dolly_dly_begin(&writer,write_bytes,file));
        while(part_ok && remaining) {
            size_t chunk=remaining>BATCH?BATCH:(size_t)remaining;
            part_ok=dolly_block_read(source,offset,buffer,chunk).status==DOLLY_BLOCK_OK &&
                    dolly_dly_append(&writer,buffer,chunk);
            offset+=chunk;
            remaining-=chunk;
        }
        part_ok=part_ok && dolly_dly_finish(&writer);
        if(fclose(file)!=0 || !part_ok)break;
        if(made==set.parts)ok=1;
    }
    if(!ok) {
        fprintf(stderr,"Split failed near %s. Removing incomplete output.\n",path);
        while(made) {
            if(member_name(path,prefix,(size_t)length,--made) && remove(path)!=0)
                fprintf(stderr,"Could not remove %s\n",path);
        }
        remove_directory(directory);
    } else printf("Created %" PRIu32 " IFF DOLY file(s), %" PRIu64 " sectors.\n",set.parts,set.sectors);
done:
    dolly_block_close(source);
    return ok;
}

static int equal_set(const DollyDlySetInfo *first,const DollyDlySetInfo *next,uint32_t index) {
    return first->set_id==next->set_id && next->part==index+1u &&
           first->first_lba==next->first_lba && first->sectors==next->sectors &&
           first->parts==next->parts && first->sector_bytes==next->sector_bytes &&
           first->sectors_per_part==next->sectors_per_part;
}

static int legacy_member_name(char path[PATH_CAP],const char *first,uint32_t index) {
    size_t directory=(size_t)(name_start(first)-first);
    int count;
    if(directory>=PATH_CAP)return 0;
    memcpy(path,first,directory);
    count=snprintf(path+directory,PATH_CAP-directory,"part%08" PRIX32 ".dly",index+1u);
    return count>0 && (size_t)count<PATH_CAP-directory;
}

static int decode(const char *first,const char *destination,int sparse) {
    static const unsigned char zero[BATCH];
    unsigned char prefix[DOLLY_DLY_GEOM_END+DOLLY_DLY_NUMBERED_MSET_BYTES];
    unsigned char buffer[BATCH];
    char path[PATH_CAP];
    const char *dot=strrchr(name_start(first),'.');
    size_t stem=dot?(size_t)(dot-first):strlen(first);
    DollyDlySetInfo set={0};
    DollyBlockSource *container=NULL,*decoded=NULL;
    FILE *output=NULL;
    const char *filename=first;
    uint64_t total=0;
    uint32_t index=0;
    int ok=0,unwritten=0;
    do {
        DollyDlyImageInfo info;
        DollyDlySetInfo metadata;
        uint64_t offset=0,bytes;
        size_t header;
        int manifest;
        if(dolly_block_open_file(filename,&container)!=DOLLY_BLOCK_OK)goto done;
        bytes=dolly_block_size(container);
        header=bytes<sizeof(prefix)?(size_t)bytes:sizeof(prefix);
        if(dolly_block_read(container,0,prefix,header).status!=DOLLY_BLOCK_OK)goto done;
        manifest=header>=DOLLY_DLY_GEOM_END+4u && !memcmp(prefix+DOLLY_DLY_GEOM_END,"MSET",4);
        if(manifest && dolly_dly_set_unpack(prefix,header,&metadata)!=DOLLY_BLOCK_OK)goto done;
        if(!index && manifest) {
            if(metadata.part>1u) {
                fprintf(stderr,"Select the first part, not part %" PRIu32 "/%" PRIu32 ".\n",
                        metadata.part,metadata.parts);
                goto done;
            }
            set=metadata;
        } else if(set.part && (!manifest || !equal_set(&set,&metadata,index)))goto done;
        if(dolly_dly_open(container,&decoded,&info)!=DOLLY_BLOCK_OK)goto done;
        container=NULL;
        if(set.parts && !dolly_dly_set_matches(&set,index,&info))goto done;
        if(!index && destination) {
            output=new_file(destination);
            if(!output) {
                fprintf(stderr,"Cannot create new output (existing files are protected): %s\n",destination);
                goto done;
            }
            if(sparse && !enable_sparse(output)) {
                fprintf(stderr,"Cannot enable sparse output on this filesystem: %s\n",destination);
                goto done;
            }
        }
        bytes=dolly_block_size(decoded);
        while(offset<bytes) {
            size_t chunk=bytes-offset>BATCH?BATCH:(size_t)(bytes-offset);
            if(dolly_block_read(decoded,offset,buffer,chunk).status!=DOLLY_BLOCK_OK)goto done;
            if(output) {
                if(sparse && !memcmp(buffer,zero,chunk)) {
                    unwritten=1;
                } else {
                    if((unwritten && !seek_sparse(output,total+offset)) ||
                       !write_bytes(output,buffer,chunk))goto done;
                    unwritten=0;
                }
            }
            offset+=chunk;
        }
        total+=bytes;
        dolly_block_close(decoded);
        decoded=NULL;
        ++index;
        if(index<set.parts) {
            if(!(set.part?member_name(path,first,stem,index):legacy_member_name(path,first,index)))
                goto done;
            filename=path;
        }
    } while(index<set.parts);
    /* Seeking alone does not extend a file ending in an unwritten extent. */
    if(unwritten && (!seek_sparse(output,total-1u) || fputc(0,output)==EOF))goto done;
    ok=1;
done:
    dolly_block_close(decoded);
    dolly_block_close(container);
    if(output) {
        if(fclose(output)!=0)ok=0;
        if(!ok && remove(destination)!=0)fprintf(stderr,"Could not remove %s\n",destination);
    }
    if(ok)printf("Verified %" PRIu64 " bytes in %" PRIu32 " file(s).\n",total,index);
    else fprintf(stderr,"Could not verify or decode: %s\n",filename);
    return ok;
}

static int resize_partition(const char *input,const char *destination,uint64_t start,
                            uint64_t length,uint64_t target,uint32_t reserved,
                            uint32_t block_bytes) {
    DollyBlockSource *source=NULL,*resized=NULL,*result=NULL;
    FILE *output=NULL;
    unsigned char buffer[BATCH],zero[BATCH]={0};
    DollyFfsReport plan,verified;
    int created=0,ok=0;
    const char *error="Cannot open or analyze the source FFS partition.";
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK)goto done;
    if(start>dolly_block_size(source) || length>dolly_block_size(source)-start) {
        error="The source partition extent exceeds the file.";
        goto done;
    }
    error=dolly_ffs_open_resized_source(source,start,length,block_bytes,reserved,target,1,&plan,&resized);
    if(error)goto done;
    if(plan.shrink_payload_blocks || plan.shrink_file_list_blocks || plan.shrink_file_headers ||
       plan.shrink_directory_headers || plan.shrink_auxiliary_blocks) {
        error="Cannot read the complete relocated OFS/FFS source projection.";
        for(uint64_t off=0;off<target;) {
            size_t n=target-off<BATCH?(size_t)(target-off):BATCH;
            if(dolly_block_read(resized,off,buffer,n).status!=DOLLY_BLOCK_OK)goto done;
            off+=n;
        }
    }
    error="Cannot create a new destination. Existing files are protected.";
    output=new_file(destination);
    if(!output)goto done;
    created=1;
    error="Cannot allocate or copy the destination image.";
    int sparse=enable_sparse(output);
    if(!seek_sparse(output,target-1u) || fputc(0,output)==EOF)goto done;
    for(uint64_t offset=0;offset<target;) {
        size_t chunk=target-offset>BATCH?BATCH:(size_t)(target-offset);
        if(dolly_block_read(resized,offset,buffer,chunk).status!=DOLLY_BLOCK_OK ||
           ((!sparse || memcmp(buffer,zero,chunk)) &&
            (!seek_sparse(output,offset) || !write_bytes(output,buffer,chunk))))goto done;
        offset+=chunk;
    }
    error="Cannot close the resized image.";
    int close_status=fclose(output);
    output=NULL;
    if(close_status)goto done;

    error="Cannot reopen or validate the resized image.";
    if(dolly_block_open_file(destination,&result)!=DOLLY_BLOCK_OK ||
       dolly_block_size(result)!=target)goto done;
    error=dolly_ffs_analyze(result,0,target,block_bytes,reserved,plan.dos_type,target,&verified);
    if(error)goto done;
    error="The resized image does not match the planned root or allocation.";
    uint64_t expected_root=plan.grow_added_blocks?plan.grow_root_block:plan.shrink_root_block;
    uint64_t expected_free=plan.grow_added_blocks?plan.grow_preview_free:plan.shrink_preview_free;
    if(verified.root_block!=expected_root || verified.blocks-verified.used!=expected_free)goto done;
    if(plan.shrink_payload_blocks || plan.shrink_file_list_blocks || plan.shrink_file_headers || plan.shrink_directory_headers || plan.shrink_auxiliary_blocks) {
        error="Relocated image readback differs from the planned projection.";
        for(uint64_t off=0;off<target;) {
            size_t n=target-off<BATCH?(size_t)(target-off):BATCH;
            if(dolly_block_read(resized,off,buffer,n).status!=DOLLY_BLOCK_OK ||
               dolly_block_read(result,off,zero,n).status!=DOLLY_BLOCK_OK ||
               memcmp(buffer,zero,n))goto done;
            off+=n;
        }
        if(plan.shrink_payload_blocks)
            printf("Relocated %" PRIu32 " verified file data blocks.\n",plan.shrink_payload_blocks);
        if(plan.shrink_file_list_blocks)
            printf("Relocated %" PRIu32 " verified file-list extensions.\n",plan.shrink_file_list_blocks);
        if(plan.shrink_file_headers)
            printf("Relocated %" PRIu32 " verified file headers.\n",plan.shrink_file_headers);
        if(plan.shrink_directory_headers)
            printf("Relocated %" PRIu32 " verified directory headers.\n",plan.shrink_directory_headers);
        if(plan.shrink_auxiliary_blocks)
            printf("Relocated %" PRIu32 " verified cache/comment blocks.\n",plan.shrink_auxiliary_blocks);
    }
    printf("Verified resized FFS partition: %" PRIu64 " blocks, root %" PRIu64
           ", %" PRIu64 " free blocks.\n",verified.blocks,verified.root_block,expected_free);
    ok=1;
done:
    dolly_block_close(result);
    dolly_block_close(resized);
    dolly_block_close(source);
    if(output)fclose(output);
    if(!ok) {
        fprintf(stderr,"%s\n",error);
        if(created && remove(destination)!=0)fprintf(stderr,"Could not remove %s\n",destination);
    }
    return ok;
}

static int read_sfs_geometry(DollyBlockSource *source,uint64_t start,uint32_t *type,uint32_t *width) {
    unsigned char root[56];
    if(dolly_block_read(source,start,root,sizeof(root)).status!=DOLLY_BLOCK_OK ||
       memcmp(root,"SFS",3) || (root[3]!=0 && root[3]!=2) || root[52] || root[53])return 0;
    *type=0x53465300u+root[3];
    *width=(uint32_t)root[54]*256u+root[55];
    return 1;
}

static const char *compare_image_range(DollyBlockSource *source,DollyBlockSource *working,
    uint64_t start,uint64_t end,char diagnostic[128]) {
    unsigned char original[BATCH],copy[BATCH];
    for(uint64_t at=start;at<end;) {
        size_t bytes=end-at>BATCH?BATCH:(size_t)(end-at);
        if(dolly_block_read(source,at,original,bytes).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(working,at,copy,bytes).status!=DOLLY_BLOCK_OK) {
            snprintf(diagnostic,128,"Cannot read both images outside the SFS partition at LBA %" PRIu64 ".",
                     at/SECTOR);
            return diagnostic;
        }
        if(memcmp(original,copy,bytes)) {
            size_t i=0;
            while(original[i]==copy[i])++i;
            snprintf(diagnostic,128,"Working image changed outside the SFS partition at LBA %" PRIu64
                     " (byte %" PRIu64 ").",(at+i)/SECTOR,at+i);
            return diagnostic;
        }
        at+=bytes;
    }
    return NULL;
}

static int write_raw_range(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                           const char *destination,int verify);

static int resize_flat_pfs(const char *input,const char *destination,uint64_t target) {
    DollyBlockSource *source=NULL,*view=NULL;
    DollyPfs3ResizeReport plan;
    const char *error="Cannot open the flat PFS/3 image.";
    int ok=0;
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK)goto done;
    const uint64_t length=dolly_block_size(source);
    error=dolly_pfs3_resize_preview(source,0,length,target,&plan,NULL);
    if(error)goto done;
    error="The input needs valid stored PFS/3 geometry beginning at cylinder 0.";
    if(!(plan.issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY) ||
       !plan.stored_geometry_valid || plan.stored_low_cyl)goto done;
    const uint64_t cylinder=(uint64_t)plan.stored_heads*plan.stored_blocks_per_track;
    const uint64_t sectors=target/SECTOR;
    error="The target size must be a whole number of cylinders in the stored PFS/3 geometry.";
    if(sectors<cylinder || sectors%cylinder || sectors/cylinder>UINT32_MAX)goto done;
    const DollyPfs3RdbGeometry from={0,plan.stored_heads,plan.stored_blocks_per_track,0,plan.stored_high_cyl};
    DollyPfs3RdbGeometry to=from;
    to.high_cyl=(uint32_t)(sectors/cylinder-1u);
    error=dolly_pfs3_preview_rdb_resize(source,0,length,target,&from,&to,&plan,&view,NULL);
    if(error)goto done;
    if(destination) {
        ok=write_raw_range(view,0,target,destination,1);
        if(ok)printf("Verified flat PFS/3 image: %" PRIu64 " sectors, HighCyl %" PRIu32 ".\n",
                     sectors,to.high_cyl);
    } else {
        printf("Flat PFS/3 resize preview: %" PRIu64 " -> %" PRIu64 " sectors.\n"
               "HighCyl: %" PRIu32 " -> %" PRIu32 ". Free blocks after resize: %" PRIu32 ".\n"
               "Bitmap pages: %" PRIu32 " -> %" PRIu32 ".\n",
               length/SECTOR,sectors,from.high_cyl,to.high_cyl,plan.destination_free,
               plan.source_bitmap_pages,plan.destination_bitmap_pages);
        ok=1;
    }
done:
    if(error)fprintf(stderr,"%s\n",error);
    dolly_block_close(view);
    dolly_block_close(source);
    return ok;
}

static int check_sfs_purge(const char *source_path,const char *working_path,const char *output_path,
                           uint64_t start,uint64_t length,uint64_t target,uint64_t destination_start) {
    DollyBlockSource *source=NULL,*working=NULL,*resized=NULL;
    DollySfsResizeReport report;
    uint32_t released=0;
    uint32_t type,width;
    int ok=0;
    char diagnostic[128];
    const char *error="Cannot open both SFS images for reading.";
    if(dolly_block_open_file(source_path,&source)!=DOLLY_BLOCK_OK ||
       dolly_block_open_file(working_path,&working)!=DOLLY_BLOCK_OK)goto done;
    const uint64_t bytes=dolly_block_size(source);
    const int flat=dolly_block_size(working)==length;
    error="The source and working images have different lengths and the working image is not partition-sized.";
    if(!flat && bytes!=dolly_block_size(working))goto done;
    error="The SFS partition extent exceeds the raw image or the image is not sector aligned.";
    if(bytes%SECTOR || start>bytes || length>bytes-start)goto done;
    error="Cannot identify the SFS root at the selected source sector.";
    if(!read_sfs_geometry(source,start,&type,&width))goto done;
    error=dolly_sfs_open_purged_source(source,working,start,start,length,destination_start,target,
                                      type,width,&report,&released,&resized);
    if(!flat && !error)error=compare_image_range(source,working,0,start,diagnostic);
    if(!flat && !error)error=compare_image_range(source,working,start+length,bytes,diagnostic);
    if(error)goto done;
    if(output_path) {
        if(!write_raw_range(resized,0,target,output_path,1))goto done;
        printf("Verified resized SFS partition: %" PRIu64 " sectors, start LBA %" PRIu64 ".\n",
               target/SECTOR,destination_start/SECTOR);
    }
    printf("Verified SFS working copy: %" PRIu32 " blocks freed (%" PRIu64 " bytes).\n"
           "Staged shrink: %" PRIu32 " blocks, %" PRIu32 " free, %" PRIu32 " bytes per block.\n",
           released,(uint64_t)released*width,report.allocation.blocks,
           report.allocation.blocks-report.allocation.occupied,width);
    ok=1;
done:
    if(error)fprintf(stderr,"%s\n",error);
    dolly_block_close(resized);
    dolly_block_close(working);
    dolly_block_close(source);
    return ok;
}

static int parse_decimal(const char *text,uint64_t limit,uint64_t *value) {
    char *end;
    if(*text<'0' || *text>'9')return 0;
    errno=0;
    uintmax_t number=strtoumax(text,&end,10);
    if(errno || *end || number>limit)return 0;
    *value=(uint64_t)number;
    return 1;
}

static int parse_sectors(const char *text,uint64_t *value) {
    if(!parse_decimal(text,UINT64_MAX/SECTOR,value))return 0;
    *value*=SECTOR;
    return 1;
}

static int verify_raw_range(FILE *output,DollyBlockSource *source,uint64_t start,uint64_t bytes,
                             unsigned char *buffer) {
    unsigned char actual[BATCH];
    if(fflush(output)!=0 || !seek_sparse(output,0))return 0;
    for(uint64_t offset=0;offset<bytes;) {
        size_t chunk=bytes-offset>BATCH?BATCH:(size_t)(bytes-offset);
        if(dolly_block_read(source,start+offset,buffer,chunk).status!=DOLLY_BLOCK_OK ||
           fread(actual,1,chunk,output)!=chunk || memcmp(buffer,actual,chunk))return 0;
        offset+=chunk;
    }
    return fgetc(output)==EOF && !ferror(output);
}

static int write_raw_range(DollyBlockSource *source,uint64_t start,uint64_t bytes,const char *destination,
                           int verify) {
    FILE *output=open_new_file(destination,verify);
    unsigned char buffer[BATCH];
    uint64_t copied=0;
    if(!output) {
        fprintf(stderr,"Cannot create a new destination. Existing files are protected.\n");
        return 0;
    }
    while(copied<bytes) {
        size_t chunk=bytes-copied>BATCH?BATCH:(size_t)(bytes-copied);
        if(dolly_block_read(source,start+copied,buffer,chunk).status!=DOLLY_BLOCK_OK ||
           !write_bytes(output,buffer,chunk))break;
        copied+=chunk;
    }
    int complete=copied==bytes;
    if(complete && verify && !verify_raw_range(output,source,start,bytes,buffer)) {
        fprintf(stderr,"The raw image failed read-back verification.\n");
        complete=0;
    }
    if(fclose(output)==0 && complete)return 1;
    if(copied!=bytes || complete)fprintf(stderr,"Writing the raw image failed.\n");
    if(remove(destination)!=0)fprintf(stderr,"Could not remove %s\n",destination);
    return 0;
}

static void print_sfs_recycle_file(const DollySfsRecycleFile *file,void *context) {
    (void)context;
    fputs("Recycle file \"",stdout);
    for(const unsigned char *ch=(const unsigned char *)file->name;*ch;++ch) {
        if(*ch=='"' || *ch=='\\')printf("\\%c",*ch);
        else if(*ch>=127u)printf("\\x%02X",(unsigned)*ch);
        else putchar(*ch);
    }
    printf("\": %" PRIu64 " bytes, %" PRIu32 " allocated blocks, %" PRIu32
           " at or beyond the new end root.\n",file->bytes,file->allocated_blocks,file->tail_blocks);
}

static int prepare_sfs_purge(const char *source_path,const char *working_path,
                             uint64_t start,uint64_t length,uint64_t target,int flat) {
    DollyBlockSource *source=NULL,*partition=NULL;
    DollySfsResizeReport report;
    uint32_t type,width;
    int ok=0;
    const char *error="Cannot open the SFS source image for reading.";
    if(dolly_block_open_file(source_path,&source)!=DOLLY_BLOCK_OK)goto done;
    uint64_t bytes=dolly_block_size(source);
    error="Cannot identify an SFS partition in the selected raw image.";
    if(bytes%SECTOR || !read_sfs_geometry(source,start,&type,&width))goto done;
    error=dolly_sfs_plan_purge(source,start,length,target,type,width,&report,print_sfs_recycle_file,NULL);
    if(error)goto done;
    printf("Recycle bin: %" PRIu32 " files, %" PRIu64 " allocated bytes.\n"
           "Verified recycled data at the proposed end: %" PRIu32 " blocks.\n"
           "Projected minimum with other allocations fixed: %" PRIu64 " bytes.\n",
           report.recycled_files,(uint64_t)report.recycled_blocks*width,report.recycled_tail_blocks,
           (uint64_t)report.placement_minimum_without_recycled*width);
    if(flat) {
        error=dolly_sfs_open_relocated_source(source,start,length,start,0,type,width,&partition);
        if(error)goto done;
        bytes=length;
    }
    ok=write_raw_range(flat?partition:source,0,bytes,working_path,1);
    if(ok)printf("Verified %sworking image: %" PRIu64 " bytes. The recycle bin is intact.\n",
                 flat?"flat partition ":"",bytes);
done:
    if(error)fprintf(stderr,"%s\n",error);
    dolly_block_close(partition);
    dolly_block_close(source);
    return ok;
}

static int export_apple(const char *input,const char *destination,int whole,uint32_t entry) {
    DollyBlockSource *source=NULL;
    DollyAppleMap map;
    uint64_t start=0,bytes;
    int ok=0;
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open the Apple disk image.\n");
        return 0;
    }
    bytes=dolly_block_size(source);
    DollyAppleMedia media=dolly_apple_media_inspect(source,0,bytes,whole?NULL:&map);
    if(media!=DOLLY_APPLE_APM) {
        fprintf(stderr,"Expected an Apple Partition Map disk. Detected %s.\n",
                dolly_apple_media_name(media));
        goto done;
    }
    if(!whole) {
        const DollyAppleVolume *selection=NULL;
        for(unsigned i=0;i<map.count;++i) {
            if(map.volumes[i].entry==entry || (!entry && map.count==1u))
                selection=&map.volumes[i];
        }
        if(!selection) {
            if(!map.count)fprintf(stderr,"No recognized HFS-family volumes.\n");
            else {
                fprintf(stderr,"Select an APM entry number:\n");
                for(unsigned i=0;i<map.count;++i) {
                    const DollyAppleVolume *v=&map.volumes[i];
                    fprintf(stderr,"  %" PRIu32 "  %s  %s  (%" PRIu64 " bytes)\n",
                            v->entry,v->name,dolly_apple_media_name(v->media),v->bytes);
                }
            }
            goto done;
        }
        if(!dolly_shapeshifter_file_fits(selection->partition_bytes)) {
            fprintf(stderr,"The selected Macintosh partition is 2 GiB or larger.\n");
            goto done;
        }
        start=selection->offset;
        bytes=selection->bytes;
    }
    if(!dolly_shapeshifter_file_fits(bytes)) {
        fprintf(stderr,"ShapeShifter export requires one RAW file smaller than 2 GiB.\n");
        goto done;
    }
    ok=write_raw_range(source,start,bytes,destination,0);
done:
    dolly_block_close(source);
    if(ok)printf("Exported %" PRIu64 " bytes from sector %" PRIu64 ".\n",bytes,start/SECTOR);
    return ok;
}

static int import_apple(const char *input,const char *driver_path,const char *destination) {
    DollyBlockSource *volume=NULL,*driver=NULL,*disk=NULL;
    const char *error="Cannot open the FileDisk or driver template.";
    int ok=0;
    if(dolly_block_open_file(input,&volume)!=DOLLY_BLOCK_OK ||
       dolly_block_open_file(driver_path,&driver)!=DOLLY_BLOCK_OK)goto done;
    error=dolly_apple_disk_from_filedisk(volume,driver,&disk);
    if(error)goto done;
    uint64_t bytes=dolly_block_size(disk);
    if(!dolly_shapeshifter_file_fits(bytes)) {
        error="The assembled disk exceeds the single RAW file limit of 2 GiB minus one sector.";
        goto done;
    }
    if(dolly_apple_media_probe(disk,0,bytes)!=DOLLY_APPLE_APM) {
        error="The generated Apple disk layout failed verification.";
        goto done;
    }
    ok=write_raw_range(disk,0,bytes,destination,0);
    if(ok)printf("Created Apple disk of %" PRIu64 " bytes.\n",bytes);
done:
    if(error)fprintf(stderr,"%s\n",error);
    dolly_block_close(disk);
    dolly_block_close(driver);
    dolly_block_close(volume);
    return ok;
}

static int inspect_mac_system(const char *path,uint64_t start,uint64_t bytes) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK)return 1;
    if(!bytes)bytes=dolly_block_size(source);
    DollyAppleMedia media=dolly_apple_media_probe(source,start,bytes);
    DollyMacSystem system=dolly_mac_system_probe(source,start,bytes,media);
    dolly_block_close(source);
    if(system.status==DOLLY_MAC_SYSTEM_VERSION_FOUND) {
        printf("Classic Mac OS %u.%u",system.major,system.minor);
        if(system.patch)printf(".%u",system.patch);
        puts(dolly_mac_system_newer_than_81(system)?
             ": will not boot in ShapeShifter (maximum 8.1).":
             ": within ShapeShifter's upper version limit (boot not verified).");
        return 0;
    }
    puts(system.status==DOLLY_MAC_SYSTEM_NO_BLESSED_FOLDER?
         "No blessed Classic System Folder found.":"Mac OS version could not be verified.");
    return 1;
}

static int inspect_hfs_plus_catalog(const char *path,uint64_t start,uint64_t bytes,int ownership,int omissions) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK)return 1;
    if(!bytes)bytes=dolly_block_size(source);
    DollyHfsPlusHeaders headers;
    DollyHfsPlusCatalogReport report;
    DollyHfsPlusLossReview *losses=omissions?calloc(1,sizeof(*losses)):NULL;
    if(omissions && !losses) {
        dolly_block_close(source);
        return 1;
    }
    uint32_t bad_id=0;
    const char *why=dolly_hfs_plus_read_conversion_headers(source,start,bytes,&headers);
    if(!why)why=dolly_hfs_plus_inspect_catalog(source,start,bytes,ownership,&report,&bad_id,losses);
    dolly_block_close(source);
    if(why) {
        if(bad_id)fprintf(stderr,"Catalog ID %" PRIu32 ": ",bad_id);
        fprintf(stderr,"%s\n",why);
        free(losses);
        return 1;
    }
    printf("Catalog of %s: %" PRIu32 " files, %" PRIu32 " directories.\n",
           report.volume_name,report.files,report.folders);
    printf("Data: %" PRIu64 " bytes; resource forks: %" PRIu64 " bytes in %" PRIu32 " files.\n",
           report.data_bytes,report.resource_bytes,report.files_with_resources);
    if(report.classic_folder)
        printf("Classic System Folder candidate: %s (CNID %" PRIu32 ").\n",
               report.classic_name,report.classic_folder);
    else puts("No Classic blessing could be verified in the volume headers.");
    if(report.ownership_verified) {
        printf("Allocation bitmap: %" PRIu32 " owned, %" PRIu32 " free blocks.\n",
               report.used_blocks,report.free_blocks);
        if(losses && losses->count) {
            puts("Omissions requiring explicit approval before conversion:");
            for(unsigned i=0;i<losses->count;i++) {
                const DollyHfsPlusLoss *row=&losses->items[i];
                const char *what=row->kind==DOLLY_HFS_PLUS_ACL?"access control list":
                    row->kind==DOLLY_HFS_PLUS_FINDER_TAGS?"Finder tags":
                    row->kind==DOLLY_HFS_PLUS_EXTRA_DATES?"extra timestamps":
                    row->kind==DOLLY_HFS_PLUS_BSD_PERMS?"BSD permissions":"Finder comment";
                printf("%s (CNID %" PRIu32 "): %s, %s, %" PRIu32 " bytes.\n",
                       row->path,row->catalog_id,what,row->attribute,row->value_bytes);
            }
            puts("No omissions were approved or performed.");
        }else puts("No extended attributes or extent overflow records in this subset.");
        puts("Read-only preflight; no conversion written and boot not verified.");
    } else puts("Read-only catalog preflight; allocation ownership, attributes and boot are not verified.");
    free(losses);
    return 0;
}

static int plan_hfs_standard(const char *path,uint64_t sectors) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK)return 1;
    const uint64_t bytes=dolly_block_size(source);
    DollyHfsPlusHeaders headers;
    DollyHfsPlusCatalogReport report;
    uint32_t bad_id=0;
    const char *why=dolly_hfs_plus_read_conversion_headers(source,0,bytes,&headers);
    if(!why)why=dolly_hfs_plus_inspect_catalog(source,0,bytes,1,&report,&bad_id,NULL);
    dolly_block_close(source);
    DollyHfsStandardLayout plan={0};
    if(!why)why=dolly_hfs_plan_standard_layout(&report,sectors,&plan);
    if(plan.minimum_filedisk_sectors)
        printf("Minimum FileDisk: %" PRIu32 " sectors (geometry: %" PRIu32 " sectors).\n",
               plan.minimum_filedisk_sectors,plan.minimum_geometry_sectors);
    if(why) {
        if(bad_id)fprintf(stderr,"Catalog ID %" PRIu32 ": ",bad_id);
        fprintf(stderr,"%s\n",why);
        return 1;
    }
    printf("Target: %" PRIu32 " sectors, %" PRIu32 "-byte allocation blocks, %" PRIu32
           " used and %" PRIu32 " free.\n",plan.target_sectors,plan.block_sectors*512u,
           plan.used_blocks,plan.free_blocks);
    printf("Catalog: %" PRIu32 " nodes (%" PRIu32 " leaves), %" PRIu32
           " blocks; overflow tree: %" PRIu32 " block; file forks: %" PRIu32 " blocks.\n",
           plan.catalog_nodes,plan.catalog_leaves,plan.catalog_blocks,plan.overflow_blocks,plan.fork_blocks);
    printf("Bitmap: %" PRIu32 " sectors; allocation starts at sector %" PRIu32
           "; alternate MDB at sector %" PRIu32 ".\n",plan.bitmap_sectors,
           plan.allocation_start_sector,plan.alternate_mdb_sector);
    puts("Read-only layout preview. No conversion was written.");
    return 0;
}

static int inspect_hfs_plus(const char *path,uint64_t start,uint64_t bytes) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open HFS Plus source.\n");
        return 1;
    }
    if(!bytes)bytes=dolly_block_size(source);
    DollyHfsPlusHeaders report;
    const char *why=dolly_hfs_plus_read_conversion_headers(source,start,bytes,&report);
    dolly_block_close(source);
    if(why) {
        fprintf(stderr,"%s\n",why);
        return 1;
    }
    printf("HFS Plus headers: %" PRIu32 " blocks of %" PRIu32 " bytes; %" PRIu32
           " files, %" PRIu32 " folders (recorded counts).\n",report.total_blocks,
           report.allocation_block_bytes,report.files,report.folders);
    printf("Classic System Folder candidate CNID: %" PRIu32 ".\n",report.classic_blessing);
    puts("Header check only; catalog, both forks and conversion eligibility not yet verified.");
    return 0;
}

static int audit_hfs_catalog_graph(const char *path,uint64_t start,uint64_t bytes,int order) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open the HFS source for reading.\n");
        return 1;
    }
    uint32_t bad_cnid=0;
    if(!bytes)bytes=dolly_block_size(source);
    const DollyHfsCatalogGraphStatus result=order?
        dolly_hfs_audit_catalog_order(source,start,bytes,&bad_cnid):
        dolly_hfs_audit_catalog_graph(source,start,bytes,&bad_cnid);
    dolly_block_close(source);
    if(bad_cnid)fprintf(stderr,"CNID %" PRIu32 ": ",bad_cnid);
    const char *description=order && result==DOLLY_HFS_GRAPH_OK?
        "HFS catalog relationships and supported key order verified.":
        dolly_hfs_catalog_graph_description(result);
    fprintf(result==DOLLY_HFS_GRAPH_OK?stdout:stderr,"%s\n",description);
    return result!=DOLLY_HFS_GRAPH_OK;
}

static int audit_hfs_extent_index(const char *path,uint64_t start,uint64_t bytes) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open the HFS source for reading.\n");
        return 1;
    }
    if(!bytes)bytes=dolly_block_size(source);
    const DollyHfsAuditStatus status=dolly_hfs_audit_extent_index(source,start,bytes);
    dolly_block_close(source);
    if(status==DOLLY_HFS_AUDIT_OK)puts("HFS Extents Overflow index and key order verified.");
    else if(status==DOLLY_HFS_AUDIT_ISSUES)fprintf(stderr,"HFS Extents Overflow index or key order is invalid.\n");
    else fprintf(stderr,"HFS Extents Overflow index check incomplete.\n");
    return status!=DOLLY_HFS_AUDIT_OK;
}

static int audit_hfs(const char *path,uint64_t start,uint64_t bytes,int level) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open the HFS source for reading.\n");
        return 1;
    }
    if(!bytes)bytes=dolly_block_size(source);
    DollyHfsAudit report;
    DollyHfsAuditStatus status=level==2?dolly_hfs_audit_ownership(source,start,bytes,&report)
        :level?dolly_hfs_audit_trees(source,start,bytes,&report)
                                   :dolly_hfs_audit(source,start,bytes,&report);
    dolly_block_close(source);
    if(status==DOLLY_HFS_AUDIT_NOT_STANDARD)
        fprintf(stderr,"Expected a flat HFS Standard volume or its exact guest sector range.\n");
    else if(status==DOLLY_HFS_AUDIT_INVALID_SPAN)
        fprintf(stderr,"Invalid HFS volume range.\n");
    else if(status==DOLLY_HFS_AUDIT_READ_ERROR)
        fprintf(stderr,"Could not read HFS metadata.\n");
    else {
        static const struct { unsigned issue; const char *description; } messages[]={
            {DOLLY_HFS_BAD_PRIMARY,"Primary MDB is missing or has invalid geometry."},
            {DOLLY_HFS_BAD_ALTERNATE,"Alternate MDB is missing or has invalid geometry."},
            {DOLLY_HFS_MDB_LAYOUT_DIFFERS,"Primary and alternate MDB geometry differs."},
            {DOLLY_HFS_NOT_CLEANLY_UNMOUNTED,"Volume is not marked cleanly unmounted."},
            {DOLLY_HFS_FREE_COUNT_DIFFERS,"MDB free count differs from the allocation bitmap."},
            {DOLLY_HFS_BAD_INLINE_EXTENTS,"Invalid or overlapping inline metadata extents."},
            {DOLLY_HFS_METADATA_MARKED_FREE,"Inline metadata extent contains a block marked free."},
            {DOLLY_HFS_BAD_EXTENTS_TREE,"Invalid Extents Overflow B-tree structure."},
            {DOLLY_HFS_BAD_CATALOG_TREE,"Invalid Catalog B-tree structure."},
            {DOLLY_HFS_TREE_CHECK_INCOMPLETE,"Tree audit incomplete: metadata cannot support a bounded check."},
            {DOLLY_HFS_OWNERSHIP_INCOMPLETE,"Ownership audit incomplete: unsupported or inconsistent allocation metadata."},
            {DOLLY_HFS_BAD_CATALOG_RECORD,"Invalid Catalog record or file count."},
            {DOLLY_HFS_SHARED_ALLOCATION,"Multiple forks or metadata extents claim the same allocation block."},
            {DOLLY_HFS_CLAIMED_BLOCK_FREE,"A claimed block is marked free in the bitmap."},
            {DOLLY_HFS_UNCLAIMED_ALLOCATION,"An allocated block has no verified owner."},
            {DOLLY_HFS_BAD_OVERFLOW_RECORD,"Missing, duplicate, invalid or unused file extent overflow record."}
        };
        if(report.bitmap_scanned)
            printf("Allocation block: %" PRIu32 " bytes; bitmap: %" PRIu32 " used, %" PRIu32
                   " free; primary MDB: %" PRIu32 " free.\n",report.allocation_block_bytes,
                   report.allocated_blocks,report.free_blocks,report.recorded_free_blocks);
        for(unsigned i=0;i<sizeof(messages)/sizeof(messages[0]);++i)
            if(report.issues & messages[i].issue)puts(messages[i].description);
        if(!report.issues)puts("No issues in the checked HFS metadata.");
        if(level) {
            for(unsigned i=0;i<2;++i)if(report.trees_checked & (1u<<i))
                printf("%s B-tree links and records: %" PRIu32 " leaf records.\n",
                       i?"Catalog":"Extents Overflow",report.tree_leaf_records[i]);
            if(level==2) {
                if(report.ownership_scanned)
                    printf("Allocation claims: %" PRIu32 " files, %" PRIu32 " data blocks, %" PRIu32
                           " resource blocks; %" PRIu32 " unclaimed, %" PRIu32 " claimed but free.\n",
                           report.catalog_files,report.data_blocks,report.resource_blocks,
                           report.unclaimed_blocks,report.claimed_free_blocks);
                if(report.ownership_scanned && report.overflow_records_matched)
                    printf("Matched %" PRIu32 " Extents Overflow records.\n",report.overflow_records_matched);
                puts("Read-only ownership audit; catalog relationships and key ordering were not validated.");
            }else puts("Read-only structural audit; key order, record contents and file ownership were not validated.");
        }else puts("Read-only preliminary audit; B-trees and file ownership were not validated.");
    }
    return status==DOLLY_HFS_AUDIT_OK?0:1;
}

static int preview_hfs_resize(const char *path,uint64_t target,uint64_t start,uint64_t bytes) {
    DollyBlockSource *source=NULL;
    if(dolly_block_open_file(path,&source)!=DOLLY_BLOCK_OK) {
        fputs("Cannot open the HFS source for reading.\n",stderr);
        return 1;
    }
    if(!bytes)bytes=dolly_block_size(source);
    if(!dolly_shapeshifter_file_fits(bytes) || !dolly_shapeshifter_file_fits(target)) {
        fputs("ShapeShifter FileDisk requires a single volume smaller than 2 GiB.\n",stderr);
        dolly_block_close(source);
        return 1;
    }
    DollyHfsResizePlan plan;
    DollyHfsResizeStatus status=dolly_hfs_preview_resize(source,start,bytes,target,&plan);
    dolly_block_close(source);
    if(status==DOLLY_HFS_RESIZE_TARGET_INVALID) {
        fputs("Invalid HFS destination size.\n",stderr);
        return 1;
    }
    if(status==DOLLY_HFS_RESIZE_SOURCE_UNVERIFIED) {
        fprintf(stderr,"Source not verified for a resize preview (audit status %u, flags 0x%04x). "
                       "Run audit-hfs-owners for details.\n",(unsigned)plan.audit_status,plan.audit.issues);
        return 1;
    }
    printf("Fixed allocation geometry: minimum %" PRIu64 " sectors, maximum %" PRIu64
           " sectors before the ShapeShifter transport limit.\n",
           plan.minimum_sectors,plan.maximum_sectors);
    if(status==DOLLY_HFS_RESIZE_NEEDS_RELOCATION) {
        fputs("Requested size would require moving allocated blocks.\n",stderr);
        return 1;
    }
    if(status==DOLLY_HFS_RESIZE_BITMAP_LIMIT) {
        fputs("Requested size exceeds the existing bitmap area or the HFS allocation block limit.\n",
              stderr);
        return 1;
    }
    printf("Geometry fits: %" PRIu32 " -> %" PRIu32 " allocation blocks, %" PRIu32
           " projected free; alternate MDB at guest sector %" PRIu64 ".\n",
           plan.original_blocks,plan.target_blocks,plan.target_free_blocks,
           plan.target_alternate_mdb_sector);
    puts("Preview only; no resize, repair or write was performed.");
    return 0;
}

/* Publish only after readback and filesystem verification, without ever
 * replacing an existing final path. The stage lives on the same filesystem. */
static int publish_hfs_file(DollyBlockSource *view,const char *destination,
                            uint32_t expected_allocated,uint32_t expected_free,unsigned repair_issue) {
    char folder[PATH_CAP],path[PATH_CAP];
    uint64_t id;
    uint64_t bytes=dolly_block_size(view);
    if(!*name_start(destination) || !new_set_id(&id))return 0;
    int n=snprintf(folder,sizeof(folder),"%s.dolly-%016" PRIx64,destination,id);
    if(n<0 || (size_t)n>=sizeof(folder))return 0;
    n=snprintf(path,sizeof(path),"%s/volume.raw",folder);
    if(n<0 || (size_t)n>=sizeof(path))return 0;
#ifdef _WIN32
    if(!make_directory(folder))return 0;
#else
    if(mkdir(folder,0700)!=0)return 0;
#endif
    int staged=write_raw_range(view,0,bytes,path,1),ok=0;
    if(staged) {
        DollyBlockSource *file=NULL;
        DollyHfsAudit report;
        if(dolly_block_open_file(path,&file)==DOLLY_BLOCK_OK &&
           dolly_block_size(file)==bytes &&
           dolly_hfs_audit_ownership(file,0,bytes,&report)==DOLLY_HFS_AUDIT_OK &&
           report.ownership_scanned &&
           report.allocated_blocks==expected_allocated &&
           report.free_blocks==expected_free &&
           (!(repair_issue&(DOLLY_HFS_INDEX_COPY_REPAIR|DOLLY_HFS_DIR_THREAD_COPY_REPAIR|DOLLY_HFS_FILE_THREAD_COPY_REPAIR|
                             DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR|DOLLY_HFS_LEAF_COUNT_COPY_REPAIR|DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR)) ||
            dolly_hfs_audit_catalog_order(file,0,bytes,NULL)==DOLLY_HFS_GRAPH_OK) &&
           (!(repair_issue&(DOLLY_HFS_DIR_THREAD_COPY_REPAIR|DOLLY_HFS_FILE_THREAD_COPY_REPAIR|DOLLY_HFS_INDEX_COPY_REPAIR|DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR|DOLLY_HFS_LEAF_COUNT_COPY_REPAIR|DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR)) ||
            dolly_hfs_audit_extent_index(file,0,bytes)==DOLLY_HFS_AUDIT_OK) &&
           (!(repair_issue&(DOLLY_HFS_DIR_THREAD_COPY_REPAIR|DOLLY_HFS_FILE_THREAD_COPY_REPAIR|DOLLY_HFS_LEAF_COUNT_COPY_REPAIR|DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR)) || dolly_hfs_verify_node_maps(file,bytes))) {
            dolly_block_close(file);
            file=NULL;
#ifdef _WIN32
            ok=MoveFileExA(path,destination,MOVEFILE_WRITE_THROUGH)!=0;
            if(ok)staged=0;
#else
            ok=link(path,destination)==0;
#endif
        }
        dolly_block_close(file);
    }
    if(staged && remove(path)!=0)fprintf(stderr,"Could not remove the temporary HFS image.\n");
    remove_directory(folder);
    return ok;
}

static int same_snapshot(DollyBlockSource *source,uint64_t created,
                         const unsigned char *expected,size_t size) {
    unsigned char *readback=NULL;
    size_t read_size=0;
    const int ok=dolly_unformat_snapshot_make(source,created,&readback,&read_size) &&
                 read_size==size && !memcmp(readback,expected,size);
    free(readback);
    return ok;
}
static int snapshot_path(const char *destination,char folder[PATH_CAP],char path[PATH_CAP]) {
    uint64_t id;
    if(!*name_start(destination) || !new_set_id(&id))return 0;
    const int n=snprintf(folder,PATH_CAP,"%s.dolly-%016" PRIx64,destination,id);
    if(n<0 || n>=PATH_CAP)return 0;
    const int m=snprintf(path,PATH_CAP,"%s/staged",folder);
    if(m<0 || m>=PATH_CAP)return 0;
#ifdef _WIN32
    return make_directory(folder);
#else
    return mkdir(folder,0700)==0;
#endif
}
static int snapshot_publish(const char *stage,const char *destination) {
#ifdef _WIN32
    return MoveFileExA(stage,destination,MOVEFILE_WRITE_THROUGH)!=0;
#else
    return link(stage,destination)==0;
#endif
}
static int snapshot_load(const char *path,unsigned char **bytes,size_t *size) {
    DollyBlockSource *input=NULL;
    *bytes=NULL;*size=0;
    if(dolly_block_open_file(path,&input)!=DOLLY_BLOCK_OK)return 0;
    const uint64_t n=dolly_block_size(input);
    int ok=0;
    if(n && n<=1024u*1024u) {
        *bytes=malloc((size_t)n);
        if(*bytes && dolly_block_read(input,0,*bytes,(size_t)n).status==DOLLY_BLOCK_OK) {
            *size=(size_t)n;ok=1;
        }
    }
    dolly_block_close(input);
    if(!ok){free(*bytes);*bytes=NULL;}
    return ok;
}
static int create_unformat_snapshot(const char *input,const char *destination) {
    DollyBlockSource *source=NULL;
    unsigned char *bytes=NULL,*readback=NULL;
    size_t size=0,read_size=0;
    const time_t now=time(NULL);
    char folder[PATH_CAP],stage[PATH_CAP];
    int staged=0,ok=0;
    if(now<0 || dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK ||
       !dolly_unformat_snapshot_make(source,(uint64_t)now,&bytes,&size) ||
       !(staged=snapshot_path(destination,folder,stage)))goto done;
    FILE *output=new_file(stage);
    if(!output)goto done;
    int written=fwrite(bytes,1,size,output)==size && fflush(output)==0;
    if(written) {
#ifdef _WIN32
        written=_commit(_fileno(output))==0;
#else
        written=fsync(fileno(output))==0;
#endif
    }
    if(fclose(output)!=0)written=0;
    if(written && snapshot_load(stage,&readback,&read_size) && read_size==size &&
       !memcmp(bytes,readback,size) && same_snapshot(source,(uint64_t)now,readback,read_size))
        ok=snapshot_publish(stage,destination);
done:
    if(staged){remove(stage);remove_directory(folder);}
    free(readback);free(bytes);dolly_block_close(source);
    if(ok)printf("Saved and verified %zu bytes of Unformat metadata (Unix time %" PRIu64 ").\n",
                 size,(uint64_t)now);
    else fputs("Could not verify or save Unformat snapshot. Existing files are unchanged.\n",stderr);
    return !ok;
}
static int unformat_with_snapshot(const char *input,const char *backup,const char *destination) {
    DollyBlockSource *source=NULL,*view=NULL,*check=NULL,*again=NULL;
    unsigned char *bytes=NULL;
    size_t size=0;
    uint64_t created=0;
    char folder[PATH_CAP],stage[PATH_CAP];
    int staged=0,ok=0;
    if(!snapshot_load(backup,&bytes,&size) ||
       dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK ||
       !dolly_unformat_snapshot_preview(source,bytes,size,&view,&created))goto done;
    if(destination) {
        const uint64_t length=dolly_block_size(view);
        if(!(staged=snapshot_path(destination,folder,stage)) ||
           !write_raw_range(view,0,length,stage,1) ||
           dolly_block_open_file(stage,&check)!=DOLLY_BLOCK_OK ||
           !same_snapshot(check,created,bytes,size) ||
           !dolly_unformat_snapshot_preview(source,bytes,size,&again,NULL) ||
           !dolly_unformat_snapshot_exact_copy(again,check,NULL))goto done;
        dolly_block_close(check);check=NULL;
        if(!snapshot_publish(stage,destination))goto done;
    }
    printf("Snapshot matched preserved data (Unix time %" PRIu64 "). %s\n",created,
           destination?"Verified copy published.":"Preview only. No file was written.");
    ok=1;
done:
    dolly_block_close(again);dolly_block_close(check);dolly_block_close(view);dolly_block_close(source);
    free(bytes);
    if(staged){remove(stage);remove_directory(folder);}
    if(!ok)fputs("Snapshot, current scaffold, and surviving data do not authorize a new copy.\n",stderr);
    return !ok;
}
/* Flat images use guest geometry starting at zero. Never modify a source
 * or expose the scratch output as the destination before verification. */
static int shrink_flat_sfs(const char *input,const char *destination,uint64_t sectors,
                           unsigned reserved) {
    DollyBlockSource *source=NULL,*view=NULL,*file=NULL;
    DollySfsShrinkStamp stamp;
    DollySfsResizeReport report;
    unsigned moves;
    uint64_t id;
    uint32_t type,width;
    const char *why="Cannot open the offline flat SFS image.";
    char folder[PATH_CAP],path[PATH_CAP],diagnostic[128];
    int ok=0,staged=0,created=0;
    struct stat status;
    if(stat(input,&status)!=0)goto done;
#ifdef _WIN32
    if((status.st_mode&_S_IFMT)!=_S_IFREG)goto done;
#else
    if(!S_ISREG(status.st_mode))goto done;
#endif
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK)goto done;
    const uint64_t length=dolly_block_size(source);
    why="Expected a zero-origin flat SFS/0 or SFS/2 volume with 512-byte blocks.";
    if(!read_sfs_geometry(source,0,&type,&width) || width!=512u)goto done;
    const DollyVetLayout layout={0,length,width,reserved,type};
    why=dolly_sfs_plan_census_shrink(source,&layout,0,0,sectors,NULL,&stamp,&report,&moves);
    if(why)goto done;
    why=dolly_sfs_stage_census_shrink(source,&layout,0,0,sectors,NULL,&stamp,&view,&report,&moves);
    if(why)goto done;
    why="Cannot create a private scratch directory for the SFS clone.";
    if(!*name_start(destination) || !new_set_id(&id))goto done;
    int n=snprintf(folder,sizeof(folder),"%s.dolly-%016" PRIx64,destination,id);
    if(n<0 || (size_t)n>=sizeof(folder))goto done;
    n=snprintf(path,sizeof(path),"%s/volume.raw",folder);
    if(n<0 || (size_t)n>=sizeof(path))goto done;
#ifdef _WIN32
    if(!make_directory(folder))goto done;
#else
    if(mkdir(folder,0700)!=0)goto done;
#endif
    created=1;
    why="Could not stage and verify the smaller SFS image.";
    if(!write_raw_range(view,0,sectors,path,1))goto done;
    staged=1;
    dolly_block_close(view);view=NULL;
    /* Rebind the full source hash and recompute the approved view after
     * scratch output. A changed source cannot publish a mixed snapshot. */
    why=dolly_sfs_stage_census_shrink(source,&layout,0,0,sectors,NULL,&stamp,&view,&report,&moves);
    if(why)goto done;
    why="Cannot reopen the staged SFS image.";
    if(dolly_block_open_file(path,&file)!=DOLLY_BLOCK_OK || dolly_block_size(file)!=sectors)goto done;
    why=compare_image_range(view,file,0,sectors,diagnostic);
    if(!why)why=dolly_sfs_verify_resize(file,0,sectors,type,&report);
    if(why)goto done;
    dolly_block_close(file);file=NULL;
    why="Cannot publish the SFS clone. Existing files are protected.";
#ifdef _WIN32
    ok=MoveFileExA(path,destination,MOVEFILE_WRITE_THROUGH)!=0;
    if(ok)staged=0;
#else
    ok=link(path,destination)==0;
#endif
    if(ok) {
        why=NULL;
        printf("Verified SFS clone: %" PRIu64 " -> %" PRIu64
               " sectors; %u whole extents relocated. Source unchanged.\n",
               length/SECTOR,sectors/SECTOR,moves);
    }
done:
    if(why)fprintf(stderr,"%s\n",why);
    dolly_block_close(file);
    dolly_block_close(view);
    dolly_block_close(source);
    if(staged && remove(path)!=0)fprintf(stderr,"Could not remove scratch SFS image.\n");
    if(created)remove_directory(folder);
    return ok;
}

static int resize_hfs_file(const char *input,const char *destination,uint64_t target,
                           uint64_t start,uint64_t bytes) {
    DollyBlockSource *source=NULL,*view=NULL;
    DollyHfsResizePlan plan;
    int ok=0;
    const char *why="Cannot open the HFS source for reading.";
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK)goto done;
    if(!bytes)bytes=dolly_block_size(source);
    why="ShapeShifter FileDisk requires a single volume smaller than 2 GiB.";
    if(!dolly_shapeshifter_file_fits(bytes) || !dolly_shapeshifter_file_fits(target))goto done;
    why=dolly_hfs_open_resized_view(source,start,bytes,target,&plan,&view);
    if(why)goto done;
    why="Could not verify or publish the new HFS image. Existing files are protected.";
    if(!publish_hfs_file(view,destination,plan.audit.allocated_blocks,plan.target_free_blocks,0))goto done;
    ok=1;
    printf("Verified new HFS image: %" PRIu64 " sectors, %" PRIu32 " free allocation blocks.\n",
           target/SECTOR,plan.target_free_blocks);
done:
    if(!ok)fprintf(stderr,"%s\n",why);
    dolly_block_close(view);
    dolly_block_close(source);
    return ok;
}

static int list_hfs_system_folders(const char *input) {
    DollyBlockSource *source=NULL;
    DollyMacSystemFolders *rows=malloc(sizeof(*rows));
    if(!rows)return 1;
    const char *why="Cannot open the HFS source for reading.";
    if(dolly_block_open_file(input,&source)==DOLLY_BLOCK_OK)
        {
        DollyAppleVolume volume;
        if(dolly_apple_media_is_volume(dolly_apple_single_volume(source,0,dolly_block_size(source),&volume)))
            why=dolly_mac_system_folders(source,volume.offset,volume.bytes,rows);
        else why="Select one verified HFS volume.";
    }
    if(why)fprintf(stderr,"%s\n",why);
    else {
        printf("Current System Folder CNID: %" PRIu32 "\n",rows->current_cnid);
        for(unsigned i=0;i<rows->count;++i) {
            const DollyMacSystemFolder *r=&rows->folders[i];
            printf("%c %" PRIu32 " %s | Mac OS %u.%u.%u%s\n",
                   r->cnid==rows->current_cnid?'*':' ',r->cnid,r->path,
                   r->version.major,r->version.minor,r->version.patch,
                   dolly_mac_system_newer_than_81(r->version)?" (newer than 8.1)":"");
        }
    }
    dolly_block_close(source);
    free(rows);
    return !!why;
}

static FILE *open_existing_bless_target(const char *path) {
#ifdef _WIN32
    FILE *f=_fsopen(path,"r+b",_SH_DENYRW);
    if(f && GetFileType((HANDLE)_get_osfhandle(_fileno(f)))!=FILE_TYPE_DISK) {
        fclose(f);f=NULL;
    }
    return f;
#else
    struct stat status;
    int fd=open(path,O_RDWR|O_NONBLOCK);
    if(fd<0)return NULL;
    if(fstat(fd,&status)!=0 || !S_ISREG(status.st_mode) || flock(fd,LOCK_EX|LOCK_NB)!=0) {
        close(fd);return NULL;
    }
    FILE *f=fdopen(fd,"r+b");
    if(!f)close(fd);
    return f;
#endif
}

static DollyBlockReadResult read_bless_target(void *context,uint64_t at,void *out,size_t bytes) {
    FILE *f=context;
    if(at>INT32_MAX || fseek(f,(long)at,SEEK_SET)!=0 || fread(out,1,bytes,f)!=bytes)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void borrow_bless_target(void *f){(void)f;}

static int write_bless_target(FILE *f,const DollyHfsBlessPatch *patch,const unsigned char *bytes) {
    unsigned char actual[sizeof(patch->before)];
    clearerr(f);
    return patch->offset<=INT32_MAX && fseek(f,(long)patch->offset,SEEK_SET)==0 &&
           fwrite(bytes,1,patch->length,f)==patch->length && fflush(f)==0 &&
#ifdef _WIN32
           _commit(_fileno(f))==0 &&
#else
           fsync(fileno(f))==0 &&
#endif
           read_bless_target(f,patch->offset,actual,patch->length).status==DOLLY_BLOCK_OK &&
           !memcmp(bytes,actual,patch->length);
}

static int bless_hfs_file(const char *input,uint32_t folder) {
    DollyBlockSource *source=NULL;
    DollyHfsBlessPatch patch;
    FILE *f=open_existing_bless_target(input);
    const char *why="Could not lock an existing regular image for writing.";
    if(!f)goto done;
    why="Could not size the locked HFS image.";
    if(fseek(f,0,SEEK_END)!=0)goto done;
    const long length=ftell(f);
    if(length<=0 || length>INT32_MAX ||
       dolly_block_open_backend((uint64_t)length,read_bless_target,borrow_bless_target,f,&source)!=DOLLY_BLOCK_OK)
        goto done;
    why=dolly_hfs_plan_blessing(source,folder,&patch);
    if(why)goto done;
    unsigned char actual[sizeof(patch.before)];
    why="The verified blessing field changed before writing; nothing was saved.";
    if(!patch.length || patch.length>sizeof(actual) ||
       read_bless_target(f,patch.offset,actual,patch.length).status!=DOLLY_BLOCK_OK ||
       memcmp(patch.before,actual,patch.length))goto done;
    why=NULL;
    if(!write_bless_target(f,&patch,patch.after))
        why=write_bless_target(f,&patch,patch.before)?
            "Could not verify the new blessing. The old selection was restored.":
            "Could not write or restore the blessing. Check this FileDisk before use.";
done:
    dolly_block_close(source);
    if(f && fclose(f)!=0 && !why)why="The image did not close cleanly. Recheck before use.";
    if(why)fprintf(stderr,"%s\n",why);
    else printf("Blessed System Folder CNID %" PRIu32 " in place.\n",folder);
    return !!why;
}

static int repair_hfs_file(const char *input,const char *destination,int allow_mdb_recovery) {
    DollyBlockSource *source=NULL,*view=NULL;
    DollyHfsFreeCountRepair repair;
    int ok=0;
    const char *why="Cannot open the HFS source for reading.";
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK)goto done;
    why=dolly_hfs_open_mdb_repair(source,allow_mdb_recovery,&repair,&view);
    if(why)goto done;
    why="Could not verify or publish the repaired HFS image. Existing files are protected.";
    if(!publish_hfs_file(view,destination,repair.audit.allocated_blocks,repair.audit.free_blocks,
                         repair.audit.issues))
        goto done;
    ok=1;
    if(repair.audit.issues==DOLLY_HFS_TREE_HEADER_REPAIR)
        printf("Verified HFS B-tree structural header repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR)
        printf("Verified HFS B-tree leaf anchor repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_LEAF_COUNT_COPY_REPAIR)
        printf("Verified HFS B-tree leaf record count repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR)
        printf("Verified HFS Extents Overflow index repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_INDEX_COPY_REPAIR)
        printf("Verified HFS catalog index repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_FILE_THREAD_COPY_REPAIR)
        printf("Verified HFS file-ID reference reconstruction at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_DIR_THREAD_COPY_REPAIR)
        printf("Verified HFS directory thread reconstruction at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_DIR_VALENCE_REPAIR)
        printf("Verified HFS directory item count repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_NODE_MAP_REPAIR)
        printf("Verified HFS B-tree node map repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_LEAF_FORWARD_REPAIR)
        printf("Verified HFS B-tree forward leaf link repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_LEAF_BACKLINK_REPAIR)
        printf("Verified HFS B-tree leaf backlink repair at sector %" PRIu32 ". Original image unchanged.\n",
               repair.repair_sector);
    else if(repair.audit.issues==DOLLY_HFS_BITMAP_REPAIR)
        printf("Verified HFS bitmap repair: %" PRIu32 " owned blocks marked used. Original image unchanged.\n",
               repair.audit.claimed_free_blocks);
    else if(repair.audit.issues==DOLLY_HFS_ERASED_PRIMARY)
        puts("Verified recovery of the erased primary HFS MDB from the alternate. Original image unchanged.\n"
             "The alternate may contain an older System Folder choice.");
    else if(repair.audit.issues==DOLLY_HFS_SIGNATURE_PRESERVES_BLESSING)
        puts("Verified HFS primary MDB signature repair. Kept the primary System Folder choice.");
    else if(repair.audit.issues==DOLLY_HFS_ERASED_ALTERNATE)
        puts("Verified recovery of the erased alternate HFS MDB from the primary. Original image unchanged.");
    else if(repair.audit.issues==DOLLY_HFS_BAD_ALTERNATE_SIGNATURE)
        puts("Verified HFS alternate MDB signature repair. Original image unchanged.");
    else if(repair.audit.issues==DOLLY_HFS_BAD_PRIMARY)
        puts("Verified HFS primary MDB signature repair. Original image unchanged.");
    else
        printf("Verified HFS free-block repair: primary %" PRIu32 " -> %" PRIu32
               ", alternate %u -> %" PRIu32 ". Original image unchanged.\n",
               repair.audit.recorded_free_blocks,repair.audit.free_blocks,
               (unsigned)repair.previous_alternate,repair.audit.free_blocks);
done:
    if(!ok)fprintf(stderr,"%s\n",why);
    dolly_block_close(view);
    dolly_block_close(source);
    return ok;
}

enum HfsCliEncoding { HFS_CLI_ASCII, HFS_CLI_MACCE, HFS_CLI_MACROMAN };

static int convert_hfs_standard(const char *input,const char *destination,uint64_t sectors,enum HfsCliEncoding encoding) {
    DollyBlockSource *source=NULL,*view=NULL;
    DollyHfsStandardLayout plan;
    uint32_t classic;
    int ok=0;
    const char *why="Cannot open the HFS Plus source for reading.";
    if(dolly_block_open_file(input,&source)!=DOLLY_BLOCK_OK)goto done;
    switch(encoding) {
    case HFS_CLI_MACROMAN:
        why=dolly_hfs_open_standard_conversion_macroman(source,sectors,&plan,&view,&classic);
        break;
    case HFS_CLI_MACCE:
        why=dolly_hfs_open_standard_conversion_macce_qa(source,sectors,&plan,&view,&classic);
        break;
    default:
        why=dolly_hfs_open_standard_conversion(source,sectors,&plan,&view,&classic);
        break;
    }
    if(why)goto done;
    if(encoding==HFS_CLI_MACCE)puts("Names use Macintosh Central European (tested Polish subset); the destination Mac must use that encoding.");
    if(encoding==HFS_CLI_MACROMAN)puts("Names use Macintosh Roman (tested English Mac OS 8.1 subset); the destination Mac must use that encoding.");
    why="Could not verify or publish the new HFS Standard image. Existing files are protected.";
    if(!publish_hfs_file(view,destination,plan.used_blocks,plan.free_blocks,0))goto done;
    ok=1;
    printf("Verified new HFS Standard image: %" PRIu32 " sectors. Original image unchanged.\n",
           plan.target_sectors);
    if(classic)printf("Preserved Classic System Folder CNID %" PRIu32 ".\n",classic);
    unsigned char boot[2];
    if(dolly_block_read(view,0,boot,sizeof(boot)).status==DOLLY_BLOCK_OK &&
       !memcmp(boot,"LK",sizeof(boot)))
        puts("Classic boot blocks copied from the source System file.");
    else
        puts("Classic boot blocks were not copied.");
    puts("Bootability has not been tested.");
done:
    if(!ok)fprintf(stderr,"%s\n",why);
    dolly_block_close(view);
    dolly_block_close(source);
    return ok;
}

static int image_legacy(int argc,char **argv) {
    if(argc>=4 && argc<=6 && (!strcmp(argv[1],"convert-hfs-standard") ||
                            !strcmp(argv[1],"qa-convert-hfs-standard-macce"))) {
        enum HfsCliEncoding encoding=!strcmp(argv[1],"qa-convert-hfs-standard-macce")?
                                     HFS_CLI_MACCE:HFS_CLI_ASCII;
        int args=argc;
        if(args>4 && !strcmp(argv[args-1],"--mac-ce")) {
            encoding=HFS_CLI_MACCE;
            --args;
        }else if(args>4 && !strcmp(argv[args-1],"--mac-roman")) {
            if(encoding!=HFS_CLI_ASCII) {
                fputs("Choose Macintosh Roman or Macintosh Central European, not both.\n",stderr);
                return 2;
            }
            encoding=HFS_CLI_MACROMAN;
            --args;
        }
        uint64_t target_bytes=0;
        if(args>5 || (args==5 && (!parse_sectors(argv[4],&target_bytes) || !target_bytes))) {
            fprintf(stderr,"Provide a nonzero target sector count.\n");
            return 2;
        }
        return convert_hfs_standard(argv[2],argv[3],target_bytes/512u,encoding)?0:1;
    }
    if((argc==3 || argc==4) && !strcmp(argv[1],"plan-hfs-standard")) {
        uint64_t target_bytes=0;
        if(argc==4 && (!parse_sectors(argv[3],&target_bytes) || !target_bytes)) {
            fprintf(stderr,"Provide a nonzero target sector count.\n");
            return 2;
        }
        return plan_hfs_standard(argv[2],target_bytes/512u);
    }
    if(argc==3 && !strcmp(argv[1],"list-hfs-system-folders"))
        return list_hfs_system_folders(argv[2]);
    if(argc==4 && !strcmp(argv[1],"bless-hfs-system-folder")) {
        uint64_t n;
        if(!parse_sectors(argv[3],&n) || !n || n/512u>UINT32_MAX) {
            fputs("Provide the nonzero folder CNID from list-hfs-system-folders.\n",stderr);
            return 2;
        }
        return bless_hfs_file(argv[2],(uint32_t)(n/512u));
    }
    if(argc==4 && !strcmp(argv[1],"backup-unformat"))
        return create_unformat_snapshot(argv[2],argv[3]);
    if((argc==4 || argc==5) && !strcmp(argv[1],"unformat-from-snapshot"))
        return unformat_with_snapshot(argv[2],argv[3],argc==5?argv[4]:NULL);
    if(argc==4 && !strcmp(argv[1],"repair-hfs-free-count"))
        return repair_hfs_file(argv[2],argv[3],0)?0:1;
    if(argc==4 && !strcmp(argv[1],"repair-hfs-mdb"))
        return repair_hfs_file(argv[2],argv[3],1)?0:1;
    if((argc==5 || argc==7) && !strcmp(argv[1],"resize-hfs")) {
        uint64_t start=0,bytes=0,target=0;
        if(!parse_sectors(argv[4],&target) || !target ||
           (argc==7 && (!parse_sectors(argv[5],&start) ||
                        !parse_sectors(argv[6],&bytes) || !bytes))) {
            fprintf(stderr,"Provide a nonzero target sector count and, optionally, the source range.\n");
            return 2;
        }
        return resize_hfs_file(argv[2],argv[3],target,start,bytes)?0:1;
    }
    if((argc==4 || argc==6) && !strcmp(argv[1],"plan-hfs-resize")) {
        uint64_t start=0,bytes=0,target=0;
        if(!parse_sectors(argv[3],&target) || !target ||
           (argc==6 && (!parse_sectors(argv[4],&start) ||
                        !parse_sectors(argv[5],&bytes) || !bytes))) {
            fprintf(stderr,"Provide a nonzero target sector count and, optionally, the source range.\n");
            return 2;
        }
        return preview_hfs_resize(argv[2],target,start,bytes);
    }
    if((argc==3 || argc==5) && (!strcmp(argv[1],"audit-hfs") ||
                               !strcmp(argv[1],"audit-hfs-trees") ||
                               !strcmp(argv[1],"audit-hfs-owners") ||
                               !strcmp(argv[1],"audit-hfs-catalog-graph") ||
                               !strcmp(argv[1],"audit-hfs-catalog-order") ||
                               !strcmp(argv[1],"audit-hfs-extent-index") ||
                               !strcmp(argv[1],"inspect-hfs-plus") ||
                               !strcmp(argv[1],"inspect-hfs-plus-catalog") ||
                               !strcmp(argv[1],"audit-hfs-plus-ownership") ||
                               !strcmp(argv[1],"review-hfs-plus-omissions") ||
                               !strcmp(argv[1],"inspect-mac-system"))) {
        uint64_t start=0,bytes=0;
        if(argc==5 && (!parse_sectors(argv[3],&start) ||
           !parse_sectors(argv[4],&bytes) || !bytes)) {
            fprintf(stderr,"Provide the start sector and a nonzero sector count.\n");
            return 2;
        }
        if(!strcmp(argv[1],"audit-hfs-catalog-graph"))return audit_hfs_catalog_graph(argv[2],start,bytes,0);
        if(!strcmp(argv[1],"audit-hfs-catalog-order"))return audit_hfs_catalog_graph(argv[2],start,bytes,1);
        if(!strcmp(argv[1],"audit-hfs-extent-index"))return audit_hfs_extent_index(argv[2],start,bytes);
        if(!strcmp(argv[1],"inspect-mac-system"))return inspect_mac_system(argv[2],start,bytes);
        if(!strcmp(argv[1],"inspect-hfs-plus-catalog"))return inspect_hfs_plus_catalog(argv[2],start,bytes,0,0);
        if(!strcmp(argv[1],"audit-hfs-plus-ownership"))return inspect_hfs_plus_catalog(argv[2],start,bytes,1,0);
        if(!strcmp(argv[1],"review-hfs-plus-omissions"))return inspect_hfs_plus_catalog(argv[2],start,bytes,1,1);
        if(!strcmp(argv[1],"inspect-hfs-plus"))return inspect_hfs_plus(argv[2],start,bytes);
        return audit_hfs(argv[2],start,bytes,!strcmp(argv[1],"audit-hfs-owners")?2:
                         !strcmp(argv[1],"audit-hfs-trees"));
    }
    if(argc==5 && !strcmp(argv[1],"import-apple"))
        return import_apple(argv[2],argv[3],argv[4])?0:1;
    if((argc==4 || argc==5) && !strcmp(argv[1],"export-apple")) {
        int whole=argc==5 && !strcmp(argv[4],"--whole");
        uint64_t entry=0;
        if(argc==5 && !whole &&
           (!parse_decimal(argv[4],DOLLY_APPLE_MAP_LIMIT,&entry) || !entry)) {
            fprintf(stderr,"Provide --whole or an Apple Partition Map entry number.\n");
            return 2;
        }
        return export_apple(argv[2],argv[3],whole,(uint32_t)entry)?0:1;
    }
    if(argc>=7 && argc<=9 && !strcmp(argv[1],"resize-ffs")) {
        uint64_t start,length,target,reserved=2u,block_bytes=SECTOR;
        if(!parse_sectors(argv[4],&start) || !parse_sectors(argv[5],&length) ||
           !parse_sectors(argv[6],&target) ||
           (argc>=8 && !parse_decimal(argv[7],UINT32_MAX,&reserved)) ||
           (argc==9 && !parse_decimal(argv[8],4096u,&block_bytes)) ||
           !length || !target || reserved<2u ||
           !dolly_ffs_writable_block_size((uint32_t)block_bytes) ||
           length%block_bytes || target%block_bytes) {
            fprintf(stderr,"Provide decimal sector counts, at least two reserved blocks, "
                           "and an aligned filesystem block size of 512, 1024, 2048 or 4096 bytes.\n");
            return 2;
        }
        return resize_partition(argv[2],argv[3],start,length,target,(uint32_t)reserved,(uint32_t)block_bytes)?0:1;
    }
    if(argc==5 && !strcmp(argv[1],"resize-pfs-flat")) {
        uint64_t target;
        if(!parse_sectors(argv[4],&target) || !target) {
            fprintf(stderr,"Provide a nonzero decimal target sector count.\n");
            return 2;
        }
        const char *destination=strcmp(argv[3],"--preview")?argv[3]:NULL;
        return resize_flat_pfs(argv[2],destination,target)?0:1;
    }
    if((argc==5 || argc==6) && !strcmp(argv[1],"shrink-sfs-flat")) {
        uint64_t target,reserved=2u;
        if(!parse_sectors(argv[4],&target) || !target ||
           (argc==6 && (!parse_decimal(argv[5],UINT32_MAX,&reserved) || reserved<2u))) {
            fputs("Provide nonzero target sectors and optionally reserved blocks (default 2).\n",stderr);
            return 2;
        }
        return shrink_flat_sfs(argv[2],argv[3],target,(unsigned)reserved)?0:1;
    }
    const int prepare_purge=argc>=2 && !strcmp(argv[1],"prepare-sfs-purge");
    if((argc==7 && (prepare_purge || !strcmp(argv[1],"check-sfs-purge"))) ||
       (argc==8 && prepare_purge && !strcmp(argv[7],"--flat"))) {
        uint64_t start,length,target;
        if(!parse_sectors(argv[4],&start) || !parse_sectors(argv[5],&length) ||
           !parse_sectors(argv[6],&target) || !length || !target || target>=length) {
            fprintf(stderr,"Provide decimal sector values and a smaller nonzero target.\n");
            return 2;
        }
        int ok=prepare_purge?
            prepare_sfs_purge(argv[2],argv[3],start,length,target,argc==8):
            check_sfs_purge(argv[2],argv[3],NULL,start,length,target,start);
        return ok?0:1;
    }
    if(argc==9 && !strcmp(argv[1],"finish-sfs-purge")) {
        uint64_t start,length,target,destination_start;
        if(!parse_sectors(argv[5],&start) || !parse_sectors(argv[6],&length) ||
           !parse_sectors(argv[7],&target) || !parse_sectors(argv[8],&destination_start) ||
           !target || target>=length || target>UINT64_MAX-destination_start) {
            fprintf(stderr,"Provide decimal sector values, a smaller nonzero target and an in-range destination LBA.\n");
            return 2;
        }
        return check_sfs_purge(argv[2],argv[3],argv[4],start,length,target,destination_start)?0:1;
    }
    if(argc>=4 && argc<=6 && !strcmp(argv[1],"split")) {
        uint32_t per_part=DEFAULT_PART;
        int i,fast=0,part_given=0;
        for(i=4;i<argc;++i) {
            char *end;
            unsigned long n;
            if(!fast && !strcmp(argv[i],"--fast")) {
                fast=1;
                continue;
            }
            errno=0;
            n=strtoul(argv[i],&end,10);
            if(part_given || errno || end==argv[i] || *end || !n || n>DEFAULT_PART) {
                fprintf(stderr,"Use [PART_SECTORS] [--fast]. Part sectors must be between 1 and %u.\n",
                        DEFAULT_PART);
                return 2;
            }
            per_part=(uint32_t)n;
            part_given=1;
        }
        return split(argv[2],argv[3],per_part,fast)?0:1;
    }
    if(argc==3 && !strcmp(argv[1],"verify"))return decode(argv[2],NULL,0)?0:1;
    if((argc==4 || (argc==5 && !strcmp(argv[4],"--sparse"))) && !strcmp(argv[1],"join"))
        return decode(argv[2],argv[3],argc==5)?0:1;
    fprintf(stderr,"Usage:\n"
                   "  dolly-image split INPUT.raw NEW_DIRECTORY [PART_SECTORS] [--fast]\n"
                   "  dolly-image verify FIRST.dly\n"
                   "  dolly-image join FIRST.dly OUTPUT.raw [--sparse]\n"
                   "  dolly-image export-apple INPUT.raw OUTPUT.raw [--whole | APM_ENTRY]\n"
                   "  dolly-image audit-hfs INPUT.raw [START SECTORS]\n"
                   "  dolly-image audit-hfs-trees INPUT.raw [START SECTORS]\n"
                   "  dolly-image audit-hfs-owners INPUT.raw [START SECTORS]\n"
                   "  dolly-image audit-hfs-catalog-graph INPUT.raw [START SECTORS]\n"
                   "  dolly-image audit-hfs-catalog-order INPUT.raw [START SECTORS]\n"
                   "  dolly-image audit-hfs-extent-index INPUT.raw [START SECTORS]\n"
                   "  dolly-image inspect-hfs-plus INPUT.raw [START SECTORS]\n"
                   "  dolly-image inspect-hfs-plus-catalog INPUT.raw [START SECTORS]\n"
                   "  dolly-image audit-hfs-plus-ownership INPUT.raw [START SECTORS]\n"
                   "  dolly-image plan-hfs-standard INPUT.raw [TARGET_SECTORS]\n"
                   "  dolly-image convert-hfs-standard INPUT.raw NEW_FILE [TARGET_SECTORS] [MACCE|MACROMAN]\n"
                   "  dolly-image review-hfs-plus-omissions INPUT.raw [START SECTORS]\n"
                   "  dolly-image inspect-mac-system INPUT.raw [START SECTORS]\n"
                   "  dolly-image plan-hfs-resize INPUT.raw TARGET_SECTORS [START SOURCE_SECTORS]\n"
                   "  dolly-image backup-unformat CLEAN.raw NEW_BACKUP\n"
                   "  dolly-image unformat-from-snapshot QUICK.raw BACKUP [NEW_COPY.raw]\n"
                   "  dolly-image repair-hfs-free-count INPUT.raw NEW_FILE.hfv\n"
                   "  dolly-image repair-hfs-mdb INPUT.raw NEW_FILE.hfv\n"
                   "  dolly-image list-hfs-system-folders INPUT.hfv\n"
                   "  dolly-image bless-hfs-system-folder INPUT.hfv CNID\n"
                   "  dolly-image resize-hfs INPUT.raw NEW_FILE.hfv TARGET_SECTORS [START SOURCE_SECTORS]\n"
                   "  dolly-image import-apple FILEDISK.hfv DRIVER_TEMPLATE.hda NEW_DISK.hda\n"
                   "  dolly-image resize-ffs INPUT.raw NEW_PARTITION.raw START SOURCE_SECTORS TARGET_SECTORS [RESERVED [BLOCK_BYTES]]\n"
                   "  dolly-image resize-pfs-flat INPUT.raw NEW_PARTITION.raw|--preview TARGET_SECTORS\n"
                   "  dolly-image shrink-sfs-flat SOURCE.raw NEW_VOLUME.raw TARGET_SECTORS [RESERVED]\n"
                   "  dolly-image prepare-sfs-purge SOURCE.raw NEW_WORKING.raw START SOURCE_SECTORS TARGET_SECTORS [--flat]\n"
                   "  dolly-image check-sfs-purge SOURCE.raw WORKING.raw START SOURCE_SECTORS TARGET_SECTORS\n"
                   "  dolly-image finish-sfs-purge SOURCE.raw WORKING.raw NEW_VOLUME.raw START SOURCE_SECTORS TARGET_SECTORS DESTINATION_LBA\n");
    return 2;
}

#define AR(name) {name,DOLLY_ARG_REQUIRED}
#define OPT(name) {name,0}
#define SW(name) {name,DOLLY_ARG_SWITCH}
static const DollyDosArg split_args[]={AR("FROM"),AR("TO"),OPT("PARTSECTORS"),SW("FAST")};
static const DollyDosArg verify_args[]={AR("FROM")};
static const DollyDosArg join_args[]={AR("FROM"),AR("TO"),SW("SPARSE")};
static const DollyDosArg export_args[]={AR("FROM"),AR("TO"),OPT("ENTRY"),SW("WHOLE")};
static const DollyDosArg unformat_snapshot_args[]={AR("FROM"),AR("BACKUP"),OPT("TO")};
static const DollyDosArg hfs_repair_args[]={AR("FROM"),AR("TO")};
static const DollyDosArg hfs_write_args[]={AR("FROM"),AR("TO"),AR("TARGETSECTORS"),
    OPT("START"),OPT("SOURCESECTORS")};
static const DollyDosArg hfs_resize_args[]={AR("FROM"),AR("TARGETSECTORS"),
    OPT("START"),OPT("SOURCESECTORS")};
static const DollyDosArg hfs_convert_qa_args[]={AR("FROM"),AR("TO"),OPT("TARGETSECTORS")};
static const DollyDosArg hfs_convert_args[]={AR("FROM"),AR("TO"),OPT("TARGETSECTORS"),SW("MACCE"),SW("MACROMAN")};
static const DollyDosArg hfs_standard_args[]={AR("FROM"),OPT("TARGETSECTORS")};
static const DollyDosArg hfs_list_folders_args[]={AR("FROM")};
static const DollyDosArg hfs_bless_args[]={AR("FROM"),AR("CNID")};
static const DollyDosArg hfs_args[]={AR("FROM"),OPT("START"),OPT("SECTORS")};
static const DollyDosArg import_args[]={AR("FROM"),AR("DRIVER"),AR("TO")};
static const DollyDosArg resize_ffs_args[]={AR("FROM"),AR("TO"),AR("START"),
    AR("SOURCESECTORS"),AR("TARGETSECTORS"),OPT("RESERVED"),OPT("BLOCKBYTES")};
static const DollyDosArg resize_pfs_args[]={AR("FROM"),OPT("TO"),AR("TARGETSECTORS"),SW("PREVIEW")};
static const DollyDosArg shrink_sfs_args[]={AR("FROM"),AR("TO"),AR("TARGETSECTORS"),OPT("RESERVED")};
static const DollyDosArg prepare_args[]={AR("FROM"),AR("TO"),AR("START"),
    AR("SOURCESECTORS"),AR("TARGETSECTORS"),SW("FLAT")};
static const DollyDosArg check_args[]={AR("FROM"),AR("WORKING"),AR("START"),
    AR("SOURCESECTORS"),AR("TARGETSECTORS")};
static const DollyDosArg finish_args[]={AR("FROM"),AR("WORKING"),AR("TO"),AR("START"),
    AR("SOURCESECTORS"),AR("TARGETSECTORS"),AR("DESTINATIONLBA")};
#undef AR
#undef OPT
#undef SW

typedef struct ImageArgs {
    const char *verb;
    char *legacy;
    const char *template;
    const DollyDosArg *spec;
    size_t size;
    char *legacy_switch;
} ImageArgs;

#define CMD(verb,legacy,templ,args,sw) {verb,legacy,templ,args,sizeof(args)/sizeof((args)[0]),sw}
static const ImageArgs commands[]={
    CMD("SPLIT","split","FROM/A,TO/A,PARTSECTORS/N,FAST/S",split_args,"--fast"),
    CMD("VERIFY","verify","FROM/A",verify_args,NULL),
    CMD("JOIN","join","FROM/A,TO/A,SPARSE/S",join_args,"--sparse"),
    CMD("EXPORTAPPLE","export-apple","FROM/A,TO/A,ENTRY/N,WHOLE/S",export_args,"--whole"),
    CMD("AUDITHFS","audit-hfs","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("AUDITHFSTREES","audit-hfs-trees","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("AUDITHFSCATALOGGRAPH","audit-hfs-catalog-graph","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("AUDITHFSCATALOGORDER","audit-hfs-catalog-order","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("AUDITHFSEXTENTINDEX","audit-hfs-extent-index","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("AUDITHFSOWNERS","audit-hfs-owners","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("INSPECTMACSYSTEM","inspect-mac-system","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("REVIEWHFSPLUSOMISSIONS","review-hfs-plus-omissions","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("AUDITHFSPLUSOWNERSHIP","audit-hfs-plus-ownership","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("INSPECTHFSPLUSCATALOG","inspect-hfs-plus-catalog","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("INSPECTHFSPLUS","inspect-hfs-plus","FROM/A,START/N,SECTORS/N",hfs_args,NULL),
    CMD("CONVERTHFSSTANDARD","convert-hfs-standard","FROM/A,TO/A,TARGETSECTORS/N,MACCE/S,MACROMAN/S",hfs_convert_args,"--mac-ce"),
    CMD("QACONVERTHFSCENTRALEUROPE","qa-convert-hfs-standard-macce","FROM/A,TO/A,TARGETSECTORS/N",hfs_convert_qa_args,NULL),
    CMD("PLANHFSSTANDARD","plan-hfs-standard","FROM/A,TARGETSECTORS/N",hfs_standard_args,NULL),
    CMD("PLANHFSRESIZE","plan-hfs-resize","FROM/A,TARGETSECTORS/A,START/N,SOURCESECTORS/N",
        hfs_resize_args,NULL),
    CMD("BACKUPUNFORMAT","backup-unformat","FROM/A,TO/A",hfs_repair_args,NULL),
    CMD("UNFORMATSNAPSHOT","unformat-from-snapshot","FROM/A,BACKUP/A,TO",unformat_snapshot_args,NULL),
    CMD("REPAIRHFSFREECOUNT","repair-hfs-free-count","FROM/A,TO/A",hfs_repair_args,NULL),
    CMD("REPAIRHFSMDB","repair-hfs-mdb","FROM/A,TO/A",hfs_repair_args,NULL),
    CMD("LISTHFSSYSTEMFOLDERS","list-hfs-system-folders","FROM/A",hfs_list_folders_args,NULL),
    CMD("BLESSHFSSYSTEMFOLDER","bless-hfs-system-folder","FROM/A,CNID/A",hfs_bless_args,NULL),
    CMD("RESIZEHFS","resize-hfs","FROM/A,TO/A,TARGETSECTORS/A,START/N,SOURCESECTORS/N",
        hfs_write_args,NULL),
    CMD("IMPORTAPPLE","import-apple","FROM/A,DRIVER/A,TO/A",import_args,NULL),
    CMD("RESIZEFFS","resize-ffs","FROM/A,TO/A,START/A,SOURCESECTORS/A,TARGETSECTORS/A,RESERVED/N,BLOCKBYTES/N",
        resize_ffs_args,NULL),
    CMD("RESIZEPFS","resize-pfs-flat","FROM/A,TO,TARGETSECTORS/A,PREVIEW/S",resize_pfs_args,NULL),
    CMD("SHRINKSFS","shrink-sfs-flat","FROM/A,TO/A,TARGETSECTORS/A,RESERVED/N",shrink_sfs_args,NULL),
    CMD("PREPARESFS","prepare-sfs-purge","FROM/A,TO/A,START/A,SOURCESECTORS/A,TARGETSECTORS/A,FLAT/S",
        prepare_args,"--flat"),
    CMD("CHECKSFS","check-sfs-purge","FROM/A,WORKING/A,START/A,SOURCESECTORS/A,TARGETSECTORS/A",
        check_args,NULL),
    CMD("FINISHSFS","finish-sfs-purge",
        "FROM/A,WORKING/A,TO/A,START/A,SOURCESECTORS/A,TARGETSECTORS/A,DESTINATIONLBA/A",
        finish_args,NULL)
};
#undef CMD

static void image_help(FILE *stream) {
    for(size_t i=0;i<sizeof(commands)/sizeof(commands[0]);++i)
        fprintf(stream,"%s %s\n",commands[i].verb,commands[i].template);
}

int main(int argc,char **argv) {
    if(dolly_dos_is_help(argc-1,argv+1)){image_help(stdout);return 0;}
    const ImageArgs *cmd=NULL;
    for(size_t i=0;argc>1 && i<sizeof(commands)/sizeof(commands[0]);++i) {
        if(dolly_dos_equal(argv[1],commands[i].verb) || dolly_dos_equal(argv[1],commands[i].legacy)){
            cmd=&commands[i];break;
        }
    }
    if(!cmd){fputs("Specify a command. Templates:\n",stderr);image_help(stderr);return 2;}
    if(dolly_dos_is_help(argc-2,argv+2)){puts(cmd->template);return 0;}
    if(!strcmp(argv[1],cmd->legacy) &&
       !dolly_dos_has_keywords(argc-2,argv+2,cmd->spec,cmd->size))
        return image_legacy(argc,argv);
    const char *v[7];
    const char *problem=dolly_dos_parse(argc-2,argv+2,cmd->spec,cmd->size,v);
    if(!problem && cmd->spec==hfs_convert_args && v[3] && v[4])
        problem="Choose MACCE or MACROMAN, not both.";
    if(!problem && cmd->spec==hfs_write_args && ((!v[3])!=(!v[4])))
        problem="Provide START and SOURCESECTORS together.";
    if(!problem && cmd->spec==hfs_resize_args && ((!v[2])!=(!v[3])))
        problem="Provide START and SOURCESECTORS together.";
    if(!problem && cmd->spec==hfs_args && ((!v[1])!=(!v[2])))
        problem="Provide START and SECTORS together.";
    if(!problem && cmd->spec==export_args && v[2] && v[3])problem="Choose ENTRY or WHOLE, not both.";
    if(!problem && cmd->spec==resize_pfs_args &&
       ((!v[1])==(!v[3]) || (v[1] && !strcmp(v[1],"--preview"))))
        problem="Choose TO or PREVIEW, not both.";
    if(problem){fprintf(stderr,"%s Template: %s %s\n",problem,cmd->verb,cmd->template);return 2;}
    char *old[9]={argv[0],cmd->legacy};
    int used=2;
    if(cmd->spec==resize_pfs_args) {
        old[used++]=(char *)v[0];
        old[used++]=v[3]?"--preview":(char *)v[1];
        old[used++]=(char *)v[2];
    }else{
        /* A named block size may omit the optional reserved block count. */
        if(cmd->spec==resize_ffs_args && v[6] && !v[5])v[5]="2";
        /* Normalize into the unchanged operation dispatcher. It only
         * reads the strings and retains all preflight and write guards. */
        for(size_t i=0;i<cmd->size;++i)if(v[i])
            old[used++]=cmd->spec==hfs_convert_args && i==4?"--mac-roman":
                        (cmd->spec[i].flags&DOLLY_ARG_SWITCH)?cmd->legacy_switch:(char *)v[i];
    }
    return image_legacy(used,old);
}
