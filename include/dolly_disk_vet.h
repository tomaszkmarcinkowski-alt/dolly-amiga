#ifndef DOLLY_DISK_VET_H
#define DOLLY_DISK_VET_H
#include "dolly_block_source.h"

typedef enum DollyVetStage {
    DOLLY_VET_SOURCE, DOLLY_VET_ROOT, DOLLY_VET_BITMAP, DOLLY_VET_ENTRIES,
    DOLLY_VET_HISTORY, /* History scans only, after validating the current filesystem. */
    DOLLY_VET_SFS_SURVEY /* Whole-partition evidence; never a repair plan. */
} DollyVetStage;
typedef enum DollyVetLevel {
    DOLLY_VET_INFO, DOLLY_VET_ISSUE, DOLLY_VET_LIMIT
} DollyVetLevel;
typedef enum DollyVetOutcome {
    DOLLY_VET_CHECKED, DOLLY_VET_FINDINGS, DOLLY_VET_INCOMPLETE, DOLLY_VET_STOPPED
} DollyVetOutcome;

#define DOLLY_VET_NO_BLOCK UINT32_MAX

typedef struct DollyVetLayout {
    uint64_t start, length;
    uint32_t block_bytes, reserved, dos_type; /* dos_type 0: detect from boot block */
} DollyVetLayout;
typedef struct DollyVetReport {
    uint64_t bytes_read; /* physical bytes returned, including repeated reads */
    uint32_t dos_type, blocks, issues;
    int reached_end; /* all supported traversal stages were visited */
    DollyVetOutcome outcome;
} DollyVetReport;
typedef struct DollyVetHooks {
    void *context;
    /* False requests a stop between bounded reads or at a phase boundary. */
    int (*poll)(void *, DollyVetStage, uint64_t bytes_read);
    /* Block numbers are relative to the selected volume, not the disk. */
    void (*line)(void *, DollyVetLevel, uint32_t block, const char *message);
} DollyVetHooks;

typedef struct DollyVetPartition {
    DollyVetLayout layout;
    char name[32]; /* Display-safe PART name. */
    unsigned number; /* One-based position in the RDB chain. */
} DollyVetPartition;
/* Called for multi-partition images with the supported partitions only.
 * Return a zero-based index into choices, or -1 to stop without reading a
 * filesystem. The array lives only for the call. Coordinates are read-only. */
typedef int (*DollyVetPick)(void *context, const DollyVetPartition *choices,
                            unsigned count);
DollyVetReport dolly_vet_image_pick(DollyBlockSource *, const DollyVetHooks *,
                                   DollyVetPick, void *pick_context);
/* Also returns the exact selected layout, including for findings. */
DollyVetReport dolly_vet_image_pick_layout(DollyBlockSource *,const DollyVetHooks *,
                              DollyVetPick,void *pick_context,DollyVetLayout *);
/* Device readers keep their existing filesystem scope; PFS/3 is image-only. */
DollyVetReport dolly_vet_disk_pick_layout(DollyBlockSource *,const DollyVetHooks *,
                              DollyVetPick,void *pick_context,DollyVetLayout *);
/* Read-only independent OFS/FFS validation. With layout NULL, detect a
 * flat volume or offer only eligible OFS/FFS RDB partitions. With a
 * direct layout, the caller must isolate the volume for consistent reads. */
DollyVetReport dolly_vet_validate_ffs(DollyBlockSource *,const DollyVetLayout *,
    uint32_t preallocated,const DollyVetHooks *,DollyVetPick,void *,DollyVetLayout *);
typedef struct DollyVetRootChecksumPlan {
    uint64_t offset; /* Absolute byte offset of the root sector. */
    unsigned char before[512],after[512];
} DollyVetRootChecksumPlan;
/* Read-only: only a checksum word is proposed, and only if a full
 * audit over the proposed sector succeeds without another finding. */
int dolly_vet_repair_root_checksum(DollyBlockSource *,const DollyVetLayout *,
                                const DollyVetHooks *,DollyVetRootChecksumPlan *);
/* Plan one corroborated SFS root-sector correction on an RDB image copy.
 * Never use this plan for an in-place write. No scan-derived or conflicting
 * anchors are accepted. Failure returns an empty plan. */
int dolly_vet_plan_sfs_root_copy(DollyBlockSource *,const DollyVetLayout *,
                                 const DollyVetHooks *,DollyVetRootChecksumPlan *);
/* Copy only. Both endpoint roots must agree except for their own block,
 * checksum and sequence. Caller provides room for exactly two patches. */
int dolly_vet_plan_sfs_double_checksum_copy(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetHooks *,DollyVetRootChecksumPlan patches[2]);
typedef struct DollyVetSfsBitmapCopyPlan {
    DollyVetRootChecksumPlan *patches;
    unsigned count;
} DollyVetSfsBitmapCopyPlan;
/* Fresh output for a new flat RDB image only. Never use to write in place.
 * Requires rooted ownership, a complete clean shadow audit and exact
 * matching preimages. Free the plan after use. */
int dolly_vet_plan_sfs_bitmap_copy(DollyBlockSource *,const DollyVetLayout *,
                                  const DollyVetHooks *,DollyVetSfsBitmapCopyPlan *);
void dolly_vet_sfs_bitmap_copy_free(DollyVetSfsBitmapCopyPlan *);
/* Only for a new, flat RDB image copy. Revalidates the selected PFS/3
 * partition and allows exactly one root field (data blocks free) to change. */
/* Initial bound for the opt-in large flat copy path; the filesystem
 * partition-audit limit is independent. */
#define DOLLY_VET_PFS_COPY_MAX_BYTES (UINT64_C(8)*1024u*1024u*1024u)
int dolly_vet_plan_pfs_counter_copy(DollyBlockSource *,const DollyVetLayout *,
                                    const DollyVetHooks *,DollyVetRootChecksumPlan *);
typedef struct DollyVetPfsBitmapCopyPlan {
    DollyVetRootChecksumPlan *patches;
    unsigned count;
    uint32_t newly_used;
} DollyVetPfsBitmapCopyPlan;
/* Complete, clean shadow audit required; only for a new RDB image copy. */
int dolly_vet_plan_pfs_bitmap_copy(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetHooks *,DollyVetPfsBitmapCopyPlan *);
void dolly_vet_pfs_bitmap_copy_free(DollyVetPfsBitmapCopyPlan *);
/* Copy-only correction of the sequence of a corroborated, rooted MI. */
int dolly_vet_plan_pfs_index_sequence_copy(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetHooks *,DollyVetRootChecksumPlan *);
typedef struct DollyVetCommentDetach {
    uint32_t block; /* Unusable external comment; relative to the volume. */
    char name[108]; /* Display-safe owner name. */
} DollyVetCommentDetach;
/* Read-only proposal for a new DOS/6 or DOS/7 image copy. Only a verified entry's
 * comment pointer and checksum change. Never frees the old comment block. */
int dolly_vet_plan_comment_detach(DollyBlockSource *,const DollyVetLayout *,
                                 const DollyVetHooks *,DollyVetRootChecksumPlan *,
                                 DollyVetCommentDetach *);
typedef struct DollyVetCachePlan {
    DollyVetRootChecksumPlan *patches;
    unsigned count;
    uint32_t directory;
} DollyVetCachePlan;
/* DOS/4 or DOS/5, 512-byte blocks, one directory, up to 8 already-owned cache
 * blocks. Read-only proposal for a verified copy, never reallocates. */
int dolly_vet_plan_cache_rebuild(DollyBlockSource *,const DollyVetLayout *,
                                const DollyVetHooks *,DollyVetCachePlan *);
void dolly_vet_cache_plan_free(DollyVetCachePlan *);


/* DOS/0 through /7; 512-byte blocks, inline bitmap page list.
 * DOS/2, /4 and /6 use checked OFS bitmap journals (DVM3).
 * Only DOS/0 and /1 reclaim allocated blocks without a reachable owner. */
typedef struct DollyVetBitmapPlan {
    DollyVetRootChecksumPlan *patches;
    unsigned count;
    uint32_t newly_used,newly_free;
    int invalid_bitmap;
} DollyVetBitmapPlan;
/* Pass a fresh zeroed plan, then free it after success. A zero-patch plan
 * describes a checked map requiring no changes. */
int dolly_vet_bitmap_plan(DollyBlockSource *,const DollyVetLayout *,
                         const DollyVetHooks *,DollyVetBitmapPlan *);
void dolly_vet_bitmap_plan_free(DollyVetBitmapPlan *);
typedef enum DollyVetFfsCopyKind {
    DOLLY_VET_FFS_COPY_NONE, DOLLY_VET_FFS_COPY_ROOT, DOLLY_VET_FFS_COPY_BITMAP,
    DOLLY_VET_FFS_COPY_CACHE, DOLLY_VET_FFS_COPY_COMMENT
} DollyVetFfsCopyKind;
/* Read-only selection for a new OFS/FFS image copy. Callers must pass fresh
 * outputs and free bitmap/cache plans. Hooks are used for polling only. */
DollyVetFfsCopyKind dolly_vet_plan_ffs_copy(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetHooks *,DollyVetRootChecksumPlan *,DollyVetBitmapPlan *,
    DollyVetCachePlan *,DollyVetCommentDetach *);
/* Resolve the root on the live volume independently of a repair journal. */
int dolly_vet_root_sector_offset(DollyBlockSource *,const DollyVetLayout *,uint64_t *);
enum { DOLLY_VET_JOURNAL_BYTES=1536 };
typedef struct DollyVetJournal {
    DollyVetRootChecksumPlan plan;
    DollyVetLayout layout;
    uint32_t disk_bytes,disk_crc,map_crc;
    char endpoint[256];
} DollyVetJournal;
int dolly_vet_journal_encode(const DollyVetJournal *,void *,size_t);
int dolly_vet_journal_decode(const void *,size_t,DollyVetJournal *);
int dolly_vet_journal_disk_crc(DollyBlockSource *,const DollyVetRootChecksumPlan *,int,
                              int (*poll)(void *,uint64_t),void *,uint32_t *);
/* A reviewed root-sector mutation. Callers must bind all callbacks to the
 * same retained offline device and constrain write() to exactly this sector. */
typedef struct DollyVetSectorIO {
    void *context;
    int (*idle)(void *);
    int (*flush)(void *);
    int (*read)(void *,uint64_t,void *,size_t);
    int (*write)(void *,uint64_t,const void *,size_t);
} DollyVetSectorIO;
typedef enum DollyVetSectorResult {
    DOLLY_VET_SECTOR_REFUSED, DOLLY_VET_SECTOR_VERIFIED, DOLLY_VET_SECTOR_UNCERTAIN
} DollyVetSectorResult;
/* A repair requires a previously verified persistent backup. Undo requires
 * the complete current sector to match the verified repair's postimage. */
DollyVetSectorResult dolly_vet_root_sector_write(const DollyVetRootChecksumPlan *,
                            const DollyVetSectorIO *,int backup_verified,int undo);
/* Durable journal for offline filesystem repairs. Root transitions are
 * derived from its exact preimage: dirty (flag 0), final (flag all ones). */
enum { DOLLY_VET_BITMAP_MAX_PAGES=25, DOLLY_VET_BITMAP_JOURNAL_MIN=1024,
       DOLLY_VET_BITMAP_JOURNAL_MAX=1536*(DOLLY_VET_BITMAP_MAX_PAGES+1) };
typedef enum DollyVetJournalKind {
    DOLLY_VET_JOURNAL_BITMAP,
    DOLLY_VET_JOURNAL_CACHE,
    DOLLY_VET_JOURNAL_COMMENT,
    DOLLY_VET_JOURNAL_SFS_ROOT,
    DOLLY_VET_JOURNAL_SFS_BITMAP,
    DOLLY_VET_JOURNAL_PFS_COUNTER,
    DOLLY_VET_JOURNAL_OFS_BITMAP,
    DOLLY_VET_JOURNAL_PFS_BITMAP,
    DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM,
    DOLLY_VET_JOURNAL_PFS_INDEX_SEQUENCE,
    DOLLY_VET_JOURNAL_FFS_UNFORMAT
} DollyVetJournalKind;
typedef struct DollyVetBitmapJournal {
    uint32_t disk_bytes,disk_crc,map_crc;
    DollyVetLayout layout;
    char endpoint[256];
    DollyVetRootChecksumPlan root;
    unsigned count;
    DollyVetJournalKind kind;
    DollyVetRootChecksumPlan page[DOLLY_VET_BITMAP_MAX_PAGES];
} DollyVetBitmapJournal;
int dolly_vet_bitmap_journal_build(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetBitmapPlan *,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *);
/* Plans a DOS/4 or DOS/5 cache rebuild or DOS/6 or DOS/7 comment detachment on an exact
 * selected layout. The same plan must be reproduced before write or rollback. */
int dolly_vet_metadata_journal_plan(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetHooks *,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *,
    DollyVetCommentDetach *);
/* DVM3 journals for an exact, unambiguous selected RDB layout. page[]
 * carries the initial patches and root carries the last actual patch.
 * No synthetic marker is written. One patch may be held in RAM only. */
int dolly_vet_special_journal_plan(DollyBlockSource *,const DollyVetLayout *,
    const DollyVetHooks *,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *);
size_t dolly_vet_bitmap_journal_size(const DollyVetBitmapJournal *);
int dolly_vet_bitmap_journal_encode(const DollyVetBitmapJournal *,void *,size_t);
int dolly_vet_bitmap_journal_decode(const void *,size_t,DollyVetBitmapJournal *);
int dolly_vet_bitmap_disk_crc(DollyBlockSource *,const DollyVetBitmapJournal *,int undo,
                            int (*poll)(void *,uint64_t),void *,uint32_t *);
/* Both apply and restore require a verified persistent journal. The retained
 * offline unit must be bound to both the source and all I/O callbacks. Poll
 * may stop read-only verification, but not a sector transaction in progress. */
DollyVetSectorResult dolly_vet_bitmap_disk_write(DollyBlockSource *,
     const DollyVetBitmapJournal *,const DollyVetSectorIO *,int backup_verified,int undo,
     int (*poll)(void *,uint64_t),void *);
/* Single-sector alternative with caller-retained RAM preimage. Never
 * writes a dirty-root marker or more than one sector. No cold undo. */
int dolly_vet_repair_can_omit_file(const DollyVetBitmapJournal *);
DollyVetSectorResult dolly_vet_repair_session_write(DollyBlockSource *,
     const DollyVetBitmapJournal *,const DollyVetSectorIO *,int undo,
     int (*poll)(void *,uint64_t),void *);
/* Raw OFS/FFS or an unambiguous single-partition OFS/FFS RDB. */
DollyVetReport dolly_vet_image(DollyBlockSource *, const DollyVetHooks *);
DollyVetReport dolly_vet_volume(DollyBlockSource *, const DollyVetLayout *,
                               const DollyVetHooks *);
/* Known direct volume geometry. Layout and source offsets are absolute
 * disk bytes, even if the native reader exposes only the selected extent.
 * The caller must validate zero sector origin and isolate the source. */
DollyVetReport dolly_vet_device_volume(DollyBlockSource *, const DollyVetLayout *,
                                      uint32_t preallocated,const DollyVetHooks *);

/* Experimental, read-only scan of a successfully audited current volume.
 * Counts classify old references according to current allocation/ownership;
 * they do not prove historical content or that a quick format happened. */
enum {
    DOLLY_VET_HISTORY_INLINE_MAX=72,
    DOLLY_VET_HISTORY_NAME_MAX=107, /* LNFS name bytes, excluding terminator */
    DOLLY_VET_HISTORY_DEPTH_MAX=16
};
typedef enum DollyVetHistoryRole {
    DOLLY_VET_HISTORY_METADATA, DOLLY_VET_HISTORY_LIVE_DATA,
    DOLLY_VET_HISTORY_ALLOCATED, DOLLY_VET_HISTORY_FREE,
    DOLLY_VET_HISTORY_OFS_MATCH
} DollyVetHistoryRole;
typedef struct DollyVetHistoryReference {
    uint32_t block; /* relative to the selected volume */
    DollyVetHistoryRole role;
} DollyVetHistoryReference;
typedef struct DollyVetHistoryDirectory {
    uint32_t block;
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
} DollyVetHistoryDirectory;
typedef struct DollyVetHistoryPath {
    unsigned depth; /* directory components, starting at the root or unknown ancestor */
    int unresolved;
    uint32_t unknown_block;
    DollyVetHistoryDirectory dir[DOLLY_VET_HISTORY_DEPTH_MAX];
} DollyVetHistoryPath;
typedef struct DollyVetHistoryCandidate {
    uint32_t header,parent,size,data_blocks,stamp;
    uint32_t current_metadata,current_data,allocated_unattributed,free_blocks;
    uint32_t ofs_verified; /* subset of free_blocks; structural agreement only */
    uint32_t ffs_sampled; /* free raw blocks read for a change check, not historical ownership */
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
    const DollyVetHistoryReference *references; /* Optional; native UI uses aggregate counts. */ /* borrowed for the found callback */
    DollyVetHistoryPath path;
} DollyVetHistoryCandidate;
typedef void (*DollyVetHistoryFound)(void *,const DollyVetHistoryCandidate *);
typedef struct DollyVetHistoryReport {
    DollyVetReport current;
    DollyVetLayout layout; /* selected plain volume or RDB partition */
    uint32_t free_scanned,candidates,omitted;
    int complete,stopped;
} DollyVetHistoryReport;
DollyVetHistoryReport dolly_vet_history_image_pick(DollyBlockSource *,const DollyVetHooks *,
    DollyVetPick,void *pick_context,DollyVetHistoryFound,void *found_context);

/* Compact result tree for the Undelete UI. Add in scan order, then seal
 * once. Directory identity is its sector, not its name. Unknown ancestors
 * are synthetic nodes numbered in order of first appearance. */
typedef struct DollyVetUndeleteTree DollyVetUndeleteTree;
typedef enum DollyVetUndeleteKind {
    DOLLY_VET_UNDELETE_DIRECTORY, DOLLY_VET_UNDELETE_UNKNOWN, DOLLY_VET_UNDELETE_FILE
} DollyVetUndeleteKind;
typedef struct DollyVetUndeleteRow {
    const struct DollyVetUndeleteRow *parent;
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
    uint32_t block,size,stamp;
    int recoverable;
    unsigned depth,index; /* index assigned at seal, matching tree_row() */
    DollyVetUndeleteKind kind;
} DollyVetUndeleteRow;
DollyVetUndeleteTree *dolly_vet_undelete_tree_open(void);
int dolly_vet_undelete_tree_add(DollyVetUndeleteTree *,const DollyVetHistoryCandidate *);
int dolly_vet_undelete_tree_seal(DollyVetUndeleteTree *);
unsigned dolly_vet_undelete_tree_rows(const DollyVetUndeleteTree *);
const DollyVetUndeleteRow *dolly_vet_undelete_tree_row(const DollyVetUndeleteTree *,unsigned index);
void dolly_vet_undelete_tree_close(DollyVetUndeleteTree *);

typedef struct DollyVetUndeleteRequest { uint32_t header,stamp; } DollyVetUndeleteRequest;
typedef enum DollyVetUndeleteResult {
    DOLLY_VET_UNDELETE_REJECTED, DOLLY_VET_UNDELETE_VERIFIED,
    DOLLY_VET_UNDELETE_TARGET_ERROR, DOLLY_VET_UNDELETE_INTERRUPTED
} DollyVetUndeleteResult;
typedef struct DollyVetUndeleteSink {
    void *context;
    /* Bytes are provisional. Stage them privately, before returning.
     * Returning false suppresses further writes for this file. */
    int (*write)(void *,unsigned request,const unsigned char *,uint32_t size);
    /* Publish only VERIFIED. Discard any staged bytes on all other results,
     * including cancellation or a failed source read. */
    void (*finish)(void *,unsigned request,DollyVetUndeleteResult);
} DollyVetUndeleteSink;
/* Re-audits the selected volume before any callback. Inline OFS files
 * require structural matches; FFS requires a complete bounded chain and
 * free, unchanged data blocks. FFS cannot establish historical contents.
 * The source interface cannot write. */
DollyVetReport dolly_vet_undelete_read(DollyBlockSource *,const DollyVetLayout *,const DollyVetHooks *,
    const DollyVetUndeleteRequest *,unsigned count,const DollyVetUndeleteSink *);

/* Experimental SFS file-image export. All bytes remain UNVERIFIED, even
 * after a complete export. Callers must stage provisional bytes, discard
 * on any failure and publish only to a new file outside the source volume. */
typedef enum DollyVetSfsExportResult {
    DOLLY_VET_SFS_EXPORT_REJECTED, DOLLY_VET_SFS_EXPORT_UNVERIFIED,
    DOLLY_VET_SFS_EXPORT_TARGET_ERROR, DOLLY_VET_SFS_EXPORT_INTERRUPTED
} DollyVetSfsExportResult;
typedef struct DollyVetSfsExportRequest {
    unsigned partition; /* one-based RDB position, mandatory even for one partition */
    uint32_t container; /* OBJC block relative to the partition */
    const char *name;   /* exact basename from the report */
} DollyVetSfsExportRequest;
DollyVetSfsExportResult dolly_vet_sfs_export(DollyBlockSource *,const DollyVetHooks *,
    const DollyVetSfsExportRequest *,int (*stage)(void *,const unsigned char *,uint32_t),void *);

enum { DOLLY_VET_SFS_CATALOG_MAX=12, DOLLY_VET_SFS_NAME_MAX=255 };
typedef enum DollyVetSfsEvidence {
    DOLLY_VET_SFS_HISTORICAL, DOLLY_VET_SFS_LINKED
} DollyVetSfsEvidence;
typedef struct DollyVetSfsCandidate {
    unsigned partition;
    uint32_t container, snapshot;
    uint64_t size;
    char name[DOLLY_VET_SFS_NAME_MAX+1];
    DollyVetSfsEvidence evidence;
} DollyVetSfsCandidate;
typedef struct DollyVetSfsCatalog {
    unsigned count;
    DollyVetSfsCandidate items[DOLLY_VET_SFS_CATALOG_MAX];
} DollyVetSfsCatalog;
/* Whole-image read-only audit. Lists only screened exportable candidates. */
DollyVetReport dolly_vet_image_pick_catalog(DollyBlockSource *,const DollyVetHooks *,
    DollyVetPick,void *,DollyVetLayout *,DollyVetSfsCatalog *);
/* Additionally requires the image snapshot presented by the catalog. */
DollyVetSfsExportResult dolly_vet_sfs_export_candidate(DollyBlockSource *,const DollyVetHooks *,
    const DollyVetSfsCandidate *,int (*stage)(void *,const unsigned char *,uint32_t),void *);

/* One preflight and one postflight survey for a selection from the same
 * catalog. stage receives a zero-based index; all outputs are provisional
 * until UNVERIFIED is returned for the entire batch. */
DollyVetSfsExportResult dolly_vet_sfs_export_batch(DollyBlockSource *,const DollyVetHooks *,
    const DollyVetSfsCandidate *const *,unsigned count,
    int (*stage)(void *,unsigned,const unsigned char *,uint32_t),void *);

#endif
