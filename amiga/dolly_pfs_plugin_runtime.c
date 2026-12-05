#include "dolly_plugin_runtime.h"
#include "dolly_pfs3_resize.h"
#include "dolly_format.h"

#include <stdio.h>
#include <stdlib.h>

struct DollyPluginPlan {
    DollyPfs3ResizePlan resize;
    const char *problem;
    uint64_t copy_length,copy_from,copy_to;
    DollyPfs3RdbGeometry copy_target_rdb;
    uint32_t copy_fingerprint,copy_target_fingerprint;
    int staged;
};

static DollyPfs3RdbGeometry geometry(const DollyPluginRdbGeometry *rdb,uint64_t start) {
    /* LowCyl zero can import the stored geometry. That handler path
     * needs separate qualification before writing. */
    if(!rdb->low_cyl || rdb->block_bytes!=512u || rdb->sectors_per_block!=1u || rdb->sector_origin)
        return (DollyPfs3RdbGeometry){0};
    return (DollyPfs3RdbGeometry){start,rdb->heads,rdb->blocks_per_track,rdb->low_cyl,rdb->high_cyl};
}

static const char *copy_plan(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    const uint64_t length=request->length,from=request->source_disk_start,to=request->target_disk_start;
    if(!request->source || length!=request->target_length)
        return "PFS/3 Smart Copy needs equal-size partitions.";
    if(request->phase==DOLLY_PLUGIN_VERIFY) {
        if(!plan || !plan->staged || length!=plan->copy_length || from!=plan->copy_from ||
           to!=plan->copy_to || request->start!=to)
            return "Invalid PFS/3 Smart Copy verification request.";
        return dolly_allocation_verify_copy(request->source,request->start,length,request->dos_type,
                                             request->block_bytes,plan->copy_target_fingerprint);
    }
    const int staging=request->phase==DOLLY_PLUGIN_STAGE;
    if(!result || request->start || dolly_block_size(request->source)!=length || !request->range)
        return "PFS/3 Smart Copy requires a bounded partition reader and a range callback.";
    if(staging) {
        if(!plan || plan->staged || length!=plan->copy_length || from!=plan->copy_from || to!=plan->copy_to)
            return "The PFS/3 Smart Copy extent changed during confirmation.";
    } else if(request->phase!=DOLLY_PLUGIN_PLAN || plan) {
        return "Invalid PFS/3 Smart Copy planning request.";
    }
    DollyAllocationReport report;
    uint32_t fingerprint;
    const char *error=dolly_pfs3_copy_plan(request->source,request->start,request->length,
        &report,request->progress,request->range,request->context,&fingerprint);
    if(error)return error;
    const DollyPfs3RdbGeometry source_rdb=geometry(&request->source_rdb,from);
    const DollyPfs3RdbGeometry target_rdb=geometry(&request->target_rdb,to);
    if(staging) {
        if(fingerprint!=plan->copy_fingerprint)return "The PFS/3 allocation changed during confirmation.";
        if(target_rdb.heads!=plan->copy_target_rdb.heads ||
           target_rdb.blocks_per_track!=plan->copy_target_rdb.blocks_per_track ||
           target_rdb.low_cyl!=plan->copy_target_rdb.low_cyl ||
           target_rdb.high_cyl!=plan->copy_target_rdb.high_cyl)
            return "The PFS/3 destination RDB changed during confirmation.";
        plan->copy_target_fingerprint=fingerprint;
        error=dolly_pfs3_copy_geometry(request->source,&source_rdb,&target_rdb,
                                       &result->view,&plan->copy_target_fingerprint);
        if(error)return error;
        plan->staged=1;
    } else {
        error=dolly_pfs3_copy_geometry(request->source,&source_rdb,&target_rdb,NULL,NULL);
        if(error)return error;
        plan=calloc(1,sizeof(*plan));
        if(!plan)return "Not enough memory for the PFS/3 Smart Copy plan.";
        plan->copy_length=length;
        plan->copy_from=from;
        plan->copy_to=to;
        plan->copy_target_rdb=target_rdb;
        plan->copy_fingerprint=fingerprint;
        result->plan=plan;
    }
    result->blocks=report.blocks;
    result->allocated=report.occupied;
    result->ranges=report.copy_ranges;
    result->block_bytes=report.block_bytes;
    result->dos_type=request->dos_type;
    result->fingerprint=fingerprint;
    return NULL;
}

static int review_limits(const DollyPluginRequest *request,const DollyPfs3ResizeReport *report,
                         const char *problem) {
    if(!request->finding)return 1;
    if(!dolly_pfs3_review_resize_limits(report,report->allocation.blocks?NULL:problem,
                                       request->finding,request->context))return 0;
    return !problem || !report->allocation.blocks ||
           request->finding(request->context,"PFS/3 staging refused",problem);
}

static const char *review_write_plan(const DollyPluginRequest *request,const DollyPfs3ResizeInput *input,
    DollyPluginResult *result,const DollyPfs3ResizePlan *plan) {
    const DollyPfs3ResizeReport *report=&plan->report;
    if(report->issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY) {
        result->write_requirements|=DOLLY_PLUGIN_REQUIRE_READBACK|DOLLY_PLUGIN_DELAY_IF_UNCONFIRMED;
        if(request->finding && !dolly_pfs3_review_geometry_update(plan,&input->to,
                                                                  request->finding,request->context))
            return "Cannot collect the PFS/3 geometry update review.";
    }
    if(plan->cleanup)
        result->write_requirements|=DOLLY_PLUGIN_REQUIRE_READBACK|DOLLY_PLUGIN_DELAY_WRITE_APPROVAL;
    if(!request->finding)return NULL;
    char free_space[40],deleted[220]="",details[460];
    dolly_format_block_amount(free_space,report->destination_free,512u);
    if(plan->cleanup) {
        snprintf(deleted,sizeof(deleted),
                 "\nProceed permanently omits %lu deleted-file entries from the clone. "
                 "Other recoverable entries and the source recycle bin are preserved.",
                 (unsigned long)report->deleted_cleanup_candidates);
    } else if(report->deleted_reused) {
        snprintf(deleted,sizeof(deleted),"\nDeleted-file entries pointing to allocated data: %lu.",
                 (unsigned long)report->deleted_reused);
    }
    snprintf(details,sizeof(details),
             "Free in bitmap after resize: %s.\nBitmap pages: %lu to %lu. "
             "Reserved blocks acquired: %lu. Released: %lu.%s",
             free_space,(unsigned long)report->source_bitmap_pages,
             (unsigned long)report->destination_bitmap_pages,(unsigned long)report->additional_reserved_blocks,
             (unsigned long)report->released_reserved_blocks,deleted);
    return request->finding(request->context,"PFS/3 resize details",details)?NULL:
        "Cannot collect the PFS/3 resize review.";
}

static int writable_layout(const DollyPluginRequest *request) {
    return request->block_bytes==512u && request->reserved==2u &&
           request->source_sector_bytes==512u && request->target_sector_bytes==512u;
}

static const char *preview(const DollyPluginRequest *request,DollyPluginResult *result) {
    if(request->phase!=DOLLY_PLUGIN_PREVIEW || !request->source || !result)
        return "Invalid PFS/3 preview request.";
    if(writable_layout(request) &&
       request->source_rdb.block_bytes==request->target_rdb.block_bytes &&
       request->source_rdb.sectors_per_block==request->target_rdb.sectors_per_block) {
        const DollyPfs3ResizeInput input={.source=request->source,.start=request->start,
            .length=request->length,.target_length=request->target_length,
            .from=geometry(&request->source_rdb,request->source_disk_start),
            .to=geometry(&request->target_rdb,request->target_disk_start)};
        DollyPfs3ResizeReport report;
        const char *problem=dolly_pfs3_inspect_resize(&input,&report,request->progress);
        return review_limits(request,&report,problem)?NULL:"Cannot collect the PFS/3 resize preview.";
    }
    DollyAllocationReport report;
    const char *error=dolly_allocation_probe(request->source,request->start,request->length,request->dos_type,
        request->block_bytes,request->reserved,request->target_length,&report,request->progress);
    if(error || !request->finding)return error;
    char occupied[40],outside[40],details[400];
    dolly_format_block_amount(occupied,report.occupied,report.block_bytes);
    dolly_format_block_amount(outside,report.outside_destination,report.block_bytes);
    snprintf(details,sizeof(details),
        "Occupied blocks: %s. Outside the destination extent: %s.\n"
        "A writable PFS/3 resize requires matching RDB block settings, 512-byte sectors and blocks, "
        "and two reserved sectors.",
        occupied,outside);
    return request->finding(request->context,"PFS/3 resize limits",details)?NULL:
        "Cannot collect the PFS/3 resize preview.";
}

static const char *resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    const DollyPfs3ResizeInput input={.source=request->source,.start=request->start,
        .length=request->length,.target_length=request->target_length,
        .from=geometry(&request->source_rdb,request->source_disk_start),
        .to=geometry(&request->target_rdb,request->target_disk_start)};
    switch(request->phase) {
    case DOLLY_PLUGIN_PLAN:
    case DOLLY_PLUGIN_PREVIEW:
        if(!request->source || !result ||
           (request->operation==DOLLY_PLUGIN_GROW_SLOT && request->target_length<=request->length) ||
           (request->operation==DOLLY_PLUGIN_SHRINK_SLOT && request->target_length>=request->length))
            break;
        if(request->phase==DOLLY_PLUGIN_PREVIEW) {
            DollyPfs3ResizeReport report;
            const char *problem=dolly_pfs3_inspect_resize(&input,&report,request->progress);
            return review_limits(request,&report,problem)?NULL:"Cannot collect the PFS/3 resize preview.";
        }
        plan=calloc(1,sizeof(*plan));
        if(!plan)return "Not enough memory for the PFS/3 resize plan.";
        plan->problem=dolly_pfs3_plan_resize(&input,&plan->resize,request->progress);
        if(plan->resize.write_ready) {
            const char *error=review_write_plan(request,&input,result,&plan->resize);
            if(error) {
                free(plan);
                return error;
            }
        }
        result->write_ready=plan->resize.write_ready;
        result->plan=plan;
        return NULL;
    case DOLLY_PLUGIN_RENDER_PREVIEW:
        if(plan && !plan->staged)
            return review_limits(request,&plan->resize.report,plan->problem)?NULL:
                "Cannot collect the PFS/3 resize preview.";
        break;
    case DOLLY_PLUGIN_STAGE:
        if(plan && !plan->staged && request->source && result) {
            const char *error=dolly_pfs3_restage_resize(&input,&plan->resize,&result->view);
            if(!error)plan->staged=1;
            return error;
        }
        break;
    case DOLLY_PLUGIN_VERIFY:
        if(plan && plan->staged && request->source)
            return dolly_pfs3_verify_staged_resize(request->source,request->start,request->length,&plan->resize)?
                NULL:"Cannot verify resized PFS/3 metadata on the destination.";
        break;
    }
    return "Incomplete PFS/3 resize request.";
}

const char *dolly_pfs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) || (dolly_plugin_host && dolly_plugin_host!=services) || !request)
        return "Invalid PFS/3 plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=dolly_plugin_host;
    dolly_plugin_host=services;
    const char *error="Unsupported PFS/3 plugin operation.";
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(request->plan);
        previous=NULL;
        error=NULL;
    } else if(request->dos_type!=UINT32_C(0x50465303)) {
        error="Unsupported PFS/3 DosType.";
    } else if(request->operation==DOLLY_PLUGIN_PREVIEW_SLOT) {
        error=preview(request,result);
    } else if(request->block_bytes!=512u || request->reserved!=2u ||
              (request->phase!=DOLLY_PLUGIN_RENDER_PREVIEW && !writable_layout(request))) {
        error="PFS/3 requires 512-byte sectors and blocks and two reserved sectors.";
    } else if(request->operation==DOLLY_PLUGIN_COPY_SLOT) {
        error=copy_plan(request,result);
    } else if(request->operation==DOLLY_PLUGIN_GROW_SLOT || request->operation==DOLLY_PLUGIN_SHRINK_SLOT) {
        error=resize(request,result);
    }
    dolly_plugin_host=!error && result && result->view?services:previous;
    return error;
}
