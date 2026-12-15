#ifndef DOLLY_AMIGA_HFS_LOCALE_H
#define DOLLY_AMIGA_HFS_LOCALE_H

#include "dolly_amiga_locale.h"
#include "dolly_hfs_plugin.h"

/* For a failed call only. Unrecognised or ambiguous results retain the
 * original plugin diagnostic; do not infer a reason from English text. */
static inline const char *dolly_amiga_hfs_audit_refusal(uint32_t action,
                                                      const DollyHfsPluginResult *out)
{
    if(action==DOLLY_HFS_OP_AUDIT_EXTENT_INDEX) {
        switch(out->audit_status) {
        case DOLLY_HFS_AUDIT_ISSUES: return DOLLY_TEXT(HFS_DIAG_EXT_INDEX_INVALID);
        case DOLLY_HFS_AUDIT_NOT_STANDARD:
        case DOLLY_HFS_AUDIT_READ_ERROR: return DOLLY_TEXT(HFS_DIAG_EXT_INDEX_INCOMPLETE);
        default: return NULL;
        }
    }
    if(action!=DOLLY_HFS_OP_AUDIT_CATALOG_GRAPH && action!=DOLLY_HFS_OP_AUDIT_CATALOG_ORDER)
        return NULL;

    switch(out->detail.catalog_graph_status) {
    case DOLLY_HFS_GRAPH_INCOMPLETE:
        return out->audit_status==DOLLY_HFS_AUDIT_INVALID_SPAN?
            DOLLY_TEXT(HFS_DIAG_GRAPH_INCOMPLETE):NULL;
    case DOLLY_HFS_GRAPH_ORDER_INCOMPLETE:
        return out->audit_status==DOLLY_HFS_AUDIT_INVALID_SPAN?
            DOLLY_TEXT(HFS_DIAG_GRAPH_ORDER_INCOMPLETE):NULL;
    default: break;
    }
    if(out->audit_status!=DOLLY_HFS_AUDIT_ISSUES)return NULL;
    switch(out->detail.catalog_graph_status) {
    case DOLLY_HFS_GRAPH_BAD_RECORD: return DOLLY_TEXT(HFS_DIAG_GRAPH_BAD_RECORD);
    case DOLLY_HFS_GRAPH_BAD_ROOT: return DOLLY_TEXT(HFS_DIAG_GRAPH_BAD_ROOT);
    case DOLLY_HFS_GRAPH_DUPLICATE_ID: return DOLLY_TEXT(HFS_DIAG_GRAPH_DUPLICATE_ID);
    case DOLLY_HFS_GRAPH_BAD_PARENT: return DOLLY_TEXT(HFS_DIAG_GRAPH_BAD_PARENT);
    case DOLLY_HFS_GRAPH_CYCLE: return DOLLY_TEXT(HFS_DIAG_GRAPH_CYCLE);
    case DOLLY_HFS_GRAPH_BAD_THREAD: return DOLLY_TEXT(HFS_DIAG_GRAPH_BAD_THREAD);
    case DOLLY_HFS_GRAPH_BAD_VALENCE: return DOLLY_TEXT(HFS_DIAG_GRAPH_BAD_VALENCE);
    case DOLLY_HFS_GRAPH_BAD_KEY_ORDER: return DOLLY_TEXT(HFS_DIAG_GRAPH_BAD_KEY_ORDER);
    default: return NULL;
    }
}

#endif
