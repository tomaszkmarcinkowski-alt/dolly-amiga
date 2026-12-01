#include "dolly_plugin_runtime.h"
#include "dolly_allocation_probe.h"

const char *dolly_pfs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) || dolly_plugin_host || !request || !result ||
       request->operation!=DOLLY_PLUGIN_COPY_SLOT || request->phase!=DOLLY_PLUGIN_PLAN ||
       !request->source || request->dos_type!=UINT32_C(0x50465303))
        return "Invalid PFS/3 Smart Copy request.";
    *result=(DollyPluginResult){0};
    if(request->block_bytes!=512u || request->reserved!=2u ||
       request->source_sector_bytes!=512u || request->target_sector_bytes!=512u ||
       request->length!=request->target_length)
        return "PFS/3 Smart Copy needs equal-size partitions with 512-byte sectors and blocks and two reserved sectors.";

    DollyAllocationReport report;
    uint32_t fingerprint;
    dolly_plugin_host=services;
    const char *error=dolly_pfs3_copy_plan(request->source,request->start,request->length,
        &report,request->progress,request->range,request->context,&fingerprint);
    dolly_plugin_host=NULL;
    if(!error) {
        result->blocks=report.blocks;
        result->allocated=report.occupied;
        result->ranges=report.copy_ranges;
        result->block_bytes=report.block_bytes;
        result->dos_type=request->dos_type;
        result->fingerprint=fingerprint;
    }
    return error;
}
