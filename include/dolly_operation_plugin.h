#ifndef DOLLY_OPERATION_PLUGIN_H
#define DOLLY_OPERATION_PLUGIN_H
#include "dolly_plugin_api.h"

#define DOLLY_OPERATION_ABI 2
#define DOLLY_OPERATION_MANIFEST_BYTES DOLLY_PLUGIN_OPERATION_EXTENSION_BYTES
#define DOLLY_OPERATION_UNDELETE 0x554e444c
#define DOLLY_UNDELETE_REVISION 3
#define DOLLY_OPERATION_DIAGNOSTICS 0x44494147
#define DOLLY_OPERATION_HFS 0x48465320
#define DOLLY_HFS_OPERATION_REVISION 11
#define DOLLY_OPERATION_RDB_RECOVERY 0x52444252
#define DOLLY_OPERATION_SFS_VET 0x53564554
#define DOLLY_SFS_VET_REVISION 2
#define DOLLY_OPERATION_PFS_VET 0x50564554
#define DOLLY_OPERATION_OFS_FFS_VET 0x46564554
#define DOLLY_OFS_FFS_VET_REVISION 5

#ifndef __ASSEMBLER__
#include "dolly_undelete_engine.h"
#include "dolly_plugin_catalog.h"
#include "dolly_surface_engine.h"

int dolly_operation_plugin_decode(const void *, size_t, uint32_t, DollyPluginDescriptor *);
typedef struct DollyPluginVersion {
    uint32_t filesystem_abi, filesystem_revision, operation_abi, operation_revision;
} DollyPluginVersion;
/* Report advertised versions even for an incompatible manifest; never use
 * this reader as a substitute for the checked loader. */
DollyPluginVersion dolly_operation_plugin_version(const void *, size_t, uint32_t);
uint32_t dolly_operation_plugin_offset(const DollyPluginDescriptor *);

typedef struct DollyUndeleteScan {
    DollyBlockSource *source;
    const DollyVetHooks *hooks;
    DollyVetPick pick;
    void *pick_context;
    DollyVetHistoryFound found;
    void *found_context;
    DollyVetHistoryReport *report;
} DollyUndeleteScan;

typedef struct DollyUndeleteRead {
    DollyBlockSource *source;
    const DollyVetLayout *layout;
    const DollyVetHooks *hooks;
    const DollyVetUndeleteRequest *requests;
    unsigned count;
    const DollyVetUndeleteSink *sink;
    DollyVetReport *report;
} DollyUndeleteRead;

enum { DOLLY_UNDELETE_SCAN, DOLLY_UNDELETE_READ, DOLLY_UNFORMAT_SCAN, DOLLY_UNFORMAT_READ };
enum { DOLLY_SURFACE_SCAN_STEP, DOLLY_DIAG_INVENTORY_HEADER,
       DOLLY_DIAG_INVENTORY_ROW, DOLLY_DIAG_INVENTORY_DETAILS };
enum { DOLLY_VET_OP_AUDIT, DOLLY_VET_OP_OFS_FFS };
enum { DOLLY_RDB_OP_SCAN, DOLLY_RDB_OP_DRAFT };
typedef struct DollyOperationHost {
    uint32_t size;
    const DollyPluginHost *common;
    const DollyUndeleteAuditServices *audit;
} DollyOperationHost;

typedef int (*DollyOperationEntry)(const DollyOperationHost *, uint32_t, const void *);
#endif
#endif
