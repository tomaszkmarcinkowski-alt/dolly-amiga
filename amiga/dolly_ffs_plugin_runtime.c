#include "dolly_plugin_runtime.h"
#include "dolly_ofs_ffs.h"
#include "dolly_ffs_findings.h"
#include "dolly_format.h"
#include <stdio.h>
#include <stdlib.h>

struct DollyPluginPlan {
    DollyFfsReport report;
    int geometry_writable,write_ready,staged;
};

static const char *copy_plan(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyFfsReport report;
    if(request->phase!=DOLLY_PLUGIN_PLAN || !request->source || !result)
        return "Invalid OFS/FFS Smart Copy request.";
    const char *error=dolly_ffs_copy_plan(request->source,request->start,request->length,
        request->block_bytes,request->reserved,request->dos_type,&report,request->progress,
        request->range,request->context);
    if(!error) {
        result->blocks=report.blocks;
        result->allocated=report.used;
        result->ranges=report.copy_runs;
        result->block_bytes=report.block_bytes;
        result->dos_type=report.dos_type;
    }
    return error;
}

static int writable_geometry(const DollyPluginRequest *request) {
    return dolly_ffs_writable_block_size(request->block_bytes) && request->source_sector_bytes==512u &&
           request->target_sector_bytes==512u &&
           !request->source_rdb.preallocated_blocks && !request->target_rdb.preallocated_blocks &&
           !request->source_rdb.sector_origin && !request->target_rdb.sector_origin;
}

static int writable_variant(uint32_t type) {
    return (type&UINT32_C(0xfffffff8))==UINT32_C(0x444f5300);
}

static int review_resize(const DollyPluginRequest *request,const DollyFfsReport *report,
                         int geometry_writable) {
    return (geometry_writable || request->finding(request->context,"FFS resize geometry",
            "FFS resize requires 512-byte sectors, 512 to 4096-byte filesystem blocks, zero sector origin and "
            "no preallocated end blocks on either partition. This is a read-only preview.")) &&
           dolly_ffs_review_preview(report,request->finding,request->context);
}

/* Root/bitmap reconstruction alone is the pre-existing resize path.
 * This grant is only required for the new occupied-block moves. */
static int moves_occupied_blocks(const DollyFfsReport *r) {
    return r->shrink_payload_blocks || r->shrink_file_list_blocks || r->shrink_file_headers ||
           r->shrink_directory_headers || r->shrink_auxiliary_blocks;
}

static const char *analyze_resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!result || !request->source)return "Incomplete OFS/FFS resize request.";
    DollyFfsReport report;
    const char *error=dolly_ffs_plan_resize(request->source,request->start,request->length,
        request->block_bytes,request->reserved,request->dos_type,request->target_length,&report,request->progress);
    if(error)return error;
    const int geometry_writable=writable_geometry(request);
    if(request->phase==DOLLY_PLUGIN_PREVIEW) {
        if(request->finding && !review_resize(request,&report,geometry_writable))
            return "Cannot collect the FFS analysis results.";
        return NULL;
    }
    const int relocation=moves_occupied_blocks(&report);
    const int ready=geometry_writable && dolly_ofs_ffs_resize_ready(&report) &&
                    (!relocation || request->recovery_choice==DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS);
    if(ready && request->finding &&
       !dolly_ffs_review_relocation(&report,request->finding,request->context))
        return "Cannot collect the FFS bitmap relocation finding.";
    DollyPluginPlan *plan=calloc(1,sizeof(*plan));
    if(!plan)return "Not enough memory for the OFS/FFS resize plan.";
    plan->report=report;
    plan->geometry_writable=geometry_writable;
    plan->write_ready=ready;
    result->plan=plan;
    result->write_ready=ready;
    if(ready && relocation)
        result->write_requirements|=DOLLY_PLUGIN_REQUIRE_READBACK | DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK;
    if(ready) {
        char root[21];
        dolly_format_decimal(root,report.grow_added_blocks?report.grow_root_block:report.shrink_root_block);
        snprintf(result->plan_details,sizeof(result->plan_details),"New root: %s.",root);
    }
    return NULL;
}

static const char *resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(plan);
        return NULL;
    }
    if(!writable_variant(request->dos_type))
        return "Invalid OFS/FFS resize request.";
    switch(request->phase) {
    case DOLLY_PLUGIN_PLAN:
    case DOLLY_PLUGIN_PREVIEW:
        if(!request->source ||
           (request->operation==DOLLY_PLUGIN_GROW_SLOT && request->target_length<=request->length) ||
           (request->operation==DOLLY_PLUGIN_SHRINK_SLOT && request->target_length>=request->length))
            break;
        return analyze_resize(request,result);
    case DOLLY_PLUGIN_RENDER_PREVIEW:
        if(plan && !plan->staged && request->finding && plan->report.dos_type==request->dos_type)
            return review_resize(request,&plan->report,plan->geometry_writable)?
                NULL:"Cannot collect the FFS analysis results.";
        break;
    case DOLLY_PLUGIN_STAGE:
        if(plan && plan->write_ready && !plan->staged && result && request->source &&
           plan->report.dos_type==request->dos_type && plan->report.block_bytes==request->block_bytes &&
           (!moves_occupied_blocks(&plan->report) || request->recovery_choice==DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS) &&
           request->length==plan->report.blocks*request->block_bytes &&
           request->target_length==plan->report.target_blocks*request->block_bytes &&
           writable_geometry(request)) {
            DollyFfsReport verified;
            const char *error=dolly_ofs_ffs_stage_resize(request->source,request->start,request->length,
                request->target_length,&plan->report,&verified,&result->view);
            if(!error) {
                plan->report=verified;
                plan->staged=1;
            }
            return error;
        }
        break;
    case DOLLY_PLUGIN_VERIFY:
        if(plan && plan->staged && request->source && plan->report.dos_type==request->dos_type &&
           plan->report.block_bytes==request->block_bytes &&
           writable_geometry(request))
            return dolly_ofs_ffs_verify_resize(request->source,request->start,request->length,
                &plan->report)?NULL:"Cannot verify resized FFS metadata.";
        break;
    }
    return "Incomplete OFS/FFS resize request.";
}

/* A loaded plan is opaque to Dolly. A staged view keeps these imports
 * bound until the host closes the view and releases the plan. */
const char *dolly_ffs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) ||
       (dolly_plugin_host && dolly_plugin_host!=services) || !request)
        return "Invalid OFS/FFS plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=dolly_plugin_host;
    dolly_plugin_host=services;
    const char *error="Unsupported OFS/FFS plugin operation.";
    switch(request->operation) {
    case DOLLY_PLUGIN_PREVIEW_SLOT:
        if(request->phase==DOLLY_PLUGIN_PREVIEW &&
           writable_variant(request->dos_type))
            error=analyze_resize(request,result);
        break;
    case DOLLY_PLUGIN_COPY_SLOT:
        error=copy_plan(request,result);
        break;
    case DOLLY_PLUGIN_GROW_SLOT:
    case DOLLY_PLUGIN_SHRINK_SLOT:
        error=resize(request,result);
        break;
    }
    if(!error && ((result && result->view) || request->phase==DOLLY_PLUGIN_RELEASE))
        previous=result && result->view?services:NULL;
    dolly_plugin_host=previous;
    return error;
}
