#include "dolly_amiga_transfer.h"
#include "dolly_ffs_findings.h"
#include "dolly_format.h"
#include "dolly_ofs_ffs.h"
#include "dolly_allocation_probe.h"
#include "dolly_restore_check.h"
#include "dolly_checksum.h"
#include "dolly_clone_names.h"
#include "dolly_amiga_destructive.h"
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

static void describe_partition_table(const DollySurfaceScan *scan,char out[110]) {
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

static int mounts_unchanged(DollyAmigaTransfer *t,int source);
static DollyBlockReadResult read_extent(void *context,uint64_t offset,
                                       void *data,size_t bytes) {
    DollyAmigaTransfer *transfer=context;
    DollySurfaceScan *source=&transfer->reader;
    if(!mounts_unchanged(transfer,1)) {
        transfer->failure="Source filesystem changed during read.";
        return (DollyBlockReadResult){DOLLY_BLOCK_EDEVICE,0};
    }
    return dolly_surface_read(source,start_of(source)+offset,data,bytes);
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
static int mounts_unchanged(DollyAmigaTransfer *t,int source) {
    const DollyPhysicalEntry *device=source?&t->reader.device:&t->device;
    DollyMountList *recorded=source?&t->source_mounts:&t->target_mounts;
    uint64_t start=source?start_of(&t->reader):t->target.start;
    uint64_t length=source?length_of(&t->reader):t->target.length;
    unsigned i;
    if(!(source?t->check_source_mounts:t->check_target_mounts))return 1;
    if(!dolly_amiga_mounted_extents(device,start,length,!source,&t->observed_mounts))return 0;
    for(i=0;i<t->observed_mounts.count;++i) {
        DollyMountedVolume *current=&t->observed_mounts.entries[i];
        DollyMountedVolume *old=find_mount(recorded,current);
        if(quiet_mount_matches(old,current))continue;
        if(!source || !old || old->handler!=current->handler ||
           (current->volume[0] &&
            (!old->allow_present || strcmp(old->volume,current->volume))))return 0;
    }
    return 1;
}
/* A registered source without a volume can still have a live handler. */
static int prepare_empty_source(DollyAmigaTransfer *t,DollyMountedVolume *mount,
                                const DollyPhysicalEntry *device,uint64_t start,uint64_t length) {
    const DollyMountedVolume *live;
    if(mount->handler) {
        mount->suspended=dolly_amiga_inhibit_mount(mount,1);
        if(!mount->suspended)return 0;
    }
    mount->quiet_offline=1;
    if(!dolly_amiga_mounted_extents(device,start,length,1,&t->observed_mounts))return -1;
    live=find_mount(&t->observed_mounts,mount);
    if(!live || !live->handler)mount->suspended=0;
    if(live && !quiet_mount_matches(mount,live))return -1;
    if(live)mount->handler=live->handler;
    return 1;
}

static int transfer_file_uses_mount(const DollyAmigaTransfer *t,const DollyMountedVolume *mount) {
    return dolly_amiga_restore_uses_mount(&t->image,mount) ||
           (t->sfs_working_parent && dolly_amiga_lock_uses_mount(t->sfs_working_parent,mount));
}

static int collect_mount_warnings(DollyAmigaTransfer *t,DollyWarnings *warnings,int source) {
    const DollyPhysicalEntry *device=source?&t->reader.device:&t->device;
    DollyMountList *list=source?&t->source_mounts:&t->target_mounts;
    uint64_t start=source?start_of(&t->reader):t->target.start;
    uint64_t length=source?length_of(&t->reader):t->target.length;
    unsigned i;
    if(!(source?t->check_source_mounts:t->check_target_mounts))return 1;
    if(!dolly_amiga_mounted_extents(device,start,length,!source,list))return 0;
    for(i=0;i<list->count;++i) {
        DollyMountedVolume *mount=&list->entries[i];
        char message[250],title[46];
        if(find_mount(source?&t->target_mounts:&t->source_mounts,mount)) {
            t->failure="A DOS device covers both source and destination.";
            return 0;
        }
        if(!source) {
            if(transfer_file_uses_mount(t,mount)) {
                t->failure="An open image file uses a filesystem that must be taken offline.";
                return 0;
            }
            continue;
        }
        if(!mount->volume[0]) {
            int result=prepare_empty_source(t,mount,device,start,length);
            if(result<0) {
                t->failure="An empty DOS device changed during isolation.";
                return 0;
            }
            if(result>0)continue;
        }
        const DollyMountedVolume *live;
        mount->suspended=dolly_amiga_inhibit_mount(mount,1);
        if(!dolly_amiga_mounted_extents(device,start,length,0,&t->observed_mounts))
            return 0;
        live=find_mount(&t->observed_mounts,mount);
        if(live && live->handler!=mount->handler)return 0;
        if(!live || (mount->suspended && !live->volume[0]))continue;
        mount->allow_present=1;
        snprintf(title,sizeof(title),"Source %.29s",mount->device);
        snprintf(message,sizeof(message),
                 "Source: \"%s\"\nDolly could not verify Inhibit. "
                 "The source can change during copying. Proceed at your own risk.",mount->device);
        if(!dolly_warning_add(warnings,title,message,"Proceed"))return 0;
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
    return mounts_unchanged(t,0);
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
    if(!t->request->io_Device ||
       (!approval->known_driver && !dolly_amiga_device_advertises_write(t->request))) {
        t->failure="No qualified driver write or flush support.";
        return 0;
    }
    if(t->target.start+t->target.length>UINT64_C(0x100000000)) {
        const int legacy_scsi=!strcasecmp(t->device.driver,"scsi.device") &&
            t->request->io_Device->dd_Library.lib_Version<43u &&
            strncmp(t->device_name,"UAE-IDE ",8) && strcmp(t->device_name,"UAE-IDE");
        if((legacy_scsi && !dolly_amiga_legacy_override()) ||
           !dolly_amiga_device_advertises_nsd64_write(t->request)) {
            t->failure="Destination extends beyond 4 GiB and the driver has no qualified NSD READ64/WRITE64 support.";
            return 0;
        }
        t->target.nsd64=1;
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
            dolly_amiga_role_request(t->parent,"Dolly - Filesystem still dismounted",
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
        dolly_amiga_role_request(parent,"Dolly - Restore RDB",
            "The selected driver does not match the required ROM scsi.device.","OK",NULL,NULL);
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
    if(!collect_mount_warnings(t,&warnings,0)) {
        dolly_amiga_role_request(parent,"Dolly - Restore RDB",
             t->failure?t->failure:"Cannot inspect destination mounts.","OK",NULL,NULL);
        goto out;
    }
    for(i=0;i<t->target_mounts.count;++i) {
        if(dolly_amiga_lock_uses_mount(recovery_drawer,&t->target_mounts.entries[i])) {
            dolly_amiga_role_request(parent,"Dolly - Restore RDB",
                "The recovery copy must be saved on a different unit.","OK",NULL,NULL);
            goto out;
        }
    }
    ok=unmount_transfer_destination(t);
    if(!ok)dolly_amiga_role_request(parent,"Dolly - Restore RDB",
             t->failure?t->failure:"Cannot verify that the destination is offline.","OK",NULL,NULL);
out:
    dolly_warnings_clear(&warnings);
    free(t);
    return ok;
}

static int target_idle(DollyAmigaTransfer *t) {
    unsigned opens;
    if(!t->request->io_Device || !mounts_unchanged(t,0) || !mounts_unchanged(t,1))return 0;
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
    dolly_block_close(t->resized_extent);
    t->resized_extent=NULL;
    dolly_amiga_plugin_close(&t->fs_plugin);
    dolly_block_close(t->sfs_working);
    t->sfs_working=NULL;
    t->sfs_working_parent=0;
    dolly_block_close(t->copy_extent);
    dolly_amiga_restore_source_close(&t->image);
    dolly_surface_close(&t->reader);
    dolly_surface_log_clear(&t->reader.log);
    t->request=NULL;
    t->port=NULL;
    t->target.bounce=NULL;
    t->buffer=NULL;
    t->copy_extent=NULL;
    t->opened=0;
    release_inhibited_mounts(t,&t->source_mounts);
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
    DollyRestoreExtent image={t->image.blocks,0,dolly_block_size(t->image.blocks),
                             sector,DOLLY_RESTORE_UNKNOWN};
    DollyRestoreExtent disk={target,t->target.start,t->target.length,sector,
        destination->kind==DOLLY_ENDPOINT_UNIT?DOLLY_RESTORE_RDB_DISK:DOLLY_RESTORE_PARTITION};
    return dolly_restore_assess(&image,&disk);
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
    return dolly_warning_add(context,title,details,"OK")!=NULL;
}

static DollyPluginRdbGeometry plugin_rdb_geometry(const DollySurfaceScan *disk) {
    return (DollyPluginRdbGeometry){disk->rdb_heads,disk->rdb_blocks_per_track,
        disk->rdb_low_cyl,disk->rdb_high_cyl,disk->rdb_size_block,
        disk->rdb_sectors_per_block,disk->rdb_sector_origin,disk->rdb_preallocated_blocks};
}

static int pfs_rdb_geometry_matches_extent(const DollySurfaceScan *scan) {
    const uint64_t start=start_of(scan),length=length_of(scan);
    if(!scan->is_rdb_partition || scan->rdb_size_block!=512u || scan->rdb_sectors_per_block!=1u ||
       scan->rdb_sector_origin || !scan->rdb_heads || !scan->rdb_blocks_per_track ||
       scan->rdb_high_cyl<scan->rdb_low_cyl || start%512u || length%512u)return 0;
    const uint64_t cylinder=(uint64_t)scan->rdb_heads*scan->rdb_blocks_per_track;
    const uint64_t lba=start/512u,blocks=length/512u;
    return lba%cylinder==0 && blocks%cylinder==0 && lba/cylinder==scan->rdb_low_cyl &&
           blocks/cylinder==(uint64_t)scan->rdb_high_cyl-scan->rdb_low_cyl+1u;
}

static DollyPfs3ResizeInput native_pfs_resize_input(const DollySurfaceScan *source,
                                                       const DollySurfaceScan *target) {
    DollyPfs3ResizeInput input={.source=source->source,.start=start_of(source),
        .length=length_of(source),.target_length=length_of(target)};
    /* A zero-LowCyl mount can import the stored geometry. That handler
     * path needs separate qualification before writing is enabled. */
    if(source->rdb_low_cyl && pfs_rdb_geometry_matches_extent(source))
        input.from=(DollyPfs3RdbGeometry){start_of(source),source->rdb_heads,source->rdb_blocks_per_track,
            source->rdb_low_cyl,source->rdb_high_cyl};
    if(target->rdb_low_cyl && pfs_rdb_geometry_matches_extent(target))
        input.to=(DollyPfs3RdbGeometry){start_of(target),target->rdb_heads,target->rdb_blocks_per_track,
            target->rdb_low_cyl,target->rdb_high_cyl};
    return input;
}

static void preview_transfer(struct Window *parent,const DollyEndpoint *source,
                             const DollyEndpoint *destination,int smart,
                             DollyFfsProgress progress) {
    DollySurfaceScan *disk=NULL,*target=NULL;
    DollyWarnings warnings={0},results={0};
    DollyFfsReport report;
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
        (sfs2?(block_bytes==512u && disk->rdb_preallocated_blocks<=1u && target->rdb_preallocated_blocks<=1u):
              (block_bytes==512u || block_bytes==1024u));
    const int pfs3_resize_layout=matching_layout && block_bytes==512u && disk->rdb_reserved_blocks==2u;
    if(!smart && length_of(disk)!=length_of(target) && disk->rdb_dos_type==target->rdb_dos_type &&
       (family!=DOLLY_ALLOCATION_SFS || sfs_resize_layout) &&
       (disk->rdb_dos_type!=UINT32_C(0x50465303) || pfs3_resize_layout)) {
        const unsigned slot=length_of(target)>length_of(disk)?
            DOLLY_PLUGIN_GROW_SLOT:DOLLY_PLUGIN_SHRINK_SLOT;
        /* Load the optional module before inhibiting a volume that may hold it. */
        problem=dolly_amiga_plugin_select(disk->rdb_dos_type,slot,&module);
        if(problem)goto done;
    }
    /* The target is opened for read-only inspection. No target mount changes. */
    problem="Cannot prepare the source filesystem for bitmap analysis.";
    if(!dolly_amiga_guard_read(&disk->mount_guard,parent,&warnings,&disk->device,
                              start_of(disk),length_of(disk),0))goto done;
    if(!dolly_warnings_review(parent,&warnings)) {
        problem=NULL;
        goto done;
    }
    problem="The source filesystem could not be isolated for bitmap analysis.";
    if(!dolly_amiga_read_guard_isolated(disk->mount_guard))goto done;
    if(!module.segment && family!=DOLLY_ALLOCATION_UNKNOWN) {
        DollyAllocationReport allocation;
        DollyPfs3ResizeReport pfs_resize={0};
        const char *pfs_problem=NULL,*pfs_staging=NULL;
        const int pfs_resize_requested=!smart && disk->rdb_dos_type==UINT32_C(0x50465303);
        const char *name=family==DOLLY_ALLOCATION_PFS?"PFS":sfs2?"SFS/2":"SFS";
        if(pfs_resize_requested) {
            if(target->rdb_dos_type!=disk->rdb_dos_type || disk->sector_bytes!=512u ||
               target->sector_bytes!=512u || block_bytes!=512u ||
               target->rdb_size_block!=disk->rdb_size_block ||
               target->rdb_sectors_per_block!=disk->rdb_sectors_per_block ||
               disk->rdb_reserved_blocks!=2u || target->rdb_reserved_blocks!=2u)
                pfs_problem="The PFS/3 plan needs matching PFS/3 partitions with 512-byte sectors, "
                            "512-byte filesystem blocks and two reserved sectors.";
            else {
                const DollyPfs3ResizeInput input=native_pfs_resize_input(disk,target);
                pfs_staging=dolly_pfs3_inspect_resize(&input,&pfs_resize,progress);
                if(!pfs_resize.allocation.blocks)pfs_problem=pfs_staging;
            }
        }
        if(pfs_resize_requested && !pfs_problem)allocation=pfs_resize.allocation;
        else {
            problem=dolly_allocation_probe(disk->source,start_of(disk),length_of(disk),
                disk->rdb_dos_type,(uint32_t)block_bytes,disk->rdb_reserved_blocks,
                length_of(target),&allocation,progress);
            if(problem)goto done;
        }
        if(!dolly_amiga_read_guard_isolated(disk->mount_guard)) {
            problem="The source filesystem changed during bitmap analysis.";
            goto done;
        }
        dolly_format_block_amount(total,allocation.blocks,allocation.block_bytes);
        dolly_format_block_amount(used,allocation.occupied,allocation.block_bytes);
        dolly_format_block_amount(outside,allocation.outside_destination,allocation.block_bytes);
        dolly_surface_log_decimal(highest,allocation.highest_occupied);
        snprintf(message,sizeof(message),
            "Read-only %s allocation analysis.\nFilesystem block: %lu B.\n"
            "Source blocks: %s total, %s occupied incl. metadata.\n"
            "Highest occupied block: %s.\nOccupied blocks beyond destination size: %s.%s\n"
            "This layout is available for analysis only.",name,(unsigned long)allocation.block_bytes,
            total,used,highest,outside,allocation.end_root_outside?" Includes the SFS end root.":"");
        problem="Cannot collect allocation analysis results.";
        if(!dolly_warning_add(&results,"Allocation bitmap analysis",message,"OK"))goto done;
        if(pfs_resize_requested && !dolly_pfs3_review_resize_limits(&pfs_resize,pfs_problem,add_plugin_finding,&results))goto done;
        if(pfs_resize_requested && (pfs_resize.issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY)) {
            const int target_ok=pfs_rdb_geometry_matches_extent(target);
            const int source_ok=pfs_resize.stored_geometry_valid &&
               pfs_rdb_geometry_matches_extent(disk) && pfs_resize.stored_heads==disk->rdb_heads &&
               pfs_resize.stored_blocks_per_track==disk->rdb_blocks_per_track &&
               pfs_resize.stored_low_cyl==disk->rdb_low_cyl && pfs_resize.stored_high_cyl==disk->rdb_high_cyl;
            snprintf(message,sizeof(message),
                "Stored source geometry %s the source RDB.\n"
                "Destination RDB: %lu heads, %lu blocks per track, cylinders %lu to %lu.\n"
                "The destination geometry %s the selected byte range. Preview only.",
                source_ok?"matches":"cannot be matched to",
                (unsigned long)target->rdb_heads,(unsigned long)target->rdb_blocks_per_track,
                (unsigned long)target->rdb_low_cyl,(unsigned long)target->rdb_high_cyl,
                target_ok?"matches":"cannot be matched to");
            if(!dolly_warning_add(&results,"PFS/3 stored geometry",message,"OK"))goto done;
        }
        if(pfs_resize_requested && !pfs_problem &&
           !(pfs_resize.issues&~(uint32_t)DOLLY_PFS3_RESIZE_STORED_GEOMETRY) &&
           !dolly_warning_add(&results,"PFS/3 staged metadata",
                    pfs_staging?pfs_staging:
                    (pfs_resize.issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY)?
                    "Staged the destination geometry and rechecked the resized volume in memory. Preview only.":
                    "Staged and rechecked the resized volume in memory. Preview only.",
                    "OK"))goto done;
        if(!smart && family==DOLLY_ALLOCATION_SFS && length_of(disk)!=length_of(target)) {
            DollySfsResizeReport staged={0};
            DollyBlockSource *view=NULL;
            const int matching=target->rdb_dos_type==disk->rdb_dos_type &&
                disk->rdb_size_block==target->rdb_size_block &&
                disk->rdb_sectors_per_block==target->rdb_sectors_per_block &&
                disk->rdb_reserved_blocks==target->rdb_reserved_blocks &&
                (!sfs2 || (disk->rdb_preallocated_blocks<=1u && target->rdb_preallocated_blocks<=1u)) &&
                disk->sector_bytes==512u && target->sector_bytes==512u;
            const char *resize_problem=matching?
                dolly_sfs_open_resized_source(disk->source,start_of(disk),length_of(disk),
                         start_of(disk),start_of(target),length_of(target),disk->rdb_dos_type,
                         (uint32_t)block_bytes,&view,&staged,NULL):
                "SFS staging requires matching RDB settings and 512-byte sectors. "
                "SFS/2 allows at most one preallocated end block.";
            dolly_block_close(view);
            if(!dolly_amiga_read_guard_isolated(disk->mount_guard)) {
                problem="The source filesystem changed during SFS staging.";
                goto done;
            }
            problem="Cannot collect the SFS staging result.";
            if(resize_problem)snprintf(message,sizeof(message),"%s",resize_problem);
            else {
                dolly_format_block_amount(limit,staged.allocation.blocks,staged.allocation.block_bytes);
                dolly_format_block_amount(outside,staged.allocation.blocks-staged.allocation.occupied,staged.allocation.block_bytes);
                snprintf(message,sizeof(message),
                         "Staged and rechecked both roots, bitmap and free-block count.\n"
                         "Destination: %s. Free after resize: %s.\n"
                         "Bitmap pages: %lu to %lu. Start block: %lu to %lu.\n"
                         "This preview ends before any destination writes.",limit,outside,
                         (unsigned long)staged.source_bitmap_pages,(unsigned long)staged.destination_bitmap_pages,
                         (unsigned long)staged.source_bitmap_block,(unsigned long)staged.destination_bitmap_block);
            }
            if(!dolly_warning_add(&results,"SFS staged resize",message,"OK"))goto done;
            if(staged.shrink_tail_checked && staged.recycled_files) {
                if(staged.recycled_tail_verified) {
                    char bin[40],tail[40],reclaim[40],remaining[40];
                    dolly_format_block_amount(bin,staged.recycled_blocks,(uint32_t)block_bytes);
                    dolly_format_block_amount(tail,staged.shrink_tail_occupied,(uint32_t)block_bytes);
                    dolly_format_block_amount(reclaim,staged.recycled_tail_blocks,(uint32_t)block_bytes);
                    dolly_format_block_amount(remaining,staged.shrink_tail_occupied-staged.recycled_tail_blocks,
                                      (uint32_t)block_bytes);
                    int written=snprintf(message,sizeof(message),
                             "Recycle bin files: %lu. File data: %s.\n"
                             "Occupied at or beyond the new end root: %s, excluding the old root and released bitmap pages.\n"
                             "Verified recycled file data in that area: %s. Other occupied blocks: %s.\n"
                             "Bitmap placement and purge metadata require separate checks.",
                             (unsigned long)staged.recycled_files,bin,tail,reclaim,remaining);
                    if(staged.placement_minimum && written>=0 && (size_t)written<sizeof(message)) {
                        char current[40],projected[40];
                        dolly_format_block_amount(current,staged.placement_minimum,(uint32_t)block_bytes);
                        dolly_format_block_amount(projected,staged.placement_minimum_without_recycled,(uint32_t)block_bytes);
                        snprintf(message+written,sizeof(message)-(size_t)written,
                                 "\nMinimum with other blocks fixed: %s now, %s after removing recycled file data.",
                                 current,projected);
                    }
                } else {
                    char bin[40],tail[40],max_reclaim[40],remaining[40],effect[152];
                    uint32_t reclaim=staged.recycled_blocks<staged.shrink_tail_occupied?
                                     staged.recycled_blocks:staged.shrink_tail_occupied;
                    uint32_t other=staged.shrink_tail_occupied-reclaim;
                    dolly_format_block_amount(bin,staged.recycled_blocks,(uint32_t)block_bytes);
                    dolly_format_block_amount(tail,staged.shrink_tail_occupied,(uint32_t)block_bytes);
                    dolly_format_block_amount(max_reclaim,reclaim,(uint32_t)block_bytes);
                    if(other) {
                        dolly_format_block_amount(remaining,other,(uint32_t)block_bytes);
                        snprintf(effect,sizeof(effect),"At least %s is outside that file-data estimate. "
                                 "Block ownership and other metadata changes are unverified.",remaining);
                    } else
                        strcpy(effect,"This estimate does not determine whether emptying the bin would make the destination fit.");
                    snprintf(message,sizeof(message),
                             "Recycle bin files: %lu. File data: %s.\n"
                             "Occupied at or beyond the new end root: %s, excluding the old end root and released bitmap pages.\n"
                             "At most %s of that area can be recycled file data.\n%s",
                             (unsigned long)staged.recycled_files,bin,tail,max_reclaim,effect);
                }
                if(!dolly_warning_add(&results,"Recycle bin and target size",message,"OK"))goto done;
            }
        }
        const int moving_sfs=family==DOLLY_ALLOCATION_SFS && start_of(disk)!=start_of(target);
        int roots_staged=0;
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
            if(moving_sfs && disk->rdb_dos_type==UINT32_C(0x53465300) && same_size && same_settings) {
                DollyBlockSource *relocated=NULL;
                DollyAllocationReport check;
                problem=dolly_sfs_open_relocated_source(disk->source,start_of(disk),length_of(disk),
                          start_of(disk),start_of(target),disk->rdb_dos_type,(uint32_t)block_bytes,&relocated);
                if(!problem)problem=dolly_sfs_copy_plan(relocated,start_of(target),disk->rdb_dos_type,
                                            (uint32_t)block_bytes,&check,NULL,NULL,NULL,NULL);
                dolly_block_close(relocated);
                if(problem)goto done;
                if(check.occupied!=allocation.occupied || check.copy_ranges!=allocation.copy_ranges ||
                   !dolly_amiga_read_guard_isolated(disk->mount_guard)) {
                    problem="The SFS allocation changed while staging the roots.";
                    goto done;
                }
                roots_staged=1;
                problem="Cannot collect allocation analysis results.";
            }
            snprintf(message,sizeof(message),"Partition sizes: %s.\n"
                "RDB DosType, block sizes and reserved blocks: %s.\n%s%s",
                same_size?"match":"differ (Smart Copy requires equal sizes)",
                same_settings?"match":"differ (Smart Copy requires matching settings)",
                roots_staged?"Both SFS roots were staged and verified in memory.\n":
                             moving_sfs?"The SFS roots need new absolute positions.\n":"",
                "This preview ends before any destination writes.");
            if(!dolly_warning_add(&results,"Smart Copy destination check",message,"OK"))goto done;
        }
        if(moving_sfs) {
            char from[21],to[21];
            dolly_surface_log_decimal(from,start_of(disk));
            dolly_surface_log_decimal(to,start_of(target));
            snprintf(message,sizeof(message),
                "Source starts at byte %s. Destination starts at byte %s. %s",from,to,
                roots_staged?"The staged roots have the destination offsets and valid checksums.":
                             "Moving SFS to this position requires updating both roots.");
            if(!dolly_warning_add(&results,"SFS absolute positions",message,"OK"))goto done;
        }
        problem=NULL;
        goto done;
    }
    if(module.segment) {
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
    } else {
        problem=dolly_ffs_analyze_with_progress(disk->source,start_of(disk),length_of(disk),
                  (uint32_t)block_bytes,disk->rdb_reserved_blocks,disk->rdb_dos_type,
                  length_of(target),&report,progress);
    }
    if(problem)goto done;
    if(!dolly_amiga_read_guard_isolated(disk->mount_guard)) {
        problem="The source filesystem changed during bitmap analysis.";
        goto done;
    }
    problem="Cannot collect FFS analysis results.";
    if(!module.segment && !dolly_ffs_review_preview(&report,add_plugin_finding,&results))goto done;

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
        const char *title="Filesystem analysis blocked";
        if(!dolly_warning_add(&results,title,problem,"OK"))
            dolly_amiga_role_request(parent,title,problem,"OK",NULL,NULL);
    }
    dolly_amiga_plugin_close(&module);
    (void)dolly_warnings_review(parent,&results);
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
    uint32_t block_bytes,DollyAllocationFamily family,SmartCopyPlan *plan,DollyFfsProgress progress,
    DollyFfsRange visit,void *context,DollyAmigaPlugin *module,DollyBlockSource **view) {
    uint64_t length=dolly_block_size(input);
    if(!module->segment && family!=DOLLY_ALLOCATION_UNKNOWN) {
        DollyAllocationReport report;
        uint32_t fingerprint=0;
        const char *error=family==DOLLY_ALLOCATION_PFS?
            dolly_pfs3_copy_plan(input,0,length,&report,progress,visit,context,&fingerprint):
            dolly_sfs_copy_plan(input,start_of(source),source->rdb_dos_type,block_bytes,
                  &report,progress,visit,context,&fingerprint);
        if(!error)*plan=(SmartCopyPlan){report.blocks,report.occupied,report.copy_ranges,report.block_bytes,fingerprint};
        return error;
    }
    DollyPluginResult result={0};
    const DollyPluginRequest request={.phase=view?DOLLY_PLUGIN_STAGE:DOLLY_PLUGIN_PLAN,
        .source=input,.length=length,
        .target_length=length_of(target),.block_bytes=block_bytes,
        .source_disk_start=start_of(source),.target_disk_start=start_of(target),
        .source_sector_bytes=source->sector_bytes,.target_sector_bytes=target->sector_bytes,
        .source_rdb=plugin_rdb_geometry(source),.target_rdb=plugin_rdb_geometry(target),
        .reserved=source->rdb_reserved_blocks,.dos_type=source->rdb_dos_type,
        .progress=progress,.range=visit,.context=context};
    const char *error;
    if(module->segment) {
        error=dolly_amiga_plugin_call(module,&request,&result);
        if(!error) {
            if(view)*view=result.view;
            else if(result.plan)module->plan=result.plan;
        }
    } else {
        DollyFfsReport report;
        error=dolly_ffs_copy_plan(input,0,length,block_bytes,request.reserved,request.dos_type,
                                  &report,progress,visit,context);
        if(!error)result=(DollyPluginResult){.blocks=report.blocks,.allocated=report.used,
            .ranges=report.copy_runs,.block_bytes=report.block_bytes,.dos_type=report.dos_type};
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
        .dos_type=t->reader.rdb_dos_type};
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

static int add_volume_overwrite_warning(DollyWarnings *warnings,const char *name,
                                         const char *details) {
    char title[46],message[460];
    snprintf(title,sizeof(title),"Overwrite volume %.21s",name);
    snprintf(message,sizeof(message),
             "%s\nA recognized filesystem and its contents will be permanently overwritten "
             "or lost in the destination range. Back up the destination before continuing.",
             details);
    DollyWarning *warning=dolly_warning_add(warnings,title,message,"Proceed");
    if(!warning)return 0;
    warning->delay_seconds=10u;
    return 1;
}

static void describe_import_target(DollyBlockSource *blocks,uint64_t start,uint64_t bytes,
                                   char text[170]) {
    unsigned char boot[512];
    if(dolly_block_read(blocks,start,boot,sizeof(boot)).status!=DOLLY_BLOCK_OK) {
        strcpy(text,"Filesystem could not be verified (read error)");
        return;
    }
    if(!memcmp(boot,"DOS",3) && boot[3]<=7u) {
        snprintf(text,170,"%s (DOS/%u signature)",boot[3]&1u?"FastFileSystem":"OldFileSystem",
                 (unsigned)boot[3]);
        return;
    }
    if(!memcmp(boot,"PFS",3) && boot[3]>=1u && boot[3]<=3u) {
        snprintf(text,170,"ProfessionalFileSystem (PFS/%u signature)",(unsigned)boot[3]);
        return;
    }
    if(!memcmp(boot,"SFS",3) && (boot[3]==0u || boot[3]==2u)) {
        snprintf(text,170,"SmartFileSystem (SFS/%u signature)",(unsigned)boot[3]);
        return;
    }
    DollyAppleMedia format=dolly_apple_media_probe(blocks,start,bytes);
    if(format==DOLLY_APPLE_APM) {
        DollyAppleMap *map=malloc(sizeof(*map));
        strcpy(text,"Apple Partition Map (filesystems could not be verified)");
        if(map && dolly_apple_media_inspect(blocks,start,bytes,map)==DOLLY_APPLE_APM) {
            unsigned types=0;
            for(unsigned i=0;i<map->count;++i)types|=1u<<map->volumes[i].media;
            strcpy(text,"Apple Partition Map");
            const char *separator=" with ";
            for(unsigned i=DOLLY_APPLE_HFS;i<=DOLLY_APPLE_HFSX;++i)if(types&(1u<<i)) {
                size_t used=strlen(text);
                snprintf(text+used,170u-used,"%s%s",separator,dolly_apple_media_name((DollyAppleMedia)i));
                separator=", ";
            }
            if(!types)strcat(text," (no recognized filesystem)");
        }
        free(map);
    } else if(format==DOLLY_APPLE_UNKNOWN)strcpy(text,"Filesystem not recognized");
    else if(format==DOLLY_APPLE_UNREADABLE)strcpy(text,"Filesystem could not be verified (read error)");
    else snprintf(text,170,"%s",dolly_apple_media_name(format));
}

static const char *check_shapeshifter_write(const DollyAmigaTransfer *t,DollyBlockSource *input,
                                           DollyAppleMedia *format) {
    int oversized;
    uint64_t bytes=dolly_block_size(input);
    *format=dolly_shapeshifter_media_limits(input,0,bytes,&oversized);
    if(*format!=DOLLY_APPLE_APM && !dolly_apple_media_is_volume(*format))return NULL;
    if(!dolly_shapeshifter_partition_fits(t->target.start,t->target.length))
        return "The ShapeShifter destination partition must end within the first 4 GiB (last LBA 8388607).";
    if(oversized)return "Each Macintosh volume or allocated Apple partition must be smaller than 2 GiB.";
    if(t->image.is_dly)return "ShapeShifter restore requires one RAW image. IFF DOLY and split images are unsupported.";
    if(t->image.blocks && !t->image.apple_template && !dolly_shapeshifter_file_fits(bytes))
        return "A ShapeShifter RAW image file must be smaller than 2 GiB.";
    if(bytes>t->target.length)return "The complete Macintosh layout must fit the destination partition. No sectors were written.";
    return NULL;
}

static int collect_volume_overwrite_warnings(DollyAmigaTransfer *t,const DollySurfaceScan *disk,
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
            DollySfsVolume sfs;
            char label[32],size[40],details[210],filesystem[34];
            if(dolly_unit_relation(part->start_bytes,part->length_bytes,t->target.start,write_bytes)
                   !=DOLLY_UNIT_RANGE_OVERLAP)continue;
            if(destination_ffs_volume(disk,part,label))
                snprintf(filesystem,sizeof(filesystem),"OFS/FFS (DOS/%lu)",(unsigned long)(part->dos_type&255u));
            else if(part->dos_type==UINT32_C(0x53465302) && !part->outside_media && disk->sector_bytes==512u &&
                    (uint64_t)part->fs_block_bytes*part->sectors_per_block==512u &&
                    !dolly_sfs_volume_info(disk->source,part->start_bytes,part->length_bytes,
                                           part->dos_type,512u,&sfs)) {
                strcpy(label,sfs.label);
                strcpy(filesystem,"SmartFileSystem (SFS/2)");
            } else continue;
            dolly_format_block_amount(size,part->length_bytes/disk->sector_bytes,disk->sector_bytes);
            snprintf(details,sizeof(details),
                     "Destination partition: \"%.31s\". Volume: \"%.31s\".\n"
                     "Filesystem: %s. Partition capacity: %s.",
                     part->label,label,filesystem,size);
            if(!add_volume_overwrite_warning(warnings,label,details))goto done;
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

static int select_sfs_purged_image(DollyAmigaTransfer *t,DollyEndpoint *working,const char **problem) {
    *problem=NULL;
    if(!dolly_amiga_pick_titled_file(t->parent,working,"Select offline SFS working image"))return 0;
    if(dolly_amiga_open_working_raw(working->path,&t->sfs_working,
                                   &t->sfs_working_parent)!=DOLLY_BLOCK_OK) {
        *problem="Cannot open the raw working image exclusively. Take it offline and close other users.";
        return 0;
    }
    if(!sfs_working_file_disjoint(t,t->sfs_working_parent)) {
        *problem="Cannot verify that the working image volume is separate from both selected partitions.";
        return 0;
    }
    return 1;
}

static int choose_sfs_working_image(struct Window *parent,const char *reason,int direct) {
    DollyWarning *choices[4];
    DollyWarnings review={.choices=choices,.choice_capacity=4,.window_title="Dolly - SFS working image"};
    int choice=-1;
    if(dolly_warning_add(&review,"Select offline working copy",reason,"Select file...") &&
       dolly_warning_add(&review,"Prepare a new working copy",
           "Save a flat working image containing only the source partition. "
           "Dolly verifies the file and preserves the recycle bin. Mount only this copy "
           "to empty the bin. Take it offline before selecting it for the resize.","Save as...") &&
       dolly_warning_add(&review,"Show analysis",
           "Review the resize limits without writing a working image or modifying either partition.","Show") &&
       (!direct || dolly_warning_add(&review,"Omit recycle-bin files on destination",
           "Clone directly with an empty recycle bin on the destination. "
           "Dolly has verified the rebuilt metadata. The source and its bin remain intact.",
           "Use this plan")))
        choice=dolly_warnings_review(parent,&review);
    dolly_warnings_clear(&review);
    return choice;
}

static int open_transfer(DollyAmigaTransfer *t,struct Window *parent,
                     const DollyEndpoint *source,const DollyEndpoint *destination,int restore,unsigned copy_mode,
                     DollyFfsProgress smart_progress,void (*show_status)(const char *),
                     const DollyDlrpTransferResume *resume) {
    DollySurfaceScan *disk=NULL;
    DollyWarnings warnings={0};
    DollyWarning *write_warning;
    WriteApproval write_approval;
    DollyBlockSource *input=NULL,*locked_reader=NULL;
    DollyRestoreAssessment approval={0};
    DollyMediaGeometry live={0};
    char live_name[112],size[40],reason[700],a[21],b[21];
    char table[110],live_table[110];
    char apple_target[170],resize_details[96]="";
    const char *problem=NULL;
    ULONG batch,verify=resume?resume->verify:dolly_amiga_verify_writes();
    uint32_t first,last;
    uint32_t apple_first=0,apple_last=0;
    DollyAppleMedia apple_format=DOLLY_APPLE_UNKNOWN;
    uint64_t transfer_bytes,smart_block=0;
    SmartCopyPlan smart_report={0};
    uint32_t sfs_released=0,plugin_requirements=0;
    int sfs_direct=0;
    int known_driver=0,preview_only=0,resize_preview_ready=0;
    DollyAllocationFamily resize_family=DOLLY_ALLOCATION_UNKNOWN;
    DollyAllocationFamily smart_family=DOLLY_ALLOCATION_UNKNOWN;
    int smart=!restore && copy_mode==1u;
    int resize=!restore && copy_mode==2u;
    int whole_restore=restore && destination->kind==DOLLY_ENDPOINT_UNIT;
    int whole_copy=!restore && source->kind==DOLLY_ENDPOINT_UNIT &&
                   destination->kind==DOLLY_ENDPOINT_UNIT;
    dolly_amiga_transfer_close(t);
    memset(t,0,sizeof(*t));
    t->restoring=restore;
    t->resizing=resize;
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
    if(disk->is_rdb_partition) {
        t->target_partition_dos_type=disk->rdb_dos_type;
        t->target_rdb=plugin_rdb_geometry(disk);
    }
    if(whole_copy || whole_restore)describe_partition_table(disk,table);
    if(!smart && !resize && !whole_copy && !whole_restore &&
       (!rdb_or_empty(disk,destination,"Destination",reason,sizeof(reason)) ||
       (!restore && !rdb_or_empty(&t->reader,source,"Source",reason,sizeof(reason))))) {
        problem=reason;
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
        const int compatible=smart_block>=512u && smart_block<=32768u &&
            !(smart_block&(smart_block-1u)) && !(smart_block%disk->sector_bytes) &&
            smart_block==(uint64_t)disk->rdb_size_block*disk->rdb_sectors_per_block &&
            t->reader.rdb_reserved_blocks==disk->rdb_reserved_blocks && type==disk->rdb_dos_type;
        const int pfs3_geometry=type==UINT32_C(0x50465303) && compatible && smart_block==512u &&
            disk->sector_bytes==512u && t->reader.sector_bytes==512u && t->reader.rdb_reserved_blocks==2u &&
            disk->rdb_size_block==t->reader.rdb_size_block &&
            disk->rdb_sectors_per_block==t->reader.rdb_sectors_per_block;
        const int sfs_geometry=compatible && disk->sector_bytes==512u && t->reader.sector_bytes==512u &&
            disk->rdb_size_block==t->reader.rdb_size_block &&
            disk->rdb_sectors_per_block==t->reader.rdb_sectors_per_block;
        const int sfs0_geometry=type==UINT32_C(0x53465300) && sfs_geometry &&
            (smart_block==512u || smart_block==1024u);
        const int sfs2_geometry=type==UINT32_C(0x53465302) && sfs_geometry && smart_block==512u;
        const int plugin_geometry=(type!=UINT32_C(0x50465303) || pfs3_geometry) &&
            (type!=UINT32_C(0x53465300) || sfs0_geometry) &&
            (type!=UINT32_C(0x53465302) || sfs2_geometry);
        if(resize && t->target.length==length_of(&t->reader)) {
            const int plugin=plugin_geometry &&
                dolly_amiga_plugin_supports(type,DOLLY_PLUGIN_COPY_SLOT);
            const int preview=!plugin && ((family==DOLLY_ALLOCATION_PFS && !pfs3_geometry) ||
                              (type==UINT32_C(0x53465300) && !sfs0_geometry) ||
                              (type==UINT32_C(0x53465302) && !sfs2_geometry));
            const int ffs=(type&UINT32_C(0xfffffff8))==UINT32_C(0x444f5300);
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
            if(!plugin && !ffs && !pfs3_geometry && !sfs0_geometry && !sfs2_geometry && !preview) {
                problem="The partitions are the same size. Smart Copy is unavailable for this filesystem.";
                goto fail;
            }
            t->switch_to_smart_copy=dolly_amiga_role_request(parent,"Dolly - Equal partition sizes",
                preview?"The partitions are the same size. Switch to Smart Copy for a read-only preview? Press Start to review the allocation plan."
                       :"The partitions are the same size. Switch to Smart Copy to copy allocated blocks? Press Start to review the plan.",
                "Smart Copy","Cancel",NULL)==1;
            t->failure=t->switch_to_smart_copy?"Smart Copy selected. Press Start to review.":"Transfer cancelled.";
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
        if(smart && (pfs3_geometry || sfs0_geometry || sfs2_geometry))
            smart_family=family;
        if(!t->fs_plugin.segment && resize && (pfs3_geometry || sfs0_geometry || sfs2_resize))resize_family=family;
        if(!t->fs_plugin.segment && family!=DOLLY_ALLOCATION_UNKNOWN && smart_family==DOLLY_ALLOCATION_UNKNOWN &&
           resize_family==DOLLY_ALLOCATION_UNKNOWN) {
            preview_only=1;
            goto cancel;
        }
        if(!compatible) {
            problem="Filesystem-aware copying requires matching block size, reserved blocks and DosType in validated RDB.";
            goto fail;
        }
    }
    if(resize && !t->fs_plugin.segment && resize_family==DOLLY_ALLOCATION_UNKNOWN &&
       (smart_block!=512u || disk->sector_bytes!=512u || t->reader.sector_bytes!=512u ||
        (disk->rdb_dos_type!=0x444f5301u && disk->rdb_dos_type!=0x444f5303u))) {
        preview_only=1;
        goto cancel;
    }
    if(!strcasecmp(t->device.driver,"scsi.device"))
        known_driver=!strncmp(t->device_name,"UAE-IDE ",8) ||
                     !strcmp(t->device_name,"UAE-IDE") || dolly_amiga_probe_rom_scsi(t->device.unit);
    t->check_target_mounts=1;
    t->check_source_mounts=!restore;
    batch=disk->transfer_bytes;
    if(restore) {
        DollyBlockStatus status=dolly_amiga_restore_source_open(&t->image,source,disk->sector_bytes,parent);
        if(status!=DOLLY_BLOCK_OK) {
            snprintf(reason,sizeof(reason),"Cannot open the image or split manifest. Check sector size and required parts: %s.",
                     dolly_block_status_name(status));
            problem=reason;
            goto fail;
        }
        if(disk->is_rdb_partition && disk->sector_bytes==512u) {
            problem=check_shapeshifter_write(t,t->image.blocks,&apple_format);
            if(problem)goto fail;
            if(!resume && dolly_apple_media_is_volume(apple_format)) {
                snprintf(reason,sizeof(reason),"Detected a flat %s FileDisk.\n"
                         "Build disk adds a partition map and Macintosh driver for ShapeShifter.\n"
                         "Restore raw copies the FileDisk sectors as they are.",dolly_apple_media_name(apple_format));
                int choice=dolly_amiga_role_request(parent,"Dolly - Macintosh FileDisk",reason,
                                                   "Build disk","Restore raw","Cancel");
                if(!choice)goto cancel;
                if(choice==1) {
                    DollyEndpoint template={0};
                    if(!dolly_amiga_pick_titled_file(parent,&template,"Select Macintosh driver template"))goto cancel;
                    problem=dolly_amiga_restore_build_apple(&t->image,template.path);
                    if(problem)goto fail;
                    if(dolly_block_size(t->image.blocks)>t->target.length) {
                        dolly_surface_log_decimal(a,dolly_block_size(t->image.blocks));
                        dolly_surface_log_decimal(b,t->target.length);
                        snprintf(reason,sizeof(reason),"Apple disk needs %s bytes including map and driver. "
                                 "The destination partition has %s bytes. No sectors were written.",a,b);
                        problem=reason;
                        goto fail;
                    }
                    apple_format=DOLLY_APPLE_APM;
                    describe_import_target(disk->source,t->target.start,t->target.length,apple_target);
                    if(!extent_anchors(disk->source,t->target.start,t->target.length,disk->sector_bytes,
                                      disk->buffer,&apple_first,&apple_last)) {
                        problem="Cannot read the destination anchors before Macintosh import.";
                        goto fail;
                    }
                }
            }
        }
        if(!t->image.apple_template)approval=assess_image(t,disk->source,destination);
        if(!t->image.apple_template && approval.decision==DOLLY_RESTORE_BLOCKED) {
            problem=approval.reason;
            goto fail;
        }
        if(approval.size!=DOLLY_RESTORE_SIZE_EQUAL) {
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
            if(!dolly_warning_add(&warnings,"Restore compatibility",reason,"Proceed")) {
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
        input=t->image.blocks;
    } else {
        if((!resize && length_of(&t->reader)!=t->target.length) || t->reader.sector_bytes!=disk->sector_bytes) {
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
           batch<smart_block && (resize_family==DOLLY_ALLOCATION_SFS || t->fs_plugin.segment)) {
            problem="SFS resize needs a transfer size large enough to verify one filesystem block.";
            goto fail;
        }
        if(dolly_block_open_backend(length_of(&t->reader),read_extent,keep_reader,
                                    t,&t->copy_extent)!=DOLLY_BLOCK_OK) {
            problem="Cannot allocate the copy source.";
            goto fail;
        }
        input=t->copy_extent;
        if(!smart && !resize && disk->is_rdb_partition && disk->sector_bytes==512u) {
            problem=check_shapeshifter_write(t,input,&apple_format);
            if(problem)goto fail;
        }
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
        DollyWarnings source_review={0};
        unsigned n;
        int approved;
        if(!collect_mount_warnings(t,&source_review,1)) {
            dolly_warnings_clear(&source_review);
            problem="Cannot collect warnings about mounted source filesystems.";
            goto fail;
        }
        for(n=0;n<t->source_mounts.count;++n)
            if(t->source_mounts.entries[n].allow_present) {
                dolly_warnings_clear(&source_review);
                problem="The source filesystem must be offline. Inhibit could not be verified.";
                goto fail;
            }
        approved=dolly_warnings_review(parent,&source_review);
        dolly_warnings_clear(&source_review);
        if(!approved)goto cancel;
        DollyPluginResult plugin_plan={0};
        if(resize && t->fs_plugin.segment) {
            if(show_status)show_status("Checking the filesystem resize plan...");
            DollyPluginRequest request=plugin_resize_request(t,disk,input,(uint32_t)smart_block,DOLLY_PLUGIN_PLAN);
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
                const int choice=choose_sfs_working_image(parent,plugin_plan.recovery_details,
                                                           options&DOLLY_PLUGIN_RECYCLE_DIRECT);
                if(choice<0) {
                    problem="Cannot prepare the SFS working image choices.";
                    goto fail;
                }
                if(!choice)goto cancel;
                if(choice==SFS_EXPORT_IMAGE) {
                    DollyEndpoint working={0};
                    if(!dolly_amiga_pick_file(parent,&working,1))goto cancel;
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
                        if(!select_sfs_purged_image(t,&working,&problem)) {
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
        if(resize_family!=DOLLY_ALLOCATION_UNKNOWN) {
            DollyBlockSource *staged=NULL;
            if(resize_family==DOLLY_ALLOCATION_PFS) {
                if(show_status)show_status("Checking the PFS/3 resize plan...");
                const DollyPfs3ResizeInput input=native_pfs_resize_input(&t->reader,disk);
                DollyPfs3ResizePlan *plan=&t->pfs_resize_plan;
                problem=dolly_pfs3_plan_resize(&input,plan,smart_progress);
                if(!problem && plan->cleanup)verify=1;
                if(!problem && (plan->report.issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY)) {
                    verify=1;
                    if(!dolly_pfs3_review_geometry_update(plan,&input.to,add_plugin_finding,&warnings)) {
                        problem="Cannot collect the PFS/3 geometry update review.";
                        goto fail;
                    }
                }
            } else {
                if(show_status)show_status("Checking the SFS resize plan...");
                problem=dolly_sfs_open_resized_source(input,0,dolly_block_size(input),start_of(&t->reader),
                            t->target.start,t->target.length,t->reader.rdb_dos_type,(uint32_t)smart_block,
                            &staged,&t->sfs_resize_plan,smart_progress);
            }
            dolly_block_close(staged);
            staged=NULL;
            if(problem && resize_family==DOLLY_ALLOCATION_SFS &&
               dolly_sfs_resize_can_try_recycle(&t->sfs_resize_plan,t->target.length,(uint32_t)smart_block)) {
                const DollySfsResizeReport *plan=&t->sfs_resize_plan;
                char reclaim[40],current[40],smaller[40];
                DollyEndpoint working={0};
                DollySfsResizeReport direct_plan;
                uint32_t direct_released=0;
                if(show_status)show_status("Checking direct SFS recycle-bin omission...");
                const char *direct_error=dolly_sfs_open_without_recycled(input,0,dolly_block_size(input),
                    start_of(&t->reader),t->target.start,t->target.length,t->reader.rdb_dos_type,
                    (uint32_t)smart_block,&direct_plan,&direct_released,&staged);
                dolly_block_close(staged);
                staged=NULL;
                dolly_format_block_amount(reclaim,plan->recycled_blocks,(uint32_t)smart_block);
                dolly_format_block_amount(current,plan->placement_minimum,(uint32_t)smart_block);
                dolly_format_block_amount(smaller,plan->placement_minimum_without_recycled,(uint32_t)smart_block);
                snprintf(reason,sizeof(reason),"The selected size cuts through recycled file data.\n"
                         "Recycle bin: %lu file%s, %s allocated.\nMinimum by block placement: %s with "
                         "the bin intact, %s without its file data.\n"
                         "Select an offline raw disk or flat partition working image after its bin "
                         "has been emptied on the copy. The source will be preserved.%s%s",
                         (unsigned long)plan->recycled_files,plan->recycled_files==1u?"":"s",
                         reclaim,current,smaller,direct_error?"\n":"",direct_error?direct_error:"");
                int use_copy=choose_sfs_working_image(parent,reason,!direct_error);
                if(use_copy<0) {
                    problem="Cannot prepare the SFS working image choices.";
                    goto fail;
                }
                if(!use_copy)goto cancel;
                if(use_copy==SFS_EXPORT_IMAGE) {
                    if(!dolly_amiga_pick_file(parent,&working,1))goto cancel;
                    problem=prepare_sfs_export(t,input,&working,(uint32_t)smart_block);
                    if(problem)goto fail;
                    dolly_surface_close(disk);
                    free(disk);
                    dolly_warnings_clear(&warnings);
                    return 1;
                }
                if(use_copy==SFS_SHOW_ANALYSIS) {
                    problem=NULL;
                    preview_only=1;
                    goto cancel;
                }
                if(use_copy==SFS_OMIT_RECYCLED && !direct_error) {
                    sfs_direct=1;
                    sfs_released=direct_released;
                    t->sfs_resize_plan=direct_plan;
                    verify=1;
                    problem=NULL;
                    dolly_format_block_amount(reclaim,sfs_released,(uint32_t)smart_block);
                    snprintf(reason,sizeof(reason),"Dolly will rebuild the SFS recycle-bin metadata "
                        "in memory. Released on the clone: %s. The source keeps its recycle bin.",reclaim);
                    if(!dolly_warning_add(&warnings,"Empty recycle bin on destination",reason,"OK")) {
                        problem="Cannot collect the direct SFS omission review.";
                        goto fail;
                    }
                } else {
                    if(!select_sfs_purged_image(t,&working,&problem)) {
                        if(problem)goto fail;
                        goto cancel;
                    }
                    if(show_status)show_status("Checking the purged SFS working image...");
                    problem=dolly_sfs_open_purged_source(input,t->sfs_working,0,start_of(&t->reader),
                        dolly_block_size(input),t->target.start,t->target.length,t->reader.rdb_dos_type,
                        (uint32_t)smart_block,&t->sfs_resize_plan,&sfs_released,&staged);
                    dolly_block_close(staged);
                    if(problem)goto fail;
                    dolly_format_block_amount(reclaim,sfs_released,(uint32_t)smart_block);
                    snprintf(reason,sizeof(reason),"Verified %.255s.\nThe working image has an empty bin "
                             "and the shrink fits. Released: %s. The selected source's bin stays intact.",
                             working.path,reclaim);
                    if(!dolly_warning_add(&warnings,"Purged SFS working image",reason,"OK")) {
                        problem="Cannot collect the working image review.";
                        goto fail;
                    }
                }
            }
            if(problem) {
                problem=NULL;
                preview_only=1;
                goto cancel;
            }
        } else if(resize) {
            int write_ready=0;
            const DollyPluginRequest request=plugin_resize_request(t,disk,input,(uint32_t)smart_block,
                                                                  DOLLY_PLUGIN_PLAN);
            if(t->fs_plugin.segment) {
                write_ready=plugin_plan.write_ready!=0;
                plugin_requirements=plugin_plan.write_requirements;
                if(plugin_requirements&DOLLY_PLUGIN_REQUIRE_READBACK)verify=1;
                snprintf(resize_details,sizeof(resize_details),"%.95s",plugin_plan.plan_details);
            } else {
                if(show_status)show_status("Checking the filesystem resize plan...");
                problem=dolly_ffs_analyze_with_progress(input,0,request.length,512u,request.reserved,
                                            request.dos_type,request.target_length,&t->resize_plan,smart_progress);
                if(!problem) {
                    const DollyFfsReport *plan=&t->resize_plan;
                    char root[21];
                    write_ready=dolly_ofs_ffs_resize_ready(plan);
                    dolly_surface_log_decimal(root,plan->grow_added_blocks?
                                                   plan->grow_root_block:plan->shrink_root_block);
                    snprintf(resize_details,sizeof(resize_details),"New root: %s.",root);
                }
            }
            if(problem)goto fail;
            if(!write_ready) {
                if(!mounts_unchanged(t,1)) {
                    problem="The source filesystem changed during bitmap analysis.";
                    goto fail;
                }
                /* The analysis is complete. Keep only the read-only findings,
                 * then release both endpoints before displaying the report. */
                dolly_warnings_clear(&warnings);
                if(t->fs_plugin.segment) {
                    const DollyPluginRequest preview={.phase=DOLLY_PLUGIN_RENDER_PREVIEW,
                        .block_bytes=request.block_bytes,.reserved=request.reserved,.dos_type=request.dos_type,
                        .finding=add_plugin_finding,.context=&warnings};
                    problem=dolly_amiga_plugin_call(&t->fs_plugin,&preview,NULL);
                } else if(!dolly_ffs_review_preview(&t->resize_plan,add_plugin_finding,&warnings)) {
                    problem="Cannot collect the FFS analysis results.";
                }
                if(problem)goto fail;
                resize_preview_ready=preview_only=1;
                goto cancel;
            }
            if(!t->fs_plugin.segment && !dolly_ffs_review_relocation(&t->resize_plan,add_plugin_finding,&warnings)) {
                problem="Cannot show the FFS bitmap relocation plan.";
                goto fail;
            }
        } else {
            problem=read_smart_copy_plan(&t->reader,disk,input,(uint32_t)smart_block,smart_family,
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
    if(transfer_bytes>t->target.length)transfer_bytes=t->target.length;
    if(resize)transfer_bytes=t->target.length;
    unsigned warnings_before_volumes=warnings.count;
    if(!t->image.apple_template && !collect_volume_overwrite_warnings(t,disk,transfer_bytes,&warnings)) {
        problem="Cannot inspect volumes in the destination range.";
        goto fail;
    }
    int existing_volume=warnings.count!=warnings_before_volumes;
    dolly_surface_log_decimal(b,transfer_bytes/disk->sector_bytes);
    if(t->image.apple_template) {
        const DollyEndpoint *d=destination;
        snprintf(reason,sizeof(reason),"Destination: \"%.135s\" (RDB partition %lu).\n"
                 "Current contents: %s. RDB DosType: 0x%08lX.\n"
                 "Write the Apple map, Macintosh driver and FileDisk over %s sectors from LBA %s.\n"
                 "%sBack up the destination before proceeding.",
                 d->path,(unsigned long)d->partition+1u,apple_target,(unsigned long)disk->rdb_dos_type,
                 b,a,transfer_bytes<t->target.length?"Sectors after the Apple disk will remain untouched. ":"");
    } else if(resume) {
        char cursor[21],uncertain[21],remaining[21];
        dolly_surface_log_decimal(cursor,(t->target.start+resume->committed)/disk->sector_bytes);
        dolly_surface_log_decimal(uncertain,resume->uncertain/disk->sector_bytes);
        dolly_surface_log_decimal(remaining,(resume->bytes-resume->committed)/disk->sector_bytes);
        snprintf(reason,sizeof(reason),"%s from checkpoint\nSource: %.135s\nDestination: %.135s\n"
                 "Write %s sectors from destination LBA %s. Dolly will check the committed prefix "
                 "and read the %s uncertain sectors before writing. The uncertain batch is "
                 "rewritten in full and verified.",
                 restore?"Restore image":"Sector copy",source->path,destination->path,
                 remaining,cursor,uncertain);
    } else if(whole_copy || whole_restore)
        snprintf(reason,sizeof(reason),"%s of entire disk\nSource: \"%.135s\"\n"
                 "Destination: \"%.135s\"\n"
                 "Partition table on the disk to be overwritten: %s.\n"
                 "Write %s sectors starting at LBA 0. Verification: %s.",
                 restore?"Restore image":"Sector copy",source->path,destination->path,table,b,verify?"on":"off");
    else if(resize_family==DOLLY_ALLOCATION_PFS) {
        char from[40],to[40],free_space[40],reused[220]="";
        const DollyPfs3ResizeReport *plan=&t->pfs_resize_plan.report;
        dolly_format_block_amount(from,plan->allocation.blocks,512u);
        dolly_format_block_amount(to,plan->destination_blocks,512u);
        dolly_format_block_amount(free_space,plan->destination_free,512u);
        if(t->pfs_resize_plan.cleanup)
            snprintf(reused,sizeof(reused),
                     "Proceed permanently omits %lu deleted-file entries from the clone. "
                     "Other recoverable entries and the source recycle bin are preserved.\n",
                     (unsigned long)plan->deleted_cleanup_candidates);
        else if(plan->deleted_reused)
            snprintf(reused,sizeof(reused),"Deleted-file entries pointing to allocated data: %lu.\n",
                     (unsigned long)plan->deleted_reused);
        snprintf(reason,sizeof(reason),"Clone and resize PFS/3\nSource: %.95s\nDestination: %.95s\n"
                 "%s to %s. Free in bitmap after resize: %s.\nBitmap pages: %lu to %lu. "
                 "Reserved blocks acquired: %lu. Released: %lu.\n"
                 "%sWrites the entire destination partition. Read-back verification: %s. "
                 "The partition table is preserved.",
                 source->path,destination->path,from,to,free_space,
                 (unsigned long)plan->source_bitmap_pages,(unsigned long)plan->destination_bitmap_pages,
                 (unsigned long)plan->additional_reserved_blocks,(unsigned long)plan->released_reserved_blocks,
                 reused,verify?"on":"off");
    } else if(resize_family==DOLLY_ALLOCATION_SFS) {
        char from[40],to[40],free_space[40],recycle[145]="";
        const DollyAllocationReport *plan=&t->sfs_resize_plan.allocation;
        dolly_format_block_amount(from,dolly_block_size(input)/smart_block,plan->block_bytes);
        dolly_format_block_amount(to,plan->blocks,plan->block_bytes);
        dolly_format_block_amount(free_space,plan->blocks-plan->occupied,plan->block_bytes);
        if(t->sfs_resize_plan.recycled_files) {
            char amount[40];
            dolly_format_block_amount(amount,t->sfs_resize_plan.recycled_blocks,plan->block_bytes);
            snprintf(recycle,sizeof(recycle),"Recycle bin entries: %lu. Allocated: %s.\n%s",
                     (unsigned long)t->sfs_resize_plan.recycled_files,amount,
                     t->sfs_resize_plan.shrink_tail_checked?"The selected size fits with the recycle bin intact.\n":"");
        }
        snprintf(reason,sizeof(reason),"Clone and resize %s\nSource: %.95s\nDestination: %.95s\n"
                 "%s to %s. Free after resize: %s.\nBitmap pages: %lu to %lu. Start block: %lu to %lu.\n"
                 "%sWrites the entire destination partition. Read-back verification: %s. "
                 "The partition table is preserved.",
                 t->reader.rdb_dos_type==UINT32_C(0x53465302)?"SFS/2":"SFS/0",
                 source->path,destination->path,from,to,free_space,
                 (unsigned long)t->sfs_resize_plan.source_bitmap_pages,
                 (unsigned long)t->sfs_resize_plan.destination_bitmap_pages,
                 (unsigned long)t->sfs_resize_plan.source_bitmap_block,
                 (unsigned long)t->sfs_resize_plan.destination_bitmap_block,recycle,verify?"on":"off");
    } else if(resize) {
        char from[40],to[40];
        dolly_format_block_amount(from,dolly_block_size(input)/smart_block,(uint32_t)smart_block);
        dolly_format_block_amount(to,t->target.length/smart_block,(uint32_t)smart_block);
        snprintf(reason,sizeof(reason),"Clone and resize\nSource: %.120s\nDestination: %.120s\n"
                 "%s to %s. %s\nWrites the entire destination partition. "
                 "Read-back verification: %s. The partition table is preserved.",
                 source->path,destination->path,from,to,resize_details,verify?"on":"off");
    } else if(smart) {
        char allocated[40],skipped[40],ranges[21];
        dolly_format_block_amount(allocated,smart_report.used,smart_report.block_bytes);
        dolly_format_block_amount(skipped,smart_report.blocks-smart_report.used,smart_report.block_bytes);
        dolly_surface_log_decimal(ranges,smart_report.copy_runs);
        snprintf(reason,sizeof(reason),"Smart Copy\nSource: %.125s\nDestination: %.125s\n"
                 "Write %s occupied or reserved blocks in %s ranges. Verification: %s.\n"
                 "Skip %s free blocks. Their previous destination content will remain.%s",
                 source->path,destination->path,allocated,ranges,verify?"on":"off",skipped,
                 smart_family==DOLLY_ALLOCATION_PFS?"\nDeleted file data in free blocks is excluded.":
                 smart_family==DOLLY_ALLOCATION_SFS && start_of(&t->reader)!=t->target.start?
                     "\nBoth SFS roots will be updated for the destination position.":"");
    } else
        snprintf(reason,sizeof(reason),"%s\nSource: %.160s\nDestination: %.160s\n"
                 "Write %s sectors starting at LBA %s. Verification: %s.",
                 restore?"Restore image":"Sector copy",source->path,destination->path,b,a,
                 verify?"on":"off");
    if(!collect_mount_warnings(t,&warnings,0) || (!smart && !resize && !collect_mount_warnings(t,&warnings,1))) {
        problem=t->failure?t->failure:"Cannot collect warnings about mounted filesystems.";
        goto fail;
    }
    {
        size_t used=strlen(reason);
        snprintf(reason+used,sizeof(reason)-used,
                 "\nClicking on Proceed will irreversibly wipe data from %.120s."
                 "\nDestination filesystems will be taken offline automatically.%s",
                 destination->path,existing_volume || t->image.apple_template?"":" Back up the destination first.");
    }
    write_warning=dolly_warning_add(&warnings,resize?"Clone and resize plan":
                                    smart?"Smart Copy plan":"Overwrite destination",
                                    reason,"Proceed");
    if(!write_warning) {
        problem="Cannot collect destination overwrite warning.";
        goto fail;
    }
    if(t->image.apple_template || t->pfs_resize_plan.cleanup ||
       (plugin_requirements&DOLLY_PLUGIN_DELAY_WRITE_APPROVAL) ||
       (!existing_volume && (plugin_requirements&DOLLY_PLUGIN_DELAY_IF_UNCONFIRMED)))
        write_warning->delay_seconds=10u;
    if(!existing_volume && resize_family==DOLLY_ALLOCATION_PFS &&
       (t->pfs_resize_plan.report.issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY))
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
    if(!dolly_warnings_review(parent,&warnings)) {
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
       !live.capacity_valid || strcmp(live_name,t->device_name) ||
       live.block_count!=t->geometry.block_count || live.block_bytes!=t->geometry.block_bytes ||
       live.cylinders!=t->geometry.cylinders || live.heads!=t->geometry.heads ||
       live.sectors_per_track!=t->geometry.sectors_per_track) {
        problem="Media geometry or partition selection changed. Query and select it again.";
        goto fail;
    }
    if(whole_copy || whole_restore) {
        describe_partition_table(disk,live_table);
        if(strcmp(table,live_table)) {
            problem="Destination partition table changed during confirmation. Start again.";
            goto fail;
        }
    }
    if(!smart && !resize && !whole_copy && !whole_restore &&
       (!rdb_or_empty(disk,destination,"Destination",reason,sizeof(reason)) ||
       (!restore && !rdb_or_empty(&t->reader,source,"Source",reason,sizeof(reason))))) {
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
    /* The validation pass will read the full DOLY source, including its
     * last sector. Avoid indexing a large final part just to read its tail. */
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
    if(apple_format==DOLLY_APPLE_APM || dolly_apple_media_is_volume(apple_format)) {
        DollyAppleMedia checked;
        problem=check_shapeshifter_write(t,input,&checked);
        if(problem)goto fail;
        if(checked!=apple_format) {
            problem="The Macintosh layout changed during confirmation.";
            goto fail;
        }
        if(!smart_rdb_unchanged(disk)) {
            problem="The ShapeShifter destination RDB partition changed during confirmation.";
            goto fail;
        }
    }
    if(t->image.apple_template) {
        char checked[170];
        describe_import_target(locked_reader,t->target.start,t->target.length,checked);
        if(t->target_first_crc!=apple_first || t->target_last_crc!=apple_last ||
           strcmp(checked,apple_target)) {
            problem="Destination partition or filesystem changed during confirmation.";
            goto fail;
        }
    } else if(restore) {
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
    if(resize_family==DOLLY_ALLOCATION_PFS) {
        if(show_status)show_status("Preparing resized PFS/3 metadata...");
        const DollyPfs3ResizeInput pfs=native_pfs_resize_input(&t->reader,disk);
        problem=dolly_pfs3_restage_resize(&pfs,&t->pfs_resize_plan,&t->resized_extent);
        if(problem)goto fail;
        input=t->resized_extent;
    } else if(resize_family==DOLLY_ALLOCATION_SFS) {
        DollySfsResizeReport plan;
        if(show_status)show_status("Preparing resized SFS metadata...");
        if(sfs_direct) {
            uint32_t rechecked=0;
            problem=dolly_sfs_open_without_recycled(input,0,dolly_block_size(input),start_of(&t->reader),
                    t->target.start,t->target.length,t->reader.rdb_dos_type,(uint32_t)smart_block,
                    &plan,&rechecked,&t->resized_extent);
            if(!problem && rechecked!=sfs_released)problem="The SFS recycle-bin plan changed during confirmation.";
        } else if(t->sfs_working) {
            uint32_t rechecked=0;
            if(!sfs_working_file_disjoint(t,t->sfs_working_parent)) {
                problem="The SFS working image volume changed during confirmation.";
                goto fail;
            }
            problem=dolly_sfs_open_purged_source(input,t->sfs_working,0,start_of(&t->reader),
                    dolly_block_size(input),t->target.start,t->target.length,t->reader.rdb_dos_type,
                    (uint32_t)smart_block,&plan,&rechecked,&t->resized_extent);
            if(!problem && rechecked!=sfs_released)problem="The SFS working image changed during confirmation.";
        } else problem=dolly_sfs_open_resized_source(input,0,dolly_block_size(input),start_of(&t->reader),
                    t->target.start,t->target.length,t->reader.rdb_dos_type,(uint32_t)smart_block,
                    &t->resized_extent,&plan,NULL);
        if(problem)goto fail;
        if(plan.source_fingerprint!=t->sfs_resize_plan.source_fingerprint ||
           plan.staged_fingerprint!=t->sfs_resize_plan.staged_fingerprint) {
            problem="The SFS resize plan changed during confirmation.";
            goto fail;
        }
        input=t->resized_extent;
    } else if(resize) {
        if(show_status)show_status("Preparing resized filesystem metadata...");
        DollyPluginRequest request=plugin_resize_request(t,disk,input,(uint32_t)smart_block,
                                                         DOLLY_PLUGIN_STAGE);
        if(t->fs_plugin.segment) {
            DollyPluginResult result;
            if(t->sfs_working && !sfs_working_file_disjoint(t,t->sfs_working_parent)) {
                problem="The SFS working image volume changed during confirmation.";
                goto fail;
            }
            request.working_source=t->sfs_working;
            problem=dolly_amiga_plugin_call(&t->fs_plugin,&request,&result);
            if(!problem)t->resized_extent=result.view;
        } else {
            DollyFfsReport verified;
            problem=dolly_ofs_ffs_stage_resize(input,0,request.length,request.target_length,
                                  &t->resize_plan,&verified,&t->resized_extent);
            if(!problem)t->resize_plan=verified;
        }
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
           read_smart_copy_plan(&t->reader,disk,input,(uint32_t)smart_block,smart_family,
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
        t->smart_copy_block_bytes=checked.block_bytes;
        t->smart_copy_fingerprint=checked.metadata_fingerprint;
        if(!staged_plugin && smart_family==DOLLY_ALLOCATION_SFS) {
            uint32_t type=t->reader.rdb_dos_type;
            if(start_of(&t->reader)!=t->target.start) {
                DollyAllocationReport relocated;
                if(show_status)show_status("Staging both SFS roots...");
                problem=dolly_sfs_open_relocated_source(input,0,dolly_block_size(input),start_of(&t->reader),
                                            t->target.start,type,(uint32_t)smart_block,&t->resized_extent);
                if(problem)goto fail;
                check.index=0;
                problem=dolly_sfs_copy_plan(t->resized_extent,t->target.start,type,(uint32_t)smart_block,
                           &relocated,NULL,match_smart_range,&check,&t->smart_copy_fingerprint);
                if(problem)goto fail;
                if(check.index!=t->smart_range_count || relocated.occupied!=smart_report.used) {
                    problem="The staged SFS allocation differs from the confirmed copy plan.";
                    goto fail;
                }
                input=t->resized_extent;
            }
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
    if(restore?dolly_restore_transfer_init_prefix(&t->job,input,t->target.length,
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
        t->allocation_family=resize?resize_family:smart_family;
        if(resize && t->fs_plugin.segment) {
            /* Volume naming and mounting still use the native handlers. */
            const uint32_t type=t->target_partition_dos_type;
            if(type==UINT32_C(0x50465303) || type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))
                t->allocation_family=dolly_allocation_family(type);
        }
        if(t->image.is_dly)t->job.source_check_bytes=dolly_block_size(input);
        if(resume) {
            if(t->job.bytes!=resume->bytes ||
               !dolly_restore_transfer_set_resume(&t->job,resume->committed,resume->uncertain,
                   t->target.sector_bytes,read_resume_target,t->resume_scratch,batch)) {
                problem="Cannot initialize the checkpoint validation and replay.";
                goto fail;
            }
            t->may_have_written=resume->committed || resume->uncertain;
        }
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
    if(!preview_only && !problem && !t->failure && show_status)
        show_status("Cancelling transfer. Restoring source access...");
    if(!resize_preview_ready)dolly_warnings_clear(&warnings);
    dolly_block_close(locked_reader);
    if(!t->failure)t->failure=problem?"Transfer blocked.":"Transfer cancelled.";
    if(disk) {
        dolly_surface_close(disk);
        free(disk);
    }
    dolly_amiga_transfer_close(t);
    if(problem)dolly_amiga_role_request(parent,restore?"Dolly - Restore blocked":"Dolly - Copy blocked",
                                       problem,"OK",NULL,NULL);
    if(preview_only) {
        if(resize_preview_ready) {
            (void)dolly_warnings_review(parent,&warnings);
            dolly_warnings_clear(&warnings);
        } else {
            preview_transfer(parent,source,destination,smart,smart_progress);
        }
        t->failure=smart?"Smart Copy preview only for this layout.":"Resize analysis only for this layout.";
    }
    return 0;
}

int dolly_amiga_transfer_open(DollyAmigaTransfer *t,struct Window *parent,
                     const DollyEndpoint *source,const DollyEndpoint *destination,int restore,unsigned copy_mode,
                     DollyFfsProgress smart_progress,void (*show_status)(const char *)) {
    return open_transfer(t,parent,source,destination,restore,copy_mode,smart_progress,show_status,NULL);
}

int dolly_amiga_transfer_resume(DollyAmigaTransfer *t,struct Window *parent,
                     const DollyDlrpTransferResume *resume,void (*show_status)(const char *)) {
    return open_transfer(t,parent,&resume->source.endpoint,&resume->target.endpoint,
                         resume->restoring,0,NULL,show_status,resume);
}

void dolly_amiga_transfer_step(DollyAmigaTransfer *t) {
    DollyRestoreTransferState state=dolly_restore_transfer_step(&t->job,t->buffer,t->target.bounce_bytes);
    if(state==DOLLY_RESTORE_FINISHED && t->sfs_export) {
        t->failure=dolly_amiga_raw_output_close(&t->sfs_export,1);
        if(t->failure)t->job.state=DOLLY_RESTORE_WRITE_FAILED;
        return;
    }
    const int allocation_copy=t->job.ranges && t->allocation_family!=DOLLY_ALLOCATION_UNKNOWN;
    if(state==DOLLY_RESTORE_FINISHED && (t->resizing || allocation_copy || t->fs_plugin.plan) &&
       !t->failure) {
        DollyBlockSource *target=NULL;
        const char *error=NULL;
        const int readable=target_idle(t) &&
            dolly_block_open_backend(t->target.capacity,read_target,keep_reader,t,&target)==DOLLY_BLOCK_OK;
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
        } else if(allocation_copy) {
            error=readable?dolly_allocation_verify_copy(target,t->target.start,t->target.length,
                t->target_partition_dos_type,t->smart_copy_block_bytes,t->smart_copy_fingerprint):
                "Cannot read the destination to verify Smart Copy metadata.";
        } else if(t->allocation_family==DOLLY_ALLOCATION_PFS) {
            if(!readable || !dolly_pfs3_verify_staged_resize(target,t->target.start,t->target.length,
                                                            &t->pfs_resize_plan))
                error="Cannot verify resized PFS/3 metadata on the destination.";
        } else if(t->allocation_family==DOLLY_ALLOCATION_SFS) {
            if(!readable || dolly_sfs_verify_resize(target,t->target.start,t->target.length,
                                                     t->target_partition_dos_type,&t->sfs_resize_plan))
                error="Cannot verify resized SFS metadata on the destination.";
        } else if(!readable ||
                  !dolly_ofs_ffs_verify_resize(target,t->target.start,t->target.length,&t->resize_plan)) {
            error="Cannot verify resized filesystem metadata on the destination.";
        }
        dolly_block_close(target);
        if(error) {
            t->failure=error;
            t->job.state=DOLLY_RESTORE_WRITE_FAILED;
        }
    }
    if(state==DOLLY_RESTORE_READ_FAILED && !t->failure) {
        if(t->job.resume_target_failed)
            t->failure="Checkpoint destination differs or cannot be read. Resume did not write any sectors.";
        else if(t->job.resume_read && t->job.source_checked<t->job.source_check_bytes)
            t->failure="Checkpoint source validation failed. Resume did not write any sectors.";
        else if(t->job.source_checked<t->job.source_check_bytes) {
            uint32_t parts,part=dolly_amiga_restore_failed_part(&t->image,&parts);
            if(part) {
                snprintf(t->validation_failure,sizeof(t->validation_failure),
                         "IFF DOLY part %lu/%lu failed validation. No sectors were written.",
                         (unsigned long)part,(unsigned long)parts);
                t->failure=t->validation_failure;
            } else t->failure="IFF DOLY validation failed. No sectors were written.";
        } else t->failure=dolly_block_status_name(t->job.read_status);
    }
    else if(state==DOLLY_RESTORE_WRITE_FAILED && !t->failure) {
        switch(t->job.write_status) {
        case DOLLY_WRITE_REJECTED:t->failure="Write rejected before submission.";break;
        case DOLLY_WRITE_FLUSH_FAILED:t->failure="Destination flush failed.";break;
        case DOLLY_WRITE_VERIFY_FAILED:t->failure="Destination readback failed.";break;
        case DOLLY_WRITE_MISMATCH:t->failure="Destination readback differs.";break;
        default:t->failure="Destination write failed or was short.";break;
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
    if((width!=512u && width!=1024u) || width>t->target.bounce_bytes ||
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
           (width!=512u && (part->dos_type!=UINT32_C(0x53465300) || width!=1024u)))return 0;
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
            dolly_amiga_role_request(t->parent,"Dolly - Rename incomplete",
                "The copy completed. The destination name could not be updated safely.",
                "OK",NULL,NULL);
            return 0;
        }
        if(show_status)show_status(kind==DOLLY_CLONE_VOLUME_NAME?
                                   "Writing and verifying volume label...":
                                   "Writing and verifying RDB device name...");
        if(dolly_amiga_write_batch(&t->target,entry->offset-t->target.start,
                                  t->buffer,entry->bytes,1)!=DOLLY_WRITE_VERIFIED) {
            dolly_amiga_role_request(t->parent,"Dolly - Rename incomplete",
                "The copy completed. A destination metadata write failed verification. Inspect the destination before mounting it.",
                "OK",NULL,NULL);
            return 0;
        }
    }
    return 1;
changed:
    dolly_amiga_role_request(t->parent,"Dolly - Rename incomplete",
        "The copy completed. Dolly stopped renaming because the destination or DOS names changed.",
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
    const ULONG minimum=(type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))?0x00010117u:
                        type==UINT32_C(0x50465303)?0x00130002u:0u;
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
    DollyWarnings results={0};
    unsigned i;
    size_t written=0,buffer_bytes=512u;
    if(!count) {
        t->mount_skipped=1;
        dolly_amiga_role_request(t->parent,"Dolly - Destination volumes",
            "No complete supported volume was available for mounting.","OK",NULL,NULL);
        return;
    }
    /* Revalidation reads metadata only. Leave the transfer buffers' RAM
     * available to the filesystem handler, especially on Chip-only systems. */
    for(i=0;i<count;++i)
        if(candidates[i].root_bytes>buffer_bytes)buffer_bytes=candidates[i].root_bytes;
    buffer=malloc(buffer_bytes);
    details=malloc(2048);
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
        dolly_amiga_role_request(t->parent,"Dolly - Destination volumes",
            "Could not revalidate the destination or open the mounting resources.","OK",NULL,NULL);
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
    if(t->mount_skipped && dolly_warning_add(&results,"Destination mounting",details,"OK"))
        (void)dolly_warnings_review(t->parent,&results);
done:
    dolly_warnings_clear(&results);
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
    dolly_amiga_role_request(t->parent,"Dolly - Name review unavailable",
        "The copy completed. Dolly could not prepare the name review.", "OK",NULL,NULL);
    if(!reviewed) {
        dolly_warnings_clear(&warnings);
        if(dolly_warning_add(&warnings,"Transfer complete",summary,"OK"))
            (void)dolly_warnings_review(t->parent,&warnings);
    }
done:
    dolly_warnings_clear(&warnings);
    free(candidates);
    free(rdb);
    free(map);
    free(devices);
    free(volumes);
}
