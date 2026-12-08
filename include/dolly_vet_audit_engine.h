#ifndef DOLLY_VET_AUDIT_ENGINE_H
#define DOLLY_VET_AUDIT_ENGINE_H
#include "dolly_disk_vet.h"
#include "dolly_allocation_probe.h"

/* Synchronous request and host-owned buffers. Neither a source writer nor a
 * destination handle is exposed; generated patches are only proposals. */
#define DOLLY_VET_AUDIT_REQUEST_VERSION 1u
#define DOLLY_VET_PFS_BITMAP_REQUEST_VERSION 2u
#define DOLLY_VET_SFS_EXPORT_REQUEST_VERSION 3u
#define DOLLY_VET_PFS_INDEX_SEQUENCE_REQUEST_VERSION 4u
enum { SFS_SURVEY_BATCH=16, SFS_SURVEY_MAP_BITS=(512-12)*8, SFS_SURVEY_EXTENTS=256 };
enum { SFS_SIMULATION_MAP_PAGES=16 };
typedef struct SfsExportPlan SfsExportPlan;
/* Only an explicitly selected record may populate this plan. The CLI
 * does not use or recreate its on-disk parent path. */
struct SfsExportPlan {
    const DollyVetSfsExportRequest *request;
    DollyVetLayout layout;
    uint64_t size;
    uint32_t bitmap, fingerprint;
    unsigned runs;
    DollyVetSfsEvidence evidence;
    struct {uint32_t first,blocks;} range[SFS_SURVEY_EXTENTS];
};

typedef struct DollyVetAuditState {
    uint32_t version, size;
    DollyBlockSource *source;
    const DollyVetHooks *hooks;
    DollyVetLayout layout;
    DollyVetReport report;
    DollyVetStage stage;
    DollyBlockStatus last_read_status;
    int incomplete, stopped, sfs_verify_only;
    SfsExportPlan *sfs_export;
    unsigned sfs_export_count;
    DollyVetSfsCatalog *sfs_catalog;
    unsigned partition_number;
    uint32_t sfs_snapshot;
    DollyVetSfsBitmapCopyPlan *sfs_bitmap_copy;
    union {
        DollyPfsCounterEvidence *pfs_counter;
        DollyPfsBitmapEvidence *pfs_bitmap; /* PFS-only request version 2. */
        DollyPfsIndexSequenceEvidence *index_sequence; /* PFS-only request version 4. */
    } pfs;
} DollyVetAuditState;

int dolly_vet_audit_engine(DollyVetAuditState *);
const char *dolly_vet_audit_dispatch(DollyVetAuditState *);
#endif
