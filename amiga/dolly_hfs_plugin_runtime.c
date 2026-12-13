#include "dolly_hfs_plugin.h"
#include "dolly_hfs_plus.h"
#include "dolly_plugin_runtime.h"
#include <stdio.h>

static DollyBlockSource *active_view;

int dolly_hfs_plugin_entry(const DollyOperationHost *host,uint32_t action,
                           const DollyHfsPluginRequest *r) {
    if(!host || host->size!=sizeof(*host) || !dolly_plugin_host_compatible(host->common) ||
       !r || r->size!=sizeof(*r) || !r->result)return 0;
    DollyHfsPluginResult *out=r->result;
    *out=(DollyHfsPluginResult){.audit_status=DOLLY_HFS_AUDIT_INVALID_SPAN};
    if(action==DOLLY_HFS_OP_CLOSE_VIEW) {
        if(!active_view || r->close_view!=active_view || dolly_plugin_host!=host->common)
            return 0;
        dolly_block_close(active_view);
        active_view=NULL;
        dolly_plugin_host=NULL;
        return 1;
    }
    const int has_view=active_view!=NULL;
    if(has_view && (dolly_plugin_host!=host->common ||
                    (action!=DOLLY_HFS_OP_AUDIT && action!=DOLLY_HFS_OP_MAC_VERSION)))return 0;
    dolly_plugin_host=host->common;
    const int lists_omissions=action==DOLLY_HFS_OP_STANDARD_PLAN || action==DOLLY_HFS_OP_PLAN_OMISSIONS;
    if(lists_omissions && r->omissions)r->omissions->count=0;
    const uint64_t capacity=dolly_block_size(r->source);
    const char *why=NULL;
    if(!r->source || !r->bytes || r->start>capacity || r->bytes>capacity-r->start) {
        why="Invalid bounded HFS source.";
        goto done;
    }
    switch(action) {
    case DOLLY_HFS_OP_PROBE:
        out->media=dolly_apple_media_probe(r->source,r->start,r->bytes);
        break;
    case DOLLY_HFS_OP_MAC_VERSION:
        out->media=dolly_apple_media_probe(r->source,r->start,r->bytes);
        out->mac_system=dolly_mac_system_probe(r->source,r->start,r->bytes,out->media);
        break;
    case DOLLY_HFS_OP_SYSTEM_FOLDERS:
        why=dolly_mac_system_folders(r->source,r->start,r->bytes,r->system_folders);
        break;
    case DOLLY_HFS_OP_BLESS_VIEW:
        if(r->start || r->bytes!=capacity || r->target_sectors>UINT32_MAX)
            why="Choose a whole flat HFS image and a valid System Folder.";
        else
            why=dolly_hfs_open_blessed_view(r->source,(uint32_t)r->target_sectors,
                                           &out->detail.audit,&out->view);
        break;
    case DOLLY_HFS_OP_SCRIPT_HINT:
        out->detail.script_hint=dolly_mac_hfs_plus_script_hint(r->source,r->start,r->bytes);
        break;
    case DOLLY_HFS_OP_AUDIT:
        out->audit_status=dolly_hfs_audit_ownership(r->source,r->start,r->bytes,&out->detail.audit);
        break;
    case DOLLY_HFS_OP_REPAIR_COPY:
        if(r->start || r->bytes!=capacity)why="HFS repair requires a whole flat source.";
        else {
            why=dolly_hfs_open_mdb_repair(r->source,1,&out->detail.repair,&out->view);
            out->audit_status=out->detail.repair.audit_status;
        }
        break;
    case DOLLY_HFS_OP_RESIZE_VIEW:
        if(!r->target_sectors || r->target_sectors>=DOLLY_HFS_FILEDISK_LIMIT_SECTORS)
            why="Invalid ShapeShifter target length.";
        else if(dolly_apple_media_probe(r->source,r->start,r->bytes)!=DOLLY_APPLE_HFS)
            why="Resize requires a flat HFS Standard guest volume, not an Apple partition map or HFS Plus.";
        else why=dolly_hfs_open_resized_view(r->source,r->start,r->bytes,r->target_sectors*512u,
                                            &out->detail.resize,&out->view);
        break;
    case DOLLY_HFS_OP_STANDARD_PLAN: {
        DollyHfsPlusHeaders headers;
        DollyHfsPlusCatalogReport report;
        why=dolly_hfs_plus_read_conversion_headers(r->source,r->start,r->bytes,&headers);
        if(!why)why=dolly_hfs_plus_inspect_catalog(r->source,r->start,r->bytes,1,&report,
                                                &out->bad_cnid,r->omissions);
        if(!why)why=dolly_hfs_plan_standard_layout(&report,r->target_sectors,&out->detail.standard);
        break;
    }
    case DOLLY_HFS_OP_PLAN_OMISSIONS: {
        /* A review is not approval. Nothing escapes this read-only test
         * except the exact list, and only if a strict projection audits. */
        DollyHfsPlusHeaders headers;
        DollyHfsPlusCatalogReport report;
        DollyBlockSource *preview=NULL;
        if(!r->omissions || r->start || r->bytes!=capacity) {
            why="Omission review requires a whole flat HFS Plus source and a result list.";
            break;
        }
        why=dolly_hfs_plus_read_conversion_headers(r->source,0,capacity,&headers);
        if(!why)why=dolly_hfs_plus_inspect_catalog(r->source,0,capacity,1,&report,
                                                &out->bad_cnid,r->omissions);
        if(!why && !r->omissions->count)break;
        if(!why)why=dolly_hfs_open_standard_conversion_approved(r->source,r->target_sectors,
                                       &out->detail.standard,&preview,&out->bad_cnid,r->omissions);
        if(!why) {
            DollyHfsAudit checked;
            if(dolly_hfs_audit_ownership(preview,0,dolly_block_size(preview),&checked)!=DOLLY_HFS_AUDIT_OK ||
               !checked.ownership_scanned)why="The projected HFS Standard volume failed allocation verification.";
        }
        if(preview)dolly_block_close(preview);
        break;
    }
    case DOLLY_HFS_OP_CONVERT_VIEW:
        if(r->omissions)why="This version cannot apply omissions.";
        else if(r->start || r->bytes!=capacity)why="Conversion requires a whole flat HFS Plus source.";
        else why=dolly_hfs_open_standard_conversion(r->source,r->target_sectors,&out->detail.standard,
                                                   &out->view,&out->bad_cnid);
        break;
    case DOLLY_HFS_OP_CONVERT_MACCE:
        if(r->omissions)why="Macintosh Central European conversion does not apply omissions.";
        else if(r->start || r->bytes!=capacity)why="Conversion requires a whole flat HFS Plus source.";
        else why=dolly_hfs_open_standard_conversion_macce_qa(r->source,r->target_sectors,
                                       &out->detail.standard,&out->view,&out->bad_cnid);
        break;
    case DOLLY_HFS_OP_CONVERT_MACROMAN:
        if(r->omissions)why="Macintosh Roman conversion does not apply omissions.";
        else if(r->start || r->bytes!=capacity)why="Conversion requires a whole flat HFS Plus source.";
        else why=dolly_hfs_open_standard_conversion_macroman(r->source,r->target_sectors,
                                       &out->detail.standard,&out->view,&out->bad_cnid);
        break;
    case DOLLY_HFS_OP_CONVERT_APPROVED:
        if(r->start || r->bytes!=capacity)why="Conversion requires a whole flat HFS Plus source.";
        else why=dolly_hfs_open_standard_conversion_approved(r->source,r->target_sectors,
                                       &out->detail.standard,&out->view,&out->bad_cnid,r->omissions);
        break;
    default:
        why="Unsupported HFS plugin action.";
        break;
    }
done:
    if(why) {
        if(lists_omissions && r->omissions)r->omissions->count=0;
        if(out->view)dolly_block_close(out->view);
        out->view=NULL;
        snprintf(out->error,sizeof(out->error),"%s",why);
    }
    if(out->view)active_view=out->view;
    if(!active_view)dolly_plugin_host=NULL;
    return !why;
}
