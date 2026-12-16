#include "dolly_sfs_relocation_preview.h"
#include "dolly_sfs_live_census.h"
#include <stdio.h>

static int preview_result(const DollyPluginRequest *r,const char *label,const char *details) {
    return !r->finding || r->finding(r->context,label,details);
}

const char *dolly_sfs_relocation_preview_request(const DollyPluginRequest *r,DollyPluginResult *out) {
    if(out)*out=(DollyPluginResult){0};
    if(!r || !out || r->operation!=DOLLY_PLUGIN_PREVIEW_SLOT ||
       r->phase!=DOLLY_PLUGIN_PREVIEW || r->plan || r->working_source ||
       r->recovery_choice || r->range)
        return "SFS relocation preview accepts only a standalone read-only PREVIEW request.";
    if(!r->source || r->source_sector_bytes!=512u || r->target_sector_bytes!=512u ||
       r->block_bytes!=512u || (r->dos_type!=0x53465300u && r->dos_type!=0x53465302u) ||
       r->source_rdb.preallocated_blocks || r->target_rdb.preallocated_blocks ||
       r->reserved<2u || r->target_length>=r->length)
        return "SFS relocation preview requires smaller SFS/0 or SFS/2 geometry with 512-byte blocks and no preallocation.";
    const DollyVetLayout layout={r->start,r->length,r->block_bytes,r->reserved,r->dos_type};
    DollySfsResizeReport report={0};
    DollySfsShrinkStamp stamp;
    unsigned moves=0;
    if(r->progress)r->progress(0);
    const char *why=dolly_sfs_plan_census_shrink(r->source,&layout,r->source_disk_start,
                         r->target_disk_start,r->target_length,NULL,&stamp,&report,&moves);
    if(why)return why;
    char details[210];
    snprintf(details,sizeof(details),
             "Verified %lu target blocks, %u whole extents to move; bitmap starts at block %lu. Source unchanged. No write operation is available.",
             (unsigned long)report.allocation.blocks,moves,(unsigned long)report.destination_bitmap_block);
    if(!preview_result(r,"SFS smaller-target read-only preview",details))
        return "SFS relocation preview could not deliver its findings.";
    out->blocks=report.allocation.blocks;out->allocated=report.allocation.occupied;
    out->ranges=moves;out->block_bytes=r->block_bytes;out->dos_type=r->dos_type;
    if(r->progress)r->progress(100);
    return NULL;
}
