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

/* The v1 journal request has a replay status but not a reason code.
 * Match exact, action-scoped literals, not prefixes or translated text.
 * Older/newer plugin errors absent from this list pass through unchanged. */
static inline const char *dolly_amiga_hfs_thread_diagnostic(uint32_t action,const char *original)
{
    static const DollyMessage prepare[] = {DOLLY_MSG_HFTXP_PREP_BUF,DOLLY_MSG_HFTXP_PREP_MISSING};
    static const DollyMessage admit[] = {DOLLY_MSG_HFTXP_SIZE,DOLLY_MSG_HFTXP_SECTOR_VERSION,
        DOLLY_MSG_HFTXP_VOLUME_DRIFT,DOLLY_MSG_HFTXP_PROJECTION,DOLLY_MSG_HFTXP_PLAN,
        DOLLY_MSG_HFTXP_VALIDATION_DRIFT};
    static const DollyMessage replay[] = {DOLLY_MSG_HFTXP_ISOLATE,DOLLY_MSG_HFTXP_JOURNAL_READ,
        DOLLY_MSG_HFTXP_LEASE_LOST,DOLLY_MSG_HFTXP_REPLAY_DRIFT,DOLLY_MSG_HFTXP_WRITE_UNVERIFIED,
        DOLLY_MSG_HFTXP_READBACK,DOLLY_MSG_HFTXP_LEASE_FINAL,DOLLY_MSG_HFTXP_FINAL_STATE};
    const DollyMessage *set=NULL;
    unsigned count=0;
    switch(action) {
    case DOLLY_HFS_OP_THREAD_PREPARE: set=prepare;count=sizeof(prepare)/sizeof(*prepare);break;
    case DOLLY_HFS_OP_THREAD_ENCODE: return dolly_amiga_text_if_english(DOLLY_MSG_HFTXP_ENCODE,original);
    case DOLLY_HFS_OP_THREAD_DECODE: return dolly_amiga_text_if_english(DOLLY_MSG_HFTXP_DECODE,original);
    case DOLLY_HFS_OP_THREAD_REPLAY:
        for(unsigned i=0;i<sizeof(replay)/sizeof(*replay);++i) {
            const char *localized=dolly_amiga_text_if_english(replay[i],original);
            if(localized)return localized;
        }
        /* Replay can fail its admission check before or after a write. */
        /* fall through */
    case DOLLY_HFS_OP_THREAD_ADMIT: set=admit;count=sizeof(admit)/sizeof(*admit);break;
    default: return NULL;
    }
    for(unsigned i=0;i<count;++i) {
        const char *localized=dolly_amiga_text_if_english(set[i],original);
        if(localized)return localized;
    }
    return NULL;
}

#endif
