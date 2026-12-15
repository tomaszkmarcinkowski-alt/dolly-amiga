#ifndef DOLLY_HFS_PLUGIN_H
#define DOLLY_HFS_PLUGIN_H

#include "dolly_operation_plugin.h"

#ifndef __ASSEMBLER__
#include "dolly_hfs_audit.h"
#include "dolly_hfs_thread_journal.h"
#include "dolly_hfs_standard_writer.h"
#include "dolly_mac_system.h"

/* Standalone operation module. All source objects are borrowed, read-only
 * and already bounded by the host. A projected view pins its module and
 * the host bindings until the explicit CLOSE_VIEW call. */
enum {
    DOLLY_HFS_OP_PROBE,
    DOLLY_HFS_OP_MAC_VERSION,
    DOLLY_HFS_OP_AUDIT,
    DOLLY_HFS_OP_REPAIR_COPY,
    DOLLY_HFS_OP_RESIZE_VIEW,
    DOLLY_HFS_OP_STANDARD_PLAN,
    DOLLY_HFS_OP_CONVERT_VIEW,
    DOLLY_HFS_OP_CLOSE_VIEW,
    DOLLY_HFS_OP_CONVERT_APPROVED,
    DOLLY_HFS_OP_PLAN_OMISSIONS,
    DOLLY_HFS_OP_CONVERT_MACCE,
    DOLLY_HFS_OP_CONVERT_MACROMAN,
    DOLLY_HFS_OP_SCRIPT_HINT,
    DOLLY_HFS_OP_SYSTEM_FOLDERS,
    DOLLY_HFS_OP_PLAN_BLESSING,
    DOLLY_HFS_OP_SYSTEM_INVENTORY,
    DOLLY_HFS_OP_PROBE_REPAIR,
    DOLLY_HFS_OP_REPAIR_METADATA, /* Host can review non-MDB repairs. */
    DOLLY_HFS_OP_AUDIT_CATALOG_GRAPH,
    DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,
    DOLLY_HFS_OP_REPAIR_CATALOG_INDEX, /* Also understands copy-only index repairs. */
    DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,
    DOLLY_HFS_OP_REPAIR_EXTENT_INDEX,
    DOLLY_HFS_OP_REPAIR_LEAF_COUNT,
    DOLLY_HFS_OP_VERIFY_NODE_MAPS,
    DOLLY_HFS_OP_REPAIR_LEAF_HEADER,
    DOLLY_HFS_OP_REPAIR_CATALOG_THREAD,
    DOLLY_HFS_OP_REPAIR_TREE_HEADER,
    DOLLY_HFS_OP_THREAD_PREPARE, DOLLY_HFS_OP_THREAD_ENCODE, DOLLY_HFS_OP_THREAD_DECODE,
    DOLLY_HFS_OP_THREAD_ADMIT, DOLLY_HFS_OP_THREAD_REPLAY
};

typedef struct DollyHfsPluginResult {
    DollyBlockSource *view;
    DollyAppleMedia media;
    DollyMacSystem mac_system;
    DollyHfsAuditStatus audit_status;
    uint32_t bad_cnid;
    union {
        DollyHfsAudit audit;
        DollyHfsBlessPatch bless;
        DollyHfsFreeCountRepair repair;
        DollyHfsResizePlan resize;
        DollyHfsStandardLayout standard;
        unsigned script_hint;
        unsigned catalog_graph_status;
    } detail;
    char error[192]; /* Host-owned, safe after UnLoadSeg. */
} DollyHfsPluginResult;

/* Keep the result union and the host-owned error buffer ABI unchanged. */
typedef char DollyHfsRepairFitsExistingResult[
    sizeof(DollyHfsFreeCountRepair)<=sizeof(DollyHfsResizePlan)?1:-1];

typedef struct DollyHfsPluginRequest {
    uint32_t size;
    DollyBlockSource *source;
    uint64_t start,bytes;
    uint64_t target_sectors; /* Zero allowed only for the conversion minimum. */
    DollyBlockSource *close_view;
    DollyHfsPlusLossReview *omissions; /* Output for PLAN/PLAN_OMISSIONS, input for CONVERT_APPROVED. */
    DollyHfsPluginResult *result;
    DollyMacSystemFolders *system_folders;
} DollyHfsPluginRequest;

/* The journal actions have their own sized payload. The existing
 * operation request/result layouts and CLOSE_VIEW protocol do not change. */
typedef struct DollyHfsPluginThreadRequest {
    uint32_t size;
    DollyBlockSource *source;
    DollyHfsThreadJournal *journal;
    void *encoded;
    size_t encoded_bytes;
    const DollyHfsThreadIo *io;
    int undo;
    unsigned mask;
    DollyHfsThreadReplay replay;
    char error[192];
} DollyHfsPluginThreadRequest;
#endif
#endif
