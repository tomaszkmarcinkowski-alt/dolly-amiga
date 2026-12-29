#include "dolly_amiga_diagnostic_locale.h"
#include "dolly_amiga_surface_scan.h"
#include "dolly_amiga_operation_plugin.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_io_settings.h"
#include "dolly_read_salvage.h"
#include "dolly_amiga_destructive.h"
#include <intuition/intuition.h>
#include <proto/intuition.h>
#include "dolly_amiga_device_query.h"
#include "dolly_amiga_partition_scan.h"
#include "dolly_amiga_physical_catalog.h"
#include "dolly_amiga_source.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static void report_dma(DollyDmaStatus status,const char *message,void *user) {
    DollySurfaceScan *scan=user;
    switch(status) {
    case DOLLY_DMA_BAD_PROFILE: scan->failure=DOLLY_TEXT(DIAG_DMA_PROFILE);break;
    case DOLLY_DMA_OUTSIDE_MASK: scan->failure=DOLLY_TEXT(DIAG_DMA_MASK);break;
    case DOLLY_DMA_MISALIGNED: scan->failure=DOLLY_TEXT(DIAG_DMA_ALIGNMENT);break;
    case DOLLY_DMA_ADDRESS_OVERFLOW: scan->failure=DOLLY_TEXT(DIAG_DMA_OVERFLOW);break;
    case DOLLY_DMA_NO_COMPATIBLE_MEMORY: scan->failure=DOLLY_TEXT(DIAG_DMA_NO_RAM);break;
    default: scan->failure=message;break;
    }
}

void dolly_surface_close(DollySurfaceScan *scan) {
    dolly_amiga_diagnostics_release(&scan->scan_module);
    scan->scan_entry=0;
    if(scan->source)dolly_block_close(scan->source);
    free(scan->buffer);
    scan->source=NULL;
    scan->buffer=NULL;
    dolly_amiga_read_guard_close(&scan->mount_guard);
}

static void set_rdb_metadata(DollySurfaceScan *scan,const DollyNativePartition *part) {
    scan->is_rdb_partition=1;
    scan->rdb_overlaps_reserved=part->rdb_overlaps_reserved;
    scan->rdb_automount=part->rdb_automount;
    scan->rdb_size_block=part->fs_block_bytes;
    scan->rdb_sectors_per_block=part->sectors_per_block;
    scan->rdb_reserved_blocks=part->reserved_blocks;
    scan->rdb_preallocated_blocks=part->preallocated_blocks;
    scan->rdb_dos_type=part->dos_type;
    scan->rdb_heads=part->rdb_heads;
    scan->rdb_blocks_per_track=part->rdb_blocks_per_track;
    scan->rdb_sector_origin=part->rdb_sector_origin;
    scan->rdb_low_cyl=part->low_cyl;
    scan->rdb_high_cyl=part->high_cyl;
    scan->rdb_io=part->io_hints;
}

static int surface_open(DollySurfaceScan *scan,const DollyEndpoint *endpoint,
    struct Window *parent,DollyIoRole role,int configure,DollyWarnings *warnings,
    struct DollyAmigaWriteTarget *writer) {
    DollyPhysicalEntry device;
    DollyMediaGeometry geometry;
    DollyAmigaDeviceOptions opts;
    DollyIoHints hints={0},manual;
    DollyBlockStatus status;
    const char *tail=NULL;
    char name[112],size[40];
    ULONG logical_sector=0;
    uint64_t capacity,start=0,length=0;
    DollyOutsideRange policy=DOLLY_RANGE_STRICT;
    uint32_t transfer,batch_limit;
    int uae_ide,complete_rdb=0;
    dolly_surface_close(scan);
    dolly_surface_log_clear(&scan->log);
    memset(scan,0,sizeof(*scan));
    scan->failure="No validated device range.";
    if(endpoint->kind==DOLLY_ENDPOINT_LOGICAL) {
        if(!dolly_logical_extent(endpoint->path,&device,&start,&length,&logical_sector,NULL))
            return 0;
    } else {
        if(endpoint->kind!=DOLLY_ENDPOINT_UNIT && endpoint->kind!=DOLLY_ENDPOINT_PARTITION)
            return 0;
        tail=dolly_amiga_parse_unit(endpoint->path,device.driver,sizeof(device.driver),&device.unit);
        if(!tail)return 0;
    }
    manual=dolly_amiga_io_override(&device);
    if(!dolly_amiga_device_query(device.driver,device.unit,name,sizeof(name),
                                size,sizeof(size),&geometry,1,
                                scan->ata_identify,sizeof(scan->ata_identify)) ||
       !geometry.capacity_valid) {
        scan->failure="Cannot verify device geometry.";
        return 0;
    }
    uae_ide=strcmp(device.driver,"scsi.device")==0 &&
            (strncmp(name,"UAE-IDE ",8)==0 || strcmp(name,"UAE-IDE")==0);
    if(!dolly_media_supports_512(&geometry)) {
        scan->failure="Dolly requires 512-byte device sectors. The reported sector geometry is incompatible.";
        return 0;
    }
    capacity=geometry.block_count*geometry.block_bytes;
    if(endpoint->kind==DOLLY_ENDPOINT_UNIT)length=capacity;
    {
        DollyNativePartitionMap *map=malloc(sizeof(*map));
        int ok,found;
        unsigned i;
        if(!map) {
            scan->failure="Not enough memory for partition scan.";
            return 0;
        }
        found=dolly_amiga_partition_scan(device.driver,device.unit,&geometry,map);
        ok=endpoint->kind!=DOLLY_ENDPOINT_PARTITION;
        if(found && endpoint->kind==DOLLY_ENDPOINT_UNIT) {
            complete_rdb=map->format==DOLLY_NATIVE_PARTITION_RDB && map->count!=0 &&
                         !map->rdb_capacity_mismatch;
            for(i=0;i<map->count;++i) {
                if(map->parts[i].io_hints.present!=DOLLY_IO_ALL)complete_rdb=0;
                dolly_io_hints_merge(&hints,map->parts[i].io_hints);
            }
        } else if(found && endpoint->kind==DOLLY_ENDPOINT_LOGICAL &&
                  map->format==DOLLY_NATIVE_PARTITION_RDB) {
            DollyIoHints disk_hints={0};
            const DollyNativePartition *matched=NULL;
            unsigned matches=0;
            for(i=0;i<map->count;++i) {
                const DollyNativePartition *part=&map->parts[i];
                if(!part->outside_media && part->start_bytes==start && part->length_bytes==length) {
                    dolly_io_hints_merge(&disk_hints,part->io_hints);
                    matched=part;
                    ++matches;
                }
            }
            if(matches==1u)set_rdb_metadata(scan,matched);
            hints=disk_hints;
            complete_rdb=hints.present==DOLLY_IO_ALL;
        } else if(found && endpoint->kind==DOLLY_ENDPOINT_PARTITION &&
                  *tail && endpoint->partition<map->count) {
            const DollyNativePartition *part=&map->parts[endpoint->partition];
            hints=part->io_hints;
            complete_rdb=part->is_rdb && hints.present==DOLLY_IO_ALL;
            start=part->start_bytes;
            length=part->length_bytes;
            ok=strcmp(tail+3,part->label)==0 &&
               start==endpoint->partition_start_bytes &&
               length==endpoint->partition_length_bytes;
            if(ok && part->is_rdb)set_rdb_metadata(scan,part);
            if(ok && part->outside_media) {
                policy=endpoint->outside_range;
                ok=dolly_amiga_allow_outside_range() &&
                   endpoint->confirmed_capacity_bytes==capacity &&
                   (policy==DOLLY_RANGE_ZERO_FILL || policy==DOLLY_RANGE_AS_IS);
            }
        }
        free(map);
        if(!ok) {
            scan->failure="Partition changed. Query and select it again.";
            return 0;
        }
    }
    scan->failure="Invalid or unsupported scan extent.";
    if(!length || (logical_sector && logical_sector!=geometry.block_bytes) ||
       start>UINT64_MAX-length ||
       (policy==DOLLY_RANGE_STRICT && (start>capacity || length>capacity-start)) ||
       start%geometry.block_bytes || length%geometry.block_bytes)return 0;
    scan->sector_bytes=geometry.block_bytes;
    scan->first_lba=start/scan->sector_bytes;
    scan->total=length/scan->sector_bytes;
    scan->max_retries=dolly_amiga_retry_limit();
    if(configure && !dolly_amiga_scan_options(scan,parent,&geometry)) {
        scan->failure="Scan setup cancelled.";
        return 0;
    }
    start=scan->first_lba*scan->sector_bytes;
    length=scan->total*scan->sector_bytes;
    if(!complete_rdb) {
        char reason[310];
        snprintf(reason,sizeof(reason),
                "%s: %s / Unit %lu\n"
                "RDB I/O settings are missing or incomplete (Mask, MaxTransfer, BufMemType).\n"
                "Dolly will use conservative defaults for missing fields and apply your manual overrides.",
                role==DOLLY_IO_DESTINATION?"Destination":"Source",
                device.driver,(unsigned long)device.unit);
        DollyIoHints fallback={0x00fffffeu,DOLLY_IO_MEM_CHIP|DOLLY_IO_MEM_24BIT,
                               geometry.block_bytes>DOLLY_MEDIA_TRANSFER_BYTES?
                               geometry.block_bytes:DOLLY_MEDIA_TRANSFER_BYTES,DOLLY_IO_ALL};
        DollyWarning *warning=dolly_warning_add(warnings,
            role==DOLLY_IO_DESTINATION?"Destination I/O":"Source I/O",reason,"Continue");
        if(!warning) {
            scan->failure="Cannot collect I/O warning.";
            return 0;
        }
        warning->settings=endpoint;
        dolly_io_hints_override(&fallback,hints);
        hints=fallback;
    }
    dolly_io_hints_override(&hints,manual);
    if(hints.buffer_memory&DOLLY_IO_MEM_24BIT) {
        hints.mask&=0x00ffffffu;
    }
    scan->failure="Invalid I/O parameters. Review the I/O override.";
    if(!dolly_io_hints_valid(hints))return 0;
    batch_limit=scan->sector_bytes>DOLLY_MEDIA_TRANSFER_BYTES?
                scan->sector_bytes:DOLLY_MEDIA_TRANSFER_BYTES;
    transfer=hints.max_transfer<batch_limit?hints.max_transfer:batch_limit;
    transfer-=transfer%scan->sector_bytes;
    if(!transfer)return 0;
    scan->transfer_bytes=transfer;
    scan->buffer=malloc(transfer);
    if(!scan->buffer) {
        scan->failure="Not enough memory for scan buffer.";
        return 0;
    }
    memset(&opts,0,sizeof(opts));
    opts.retry_limit=configure?0u:scan->max_retries;
    opts.retry_count=configure?NULL:&scan->retries;
    opts.device_name=device.driver;
    opts.unit=device.unit;
    scan->outside_range=policy;
    opts.capacity_bytes=policy==DOLLY_RANGE_AS_IS && start+length>capacity?
                        start+length:capacity;
    opts.physical_block_bytes=scan->sector_bytes;
    opts.max_transfer_bytes=transfer;
    opts.dma_address_mask=hints.mask;
    opts.dma_alignment=dolly_io_alignment(hints.mask);
    opts.buffer_memory=hints.buffer_memory;
    opts.dma_profile_verified=1;
    opts.require_24bit_dma=(uint8_t)((hints.buffer_memory&DOLLY_IO_MEM_24BIT)!=0);
    opts.report_dma_problem=report_dma;
    opts.report_user=scan;
    opts.required_read_end=policy==DOLLY_RANGE_ZERO_FILL && start+length>capacity?
                           capacity:start+length;
    opts.verified_uae_ide=(uint8_t)uae_ide;
    opts.bypass_legacy_scsi_limit=(uint8_t)dolly_amiga_legacy_override();
    scan->failure=NULL;
    if(writer) {
        if((endpoint->kind!=DOLLY_ENDPOINT_UNIT &&
            (!scan->is_rdb_partition || scan->rdb_overlaps_reserved)) ||
           policy!=DOLLY_RANGE_STRICT) {
            scan->failure="A bounded writable RDB partition is required.";
            dolly_surface_close(scan);
            return 0;
        }
        opts.required_read_end=capacity;
        status=endpoint->kind==DOLLY_ENDPOINT_UNIT?
            dolly_amiga_open_whole_io(&opts,&scan->source,writer):
            dolly_amiga_open_partition_io(&opts,start,length,&scan->source,writer);
    } else status=dolly_amiga_open_device(&opts,&scan->source);
    if(status!=DOLLY_BLOCK_OK) {
        if(!scan->failure)
            scan->failure=status==DOLLY_BLOCK_EUNSUPPORTED?
                          DOLLY_TEXT(DIAG_LARGE_READ):
                          dolly_amiga_block_diagnostic(status);
        dolly_surface_close(scan);
        return 0;
    }
    strcpy(scan->source_path,endpoint->path);
    strcpy(scan->device_name,name);
    scan->geometry=geometry;
    scan->effective_io=hints;
    scan->device=device;
    return 1;
}

int dolly_surface_open(DollySurfaceScan *scan,const DollyEndpoint *endpoint,
                       struct Window *parent,DollyIoRole role,int configure,DollyWarnings *warnings) {
    return surface_open(scan,endpoint,parent,role,configure,warnings,NULL);
}

int dolly_surface_open_partition_io(DollySurfaceScan *scan,const DollyEndpoint *endpoint,
        struct Window *parent,DollyWarnings *warnings,struct DollyAmigaWriteTarget *writer) {
    return endpoint->kind==DOLLY_ENDPOINT_PARTITION && writer &&
           surface_open(scan,endpoint,parent,DOLLY_IO_DESTINATION,0,warnings,writer);
}

/* A whole-unit handle is for APM revalidation; its caller must narrow
 * the write target to the selected Apple_HFS extent before any write. */
int dolly_surface_open_hfs_io(DollySurfaceScan *scan,const DollyEndpoint *endpoint,
        struct Window *parent,DollyWarnings *warnings,struct DollyAmigaWriteTarget *writer) {
    return writer && (endpoint->kind==DOLLY_ENDPOINT_UNIT || endpoint->kind==DOLLY_ENDPOINT_PARTITION ||
                      endpoint->kind==DOLLY_ENDPOINT_LOGICAL) &&
           surface_open(scan,endpoint,parent,DOLLY_IO_DESTINATION,0,warnings,writer);
}

DollyBlockReadResult dolly_surface_read(DollySurfaceScan *scan,uint64_t offset,
                                       void *buffer,size_t bytes) {
    uint64_t capacity=scan->geometry.block_count*scan->sector_bytes;
    size_t readable=bytes;
    DollyBlockReadResult result={DOLLY_BLOCK_OK,0};
    if(!dolly_amiga_read_guard_check(scan->mount_guard)) {
        scan->failure="Source filesystem changed during read.";
        return (DollyBlockReadResult){DOLLY_BLOCK_EDEVICE,0};
    }
    if(scan->outside_range!=DOLLY_RANGE_ZERO_FILL)
        return dolly_block_read(scan->source,offset,buffer,bytes);
    if(offset>=capacity)readable=0;
    else if(bytes>capacity-offset)readable=(size_t)(capacity-offset);
    if(readable) {
        result=dolly_block_read(scan->source,offset,buffer,readable);
        if(result.status!=DOLLY_BLOCK_OK || result.bytes_read!=readable)return result;
    }
    memset((unsigned char *)buffer+readable,0,bytes-readable);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static DollyBlockReadResult salvage_read(void *context,uint64_t offset,void *buffer,size_t bytes) {
    return dolly_surface_read(context,offset,buffer,bytes);
}
static void salvage_zero(void *context,uint64_t offset,DollyBlockStatus status) {
    DollySurfaceScan *scan=context;
    if(scan->errors!=UINT32_MAX)++scan->errors;
    dolly_surface_log_add(&scan->log,DOLLY_SURFACE_ZERO_FILLED,
                          offset/scan->sector_bytes,1,status);
}
DollyBlockReadResult dolly_surface_payload_read(DollySurfaceScan *scan,uint64_t offset,
                                               void *buffer,size_t bytes) {
    if(!scan->salvage_enabled)return dolly_surface_read(scan,offset,buffer,bytes);
    return dolly_read_salvage(salvage_read,scan,offset,buffer,bytes,
                             scan->sector_bytes,salvage_zero);
}

int dolly_surface_scan_open(DollySurfaceScan *scan,const DollyEndpoint *source,
                            struct Window *parent,DollyWarnings *warnings) {
    BPTR segment;
    uint32_t entry;
    const char *failure=dolly_amiga_diagnostics_acquire(&segment,&entry);
    if(failure) {
        dolly_surface_close(scan);
        dolly_surface_log_clear(&scan->log);
        memset(scan,0,sizeof(*scan));
        scan->failure=failure;
        return 0;
    }
    if(!dolly_surface_open(scan,source,parent,DOLLY_IO_SOURCE,1,warnings)) {
        dolly_amiga_diagnostics_release(&segment);
        return 0;
    }
    scan->scan_module=segment;
    scan->scan_entry=entry;
    return 1;
}

static DollyBlockStatus surface_read_step(void *context,uint64_t lba,uint32_t count) {
    DollySurfaceScan *scan=context;
    if(!scan->sector_bytes || !count || lba<scan->first_lba ||
       lba-scan->first_lba>=scan->total || count>scan->total-(lba-scan->first_lba) ||
       count>scan->transfer_bytes/scan->sector_bytes ||
       lba>UINT64_MAX/scan->sector_bytes)
        return DOLLY_BLOCK_ERANGE;
    const size_t bytes=(size_t)count*scan->sector_bytes;
    const DollyBlockReadResult r=dolly_surface_read(scan,lba*scan->sector_bytes,scan->buffer,bytes);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read!=bytes?DOLLY_BLOCK_ESHORT:r.status;
}

static void surface_event_step(void *context,DollySurfaceEventKind kind,uint64_t lba,
                               uint32_t count,DollyBlockStatus status) {
    DollySurfaceScan *scan=context;
    dolly_surface_log_add(&scan->log,kind,lba,count,status);
}

void dolly_surface_step(DollySurfaceScan *scan) {
    if(!scan->source || scan->failure || scan->processed>=scan->total)return;
    DollySurfaceWork w={
        .first_lba=scan->first_lba,.total=scan->total,.device_end=scan->geometry.block_count,
        .processed=scan->processed,.batch=scan->transfer_bytes/scan->sector_bytes,
        .fallback=scan->fallback,.errors=scan->errors,.retries=scan->retries,
        .retry_pending=scan->retry_pending,.max_retries=scan->max_retries,
        .outside_zero_fill=scan->outside_range==DOLLY_RANGE_ZERO_FILL
    };
    const DollySurfaceStep call={&w,scan,surface_read_step,surface_event_step};
    if(!dolly_amiga_operation_call(scan->scan_module,scan->scan_entry,DOLLY_SURFACE_SCAN_STEP,&call,NULL)) {
        scan->failure=DOLLY_TEXT(DIAG_SCAN_PLUGIN);
        return;
    }
    scan->processed=w.processed;
    scan->fallback=w.fallback;
    scan->errors=w.errors;
    scan->retries=w.retries;
    scan->retry_pending=w.retry_pending;
    if(w.failure!=DOLLY_BLOCK_OK && !scan->failure)
        scan->failure=dolly_amiga_block_diagnostic(w.failure);
}
