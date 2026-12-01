#include "dolly_plugin_runtime.h"
#include "dolly_allocation_probe.h"

#include <stdlib.h>

struct DollyPluginPlan {
    uint64_t from,to,length;
    uint32_t dos_type,block_bytes,source_fingerprint,target_fingerprint;
    int staged;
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

const char *dolly_sfs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) || (dolly_plugin_host && dolly_plugin_host!=services) ||
       !request || request->operation!=DOLLY_PLUGIN_COPY_SLOT)
        return "Invalid SFS plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=dolly_plugin_host;
    dolly_plugin_host=services;
    const char *error=smart_copy(request,result);
    if(!error && result && result->view)previous=services;
    if(request->phase==DOLLY_PLUGIN_RELEASE)previous=NULL;
    dolly_plugin_host=previous;
    return error;
}
