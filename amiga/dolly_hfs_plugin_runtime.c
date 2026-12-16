#include "dolly_hfs_plugin.h"
#include "dolly_hfs_plus.h"
#include "dolly_plugin_runtime.h"
#include <stdio.h>

static DollyBlockSource *active_view;

static int thread_action(const DollyOperationHost *host,uint32_t action,DollyHfsPluginThreadRequest *r) {
    if(!r || r->size!=sizeof(*r) || active_view)return 0;
    r->error[0]=0;
    r->mask=0;
    r->replay=DOLLY_HFS_THREAD_REFUSED;
    dolly_plugin_host=host->common;
    const char *why=NULL;
    switch(action) {
    case DOLLY_HFS_OP_THREAD_PREPARE:
        why=dolly_hfs_thread_journal_prepare(r->source,r->journal);break;
    case DOLLY_HFS_OP_THREAD_ENCODE:
        if(!dolly_hfs_thread_journal_encode(r->journal,r->encoded,r->encoded_bytes))
            why="Cannot encode the verified HFS thread journal.";
        break;
    case DOLLY_HFS_OP_THREAD_DECODE:
        if(!dolly_hfs_thread_journal_decode(r->encoded,r->encoded_bytes,r->journal))
            why="Invalid HFS thread restore file.";
        break;
    case DOLLY_HFS_OP_THREAD_ADMIT:
        why=dolly_hfs_thread_journal_admit(r->source,r->journal,&r->mask);break;
    case DOLLY_HFS_OP_THREAD_REPLAY:
        r->replay=dolly_hfs_thread_journal_replay(r->source,r->journal,r->io,r->undo,&why);break;
    default:
        why="Invalid HFS thread journal action.";break;
    }
    if(why)snprintf(r->error,sizeof(r->error),"%s",why);
    dolly_plugin_host=NULL;
    return why==NULL;
}

int dolly_hfs_plugin_entry(const DollyOperationHost *host,uint32_t action,
                           const DollyHfsPluginRequest *r) {
    if(!host || host->size!=sizeof(*host) || !dolly_plugin_host_compatible(host->common) || !r)return 0;
    if(action>=DOLLY_HFS_OP_THREAD_PREPARE && action<=DOLLY_HFS_OP_THREAD_REPLAY)
        return thread_action(host,action,(DollyHfsPluginThreadRequest *)(void *)r);
    if(r->size!=sizeof(*r) || !r->result)return 0;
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
                    (action!=DOLLY_HFS_OP_AUDIT && action!=DOLLY_HFS_OP_MAC_VERSION &&
                     action!=DOLLY_HFS_OP_AUDIT_CATALOG_ORDER &&
                     action!=DOLLY_HFS_OP_AUDIT_EXTENT_INDEX &&
                     action!=DOLLY_HFS_OP_VERIFY_NODE_MAPS)))return 0;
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
    case DOLLY_HFS_OP_PROBE_REPAIR:
        out->media=dolly_apple_media_probe(r->source,r->start,r->bytes);
        if(out->media==DOLLY_APPLE_UNKNOWN && !r->start && r->bytes==capacity &&
           dolly_hfs_mdb_recovery_candidate(r->source))
            out->media=DOLLY_APPLE_HFS;
        break;
    case DOLLY_HFS_OP_SYSTEM_FOLDERS:
    case DOLLY_HFS_OP_SYSTEM_INVENTORY: {
        DollyAppleVolume volume;
        DollyMacSystemFolders *rows=r->system_folders;
        unsigned char mdb[512];
        if(!rows || !dolly_apple_media_is_volume(dolly_apple_single_volume(r->source,r->start,r->bytes,&volume))) {
            why="Select one verified HFS volume.";
            break;
        }
        const char *scan=dolly_mac_system_folders(r->source,volume.offset,volume.bytes,rows);
        if(action==DOLLY_HFS_OP_SYSTEM_FOLDERS) {why=scan;break;}
        if(scan)snprintf(rows->scan_error,sizeof(rows->scan_error),"%s",scan);
        rows->volume_bytes=volume.bytes;
        rows->volume_start=volume.offset;
        rows->volume_entry=volume.entry;
        rows->media=volume.media;
        if(volume.media!=DOLLY_APPLE_HFS)break;
        if(dolly_block_read(r->source,volume.offset+1024u,mdb,sizeof(mdb)).status!=DOLLY_BLOCK_OK)
            break;
        if(mdb[36] && mdb[36]<=27u) {
            for(unsigned i=0;i<mdb[36];++i)
                rows->volume_name[i]=mdb[37u+i]>=32u && mdb[37u+i]!=127u?(char)mdb[37u+i]:'?';
            rows->volume_name[mdb[36]]=0;
        }
        out->audit_status=dolly_hfs_audit(r->source,volume.offset,volume.bytes,&out->detail.audit);
        if((out->audit_status==DOLLY_HFS_AUDIT_OK || out->audit_status==DOLLY_HFS_AUDIT_ISSUES) &&
           out->detail.audit.bitmap_scanned) {
            rows->free_verified=1;
            rows->free_bytes=(uint64_t)out->detail.audit.free_blocks*out->detail.audit.allocation_block_bytes;
        }
        break;
    }
    case DOLLY_HFS_OP_PLAN_BLESSING:
        if(r->target_sectors>UINT32_MAX)
            why="Choose a valid System Folder.";
        else
            why=dolly_hfs_plan_blessing_at(r->source,r->start,r->bytes,(uint32_t)r->target_sectors,&out->detail.bless);
        break;
    case DOLLY_HFS_OP_SCRIPT_HINT:
        out->detail.script_hint=dolly_mac_hfs_plus_script_hint(r->source,r->start,r->bytes);
        break;
    case DOLLY_HFS_OP_AUDIT:
        out->audit_status=dolly_hfs_audit_ownership(r->source,r->start,r->bytes,&out->detail.audit);
        break;
    case DOLLY_HFS_OP_VERIFY_NODE_MAPS:
        if(r->start || r->bytes!=capacity || !dolly_hfs_verify_node_maps(r->source,r->bytes))
            why="The HFS B-tree node maps could not be verified.";
        else
            out->audit_status=DOLLY_HFS_AUDIT_OK;
        break;
    case DOLLY_HFS_OP_AUDIT_EXTENT_INDEX:
        out->audit_status=dolly_hfs_audit_extent_index(r->source,r->start,r->bytes);
        if(out->audit_status==DOLLY_HFS_AUDIT_ISSUES)why="HFS Extents Overflow index or key order is invalid.";
        else if(out->audit_status!=DOLLY_HFS_AUDIT_OK)why="HFS Extents Overflow index check incomplete.";
        break;
    case DOLLY_HFS_OP_AUDIT_CATALOG_GRAPH:
    case DOLLY_HFS_OP_AUDIT_CATALOG_ORDER: {
        const DollyHfsCatalogGraphStatus graph=action==DOLLY_HFS_OP_AUDIT_CATALOG_ORDER?
            dolly_hfs_audit_catalog_order(r->source,r->start,r->bytes,&out->bad_cnid):
            dolly_hfs_audit_catalog_graph(r->source,r->start,r->bytes,&out->bad_cnid);
        out->detail.catalog_graph_status=(unsigned)graph;
        out->audit_status=graph==DOLLY_HFS_GRAPH_OK?DOLLY_HFS_AUDIT_OK:
            (graph==DOLLY_HFS_GRAPH_INCOMPLETE || graph==DOLLY_HFS_GRAPH_ORDER_INCOMPLETE)?
                DOLLY_HFS_AUDIT_INVALID_SPAN:DOLLY_HFS_AUDIT_ISSUES;
        if(graph!=DOLLY_HFS_GRAPH_OK)why=dolly_hfs_catalog_graph_description(graph);
        break;
    }
    case DOLLY_HFS_OP_REPAIR_COPY:
    case DOLLY_HFS_OP_REPAIR_METADATA:
    case DOLLY_HFS_OP_REPAIR_CATALOG_INDEX:
    case DOLLY_HFS_OP_REPAIR_EXTENT_INDEX:
    case DOLLY_HFS_OP_REPAIR_LEAF_COUNT:
    case DOLLY_HFS_OP_REPAIR_LEAF_HEADER:
    case DOLLY_HFS_OP_REPAIR_CATALOG_THREAD:
    case DOLLY_HFS_OP_REPAIR_TREE_HEADER:
        if(r->start || r->bytes!=capacity)why="HFS repair requires a whole flat source.";
        else {
            why=dolly_hfs_open_mdb_repair(r->source,1,&out->detail.repair,&out->view);
            out->audit_status=out->detail.repair.audit_status;
            /* Older hosts can only review the projection types they know. */
            const unsigned issue=out->detail.repair.audit.issues;
            const int tree_header=action==DOLLY_HFS_OP_REPAIR_TREE_HEADER;
            const int thread=tree_header || action==DOLLY_HFS_OP_REPAIR_CATALOG_THREAD;
            const int header=thread || action==DOLLY_HFS_OP_REPAIR_LEAF_HEADER;
            const int count=header || action==DOLLY_HFS_OP_REPAIR_LEAF_COUNT;
            if(!why &&
               ((action==DOLLY_HFS_OP_REPAIR_COPY && issue>=DOLLY_HFS_BITMAP_REPAIR) ||
                (action==DOLLY_HFS_OP_REPAIR_METADATA && issue==DOLLY_HFS_INDEX_COPY_REPAIR) ||
                (!count && action!=DOLLY_HFS_OP_REPAIR_EXTENT_INDEX &&
                 issue==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR) ||
                (!count && issue==DOLLY_HFS_LEAF_COUNT_COPY_REPAIR) ||
                (!header && issue==DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR) ||
                (!thread && issue==DOLLY_HFS_FILE_THREAD_COPY_REPAIR) ||
                (!tree_header && issue==DOLLY_HFS_TREE_HEADER_REPAIR))) {
                dolly_block_close(out->view);
                out->view=NULL;
                why="This repair requires a newer Dolly.";
            }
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
            why="Omission review requires one complete HFS Plus volume and a result list.";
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
        else if(r->start || r->bytes!=capacity)why="Conversion requires one complete HFS Plus volume.";
        else why=dolly_hfs_open_standard_conversion(r->source,r->target_sectors,&out->detail.standard,
                                                   &out->view,&out->bad_cnid);
        break;
    case DOLLY_HFS_OP_CONVERT_MACCE:
        if(r->omissions)why="Macintosh Central European conversion does not apply omissions.";
        else if(r->start || r->bytes!=capacity)why="Conversion requires one complete HFS Plus volume.";
        else why=dolly_hfs_open_standard_conversion_macce_qa(r->source,r->target_sectors,
                                       &out->detail.standard,&out->view,&out->bad_cnid);
        break;
    case DOLLY_HFS_OP_CONVERT_MACROMAN:
        if(r->omissions)why="Macintosh Roman conversion does not apply omissions.";
        else if(r->start || r->bytes!=capacity)why="Conversion requires one complete HFS Plus volume.";
        else why=dolly_hfs_open_standard_conversion_macroman(r->source,r->target_sectors,
                                       &out->detail.standard,&out->view,&out->bad_cnid);
        break;
    case DOLLY_HFS_OP_CONVERT_APPROVED:
        if(r->start || r->bytes!=capacity)why="Conversion requires one complete HFS Plus volume.";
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
