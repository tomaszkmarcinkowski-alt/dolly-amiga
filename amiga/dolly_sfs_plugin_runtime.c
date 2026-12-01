#include "dolly_plugin_runtime.h"
#include "dolly_allocation_probe.h"

#include "dolly_format.h"

#include <stdio.h>
#include <stdlib.h>

struct DollyPluginPlan {
    uint64_t from,to,length,target_length;
    uint32_t dos_type,block_bytes,source_fingerprint,target_fingerprint;
    int staged;
    DollySfsResizeReport resize;
    const char *resize_problem;
};

static const char *smart_copy(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(plan);
        return NULL;
    }
    const uint32_t type=request->dos_type,width=request->block_bytes;
    const uint64_t from=request->source_disk_start,to=request->target_disk_start,length=request->length;
    if(!request->source || (type!=UINT32_C(0x53465300) && type!=UINT32_C(0x53465302)) ||
       (width!=512u && (type!=UINT32_C(0x53465300) || width!=1024u)) ||
       request->source_sector_bytes!=512u || request->target_sector_bytes!=512u ||
       length!=request->target_length)
        return "Unsupported SFS Smart Copy geometry.";

    if(request->phase==DOLLY_PLUGIN_VERIFY) {
        if(!plan || !plan->staged || type!=plan->dos_type || width!=plan->block_bytes ||
           length!=plan->length || from!=plan->from || to!=plan->to || request->start!=to)
            return "Invalid SFS Smart Copy verification request.";
        return dolly_allocation_verify_copy(request->source,request->start,length,type,width,
                                             plan->target_fingerprint);
    }
    if(!result || request->start || dolly_block_size(request->source)!=length || !request->range)
        return "SFS Smart Copy requires a bounded partition reader and a range callback.";
    const int staging=request->phase==DOLLY_PLUGIN_STAGE;
    if(staging) {
        if(!plan || plan->staged || from!=plan->from || to!=plan->to || length!=plan->length ||
           type!=plan->dos_type || width!=plan->block_bytes)
            return "The SFS Smart Copy extent changed during confirmation.";
    } else if(request->phase!=DOLLY_PLUGIN_PLAN || plan) {
        return "Invalid SFS Smart Copy planning request.";
    }

    DollyAllocationReport report;
    uint32_t fingerprint;
    const int relocating=staging && from!=to;
    const char *error=dolly_sfs_copy_plan(request->source,from,type,width,&report,request->progress,
        relocating?NULL:request->range,request->context,&fingerprint);
    if(error)return error;

    if(staging) {
        if(fingerprint!=plan->source_fingerprint)
            return "The SFS allocation metadata changed during confirmation.";
        uint32_t target_fingerprint=fingerprint;
        if(relocating) {
            DollyBlockSource *view=NULL;
            DollyAllocationReport moved;
            error=dolly_sfs_open_relocated_source(request->source,0,length,from,to,type,width,&view);
            if(!error)
                error=dolly_sfs_copy_plan(view,to,type,width,&moved,NULL,request->range,
                                           request->context,&target_fingerprint);
            if(!error && (moved.blocks!=report.blocks || moved.occupied!=report.occupied ||
                          moved.copy_ranges!=report.copy_ranges))
                error="The staged SFS allocation differs from the confirmed copy plan.";
            if(error) {
                dolly_block_close(view);
                return error;
            }
            result->view=view;
        }
        plan->target_fingerprint=target_fingerprint;
        plan->staged=1;
    } else {
        plan=calloc(1,sizeof(*plan));
        if(!plan)return "Not enough memory for the SFS Smart Copy plan.";
        *plan=(DollyPluginPlan){.from=from,.to=to,.length=length,.dos_type=type,
            .block_bytes=width,.source_fingerprint=fingerprint};
        result->plan=plan;
    }
    result->blocks=report.blocks;
    result->allocated=report.occupied;
    result->ranges=report.copy_ranges;
    result->block_bytes=report.block_bytes;
    result->dos_type=type;
    result->fingerprint=fingerprint;
    return NULL;
}

static int review_resize(const DollyPluginRequest *request,const DollySfsResizeReport *report,
                         const char *problem) {
    if(!request->finding)return 1;
    if(problem && !request->finding(request->context,"SFS resize blocked",problem))return 0;
    const uint32_t width=request->block_bytes;
    char details[460];
    if(!problem) {
        char free_space[40];
        dolly_format_block_amount(free_space,report->allocation.blocks-report->allocation.occupied,width);
        snprintf(details,sizeof(details),
                 "Free after resize: %s.\nBitmap pages: %lu to %lu. Start block: %lu to %lu.",
                 free_space,(unsigned long)report->source_bitmap_pages,
                 (unsigned long)report->destination_bitmap_pages,(unsigned long)report->source_bitmap_block,
                 (unsigned long)report->destination_bitmap_block);
        if(!request->finding(request->context,"SFS resize details",details))return 0;
    }
    if(!report->recycled_files)return 1;
    char allocated[40];
    dolly_format_block_amount(allocated,report->recycled_blocks,width);
    if(report->recycled_tail_verified && report->placement_minimum &&
       report->placement_minimum_without_recycled) {
        char tail[40],current[40],smaller[40];
        dolly_format_block_amount(tail,report->recycled_tail_blocks,width);
        dolly_format_block_amount(current,report->placement_minimum,width);
        dolly_format_block_amount(smaller,report->placement_minimum_without_recycled,width);
        snprintf(details,sizeof(details),
                 "Recycle bin: %lu files, %s allocated. Verified recycled file data beyond the new boundary: %s.\n"
                 "Minimum by block placement: %s with the bin intact, %s without its file data.",
                 (unsigned long)report->recycled_files,allocated,tail,current,smaller);
    } else {
        snprintf(details,sizeof(details),"Recycle bin: %lu files, %s allocated.%s",
                 (unsigned long)report->recycled_files,allocated,problem?
                 " Recycled data beyond the new boundary could not be fully verified.":
                 " The selected size fits with the recycle bin intact.");
    }
    return request->finding(request->context,"SFS recycle bin",details);
}

static const char *resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(plan);
        return NULL;
    }
    const uint32_t type=request->dos_type,width=request->block_bytes;
    const uint64_t from=request->source_disk_start,to=request->target_disk_start,length=request->length;
    const uint64_t target_length=request->target_length;
    if((type!=UINT32_C(0x53465300) && type!=UINT32_C(0x53465302)) ||
       (width!=512u && (type!=UINT32_C(0x53465300) || width!=1024u)))
        return "Unsupported SFS resize block size or DosType.";
    if(request->phase==DOLLY_PLUGIN_RENDER_PREVIEW) {
        if(!plan || width!=plan->block_bytes || type!=plan->dos_type)
            return "Invalid SFS resize preview request.";
        return review_resize(request,&plan->resize,plan->resize_problem)?NULL:
            "Cannot collect the SFS resize preview.";
    }
    if(!request->source || request->source_sector_bytes!=512u || request->target_sector_bytes!=512u ||
       (type==UINT32_C(0x53465302) &&
        (request->source_rdb.preallocated_blocks>1u || request->target_rdb.preallocated_blocks>1u)))
        return "SFS resize requires 512-byte sectors. SFS/2 allows at most one preallocated end block.";
    if(request->phase==DOLLY_PLUGIN_VERIFY) {
        if(!plan || !plan->staged || type!=plan->dos_type || width!=plan->block_bytes ||
           from!=plan->from || to!=plan->to || request->start!=to ||
           length!=plan->target_length || target_length!=length)
            return "Invalid SFS resize verification request.";
        return dolly_sfs_verify_resize(request->source,request->start,length,type,&plan->resize);
    }
    if(!result || (request->operation==DOLLY_PLUGIN_GROW_SLOT && target_length<=length) ||
       (request->operation==DOLLY_PLUGIN_SHRINK_SLOT && target_length>=length))
        return "Invalid SFS resize direction.";
    if(request->phase==DOLLY_PLUGIN_STAGE) {
        if(!plan || plan->staged || plan->resize_problem || from!=plan->from || to!=plan->to ||
           length!=plan->length || target_length!=plan->target_length ||
           type!=plan->dos_type || width!=plan->block_bytes)
            return "The SFS resize extent changed during confirmation.";
        DollySfsResizeReport checked;
        const char *error=dolly_sfs_open_resized_source(request->source,request->start,length,from,to,
            target_length,type,width,&result->view,&checked,NULL);
        if(error)return error;
        if(checked.source_fingerprint!=plan->resize.source_fingerprint ||
           checked.staged_fingerprint!=plan->resize.staged_fingerprint) {
            dolly_block_close(result->view);
            result->view=NULL;
            return "The SFS resize plan changed during confirmation.";
        }
        plan->staged=1;
        return NULL;
    }
    if(plan || (request->phase!=DOLLY_PLUGIN_PLAN && request->phase!=DOLLY_PLUGIN_PREVIEW))
        return "Invalid SFS resize planning request.";
    DollySfsResizeReport report;
    DollyBlockSource *view=NULL;
    const char *problem=dolly_sfs_open_resized_source(request->source,request->start,length,from,to,
        target_length,type,width,&view,&report,request->progress);
    dolly_block_close(view);
    if(request->phase==DOLLY_PLUGIN_PREVIEW)
        return review_resize(request,&report,problem)?NULL:"Cannot collect the SFS resize preview.";
    if(!problem && !review_resize(request,&report,NULL))
        return "Cannot collect the SFS resize plan.";
    plan=calloc(1,sizeof(*plan));
    if(!plan)return "Not enough memory for the SFS resize plan.";
    *plan=(DollyPluginPlan){.from=from,.to=to,.length=length,.target_length=target_length,
        .dos_type=type,.block_bytes=width,.resize=report,.resize_problem=problem};
    result->plan=plan;
    result->write_ready=problem==NULL;
    if(problem && dolly_sfs_resize_can_try_recycle(&report,target_length,width))
        result->recovery=DOLLY_PLUGIN_RECOVERY_SFS_RECYCLE_BIN;
    return NULL;
}

const char *dolly_sfs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) || (dolly_plugin_host && dolly_plugin_host!=services) ||
       !request || request->operation<DOLLY_PLUGIN_COPY_SLOT || request->operation>DOLLY_PLUGIN_SHRINK_SLOT)
        return "Invalid SFS plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=dolly_plugin_host;
    dolly_plugin_host=services;
    const char *error=request->operation==DOLLY_PLUGIN_COPY_SLOT?
        smart_copy(request,result):resize(request,result);
    if(!error && result && result->view)previous=services;
    if(request->phase==DOLLY_PLUGIN_RELEASE)previous=NULL;
    dolly_plugin_host=previous;
    return error;
}
