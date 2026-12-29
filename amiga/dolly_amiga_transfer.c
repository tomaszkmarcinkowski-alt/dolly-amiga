#include "dolly_amiga_diagnostic_locale.h"
#include "dolly_amiga_locale.h"
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
#include "dolly_shapeshifter_resize.h"
#endif
#include "dolly_amiga_transfer.h"
#include "dolly_amiga_disk_vet.h"
#include "dolly_format.h"
#include "dolly_hfs_plus_catalog.h"
#include "dolly_allocation_probe.h"
#include "dolly_restore_check.h"
#include "dolly_rdb.h"
#include "dolly_checksum.h"
#include "dolly_clone_names.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_endpoint_picker.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_source.h"
#include "dolly_amiga_io_settings.h"
#include "dolly_amiga_partition_scan.h"
#include "dolly_amiga_image.h"
#include <exec/devices.h>
#include <exec/execbase.h>
#include <exec/io.h>
#include <dos/dosextens.h>
#include <dos/filehandler.h>
#include <resources/filesysres.h>
#include <libraries/expansionbase.h>
#include <libraries/expansion.h>
#include <proto/expansion.h>
#include <exec/memory.h>
#include <proto/exec.h>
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

struct ExpansionBase *ExpansionBase;

static int raw_endpoint(const DollyEndpoint *endpoint) {
    return endpoint->kind==DOLLY_ENDPOINT_UNIT || endpoint->kind==DOLLY_ENDPOINT_PARTITION;
}
static uint64_t start_of(const DollySurfaceScan *s) {
    return s->first_lba*s->sector_bytes;
}
static uint64_t length_of(const DollySurfaceScan *s) {
    return s->total*s->sector_bytes;
}
static int rdb_or_empty(const DollySurfaceScan *scan,const DollyEndpoint *endpoint,
                        const char *role,char *reason,size_t reason_size) {
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    int ok=0;
    const char *detail="Cannot allocate partition scan.";
    if(!map)goto report;
    if(dolly_amiga_partition_scan(scan->device.driver,scan->device.unit,&scan->geometry,map)) {
        detail="Only validated RDB or unpartitioned 512-byte media are supported.";
        if(endpoint->kind==DOLLY_ENDPOINT_UNIT) {
            ok=map->format==DOLLY_NATIVE_PARTITION_RDB && !map->rdb_capacity_mismatch;
            if(map->rdb_capacity_mismatch)detail=map->status;
        } else if(endpoint->partition<map->count) {
            const DollyNativePartition *part=&map->parts[endpoint->partition];
            char driver[DOLLY_PHYS_DRIVER_LEN];
            ULONG unit;
            const char *tail=dolly_amiga_parse_unit(endpoint->path,driver,sizeof(driver),&unit);
            ok=tail && *tail && !strcmp(tail+3,part->label) &&
               part->is_rdb && !part->outside_media &&
               part->start_bytes==start_of(scan) && part->length_bytes==length_of(scan);
        }
    } else {
        ok=endpoint->kind==DOLLY_ENDPOINT_UNIT && map->no_partition_table;
        detail=map->status;
    }
report:
    if(!ok)snprintf(reason,reason_size,"%s: %.140s\n%s",role,endpoint->path,detail);
    free(map);
    return ok;
}
static int smart_rdb_unchanged(const DollySurfaceScan *scan) {
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    unsigned i,matches=0;
    int ok=0;
    if(!map)return 0;
    if(dolly_amiga_partition_scan(scan->device.driver,scan->device.unit,&scan->geometry,map) &&
       map->format==DOLLY_NATIVE_PARTITION_RDB) {
        for(i=0;i<map->count;++i) {
            const DollyNativePartition *part=&map->parts[i];
            if(!part->outside_media && part->start_bytes==start_of(scan) &&
               part->length_bytes==length_of(scan)) {
                ++matches;
                ok=part->fs_block_bytes==scan->rdb_size_block &&
                   part->rdb_overlaps_reserved==scan->rdb_overlaps_reserved &&
                   part->sectors_per_block==scan->rdb_sectors_per_block &&
                   part->reserved_blocks==scan->rdb_reserved_blocks &&
                   part->preallocated_blocks==scan->rdb_preallocated_blocks &&
                   part->rdb_heads==scan->rdb_heads &&
                   part->rdb_blocks_per_track==scan->rdb_blocks_per_track &&
                   part->rdb_sector_origin==scan->rdb_sector_origin &&
                   part->low_cyl==scan->rdb_low_cyl && part->high_cyl==scan->rdb_high_cyl &&
                   part->dos_type==scan->rdb_dos_type &&
                   part->io_hints.present==scan->rdb_io.present &&
                   part->io_hints.mask==scan->rdb_io.mask &&
                   part->io_hints.buffer_memory==scan->rdb_io.buffer_memory &&
                   part->io_hints.max_transfer==scan->rdb_io.max_transfer;
            }
        }
    }
    free(map);
    return matches==1u && ok;
}

/* A selected Macintosh volume must not overwrite the outer RDB or
 * any neighboring PART, even if the RDB advertises overlapping ranges. */
static int apple_rdb_target_safe(const DollySurfaceScan *scan) {
    if(!scan->is_rdb_partition || scan->rdb_overlaps_reserved)return 0;
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    if(!map)return 0;
    int ok=dolly_amiga_partition_scan(scan->device.driver,scan->device.unit,&scan->geometry,map) &&
           map->format==DOLLY_NATIVE_PARTITION_RDB && !map->rdb_capacity_mismatch;
    unsigned matches=0;
    const uint64_t start=start_of(scan),bytes=length_of(scan);
    for(unsigned i=0;ok && i<map->count;++i) {
        const DollyNativePartition *part=&map->parts[i];
        if(part->is_rdb && !part->outside_media && !part->rdb_overlaps_reserved &&
           part->start_bytes==start && part->length_bytes==bytes)++matches;
        else if(part->outside_media || dolly_unit_relation(start,bytes,
                    part->start_bytes,part->length_bytes)!=DOLLY_UNIT_RANGE_DISJOINT)ok=0;
    }
    free(map);
    return ok && matches==1u;
}

TRANSFER_UI_SIZE static void describe_partition_table(const DollySurfaceScan *scan,char out[110]) {
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    if(!map) {
        strcpy(out,"Unknown (out of memory)");
        return;
    }
    dolly_amiga_partition_scan(scan->device.driver,scan->device.unit,&scan->geometry,map);
    if(map->format==DOLLY_NATIVE_PARTITION_RDB) {
        if(map->rdb_capacity_mismatch)snprintf(out,110,"%.109s",map->status);
        else strcpy(out,"RDB");
    }
    else if(map->format==DOLLY_NATIVE_PARTITION_MBR)
        strcpy(out,"MBR");
    else if(map->no_partition_table)
        strcpy(out,"No recognized partition table");
    else
        snprintf(out,110,"Unconfirmed: %.95s",map->status);
    free(map);
}

static int same_mount_extent(const DollyMountedVolume *a,const DollyMountedVolume *b) {
    return a->start==b->start && a->length==b->length &&
           a->block_bytes==b->block_bytes && a->dos_type==b->dos_type;
}

static int quiet_mount_matches(const DollyMountedVolume *old,const DollyMountedVolume *live) {
    return old && old->quiet_offline && !live->volume[0] && same_mount_extent(old,live) &&
           (!live->handler || (old->suspended && old->handler==live->handler));
}

static DollyBlockReadResult read_extent(void *context,uint64_t offset,
                                       void *data,size_t bytes) {
    DollyAmigaTransfer *transfer=context;
    DollySurfaceScan *source=&transfer->reader;
    DollyBlockReadResult result=dolly_surface_payload_read(source,start_of(source)+offset,data,bytes);
    if(result.status!=DOLLY_BLOCK_OK && source->failure)transfer->failure=source->failure;
    return result;
}

static DollyBlockReadResult read_hfs_clone_source(void *context,uint64_t offset,
                                                  void *buffer,size_t bytes) {
    DollyAmigaTransfer *t=context;
    unsigned char *out=buffer,sector[512];
    size_t done=0;
    const uint64_t size=length_of(&t->reader);
    if(offset>size || bytes>size-offset)return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    while(done<bytes) {
        const uint64_t pos=offset+done;
        const size_t within=(size_t)(pos%512u),left=bytes-done;
        if(!within && left>=512u) {
            const size_t batch=left-left%512u;
            DollyBlockReadResult r=read_extent(t,pos,out+done,batch);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done+r.bytes_read};
            if(r.bytes_read!=batch)return (DollyBlockReadResult){DOLLY_BLOCK_ESHORT,done+r.bytes_read};
            done+=batch;
        } else {
            DollyBlockReadResult r=read_extent(t,pos-within,sector,512u);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done};
            if(r.bytes_read!=512u)return (DollyBlockReadResult){DOLLY_BLOCK_ESHORT,done};
            const size_t n=left<512u-within?left:512u-within;
            memcpy(out+done,sector+within,n);
            done+=n;
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}
static void keep_reader(void *context) {
    (void)context; /* DollyAmigaTransfer owns the underlying reader. */
}
static DollyMountedVolume *find_mount(DollyMountList *list,const DollyMountedVolume *mount) {
    unsigned i;
    for(i=0;i<list->count;++i)
        if(list->entries[i].entry==mount->entry &&
           !strcasecmp(list->entries[i].device,mount->device))return &list->entries[i];
    return NULL;
}
static int destination_mounts_unchanged(DollyAmigaTransfer *t) {
    if(!t->check_target_mounts)return 1;
    if(!dolly_amiga_mounted_extents(&t->device,t->target.start,t->target.length,1,&t->observed_mounts))
        return 0;
    for(unsigned i=0;i<t->observed_mounts.count;++i) {
        const DollyMountedVolume *current=&t->observed_mounts.entries[i];
        if(!quiet_mount_matches(find_mount(&t->target_mounts,current),current))return 0;
    }
    return 1;
}

static int transfer_file_uses_mount(const DollyAmigaTransfer *t,const DollyMountedVolume *mount) {
    return dolly_amiga_restore_uses_mount(&t->image,mount) ||
           (t->sfs_working_parent && dolly_amiga_lock_uses_mount(t->sfs_working_parent,mount));
}

static int snapshot_destination_mounts(DollyAmigaTransfer *t) {
    if(!dolly_amiga_mounted_extents(&t->device,t->target.start,t->target.length,1,&t->target_mounts))
        return 0;
    for(unsigned i=0;i<t->target_mounts.count;++i) {
        const DollyMountedVolume *mount=&t->target_mounts.entries[i];
        if(transfer_file_uses_mount(t,mount)) {
            t->failure="An open image file uses a filesystem that must be taken offline.";
            return 0;
        }
        if(dolly_amiga_read_guard_has_mount(t->reader.mount_guard,mount)) {
            t->failure="A DOS device covers both source and destination.";
            return 0;
        }
    }
    return 1;
}

typedef struct WriteApproval {
    DollyAmigaTransfer *transfer;
    DollySurfaceScan *disk;
    DollyBlockSource *input;
    int known_driver;
} WriteApproval;

static int extent_anchors(DollyBlockSource *blocks,uint64_t start,uint64_t length,
                          uint32_t sector,void *buffer,uint32_t *first,uint32_t *last);

static int unmount_transfer_destination(DollyAmigaTransfer *t) {
    if(!dolly_amiga_mounted_extents(&t->device,t->target.start,t->target.length,1,&t->observed_mounts))
        return 0;
    /* Validate the full snapshot before requesting the first shutdown. */
    for(unsigned i=0;i<t->observed_mounts.count;++i) {
        const DollyMountedVolume *current=&t->observed_mounts.entries[i];
        const DollyMountedVolume *approved=find_mount(&t->target_mounts,current);
        if(transfer_file_uses_mount(t,current)) {
            t->failure="An open image file uses a filesystem that must be taken offline.";
            return 0;
        }
        if(!approved || approved->handler!=current->handler ||
           strcmp(approved->volume,current->volume) || !same_mount_extent(approved,current)) {
            t->failure="A destination mount changed during confirmation.";
            return 0;
        }
    }
    for(unsigned i=0;i<t->observed_mounts.count;++i) {
        const DollyMountedVolume *current=&t->observed_mounts.entries[i];
        DollyMountedVolume *approved=find_mount(&t->target_mounts,current);
        LONG dos_error;
        const char *problem=dolly_amiga_unmount_checked(current,&dos_error);
        /* Classic handlers may not implement ACTION_DIE. Keep an empty
         * registration inhibited only for the exact RDB partition being
         * written. A whole-disk write could invalidate its startup data. */
        if(problem && dos_error==ERROR_ACTION_NOT_KNOWN && current->handler &&
           !current->volume[0] &&
           (t->target_partition_dos_type&UINT32_C(0xfffffffc))==UINT32_C(0x444f5300) &&
           current->dos_type==t->target_partition_dos_type &&
           current->start==t->target.start && current->length==t->target.length &&
           current->block_bytes==t->target.sector_bytes &&
           dolly_amiga_inhibit_mount(current,1)) {
            *approved=*current;
            approved->suspended=1;
            approved->quiet_offline=1;
            continue;
        }
        if(problem) {
            if(dos_error==ERROR_ACTION_NOT_KNOWN)
                snprintf(t->validation_failure,sizeof(t->validation_failure),
                         "%.40s Handler does not support shutdown. Retry with it unmounted. DOS %ld.",
                         current->device,(long)dos_error);
            else if(dos_error)
                snprintf(t->validation_failure,sizeof(t->validation_failure),
                         "%.40s %s DOS error %ld.",current->device,problem,(long)dos_error);
            else
                snprintf(t->validation_failure,sizeof(t->validation_failure),
                         "%.40s %s",current->device,problem);
            t->failure=t->validation_failure;
            return 0;
        }
        t->destination_reload_needed=1;
    }
    return destination_mounts_unchanged(t);
}

static int qualified_extended_write(const DollyAmigaTransfer *t,struct IOStdReq *request,
                                    int known_driver) {
    if(!request->io_Device ||
       (!known_driver && !dolly_amiga_device_advertises_write(request)))return 0;
    const int legacy_scsi=!strcasecmp(t->device.driver,"scsi.device") &&
        request->io_Device->dd_Library.lib_Version<43u &&
        strncmp(t->device_name,"UAE-IDE ",8) && strcmp(t->device_name,"UAE-IDE");
    return (!legacy_scsi || dolly_amiga_legacy_override()) &&
           dolly_amiga_device_advertises_nsd64_write(request);
}

static int probe_extended_write(const DollyAmigaTransfer *t,int known_driver) {
    struct MsgPort *port=CreateMsgPort();
    if(!port)return 0;
    struct IOStdReq *request=CreateIORequest(port,sizeof(*request)+128u);
    int ok=0;
    if(request) {
        if(!OpenDevice((STRPTR)t->device.driver,t->device.unit,(struct IORequest *)request,0)) {
            ok=qualified_extended_write(t,request,known_driver);
            CloseDevice((struct IORequest *)request);
        }
        DeleteIORequest((struct IORequest *)request);
    }
    DeleteMsgPort(port);
    return ok;
}

static int prepare_approved_write(const WriteApproval *approval) {
    DollyAmigaTransfer *t=approval->transfer;
    DollySurfaceScan *disk=approval->disk;
    unsigned open_count;
    if(!unmount_transfer_destination(t)) {
        if(!t->failure)t->failure="Destination could not be taken offline.";
        return 0;
    }
    if(!extent_anchors(approval->input,0,
                       t->image.is_dly?disk->sector_bytes:dolly_block_size(approval->input),
                       disk->sector_bytes,disk->buffer,
                       &t->source_first_crc,&t->source_last_crc) ||
       !extent_anchors(disk->source,t->target.start,t->target.length,disk->sector_bytes,
                       disk->buffer,&t->target_first_crc,&t->target_last_crc)) {
        t->failure="Could not read both extent anchors.";
        return 0;
    }
    dolly_surface_close(disk);
    if(OpenDevice((STRPTR)t->device.driver,t->device.unit,(struct IORequest *)t->request,0)) {
        t->failure="Cannot open the destination for writing.";
        return 0;
    }
    t->opened=1;
    t->target.request=t->request;
    if(t->target.start+t->target.length>UINT64_C(0x100000000)) {
        if(!qualified_extended_write(t,t->request,approval->known_driver)) {
            t->failure="Destination extends beyond 4 GiB and the driver has no qualified NSD READ64/WRITE64 support.";
            return 0;
        }
        t->target.nsd64=1;
    } else if(!t->request->io_Device ||
              (!approval->known_driver && !dolly_amiga_device_advertises_write(t->request))) {
        t->failure="No qualified driver write or flush support.";
        return 0;
    }
    open_count=t->request->io_Device->dd_Library.lib_OpenCnt;
    if(open_count==t->minimum_opens)return 1;
    if(open_count<t->minimum_opens) {
        t->failure="Destination driver open count is below the expected minimum. Transfer blocked.";
        return 0;
    }
    /* Exec counts opens across every unit. Mount identity and extent
     * checks have already established that the destination is offline. */
    t->expected_opens=open_count;
    return 1;
}
static void release_inhibited_mounts(DollyAmigaTransfer *t,DollyMountList *list) {
    unsigned i;
    for(i=0;i<list->count;++i) {
        DollyMountedVolume *mount=&list->entries[i];
        if(mount->suspended && !dolly_amiga_inhibit_mount(mount,0)) {
            char message[120];
            snprintf(message,sizeof(message),"Could not re-enable \"%s\".",mount->device);
            dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_FS_STILL_DISMOUNTED),
                                    message,"OK",NULL,NULL);
        }
    }
    list->count=0;
}
int dolly_amiga_prepare_rdb_unmount(struct Window *parent,const char *driver,ULONG unit,
                 uint64_t capacity,BPTR image_lock,BPTR recovery_drawer) {
    DollyWarnings warnings={0};
    DollyAmigaTransfer *t;
    unsigned i;
    int ok=0;
    if(!dolly_amiga_probe_rom_scsi(unit)) {
        dolly_amiga_easy_request(parent,DOLLY_TEXT(VIEW_RESTORE_TITLE),
            DOLLY_TEXT(XFER_DRIVER_NOT_ROM_SCSI),"OK",NULL,NULL);
        return 0;
    }
    t=calloc(1,sizeof(*t));
    if(!t)return 0;
    t->parent=parent;
    t->check_target_mounts=1;
    t->image.lock=image_lock;
    snprintf(t->device.driver,sizeof(t->device.driver),"%s",driver);
    t->device.unit=unit;
    t->target.length=capacity;
    if(!snapshot_destination_mounts(t)) {
        dolly_amiga_easy_request(parent,DOLLY_TEXT(VIEW_RESTORE_TITLE),
             t->failure?t->failure:"Cannot inspect destination mounts.","OK",NULL,NULL);
        goto out;
    }
    for(i=0;i<t->target_mounts.count;++i) {
        if(dolly_amiga_lock_uses_mount(recovery_drawer,&t->target_mounts.entries[i])) {
            dolly_amiga_easy_request(parent,DOLLY_TEXT(VIEW_RESTORE_TITLE),
                DOLLY_TEXT(XFER_RECOVERY_DISTINCT_UNIT),"OK",NULL,NULL);
            goto out;
        }
    }
    ok=unmount_transfer_destination(t);
    if(!ok)dolly_amiga_easy_request(parent,DOLLY_TEXT(VIEW_RESTORE_TITLE),
             t->failure?t->failure:"Cannot verify that the destination is offline.","OK",NULL,NULL);
out:
    dolly_warnings_clear(&warnings);
    free(t);
    return ok;
}

static int target_idle(DollyAmigaTransfer *t) {
    unsigned opens;
    if(!t->request->io_Device || !destination_mounts_unchanged(t) || !dolly_amiga_read_guard_check(t->reader.mount_guard))return 0;
    opens=t->request->io_Device->dd_Library.lib_OpenCnt;
    if(opens<t->minimum_opens || opens>t->expected_opens)return 0;
    t->expected_opens=opens; /* Closing an approved handle cannot add access. */
    return 1;
}
static DollyBlockWriteStatus write_extent(void *context,uint64_t offset,
                                      const void *data,size_t bytes,int verify) {
    DollyAmigaTransfer *t=context;
    if(!target_idle(t)) {
        t->failure="Destination became busy. Write stopped.";
        return DOLLY_WRITE_REJECTED;
    }
    if(t->job.resume_read && offset==t->job.resume_committed) {
        DollyChecksum checksum;
        uint32_t sector=t->target.sector_bytes;
        DollyBlockReadResult anchor=dolly_amiga_write_target_read(&t->target,
            t->target.start+t->target.length-sector,t->resume_scratch,sector);
        dolly_checksum_init(&checksum);
        if(anchor.status!=DOLLY_BLOCK_OK || anchor.bytes_read!=sector ||
           dolly_checksum_update(&checksum,t->resume_scratch,sector) ||
           dolly_checksum_final(&checksum)!=t->target_last_crc) {
            t->failure="The original destination anchor changed before the replay.";
            return DOLLY_WRITE_REJECTED;
        }
    }
    {
        DollyBlockWriteStatus status=dolly_amiga_write_batch(&t->target,offset,data,bytes,verify);
        if(status!=DOLLY_WRITE_REJECTED)t->may_have_written=1;
        return status;
    }
}
static void close_transfer_io(DollyAmigaTransfer *t) {
    const char *cleanup=dolly_amiga_raw_output_close(&t->sfs_export,0);
    if(cleanup)t->failure=cleanup;
    if(t->opened && t->request)CloseDevice((struct IORequest *)t->request);
    if(t->request)DeleteIORequest((struct IORequest *)t->request);
    if(t->port)DeleteMsgPort(t->port);
    if(t->target.bounce)FreeMem(t->target.bounce,t->target.bounce_bytes);
    free(t->buffer);
    free(t->resume_scratch);
    t->resume_scratch=NULL;
    free(t->smart_ranges);
    t->smart_ranges=NULL;
    t->smart_range_count=t->smart_range_capacity=0;
    if(t->hfs.view && t->resized_extent==t->hfs.view)t->resized_extent=NULL;
    dolly_amiga_hfs_close(&t->hfs);
    dolly_block_close(t->resized_extent);
    t->resized_extent=NULL;
    dolly_amiga_plugin_close(&t->fs_plugin);
    dolly_block_close(t->sfs_working);
    t->sfs_working=NULL;
    t->sfs_working_parent=0;
    dolly_block_close(t->apm_extent);
    t->apm_extent=NULL;
    t->apm_original=NULL;
    dolly_block_close(t->copy_extent);
    dolly_amiga_restore_source_close(&t->image);
    dolly_surface_close(&t->reader);
    t->request=NULL;
    t->port=NULL;
    t->target.bounce=NULL;
    t->buffer=NULL;
    t->copy_extent=NULL;
    t->opened=0;
}
void dolly_amiga_transfer_close(DollyAmigaTransfer *t) {
    close_transfer_io(t);
    if(!t->may_have_written)
        release_inhibited_mounts(t,&t->target_mounts);
    else
        for(unsigned i=0;i<t->target_mounts.count;++i)
            if(t->target_mounts.entries[i].suspended)t->destination_reload_needed=1;
}

static DollyRestoreAssessment assess_image(const DollyAmigaTransfer *t,
                      DollyBlockSource *target,const DollyEndpoint *destination) {
    uint32_t sector=t->target.sector_bytes;
    DollyBlockSource *input=t->hfs_projection?t->resized_extent:t->image.blocks;
    DollyRestoreExtent image={input,0,dolly_block_size(input),
                             sector,DOLLY_RESTORE_UNKNOWN};
    DollyRestoreExtent disk={target,t->target.start,t->target.length,sector,
        destination->kind==DOLLY_ENDPOINT_UNIT?DOLLY_RESTORE_RDB_DISK:DOLLY_RESTORE_PARTITION};
    DollyRestoreAppleAction action=t->hfs_projection==DOLLY_HFS_PROJECTION_CONVERT?
        DOLLY_RESTORE_APPLE_HFS_CONVERT:t->hfs_projection==DOLLY_HFS_PROJECTION_RESIZE?
        DOLLY_RESTORE_APPLE_HFS_RESIZE:DOLLY_RESTORE_APPLE_RAW;
    return dolly_restore_assess_with_apple_action(&image,&disk,action);
}

/* Read using the same handle and bounce buffer that will submit writes. */
static DollyBlockReadResult read_target(void *context,uint64_t offset,
                                       void *buffer,size_t bytes) {
    DollyAmigaTransfer *t=context;
    const size_t limit=t->target.bounce_bytes;
    if(!limit || !bytes || offset>t->target.capacity || bytes>t->target.capacity-offset)
        return (DollyBlockReadResult){DOLLY_BLOCK_EINVAL,0};
    size_t copied=0;
    while(copied<bytes) {
        size_t chunk=bytes-copied>limit?limit:bytes-copied;
        DollyBlockReadResult read=dolly_amiga_write_target_read(&t->target,offset+copied,
                                                               (unsigned char *)buffer+copied,chunk);
        if(read.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){read.status,copied};
        copied+=chunk;
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,copied};
}

static DollyBlockReadResult read_resume_target(void *context,uint64_t offset,
                                              void *buffer,size_t bytes) {
    DollyAmigaTransfer *t=context;
    if(!target_idle(t))return (DollyBlockReadResult){DOLLY_BLOCK_EDEVICE,0};
    return read_target(t,t->target.start+offset,buffer,bytes);
}

static int resume_device_path(const DollyDlrpTransferExtent *extent) {
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit;
    const char *tail=dolly_amiga_parse_unit(extent->endpoint.path,driver,sizeof(driver),&unit);
    return tail && unit==extent->unit && !strcmp(driver,extent->driver) &&
           (extent->endpoint.kind==DOLLY_ENDPOINT_UNIT?!*tail:strlen(tail)>3);
}

static int resume_extent_matches(const DollyDlrpTransferExtent *extent,const DollySurfaceScan *scan,
                                  uint32_t sector) {
    return extent->unit==scan->device.unit && !strcmp(extent->driver,scan->device.driver) &&
           !strcmp(extent->name,scan->device_name) && sector==scan->sector_bytes &&
           extent->start==start_of(scan) && extent->length==length_of(scan) &&
           extent->capacity==scan->geometry.block_count*scan->sector_bytes &&
           extent->capacity_source==scan->geometry.capacity_source &&
           extent->cylinders==scan->geometry.cylinders && extent->heads==scan->geometry.heads &&
           extent->sectors_per_track==scan->geometry.sectors_per_track;
}

static int resume_anchors_match(const DollyDlrpTransferResume *resume,
                                uint32_t sf,uint32_t sl,uint32_t df,uint32_t dl) {
    /* A changed final anchor is ambiguous even if it was in the failed batch. */
    return sf==resume->source.first_crc && sl==resume->source.last_crc &&
           dl==resume->target.last_crc &&
           (resume->committed || resume->uncertain || df==resume->target.first_crc);
}

static int extent_anchors(DollyBlockSource *blocks,uint64_t start,uint64_t length,
                          uint32_t sector,void *buffer,uint32_t *first,uint32_t *last) {
    DollyChecksum checksum;
    if(dolly_block_read(blocks,start,buffer,sector).status!=DOLLY_BLOCK_OK)return 0;
    dolly_checksum_init(&checksum);
    dolly_checksum_update(&checksum,buffer,sector);
    *first=dolly_checksum_final(&checksum);
    if(length==sector) {
        *last=*first;
        return 1;
    }
    if(dolly_block_read(blocks,start+length-sector,buffer,sector).status!=DOLLY_BLOCK_OK)return 0;
    dolly_checksum_init(&checksum);
    dolly_checksum_update(&checksum,buffer,sector);
    *last=dolly_checksum_final(&checksum);
    return 1;
}

static int add_plugin_finding(void *context,const char *title,const char *details) {
    static const DollyMessage relocation_titles[]={
        DOLLY_MSG_RELOC_FFS_DATA,DOLLY_MSG_RELOC_FFS_BITMAP,
        DOLLY_MSG_RELOC_PFS_DATA,DOLLY_MSG_RELOC_SFS_DATA
    };
    const char *text=dolly_amiga_text_if_english(DOLLY_MSG_RELOC_PFS_VERIFY,details);
    for(unsigned i=0;i<sizeof(relocation_titles)/sizeof(relocation_titles[0]);i++) {
        const char *translated=dolly_amiga_text_if_english(relocation_titles[i],title);
        if(translated) {
            title=translated;
            break;
        }
    }
    return dolly_warning_add(context,title,text?text:details,"OK")!=NULL;
}

static DollyPluginRdbGeometry plugin_rdb_geometry(const DollySurfaceScan *disk) {
    return (DollyPluginRdbGeometry){disk->rdb_heads,disk->rdb_blocks_per_track,
        disk->rdb_low_cyl,disk->rdb_high_cyl,disk->rdb_size_block,
        disk->rdb_sectors_per_block,disk->rdb_sector_origin,disk->rdb_preallocated_blocks};
}

static ULONG minimum_mount_handler_version(ULONG type) {
    if(type==UINT32_C(0x50465303))return 0x00130002u;
    if(type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))return 0x00010117u;
    return 0;
}

TRANSFER_UI_SIZE static const char *review_rdb_copy_layout(struct Window *parent,const DollySurfaceScan *source,
                                          DollySurfaceScan *target,int supported_copy,int *outcome) {
    DollyWarnings review={.window_title=DOLLY_TEXT(XFER_RDB_TARGET_PLAN),.information_only=1};
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    DollyNativeRdbEdit edit={0};
    DollyRdbCopyPlan *plan=&edit.plan;
    UBYTE *snapshot=NULL,part[DOLLY_RDB_COPY_SECTOR_BYTES];
    char details[700],handler_text[152],first[21],last[21],recovery[256];
    const unsigned sector=sizeof(part);
    const uint64_t start=start_of(target),length=length_of(target);
    const int same_unit=!strcasecmp(source->device.driver,target->device.driver) &&
                        source->device.unit==target->device.unit;
    const char *error="Cannot allocate the destination RDB plan.";
    if(!map)goto done;
    error="The RDB plan requires two validated in-range partitions on 512-byte devices.";
    if(source->sector_bytes!=sector || target->sector_bytes!=sector ||
       target->rdb_overlaps_reserved || !smart_rdb_unchanged(source))goto done;
    error="The source and destination ranges overlap.";
    if(same_unit &&
       dolly_unit_relation(start_of(source),length_of(source),start,length)
           !=DOLLY_UNIT_RANGE_DISJOINT)goto done;
    error="Cannot verify the destination partition and its reserved RDB area.";
    if(!dolly_amiga_partition_scan(target->device.driver,target->device.unit,&target->geometry,map) ||
       map->format!=DOLLY_NATIVE_PARTITION_RDB || !map->rdb_backup_blocks)goto done;
    const DollyNativePartition *matched=NULL;
    for(unsigned i=0;i<map->count;++i) {
        const DollyNativePartition *entry=&map->parts[i];
        if(!entry->outside_media && entry->start_bytes==start && entry->length_bytes==length)
            matched=entry;
    }
    if(!matched || matched->dos_type!=target->rdb_dos_type ||
       matched->fs_block_bytes!=target->rdb_size_block ||
       matched->sectors_per_block!=target->rdb_sectors_per_block)goto done;
    edit.header_block=map->rdb_header_block;
    edit.descriptor_block=matched->descriptor_block;
    const int can_capture=supported_copy && matched->dos_type && !same_unit &&
        !strcmp(target->device.driver,"scsi.device") &&
        dolly_amiga_probe_rom_scsi(target->device.unit) && map->rdb_backup_blocks>=16u &&
        map->rdb_backup_blocks<=DOLLY_RDB_RESTORE_MAX_BLOCKS;
    const ULONG part_offset=edit.descriptor_block*sector;
    if(can_capture) {
        edit.snapshot_bytes=map->rdb_backup_blocks*sector;
        error="Cannot capture the reserved destination RDB for review.";
        if(edit.descriptor_block>=map->rdb_backup_blocks)goto done;
        snapshot=malloc(edit.snapshot_bytes);
        if(!snapshot)goto done;
        for(ULONG pos=0;pos<edit.snapshot_bytes;pos+=sector)
            if(dolly_block_read(target->source,pos,snapshot+pos,sector).status!=DOLLY_BLOCK_OK)
                goto done;
        edit.snapshot=snapshot;
    } else {
        error="Cannot read the destination PART sector.";
        if(dolly_block_read(target->source,(uint64_t)edit.descriptor_block*sector,
                            part,sector).status!=DOLLY_BLOCK_OK)goto done;
    }
    const DollyRdbCopyLayout desired={source->rdb_dos_type,source->rdb_size_block,
        source->rdb_sectors_per_block,source->rdb_sector_origin,
        source->rdb_reserved_blocks,source->rdb_preallocated_blocks};
    error=dolly_rdb_plan_copy_layout(snapshot?snapshot+part_offset:part,start,length,&desired,plan);
    if(error)goto done;
    if(plan->before.dos_type!=matched->dos_type || plan->before.block_bytes!=matched->fs_block_bytes ||
       plan->before.sectors_per_block!=matched->sectors_per_block) {
        error="The destination PART changed while building the RDB plan.";
        goto done;
    }
    DollyRdbHandler handler;
    const DollyRdbStatus status=snapshot?dolly_amiga_rdb_snapshot_handler(target->source,&edit,&handler):
        dolly_rdb_find_handler(target->source,edit.header_block,desired.dos_type,&handler);
    const ULONG minimum=minimum_mount_handler_version(desired.dos_type);
    const int classic=(desired.dos_type&UINT32_C(0xfffffffc))==UINT32_C(0x444f5300);
    const int handler_patches_supported=status==DOLLY_RDB_OK &&
        (handler.patch_flags&128u) && !(handler.patch_flags&0x47u);
    const int can_apply=snapshot &&
        ((handler_patches_supported && handler.version>=minimum) ||
         (status==DOLLY_RDB_NOT_FOUND && classic));
    if(status==DOLLY_RDB_OK) {
        snprintf(handler_text,sizeof(handler_text),
                 "Matching RDB handler: %lu.%lu, %lu checked LSEG blocks. %s",
                 (unsigned long)(handler.version>>16),(unsigned long)(handler.version&65535u),
                 (unsigned long)handler.segments,
                 !handler_patches_supported?"Unsupported handler patch flags.":
                 handler.version<minimum?"Below Dolly's minimum for runtime mount.":
                    "Mount and boot compatibility need verification.");
    } else if(status==DOLLY_RDB_NOT_FOUND)
        snprintf(handler_text,sizeof(handler_text),
                 "No exact handler in the destination RDB. Mounting or booting would require a compatible ROM or installed handler.");
    else
        snprintf(handler_text,sizeof(handler_text),
                 "Destination RDB handler could not be verified: %s.",dolly_rdb_status_name(status));
    dolly_format_decimal(first,start/sector);
    dolly_format_decimal(last,(start+length)/sector-1u);
    snprintf(details,sizeof(details),
        "Destination: %.100s\n"
        "Current DosType: 0x%08lx. Filesystem block: %lu B.\n"
        "Proposed DosType: 0x%08lx. Filesystem block: %lu B.\n"
        "Unchanged range: LBA %s to %s (inclusive).\n%s\n%s",
        target->source_path,(unsigned long)plan->before.dos_type,
        (unsigned long)(plan->before.block_bytes*plan->before.sectors_per_block),
        (unsigned long)plan->after.dos_type,
        (unsigned long)(plan->after.block_bytes*plan->after.sectors_per_block),first,last,handler_text,
        can_apply?"Apply RDB saves a recovery copy and changes the PART entry only. "
                  "Back up the destination data first. Its existing filesystem can become inaccessible. "
                  "You must select the destination again before starting the copy.":
                  "Preview only. Applying requires a supported copy mode, a separate ROM scsi.device unit, "
                  "a supported RDB and a suitable handler.");
    if(!can_apply) {
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_RDB_TARGET_PLAN),details,"OK",NULL,NULL);
        error=NULL;
        goto done;
    }
    error="Could not open the destination RDB plan.";
    DollyWarning *warning=dolly_warning_add(&review,"Destination layout",details,can_apply?"Apply RDB":NULL);
    if(!warning)goto done;
    warning->delay_seconds=10u;
    const int approved=dolly_warnings_review(parent,&review);
    error=NULL;
    if(!approved || !dolly_amiga_pick_rdb_file(parent,1,recovery))goto done;
    BPTR lock=dolly_amiga_lock_rdb_drawer(recovery);
    if(!lock) {
        error="Cannot lock the recovery drawer.";
        goto done;
    }
    DollyRdbRestoreResult result;
    DollyRdbRecoveryFile output={lock,recovery};
    dolly_surface_close(target);
    error=dolly_amiga_apply_rdb_layout(parent,target->device.driver,target->device.unit,&target->geometry,
                   map->rdb_backup_blocks,&edit,lock,dolly_amiga_save_rdb_recovery,&output,&result);
    UnLock(lock);
    *outcome=error?-1:1;
    if(result.recovery_saved) {
        snprintf(details,sizeof(details),"%s\nRecovery copy: %.255s",
                 error?error:"The PART change was verified. Select the destination again before copying.",recovery);
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_RDB_TARGET_PLAN),details,"OK",NULL,NULL);
        error=NULL;
    }
done:
    dolly_warnings_clear(&review);
    free(snapshot);
    free(map);
    return error;
}

TRANSFER_UI_SIZE static void preview_transfer(struct Window *parent,const DollyEndpoint *source,
                             const DollyEndpoint *destination,int smart,int expected_pfs2,
                             DollyPluginProgress progress) {
    DollySurfaceScan *disk=NULL,*target=NULL;
    DollyWarnings warnings={0},results={0};
    DollyAmigaPlugin module={0};
    DollyAllocationFamily family=DOLLY_ALLOCATION_UNKNOWN;
    uint64_t block_bytes;
    const char *problem="Choose two in-range RDB partitions.";
    char message[480],total[40],used[40],limit[40],outside[40],highest[21];
    if(!dolly_smart_copy_can_start(source,destination) ||
       source->outside_range!=DOLLY_RANGE_STRICT ||
       destination->outside_range!=DOLLY_RANGE_STRICT)goto done;
    problem="Not enough memory for allocation analysis.";
    disk=calloc(1,sizeof(*disk));
    target=calloc(1,sizeof(*target));
    if(!disk || !target)goto done;
    if(!dolly_surface_open(disk,source,parent,DOLLY_IO_SOURCE,0,&warnings)) {
        problem=disk->failure;
        goto done;
    }
    if(!dolly_surface_open(target,destination,parent,DOLLY_IO_DESTINATION,0,&warnings)) {
        problem=target->failure;
        goto done;
    }
    problem="Copy analysis requires two validated RDB partitions.";
    if(!disk->is_rdb_partition || !target->is_rdb_partition)goto done;
    family=dolly_allocation_family(disk->rdb_dos_type);
    if(smart && family==DOLLY_ALLOCATION_UNKNOWN) {
        problem="Source filesystem changed before the Smart Copy preview.";
        goto done;
    }
    problem="Source and destination overlap on the same device and unit.";
    if(!strcasecmp(disk->device.driver,target->device.driver) &&
       disk->device.unit==target->device.unit &&
       dolly_unit_relation(start_of(disk),length_of(disk),start_of(target),length_of(target))
           !=DOLLY_UNIT_RANGE_DISJOINT)goto done;
    block_bytes=(uint64_t)disk->rdb_size_block*disk->rdb_sectors_per_block;
    problem="Unsupported source geometry or unaligned destination extent.";
    if(!disk->rdb_dos_type || block_bytes<512u || block_bytes>32768u ||
       (block_bytes&(block_bytes-1u)) || (!smart && length_of(target)%block_bytes))goto done;
    const int matching_layout=disk->sector_bytes==512u && target->sector_bytes==512u &&
        disk->rdb_size_block==target->rdb_size_block &&
        disk->rdb_sectors_per_block==target->rdb_sectors_per_block &&
        disk->rdb_reserved_blocks==target->rdb_reserved_blocks;
    const int sfs2=disk->rdb_dos_type==UINT32_C(0x53465302);
    const int sfs_resize_layout=matching_layout &&
        dolly_sfs_supported_block_size(disk->rdb_dos_type,block_bytes) &&
        (!sfs2 || (disk->rdb_preallocated_blocks<=1u && target->rdb_preallocated_blocks<=1u));
    const int pfs3_resize_layout=matching_layout && block_bytes==512u && disk->rdb_reserved_blocks==2u;
    const int same_type=disk->rdb_dos_type==target->rdb_dos_type;
    const int has_preview=!smart &&
        (disk->rdb_dos_type!=UINT32_C(0x50465303) || (same_type && pfs3_resize_layout)) &&
        (family!=DOLLY_ALLOCATION_SFS || (same_type && sfs_resize_layout)) &&
        dolly_amiga_plugin_supports(disk->rdb_dos_type,DOLLY_PLUGIN_PREVIEW_SLOT);
    if(!expected_pfs2 && (has_preview || (!smart && length_of(disk)!=length_of(target) &&
       disk->rdb_dos_type==target->rdb_dos_type &&
       (family!=DOLLY_ALLOCATION_SFS || sfs_resize_layout) &&
       (disk->rdb_dos_type!=UINT32_C(0x50465303) || pfs3_resize_layout)))) {
        const unsigned slot=has_preview?DOLLY_PLUGIN_PREVIEW_SLOT:
            (length_of(target)>length_of(disk)?DOLLY_PLUGIN_GROW_SLOT:DOLLY_PLUGIN_SHRINK_SLOT);
        /* Load the optional module before inhibiting a volume that may hold it. */
        problem=dolly_amiga_plugin_select(disk->rdb_dos_type,slot,&module);
        if(problem)goto done;
    }
    if(!module.segment && family==DOLLY_ALLOCATION_UNKNOWN) {
        problem=dolly_amiga_plugin_missing(disk->rdb_dos_type);
        goto done;
    }
    /* The target is opened for read-only inspection. No target mount changes. */
    problem="Cannot prepare the source filesystem for bitmap analysis.";
    if(!dolly_amiga_guard_read(&disk->mount_guard,parent,&disk->device,
                              start_of(disk),length_of(disk),0))goto done;
    if(!dolly_warnings_review(parent,&warnings)) {
        problem=NULL;
        goto done;
    }
    problem="The source filesystem could not be isolated for bitmap analysis.";
    if(!dolly_amiga_read_guard_check(disk->mount_guard))goto done;
    if(!module.segment && family!=DOLLY_ALLOCATION_UNKNOWN) {
        DollyAllocationReport allocation;
        problem=dolly_allocation_probe(disk->source,start_of(disk),length_of(disk),
            disk->rdb_dos_type,(uint32_t)block_bytes,disk->rdb_reserved_blocks,
            length_of(target),&allocation,progress);
        if(problem)goto done;
        if(!dolly_amiga_read_guard_check(disk->mount_guard)) {
            problem="The source filesystem changed during bitmap analysis.";
            goto done;
        }
        const int pfs2=allocation.pfs_disk_type==DOLLY_PFS2_ROOT_TYPE;
        if(expected_pfs2 && !pfs2) {
            problem="The PFS/2 source layout changed before the allocation review.";
            goto done;
        }
        const char *name=family==DOLLY_ALLOCATION_PFS?(pfs2?"PFS/2":"PFS"):sfs2?"SFS/2":"SFS";
        char layout[64]="";
        if(pfs2)snprintf(layout,sizeof(layout),"Reserved metadata block: %lu B.\n",
                        (unsigned long)allocation.pfs_reserved_block_bytes);
        dolly_format_block_amount(total,allocation.blocks,allocation.block_bytes);
        dolly_format_block_amount(used,allocation.occupied,allocation.block_bytes);
        dolly_format_block_amount(outside,allocation.outside_destination,allocation.block_bytes);
        dolly_surface_log_decimal(highest,allocation.highest_occupied);
        snprintf(message,sizeof(message),
            "Read-only %s allocation analysis.\nFilesystem block: %lu B.\n%s"
            "Source blocks: %s total, %s occupied incl. metadata.\n"
            "Highest occupied block: %s.\nOccupied blocks beyond destination size: %s.%s\n"
            "This layout is available for analysis only.",name,(unsigned long)allocation.block_bytes,
            layout,total,used,highest,outside,allocation.end_root_outside?" Includes the SFS end root.":"");
        problem="Cannot collect allocation analysis results.";
        if(!dolly_warning_add(&results,"Allocation bitmap analysis",message,"OK"))goto done;
        const uint32_t type=disk->rdb_dos_type;
        const uint32_t slots=dolly_plugin_copy_slots(!smart,length_of(disk),length_of(target));
        if(!pfs2 && !(dolly_amiga_plugin_capabilities(type)&slots) &&
           !dolly_warning_add(&results,"Filesystem module",dolly_amiga_plugin_missing(type),"OK"))goto done;
        if(!smart && !pfs2 && disk->rdb_dos_type==UINT32_C(0x50465303) &&
           !dolly_warning_add(&results,"PFS/3 resize requirements",
                "Detailed PFS/3 resize analysis requires pfs.plugin and matching PFS/3 RDB "
                "partitions with 512-byte sectors and blocks and two reserved sectors.","OK"))goto done;
        if(!smart && family==DOLLY_ALLOCATION_SFS &&
           !dolly_warning_add(&results,"SFS resize requirements",
                "Detailed SFS resize analysis requires sfs.plugin and matching RDB settings with "
                "512-byte device sectors. SFS/2 allows at most one preallocated end block.","OK"))goto done;
        const int moving_sfs=family==DOLLY_ALLOCATION_SFS && start_of(disk)!=start_of(target);
        if(smart) {
            const DollyAllocationRange first=allocation.first_range,last=allocation.last_range;
            dolly_format_block_amount(limit,allocation.blocks-allocation.occupied,allocation.block_bytes);
            snprintf(message,sizeof(message),
                "Read-only plan for %s Smart Copy.\n"
                "%s occupied blocks in %lu %s. %s free blocks skipped.\n"
                "Ranges are relative to the source partition.\n"
                "First range: %lu-%lu. Last range: %lu-%lu.",name,used,
                (unsigned long)allocation.copy_ranges,allocation.copy_ranges==1u?"range":"ranges",
                limit,(unsigned long)first.first,
                (unsigned long)(first.first+first.blocks-1u),(unsigned long)last.first,
                (unsigned long)(last.first+last.blocks-1u));
            if(!dolly_warning_add(&results,"Smart Copy range preview",message,"OK"))goto done;

            const int same_size=length_of(disk)==length_of(target);
            const int same_settings=disk->rdb_dos_type==target->rdb_dos_type &&
                disk->rdb_size_block==target->rdb_size_block &&
                disk->rdb_sectors_per_block==target->rdb_sectors_per_block &&
                disk->rdb_reserved_blocks==target->rdb_reserved_blocks &&
                disk->sector_bytes==target->sector_bytes;
            snprintf(message,sizeof(message),"Partition sizes: %s.\n"
                "RDB DosType, block sizes and reserved blocks: %s.\n%s%s",
                same_size?"match":"differ (Smart Copy requires equal sizes)",
                same_settings?"match":"differ (Smart Copy requires matching settings)",
                moving_sfs?"The SFS roots need new absolute positions.\n":"",
                "This preview ends before any destination writes.");
            if(!dolly_warning_add(&results,"Smart Copy destination check",message,"OK"))goto done;
        }
        if(moving_sfs) {
            char from[21],to[21];
            dolly_surface_log_decimal(from,start_of(disk));
            dolly_surface_log_decimal(to,start_of(target));
            snprintf(message,sizeof(message),
                "Source starts at byte %s. Destination starts at byte %s. "
                "Moving SFS to this position requires updating both roots.",from,to);
            if(!dolly_warning_add(&results,"SFS absolute positions",message,"OK"))goto done;
        }
        problem=NULL;
        goto done;
    }
    const DollyPluginRequest request={
        .phase=DOLLY_PLUGIN_PREVIEW,.source=disk->source,.start=start_of(disk),.length=length_of(disk),
        .target_length=length_of(target),.block_bytes=(uint32_t)block_bytes,
        .source_disk_start=start_of(disk),.target_disk_start=start_of(target),
        .source_sector_bytes=disk->sector_bytes,.target_sector_bytes=target->sector_bytes,
        .source_rdb=plugin_rdb_geometry(disk),.target_rdb=plugin_rdb_geometry(target),
        .reserved=disk->rdb_reserved_blocks,.dos_type=disk->rdb_dos_type,
        .progress=progress,.context=&results,.finding=add_plugin_finding};
    DollyPluginResult result;
    problem=dolly_amiga_plugin_call(&module,&request,&result);
    if(problem)goto done;
    if(!dolly_amiga_read_guard_check(disk->mount_guard)) {
        problem="The source filesystem changed during bitmap analysis.";
        goto done;
    }
    problem="Cannot collect filesystem analysis results.";

    if(block_bytes!=(uint64_t)target->rdb_size_block*target->rdb_sectors_per_block ||
       disk->rdb_reserved_blocks!=target->rdb_reserved_blocks ||
       disk->rdb_dos_type!=target->rdb_dos_type) {
        if(!dolly_warning_add(&results,"Destination RDB settings",
             "Destination filesystem block size, reserved blocks or DosType differ from the source.",
             "OK"))goto done;
    }
    problem=NULL;
done:
    dolly_warnings_clear(&warnings);
    if(target) {
        dolly_surface_close(target);
        free(target);
    }
    if(disk) {
        dolly_surface_close(disk);
        free(disk);
    }
    if(problem) {
        dolly_warnings_clear(&results);
        dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_FS_ANALYSIS_BLOCKED),problem,"OK",NULL,NULL);
    }
    dolly_amiga_plugin_close(&module);
    if(results.count)(void)dolly_warnings_review(parent,&results);
    dolly_warnings_clear(&results);
}

static int append_smart_range(void *context,uint64_t offset,uint64_t length) {
    DollyAmigaTransfer *t=context;
    if(t->smart_range_count==t->smart_range_capacity) {
        size_t capacity=t->smart_range_capacity?t->smart_range_capacity*2u:32u;
        DollyTransferRange *ranges;
        if(capacity<t->smart_range_capacity || capacity>SIZE_MAX/sizeof(*ranges))return 0;
        ranges=realloc(t->smart_ranges,capacity*sizeof(*ranges));
        if(!ranges)return 0;
        t->smart_ranges=ranges;
        t->smart_range_capacity=capacity;
    }
    t->smart_ranges[t->smart_range_count++]=(DollyTransferRange){offset,length};
    return 1;
}

typedef struct SmartRecheck {
    const DollyAmigaTransfer *transfer;
    size_t index;
} SmartRecheck;

typedef struct SmartCopyPlan {
    uint64_t blocks,used,copy_runs;
    uint32_t block_bytes,metadata_fingerprint;
} SmartCopyPlan;

static const char *read_smart_copy_plan(const DollySurfaceScan *source,const DollySurfaceScan *target,
                                      DollyBlockSource *input,
    uint32_t block_bytes,SmartCopyPlan *plan,DollyPluginProgress progress,
    DollyPluginRange visit,void *context,DollyAmigaPlugin *module,DollyBlockSource **view) {
    uint64_t length=dolly_block_size(input);
    if(!module->segment)return dolly_amiga_plugin_missing(source->rdb_dos_type);
    DollyPluginResult result={0};
    const DollyPluginRequest request={.phase=view?DOLLY_PLUGIN_STAGE:DOLLY_PLUGIN_PLAN,
        .source=input,.length=length,
        .target_length=length_of(target),.block_bytes=block_bytes,
        .source_disk_start=start_of(source),.target_disk_start=start_of(target),
        .source_sector_bytes=source->sector_bytes,.target_sector_bytes=target->sector_bytes,
        .source_rdb=plugin_rdb_geometry(source),.target_rdb=plugin_rdb_geometry(target),
        .reserved=source->rdb_reserved_blocks,.dos_type=source->rdb_dos_type,
        .progress=progress,.range=visit,.context=context};
    const char *error=dolly_amiga_plugin_call(module,&request,&result);
    if(!error) {
        if(view)*view=result.view;
        else if(result.plan)module->plan=result.plan;
    }
    if(!error && (result.blocks!=length/block_bytes || result.allocated>result.blocks ||
                  result.block_bytes!=block_bytes || result.dos_type!=request.dos_type))
        return "Invalid Smart Copy report.";
    if(!error)*plan=(SmartCopyPlan){result.blocks,result.allocated,result.ranges,
                                  result.block_bytes,result.fingerprint};
    return error;
}

static DollyPluginRequest plugin_resize_request(const DollyAmigaTransfer *t,
    const DollySurfaceScan *disk,DollyBlockSource *input,uint32_t block_bytes,uint32_t phase) {
    return (DollyPluginRequest){.phase=phase,.source=input,.length=dolly_block_size(input),
        .target_length=t->target.length,.block_bytes=block_bytes,.source_disk_start=start_of(&t->reader),
        .target_disk_start=t->target.start,.source_sector_bytes=t->reader.sector_bytes,
        .target_sector_bytes=disk->sector_bytes,.source_rdb=plugin_rdb_geometry(&t->reader),
        .target_rdb=plugin_rdb_geometry(disk),.reserved=t->reader.rdb_reserved_blocks,
        .dos_type=t->reader.rdb_dos_type,
        .recovery_choice=(!strcasecmp(t->reader.device.driver,t->device.driver) &&
                          t->reader.device.unit!=t->device.unit &&
                          t->target.length<dolly_block_size(input))
                             ?DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS:0u};
}

static int match_smart_range(void *context,uint64_t offset,uint64_t length) {
    SmartRecheck *check=context;
    const DollyAmigaTransfer *t=check->transfer;
    if(check->index>=t->smart_range_count)return 0;
    return t->smart_ranges[check->index].offset==offset &&
           t->smart_ranges[check->index++].length==length;
}

static uint32_t clone_long(const unsigned char *p);

static int destination_ffs_volume(const DollySurfaceScan *disk,const DollyNativePartition *part,
                                  char name[32]) {
    uint64_t block=(uint64_t)part->fs_block_bytes*part->sectors_per_block;
    if(part->outside_media || !part->is_rdb ||
       (part->dos_type&UINT32_C(0xfffffff8))!=UINT32_C(0x444f5300) ||
       block<disk->sector_bytes || block>disk->transfer_bytes || (block&(block-1u)) ||
       part->length_bytes%block)return 0;
    uint64_t count=part->length_bytes/block;
    if(part->reserved_blocks<2u || part->reserved_blocks>=count ||
       dolly_block_read(disk->source,part->start_bytes,disk->buffer,disk->sector_bytes).status!=DOLLY_BLOCK_OK ||
       clone_long(disk->buffer)!=part->dos_type)return 0;
    uint64_t root=clone_long((const unsigned char *)disk->buffer+8u);
    if(root<part->reserved_blocks || root>=count)
        root=(count+part->reserved_blocks-1u)/2u;
    return dolly_block_read(disk->source,part->start_bytes+root*block,disk->buffer,
                           (size_t)block).status==DOLLY_BLOCK_OK &&
           dolly_clone_read_name(DOLLY_CLONE_VOLUME_NAME,disk->buffer,(size_t)block,name);
}

TRANSFER_UI_SIZE static int add_volume_overwrite_warning(DollyWarnings *warnings,const char *name,
                                         const char *details) {
    char title[46],message[460];
    snprintf(title,sizeof(title),"Overwrite volume %.21s",name);
    snprintf(message,sizeof(message),
             "%s\nA recognized filesystem and its contents will be permanently overwritten "
             "or lost in the destination range. Back up the destination before continuing.",
             details);
    DollyWarning *warning=dolly_warning_add(warnings,title,message,DOLLY_TEXT(XFER_PROCEED));
    if(!warning)return 0;
    warning->delay_seconds=10u;
    return 1;
}

/* DeviceDisk takes a flat volume. Keep the enclosing RAW file open
 * and use the exact verified APM extent as the restore input. */
static const char *select_apm_transfer_volume(DollyAmigaTransfer *t,struct Window *parent,
                                           DollyBlockSource *original,DollyWarnings *warnings,int *cancelled) {
    DollyAppleMap *map=malloc(sizeof(*map));
    DollyBlockSource *flat=NULL;
    const char *why="Cannot verify the Apple Partition Map.";
    if(!map)return "Not enough memory to inspect the Apple Partition Map.";
    if(dolly_apple_map_candidates(original,0,dolly_block_size(original),map)!=DOLLY_APPLE_APM ||
       !map->count)goto done;
    const int row=dolly_amiga_pick_apple_volume(parent,map,t->target.length);
    if(row<0) {
        why=row==-3?"No verified Macintosh volume fits the destination partition.":
            "Cannot open the Macintosh partition picker.";
        if(row==-1){*cancelled=1;why=NULL;}
        goto done;
    }
    t->apple_selection=map->volumes[row];
    if(dolly_apple_open_selected_filedisk(original,&t->apple_selection,&flat)!=DOLLY_BLOCK_OK) {
        why="Cannot verify and open the selected Macintosh volume.";
        goto done;
    }
    t->apm_original=original;
    t->apm_extent=flat;
    char details[275],amount[21];
    dolly_surface_log_decimal(amount,t->apple_selection.bytes);
    snprintf(details,sizeof(details),"Apple partition %lu: \"%.32s\" | %s | %s bytes. "
             "Only this volume will be written, without the Apple partition map or driver. "
             "Close ShapeShifter or detach the disks before continuing.",
             (unsigned long)t->apple_selection.entry,t->apple_selection.name,
             dolly_apple_media_name(t->apple_selection.media),amount);
    why=dolly_warning_add(warnings,"Selected Macintosh volume",details,NULL)?
        NULL:"Cannot collect the selected Macintosh volume warning.";
done:
    free(map);
    return why;
}

static DollyShapeDeviceDiskFit shapeshifter_target_fit(const DollyAmigaTransfer *t) {
    return dolly_shapeshifter_devicedisk_fit(t->target.start,t->target.length,t->target.capacity);
}

static const char *check_shapeshifter_write(const DollyAmigaTransfer *t,DollyBlockSource *input,
                                           DollyAppleMedia *format,int allow_hfs_resize,int allow_hfs_conversion,
                                           int *has_extended) {
    int oversized;
    uint64_t bytes=dolly_block_size(input);
    *format=dolly_shapeshifter_media_limits(input,0,bytes,&oversized,has_extended);
    if(*format!=DOLLY_APPLE_APM && !dolly_apple_media_is_volume(*format))return NULL;
    const DollyShapeDeviceDiskFit fit=shapeshifter_target_fit(t);
    const int modern=fit>=DOLLY_SHAPE_DEVICE_320 && dolly_apple_media_is_volume(*format) &&
        t->target_partition_dos_type==UINT32_C(0x48465300);
    if(!dolly_shapeshifter_partition_fits(t->target.start,t->target.length) && !modern)
        return "Use a validated ShapeShifter DeviceDisk partition for disks beyond the first 4 GiB.";
    if(t->target_partition_dos_type==UINT32_C(0x48465300) && fit==DOLLY_SHAPE_DEVICE_INVALID)
        return "The DeviceDisk range does not fit the disk or ShapeShifter's sector fields.";
    if(oversized && !modern)
        return "Each Macintosh volume or allocated Apple partition must be smaller than 2 GiB.";
    if(t->image.is_dly)return "ShapeShifter restore requires one RAW image. IFF DOLY and split images are unsupported.";
    if(t->image.blocks && !t->image.apple_template && !dolly_shapeshifter_file_fits(bytes))
        return "A ShapeShifter RAW image file must be smaller than 2 GiB.";
    if(bytes>t->target.length && !(allow_hfs_resize && *format==DOLLY_APPLE_HFS) &&
       !(allow_hfs_conversion && (*format==DOLLY_APPLE_HFS_PLUS || *format==DOLLY_APPLE_WRAPPED_HFS_PLUS)))
        return "The complete Macintosh layout must fit the destination partition. No sectors were written.";
    return NULL;
}

static const char *check_mac_system(DollyAmigaTransfer *t,DollyBlockSource *source,DollyMacSystem *version) {
    DollyHfsPluginResult out;
    const char *why=dolly_amiga_hfs_call(&t->hfs,DOLLY_HFS_OP_MAC_VERSION,
                                        source,0,dolly_block_size(source),0,&out);
    if(!why)*version=out.mac_system;
    return why;
}

enum { HFS_CONVERT_NONE, HFS_CONVERT_ASCII, HFS_CONVERT_MACCE, HFS_CONVERT_MACROMAN };

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
TRANSFER_UI_SIZE static int append_hfs_omissions(DollyWarnings *,const DollyHfsPlusLossReview *);

static int continue_macintosh_review(DollyWarnings *review,int action,void *context) {
    const DollyHfsPlusLossReview *losses=context;
    if(action!=2 || !losses || !losses->count)return action;
    if(!append_hfs_omissions(review,losses))return -1;
    review->action_all=DOLLY_TEXT(XFER_OMIT);
    review->alternate_all=NULL;
    review->alternate_cycle=NULL;
    return 0;
}

/* Once the extra rows have been shown, the same primary button now
 * explicitly accepts omissions and returns the conversion decision. */
static int finish_macintosh_review(DollyWarnings *review,int action,void *context) {
    if(!review->alternate_cycle)return action==1?2:-1;
    return continue_macintosh_review(review,action,context);
}
#endif

TRANSFER_UI_SIZE static int review_macintosh_warnings(struct Window *parent,DollyWarnings *pending,DollyWarnings *continuing,
                                      DollyMacSystem version,int extended,int raw_only,
                                      const DollyWarningCycle *cycle,unsigned hint,DollyHfsPlusLossReview *losses,
                                      const char *roman_refusal,const char *ce_refusal) {
    DollyWarnings standalone={.action_all=extended?DOLLY_TEXT(XFER_KEEP_HFS):DOLLY_TEXT(XFER_CONTINUE),
                          .alternate_all=cycle?DOLLY_TEXT(XFER_CONVERT):NULL,.alternate_cycle=cycle,
                          .keep_window=continuing!=NULL};
    DollyWarnings *review=continuing?continuing:&standalone;
    if(continuing)*continuing=standalone;
    const int convert=cycle && cycle->eligible;
    const int omissions=losses && losses->count;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(omissions) {
        review->continue_all=finish_macintosh_review;
        review->continue_context=losses;
    }
#endif
    int answer=0;
    if(extended) {
        const char *intro=DOLLY_TEXT(XFER_HFS_INTRO);
        const char *raw=DOLLY_TEXT(XFER_HFS_RAW_HINT);
        char message[620];
        if(convert)
            snprintf(message,sizeof(message),DOLLY_FORMAT(XFER_HFS_CAN_CONVERT,"%s Dolly can convert it to HFS Standard."),intro);
        else if(!cycle)
            snprintf(message,sizeof(message),DOLLY_FORMAT(XFER_HFS_NO_CONVERT_OP,"%s Cannot convert to HFS Standard in this operation. %s"),
                     intro,raw);
        else if(!strcmp(roman_refusal,DOLLY_HFS_ROMAN_NAME_REFUSAL) &&
                !strcmp(ce_refusal,DOLLY_HFS_CE_NAME_REFUSAL))
            snprintf(message,sizeof(message),DOLLY_FORMAT(XFER_HFS_NO_NAME_ENCODING,"%s Cannot convert to HFS Standard. "
                     "The filenames use characters outside of Roman and CE scripts. %s"),intro,raw);
        else if(!strcmp(roman_refusal,ce_refusal))
            snprintf(message,sizeof(message),DOLLY_FORMAT(XFER_HFS_NO_CONVERT_ONE,"%s Cannot convert to HFS Standard. %s %s"),
                     intro,roman_refusal,raw);
        else
            snprintf(message,sizeof(message),DOLLY_FORMAT(XFER_HFS_NO_CONVERT_BOTH,"%s Cannot convert to HFS Standard.\nRoman: %s\nCE: %s\n%s"),
                     intro,roman_refusal,ce_refusal,raw);
        if(!dolly_warning_add(raw_only?pending:review,DOLLY_TEXT(XFER_HFS_FOUND),message,
                              raw_only?DOLLY_TEXT(XFER_KEEP_HFS):NULL))goto done;
    }
    if(dolly_mac_system_newer_than_81(version)) {
        char number[22],row[64],message[240];
        if(version.patch)snprintf(number,sizeof(number),"%u.%u.%u",version.major,version.minor,version.patch);
        else snprintf(number,sizeof(number),"%u.%u",version.major,version.minor);
        snprintf(message,sizeof(message),DOLLY_FORMAT(XFER_HFS_NEW_OS,"Mac OS %s was found on the source. "
                 "This system will not boot in ShapeShifter, which supports up to Mac OS 8.1. "
                 "You can still copy it."),number);
        snprintf(row,sizeof(row),DOLLY_FORMAT(XFER_HFS_OS_FOUND,"MacOS %s found"),number);
        /* A version warning does not choose an input or change the plan.
         * If no format decision is needed, show it with the I/O and
         * overwrite review at the final preflight. */
        const int choose_format=extended && !raw_only;
        if(!dolly_warning_add(choose_format?review:pending,row,message,
                              choose_format?NULL:DOLLY_TEXT(XFER_CONTINUE)))goto done;
    }
    if(cycle && convert) {
        const char *selection=cycle->eligible==1u?DOLLY_TEXT(XFER_HFS_ONLY_ROMAN):
                              cycle->eligible==2u?DOLLY_TEXT(XFER_HFS_ONLY_CE):
                              hint==1u?DOLLY_TEXT(XFER_HFS_HINT_ROMAN):hint==2u?DOLLY_TEXT(XFER_HFS_HINT_CE):
                              DOLLY_TEXT(XFER_HFS_HINT_DEFAULT);
        char message[360];
        snprintf(message,sizeof(message),
                 DOLLY_FORMAT(XFER_HFS_ENCODING_HINT,"Roman is Macintosh Roman; CE is Macintosh Central European. "
                 "%s Choose the encoding used by the destination Mac.%s"),
                 selection,omissions?DOLLY_TEXT(XFER_HFS_OMISSION_HINT):"");
        if(!dolly_warning_add(review,DOLLY_TEXT(XFER_HFS_NAME_ENCODING),message,NULL))goto done;
    }
    if(convert && !(cycle->eligible&1u) && roman_refusal &&
       !dolly_warning_add(review,DOLLY_TEXT(XFER_HFS_ROMAN_BLOCKED),roman_refusal,NULL))goto done;
    if(convert && !(cycle->eligible&2u) && ce_refusal &&
       !dolly_warning_add(review,DOLLY_TEXT(XFER_HFS_CE_BLOCKED),ce_refusal,NULL))goto done;
    answer=review->count?dolly_warnings_review(parent,review):1;
done:
    if(answer<=0 || !review->retained_window)dolly_warnings_clear(review);
    /* The next phase has its own pending rows and approval actions.
     * Do not hold the caller's script selector or omission callback. */
    review->alternate_cycle=NULL;
    review->continue_all=NULL;
    review->continue_context=NULL;
    return answer>0?answer:0;
}

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
static const char *open_hfs_conversion(DollyAmigaTransfer *t,DollyHfsPlusLossReview *approved,int mode) {
    const uint64_t bytes=dolly_block_size(t->image.blocks);
    DollyHfsPluginResult result;
    if(mode!=HFS_CONVERT_ASCII && approved)
        return "Conversion with a selected name encoding does not apply omissions.";
    const uint32_t action=mode==HFS_CONVERT_MACCE?DOLLY_HFS_OP_CONVERT_MACCE:
        mode==HFS_CONVERT_MACROMAN?DOLLY_HFS_OP_CONVERT_MACROMAN:
        approved?DOLLY_HFS_OP_CONVERT_APPROVED:DOLLY_HFS_OP_CONVERT_VIEW;
    const char *why=dolly_amiga_hfs_call_review(&t->hfs,action,
                       t->image.blocks,0,bytes,t->target.length/512u,&result,approved);
    if(why)return why;
    if(!t->hfs.view || dolly_block_size(t->hfs.view)!=t->target.length ||
       dolly_amiga_hfs_call(&t->hfs,DOLLY_HFS_OP_AUDIT,t->hfs.view,0,t->target.length,0,&result) ||
       result.audit_status!=DOLLY_HFS_AUDIT_OK || !result.detail.audit.ownership_scanned)
        return "The projected HFS Standard volume failed allocation verification.";
    return NULL;
}

/* A positive result authorizes only the displayed optional attributes,
 * not writing to the destination or omission of anything else. */
TRANSFER_UI_SIZE static int append_hfs_omissions(DollyWarnings *review,const DollyHfsPlusLossReview *losses) {
    for(unsigned i=0;i<losses->count;++i) {
        const DollyHfsPlusLoss *item=&losses->items[i];
        const char *label=item->kind==DOLLY_HFS_PLUS_FINDER_TAGS?DOLLY_TEXT(XFER_HFS_LOSS_TAGS):
            item->kind==DOLLY_HFS_PLUS_FINDER_COMMENT?DOLLY_TEXT(XFER_HFS_LOSS_COMMENT):
            item->kind==DOLLY_HFS_PLUS_ACL?DOLLY_TEXT(XFER_HFS_LOSS_ACL):
            item->kind==DOLLY_HFS_PLUS_EXTRA_DATES?DOLLY_TEXT(XFER_HFS_LOSS_DATES):
            item->kind==DOLLY_HFS_PLUS_BSD_PERMS?DOLLY_TEXT(XFER_HFS_LOSS_BSD):NULL;
        if(!label)return 0;
        const char *note=item->kind==DOLLY_HFS_PLUS_ACL?DOLLY_TEXT(XFER_HFS_LOSS_ACL_NOTE):
            item->kind==DOLLY_HFS_PLUS_EXTRA_DATES?DOLLY_TEXT(XFER_HFS_LOSS_DATES_NOTE):
            item->kind==DOLLY_HFS_PLUS_BSD_PERMS?DOLLY_TEXT(XFER_HFS_LOSS_BSD_NOTE):NULL;
        char row[sizeof(((DollyWarning *)0)->row)-2],detail[768],note_text[128]="";
        if(note) {
            const int n=snprintf(note_text,sizeof(note_text),"%s ",note);
            if(n<0 || (size_t)n>=sizeof(note_text))return 0;
        }
        const int row_len=snprintf(row,sizeof(row),DOLLY_FORMAT(XFER_HFS_LOSS_ROW,"%s (ID %lu)"),
                                   label,(unsigned long)item->catalog_id);
        const int detail_len=snprintf(detail,sizeof(detail),
                 DOLLY_FORMAT(XFER_HFS_LOSS_DETAIL,"Item (catalog ID %lu): %s\nMetadata: %s (%lu bytes).\n"
                 "HFS Standard cannot represent this metadata. The source keeps it. "
                 "%sChoose %s to drop only the metadata in this list, or %s."),
                 (unsigned long)item->catalog_id,item->path,item->attribute,(unsigned long)item->value_bytes,
                 note_text,DOLLY_TEXT(XFER_OMIT),DOLLY_TEXT(CANCEL));
        /* Do not offer an omission if its description would be incomplete. */
        if(row_len<0 || (size_t)row_len>=sizeof(row) ||
           detail_len<0 || (size_t)detail_len>=sizeof(detail))return 0;
        if(!dolly_warning_add(review,row,detail,NULL))return 0;
    }
    return 1;
}

static const char *lock_hfs_filedisk(DollyAmigaTransfer *t,const char *path,void *buffer) {
    const uint64_t original=dolly_block_size(t->image.blocks);
    const uint64_t container=t->apple_selection.entry?dolly_block_size(t->apm_original):0;
    uint32_t first_before,last_before,first_after,last_after;
    if(!extent_anchors(t->image.blocks,0,original,512u,buffer,&first_before,&last_before))
        return "Cannot verify the original FileDisk.";
    dolly_amiga_restore_source_close(&t->image);
    t->apm_original=NULL;
    if(dolly_amiga_restore_raw_exclusive(&t->image,path)!=DOLLY_BLOCK_OK)
        return "The image cannot be opened exclusively. No sectors were written.";
    if(t->apple_selection.entry) {
        DollyBlockSource *selected=NULL;
        if(dolly_block_size(t->image.blocks)!=container ||
           dolly_apple_open_selected_filedisk(t->image.blocks,&t->apple_selection,&selected)!=DOLLY_BLOCK_OK)
            return "The selected Apple partition or containing image changed. No sectors were written.";
        t->apm_original=t->image.apple_volume=t->image.blocks;
        t->image.blocks=selected;
    }
    if(dolly_block_size(t->image.blocks)!=original ||
       !extent_anchors(t->image.blocks,0,original,512u,buffer,&first_after,&last_after) ||
       first_after!=first_before || last_after!=last_before)
        return "The source volume changed. No sectors were written.";
    return NULL;
}
#endif

TRANSFER_UI_SIZE static int collect_volume_overwrite_warnings(DollyAmigaTransfer *t,const DollySurfaceScan *disk,
                                             uint64_t write_bytes,DollyWarnings *warnings) {
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    unsigned recognized_count=0;
    unsigned char recognized[DOLLY_PART_MAX]={0};
    int ok=0;
    if(!map)return 0;
    if(!dolly_amiga_mounted_extents(&t->device,t->target.start,write_bytes,0,&t->observed_mounts))
        goto done;
    if(dolly_amiga_partition_scan(disk->device.driver,disk->device.unit,&disk->geometry,map) &&
       map->format==DOLLY_NATIVE_PARTITION_RDB) {
        recognized_count=map->count;
        for(unsigned i=0;i<map->count;++i) {
            const DollyNativePartition *part=&map->parts[i];
            uint32_t pfs_type;
            const uint64_t width=(uint64_t)part->fs_block_bytes*part->sectors_per_block;
            char label[32],size[40],details[210],filesystem[34];
            if(dolly_unit_relation(part->start_bytes,part->length_bytes,t->target.start,write_bytes)
                   !=DOLLY_UNIT_RANGE_OVERLAP)continue;
            if(destination_ffs_volume(disk,part,label))
                snprintf(filesystem,sizeof(filesystem),"OFS/FFS (DOS/%lu)",(unsigned long)(part->dos_type&255u));
            else if(!part->outside_media && disk->sector_bytes==512u && width<=4096u &&
                    dolly_allocation_family(part->dos_type)==DOLLY_ALLOCATION_PFS &&
                    (pfs_type=dolly_pfs_overwrite_info(disk->source,part->start_bytes,
                        part->length_bytes,(uint32_t)width,part->reserved_blocks,label))) {
                snprintf(filesystem,sizeof(filesystem),"Professional File System (PFS/%u)",
                         pfs_type==DOLLY_PFS2_ROOT_TYPE?2u:1u);
            } else if(!part->outside_media && disk->sector_bytes==512u &&
                    dolly_sfs_supported_block_size(part->dos_type,width) &&
                    dolly_sfs_overwrite_info(disk->source,part->start_bytes,part->length_bytes,
                                             part->dos_type,(uint32_t)width,label)) {
                snprintf(filesystem,sizeof(filesystem),"SmartFileSystem (SFS/%u)",
                         (unsigned)(part->dos_type&255u));
            } else continue;
            dolly_format_block_amount(size,part->length_bytes/disk->sector_bytes,disk->sector_bytes);
            snprintf(details,sizeof(details),
                     "Destination partition: \"%.31s\". Volume: \"%.31s\".\n"
                     "Filesystem: %s. Partition capacity: %s.",
                     part->label,label[0]?label:"name unavailable",filesystem,size);
            if(!add_volume_overwrite_warning(warnings,label[0]?label:part->label,details))goto done;
            recognized[i]=1;
        }
    }
    /* Skip the mounted-volume warning when the same extent was already listed. */
    for(unsigned i=0;i<t->observed_mounts.count;++i) {
        const DollyMountedVolume *mount=&t->observed_mounts.entries[i];
        DollyPhysicalEntry device;
        uint64_t start,length;
        ULONG sector;
        unsigned j;
        char details[135];
        if(!mount->volume[0])continue;
        if(recognized_count &&
           dolly_logical_extent(mount->device,&device,&start,&length,&sector,NULL)) {
            for(j=0;j<recognized_count;++j)
                if(recognized[j] && device.unit==t->device.unit &&
                   !strcasecmp(device.driver,t->device.driver) &&
                   map->parts[j].start_bytes==start && map->parts[j].length_bytes==length)break;
            if(j<recognized_count)continue;
        }
        snprintf(details,sizeof(details),"Destination device: %.41s. Mounted volume: %.41s.",
                 mount->device,mount->volume);
        if(!add_volume_overwrite_warning(warnings,mount->volume,details))goto done;
    }
    ok=1;
done:
    free(map);
    return ok;
}

static int sfs_working_file_disjoint(const DollyAmigaTransfer *t,BPTR drawer) {
    DollyPhysicalEntry carrier;
    uint64_t start,length;
    int kind=dolly_physical_from_lock(drawer,&carrier,&start,&length);
    if(kind==2)return 1;
    if(kind!=1 || !length)return 0;
    if(carrier.unit==t->reader.device.unit && !strcasecmp(carrier.driver,t->reader.device.driver) &&
       dolly_unit_relation(start,length,start_of(&t->reader),length_of(&t->reader))!=DOLLY_UNIT_RANGE_DISJOINT)
        return 0;
    return carrier.unit!=t->device.unit || strcasecmp(carrier.driver,t->device.driver) ||
           dolly_unit_relation(start,length,t->target.start,t->target.length)==DOLLY_UNIT_RANGE_DISJOINT;
}

static const char *prepare_sfs_export(DollyAmigaTransfer *t,DollyBlockSource *source,
                                       const DollyEndpoint *file,uint32_t width) {
    const uint64_t length=dolly_block_size(source);
    if(length>INT32_MAX)return "The working image must fit in one file smaller than 2 GiB.";
    const char *name=NULL;
    BPTR drawer=dolly_amiga_lock_image_drawer(file->path,&name);
    if(!drawer)return "Cannot open the working image drawer.";
    const char *error="The working drawer must be separate from both selected partitions.";
    if(!sfs_working_file_disjoint(t,drawer))goto done;
    error="The source partition changed during working image selection.";
    if(!smart_rdb_unchanged(&t->reader))goto done;
    error=dolly_sfs_open_relocated_source(source,0,length,start_of(&t->reader),0,
                              t->reader.rdb_dos_type,width,&t->resized_extent);
    if(error)goto done;
    uint32_t sector=t->reader.sector_bytes;
    uint32_t batch=t->reader.transfer_bytes>32768u?32768u:t->reader.transfer_bytes;
    t->buffer=malloc(batch);
    error="Cannot allocate the working image transfer buffer.";
    if(!t->buffer)goto done;
    error=dolly_amiga_raw_output_open(&t->sfs_export,drawer,name,length,batch);
    if(error)goto done;
    if(!dolly_restore_transfer_init(&t->job,t->resized_extent,length,sector,batch,t->sfs_export,
                                    dolly_amiga_raw_output_write,1)) {
        error="Cannot start the verified working image copy.";
        goto done;
    }
    strcpy(t->sfs_export_path,file->path);
    t->target.sector_bytes=sector;
    t->target.bounce_bytes=batch;
    t->resizing=0;
    t->opened=1;
done:
    UnLock(drawer);
    return error;
}

enum { SFS_SELECT_IMAGE=1, SFS_EXPORT_IMAGE, SFS_SHOW_ANALYSIS, SFS_OMIT_RECYCLED };

static int select_sfs_purged_image(DollyAmigaTransfer *t,struct Window *parent,DollyEndpoint *working,const char **problem) {
    *problem=NULL;
    if(!dolly_amiga_pick_titled_file(parent,working,DOLLY_TEXT(XFER4_SFS_PICK)))return 0;
    if(dolly_amiga_open_working_raw(working->path,&t->sfs_working,
                                   &t->sfs_working_parent)!=DOLLY_BLOCK_OK) {
        *problem=DOLLY_TEXT(XFER4_SFS_EXCLUSIVE);
        return 0;
    }
    if(!sfs_working_file_disjoint(t,t->sfs_working_parent)) {
        *problem=DOLLY_TEXT(XFER4_SFS_DISJOINT);
        return 0;
    }
    return 1;
}

enum { APPLE_BUILD_DISK=1, APPLE_RESTORE_RAW, APPLE_RESIZE_FLAT };

TRANSFER_UI_SIZE static int choose_apple_filedisk(struct Window *parent,DollyWarnings *review,
                                DollyAppleMedia format,int can_raw,int can_resize,int can_build) {
    const unsigned first=review->count;
    int choices[3];
    unsigned count=0;
    char details[440];
    if(can_build) {
        snprintf(details,sizeof(details),DOLLY_FORMAT(XFER4_BUILD_INFO,"The source is a flat %s FileDisk. Build disk uses "
                 "a template to add an Apple Partition Map and a Macintosh driver."),
                 dolly_apple_media_name(format));
        if(!dolly_warning_add(review,DOLLY_TEXT(XFER4_BUILD_TITLE),details,DOLLY_TEXT(XFER4_BUILD_ACTION)))return -1;
        choices[count++]=APPLE_BUILD_DISK;
    }
    if(can_raw) {
        snprintf(details,sizeof(details),DOLLY_FORMAT(XFER4_RAW_INFO,"Restore the flat %s FileDisk sector for sector "
                 "without adding a partition map or changing the filesystem size."),
                 dolly_apple_media_name(format));
        if(!dolly_warning_add(review,DOLLY_TEXT(XFER4_RAW_TITLE),details,DOLLY_TEXT(XFER4_RAW_ACTION)))return -1;
        choices[count++]=APPLE_RESTORE_RAW;
    }
    if(can_resize) {
        if(!dolly_warning_add(review,DOLLY_TEXT(XFER4_FLAT_RESIZE),
             DOLLY_TEXT(XFER4_FLAT_INFO),DOLLY_TEXT(XFER4_FLAT_FIT)))return -1;
        choices[count++]=APPLE_RESIZE_FLAT;
    }
    if(!count)return -1;
    int picked=dolly_warnings_choose_and_keep(parent,review,first);
    return picked>0?choices[picked-1]:0;
}

static int apple_same_map(DollyAppleWholeDisk a,DollyAppleWholeDisk b) {
    return a.partition_entries==b.partition_entries && a.driver_entries==b.driver_entries &&
           a.map_fingerprint==b.map_fingerprint;
}

static const char *check_whole_apple_transfer(DollyBlockSource *input,uint64_t target_bytes,
                DollyAppleWholeDisk *layout,int *whole_apple) {
    const DollyAppleMedia media=dolly_apple_whole_disk(input,layout);
    *whole_apple=media==DOLLY_APPLE_APM;
    if(media==DOLLY_APPLE_UNKNOWN)return NULL;
    if(media!=DOLLY_APPLE_APM)
        return DOLLY_TEXT(XFER4_APPLE_MAP_REFUSED);
    if(dolly_block_size(input)>target_bytes)
        return DOLLY_TEXT(XFER4_APPLE_NO_FIT);
    return NULL;
}

TRANSFER_UI_SIZE static int choose_sfs_working_image(struct Window *parent,DollyWarnings *review,const char *reason,int direct) {
    const unsigned first=review->count;
    if(dolly_warning_add(review,DOLLY_TEXT(XFER4_SFS_CHOOSE),reason,DOLLY_TEXT(DIALOG_SELECT_FILE)) &&
       dolly_warning_add(review,DOLLY_TEXT(XFER4_SFS_PREPARE),
           DOLLY_TEXT(XFER4_SFS_PREPARE_INFO),DOLLY_TEXT(XFER4_SAVE_AS)) &&
       dolly_warning_add(review,DOLLY_TEXT(XFER4_SFS_ANALYSIS),
           DOLLY_TEXT(XFER4_SFS_ANALYSIS_INFO),DOLLY_TEXT(XFER4_SHOW)) &&
       (!direct || dolly_warning_add(review,DOLLY_TEXT(XFER4_SFS_OMIT),
           DOLLY_TEXT(XFER4_SFS_OMIT_INFO),
           DOLLY_TEXT(XFER4_SFS_PLAN))))
        return dolly_warnings_choose_and_keep(parent,review,first);
    return -1;
}

static void warning_display_path(char *out,size_t cap,const char *path) {
    const size_t n=strlen(path);
    if(n<cap) {
        memcpy(out,path,n+1);
        return;
    }
    const size_t first=(cap-4)/2;
    const size_t last=cap-4-first;
    memcpy(out,path,first);
    memcpy(out+first,"...",3);
    memcpy(out+first+3,path+n-last,last);
    out[cap-1]=0;
}

static int open_transfer(DollyAmigaTransfer *t,struct Window *parent,
                     const DollyEndpoint *source,const DollyEndpoint *destination,int restore,unsigned copy_mode,
                     DollyPluginProgress smart_progress,void (*show_status)(const char *),
                     const DollyDlrpTransferResume *resume) {
    DollySurfaceScan *disk=NULL;
    DollyWarnings warnings={0},choice_review={0},parts_review={0};
    DollyWarning *write_warning;
    WriteApproval write_approval;
    DollyBlockSource *input=NULL,*locked_reader=NULL;
    DollyRestoreAssessment approval={0};
    DollyMediaGeometry live={0};
    char live_name[112],size[40],reason[760],a[21],b[21];
    char table[110],live_table[110];
    char resize_details[96]="";
    const char *problem=NULL;
    ULONG batch,verify=resume?resume->verify:dolly_amiga_verify_writes();
    uint32_t first,last;
    uint32_t apple_first=0,apple_last=0;
    DollyAppleWholeDisk apple_whole_source={0},apple_whole_target={0};
    DollyAppleMedia apple_whole_target_type=DOLLY_APPLE_UNKNOWN;
    int whole_apple=0;
    DollyAppleMedia apple_format=DOLLY_APPLE_UNKNOWN;
    int has_extended=0;
    DollyMacSystem mac_system={0};
    DollyHfsPlusLossReview *hfs_losses=NULL;
    unsigned hfs_omitted=0;
    int hfs_name_mode=HFS_CONVERT_NONE;
    uint64_t transfer_bytes,smart_block=0;
    SmartCopyPlan smart_report={0};
    uint32_t plugin_requirements=0;
    int known_driver=0,preview_only=0,resize_preview_ready=0,pfs2_preview=0;
    DollyAllocationFamily smart_family=DOLLY_ALLOCATION_UNKNOWN;
    int smart=!restore && copy_mode==1u;
    int resize=!restore && copy_mode==2u;
    int hfs_clone=0;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    hfs_clone=resize && !resume && source->kind==DOLLY_ENDPOINT_PARTITION &&
        destination->kind==DOLLY_ENDPOINT_PARTITION &&
        source->selected_rdb_dos_type==UINT32_C(0x48465300) &&
        destination->selected_rdb_dos_type==UINT32_C(0x48465300);
#endif
    if(hfs_clone)resize=0;
    const int apm_copy=!restore && !smart && !resize && !resume &&
        source->kind==DOLLY_ENDPOINT_UNIT && destination->kind==DOLLY_ENDPOINT_PARTITION &&
        destination->selected_rdb_dos_type==UINT32_C(0x48465300);
    int whole_restore=restore && destination->kind==DOLLY_ENDPOINT_UNIT;
    int whole_copy=!restore && source->kind==DOLLY_ENDPOINT_UNIT &&
                   destination->kind==DOLLY_ENDPOINT_UNIT;
    const int device_disk_to_apple=!restore && !smart && !resize && !resume &&
        source->kind==DOLLY_ENDPOINT_PARTITION && destination->kind==DOLLY_ENDPOINT_UNIT &&
        source->selected_rdb_dos_type==UINT32_C(0x48465300);
    dolly_amiga_transfer_close(t);
    dolly_surface_log_clear(&t->reader.log);
    memset(t,0,sizeof(*t));
    t->restoring=restore;
    t->resizing=resize||hfs_clone;
    t->parent=parent;
    if(resume && (!resume_device_path(&resume->target) ||
                  (!restore && !resume_device_path(&resume->source)))) {
        problem="A checkpoint endpoint path disagrees with its saved driver and unit.";
        goto fail;
    }
    if(((smart || resize) && !dolly_smart_copy_can_start(source,destination)) ||
       (!smart && !resize && (!raw_endpoint(destination) || (!restore && !raw_endpoint(source)))) ||
       destination->outside_range!=DOLLY_RANGE_STRICT ||
       (!restore && source->outside_range!=DOLLY_RANGE_STRICT)) {
        problem="Choose a whole disk or an in-range RDB partition. Restore requires a RAW/HDF or IFF DOLY file.";
        goto fail;
    }
    if(!restore && !dolly_surface_open(&t->reader,source,parent,DOLLY_IO_SOURCE,0,&warnings)) {
        problem=t->reader.failure;
        goto fail;
    }
    disk=calloc(1,sizeof(*disk));
    if(!disk) {
        problem="Not enough memory for the destination reader.";
        goto fail;
    }
    if(!dolly_surface_open(disk,destination,parent,DOLLY_IO_DESTINATION,0,&warnings)) {
        problem=disk->failure;
        goto fail;
    }
    if(resize && disk->rdb_overlaps_reserved) {
        problem="Destination overlaps the reserved RDB area. Resize would overwrite disk metadata.";
        goto fail;
    }
    if(resume && (!resume_extent_matches(&resume->target,disk,resume->sector_bytes) ||
                  (!restore && !resume_extent_matches(&resume->source,&t->reader,resume->sector_bytes)))) {
        problem="A checkpoint device identity, geometry or extent changed.";
        goto fail;
    }
    t->device=disk->device;
    t->geometry=disk->geometry;
    t->io=disk->effective_io;
    strcpy(t->device_name,disk->device_name);
    t->target.start=start_of(disk);
    t->target.length=length_of(disk);
    t->target.capacity=disk->geometry.block_count*disk->sector_bytes;
    t->target.sector_bytes=disk->sector_bytes;
    t->target.retry_limit=dolly_amiga_retry_limit();
    if(disk->is_rdb_partition) {
        t->target_partition_dos_type=disk->rdb_dos_type;
        t->target_rdb=plugin_rdb_geometry(disk);
    }
    if(whole_copy || whole_restore || device_disk_to_apple)describe_partition_table(disk,table);
    if(!smart && !resize && !whole_copy && !whole_restore && !device_disk_to_apple &&
       (!rdb_or_empty(disk,destination,"Destination",reason,sizeof(reason)) ||
       (!restore && !apm_copy && !rdb_or_empty(&t->reader,source,"Source",reason,sizeof(reason))))) {
        problem=reason;
        goto fail;
    }
    if(apm_copy && (!disk->is_rdb_partition || disk->sector_bytes!=512u ||
                   disk->rdb_dos_type!=UINT32_C(0x48465300) || !apple_rdb_target_safe(disk))) {
        problem="Select a validated, in-range ShapeShifter RDB partition.";
        goto fail;
    }
    if(device_disk_to_apple && (!t->reader.is_rdb_partition ||
        t->reader.rdb_dos_type!=UINT32_C(0x48465300) || disk->sector_bytes!=512u ||
        t->reader.sector_bytes!=512u || !apple_rdb_target_safe(&t->reader))) {
        problem="Choose a validated, in-range ShapeShifter source partition and a 512-byte whole target.";
        goto fail;
    }
    if(hfs_clone && (!disk->is_rdb_partition || !t->reader.is_rdb_partition ||
        disk->rdb_dos_type!=UINT32_C(0x48465300) || t->reader.rdb_dos_type!=UINT32_C(0x48465300) ||
        disk->sector_bytes!=512u || t->reader.sector_bytes!=512u ||
        !apple_rdb_target_safe(disk) || !apple_rdb_target_safe(&t->reader) ||
        shapeshifter_target_fit(t)==DOLLY_SHAPE_DEVICE_INVALID ||
        !dolly_shapeshifter_partition_fits(start_of(&t->reader),length_of(&t->reader)) ||
        !dolly_shapeshifter_file_fits(length_of(&t->reader)) ||
        !dolly_shapeshifter_file_fits(t->target.length))) {
        problem="HFS clone requires two disjoint, in-range ShapeShifter RDB partitions with 512-byte sectors.";
        goto fail;
    }
    if(smart || resize) {
        smart_block=(uint64_t)t->reader.rdb_size_block*t->reader.rdb_sectors_per_block;
        if(!t->reader.is_rdb_partition || !disk->is_rdb_partition) {
            problem=!t->reader.is_rdb_partition ?
                "Source must resolve to one in-range RDB partition." :
                "Destination must resolve to one in-range RDB partition.";
            goto fail;
        }
        const uint32_t type=t->reader.rdb_dos_type;
        const DollyAllocationFamily family=dolly_allocation_family(type);
        if(type==UINT32_C(0x50465303) && smart_block>=512u && smart_block<=4096u &&
           !(smart_block&(smart_block-1u))) {
            uint32_t root_type;
            if(dolly_pfs_read_root_type(t->reader.source,start_of(&t->reader),
                   length_of(&t->reader),(uint32_t)smart_block,t->reader.rdb_reserved_blocks,
                   &root_type)!=DOLLY_BLOCK_OK) {
                problem="Cannot read the PFS root at the source partition's reserved-block position.";
                goto fail;
            }
            if(root_type==DOLLY_PFS2_ROOT_TYPE) {
                pfs2_preview=preview_only=1;
                goto cancel;
            }
        }
        const int compatible=smart_block>=512u && smart_block<=32768u &&
            !(smart_block&(smart_block-1u)) && !(smart_block%disk->sector_bytes) &&
            smart_block==(uint64_t)disk->rdb_size_block*disk->rdb_sectors_per_block &&
            t->reader.rdb_reserved_blocks==disk->rdb_reserved_blocks && type==disk->rdb_dos_type;
        if(!compatible && dolly_amiga_plugin_supports(type,DOLLY_PLUGIN_COPY_SLOT) &&
           (type!=disk->rdb_dos_type ||
            t->reader.rdb_sectors_per_block!=disk->rdb_sectors_per_block)) {
            const uint64_t source_length=length_of(&t->reader);
            const uint32_t slots=dolly_plugin_copy_slots(resize,source_length,t->target.length);
            const int supported_copy=(resize || source_length==t->target.length) &&
                (dolly_amiga_plugin_capabilities(type)&slots);
            int outcome=0;
            problem=review_rdb_copy_layout(parent,&t->reader,disk,supported_copy,&outcome);
            t->destination_reselect=outcome!=0;
            if(problem)goto fail;
            t->failure=outcome>0?"Destination RDB updated. Reselect destination before copying.":
                        outcome<0?"RDB update failed. Reselect destination or use the recovery copy.":
                                  "Destination RDB review ended. No copy started.";
            goto cancel;
        }
        const int pfs3_geometry=type==UINT32_C(0x50465303) && compatible && smart_block==512u &&
            disk->sector_bytes==512u && t->reader.sector_bytes==512u && t->reader.rdb_reserved_blocks==2u &&
            disk->rdb_size_block==t->reader.rdb_size_block &&
            disk->rdb_sectors_per_block==t->reader.rdb_sectors_per_block;
        const int sfs_geometry=compatible && disk->sector_bytes==512u && t->reader.sector_bytes==512u &&
            disk->rdb_size_block==t->reader.rdb_size_block &&
            disk->rdb_sectors_per_block==t->reader.rdb_sectors_per_block;
        const int supported_sfs=sfs_geometry && dolly_sfs_supported_block_size(type,smart_block);
        const int sfs2_geometry=type==UINT32_C(0x53465302) && supported_sfs;
        const int plugin_geometry=(type!=UINT32_C(0x50465303) || pfs3_geometry) &&
            (family!=DOLLY_ALLOCATION_SFS || supported_sfs);
        if(resize && t->target.length==length_of(&t->reader)) {
            const int plugin=plugin_geometry &&
                dolly_amiga_plugin_supports(type,DOLLY_PLUGIN_COPY_SLOT);
            const int preview=!plugin && family!=DOLLY_ALLOCATION_UNKNOWN;
            if(!strcasecmp(t->reader.device.driver,t->device.driver) &&
               t->reader.device.unit==t->device.unit &&
               dolly_unit_relation(start_of(&t->reader),length_of(&t->reader),
                                   t->target.start,t->target.length)!=DOLLY_UNIT_RANGE_DISJOINT) {
                problem="The equal-size source and destination overlap on the same device and unit.";
                goto fail;
            }
            if(!compatible || t->reader.sector_bytes!=disk->sector_bytes) {
                problem="The partitions are the same size. Smart Copy requires matching sector size, filesystem block size, reserved blocks and DosType.";
                goto fail;
            }
            if(!plugin && !preview) {
                problem=dolly_amiga_plugin_missing(type);
                goto fail;
            }
            t->switch_to_smart_copy=dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_EQUAL_PART_SIZE),
                preview?"The partitions are the same size. Switch to Smart Copy for a read-only preview? Press Start to review the allocation plan."
                       :"The partitions are the same size. Switch to Smart Copy to copy allocated blocks? Press Start to review the plan.",
                DOLLY_TEXT(SMART_COPY),DOLLY_TEXT(CANCEL),NULL)==1;
            t->failure=t->switch_to_smart_copy?"Smart Copy selected. Press Start to review.":DOLLY_TEXT(XFER_TRANSFER_CANCELLED);
            goto cancel;
        }
        const int sfs2_resize=sfs2_geometry &&
            t->reader.rdb_preallocated_blocks<=1u && disk->rdb_preallocated_blocks<=1u;
        if(compatible && plugin_geometry && (!resize || !sfs2_geometry || sfs2_resize)) {
            const unsigned slot=smart?DOLLY_PLUGIN_COPY_SLOT:
                t->target.length>length_of(&t->reader)?DOLLY_PLUGIN_GROW_SLOT:DOLLY_PLUGIN_SHRINK_SLOT;
            problem=dolly_amiga_plugin_select(type,slot,&t->fs_plugin);
            if(problem)goto fail;
        }
        if(smart && t->fs_plugin.segment && (pfs3_geometry || supported_sfs))
            smart_family=family;
        if(!t->fs_plugin.segment && family!=DOLLY_ALLOCATION_UNKNOWN) {
            preview_only=1;
            goto cancel;
        }
        if(!compatible) {
            problem="Filesystem-aware copying requires matching block size, reserved blocks and DosType in validated RDB.";
            goto fail;
        }
    }
    if((smart || resize) && !t->fs_plugin.segment) {
        const uint32_t type=t->reader.rdb_dos_type;
        if(resize && dolly_amiga_plugin_supports(type,DOLLY_PLUGIN_PREVIEW_SLOT)) {
            preview_only=1;
            goto cancel;
        }
        problem=dolly_amiga_plugin_missing(type);
        goto fail;
    }
    if(!strcasecmp(t->device.driver,"scsi.device"))
        known_driver=!strncmp(t->device_name,"UAE-IDE ",8) ||
                     !strcmp(t->device_name,"UAE-IDE") || dolly_amiga_probe_rom_scsi(t->device.unit);
    t->check_target_mounts=1;
    batch=disk->transfer_bytes;
    if(restore) {
        DollyBlockStatus status=dolly_amiga_restore_source_open(&t->image,source,disk->sector_bytes,parent,&parts_review);
        if(status!=DOLLY_BLOCK_OK) {
            if(t->image.part_review_handled) {
                t->failure=DOLLY_TEXT(XFER_PARTS_UNRESOLVED);
                goto cancel;
            }
            snprintf(reason,sizeof(reason),DOLLY_FORMAT(DIAG_RESTORE_OPEN,"Cannot open the image or split manifest. Check sector size and required parts: %s."),
                     dolly_amiga_block_diagnostic(status));
            problem=reason;
            goto fail;
        }
        if(whole_restore && !t->image.is_dly && !resume && disk->sector_bytes==512u) {
            problem=check_whole_apple_transfer(t->image.blocks,t->target.length,
                                       &apple_whole_source,&whole_apple);
            if(problem)goto fail;
            if(!whole_apple) {
                const uint64_t image_bytes=dolly_block_size(t->image.blocks);
                const DollyAppleMedia flat=dolly_apple_media_probe(t->image.blocks,0,image_bytes);
                if(dolly_apple_media_is_volume(flat)) {
                    if(image_bytes>t->target.length) {
                        problem="The complete Macintosh volume does not fit. No sectors were written.";
                        goto fail;
                    }
                    problem=check_mac_system(t,t->image.blocks,&mac_system);
                    if(problem)goto fail;
                    if(!review_macintosh_warnings(parent,&warnings,&choice_review,mac_system,
                            flat!=DOLLY_APPLE_HFS,0,NULL,0,NULL,NULL,NULL))goto cancel;
                    const int choice=choose_apple_filedisk(parent,&choice_review,flat,1,0,1);
                    if(choice<0){problem="Cannot collect the Macintosh FileDisk choices.";goto fail;}
                    if(!choice)goto cancel;
                    if(choice==APPLE_BUILD_DISK) {
                        DollyEndpoint template={0};
                        if(!dolly_amiga_pick_titled_file(choice_review.retained_window,&template,
                                                         "Select Macintosh driver template"))goto cancel;
                        problem=dolly_amiga_restore_build_apple(&t->image,template.path);
                        if(!problem)problem=check_whole_apple_transfer(t->image.blocks,t->target.length,
                                                       &apple_whole_source,&whole_apple);
                        if(problem)goto fail;
                    }
                }
            }
        }
        if(disk->is_rdb_partition && disk->sector_bytes==512u) {
            if(!resume && !t->image.is_dly &&
               dolly_apple_map_candidates(t->image.blocks,0,dolly_block_size(t->image.blocks),NULL)==DOLLY_APPLE_APM) {
                if(!apple_rdb_target_safe(disk)) {
                    problem="The ShapeShifter destination is not disjoint from the RDB or its neighbors.";
                    goto fail;
                }
                int cancelled=0;
                problem=select_apm_transfer_volume(t,parent,t->image.blocks,&warnings,&cancelled);
                if(cancelled)goto cancel;
                if(problem)goto fail;
                t->image.apple_volume=t->image.blocks;
                t->image.blocks=t->apm_extent;
                t->apm_extent=NULL; /* RestoreSource now owns both handles. */
                verify=1;
            }
            int hfs_choice=0,mac_action=1;
            DollyHfsPlusLossReview *losses_to_review=NULL;
            char roman_refusal[192]="",ce_refusal[192]="";
            unsigned script_hint=0;
            const DollyWarningCycle *script_options=NULL;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
            static const char *script_labels[]={"Roman","CE",NULL};
            unsigned script=0;
            /* Roman and CE are the script identifiers used by the conversion
             * instructions; only the gadget label is translated. */
            DollyWarningCycle script_cycle={DOLLY_TEXT(XFER_HFS_SCRIPT),script_labels,0,0,&script};
            hfs_choice=!resume && !t->image.is_dly &&
                dolly_block_size(t->image.blocks)!=t->target.length &&
                shapeshifter_target_fit(t)==DOLLY_SHAPE_DEVICE_LEGACY;
            const int try_conversion=!resume && !t->image.is_dly &&
                shapeshifter_target_fit(t)==DOLLY_SHAPE_DEVICE_LEGACY;
#else
            const int try_conversion=0;
#endif
            problem=check_shapeshifter_write(t,t->image.blocks,&apple_format,hfs_choice,try_conversion,&has_extended);
            if(problem)goto fail;
            if(!resume && (apple_format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(apple_format))) {
                problem=check_mac_system(t,t->image.blocks,&mac_system);
                if(problem)goto fail;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
                if(try_conversion && (apple_format==DOLLY_APPLE_HFS_PLUS ||
                                      apple_format==DOLLY_APPLE_WRAPPED_HFS_PLUS)) {
                    script_options=&script_cycle;
                    if(show_status)show_status(DOLLY_TEXT(XFER_HFS_CHECK_NAMES));
                    const char *why=open_hfs_conversion(t,NULL,HFS_CONVERT_MACROMAN);
                    if(!why)script_cycle.eligible|=1u;
                    else snprintf(roman_refusal,sizeof(roman_refusal),"%s",why);
                    dolly_amiga_hfs_close(&t->hfs);
                    why=open_hfs_conversion(t,NULL,HFS_CONVERT_MACCE);
                    if(!why)script_cycle.eligible|=2u;
                    else snprintf(ce_refusal,sizeof(ce_refusal),"%s",why);
                    dolly_amiga_hfs_close(&t->hfs);
                    /* Preserve the separate, explicitly reviewed ASCII
                     * omissions path. The two scripts encode the tested
                     * ASCII repertoire identically and omit nothing else. */
                    if(!script_cycle.eligible && (hfs_losses=malloc(sizeof(*hfs_losses)))!=NULL) {
                        DollyHfsPluginResult plan;
                        why=dolly_amiga_hfs_call_review(&t->hfs,DOLLY_HFS_OP_PLAN_OMISSIONS,
                            t->image.blocks,0,dolly_block_size(t->image.blocks),t->target.length/512u,
                            &plan,hfs_losses);
                        if(!why && hfs_losses->count) {
                            script_cycle.eligible=3u;
                            losses_to_review=hfs_losses;
                        }
                        dolly_amiga_hfs_close(&t->hfs);
                        if(!losses_to_review){free(hfs_losses);hfs_losses=NULL;}
                    }
                    if(script_cycle.eligible==3u) {
                        DollyHfsPluginResult advisory;
                        if(!dolly_amiga_hfs_call(&t->hfs,DOLLY_HFS_OP_SCRIPT_HINT,t->image.blocks,
                                               0,dolly_block_size(t->image.blocks),0,&advisory))
                            script_hint=advisory.detail.script_hint;
                        dolly_amiga_hfs_close(&t->hfs);
                    }
                    if(script_cycle.eligible==2u ||
                       (script_cycle.eligible==3u && script_hint==2u))script_cycle.initial=1u;
                } else if(try_conversion && has_extended) {
                    script_options=&script_cycle;
                    snprintf(roman_refusal,sizeof(roman_refusal),"%s",DOLLY_TEXT(XFER_HFS_CONVERT_FLAT));
                    snprintf(ce_refusal,sizeof(ce_refusal),"%s",roman_refusal);
                }
#endif
                mac_action=review_macintosh_warnings(parent,&warnings,&choice_review,mac_system,has_extended,t->image.set!=NULL,script_options,
                                                     script_hint,losses_to_review,roman_refusal,ce_refusal);
                if(!mac_action)goto cancel;
            }
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
            if(mac_action==2 && script<2u && (script_cycle.eligible&(1u<<script))) {
                const int convert=script?HFS_CONVERT_MACCE:HFS_CONVERT_MACROMAN;
                problem=lock_hfs_filedisk(t,source->path,disk->buffer);
                if(!problem && show_status)show_status(DOLLY_TEXT(XFER_HFS_PREPARE_STANDARD));
                if(!problem)problem=open_hfs_conversion(t,hfs_losses,hfs_losses?HFS_CONVERT_ASCII:convert);
                if(problem)goto fail;
                hfs_omitted=hfs_losses?hfs_losses->count:0;
                hfs_name_mode=convert;
                free(hfs_losses);
                hfs_losses=NULL;
                if(!extent_anchors(disk->source,t->target.start,t->target.length,
                                  disk->sector_bytes,disk->buffer,&apple_first,&apple_last)) {
                    problem="Cannot read the destination anchors before HFS conversion.";
                    goto fail;
                }
                t->resized_extent=t->hfs.view;
                t->hfs_projection=DOLLY_HFS_PROJECTION_CONVERT;
                apple_format=DOLLY_APPLE_HFS;
                has_extended=0;
                verify=1;
            } else {
                free(hfs_losses);
                hfs_losses=NULL;
            }
#endif
            if(!resume && !t->apple_selection.entry && !t->hfs_projection && dolly_apple_media_is_volume(apple_format)) {
                if(dolly_block_size(t->image.blocks)>t->target.length && !(hfs_choice && apple_format==DOLLY_APPLE_HFS)) {
                    problem="The original FileDisk does not fit the destination partition. No sectors were written.";
                    goto fail;
                }
                const int choice=choose_apple_filedisk(parent,&choice_review,apple_format,
                    dolly_block_size(t->image.blocks)<=t->target.length,
                    hfs_choice && apple_format==DOLLY_APPLE_HFS,0);
                if(choice<0) {
                    problem="Cannot collect the Macintosh FileDisk choices.";
                    goto fail;
                }
                if(!choice)goto cancel;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
                if(choice==APPLE_RESIZE_FLAT) {
                    const uint64_t original=dolly_block_size(t->image.blocks);
                    problem=lock_hfs_filedisk(t,source->path,disk->buffer);
                    if(problem)goto fail;
                    DollyHfsPluginResult resized;
                    const DollyShapeExtent from={DOLLY_SHAPE_FILEDISK,0,original},
                        to={DOLLY_SHAPE_DEVICEDISK,t->target.start,t->target.length};
                    if(show_status)show_status("Checking HFS allocation and resize geometry...");
                    problem=dolly_shapeshifter_check_extents(t->image.blocks,from,to);
                    if(!problem)
                        problem=dolly_amiga_hfs_call(&t->hfs,DOLLY_HFS_OP_RESIZE_VIEW,t->image.blocks,
                                                    0,original,to.bytes/512u,&resized);
                    if(problem)goto fail;
                    t->resized_extent=resized.view;
                    if(!extent_anchors(disk->source,t->target.start,t->target.length,
                                      disk->sector_bytes,disk->buffer,&apple_first,&apple_last)) {
                        problem="Cannot read the destination anchors before HFS resize.";
                        goto fail;
                    }
                    t->hfs_projection=DOLLY_HFS_PROJECTION_RESIZE;
                    verify=1;
                }
#endif
                if(!t->image.apple_template) {
                    input=t->hfs_projection?t->resized_extent:t->image.blocks;
                    problem=check_shapeshifter_write(t,input,&apple_format,0,0,NULL);
                    if(problem)goto fail;
                }
            }
        }
        if(!t->image.apple_template && !whole_apple)approval=assess_image(t,disk->source,destination);
        if(!t->image.apple_template && !whole_apple && approval.decision==DOLLY_RESTORE_BLOCKED) {
            problem=approval.reason;
            goto fail;
        }
        if(!whole_apple && approval.size!=DOLLY_RESTORE_SIZE_EQUAL) {
            uint64_t image_bytes=dolly_block_size(t->image.blocks);
            int smaller=approval.size==DOLLY_RESTORE_SIZE_SMALLER;
            char difference[21];
            dolly_surface_log_decimal(a,image_bytes);
            dolly_surface_log_decimal(b,t->target.length);
            dolly_surface_log_decimal(difference,smaller?t->target.length-image_bytes:
                                                        image_bytes-t->target.length);
            snprintf(reason,sizeof(reason),"Image: %s bytes. Destination: %s bytes. Difference: %s bytes.\n%s",
                     a,b,difference,smaller?
                     "Dolly writes the entire image and leaves the remaining destination sectors untouched. "
                     "The restored layout may leave that extra space unusable. No partition or filesystem is expanded.":
                     "Dolly writes only the part that fits. The end of the image will be lost. "
                     "Partitions or filesystems may be incomplete, corrupt or unreadable.");
            if(!dolly_warning_add(&warnings,smaller?"Image smaller than destination":
                                "Image larger than destination",reason,"Accept size difference")) {
                problem="Cannot collect Restore size warning.";
                goto fail;
            }
        }
        if(approval.decision==DOLLY_RESTORE_MISMATCH) {
            snprintf(reason,sizeof(reason),"%s\nProceed at your own risk.",approval.reason);
            if(!dolly_warning_add(&warnings,DOLLY_TEXT(XFER_RESTORE_COMPAT),reason,DOLLY_TEXT(XFER_PROCEED))) {
                problem="Cannot collect Restore compatibility warning.";
                goto fail;
            }
        }
        {
            uint32_t n=0;
            BPTR lock=t->image.lock;
            do {
                problem=dolly_amiga_guard_file_transfer(&warnings,lock,&disk->device,
                                                         t->target.start,t->target.length);
                if(problem)goto fail;
                lock=dolly_amiga_restore_volume(&t->image,++n);
            } while(lock);
            if(t->image.apple_template &&
               (!t->image.template_lock || !t->image.lock ||
                SameLock(t->image.template_lock,t->image.lock)!=LOCK_SAME)) {
                problem=dolly_amiga_guard_file_transfer(&warnings,t->image.template_lock,&disk->device,
                                                         t->target.start,t->target.length);
                if(problem)goto fail;
            }
        }
        input=t->hfs_projection?t->resized_extent:t->image.blocks;
    } else {
        if(whole_copy && !resume && t->reader.sector_bytes==512u && disk->sector_bytes==512u) {
            problem=check_whole_apple_transfer(t->reader.source,t->target.length,
                                       &apple_whole_source,&whole_apple);
            if(problem)goto fail;
        }
        if((!apm_copy && !resize && !whole_apple && !device_disk_to_apple && !hfs_clone &&
            length_of(&t->reader)!=t->target.length) || t->reader.sector_bytes!=disk->sector_bytes) {
            dolly_surface_log_decimal(a,length_of(&t->reader));
            dolly_surface_log_decimal(b,t->target.length);
            snprintf(reason,sizeof(reason),"Source: %s bytes, %lu B/sector.\n"
                     "Destination: %s bytes, %lu B/sector.\nCopy requires equal sizes and sector widths.",
                     a,(unsigned long)t->reader.sector_bytes,b,(unsigned long)disk->sector_bytes);
            problem=reason;
            goto fail;
        }
        if(!strcasecmp(t->reader.device.driver,disk->device.driver) &&
           t->reader.device.unit==disk->device.unit) {
            if(dolly_unit_relation(start_of(&t->reader),length_of(&t->reader),
                    t->target.start,t->target.length)!=DOLLY_UNIT_RANGE_DISJOINT) {
                problem="Source and destination overlap on the same unit.";
                goto fail;
            }
            if(!dolly_amiga_mounted_extents(&t->reader.device,start_of(&t->reader),
                                           length_of(&t->reader),0,&t->observed_mounts)) {
                problem="Cannot inspect the source filesystems on this unit.";
                goto fail;
            }
            for(unsigned i=0;i<t->observed_mounts.count;++i) {
                const DollyMountedVolume *mount=&t->observed_mounts.entries[i];
                if(dolly_unit_relation(mount->start,mount->length,t->target.start,
                                       t->target.length)!=DOLLY_UNIT_RANGE_DISJOINT) {
                    problem="A source DOS device also covers the destination or has an unknown range.";
                    goto fail;
                }
            }
            if(!dolly_amiga_warn_same_unit(&warnings)) {
                problem="Cannot collect same-unit warning.";
                goto fail;
            }
        }
        if(batch>t->reader.transfer_bytes)batch=t->reader.transfer_bytes;
        if(resize && dolly_allocation_family(t->reader.rdb_dos_type)==DOLLY_ALLOCATION_SFS &&
           batch<smart_block) {
            problem="SFS resize needs a transfer size large enough to verify one filesystem block.";
            goto fail;
        }
        if(!dolly_amiga_guard_read(&t->reader.mount_guard,parent,&t->reader.device,
                                  start_of(&t->reader),length_of(&t->reader),0)) {
            problem="The source filesystem could not be isolated.";
            goto fail;
        }
        const int sfs_shrink=resize && t->target.length<length_of(&t->reader) && smart_block==512u &&
                             dolly_allocation_family(t->reader.rdb_dos_type)==DOLLY_ALLOCATION_SFS;
        if(dolly_block_open_backend(length_of(&t->reader),
                                    (hfs_clone || sfs_shrink)?read_hfs_clone_source:read_extent,keep_reader,
                                    t,&t->copy_extent)!=DOLLY_BLOCK_OK) {
            problem="Cannot allocate the copy source.";
            goto fail;
        }
        input=t->copy_extent;
        if(device_disk_to_apple) {
            const DollyAppleMedia flat=dolly_apple_media_probe(input,0,dolly_block_size(input));
            if(!dolly_apple_media_is_volume(flat)) {
                problem="The ShapeShifter partition has no verified flat Macintosh volume.";
                goto fail;
            }
            problem=check_mac_system(t,input,&mac_system);
            if(problem)goto fail;
            if(!review_macintosh_warnings(parent,&warnings,&choice_review,mac_system,
                    flat!=DOLLY_APPLE_HFS,0,NULL,0,NULL,NULL,NULL))goto cancel;
            DollyEndpoint template={0};
            if(!dolly_amiga_pick_titled_file(choice_review.retained_window?choice_review.retained_window:parent,
                                             &template,"Select Macintosh driver template"))goto cancel;
            t->image.blocks=input;
            problem=dolly_amiga_restore_build_apple(&t->image,template.path);
            if(problem){t->image.blocks=NULL;goto fail;}
            t->copy_extent=NULL; /* Restore source owns both the slice and the generated view. */
            input=t->image.blocks;
            problem=check_whole_apple_transfer(input,t->target.length,&apple_whole_source,&whole_apple);
            if(!problem)problem=dolly_amiga_guard_file_transfer(&warnings,t->image.template_lock,&disk->device,
                                                                t->target.start,t->target.length);
            if(problem)goto fail;
        }
        if(apm_copy) {
            int cancelled=0;
            problem=select_apm_transfer_volume(t,parent,input,&warnings,&cancelled);
            if(cancelled)goto cancel;
            if(problem)goto fail;
            input=t->apm_extent;
            verify=1;
        }
        if(hfs_clone) {
            DollyHfsPluginResult result;
            if(dolly_apple_media_probe(input,0,dolly_block_size(input))!=DOLLY_APPLE_HFS) {
                problem="Clone and resize requires a flat HFS Standard source.";
                goto fail;
            }
            problem=check_mac_system(t,input,&mac_system);
            if(problem)goto fail;
            if(!review_macintosh_warnings(parent,&warnings,&choice_review,mac_system,
                                          0,1,NULL,0,NULL,NULL,NULL))goto cancel;
            if(show_status)show_status("Checking HFS allocation and resize geometry...");
            problem=dolly_amiga_hfs_call(&t->hfs,DOLLY_HFS_OP_RESIZE_VIEW,input,
                                        0,dolly_block_size(input),t->target.length/512u,&result);
            if(problem)goto fail;
            if(!result.view || dolly_block_size(result.view)!=t->target.length ||
               !extent_anchors(disk->source,t->target.start,t->target.length,512u,disk->buffer,
                               &apple_first,&apple_last)) {
                problem="Cannot verify the HFS projection or destination anchors.";
                goto fail;
            }
            t->resized_extent=result.view;
            t->hfs_projection=DOLLY_HFS_PROJECTION_RESIZE;
            input=t->resized_extent;
            /* Route resized DeviceDisks through the same address-range
             * approval, NSD checks and post-confirmation Apple validation
             * as a raw copy. The plugin's volume-size bounds still apply. */
            apple_format=DOLLY_APPLE_HFS;
            verify=1;
        } else if(!smart && !resize && disk->is_rdb_partition && disk->sector_bytes==512u) {
            problem=check_shapeshifter_write(t,input,&apple_format,0,0,&has_extended);
            if(problem)goto fail;
            if(!resume && (apple_format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(apple_format))) {
                problem=check_mac_system(t,input,&mac_system);
                if(problem)goto fail;
                if(!review_macintosh_warnings(parent,&warnings,NULL,mac_system,has_extended,1,NULL,0,NULL,NULL,NULL))goto cancel;
            }
        }
    }
    if(!whole_apple && t->target_partition_dos_type==UINT32_C(0x48465300) &&
       dolly_apple_media_is_volume(apple_format) && shapeshifter_target_fit(t)>=DOLLY_SHAPE_DEVICE_320) {
        if(resume || !apple_rdb_target_safe(disk)) {
            problem="The ShapeShifter 3.20+ DeviceDisk range must be a verified, disjoint RDB partition. Start a new transfer.";
            goto fail;
        }
        const int needs_io64=shapeshifter_target_fit(t)==DOLLY_SHAPE_DEVICE_320_IO64;
        if(needs_io64 && !probe_extended_write(t,known_driver)) {
            problem="Dolly could not qualify NSD READ64/WRITE64 for this destination. No sectors were written.";
            goto fail;
        }
        t->shapeshifter_320=1;
        verify=1;
    }
    if(resume) {
        uint32_t source_first,source_last,target_first,target_last;
        if(restore && (dolly_block_size(input)!=resume->source.length ||
           !!t->image.is_dly!=(source->image_format==DOLLY_IMAGE_IFF_DOLY))) {
            problem="The checkpoint image format or decoded size changed.";
            goto fail;
        }
        if(resume->batch_bytes>batch) {
            problem="Current I/O settings cannot handle the checkpoint batch size.";
            goto fail;
        }
        batch=resume->batch_bytes;
        if(!extent_anchors(input,0,t->image.is_dly?disk->sector_bytes:dolly_block_size(input),
                           disk->sector_bytes,disk->buffer,&source_first,&source_last) ||
           !extent_anchors(disk->source,t->target.start,t->target.length,disk->sector_bytes,
                           disk->buffer,&target_first,&target_last) ||
           !resume_anchors_match(resume,source_first,source_last,target_first,target_last)) {
            problem="A checkpoint source or original destination anchor no longer matches.";
            goto fail;
        }
    }

    if(smart || resize) {
        DollyPluginResult plugin_plan={0};
        if(resize && t->fs_plugin.segment) {
            DollyPluginRequest request=plugin_resize_request(t,disk,input,(uint32_t)smart_block,DOLLY_PLUGIN_PLAN);
            const int pfs_relocation=request.dos_type==UINT32_C(0x50465303) &&
                request.recovery_choice==DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
            if(pfs_relocation && smart_progress)smart_progress(0u);
            if(show_status)show_status(pfs_relocation?DOLLY_TEXT(XFER_PFS_RESIZE_CHECK):
                                       "Checking the filesystem resize plan...");
            request.progress=smart_progress;
            request.finding=add_plugin_finding;
            request.context=&warnings;
            problem=dolly_amiga_plugin_call(&t->fs_plugin,&request,&plugin_plan);
            if(problem)goto fail;
            t->fs_plugin.plan=plugin_plan.plan;
            if(!plugin_plan.plan) {
                problem="The filesystem plugin returned no resize plan.";
                goto fail;
            }
            if(plugin_plan.recovery) {
                const uint32_t type=t->reader.rdb_dos_type;
                const uint32_t options=plugin_plan.recovery_options;
                if(plugin_plan.recovery!=DOLLY_PLUGIN_RECOVERY_SFS_RECYCLE_BIN || plugin_plan.write_ready ||
                   (type!=UINT32_C(0x53465300) && type!=UINT32_C(0x53465302)) ||
                   !(options&DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE) ||
                   (options&~(DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE|DOLLY_PLUGIN_RECYCLE_DIRECT)) ||
                   !plugin_plan.recovery_details) {
                    problem="Unsupported recovery request from the filesystem plugin.";
                    goto fail;
                }
                const int choice=choose_sfs_working_image(parent,&choice_review,plugin_plan.recovery_details,
                                                           options&DOLLY_PLUGIN_RECYCLE_DIRECT);
                if(choice<0) {
                    problem="Cannot prepare the SFS working image choices.";
                    goto fail;
                }
                if(!choice)goto cancel;
                if(choice==SFS_EXPORT_IMAGE) {
                    DollyEndpoint working={0};
                    if(!dolly_amiga_pick_file(choice_review.retained_window,&working,1))goto cancel;
                    snprintf(reason,sizeof(reason),"Save a verified copy to %.200s. The source and "
                             "the selected destination partition will not be modified.",working.path);
                    if(!dolly_warning_add(&warnings,"Create working image",reason,DOLLY_TEXT(XFER_CREATE_IMAGE)) ||
                       !dolly_warnings_prepend_kept(&warnings,&choice_review)) {
                        problem="Cannot collect the SFS working image warnings.";
                        goto fail;
                    }
                    if(!dolly_warnings_review(parent,&warnings))goto cancel;
                    dolly_amiga_plugin_close(&t->fs_plugin);
                    problem=prepare_sfs_export(t,input,&working,(uint32_t)smart_block);
                    if(problem)goto fail;
                    dolly_surface_close(disk);
                    free(disk);
                    dolly_warnings_clear(&warnings);
                    return 1;
                }
                if(choice!=SFS_SHOW_ANALYSIS) {
                    DollyPluginResult recovered;
                    request.phase=DOLLY_PLUGIN_PLAN_RECOVERY;
                    if(choice==SFS_OMIT_RECYCLED && (options&DOLLY_PLUGIN_RECYCLE_DIRECT)) {
                        request.recovery_choice=DOLLY_PLUGIN_RECYCLE_DIRECT;
                        if(show_status)show_status("Checking SFS recycle-bin omission...");
                    } else if(choice==SFS_SELECT_IMAGE) {
                        DollyEndpoint working={0};
                        if(!select_sfs_purged_image(t,choice_review.retained_window,&working,&problem)) {
                            if(problem)goto fail;
                            goto cancel;
                        }
                        request.recovery_choice=DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE;
                        request.working_source=t->sfs_working;
                        if(show_status)show_status("Checking the purged SFS working image...");
                    } else {
                        problem="Invalid SFS recovery selection.";
                        goto fail;
                    }
                    problem=dolly_amiga_plugin_call(&t->fs_plugin,&request,&recovered);
                    if(problem)goto fail;
                    if(recovered.plan!=t->fs_plugin.plan || !recovered.write_ready || recovered.recovery) {
                        problem="The filesystem plugin returned no writable recovery plan.";
                        goto fail;
                    }
                    plugin_plan=recovered;
                }
            }
        }
        if(resize) {
            plugin_requirements=plugin_plan.write_requirements;
            if(plugin_requirements&DOLLY_PLUGIN_REQUIRE_READBACK)verify=1;
            const DollyAllocationFamily family=dolly_allocation_family(t->reader.rdb_dos_type);
            if((plugin_requirements&DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK) &&
               (family==DOLLY_ALLOCATION_SFS || family==DOLLY_ALLOCATION_PFS) &&
               (strcasecmp(t->reader.device.driver,t->device.driver) ||
                t->reader.device.unit==t->device.unit)) {
                problem="PFS/3 and SFS relocation require separately selected units on the same driver.";
                goto fail;
            }
            snprintf(resize_details,sizeof(resize_details),"%.95s",plugin_plan.plan_details);
            if(!plugin_plan.write_ready) {
                if(!dolly_amiga_read_guard_check(t->reader.mount_guard)) {
                    problem="The source filesystem changed during bitmap analysis.";
                    goto fail;
                }
                /* The analysis is complete. Keep only the read-only findings,
                 * then release both endpoints before displaying the report. */
                dolly_warnings_clear(&warnings);
                const DollyPluginRequest preview={.phase=DOLLY_PLUGIN_RENDER_PREVIEW,
                    .block_bytes=(uint32_t)smart_block,.reserved=t->reader.rdb_reserved_blocks,
                    .dos_type=t->reader.rdb_dos_type,.finding=add_plugin_finding,.context=&warnings};
                problem=dolly_amiga_plugin_call(&t->fs_plugin,&preview,NULL);
                if(problem)goto fail;
                if(choice_review.retained_window) {
                    if(!dolly_warnings_prepend_kept(&warnings,&choice_review)) {
                        problem="Cannot collect the SFS analysis rows.";
                        goto fail;
                    }
                    warnings.information_only=1;
                }
                resize_preview_ready=preview_only=1;
                goto cancel;
            }
        } else {
            problem=read_smart_copy_plan(&t->reader,disk,input,(uint32_t)smart_block,
                                        &smart_report,smart_progress,append_smart_range,t,&t->fs_plugin,NULL);
            if(problem)goto fail;
            if(t->smart_range_count!=smart_report.copy_runs) {
                problem="The Smart Copy range count differs from the bitmap report.";
                goto fail;
            }
        }
    }

    dolly_surface_log_decimal(a,t->target.start/disk->sector_bytes);
    transfer_bytes=dolly_block_size(input);
    if(whole_apple) {
        verify=1;
        t->whole_apple=1;
        apple_whole_target_type=dolly_apple_whole_disk(disk->source,&apple_whole_target);
        if(apple_whole_target_type!=DOLLY_APPLE_UNKNOWN && apple_whole_target_type!=DOLLY_APPLE_APM) {
            problem="The destination has an ambiguous, unsupported or unreadable Apple disk layout.";
            goto fail;
        }
    }
    if(transfer_bytes>t->target.length)transfer_bytes=t->target.length;
    if(resize)transfer_bytes=t->target.length;
    unsigned warnings_before_volumes=warnings.count;
    if(!collect_volume_overwrite_warnings(t,disk,transfer_bytes,&warnings)) {
        problem="Cannot inspect volumes in the destination range.";
        goto fail;
    }
    int existing_volume=warnings.count!=warnings_before_volumes;
    dolly_surface_log_decimal(b,transfer_bytes/disk->sector_bytes);
    /* Abbreviate paths only in the review, not in the operation. Reserve
     * room for the destructive suffix and fail closed if it cannot fit. */
    char source_display[91],destination_display[96],erase_display[49];
    const size_t source_room=whole_apple?81u:sizeof(source_display);
    const size_t destination_room=whole_apple?81u:sizeof(destination_display);
    warning_display_path(source_display,source_room,source->path);
    warning_display_path(destination_display,destination_room,destination->path);
    warning_display_path(erase_display,sizeof(erase_display),destination->path);
    int reason_n;
    if(whole_apple) {
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_APPLE,"%s\nSource: \"%.115s\"\nDestination: \"%.115s\"\n"
                 "Write and verify %s sectors from LBA 0, including the complete Apple map and driver area. "
                 "%sDestination layout: %s. Back up the destination before proceeding."),
                 t->image.apple_template?DOLLY_TEXT(XFER4_BUILD_TITLE):DOLLY_TEXT(XFER4_COPY_APPLE),
                 source_display,destination_display,b,transfer_bytes<t->target.length?
                 DOLLY_TEXT(XFER4_APPLE_TAIL):"",
                 apple_whole_target_type==DOLLY_APPLE_APM?"Apple Partition Map":table);
    } else if(t->shapeshifter_320) {
        const int large=!dolly_shapeshifter_file_fits(t->target.length);
        const int high=shapeshifter_target_fit(t)==DOLLY_SHAPE_DEVICE_320_IO64;
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER_SHAPE_APPROVAL,"%s%s"
                 "This DeviceDisk configuration works only with ShapeShifter 3.20 or newer "
                 "by Laine Jones. Using it with ShapeShifter 3.11 may cause data loss.\n"
                 "Source: %.90s\nDestination: %.110s\n"
                 "Proceed overwrites %s sectors at LBA %s and verifies them after writing. "
                 "Back up the destination and detach it from ShapeShifter first."),
                 large?DOLLY_TEXT(XFER_SHAPE_LARGE):"",
                 !high?"":t->target.start>=UINT64_C(0x100000000)?
                     DOLLY_TEXT(XFER_SHAPE_HIGH):
                     DOLLY_TEXT(XFER_SHAPE_CROSS),
                 source_display,destination_display,b,a);
    } else if(t->hfs_projection==DOLLY_HFS_PROJECTION_CONVERT) {
        char omission[128]="";
        if(hfs_omitted)snprintf(omission,sizeof(omission),
            DOLLY_FORMAT(XFER_HFS_OMITTED_COUNT,"%u reviewed metadata entries will be omitted from the destination.\n"),
            hfs_omitted);
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER_HFS_APPROVE_CONVERT,
                 "Convert the HFS Plus FileDisk to HFS Standard.\n%s%s"
                 "Destination: %.135s, starting at LBA %s. Overwrite %s sectors; the RDB is not rewritten.\n"
                 "Read-back verification is required. No resume file will be available. "
                 "Startup is not verified. ShapeShifter must be stopped or the guest disks detached."),
                 hfs_name_mode==HFS_CONVERT_MACCE?DOLLY_TEXT(XFER_HFS_FILENAME_CE):
                 hfs_name_mode==HFS_CONVERT_MACROMAN?DOLLY_TEXT(XFER_HFS_FILENAME_ROMAN):"",
                 omission,destination_display,a,b);
    } else if(t->hfs_projection) {
        char original[21];
        dolly_surface_log_decimal(original,dolly_block_size(hfs_clone?t->copy_extent:t->image.blocks)/512u);
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_HFS_RESIZE,"%s HFS Standard from %s to %s sectors.\n"
                 "Destination: %.135s, starting at LBA %s. The RDB is not rewritten.\n"
                 "Read-back verification is required. No resume file will be available. "
                 "ShapeShifter must be stopped or the guest disks detached."),
                 hfs_clone?DOLLY_TEXT(CLONE_RESIZE):DOLLY_TEXT(XFER4_RESIZE_FILEDISK),original,b,destination_display,a);
    } else if(resume) {
        char cursor[21],uncertain[21],remaining[21];
        dolly_surface_log_decimal(cursor,(t->target.start+resume->committed)/disk->sector_bytes);
        dolly_surface_log_decimal(uncertain,resume->uncertain/disk->sector_bytes);
        dolly_surface_log_decimal(remaining,(resume->bytes-resume->committed)/disk->sector_bytes);
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_RESUME,"%s from checkpoint\nSource: %.135s\nDestination: %.135s\n"
                 "Write %s sectors from destination LBA %s. Dolly will check the committed prefix "
                 "and read the %s uncertain sectors before writing. The uncertain batch is "
                 "rewritten in full and verified."),
                 restore?DOLLY_TEXT(RESTORE_IMAGE):DOLLY_TEXT(SECTOR_COPY),source_display,destination_display,
                 remaining,cursor,uncertain);
    } else if(whole_copy || whole_restore)
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_WHOLE,"%s of entire disk\nSource: \"%.135s\"\n"
                 "Destination: \"%.135s\"\n"
                 "Partition table on the disk to be overwritten: %s.\n"
                 "Write %s sectors starting at LBA 0. Verification: %s."),
                 restore?DOLLY_TEXT(RESTORE_IMAGE):DOLLY_TEXT(SECTOR_COPY),source_display,destination_display,table,b,verify?DOLLY_TEXT(XFER4_VERIFY_ON):DOLLY_TEXT(XFER4_VERIFY_OFF));
    else if(resize) {
        char from[40],to[40];
        dolly_format_block_amount(from,dolly_block_size(input)/smart_block,(uint32_t)smart_block);
        dolly_format_block_amount(to,t->target.length/smart_block,(uint32_t)smart_block);
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_RESIZE,"Clone and resize\nSource: %.120s\nDestination: %.120s\n"
                 "%s to %s. %s\nWrites the entire destination partition. "
                 "Read-back verification: %s. The partition table is preserved."),
                 source_display,destination_display,from,to,resize_details,verify?DOLLY_TEXT(XFER4_VERIFY_ON):DOLLY_TEXT(XFER4_VERIFY_OFF));
    } else if(smart) {
        char allocated[40],skipped[40],ranges[21];
        dolly_format_block_amount(allocated,smart_report.used,smart_report.block_bytes);
        dolly_format_block_amount(skipped,smart_report.blocks-smart_report.used,smart_report.block_bytes);
        dolly_surface_log_decimal(ranges,smart_report.copy_runs);
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_SMART,"Smart Copy\nSource: %.125s\nDestination: %.125s\n"
                 "Write %s occupied or reserved blocks in %s ranges. Verification: %s.\n"
                 "Skip %s free blocks. Their previous destination content will remain.%s"),
                 source_display,destination_display,allocated,ranges,verify?DOLLY_TEXT(XFER4_VERIFY_ON):DOLLY_TEXT(XFER4_VERIFY_OFF),skipped,
                 smart_family==DOLLY_ALLOCATION_PFS?DOLLY_TEXT(XFER4_SMART_PFS):
                 smart_family==DOLLY_ALLOCATION_SFS && start_of(&t->reader)!=t->target.start?
                     DOLLY_TEXT(XFER4_SMART_SFS):"");
    } else
        reason_n=snprintf(reason,sizeof(reason),DOLLY_FORMAT(XFER4_APPROVE_RAW,"%s\nSource: %.160s\nDestination: %.160s\n"
                 "Write %s sectors starting at LBA %s. Verification: %s."),
                 restore?DOLLY_TEXT(RESTORE_IMAGE):DOLLY_TEXT(SECTOR_COPY),source_display,destination_display,b,a,
                 verify?DOLLY_TEXT(XFER4_VERIFY_ON):DOLLY_TEXT(XFER4_VERIFY_OFF));
    if(reason_n<0 || (size_t)reason_n>=sizeof(reason)) {
        problem=DOLLY_TEXT(XFER4_WARNING_LIMIT);
        goto fail;
    }
    /* The summary may shorten paths to preserve the destructive suffix.
     * Keep an unambiguous full-identity row in the same review. */
    if(strlen(source->path)>=source_room ||
       strlen(destination->path)>=destination_room ||
       (!t->shapeshifter_320 && strlen(destination->path)>=sizeof(erase_display))) {
        char full_paths[640];
        const int paths_n=snprintf(full_paths,sizeof(full_paths),"%s: %s\n%s: %s",
                                   DOLLY_TEXT(SOURCE),source->path,
                                   DOLLY_TEXT(DESTINATION),destination->path);
        if(paths_n<0 || (size_t)paths_n>=sizeof(full_paths) ||
           !dolly_warning_add(&warnings,DOLLY_TEXT(XFER4_ENDPOINTS_TITLE),full_paths,NULL)) {
            problem=DOLLY_TEXT(XFER4_WARNING_LIMIT);
            goto fail;
        }
    }
    if(!snapshot_destination_mounts(t)) {
        problem=t->failure?t->failure:"Cannot collect warnings about mounted filesystems.";
        goto fail;
    }
    if(!t->shapeshifter_320) {
        const size_t used=(size_t)reason_n;
        const int suffix=snprintf(reason+used,sizeof(reason)-used,
                 DOLLY_FORMAT(XFER4_APPROVE_ERASE,"\nClicking on %s will irreversibly wipe data from %.120s."
                 "\nDestination filesystems will be taken offline automatically.%s"),
                 resume?DOLLY_TEXT(RESUME):DOLLY_TEXT(XFER_PROCEED),erase_display,
                 existing_volume || t->image.apple_template?"":DOLLY_TEXT(XFER4_BACKUP));
        if(suffix<0 || (size_t)suffix>=sizeof(reason)-used) {
            problem=DOLLY_TEXT(XFER4_WARNING_LIMIT);
            goto fail;
        }
    }
    const int salvage=dolly_amiga_continue_on_error() && !restore && !smart && !resize &&
        !hfs_clone && !apm_copy && !device_disk_to_apple && !whole_apple && !resume &&
        !t->hfs_projection && !t->shapeshifter_320 && !plugin_requirements &&
        !t->apple_selection.entry && input==t->copy_extent;
    if(salvage && !dolly_warning_add(&warnings,DOLLY_TEXT(DIALOG_CONTINUE_ERROR),
            DOLLY_TEXT(DIALOG_SALVAGE_WARNING),DOLLY_TEXT(XFER_PROCEED))) {
        problem="Cannot collect unreadable-sector warning.";
        goto fail;
    }
    write_warning=dolly_warning_add(&warnings,t->shapeshifter_320?DOLLY_TEXT(XFER_SHAPE_REQUIRED):
                                    resize?DOLLY_TEXT(XFER_CLONE_PLAN):
                                    smart?DOLLY_TEXT(XFER_SMART_PLAN):resume?DOLLY_TEXT(XFER_RESUME_PLAN):DOLLY_TEXT(XFER_OVERWRITE),
                                    reason,DOLLY_TEXT(XFER_PROCEED));
    if(!write_warning) {
        problem="Cannot collect destination overwrite warning.";
        goto fail;
    }
    if(whole_apple || t->shapeshifter_320 || t->image.apple_template || t->hfs_projection ||
       (plugin_requirements&DOLLY_PLUGIN_DELAY_WRITE_APPROVAL) ||
       (!existing_volume && (plugin_requirements&DOLLY_PLUGIN_DELAY_IF_UNCONFIRMED)))
        write_warning->delay_seconds=10u;
    write_approval=(WriteApproval){t,disk,input,known_driver};

    t->port=CreateMsgPort();
    if(t->port)t->request=CreateIORequest(t->port,sizeof(*t->request)+128u);
    t->target.bounce_bytes=batch;
    t->target.bounce=AllocMem(batch,MEMF_PUBLIC|t->io.buffer_memory);
    t->buffer=malloc(batch);
    if(resume)t->resume_scratch=malloc(batch);
    t->target.dma_mask=t->io.mask;
    t->target.dma_alignment=dolly_io_alignment(t->io.mask);
    t->target.max_transfer=batch;
    if(!t->request || !t->buffer || !t->target.bounce || (resume && !t->resume_scratch) ||
       dolly_dma_check_buffer((uintptr_t)t->target.bounce,batch,t->target.dma_mask,
                              t->target.dma_alignment)!=DOLLY_DMA_OK) {
        problem="Cannot allocate memory compatible with the destination DMA settings.";
        goto fail;
    }
    t->minimum_opens=1u+(!restore && !strcasecmp(t->reader.device.driver,t->device.driver));
    t->expected_opens=t->minimum_opens;
    /* A large review may exceed the built-in list once safety checks
     * have been added. In that case keep every write warning, not the
     * already resolved image-part rows. */
    if(parts_review.count>DOLLY_WARNING_MAX-warnings.count)
        dolly_warnings_clear(&parts_review);
    if(!dolly_warnings_prepend_kept(&warnings,&parts_review) ||
       !dolly_warnings_prepend_kept(&warnings,&choice_review)) {
        problem="Cannot collect all transfer warnings.";
        goto fail;
    }
    if(resume) {
        warnings.action_all=DOLLY_TEXT(RESUME);
        warnings.action_all_summary=write_warning;
        /* Keep the pre-existing wait for every destructive warning. The
         * countdown now runs in this one review, no matter which row is open. */
        for(unsigned i=0;i<warnings.count;++i)
            if(!warnings.items[i]->confirmed)warnings.action_all_delay+=warnings.items[i]->delay_seconds;
    }
    if(dolly_warnings_review(parent,&warnings)<=0) {
        if(t->failure) {
            problem=t->failure;
            goto fail;
        }
        goto cancel;
    }
    dolly_warnings_clear(&warnings);
    if(!prepare_approved_write(&write_approval)) {
        problem=t->failure;
        goto fail;
    }

    /* Recheck the geometry after preparing the approved destination.
     * Preparation closed the temporary reader. */
    if(!dolly_amiga_device_query(t->device.driver,t->device.unit,live_name,sizeof(live_name),
                                 size,sizeof(size),&live,1,NULL,0) ||
       !dolly_media_supports_512(&live) || strcmp(live_name,t->device_name) ||
       live.block_count!=t->geometry.block_count || live.block_bytes!=t->geometry.block_bytes ||
       live.cylinders!=t->geometry.cylinders || live.heads!=t->geometry.heads ||
       live.sectors_per_track!=t->geometry.sectors_per_track) {
        problem="Media geometry or partition selection changed. Query and select it again.";
        goto fail;
    }
    if(whole_copy || whole_restore || device_disk_to_apple) {
        describe_partition_table(disk,live_table);
        if(strcmp(table,live_table)) {
            problem="Destination partition table changed during confirmation. Start again.";
            goto fail;
        }
    }
    if(!smart && !resize && !whole_copy && !whole_restore && !device_disk_to_apple &&
       (!rdb_or_empty(disk,destination,"Destination",reason,sizeof(reason)) ||
       (!restore && !apm_copy && !rdb_or_empty(&t->reader,source,"Source",reason,sizeof(reason))))) {
        problem=reason;
        goto fail;
    }
    if(!target_idle(t)) {
        problem="A mounted filesystem or unexpected device access was detected.";
        goto fail;
    }
    if(dolly_block_open_backend(t->target.capacity,read_target,keep_reader,t,
                                &locked_reader)!=DOLLY_BLOCK_OK) {
        problem="Cannot allocate the destination assessment reader.";
        goto fail;
    }
    /* A DOLY validation pass reads the entire input later. Avoid
     * indexing a large final part here just to read its tail. */
    if(!extent_anchors(input,0,t->image.is_dly?t->target.sector_bytes:dolly_block_size(input),
                       t->target.sector_bytes,t->buffer,&first,&last) ||
       first!=t->source_first_crc || last!=t->source_last_crc ||
       !extent_anchors(locked_reader,t->target.start,t->target.length,t->target.sector_bytes,
                       t->buffer,&first,&last) ||
       first!=t->target_first_crc || last!=t->target_last_crc) {
        problem="Source or destination changed during confirmation.";
        goto fail;
    }
    if(resume) {
        if(!resume_anchors_match(resume,t->source_first_crc,t->source_last_crc,
                                 t->target_first_crc,t->target_last_crc)) {
            problem="A checkpoint source or original destination anchor no longer matches.";
            goto fail;
        }
        t->target_first_crc=resume->target.first_crc;
    }
    if(t->shapeshifter_320 && !apple_rdb_target_safe(disk)) {
        problem="The ShapeShifter 3.20+ destination changed after confirmation.";
        goto fail;
    }
    if(t->apple_selection.entry) {
        if(!dolly_apple_volume_still_selected(t->apm_original,&t->apple_selection)) {
            problem="The selected Apple partition changed during confirmation.";
            goto fail;
        }
        if(!apple_rdb_target_safe(disk)) {
            problem="The ShapeShifter destination partition no longer has a safe, disjoint range.";
            goto fail;
        }
    }
    if(apple_format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(apple_format)) {
        DollyAppleMedia checked;
        int checked_extended=0;
        problem=check_shapeshifter_write(t,input,&checked,0,0,&checked_extended);
        if(problem)goto fail;
        if(checked!=apple_format || checked_extended!=has_extended) {
            problem="The Macintosh layout changed during confirmation.";
            goto fail;
        }
        if(!resume) {
            DollyMacSystem again;
            problem=check_mac_system(t,t->hfs_projection==DOLLY_HFS_PROJECTION_CONVERT?
                                     t->image.blocks:input,&again);
            if(problem)goto fail;
            if(!t->hfs.view)dolly_amiga_hfs_close(&t->hfs);
            if((dolly_mac_system_newer_than_81(again) || dolly_mac_system_newer_than_81(mac_system) ||
                mac_system.status==DOLLY_MAC_SYSTEM_VERSION_FOUND) &&
               (again.status!=mac_system.status || again.major!=mac_system.major ||
                again.minor!=mac_system.minor || again.patch!=mac_system.patch)) {
                problem="The Macintosh system version changed during confirmation.";
                goto fail;
            }
        }
        if(!smart_rdb_unchanged(disk)) {
            problem="The ShapeShifter destination RDB partition changed during confirmation.";
            goto fail;
        }
    }
    if(hfs_clone && (t->target_first_crc!=apple_first || t->target_last_crc!=apple_last ||
                    !apple_rdb_target_safe(disk) || !apple_rdb_target_safe(&t->reader) ||
                    !smart_rdb_unchanged(disk) || !smart_rdb_unchanged(&t->reader) ||
                    !dolly_amiga_read_guard_check(t->reader.mount_guard))) {
        problem="The reviewed HFS source or destination changed. No sectors were written.";
        goto fail;
    }
    if(whole_apple) {
        DollyAppleWholeDisk checked_source,checked_target;
        if(dolly_apple_whole_disk(input,&checked_source)!=DOLLY_APPLE_APM ||
           !apple_same_map(apple_whole_source,checked_source) ||
           dolly_apple_whole_disk(locked_reader,&checked_target)!=apple_whole_target_type ||
           !apple_same_map(apple_whole_target,checked_target) ||
           (device_disk_to_apple && !smart_rdb_unchanged(&t->reader))) {
            problem="The reviewed Apple layout or source partition changed. No sectors were written.";
            goto fail;
        }
    } else if(restore) {
        if(t->hfs_projection &&
           (t->target_first_crc!=apple_first || t->target_last_crc!=apple_last)) {
            problem="Destination changed during HFS confirmation.";
            goto fail;
        }
        DollyRestoreAssessment checked=assess_image(t,locked_reader,destination);
        if(checked.decision!=approval.decision || checked.size!=approval.size ||
           strcmp(checked.reason,approval.reason)) {
            problem="Image or destination assessment changed during confirmation.";
            goto fail;
        }
    }
    if(resize && (!smart_rdb_unchanged(disk) || !smart_rdb_unchanged(&t->reader))) {
        problem="The selected RDB partitions changed during confirmation.";
        goto fail;
    }
    if(resize) {
        DollyPluginRequest request=plugin_resize_request(t,disk,input,(uint32_t)smart_block,
                                                         DOLLY_PLUGIN_STAGE);
        const int pfs_relocation=request.dos_type==UINT32_C(0x50465303) &&
            (plugin_requirements&DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK);
        if(pfs_relocation && smart_progress)smart_progress(0u);
        if(show_status)show_status(pfs_relocation?DOLLY_TEXT(XFER_PFS_RESIZE_RECHECK):
                                   "Preparing resized filesystem metadata...");
        if(pfs_relocation)request.progress=smart_progress;
        DollyPluginResult result;
        if(t->sfs_working && !sfs_working_file_disjoint(t,t->sfs_working_parent)) {
            problem="The SFS working image volume changed during confirmation.";
            goto fail;
        }
        request.working_source=t->sfs_working;
        problem=dolly_amiga_plugin_call(&t->fs_plugin,&request,&result);
        if(!problem)t->resized_extent=result.view;
        if(problem)goto fail;
        if(!t->resized_extent || dolly_block_size(t->resized_extent)!=t->target.length) {
            problem="The resized filesystem view has an incorrect length.";
            goto fail;
        }
        input=t->resized_extent;
    } else if(smart) {
        SmartRecheck check={t,0};
        SmartCopyPlan checked;
        const int staged_plugin=t->fs_plugin.plan!=NULL;
        if(!smart_rdb_unchanged(disk) || !smart_rdb_unchanged(&t->reader) ||
           read_smart_copy_plan(&t->reader,disk,input,(uint32_t)smart_block,
                               &checked,NULL,match_smart_range,&check,&t->fs_plugin,
                               staged_plugin?&t->resized_extent:NULL) ||
           check.index!=t->smart_range_count || checked.used!=smart_report.used ||
           checked.blocks!=smart_report.blocks || checked.block_bytes!=smart_report.block_bytes ||
           checked.metadata_fingerprint!=smart_report.metadata_fingerprint) {
            problem="The source bitmap or partition geometry changed during confirmation. No sectors were written.";
            goto fail;
        }
        if(!staged_plugin)dolly_amiga_plugin_close(&t->fs_plugin);
        if(t->resized_extent) {
            if(dolly_block_size(t->resized_extent)!=t->target.length) {
                problem="The staged Smart Copy view has an incorrect length.";
                goto fail;
            }
            input=t->resized_extent;
        }
    }
    dolly_block_close(locked_reader);
    locked_reader=NULL;
    if(!target_idle(t)) {
        problem="Destination became busy during preflight.";
        goto fail;
    }
    t->request->io_Command=CMD_UPDATE;
    t->request->io_Flags=0;
    t->request->io_Error=0;
    t->request->io_Offset=0;
    t->request->io_Actual=0;
    t->request->io_Data=NULL;
    t->request->io_Length=0;
    if(DoIO((struct IORequest *)t->request) || t->request->io_Error) {
        problem="Destination driver refused CMD_UPDATE. No sectors were written.";
        goto fail;
    }
    if((restore || apm_copy || whole_apple)?dolly_restore_transfer_init_prefix(&t->job,input,t->target.length,
                   t->target.sector_bytes,batch,t,write_extent,verify):
               dolly_restore_transfer_init(&t->job,input,t->target.length,
                   t->target.sector_bytes,batch,t,write_extent,verify)) {
        if(smart &&
           (!dolly_restore_transfer_set_ranges(&t->job,t->smart_ranges,t->smart_range_count,
                                              t->target.sector_bytes) ||
            t->job.bytes!=smart_report.used*smart_report.block_bytes)) {
            problem="Cannot initialize the verified Smart Copy ranges.";
            goto fail;
        }
        t->allocation_family=smart_family;
        if(resize && t->fs_plugin.segment) {
            /* Volume naming and mounting still use the native handlers. */
            const uint32_t type=t->target_partition_dos_type;
            if(type==UINT32_C(0x50465303) || type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))
                t->allocation_family=dolly_allocation_family(type);
        }
        if(t->image.is_dly || t->hfs_projection || t->apple_selection.entry || whole_apple ||
           (plugin_requirements&DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK))
            t->job.source_check_bytes=dolly_block_size(input);
        if(resume) {
            if(t->job.bytes!=resume->bytes ||
               !dolly_restore_transfer_set_resume(&t->job,resume->committed,resume->uncertain,
                   t->target.sector_bytes,read_resume_target,t->resume_scratch,batch)) {
                problem="Cannot initialize the checkpoint validation and replay.";
                goto fail;
            }
            t->may_have_written=resume->committed || resume->uncertain;
        }
        t->reader.salvage_enabled=salvage;
        free(disk);
        return 1;
    }
    problem="Cannot initialize the aligned transfer.";
fail:
    if(problem && problem!=reason) {
        snprintf(reason,sizeof(reason),"%s",problem);
        problem=reason;
    }
cancel:
    dolly_warnings_clear(&choice_review);
    dolly_warnings_clear(&parts_review);
    free(hfs_losses);
    if(!preview_only && !problem && !t->failure && show_status)
        show_status(DOLLY_TEXT(XFER_CANCEL_TRANSFER));
    if(!resize_preview_ready)dolly_warnings_clear(&warnings);
    dolly_block_close(locked_reader);
    if(!t->failure)t->failure=problem?DOLLY_TEXT(XFER_TRANSFER_BLOCKED):DOLLY_TEXT(XFER_TRANSFER_CANCELLED);
    if(disk) {
        dolly_surface_close(disk);
        free(disk);
    }
    dolly_amiga_transfer_close(t);
    if(problem) {
        if(resume)dolly_warnings_blocked(parent,DOLLY_TEXT(MAIN_RESUME_BLOCKED),problem);
        else dolly_amiga_easy_request(parent,restore?"Dolly - Restore blocked":"Dolly - Copy blocked",
                                      problem,"OK",NULL,NULL);
    }
    if(preview_only) {
        if(resize_preview_ready) {
            (void)dolly_warnings_review(parent,&warnings);
            dolly_warnings_clear(&warnings);
        } else {
            preview_transfer(parent,source,destination,smart,pfs2_preview,smart_progress);
        }
        t->failure=smart?"Smart Copy preview only for this layout.":"Resize analysis only for this layout.";
    }
    return 0;
}

int dolly_amiga_transfer_open(DollyAmigaTransfer *t,struct Window *parent,
                     const DollyEndpoint *source,const DollyEndpoint *destination,int restore,unsigned copy_mode,
                     DollyPluginProgress smart_progress,void (*show_status)(const char *)) {
    return open_transfer(t,parent,source,destination,restore,copy_mode,smart_progress,show_status,NULL);
}

int dolly_amiga_transfer_resume(DollyAmigaTransfer *t,struct Window *parent,
                     const DollyDlrpTransferResume *resume,void (*show_status)(const char *)) {
    return open_transfer(t,parent,&resume->source.endpoint,&resume->target.endpoint,
                         resume->restoring,0,NULL,show_status,resume);
}

/* HFS' bitmap reader works in bytes. Keep all device I/O sector aligned
 * and constrain this view to the already confirmed partition. */
static DollyBlockReadResult read_hfs_target(void *context,uint64_t offset,void *data,size_t bytes) {
    DollyAmigaTransfer *t=context;
    unsigned char *out=data,sector[512];
    const uint64_t start=t->target.start;
    size_t done=0;
    if(offset>t->target.length || bytes>t->target.length-offset)
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    while(done<bytes) {
        const size_t within=(size_t)((offset+done)%512u),left=bytes-done;
        if(!within && left>=512u) {
            const size_t batch=left-left%512u;
            DollyBlockReadResult r=read_target(t,start+offset+done,out+done,batch);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done+r.bytes_read};
            done+=batch;
        } else {
            const size_t n=left<512u-within?left:512u-within;
            DollyBlockReadResult r=read_target(t,start+offset+done-within,sector,512u);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done};
            memcpy(out+done,sector+within,n);
            done+=n;
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}

/* A filesystem audit can stream the full target. Keep the same guarded
 * endpoint through every final read instead of only checking at audit start. */
static DollyBlockReadResult read_guarded_resize_target(void *context,uint64_t offset,
                                                      void *buffer,size_t bytes) {
    DollyAmigaTransfer *t=context;
    if(!target_idle(t))return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    DollyBlockReadResult r=read_target(context,offset,buffer,bytes);
    if(!target_idle(t))return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return r;
}

void dolly_amiga_transfer_step(DollyAmigaTransfer *t) {
    DollyRestoreTransferState state=dolly_restore_transfer_step(&t->job,t->buffer,t->target.bounce_bytes);
    if(t->reader.salvage_enabled)t->reader.processed=t->job.processed/t->target.sector_bytes;
    if(state==DOLLY_RESTORE_FINISHED && t->sfs_export) {
        t->failure=dolly_amiga_raw_output_close(&t->sfs_export,1);
        if(t->failure)t->job.state=DOLLY_RESTORE_WRITE_FAILED;
        return;
    }
    if(state==DOLLY_RESTORE_FINISHED && t->hfs_projection && !t->failure) {
        DollyBlockSource *target=NULL;
        DollyHfsPluginResult result;
        if(!target_idle(t) ||
           dolly_block_open_backend(t->target.length,read_hfs_target,keep_reader,t,&target)!=DOLLY_BLOCK_OK ||
           dolly_amiga_hfs_call(&t->hfs,DOLLY_HFS_OP_AUDIT,target,0,t->target.length,0,&result) ||
           result.audit_status!=DOLLY_HFS_AUDIT_OK || !result.detail.audit.ownership_scanned) {
            t->failure=DOLLY_TEXT(XFER_HFS_FINAL_AUDIT_FAILED);
            t->job.state=DOLLY_RESTORE_WRITE_FAILED;
        }
        dolly_block_close(target);
        return;
    }
    if(state==DOLLY_RESTORE_FINISHED && (t->resizing || t->fs_plugin.plan) && !t->failure) {
        DollyBlockSource *target=NULL;
        const char *error=NULL;
        const int readable=target_idle(t) &&
            dolly_block_open_backend(t->target.capacity,
                t->resizing && t->job.source_check_bytes?read_guarded_resize_target:read_target,
                keep_reader,t,&target)==DOLLY_BLOCK_OK;
        if(t->fs_plugin.segment) {
            const DollyPluginRequest request={.phase=DOLLY_PLUGIN_VERIFY,
                .source=target,.start=t->target.start,.length=t->target.length,
                .target_length=t->target.length,.source_disk_start=start_of(&t->reader),
                .target_disk_start=t->target.start,.source_sector_bytes=t->reader.sector_bytes,
                .target_sector_bytes=t->target.sector_bytes,
                .source_rdb=plugin_rdb_geometry(&t->reader),.target_rdb=t->target_rdb,
                .block_bytes=t->reader.rdb_size_block*t->reader.rdb_sectors_per_block,
                .reserved=t->reader.rdb_reserved_blocks,.dos_type=t->target_partition_dos_type};
            if(!readable || dolly_amiga_plugin_call(&t->fs_plugin,&request,NULL))
                error="Cannot verify plugin filesystem metadata on the destination.";
        } else if(t->resizing) {
            error="No filesystem verifier is available for this resize.";
        }
        dolly_block_close(target);
        if(error) {
            t->failure=error;
            t->job.state=DOLLY_RESTORE_WRITE_FAILED;
        }
    }
    if(state==DOLLY_RESTORE_READ_FAILED && !t->failure) {
        if(t->job.resume_target_failed)
            t->failure=DOLLY_TEXT(DIAG_RESUME_TARGET);
        else if(t->job.resume_read && t->job.source_checked<t->job.source_check_bytes)
            t->failure=DOLLY_TEXT(DIAG_RESUME_SOURCE);
        else if(t->job.source_checked<t->job.source_check_bytes && t->whole_apple)
            t->failure=DOLLY_TEXT(DIAG_APPLE_CHECK);
        else if(t->job.source_checked<t->job.source_check_bytes && t->hfs_projection)
            t->failure=DOLLY_TEXT(DIAG_HFS_CHECK);
        else if(t->job.source_checked<t->job.source_check_bytes && !t->image.is_dly) {
            snprintf(t->validation_failure,sizeof(t->validation_failure),
                     DOLLY_FORMAT(DIALOG_NO_SECTORS,"%s\n\nNo sectors were written."),
                     dolly_amiga_block_diagnostic(t->job.read_status));
            t->failure=t->validation_failure;
        }
        else if(t->job.source_checked<t->job.source_check_bytes) {
            uint32_t parts,part=dolly_amiga_restore_failed_part(&t->image,&parts);
            if(part) {
                snprintf(t->validation_failure,sizeof(t->validation_failure),
                         DOLLY_FORMAT(DIAG_DOLY_PART,"IFF DOLY part %lu/%lu failed validation. No sectors were written."),
                         (unsigned long)part,(unsigned long)parts);
                t->failure=t->validation_failure;
            } else t->failure=DOLLY_TEXT(DIAG_DOLY_CHECK);
        } else t->failure=dolly_amiga_block_diagnostic(t->job.read_status);
    }
    else if(state==DOLLY_RESTORE_WRITE_FAILED && !t->failure) {
        switch(t->job.write_status) {
        case DOLLY_WRITE_REJECTED:t->failure=DOLLY_TEXT(XFER_WRITE_REJECTED);break;
        case DOLLY_WRITE_FLUSH_FAILED:t->failure=DOLLY_TEXT(XFER_WRITE_FLUSH_FAILED);break;
        case DOLLY_WRITE_VERIFY_FAILED:t->failure=DOLLY_TEXT(XFER_WRITE_VERIFY_FAILED);break;
        case DOLLY_WRITE_MISMATCH:t->failure=DOLLY_TEXT(XFER_WRITE_MISMATCH);break;
        default:t->failure=DOLLY_TEXT(XFER_WRITE_FAILED);break;
        }
    }
}

typedef struct CloneName {
    uint64_t offset;
    size_t bytes;
    uint32_t fingerprint;
    char before[32],after[32];
} CloneName;

static uint32_t clone_fingerprint(const void *data,size_t bytes) {
    DollyChecksum checksum;
    dolly_checksum_init(&checksum);
    dolly_checksum_update(&checksum,data,bytes);
    return dolly_checksum_final(&checksum);
}

static uint32_t clone_long(const unsigned char *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static int read_clone_name(DollyAmigaTransfer *t,CloneName *entry,DollyCloneNameKind kind,
                            uint64_t offset,size_t bytes,uint64_t limit) {
    if(offset<t->target.start || offset-t->target.start>limit ||
       bytes>limit-(offset-t->target.start) ||
       read_target(t,offset,t->buffer,bytes).status!=DOLLY_BLOCK_OK ||
       !dolly_clone_read_name(kind,t->buffer,bytes,entry->before))return 0;
    entry->offset=offset;
    entry->bytes=bytes;
    entry->fingerprint=clone_fingerprint(t->buffer,bytes);
    return 1;
}

static int find_clone_volume(DollyAmigaTransfer *t,const DollyNativePartition *part,
                             CloneName *entry,uint64_t limit) {
    uint64_t block=(uint64_t)part->fs_block_bytes*part->sectors_per_block;
    uint64_t blocks,root;
    if(part->start_bytes<t->target.start || part->start_bytes-t->target.start>limit ||
       part->length_bytes>limit-(part->start_bytes-t->target.start) ||
       (part->dos_type&UINT32_C(0xfffffff8))!=UINT32_C(0x444f5300) ||
       block<t->target.sector_bytes || block>t->target.bounce_bytes ||
       (block&(block-1u)) || part->length_bytes%block)return 0;
    blocks=part->length_bytes/block;
    if(part->reserved_blocks<2 || part->reserved_blocks>=blocks ||
       read_target(t,part->start_bytes,t->buffer,t->target.sector_bytes).status!=DOLLY_BLOCK_OK ||
       clone_long(t->buffer)!=part->dos_type)return 0;
    root=clone_long((const unsigned char *)t->buffer+8);
    if(root<part->reserved_blocks || root>=blocks)
        root=(blocks+part->reserved_blocks-1u)/2u;
    return read_clone_name(t,entry,DOLLY_CLONE_VOLUME_NAME,part->start_bytes+root*block,
                           (size_t)block,limit);
}

static int read_allocated_clone_volume(DollyAmigaTransfer *t,uint32_t width,CloneName *entry) {
    DollyBlockSource *source=NULL;
    uint64_t offset=t->target.start+1024u;
    const char *error;
    if(width>t->target.bounce_bytes ||
       dolly_block_open_backend(t->target.capacity,read_target,keep_reader,t,&source)!=DOLLY_BLOCK_OK)
        return 0;
    if(t->allocation_family==DOLLY_ALLOCATION_SFS) {
        DollySfsVolume volume;
        error=dolly_sfs_volume_info(source,t->target.start,t->target.length,
                                    t->target_partition_dos_type,width,&volume);
        offset=t->target.start+(uint64_t)volume.object_block*width;
        strcpy(entry->before,volume.label);
    } else error=dolly_pfs3_mount_info(source,t->target.start,t->target.length,entry->before);
    dolly_block_close(source);
    if(error)return 0;
    if(read_target(t,offset,t->buffer,(size_t)width).status!=DOLLY_BLOCK_OK)return 0;
    entry->offset=offset;
    entry->bytes=(size_t)width;
    entry->fingerprint=clone_fingerprint(t->buffer,entry->bytes);
    return 1;
}

static int find_copy_volume(DollyAmigaTransfer *t,const DollyNativePartition *part,
                            CloneName *entry,uint64_t limit) {
    if(t->allocation_family==DOLLY_ALLOCATION_UNKNOWN)return find_clone_volume(t,part,entry,limit);
    const uint64_t width=(uint64_t)part->fs_block_bytes*part->sectors_per_block;
    if(part->outside_media || part->start_bytes!=t->target.start ||
       part->length_bytes!=t->target.length)return 0;
    if(t->allocation_family==DOLLY_ALLOCATION_SFS) {
        if(part->dos_type!=t->target_partition_dos_type ||
           !dolly_sfs_supported_block_size(part->dos_type,width))return 0;
    } else if(part->dos_type!=UINT32_C(0x50465303) || width!=512u || part->reserved_blocks!=2u)
        return 0;
    return read_allocated_clone_volume(t,(uint32_t)width,entry);
}

/* Return -1 if DOS could not be checked. Reserve assigns as well since
 * DOS paths use a shared namespace. */
static int clone_name_in_use(const char *name,ULONG kinds) {
    struct DosList *dos=LockDosList(kinds|LDF_READ);
    int used;
    if(!dos)return -1;
    used=FindDosEntry(dos,(STRPTR)name,kinds)!=NULL;
    UnLockDosList(kinds|LDF_READ);
    return used;
}

typedef struct CloneRdbNames {
    unsigned count;
    char names[DOLLY_PHYS_MAX*DOLLY_PART_MAX][32];
} CloneRdbNames;

static int rdb_name_in_use(const CloneRdbNames *rdb,const char *name) {
    unsigned i;
    if(!rdb)return 0;
    for(i=0;i<rdb->count;++i)
        if(!strcasecmp(rdb->names[i],name))return 1;
    return 0;
}

static void collect_other_rdb_names(const DollyAmigaTransfer *t,CloneRdbNames *rdb) {
    DollyPhysicalCatalog catalog;
    DollyNativePartitionMap *map=malloc(sizeof(*map));
    unsigned i,j;
    if(!map)return;
    dolly_physical_catalog_snapshot(&catalog);
    for(i=0;i<catalog.count;++i) {
        const DollyPhysicalEntry *device=&catalog.entries[i];
        DollyMediaGeometry geometry={0};
        char description[112],size[40];
        if(!device->unit_registered ||
           (device->unit==t->device.unit && !strcasecmp(device->driver,t->device.driver)))
            continue;
        if(!dolly_amiga_device_query(device->driver,device->unit,description,sizeof(description),
                                     size,sizeof(size),&geometry,1,NULL,0) ||
           !geometry.capacity_valid ||
           !dolly_amiga_partition_scan(device->driver,device->unit,&geometry,map) ||
           map->format!=DOLLY_NATIVE_PARTITION_RDB)continue;
        for(j=0;j<map->count;++j)
            if(!rdb_name_in_use(rdb,map->parts[j].label))
                snprintf(rdb->names[rdb->count++],32,"%.31s",map->parts[j].label);
    }
    free(map);
}

static int suggest_clone_name(CloneName *entries,unsigned count,unsigned index,
                              DollyCloneNameKind kind,const CloneRdbNames *rdb) {
    CloneName *entry=&entries[index];
    unsigned attempt;
    for(attempt=0;attempt<=999u;++attempt) {
        char suffix[6];
        unsigned j;
        int used;
        snprintf(suffix,sizeof(suffix),"_%u",attempt);
        if(kind==DOLLY_CLONE_PART_NAME)
            snprintf(entry->after,sizeof(entry->after),"%.*s%s",
                     (int)(31u-strlen(suffix)),entry->before,suffix);
        else if(!attempt)
            snprintf(entry->after,sizeof(entry->after),"Copy_of_%.22s",entry->before);
        else
            snprintf(entry->after,sizeof(entry->after),"Copy_of_%.*s%s",
                     (int)(22u-strlen(suffix)),entry->before,suffix);
        used=clone_name_in_use(entry->after,LDF_DEVICES|LDF_VOLUMES|LDF_ASSIGNS);
        if(used<0)break;
        used=used || rdb_name_in_use(rdb,entry->after);
        for(j=0;!used && j<count;++j)
            used=!strcasecmp(entry->after,entries[j].before) ||
                 (j!=index && !strcasecmp(entry->after,entries[j].after));
        if(!used)return 1;
    }
    entry->after[0]=0;
    return 0;
}

static int collect_clone_name_group(DollyAmigaTransfer *t,CloneName *entries,unsigned count,
                                     DollyCloneNameKind kind,const CloneRdbNames *rdb,
                                     DollyWarnings *warnings,DollyWarning **decision) {
    const char *title=kind==DOLLY_CLONE_PART_NAME?"Duplicate RDB device names":"Duplicate volume labels";
    char *message=malloc(1600);
    unsigned i,changes=0;
    size_t used;
    int ok=1;
    if(!message)return 0;
    snprintf(message,1600,"%s\n"
             "Click **Rename** to apply the proposed names and avoid conflicts, or **Keep** to preserve the original names. "
             "Cancel skips all proposed name changes.\n",
             kind==DOLLY_CLONE_PART_NAME?
             "Duplicate RDB device names can make AmigaDOS use a different partition than intended.":
             "Duplicate volume labels make volume paths ambiguous and can prevent both copies from mounting.");
    used=strlen(message);
    for(i=0;i<count;++i) {
        CloneName *entry=&entries[i];
        if(!entry->bytes ||
           (t->restoring && clone_name_in_use(entry->before,kind==DOLLY_CLONE_PART_NAME?LDF_DEVICES:LDF_VOLUMES)!=1 &&
            !rdb_name_in_use(rdb,entry->before)))continue;
        if(!suggest_clone_name(entries,count,i,kind,rdb))continue;
        snprintf(message+used,1600-used,"%s -> %s\n",entry->before,entry->after);
        used=strlen(message);
        ++changes;
    }
    if(changes && !target_idle(t)) {
        snprintf(message+used,1600-used,
                 "The destination is still mounted or busy. Dolly cannot safely apply these names.");
        ok=dolly_warning_add(warnings,title,message,"OK")!=NULL;
    } else if(changes) {
        *decision=dolly_warning_add(warnings,title,message,"Rename");
        ok=*decision!=NULL;
        if(ok)(*decision)->can_keep=1;
    }
    free(message);
    return ok;
}

static int update_clone_name(DollyAmigaTransfer *t,DollyCloneNameKind kind,const CloneName *entry) {
    if(kind==DOLLY_CLONE_VOLUME_NAME) {
        if(t->allocation_family==DOLLY_ALLOCATION_SFS)
            return dolly_sfs_rename_volume(t->buffer,t->target_partition_dos_type,(uint32_t)entry->bytes,
                        (uint32_t)((entry->offset-t->target.start)/entry->bytes),entry->before,entry->after);
        if(t->allocation_family==DOLLY_ALLOCATION_PFS)
            return dolly_pfs3_rename_volume(t->buffer,entry->bytes,entry->before,entry->after);
    }
    return dolly_clone_rename(kind,t->buffer,entry->bytes,entry->before,entry->after);
}

static int apply_clone_name_group(DollyAmigaTransfer *t,CloneName *entries,unsigned count,
                                   DollyCloneNameKind kind,void (*show_status)(const char *)) {
    unsigned i;
    const int allocated=t->allocation_family!=DOLLY_ALLOCATION_UNKNOWN && kind==DOLLY_CLONE_VOLUME_NAME;
    if(show_status)show_status("Checking destination metadata...");
    /* Validate all proposed mutations before touching any metadata. */
    for(i=0;i<count;++i) {
        CloneName *entry=&entries[i];
        if(!entry->after[0])continue;
        if(!target_idle(t) || clone_name_in_use(entry->after,LDF_DEVICES|LDF_VOLUMES|LDF_ASSIGNS)!=0)
            goto changed;
        if(allocated) {
            CloneName live={0};
            if(!read_allocated_clone_volume(t,(uint32_t)entry->bytes,&live) || live.offset!=entry->offset ||
               live.fingerprint!=entry->fingerprint || strcmp(live.before,entry->before))goto changed;
        } else if(read_target(t,entry->offset,t->buffer,entry->bytes).status!=DOLLY_BLOCK_OK ||
                  clone_fingerprint(t->buffer,entry->bytes)!=entry->fingerprint)goto changed;
    }
    for(i=0;i<count;++i) {
        CloneName *entry=&entries[i];
        if(!entry->after[0])continue;
        if(!target_idle(t) || clone_name_in_use(entry->after,LDF_DEVICES|LDF_VOLUMES|LDF_ASSIGNS)!=0 ||
           read_target(t,entry->offset,t->buffer,entry->bytes).status!=DOLLY_BLOCK_OK ||
           clone_fingerprint(t->buffer,entry->bytes)!=entry->fingerprint)
            goto changed;
        if(!update_clone_name(t,kind,entry)) {
            dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_RENAME_INCOMPLETE),
                DOLLY_TEXT(XFER_RENAME_UNSAFE),
                "OK",NULL,NULL);
            return 0;
        }
        if(show_status)show_status(kind==DOLLY_CLONE_VOLUME_NAME?
                                   "Writing and verifying volume label...":
                                   "Writing and verifying RDB device name...");
        if(dolly_amiga_write_batch(&t->target,entry->offset-t->target.start,
                                  t->buffer,entry->bytes,1)!=DOLLY_WRITE_VERIFIED) {
            dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_RENAME_INCOMPLETE),
                DOLLY_TEXT(XFER_RENAME_WRITE_UNVERIFIED),
                "OK",NULL,NULL);
            return 0;
        }
    }
    return 1;
changed:
    dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_RENAME_INCOMPLETE),
        DOLLY_TEXT(XFER_RENAME_TARGET_CHANGED),
        "OK",NULL,NULL);
    return 0;
}

typedef struct DollyMountCandidate {
    uint64_t start,length,root_offset;
    size_t root_bytes;
    uint32_t root_crc,part_crc;
    ULONG descriptor;
    char device_name[32],volume_name[32];
} DollyMountCandidate;

static void mount_dma_failure(DollyDmaStatus reason,const char *message,void *user) {
    (void)reason;
    (void)message;
    (void)user;
}

/* Prefer an exact resident handler. For classic OFS/FFS, AmigaOS 2.04
 * and newer can select the ROM filesystem with an unpatched DOS node.
 * A resident DOS-family handler can likewise read the variant from DosEnvec. */
static int fill_mount_node(struct DeviceNode *node,ULONG type) {
    struct FileSysResource *resource=(struct FileSysResource *)OpenResource("FileSystem.resource");
    const struct FileSysEntry *entry;
    struct FileSysEntry selected={0};
    int found=0,exact=0;
    const int classic=(type&UINT32_C(0xfffffffc))==UINT32_C(0x444f5300);
    const ULONG minimum=minimum_mount_handler_version(type);
    if(resource) {
        Forbid();
        for(entry=(const struct FileSysEntry *)resource->fsr_FileSysEntries.lh_Head;
            entry->fse_Node.ln_Succ;
            entry=(const struct FileSysEntry *)entry->fse_Node.ln_Succ) {
            const int match=entry->fse_DosType==type;
            const int family=classic &&
                (entry->fse_DosType&UINT32_C(0xfffffff8))==UINT32_C(0x444f5300) &&
                (entry->fse_Version>>16)>=37u;
            if((match || family) && entry->fse_Version>=minimum && entry->fse_SegList &&
               (entry->fse_PatchFlags&128u) && !(entry->fse_PatchFlags&0x47u) &&
               (!found || match>exact || (match==exact && entry->fse_Version>selected.fse_Version))) {
                selected=*entry;
                found=1;
                exact=match;
            }
        }
        Permit();
    }
    if(!found)return classic;
    if(selected.fse_PatchFlags&16u)node->dn_StackSize=selected.fse_StackSize;
    if(selected.fse_PatchFlags&32u)node->dn_Priority=selected.fse_Priority;
    node->dn_SegList=selected.fse_SegList;
    node->dn_GlobalVec=selected.fse_PatchFlags&256u?selected.fse_GlobalVec:(BPTR)-1;
    return 1;
}

static const char *wait_for_clone_volume(DollyAmigaTransfer *t,
                                         const DollyMountCandidate *candidate,
                                         const char *path,const char *volume) {
    for(unsigned attempt=0;attempt<20u;++attempt) {
        if(!dolly_amiga_mounted_extents(&t->device,candidate->start,candidate->length,0,
                                      &t->observed_mounts))
            return "Could not inspect the mounted volume.";
        if(t->observed_mounts.count==1u &&
           !strcasecmp(path,t->observed_mounts.entries[0].device) &&
           !strcasecmp(volume,t->observed_mounts.entries[0].volume))return NULL;
        Delay(5);
    }
    return "Device is registered, but the expected volume did not appear.";
}

static int pfs3_mount_memory(const unsigned char *env,ULONG reserved_bytes) {
    ULONG buffers=clone_long(env+4u*DE_NUMBUFFERS);
    const ULONG memory=clone_long(env+4u*DE_MEMBUFTYPE)&
                       (MEMF_PUBLIC|MEMF_CHIP|MEMF_FAST|MEMF_LOCAL|MEMF_24BITDMA);
    /* Allow for the handler's default cache expansion, cache descriptors
     * and 32-sector data cache. Leave headroom for its process and I/O. */
    if(buffers==30u)buffers=150u;
    if(buffers<10u)buffers=10u;
    if(buffers>600u)buffers=600u;
    const ULONG data_cache=32u*512u;
    const ULONG cache=buffers*(reserved_bytes+64u)+data_cache;
    return AvailMem(memory|MEMF_LARGEST)>=data_cache &&
           AvailMem(memory)>=cache && AvailMem(MEMF_PUBLIC)>=cache+32768u;
}

static const char *mount_clone_partition(DollyAmigaTransfer *t,DollyBlockSource *source,
                                          const DollyMountCandidate *candidate,
                                          const DollyNativePartition *part,unsigned char *buffer) {
    const ULONG namespace=LDF_DEVICES|LDF_VOLUMES|LDF_ASSIGNS;
    ULONG packet[24]={0},words,i,pfs_reserved_bytes=0;
    struct DeviceNode *node;
    struct DeviceNode handler={0};
    char name[32],path[34],volume[34];
    const int sfs2=part->dos_type==UINT32_C(0x53465302);
    const int sfs=sfs2 || part->dos_type==UINT32_C(0x53465300);
    const int pfs=part->dos_type==UINT32_C(0x50465303);
    if(!candidate->root_bytes)return "No verified volume.";
    if(candidate->start+candidate->length>UINT64_C(0x100000000))
        return "Runtime mounting above 4 GiB is not qualified.";
    if(part->outside_media || !part->rdb_automount || part->start_bytes!=candidate->start ||
       part->length_bytes!=candidate->length || strcmp(part->label,candidate->device_name))
        return "Partition changed or automount is disabled.";
    if(dolly_block_read(source,candidate->root_offset,buffer,candidate->root_bytes).status!=DOLLY_BLOCK_OK ||
       clone_fingerprint(buffer,candidate->root_bytes)!=candidate->root_crc)
        return "Destination metadata changed.";
    if(pfs && candidate->root_bytes==512u)pfs_reserved_bytes=clone_long(buffer+64)>>16;
    if(dolly_block_read(source,(uint64_t)part->descriptor_block*512u,buffer,512).status!=DOLLY_BLOCK_OK ||
       clone_fingerprint(buffer,512)!=candidate->part_crc ||
       !dolly_clone_read_name(DOLLY_CLONE_PART_NAME,buffer,512,name) ||
       strcmp(name,candidate->device_name))
        return "Destination metadata changed.";
    words=clone_long(buffer+128);
    if(words<16u || words>19u || clone_long(buffer+192)!=part->dos_type)
        return "Unsupported DosEnvec.";
    if(sfs) {
        DollySfsVolume verified;
        if(DOSBase->dl_lib.lib_Version<39u ||
           !(SysBase->AttnFlags&(AFF_68020|AFF_68030|AFF_68040|AFF_68060)))
            return "SmartFilesystem mounting requires AmigaOS 3.0 or newer and a 68020-class CPU or newer.";
        if(dolly_sfs_volume_info(source,candidate->start,candidate->length,
                                part->dos_type,(uint32_t)candidate->root_bytes,&verified) ||
           candidate->start+(uint64_t)verified.object_block*candidate->root_bytes!=candidate->root_offset ||
           strcmp(candidate->volume_name,verified.label))
            return "SmartFilesystem volume metadata changed or is invalid.";
    }
    if(pfs) {
        char label[32];
        if(part->reserved_blocks!=2u || candidate->root_bytes!=512u ||
           candidate->root_offset!=part->start_bytes+1024u ||
           dolly_pfs3_mount_info(source,candidate->start,candidate->length,label) ||
           strcmp(candidate->volume_name,label))
            return "PFS/3 volume metadata changed or is invalid.";
    }
    snprintf(path,sizeof(path),"%s:",name);
    snprintf(volume,sizeof(volume),"%s:",candidate->volume_name);
    if(!dolly_amiga_mounted_extents(&t->device,candidate->start,candidate->length,1,&t->observed_mounts))
        return "Could not inspect the destination DOS entries.";
    if(t->observed_mounts.count) {
        if(sfs || pfs)return "A DOS entry still owns this partition.";
        const DollyMountedVolume *live=&t->observed_mounts.entries[0];
        DollyMountedVolume *held=find_mount(&t->target_mounts,live);
        if(t->observed_mounts.count!=1u || !live->handler || strcasecmp(path,live->device) ||
           !quiet_mount_matches(held,live) || live->dos_type!=part->dos_type ||
           live->start!=candidate->start || live->length!=candidate->length)
            return "A DOS entry still owns this range.";
        if(clone_name_in_use(name,LDF_VOLUMES|LDF_ASSIGNS)!=0 ||
           clone_name_in_use(candidate->volume_name,
                             strcasecmp(name,candidate->volume_name)?namespace:LDF_VOLUMES|LDF_ASSIGNS)!=0)
            return "Device name or volume label is still in use.";
        if(!dolly_amiga_inhibit_mount(held,0))return "The inhibited handler refused to resume.";
        held->suspended=0;
        return wait_for_clone_volume(t,candidate,path,volume);
    }
    if(clone_name_in_use(name,namespace)!=0 || clone_name_in_use(candidate->volume_name,namespace)!=0)
        return "Device name or volume label is still in use.";
    if(!fill_mount_node(&handler,part->dos_type))
        return sfs2?"No resident SFS/2 handler at version 1.279 or newer.":
                   sfs?"No resident SFS/0 handler at version 1.279 or newer.":
                   pfs?"No resident PFS/3 handler at version 19.2 or newer.":
                   "No compatible resident filesystem handler.";
    if(pfs && !pfs3_mount_memory(buffer+128,pfs_reserved_bytes))
        return "Insufficient free memory for the PFS/3 handler. Restart to mount the destination.";
    packet[0]=(ULONG)name;
    packet[1]=(ULONG)t->device.driver;
    packet[2]=t->device.unit;
    for(i=0;i<=words;++i)packet[4+i]=clone_long(buffer+128+4u*i);
    node=MakeDosNode(packet);
    if(!node)return "MakeDosNode failed.";
    if(handler.dn_SegList) {
        node->dn_SegList=handler.dn_SegList;
        node->dn_GlobalVec=handler.dn_GlobalVec;
        if(handler.dn_StackSize)node->dn_StackSize=handler.dn_StackSize;
        if(handler.dn_Priority)node->dn_Priority=handler.dn_Priority;
    }
    if(!AddDosNode(0,ADNF_STARTPROC,node))
        return "AmigaDOS rejected the device entry.";
    /* ADNF_STARTPROC starts the handler. Observe the published volume
     * without a synchronous Lock on a potentially unresponsive handler. */
    return wait_for_clone_volume(t,candidate,path,volume);
}

static void mount_clone_destinations(DollyAmigaTransfer *t,DollyNativePartitionMap *map,
                                     const DollyMountCandidate *candidates,unsigned count) {
    DollyBlockSource *source=NULL;
    DollyMediaGeometry live={0};
    char name[112],size[40];
    char *details=NULL;
    unsigned char *buffer=NULL;
    DollyAmigaDeviceOptions opts={0};
    unsigned i;
    size_t written=0,buffer_bytes=512u;
    if(!count) {
        t->mount_skipped=1;
        dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_DEST_VOLUMES),
            DOLLY_TEXT(XFER_NO_MOUNTABLE_VOLUME),"OK",NULL,NULL);
        return;
    }
    /* Revalidation reads metadata only. Leave the transfer buffers' RAM
     * available to the filesystem handler, especially on Chip-only systems. */
    for(i=0;i<count;++i)
        if(candidates[i].root_bytes>buffer_bytes)buffer_bytes=candidates[i].root_bytes;
    buffer=malloc(buffer_bytes);
    details=malloc(2048);
    opts.retry_limit=dolly_amiga_retry_limit();
    opts.device_name=t->device.driver;
    opts.unit=t->device.unit;
    opts.capacity_bytes=t->target.capacity;
    opts.physical_block_bytes=t->target.sector_bytes;
    opts.max_transfer_bytes=t->target.sector_bytes;
    opts.dma_address_mask=t->io.mask;
    opts.dma_alignment=t->target.dma_alignment;
    opts.dma_profile_verified=1;
    opts.require_24bit_dma=(t->io.buffer_memory&DOLLY_IO_MEM_24BIT)!=0;
    opts.buffer_memory=t->io.buffer_memory;
    opts.report_dma_problem=mount_dma_failure;
    opts.bypass_legacy_scsi_limit=(uint8_t)dolly_amiga_legacy_override();
    if(!buffer || !details ||
       !dolly_amiga_device_query(t->device.driver,t->device.unit,name,sizeof(name),
                                 size,sizeof(size),&live,1,NULL,0) ||
       !live.capacity_valid || live.block_count!=t->geometry.block_count ||
       live.block_bytes!=t->geometry.block_bytes || strcmp(name,t->device_name) ||
       !dolly_amiga_partition_scan(t->device.driver,t->device.unit,&live,map) ||
       map->format!=DOLLY_NATIVE_PARTITION_RDB ||
       dolly_amiga_open_device(&opts,&source)!=DOLLY_BLOCK_OK ||
       !(ExpansionBase=(struct ExpansionBase *)OpenLibrary("expansion.library",36))) {
        t->mount_skipped=count;
        dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_DEST_VOLUMES),
            DOLLY_TEXT(XFER_MOUNT_REVALIDATION_FAILED),"OK",NULL,NULL);
        goto done;
    }
    details[0]=0;
    for(i=0;i<count;++i) {
        const DollyMountCandidate *candidate=&candidates[i];
        const char *reason="Partition could not be identified after copying.";
        unsigned j;
        for(j=0;j<map->count;++j)
            if(map->parts[j].descriptor_block==candidate->descriptor) {
                reason=mount_clone_partition(t,source,candidate,&map->parts[j],buffer);
                break;
            }
        if(reason)++t->mount_skipped;
        else ++t->mounted_count;
        snprintf(details+written,2048-written,"%.31s: %s\n",
                 candidate->device_name,reason?reason:"Mounted");
        written=strlen(details);
    }
    if(t->mount_skipped)
        dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_DEST_MOUNTING),details,"OK",NULL,NULL);
done:
    if(ExpansionBase)CloseLibrary((struct Library *)ExpansionBase);
    ExpansionBase=NULL;
    dolly_block_close(source);
    free(buffer);
    free(details);
}

void dolly_amiga_transfer_review_names(DollyAmigaTransfer *t,const DollyEndpoint *destination,
                                      const char *summary,
                                      void (*show_status)(const char *)) {
    DollyNativePartitionMap *map;
    CloneName *devices,*volumes;
    CloneRdbNames *rdb=NULL;
    DollyMountCandidate *candidates=NULL;
    unsigned mount_count=0;
    DollyWarnings warnings={.window_title="Dolly - Operation summary"};
    DollyWarning *device_decision=NULL,*volume_decision=NULL;
    uint64_t extent_bytes=t->job.ranges?t->target.length:t->job.bytes;
    unsigned i;
    int whole=destination->kind==DOLLY_ENDPOINT_UNIT,eligible=0,reviewed=0;
    if(!t->opened || t->failure || t->job.state!=DOLLY_RESTORE_FINISHED)return;
    map=malloc(sizeof(*map));
    devices=calloc(DOLLY_PART_MAX,sizeof(*devices));
    volumes=calloc(DOLLY_PART_MAX,sizeof(*volumes));
    if(!map || !devices || !volumes)goto report;
    if(!dolly_amiga_partition_scan(t->device.driver,t->device.unit,&t->geometry,map) ||
       map->format!=DOLLY_NATIVE_PARTITION_RDB) {
        goto review;
    }
    /* Smart Copy describes the bytes written; its validated bitmap covers
     * the whole logical volume at the original offsets. */
    for(i=0;i<map->count;++i) {
        const DollyNativePartition *part=&map->parts[i];
        if(whole && !map->rdb_capacity_mismatch && map->rdb_backup_blocks &&
           part->descriptor_block<map->rdb_backup_blocks)
            read_clone_name(t,&devices[i],DOLLY_CLONE_PART_NAME,
                            (uint64_t)part->descriptor_block*t->target.sector_bytes,512,extent_bytes);
        if(!part->outside_media &&
           (whole || (part->start_bytes==t->target.start && part->length_bytes==t->target.length)))
            find_copy_volume(t,part,&volumes[i],extent_bytes);
    }
    if(whole) {
        rdb=calloc(1,sizeof(*rdb));
        if(rdb)collect_other_rdb_names(t,rdb);
        if(!collect_clone_name_group(t,devices,map->count,DOLLY_CLONE_PART_NAME,rdb,
                                     &warnings,&device_decision))goto report;
    }
    if(!collect_clone_name_group(t,volumes,map->count,DOLLY_CLONE_VOLUME_NAME,NULL,
                                 &warnings,&volume_decision))goto report;
    for(i=0;i<map->count;++i)
        if(volumes[i].bytes && map->parts[i].rdb_automount)eligible=1;
review:
    {
        DollyWarning *result=dolly_warning_add(&warnings,"Transfer complete",summary,"OK");
        if(!result)goto report;
        if(eligible && target_idle(t)) {
            warnings.mount_summary=result;
            t->mount_destination=dolly_amiga_mount_destination_default();
            warnings.mount_destination=&t->mount_destination;
        }
    }
    reviewed=1;
    if(!dolly_warnings_review(t->parent,&warnings))goto done;
    if(device_decision && !device_decision->kept &&
       !apply_clone_name_group(t,devices,map->count,DOLLY_CLONE_PART_NAME,show_status))goto done;
    if(volume_decision && !volume_decision->kept &&
       !apply_clone_name_group(t,volumes,map->count,DOLLY_CLONE_VOLUME_NAME,show_status))goto done;
    if(t->mount_destination && !target_idle(t)) {
        t->mount_skipped=1;
        goto done;
    }
    if(t->mount_destination) {
        candidates=calloc(DOLLY_PART_MAX,sizeof(*candidates));
        if(!candidates)goto report;
        for(i=0;i<map->count;++i) {
            const DollyNativePartition *part=&map->parts[i];
            CloneName root={0};
            DollyMountCandidate *candidate=&candidates[mount_count];
            if(part->start_bytes<t->target.start || part->start_bytes-t->target.start>extent_bytes ||
               part->length_bytes>extent_bytes-(part->start_bytes-t->target.start))continue;
            const char *expected=volume_decision && !volume_decision->kept && volumes[i].after[0]?
                                 volumes[i].after:volumes[i].before;
            if(volumes[i].bytes && find_copy_volume(t,part,&root,extent_bytes) &&
               (t->allocation_family==DOLLY_ALLOCATION_UNKNOWN || !strcmp(expected,root.before)) &&
               read_target(t,(uint64_t)part->descriptor_block*512u,t->buffer,512).status==DOLLY_BLOCK_OK)
                candidate->part_crc=clone_fingerprint(t->buffer,512);
            else
                root.bytes=0;
            candidate->start=part->start_bytes;
            candidate->length=part->length_bytes;
            candidate->descriptor=part->descriptor_block;
            candidate->root_offset=root.offset;
            candidate->root_bytes=root.bytes;
            candidate->root_crc=root.fingerprint;
            snprintf(candidate->device_name,sizeof(candidate->device_name),"%.31s",
                     device_decision && !device_decision->kept && devices[i].after[0]?
                     devices[i].after:part->label);
            strcpy(candidate->volume_name,root.before);
            ++mount_count;
        }
        dolly_warnings_clear(&warnings);
        free(rdb);
        free(devices);
        free(volumes);
        rdb=NULL;
        devices=NULL;
        volumes=NULL;
        if(show_status)show_status("Restoring source access before mounting...");
        close_transfer_io(t);
        if(show_status)show_status("Mounting destination volumes...");
        mount_clone_destinations(t,map,candidates,mount_count);
    }
    goto done;
report:
    dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_NAME_REVIEW_UNAVAILABLE),
        DOLLY_TEXT(XFER_NAME_REVIEW_FAILED), "OK",NULL,NULL);
    if(!reviewed)dolly_amiga_easy_request(t->parent,DOLLY_TEXT(XFER_TRANSFER_COMPLETE),summary,"OK",NULL,NULL);
done:
    dolly_warnings_clear(&warnings);
    free(candidates);
    free(rdb);
    free(map);
    free(devices);
    free(volumes);
}
