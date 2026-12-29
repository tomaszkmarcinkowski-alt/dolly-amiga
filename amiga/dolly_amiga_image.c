#include "dolly_amiga_locale.h"
#include "dolly_amiga_retry_settings.h"
#include "dolly_amiga_image.h"
#include "dolly_apple_media.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_endpoint_picker.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_device_query.h"
#include "dolly_checksum.h"
#include "dolly_dly_reader.h"
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
#include "dolly_shapeshifter_resize.h"
#include "dolly_amiga_partition_scan.h"
#endif
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* These helpers run only during review or one-shot setup. Keep the
 * actual transfer, scan and codec loops at the normal optimization level. */
#if defined(__GNUC__) && !defined(__clang__) && defined(__OPTIMIZE__)
#define TRANSFER_UI_SIZE __attribute__((optimize("Os")))
#else
#define TRANSFER_UI_SIZE
#endif

extern struct DosLibrary *DOSBase;

#define SPLIT_PART_BYTES (UINT32_C(256)*1024*1024)

typedef struct DollyImageDrawer {
    struct DollyImageDrawer *previous;
    BPTR lock;
    uint32_t first,last;
    int published;
} DollyImageDrawer;

static int select_split(DollyWarning *warning) {
    DollyAmigaImage *image=warning->context;
    image->split=1;
    image->format_dly=1;
    return 1;
}

TRANSFER_UI_SIZE static int check_file_destination(DollyAmigaImage *image,BPTR drawer,DollyWarnings *warnings,
                                  uint64_t payload,uint64_t encoded,
                                  uint64_t single_bytes,uint64_t split_parts) {
    struct InfoData info={0};
    int known=Info(drawer,&info)!=0;
    char message[420],required[21],capacity[21],available[21],missing[21],filesystem[24];
    uint64_t total,free_bytes;
    DollyWarning *warning;
    if(known && info.id_DiskState==ID_WRITE_PROTECTED) {
        image->failure=DOLLY_TEXT(IMGRC_PROTECTED);
        return 0;
    }
    image->failure=DOLLY_TEXT(IMGRC_WARNINGS);
    if(split_parts) {
        char count[21];
        dolly_surface_log_decimal(required,single_bytes);
        dolly_surface_log_decimal(count,split_parts);
        if(known)
            snprintf(filesystem,sizeof(filesystem),"0x%08lX",(unsigned long)(uint32_t)info.id_DiskType);
        else strcpy(filesystem,"unknown");
        const int n=snprintf(message,sizeof(message),
             DOLLY_FORMAT(IMGRC_SPLIT_DETAILS,"Destination: AmigaDOS V%u, filesystem %s. %s%s bytes. "
             "%s The image must be split into %s IFF DOLY parts with checksums. %s"
             "Confirm to continue, or Cancel."),
             (unsigned)DOSBase->dl_lib.lib_Version,filesystem,
             image->codec?DOLLY_TEXT(IMGRC_SIZE_ESTIMATE):DOLLY_TEXT(IMGRC_SIZE_EXACT),required,
             single_bytes>INT32_MAX?
                 DOLLY_TEXT(IMGRC_FILE_LIMIT):
                 DOLLY_TEXT(IMGRC_CHUNK_LIMIT),
             count,image->format_dly?"":DOLLY_TEXT(IMGRC_UNCOMPRESSED));
        if(n<0 || (size_t)n>=sizeof(message))return 0;
        warning=dolly_warning_add(warnings,DOLLY_TEXT(XFER_SPLIT),message,DOLLY_TEXT(XFER_CONFIRM_SPLIT));
        if(!warning)return 0;
        warning->action=select_split;
        warning->context=image;
    }
    if(!known || info.id_BytesPerBlock<=0 || info.id_NumBlocks<=0 ||
       info.id_NumBlocksUsed<0 || info.id_NumBlocksUsed>info.id_NumBlocks)
        return dolly_warning_add(warnings,DOLLY_TEXT(XFER_SPACE_UNKNOWN),
            DOLLY_TEXT(IMGRC_CAPACITY_UNKNOWN),DOLLY_TEXT(XFER_CONTINUE))!=NULL;
    total=(uint64_t)(uint32_t)info.id_NumBlocks*(uint32_t)info.id_BytesPerBlock;
    free_bytes=(uint64_t)(uint32_t)(info.id_NumBlocks-info.id_NumBlocksUsed)*(uint32_t)info.id_BytesPerBlock;
    if(free_bytes>=encoded)return 1;
    dolly_surface_log_decimal(required,image->codec?payload:encoded);
    dolly_surface_log_decimal(capacity,total);
    dolly_surface_log_decimal(available,free_bytes);
    dolly_surface_log_decimal(missing,encoded-free_bytes);
    const int n=snprintf(message,sizeof(message),
             DOLLY_FORMAT(IMGRC_SPACE_DETAILS,"Destination: image size %s%s bytes. Volume capacity %s bytes. "
             "Free space %s bytes. Short by %s%s bytes%s. "
             "Continue if you can free space before the destination fills, or Cancel."),
             image->codec?DOLLY_TEXT(IMGRC_UP_TO):"",required,capacity,available,
             image->codec?DOLLY_TEXT(IMGRC_UP_TO):"",missing,(image->format_dly || split_parts)?DOLLY_TEXT(IMGRC_OVERHEAD):"");
    if(n<0 || (size_t)n>=sizeof(message))return 0;
    return dolly_warning_add(warnings,DOLLY_TEXT(XFER_SPACE_INSUFFICIENT),message,DOLLY_TEXT(XFER_CONTINUE))!=NULL;
}

static int unused_name(const char *name) {
    BPTR lock=Lock((STRPTR)name,ACCESS_READ);
    if(lock) {
        UnLock(lock);
        return 0;
    }
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}

BPTR dolly_amiga_lock_image_drawer(const char *path,const char **name) {
    char drawer[256];
    const char *leaf=(const char *)FilePart((STRPTR)path);
    if(!leaf || !*leaf || !strcmp(leaf,".") || !strcmp(leaf,"..") || strlen(path)>=sizeof(drawer))
        return 0;
    size_t prefix=(size_t)(leaf-path);
    memcpy(drawer,path,prefix);
    drawer[prefix]=0;
    *name=leaf;
    return Lock((STRPTR)drawer,ACCESS_READ);
}

static int write_image(void *context,const void *data,size_t size) {
    DollyAmigaImage *image=context;
    return Write(image->file,(APTR)data,(LONG)size)==(LONG)size;
}
static int seek_image(void *context,uint32_t offset) {
    DollyAmigaImage *image=context;
    return Seek(image->file,(LONG)offset,OFFSET_BEGINNING)!=-1;
}
static int prepare_compression(DollyAmigaImage *image,DollyDlyCodec codec) {
    unsigned char *packed=malloc(image->dly.batch_bytes);
    uint16_t *hash=NULL;
    if(codec==DOLLY_DLY_LZSS)
        hash=malloc(DOLLY_DLY_HASH_SLOTS*sizeof(*hash));
    image->failure="Not enough memory for IFF DOLY compression.";
    if(packed && (codec!=DOLLY_DLY_LZSS || hash)) {
        image->failure="IFF DOLY image exceeds the single-file limit.";
        if(dolly_dly_compress(&image->dly,codec,packed,hash,seek_image))return 1;
    }
    free(hash);
    free(packed);
    return 0;
}
static void part_path(const DollyAmigaImage *image,uint32_t part,char path[528]) {
    if(part==1u)snprintf(path,528,"%s/%s.dly",image->partial,image->part_stem);
    else snprintf(path,528,"%s/%s.%03lu",image->partial,image->part_stem,(unsigned long)(part-1u));
}

/* Each destination owns a staging directory for a consecutive run of parts. */
static DollyImageDrawer *stage_split_drawer(const DollyAmigaImage *image,BPTR lock) {
    DollyImageDrawer *group=calloc(1,sizeof(*group));
    BPTR previous,staging=0;
    if(!group)return NULL;
    previous=CurrentDir(lock);
    if(unused_name(image->name))staging=CreateDir((STRPTR)image->partial);
    CurrentDir(previous);
    if(!staging) {
        free(group);
        return NULL;
    }
    UnLock(staging);
    group->lock=lock;
    return group;
}

static void use_split_drawer(DollyAmigaImage *image,DollyImageDrawer *group) {
    group->first=image->parts+1u;
    group->last=image->parts;
    group->previous=image->drawers;
    image->drawers=group;
    image->drawer=group->lock;
}

static int open_part(DollyAmigaImage *image) {
    DollySurfaceScan *reader=&image->reader;
    BPTR previous;
    uint64_t sectors=reader->total-reader->processed;
    image->part_start=reader->processed;
    image->part_errors=reader->errors;
    image->part_opened=0;
    if(image->split) {
        if(sectors>image->part_sectors)sectors=image->part_sectors;
        part_path(image,image->parts+1u,image->staged_file);
    }
    image->part_end=reader->processed+sectors;
    if(image->format_dly) {
        free(image->dly.hash);
        free(image->dly.packed);
        image->failure="Cannot initialize the IFF DOLY part.";
        if(!dolly_dly_init(&image->dly,reader->first_lba+reader->processed,sectors,
                           reader->sector_bytes,reader->transfer_bytes) ||
           (image->codec && !prepare_compression(image,image->codec)))return 0;
    }
    previous=CurrentDir(image->drawer);
    image->file=Open((STRPTR)image->staged_file,MODE_NEWFILE);
    CurrentDir(previous);
    image->failure="Could not create the temporary image file.";
    if(!image->file)return 0;
    ++image->parts;
    image->part_opened=1;
    if(image->drawers)image->drawers->last=image->parts;
    if(image->format_dly) {
        int begun;
        if(image->split) {
            DollyDlySetInfo set={
                reader->first_lba,reader->total,reader->sector_bytes,
                (uint32_t)((reader->total-1u)/image->part_sectors+1u),image->part_sectors,
                image->parts,image->set_id
            };
            begun=dolly_dly_begin_set(&image->dly,write_image,image,&set);
        } else begun=dolly_dly_begin(&image->dly,write_image,image);
        if(!begun) {
            image->failure="Could not write the IFF DOLY header.";
            return 0;
        }
    }
    image->failure=NULL;
    return 1;
}

static int finish_part(DollyAmigaImage *image) {
    if(image->resuming && image->codec) {
        image->resume_dirty=1;
        image->resume_header_dirty=1;
    }
    if(image->format_dly && !dolly_dly_finish(&image->dly)) {
        image->failure="IFF DOLY image is incomplete.";
        return 0;
    }
    if(!image->resuming) {
        if(!Close(image->file))image->failure="Could not close the temporary image.";
        image->file=0;
    }
    if(!image->failure)
        image->closed_bytes+=image->format_dly?image->dly.emitted:
                           (image->part_end-image->part_start)*image->reader.sector_bytes;
    return image->failure==NULL;
}

static void release_split(DollyAmigaImage *image,int commit) {
    DollyImageDrawer *group;
    int preserve=0;
    if(image->file)Close(image->file);
    image->file=0;
    if(commit)for(group=image->drawers;group;group=group->previous) {
        BPTR previous;
        if(group->last<group->first)continue;
        previous=CurrentDir(group->lock);
        group->published=unused_name(image->name) &&
                         Rename((STRPTR)image->partial,(STRPTR)image->name);
        CurrentDir(previous);
        if(!group->published) {
            DollyImageDrawer *rollback;
            image->failure="Could not publish all image parts. Check the destination drawers.";
            preserve=1;
            for(rollback=image->drawers;rollback!=group;rollback=rollback->previous) {
                if(!rollback->published)continue;
                previous=CurrentDir(rollback->lock);
                if(unused_name(image->partial) &&
                   Rename((STRPTR)image->name,(STRPTR)image->partial))rollback->published=0;
                CurrentDir(previous);
            }
            break;
        }
    }
    while((group=image->drawers)!=NULL) {
        BPTR previous=CurrentDir(group->lock);
        if(!commit) {
            char path[528];
            while(group->last>=group->first) {
                part_path(image,group->last--,path);
                DeleteFile((STRPTR)path);
            }
        }
        if(!preserve && !group->published &&
           !DeleteFile((STRPTR)image->partial))
            image->failure="Incomplete image remains in a .part drawer.";
        CurrentDir(previous);
        UnLock(group->lock);
        image->drawers=group->previous;
        free(group);
    }
    image->drawer=0;
}

static int discard_failed_part(DollyAmigaImage *image) {
    BPTR previous;
    int removed;
    if(image->file)Close(image->file);
    image->file=0;
    if(!image->part_opened)return 1;
    previous=CurrentDir(image->drawer);
    removed=DeleteFile((STRPTR)image->staged_file) || unused_name(image->staged_file);
    CurrentDir(previous);
    if(!removed)return 0;
    --image->parts;
    image->drawers->last=image->parts;
    image->part_opened=0;
    return 1;
}

TRANSFER_UI_SIZE static int find_split_destination(DollyAmigaImage *image) {
    DollySurfaceScan *reader=&image->reader;
    DollyWarnings warnings={.window_title=DOLLY_TEXT(IMGRC_RETRY_TITLE),
                            .keep_text=DOLLY_TEXT(IMGRC_RETRY_CHECK)};
    int opened=0;
    while(image->split && image->drawers && image->failure) {
        char path[256],message[420];
        BPTR drawer;
        const char *problem;
        uint64_t sectors=image->part_end-image->part_start;
        uint64_t payload=sectors*reader->sector_bytes;
        uint64_t chunks=(payload-1u)/reader->transfer_bytes+1u;
        uint64_t required=payload+dolly_dly_overhead(chunks,1,image->codec!=DOLLY_DLY_RAW)+
                          DOLLY_DLY_NUMBERED_MSET_BYTES;
        const int n=snprintf(message,sizeof(message),DOLLY_FORMAT(IMGRC_PART_RETRY,"Part %lu: %s Choose a new destination to retry it from the beginning."),
                 (unsigned long)(image->parts+(image->part_opened?0u:1u)),image->failure);
        if(n<0 || (size_t)n>=sizeof(message))break;
        /* A rejected destination invalidates its approvals, not the window. */
        struct Window *window=warnings.retained_window;
        warnings.retained_window=NULL;
        dolly_warnings_clear(&warnings);
        warnings.retained_window=window;
        if(!dolly_warning_add(&warnings,DOLLY_TEXT(XFER_PART_FAILED),message,DOLLY_TEXT(XFER_CHOOSE_DRAWER))) {
            image->failure=DOLLY_TEXT(IMGRC_RETRY_WARNING_FAIL);
            break;
        }
        if(!dolly_warnings_choose_and_keep(image->parent,&warnings,0) ||
           !dolly_amiga_pick_titled_drawer(warnings.retained_window,path,DOLLY_TEXT(IMGRC_RETRY_DRAWER)))break;
        warnings.select_one=0;
        drawer=Lock((STRPTR)path,ACCESS_READ);
        if(!drawer) {
            image->failure=DOLLY_TEXT(IMGRC_DRAWER_OPEN_FAIL);
            continue;
        }
        if(!dolly_amiga_read_guard_allows_lock(reader->mount_guard,drawer))
            problem=DOLLY_TEXT(IMGRC_RETRY_SOURCE_LOCK);
        else
            problem=dolly_amiga_guard_file_transfer(&warnings,drawer,&reader->device,
                            reader->first_lba*reader->sector_bytes,reader->total*reader->sector_bytes);
        if(!problem && !check_file_destination(image,drawer,&warnings,payload,required,required,0))
            problem=image->failure;
        if(problem) {
            UnLock(drawer);
            image->failure=problem;
            continue;
        }
        char retry[340];
        const int answer=snprintf(retry,sizeof(retry),DOLLY_FORMAT(IMGRC_RETRY_CONFIRM,"Destination: %s\nRetry this part from its first sector."),path);
        if(answer<0 || (size_t)answer>=sizeof(retry) ||
           !dolly_warning_add(&warnings,DOLLY_TEXT(XFER_RETRY_PART),retry,DOLLY_TEXT(XFER_RETRY))) {
            UnLock(drawer);
            image->failure=DOLLY_TEXT(IMGRC_RETRY_CONFIRM_FAIL);
            break;
        }
        if(!dolly_warnings_review(image->parent,&warnings)) {
            UnLock(drawer);
            image->failure=DOLLY_TEXT(IMGRC_RETRY_CANCELLED);
            break;
        }
        if(!dolly_amiga_read_guard_check(reader->mount_guard)) {
            UnLock(drawer);
            image->failure=DOLLY_TEXT(IMGRC_RETRY_SOURCE_CHANGED);
            break;
        }
        {
            DollyImageDrawer *next=stage_split_drawer(image,drawer);
            if(!next) {
                UnLock(drawer);
                image->failure=DOLLY_TEXT(IMGRC_RETRY_STAGE_FAIL);
                continue;
            }
            if(!discard_failed_part(image)) {
                BPTR previous=CurrentDir(drawer);
                DeleteFile((STRPTR)image->partial);
                CurrentDir(previous);
                UnLock(drawer);
                free(next);
                image->failure=DOLLY_TEXT(IMGRC_RETRY_REMOVE_FAIL);
                break;
            }
            use_split_drawer(image,next);
        }
        reader->processed=image->part_start;
        reader->errors=image->part_errors;
        dolly_surface_log_discard_from(&reader->log,reader->first_lba+reader->processed);
        if((opened=open_part(image)))break;
    }
    dolly_warnings_clear(&warnings);
    return opened;
}

static int retry_split_part(DollyAmigaImage *image) {
    if(image->transfer_activity)image->transfer_activity(0);
    int opened=find_split_destination(image);
    if(opened && image->transfer_activity)image->transfer_activity(1);
    return opened;
}

static void release(DollyAmigaImage *image,int commit) {
    dolly_warnings_clear(&image->resume_review);
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    const char *cleanup=dolly_amiga_raw_output_close(&image->hfs_output,commit);
    if(cleanup)image->failure=cleanup;
    dolly_amiga_hfs_close(&image->hfs);
    dolly_block_close(image->hfs_guarded_source);
    image->hfs_guarded_source=NULL;
#endif
    dolly_block_close(image->resume_decoded);
    image->resume_decoded=NULL;
    if(image->drawers)release_split(image,commit);
    if(image->staging && !image->keep_staging) {
        BPTR previous=CurrentDir(image->drawer);
        if(!commit && image->resuming && image->resume_dirty && image->file) {
            LONG bytes=(LONG)image->resume_bytes;
            int header_ok=1;
            if(image->resume_header_dirty) {
                unsigned char length[4];
                dolly_dlrp_u32(length,image->dly.file_bytes-8u);
                header_ok=seek_image(image,4) && write_image(image,length,sizeof(length));
            }
            if(SetFileSize(image->file,bytes,OFFSET_BEGINNING)!=bytes || !header_ok)
                image->failure="Could not roll back the retained image. Keep the .part drawer.";
        }
        if(image->file && !Close(image->file) && (commit || image->resume_dirty)) {
            image->failure="Could not close the temporary image.";
            commit=0;
        }
        image->file=0;
        if(commit && (!unused_name(image->name) ||
                      !Rename((STRPTR)image->staged_file,
                              (STRPTR)image->name))) {
            image->failure=image->resuming?"Could not publish image. Image remains in the .part drawer.":
                                           "Could not publish image. Check destination.";
            commit=0;
        }
        if(commit || !image->resuming) {
            if(!commit && !unused_name(image->staged_file))DeleteFile((STRPTR)image->staged_file);
            if(!DeleteFile((STRPTR)image->partial) && !commit)
                image->failure="Incomplete image remains in the .part drawer.";
        }
        image->staging=0;
        CurrentDir(previous);
    }
    if(image->drawer) {
        UnLock(image->drawer);
        image->drawer=0;
    }
    dolly_surface_close(&image->reader);
    free(image->resume_buffer);
    image->resume_buffer=NULL;
    free(image->dly.hash);
    free(image->dly.packed);
    image->dly.hash=NULL;
    image->dly.packed=NULL;
}
void dolly_image_cancel(DollyAmigaImage *image) {
    release(image,0);
}

static DollyAppleMedia apple_image_format(const DollySurfaceScan *reader) {
    if(!reader->is_rdb_partition || reader->outside_range!=DOLLY_RANGE_STRICT || reader->sector_bytes!=512u)
        return DOLLY_APPLE_UNKNOWN;
    return dolly_apple_media_probe(reader->source,reader->first_lba*512u,reader->total*512u);
}

int dolly_image_source_requires_raw(const DollyEndpoint *source,struct Window *parent) {
    DollySurfaceScan reader={0};
    DollyWarnings warnings={0};
    DollyAppleMedia format=DOLLY_APPLE_UNKNOWN;
    if(source->kind!=DOLLY_ENDPOINT_PARTITION && source->kind!=DOLLY_ENDPOINT_LOGICAL)return 0;
    if(dolly_surface_open(&reader,source,parent,DOLLY_IO_SOURCE,0,&warnings) && !warnings.count)
        format=apple_image_format(&reader);
    dolly_surface_close(&reader);
    dolly_warnings_clear(&warnings);
    return format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(format);
}

/* Fill and review choices without creating output or replacing the source extent. */
static int choose_apple_export(DollyAmigaImage *image,const DollyAppleMap *map,
                               uint64_t bytes,DollyAppleVolume *selected,DollyWarnings *review) {
    char amount[21],details[340];
    unsigned choices[DOLLY_APPLE_MAP_LIMIT+1u];
    int choice=0;
    image->failure=DOLLY_TEXT(IMGRC_APM_CHOICES_FAIL);
    review->choice_capacity=map->count+1u;
    review->choices=calloc(review->choice_capacity,sizeof(*review->choices));
    if(!review->choices)return 0;
    if(dolly_shapeshifter_file_fits(bytes)) {
        dolly_surface_log_decimal(amount,bytes);
        const int n=snprintf(details,sizeof(details),
                 DOLLY_FORMAT(IMGRC_FULL_RAW,"Export %s bytes as an entire RAW disk. Includes the Apple Partition Map, "
                 "Macintosh driver and all volumes."),amount);
        if(n<0 || (size_t)n>=sizeof(details))goto done;
        choices[review->count]=0;
        if(!dolly_warning_add(review,DOLLY_TEXT(XFER_ENTIRE_DISK),details,DOLLY_TEXT(XFER_SELECT)))goto done;
    }
    for(unsigned i=0;i<map->count;++i) {
        const DollyAppleVolume *volume=&map->volumes[i];
        char title[46];
        if(!dolly_shapeshifter_file_fits(volume->partition_bytes))continue;
        dolly_surface_log_decimal(amount,volume->bytes);
        snprintf(title,sizeof(title),"%lu: %s",(unsigned long)volume->entry,
                 volume->name[0]?volume->name:DOLLY_TEXT(IMGRC_APPLE_VOLUME));
        const int n=snprintf(details,sizeof(details),DOLLY_FORMAT(IMGRC_EXPORT_PART,"Export Apple partition %lu as a FileDisk RAW volume.\n"
                 "\"%s\" | %s | %s bytes.\nCopies the selected volume data area."),
                 (unsigned long)volume->entry,volume->name,dolly_apple_media_name(volume->media),amount);
        if(n<0 || (size_t)n>=sizeof(details))goto done;
        choices[review->count]=i+1u;
        if(!dolly_warning_add(review,title,details,DOLLY_TEXT(XFER_SELECT)))goto done;
    }
    if(!review->count) {
        image->failure=DOLLY_TEXT(IMGRC_MAC_RAW_LIMIT);
        dolly_amiga_easy_request(image->parent,DOLLY_TEXT(XFER_CREATE_BLOCKED),image->failure,"OK",NULL,NULL);
        goto done;
    }
    choice=dolly_warnings_choose_and_keep(image->parent,review,0);
    if(!choice)image->failure="Operation cancelled.";
    else if(choices[(unsigned)choice-1u]) *selected=map->volumes[choices[(unsigned)choice-1u]-1u];
done:
    return choice;
}

int dolly_image_active(const DollyAmigaImage *image) {
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(image->hfs_output)return 1;
#endif
    return image->file!=0;
}

uint64_t dolly_image_total(const DollyAmigaImage *image) {
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(image->hfs_sectors)return image->hfs_sectors;
#endif
    return image->reader.total;
}

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
/* Keep the original range separate from output geometry. */
static int hfs_export_extent(const DollySurfaceScan *reader,unsigned index) {
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    int ok=0;
    const uint64_t start=reader->first_lba*512u,bytes=reader->total*512u;
    if(!map)return 0;
    if(dolly_amiga_partition_scan(reader->device.driver,reader->device.unit,&reader->geometry,map)
       && map->format==DOLLY_NATIVE_PARTITION_RDB && !map->rdb_capacity_mismatch && index<map->count) {
        const DollyNativePartition *part=&map->parts[index];
        ok=part->is_rdb && !part->outside_media && !part->rdb_overlaps_reserved &&
           part->start_bytes==start && part->length_bytes==bytes;
        for(unsigned i=0;ok && i<map->count;++i) {
            const DollyNativePartition *other=&map->parts[i];
            if(i==index || !other->length_bytes)continue;
            /* Difference form avoids an unchecked end addition. */
            if(other->start_bytes<=start?
               start-other->start_bytes<other->length_bytes:other->start_bytes-start<bytes)ok=0;
        }
    }
    free(map);
    return ok;
}

static DollyBlockReadResult hfs_guarded_read(void *context,uint64_t offset,void *buffer,size_t bytes) {
    DollySurfaceScan *reader=context;
    unsigned char *out=buffer,sector[512];
    const uint64_t start=reader->first_lba*512u,length=reader->total*512u;
    size_t done=0;
    if(offset<start || offset-start>length || bytes>length-(offset-start))
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    /* The retained bitmap is byte-granular, while device I/O requires
     * complete sectors. Use separate scratch storage for partial reads. */
    while(done<bytes) {
        const size_t within=(size_t)((offset+done)%512u),left=bytes-done;
        if(!within && left>=512u) {
            size_t count=left-left%512u;
            if(count>reader->transfer_bytes)count=reader->transfer_bytes;
            DollyBlockReadResult r=dolly_surface_read(reader,offset+done,out+done,count);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done+r.bytes_read};
            done+=count;
        } else {
            const size_t count=left<512u-within?left:512u-within;
            DollyBlockReadResult r=dolly_surface_read(reader,offset+done-within,sector,512u);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done};
            memcpy(out+done,sector+within,count);
            done+=count;
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}

static void hfs_borrowed_close(void *context) {(void)context;}

static int prepare_hfs_export(DollyAmigaImage *image,const DollyEndpoint *source,
                              uint64_t start,uint64_t bytes,const char *name) {
    DollyHfsPluginResult result;
    const DollyShapeExtent from={DOLLY_SHAPE_DEVICEDISK,start,bytes};
    const DollyShapeExtent to={DOLLY_SHAPE_FILEDISK,0,image->hfs_sectors*512u};
    if(!hfs_export_extent(&image->reader,source->partition)) {
        image->failure="The source RDB partition changed or overlaps another extent.";
        return 0;
    }
    if(dolly_block_open_backend(dolly_block_size(image->reader.source),hfs_guarded_read,
         hfs_borrowed_close,&image->reader,&image->hfs_guarded_source)!=DOLLY_BLOCK_OK) {
        image->failure="Could not open a guarded read-only HFS source.";
        return 0;
    }
    image->failure=dolly_shapeshifter_check_extents(image->hfs_guarded_source,from,to);
    if(!image->failure)
        image->failure=dolly_amiga_hfs_call(&image->hfs,DOLLY_HFS_OP_RESIZE_VIEW,
                                           image->hfs_guarded_source,start,bytes,image->hfs_sectors,&result);
    if(image->failure)return 0;
    if(!dolly_amiga_read_guard_check(image->reader.mount_guard) ||
       !hfs_export_extent(&image->reader,source->partition)) {
        image->failure="Source access or the RDB selection changed while planning HFS export.";
        return 0;
    }
    image->failure=dolly_amiga_raw_output_open(&image->hfs_output,image->drawer,name,to.bytes,
                                               image->reader.transfer_bytes);
    if(!image->failure)image->hfs_partition=source->partition;
    return image->failure==NULL;
}

static void step_hfs_export(DollyAmigaImage *image) {
    DollySurfaceScan *reader=&image->reader;
    uint64_t remaining=image->hfs_sectors-reader->processed;
    const uint64_t offset=reader->processed*512u;
    const uint32_t batch=reader->transfer_bytes/512u;
    const size_t count=(size_t)(remaining<batch?remaining:batch)*512u;
    DollyBlockReadResult read=dolly_block_read(image->hfs.view,offset,reader->buffer,count);
    if(!count || !dolly_amiga_read_guard_check(reader->mount_guard) ||
       read.status!=DOLLY_BLOCK_OK || read.bytes_read!=count) {
        image->failure="Could not read the verified HFS projection. No FileDisk was published.";
    } else if(dolly_amiga_raw_output_write(image->hfs_output,offset,reader->buffer,count,1)!=
              DOLLY_WRITE_VERIFIED) {
        image->failure="Could not write and read back the HFS output. No FileDisk was published.";
    }
    if(image->failure)return;
    reader->processed+=count/512u;
    if(reader->processed==image->hfs_sectors) {
        DollyBlockSource *staged=NULL;
        DollyHfsPluginResult checked;
        const uint64_t bytes=image->hfs_sectors*512u;
        if(!dolly_amiga_raw_output_reopen_readonly(image->hfs_output) ||
           dolly_block_open_backend(bytes,dolly_amiga_raw_output_read,hfs_borrowed_close,
                                   image->hfs_output,&staged)!=DOLLY_BLOCK_OK ||
           dolly_amiga_hfs_call(&image->hfs,DOLLY_HFS_OP_AUDIT,staged,0,bytes,0,&checked) ||
           checked.audit_status!=DOLLY_HFS_AUDIT_OK || !checked.detail.audit.ownership_scanned || !dolly_amiga_read_guard_check(reader->mount_guard) ||
           !hfs_export_extent(reader,image->hfs_partition)) {
            image->failure="Final HFS or source check failed. No FileDisk was published.";
        }
        dolly_block_close(staged);
        if(!image->failure) {
            release(image,1);
            if(!image->failure)image->closed_bytes=bytes;
        }
    }
}
#endif

int dolly_image_open(DollyAmigaImage *image,const DollyEndpoint *source,
                     const DollyEndpoint *target,struct Window *parent) {
    BPTR previous,staging;
    const char *name;
    uint64_t bytes,encoded,single_bytes,split_parts=0,chunks,overhead;
    uint64_t partition_start,partition_bytes;
    DollyAppleMap *apple=NULL;
    DollyAppleVolume selected={0};
    int needs_split;
    DollyWarnings warnings={0},layout={0};
    dolly_image_cancel(image);
    dolly_surface_log_clear(&image->reader.log);
    memset(image,0,sizeof(*image));
    image->parent=parent;
    image->failure="Choose RAW, HDF or IFF DOLY output.";
    if(target->kind!=DOLLY_ENDPOINT_FILE ||
       (target->image_format!=DOLLY_IMAGE_RAW &&
        target->image_format!=DOLLY_IMAGE_HDF &&
        target->image_format!=DOLLY_IMAGE_IFF_DOLY &&
        target->image_format!=DOLLY_IMAGE_IFF_FAST &&
        target->image_format!=DOLLY_IMAGE_IFF_COMPACT))return 0;
    if(!dolly_surface_open(&image->reader,source,parent,DOLLY_IO_SOURCE,0,&warnings)) {
        image->failure=image->reader.failure;
        goto fail;
    }
    image->failure="Invalid image filename or destination drawer.";
    image->drawer=dolly_amiga_lock_image_drawer(target->path,&name);
    if(!image->drawer)goto fail;
    partition_start=image->reader.first_lba*image->reader.sector_bytes;
    partition_bytes=image->reader.total*image->reader.sector_bytes;
    bytes=partition_bytes;
    DollyAppleMedia apple_format=apple_image_format(&image->reader);
    image->shapeshifter=apple_format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(apple_format);
    if(image->shapeshifter && target->image_format!=DOLLY_IMAGE_RAW) {
        image->failure=DOLLY_TEXT(IMGRC_NEEDS_RAW);
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_CREATE_BLOCKED),image->failure,"OK",NULL,NULL);
        goto fail;
    }
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(apple_format==DOLLY_APPLE_HFS && source->kind==DOLLY_ENDPOINT_PARTITION &&
       !dolly_amiga_operation_status(DOLLY_OPERATION_HFS) &&
       !image->reader.rdb_overlaps_reserved &&
       dolly_shapeshifter_partition_fits(partition_start,partition_bytes) &&
       dolly_shapeshifter_file_fits(partition_bytes)) {
        unsigned long sectors=(unsigned long)(partition_bytes/512u);
        layout.window_title=DOLLY_TEXT(IMGRC_HFS_TITLE);
        image->failure="Could not prepare HFS export choices.";
        if(!dolly_warning_add(&layout,DOLLY_TEXT(XFER_KEEP_VOLUME_SIZE),
                DOLLY_TEXT(IMGRC_HFS_KEEP),
                DOLLY_TEXT(IMGRC_KEEP_SIZE)) ||
           !dolly_warning_add(&layout,DOLLY_TEXT(XFER_RESIZE_HFS),
                DOLLY_TEXT(IMGRC_HFS_RESIZE),DOLLY_TEXT(IMGRC_RESIZE)))goto fail;
        int choice=dolly_warnings_choose_and_keep(parent,&layout,0);
        if(!choice) {
            image->failure="Operation cancelled.";
            goto fail;
        }
        if(choice==2) {
            if(!dolly_amiga_number_request(layout.retained_window,DOLLY_TEXT(IMGRC_FD_SIZE),
                DOLLY_TEXT(IMGRC_FD_SECTORS),&sectors)) {
                image->failure="Operation cancelled.";
                goto fail;
            }
            bytes=(uint64_t)sectors*512u;
            if(!dolly_shapeshifter_file_fits(bytes)) {
                image->failure="Enter a positive sector count for one RAW file smaller than 2 GiB.";
                dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_CREATE_BLOCKED),image->failure,"OK",NULL,NULL);
                goto fail;
            }
            image->hfs_sectors=sectors;
        }
    }
#endif
    if(apple_format==DOLLY_APPLE_APM) {
        apple=malloc(sizeof(*apple));
        if(!apple) {
            image->failure="Not enough memory to inspect the Apple Partition Map.";
            goto fail;
        }
        if(dolly_apple_media_inspect(image->reader.source,partition_start,partition_bytes,apple)!=DOLLY_APPLE_APM) {
            image->failure="Apple Partition Map changed during inspection.";
            goto fail;
        }
        if(!choose_apple_export(image,apple,partition_bytes,&selected,&layout))goto fail;
        if(selected.entry) {
            image->apple_entry=selected.entry;
            image->reader.first_lba+=selected.offset/512u;
            image->reader.total=selected.bytes/512u;
            bytes=selected.bytes;
        }
    }
    if(dolly_apple_media_is_volume(apple_format) &&
       !dolly_shapeshifter_file_fits(bytes)) {
        image->failure="ShapeShifter export exceeds the single RAW file limit of 2 GiB minus one sector.";
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_CREATE_BLOCKED),image->failure,"OK",NULL,NULL);
        goto fail;
    }
    image->format_dly=target->image_format!=DOLLY_IMAGE_RAW &&
                      target->image_format!=DOLLY_IMAGE_HDF;
    image->codec=target->image_format==DOLLY_IMAGE_IFF_FAST?DOLLY_DLY_PACKBITS:
                 target->image_format==DOLLY_IMAGE_IFF_COMPACT?DOLLY_DLY_LZSS:DOLLY_DLY_RAW;
    image->part_sectors=SPLIT_PART_BYTES/image->reader.transfer_bytes*
                       (image->reader.transfer_bytes/image->reader.sector_bytes);
    chunks=(bytes-1u)/image->reader.transfer_bytes+1u;
    overhead=image->format_dly?dolly_dly_overhead(chunks,1,image->codec!=DOLLY_DLY_RAW):0;
    single_bytes=overhead>UINT64_MAX-bytes?UINT64_MAX:bytes+overhead;
    needs_split=single_bytes>INT32_MAX ||
        (image->format_dly &&
         !dolly_dly_init(&image->dly,image->reader.first_lba,image->reader.total,
                         image->reader.sector_bytes,image->reader.transfer_bytes));
    encoded=single_bytes;
    if(needs_split) {
        split_parts=(image->reader.total-1u)/image->part_sectors+1u;
        if(split_parts>UINT32_MAX) {
            image->failure="Image requires too many parts.";
            goto fail;
        }
        overhead=dolly_dly_overhead(chunks,split_parts,image->codec!=DOLLY_DLY_RAW)+
                 split_parts*DOLLY_DLY_NUMBERED_MSET_BYTES;
        encoded=overhead>UINT64_MAX-bytes?UINT64_MAX:bytes+overhead;
    }
    if(!check_file_destination(image,image->drawer,&warnings,bytes,encoded,single_bytes,split_parts)) {
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_CREATE_BLOCKED),
                                 image->failure,"OK",NULL,NULL);
        goto fail;
    }
    image->failure=dolly_amiga_guard_file_transfer(&warnings,image->drawer,
                   &image->reader.device,partition_start,partition_bytes);
    if(image->failure) {
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_CREATE_BLOCKED),
                                 image->failure,"OK",NULL,NULL);
        goto fail;
    }
    if(layout.retained_window) {
        char details[420],amount[21];
        dolly_surface_log_decimal(amount,bytes);
        const int n=snprintf(details,sizeof(details),DOLLY_FORMAT(IMGRC_RAW_DEST,"Create a RAW image of %s bytes.\n"
                 "Destination: %s\nNo existing file will be replaced."),amount,target->path);
        image->failure=DOLLY_TEXT(IMGRC_MAC_CONFIRM_FAIL);
        if(n<0 || (size_t)n>=sizeof(details) ||
           !dolly_warning_add(&warnings,DOLLY_TEXT(XFER_CONFIRM_OUTPUT),details,DOLLY_TEXT(XFER_CREATE_IMAGE)) ||
           !dolly_warnings_prepend_kept(&warnings,&layout))goto fail;
        warnings.window_title=layout.window_title;
        free(layout.choices);
        layout.choices=NULL;
    }
    int salvage=dolly_amiga_continue_on_error();
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(image->hfs_sectors)salvage=0;
#endif
    if(salvage && !dolly_warning_add(&warnings,DOLLY_TEXT(DIALOG_CONTINUE_ERROR),
        DOLLY_TEXT(DIALOG_SALVAGE_WARNING),DOLLY_TEXT(XFER_PROCEED))) {
        image->failure="Cannot collect unreadable-sector warning.";
        goto fail;
    }
    if(!dolly_amiga_guard_read(&image->reader.mount_guard,parent,
                   &image->reader.device,partition_start,partition_bytes,image->drawer)) {
        image->failure="Cannot prepare source filesystem inhibition.";
        goto fail;
    }
    if(!dolly_warnings_review(parent,&warnings)) {
        image->failure="Operation cancelled.";
        goto fail;
    }
    dolly_warnings_clear(&warnings);
    if(!dolly_amiga_read_guard_check(image->reader.mount_guard)) {
        image->failure="Source filesystem changed before imaging.";
        goto fail;
    }
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(image->hfs_sectors) {
        if(prepare_hfs_export(image,source,partition_start,partition_bytes,name))return 1;
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_HFS_EXPORT_BLOCKED),image->failure,"OK",NULL,NULL);
        goto fail;
    }
#endif
    if(apple) {
        image->failure="Apple Partition Map or the selected volume changed before imaging.";
        if(dolly_apple_media_inspect(image->reader.source,partition_start,partition_bytes,apple)!=DOLLY_APPLE_APM)
            goto fail;
        if(selected.entry) {
            unsigned i=0;
            while(i<apple->count && apple->volumes[i].entry!=selected.entry)++i;
            if(i==apple->count || apple->volumes[i].offset!=selected.offset ||
               apple->volumes[i].bytes!=selected.bytes ||
               apple->volumes[i].partition_bytes!=selected.partition_bytes ||
               apple->volumes[i].media!=selected.media ||
               strcmp(apple->volumes[i].name,selected.name))goto fail;
        }
        free(apple);
        apple=NULL;
    }

    image->reader.salvage_enabled=salvage;
    if(image->split) {
        static uint16_t sequence;
        struct DateStamp stamp;
        const char *suffix=strrchr(name,'.');
        size_t stem=suffix && suffix!=name?(size_t)(suffix-name):strlen(name);
        DateStamp(&stamp);
        image->set_id=((((uint64_t)(uint32_t)stamp.ds_Days*1440u+
                       (uint32_t)stamp.ds_Minute)*3000u+(uint32_t)stamp.ds_Tick)<<16) |
                      ++sequence;
        if(!image->set_id)image->set_id=1;
        memcpy(image->part_stem,name,stem);
        image->part_stem[stem]='\0';
    }
    strcpy(image->name,name);
    strcpy(image->partial,name);
    strcat(image->partial,".part");
    image->failure="Destination exists or temporary drawer could not be created.";
    if(image->split) {
        DollyImageDrawer *group=stage_split_drawer(image,image->drawer);
        if(!group)goto fail;
        use_split_drawer(image,group);
    } else {
        previous=CurrentDir(image->drawer);
        if(unused_name(image->name) && (staging=CreateDir((STRPTR)image->partial))) {
            image->staging=1;
            UnLock(staging);
            snprintf(image->staged_file,sizeof(image->staged_file),"%s/image",image->partial);
        }
        CurrentDir(previous);
        if(!image->staging)goto fail;
    }
    if(!open_part(image) && !retry_split_part(image))goto fail;
    image->failure=NULL;
    return 1;
fail:
    dolly_warnings_clear(&layout);
    free(layout.choices);
    free(apple);
    dolly_warnings_clear(&warnings);
    release(image,0);
    return 0;
}

static int plain_child(BPTR drawer,const char *name,LONG type,struct FileInfoBlock *fib) {
    if(!Examine(drawer,fib))return 0;
    while(ExNext(drawer,fib)) {
        if(!strcasecmp((const char *)fib->fib_FileName,name))return fib->fib_DirEntryType==type;
    }
    return 0;
}

TRANSFER_UI_SIZE static int lock_resume_image(DollyAmigaImage *image,const DollyDlrpImageResume *resume) {
    char drawer[256],expected[256];
    const char *path=resume->target.path;
    const char *name=(const char *)FilePart((STRPTR)path);
    size_t prefix=(size_t)(name-path);
    struct FileInfoBlock *fib;
    BPTR previous,stage=0,lock=0;
    image->failure="Checkpoint destination path is invalid or no longer resolves.";
    if(!prefix || !strchr(path,':') || !*name || !strcmp(name,".") ||
       !strcmp(name,"..") || strpbrk(name,":/"))return 0;
    memcpy(drawer,path,prefix);
    drawer[prefix]='\0';
    image->drawer=Lock((STRPTR)drawer,ACCESS_READ);
    if(!image->drawer || !NameFromLock(image->drawer,drawer,sizeof(drawer)))return 0;
    strcpy(expected,drawer);
    if(!AddPart((STRPTR)expected,(STRPTR)name,sizeof(expected)) || strcasecmp(expected,path))return 0;
    strcpy(image->name,name);
    snprintf(image->partial,sizeof(image->partial),"%s.part",name);
    snprintf(image->staged_file,sizeof(image->staged_file),"%s/image",image->partial);
    strcpy(expected,drawer);
    image->failure="Checkpoint does not name the expected .part/image.";
    if(!AddPart((STRPTR)expected,(STRPTR)image->staged_file,sizeof(expected)) ||
       strcasecmp(expected,resume->partial))return 0;
    fib=AllocDosObject(DOS_FIB,NULL);
    if(!fib) {
        image->failure="Not enough memory to inspect the retained image.";
        return 0;
    }
    previous=CurrentDir(image->drawer);
    image->failure="The final image filename already exists or is unavailable.";
    if(unused_name(name)) {
        image->failure="The .part drawer or its regular image file is missing.";
        if(plain_child(image->drawer,image->partial,ST_USERDIR,fib))
            stage=Lock((STRPTR)image->partial,ACCESS_READ);
        if(stage && plain_child(stage,"image",ST_FILE,fib)) {
            image->failure="The retained image could not be locked exclusively.";
            lock=Lock((STRPTR)image->staged_file,ACCESS_WRITE);
            if(lock) {
                image->failure="The retained image size or identity changed.";
                if(Examine(lock,fib) && fib->fib_DirEntryType==ST_FILE &&
                   fib->fib_Size==(LONG)resume->output_bytes) {
                    image->failure="The filesystem could not open the retained image lock.";
                    image->file=OpenFromLock(lock);
                    if(image->file)lock=0;
                }
            }
        }
    }
    if(lock)UnLock(lock);
    if(stage)UnLock(stage);
    CurrentDir(previous);
    FreeDosObject(DOS_FIB,fib);
    image->staging=image->file!=0;
    return image->staging;
}

static int resume_anchor(DollySurfaceScan *reader,uint64_t lba,uint32_t expected) {
    DollyChecksum checksum;
    DollyBlockReadResult result=dolly_surface_read(reader,lba*reader->sector_bytes,
                                                    reader->buffer,reader->sector_bytes);
    if(result.status!=DOLLY_BLOCK_OK || result.bytes_read!=reader->sector_bytes)return 0;
    dolly_checksum_init(&checksum);
    return dolly_checksum_update(&checksum,reader->buffer,reader->sector_bytes)==0 &&
           dolly_checksum_final(&checksum)==expected;
}

static DollyBlockReadResult read_resume_file(void *context,uint64_t offset,void *buffer,size_t bytes) {
    DollyAmigaImage *image=context;
    LONG got;
    if(!seek_image(image,(uint32_t)offset))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    got=Read(image->file,buffer,(LONG)bytes);
    if(got<0)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){got==(LONG)bytes?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT,(size_t)got};
}

/* The image owns the DOS handle; the decoder borrows it. */
static void close_resume_file(void *context) {
    (void)context;
}

int dolly_image_resume_open(DollyAmigaImage *image,const DollyDlrpImageResume *resume,
                            struct Window *parent) {
    DollySurfaceScan *reader=&image->reader;
    DollyWarnings *review=&image->resume_review;
    uint64_t remaining=(resume->sectors-resume->completed)*resume->sector_bytes;
    uint64_t encoded=remaining;
    DollyDlyWriter plan;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit;
    const char *tail;
    dolly_image_cancel(image);
    dolly_surface_log_clear(&image->reader.log);
    memset(image,0,sizeof(*image));
    image->parent=parent;
    review->window_title="Dolly - Resume image";
    review->keep_text="Verifying the retained image...";
    review->keep_window=1;
    image->resuming=1;
    image->resume_until=resume->completed;
    image->resume_bytes=resume->output_bytes;
    image->format_dly=resume->dly_file_bytes!=0;
    image->codec=resume->codec;
    image->failure="Checkpoint source path does not match its device.";
    if(resume->source.kind!=DOLLY_ENDPOINT_LOGICAL) {
        tail=dolly_amiga_parse_unit(resume->source.path,driver,sizeof(driver),&unit);
        if(!tail || strcmp(driver,resume->driver) || unit!=resume->unit ||
           (resume->source.kind==DOLLY_ENDPOINT_UNIT?*tail!=0:strlen(tail)<=3))goto fail;
    }
    if(!dolly_surface_open(reader,&resume->source,parent,DOLLY_IO_SOURCE,0,review)) {
        image->failure=reader->failure;
        goto fail;
    }
    DollyAppleMedia format=apple_image_format(reader);
    image->shapeshifter=format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(format);
    if(image->shapeshifter && (resume->target.image_format!=DOLLY_IMAGE_RAW ||
       !dolly_shapeshifter_file_fits(reader->total*reader->sector_bytes))) {
        image->failure="ShapeShifter export requires a single RAW file smaller than 2 GiB. Start a new export.";
        goto fail;
    }
    image->failure="Source identity, geometry or extent changed since the checkpoint.";
    if(strcmp(reader->device.driver,resume->driver) || reader->device.unit!=resume->unit ||
       strcmp(reader->device_name,resume->device_name) || reader->first_lba!=resume->first_lba ||
       reader->total!=resume->sectors || reader->sector_bytes!=resume->sector_bytes ||
       reader->geometry.block_count!=resume->capacity ||
       (uint32_t)reader->geometry.capacity_source!=resume->capacity_source ||
       reader->geometry.cylinders!=resume->cylinders || reader->geometry.heads!=resume->heads ||
       reader->geometry.sectors_per_track!=resume->sectors_per_track)goto fail;
    if(image->format_dly) {
        uint64_t total_bytes=reader->total*reader->sector_bytes;
        uint64_t chunks=(total_bytes-1u)/resume->batch_bytes+1u;
        image->failure="Current I/O batch is smaller than the checkpoint's IFF DOLY chunk.";
        if(resume->batch_bytes>reader->transfer_bytes)goto fail;
        image->failure="Invalid single-file IFF DOLY plan in checkpoint.";
        if(!dolly_dly_init(&image->dly,reader->first_lba,reader->total,
                           reader->sector_bytes,resume->batch_bytes))goto fail;
        if(total_bytes+dolly_dly_overhead(chunks,1,image->codec!=0)!=resume->dly_file_bytes)
            goto fail;
        plan=image->dly;
        plan.compression=image->codec;
        plan.file_bytes=resume->dly_file_bytes;
        if(remaining)
            encoded+=dolly_dly_overhead((remaining-1u)/resume->batch_bytes+1u,0,image->codec!=0);
    }
    if(!lock_resume_image(image,resume))goto fail;
    if(!check_file_destination(image,image->drawer,review,remaining,encoded,encoded,0))
        goto fail;
    image->failure=dolly_amiga_guard_file_transfer(review,image->drawer,
                         &reader->device,reader->first_lba*reader->sector_bytes,
                         reader->total*reader->sector_bytes);
    if(image->failure)goto fail;
    image->failure="Cannot prepare source filesystem inhibition.";
    if(!dolly_amiga_guard_read(&reader->mount_guard,parent,
                         &reader->device,reader->first_lba*reader->sector_bytes,
                         reader->total*reader->sector_bytes,image->drawer))goto fail;
    if(!dolly_warnings_review(parent,review)) {
        image->failure=NULL;
        goto fail;
    }
    /* The original endpoint belongs to the caller's stack. Reviewed rows
     * remain readable, but no longer offer settings or perform actions. */
    for(unsigned i=0;i<review->count;++i) {
        review->items[i]->settings=NULL;
        review->items[i]->action=NULL;
        review->items[i]->context=NULL;
    }
    image->failure="Source filesystem or checkpoint anchor sectors changed.";
    if(!dolly_amiga_read_guard_check(reader->mount_guard) ||
       ((resume->anchors&1u) && !resume_anchor(reader,resume->first_lba,resume->first_crc)) ||
       ((resume->anchors&2u) &&
        !resume_anchor(reader,resume->first_lba+resume->sectors-1,resume->last_crc)))goto fail;
    if(image->format_dly) {
        DollyBlockSource *container;
        DollyBlockStatus status;
        image->failure="Not enough memory to open the retained IFF DOLY prefix.";
        if(dolly_block_open_backend(resume->output_bytes,read_resume_file,close_resume_file,
                                    image,&container)!=DOLLY_BLOCK_OK)goto fail;
        status=dolly_dly_open_prefix(container,&image->resume_decoded,&plan,resume->completed);
        if(status!=DOLLY_BLOCK_OK) {
            dolly_block_close(container);
            if(status!=DOLLY_BLOCK_ENOMEM)
                image->failure="Invalid IFF DOLY header or committed prefix.";
            goto fail;
        }
    }
    image->failure="Not enough memory to verify the retained image.";
    image->resume_buffer=malloc(reader->transfer_bytes);
    if(!image->resume_buffer)goto fail;
    image->part_end=reader->total;
    review->keep_window=0;
    image->failure=NULL;
    return 1;
fail:
    release(image,0);
    return 0;
}

TRANSFER_UI_SIZE int dolly_image_resume_confirm(DollyAmigaImage *image,const DollyEndpoint *target) {
    char message[650],next[21],verified[21];
    DollyWarnings *review=&image->resume_review;
    BPTR previous;
    int available;
    const char *format=image->format_dly?(image->codec==DOLLY_DLY_PACKBITS?"IFF DOLY / Fast":
                         image->codec==DOLLY_DLY_LZSS?"IFF DOLY / Compact":"IFF DOLY"):
                         target->image_format==DOLLY_IMAGE_HDF?"HDF":"RAW";
    dolly_surface_log_decimal(next,image->reader.first_lba+image->resume_until);
    dolly_surface_log_decimal(verified,image->resume_until);
    snprintf(message,sizeof(message),
             "Create Image (%s)\nSource: %s\nDestination: %s\nVerified sectors: %s. Next LBA: %s.",
             format,image->reader.source_path,
             target->path,verified,next);
    if(!dolly_warning_add(review,DOLLY_TEXT(XFER_CHECKPOINT),message,"Resume")) {
        image->failure="Could not open the checkpoint review.";
        return 0;
    }
    available=dolly_warnings_review(image->parent,review);
    dolly_warnings_clear(review);
    if(!available)return 0;
    previous=CurrentDir(image->drawer);
    available=unused_name(image->name);
    CurrentDir(previous);
    if(!available || !dolly_amiga_read_guard_check(image->reader.mount_guard)) {
        image->failure="Source access or the destination changed during confirmation.";
        return 0;
    }
    free(image->resume_buffer);
    image->resume_buffer=NULL;
    dolly_block_close(image->resume_decoded);
    image->resume_decoded=NULL;
    if(image->format_dly) {
        if(image->codec && !prepare_compression(image,image->codec))return 0;
        if(!seek_image(image,image->resume_bytes) ||
           !dolly_dly_resume(&image->dly,write_image,image,image->resume_until,image->resume_bytes)) {
            image->failure="Could not position the IFF DOLY writer at the verified cursor.";
            return 0;
        }
    }
    image->reader.processed=image->resume_until;
    image->failure=NULL;
    return 1;
}

void dolly_image_step(DollyAmigaImage *image) {
    DollySurfaceScan *reader=&image->reader;
    uint64_t remaining,lba;
    size_t bytes;
    uint32_t sectors;
    DollyBlockReadResult result;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(image->hfs_output) {
        if(!image->failure)step_hfs_export(image);
        return;
    }
#endif
    if(!image->file || image->failure)return;
    if(image->resume_buffer && image->resume_checked==image->resume_until)return;
    remaining=image->resume_buffer?image->resume_until-image->resume_checked:
                                    image->part_end-reader->processed;
    if(!remaining) {
        if(finish_part(image))release(image,1);
        return;
    }
    lba=reader->first_lba+(image->resume_buffer?image->resume_checked:reader->processed);
    sectors=(image->resuming && image->format_dly?image->dly.batch_bytes:
                                                   reader->transfer_bytes)/reader->sector_bytes;
    if(!sectors)sectors=1;
    if(sectors>remaining)sectors=(uint32_t)remaining;
    bytes=(size_t)sectors*reader->sector_bytes;
    result=image->resume_buffer?dolly_surface_read(reader,lba*reader->sector_bytes,
                            reader->buffer,bytes):dolly_surface_payload_read(reader,lba*reader->sector_bytes,
                            reader->buffer,bytes);
    if(result.status!=DOLLY_BLOCK_OK || result.bytes_read!=bytes) {
        char position[21];
        dolly_surface_log_decimal(position,lba);
        snprintf(image->read_failure,sizeof(image->read_failure),
                 "Read failed at LBA %s. Image incomplete.",position);
        image->failure=image->read_failure;
        return;
    }
    if(image->resume_buffer) {
        int retained_ok;
        if(image->resume_decoded) {
            DollyBlockReadResult decoded=dolly_block_read(image->resume_decoded,
                image->resume_checked*reader->sector_bytes,image->resume_buffer,bytes);
            retained_ok=decoded.status==DOLLY_BLOCK_OK && decoded.bytes_read==bytes;
        } else retained_ok=Read(image->file,image->resume_buffer,(LONG)bytes)==(LONG)bytes;
        if(!retained_ok ||
           memcmp(image->resume_buffer,reader->buffer,bytes)) {
            char position[21];
            dolly_surface_log_decimal(position,lba);
            snprintf(image->read_failure,sizeof(image->read_failure),
                     "Retained image check failed at LBA %s.",position);
            image->failure=image->read_failure;
            return;
        }
        image->resume_checked+=sectors;
        return;
    }
    if(image->resuming)image->resume_dirty=1;
    if(!(image->dly.file_bytes?
         dolly_dly_append(&image->dly,reader->buffer,bytes):
         write_image(image,reader->buffer,bytes))) {
        image->failure="Write failed. Check free space on destination.";
        if(image->split && !retry_split_part(image))release(image,0);
        return;
    }
    reader->processed+=sectors;
    if(reader->processed==image->part_end) {
        if(!finish_part(image)) {
            if(image->split) {
                if(!retry_split_part(image))release(image,0);
            } else if(!image->file)release(image,0);
        } else if(reader->processed==reader->total) {
            release(image,1);
        } else if(!open_part(image) && !retry_split_part(image)) {
            release(image,0);
        }
    }
}
