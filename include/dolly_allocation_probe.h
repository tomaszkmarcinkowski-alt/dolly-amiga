#ifndef DOLLY_ALLOCATION_PROBE_H
#define DOLLY_ALLOCATION_PROBE_H

#include "dolly_block_source.h"

typedef enum DollyAllocationFamily {
    DOLLY_ALLOCATION_UNKNOWN, DOLLY_ALLOCATION_PFS, DOLLY_ALLOCATION_SFS
} DollyAllocationFamily;

#define DOLLY_PFS2_ROOT_TYPE UINT32_C(0x50465302)

/* Positions are relative to the start of the volume, in filesystem blocks. */
typedef struct DollyAllocationRange {
    uint32_t first, blocks;
} DollyAllocationRange;

typedef struct DollyAllocationReport {
    uint32_t block_bytes, blocks, occupied, highest_occupied;
    uint32_t outside_destination;
    uint32_t copy_ranges;
    DollyAllocationRange first_range, last_range;
    int end_root_outside;
    uint32_t pfs_disk_type,pfs_reserved_block_bytes;
} DollyAllocationReport;

typedef struct DollySfsVolume {
    uint32_t object_block;
    char label[32];
} DollySfsVolume;

enum DollyPfs3ResizeIssue {
    DOLLY_PFS3_RESIZE_RESERVED_AREA = 1u << 0,
    DOLLY_PFS3_RESIZE_OCCUPIED_TAIL = 1u << 1,
    DOLLY_PFS3_RESIZE_INDEX_LIMIT   = 1u << 2,
    DOLLY_PFS3_RESIZE_RESERVE_SHORT = 1u << 3,
    DOLLY_PFS3_RESIZE_SPARSE_BITMAP = 1u << 4,
    DOLLY_PFS3_RESIZE_FREE_MARGIN   = 1u << 5,
    DOLLY_PFS3_RESIZE_RESERVE_COUNT = 1u << 6,
    DOLLY_PFS3_RESIZE_DELETED_TAIL  = 1u << 7,
    DOLLY_PFS3_RESIZE_DELETED_MAP   = 1u << 8,
    DOLLY_PFS3_RESIZE_PENDING      = 1u << 9,
    DOLLY_PFS3_RESIZE_STORED_GEOMETRY = 1u << 10,
    DOLLY_PFS3_RESIZE_SHARED_DELETED_ANODE = 1u << 11,
    DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE   = 1u << 12
};

enum { DOLLY_PFS3_DELDIR_BLOCK_LIMIT=32 };

typedef struct DollyPfs3ResizeReport {
    DollyAllocationReport allocation;
    uint32_t destination_blocks,destination_free;
    uint32_t source_bitmap_pages,destination_bitmap_pages,destination_index_blocks,index_limit;
    uint32_t reserved_block_bytes,additional_reserved_blocks,declared_reserved_free,bitmap_reserved_free;
    uint32_t released_reserved_blocks;
    uint32_t deleted_entries,deleted_outside,deleted_reused;
    /* Affected entries that passed the current read-only cleanup checks. */
    uint32_t deleted_cleanup_candidates;
    /* Indexed by deleted-directory block sequence; bit n represents entry n.
     * Populated only after the preliminary audit succeeds. */
    uint32_t deleted_cleanup_slots[DOLLY_PFS3_DELDIR_BLOCK_LIMIT];
    uint32_t special_entries_unchecked;
    int directory_tree_verified;
    uint32_t stored_heads,stored_blocks_per_track,stored_low_cyl,stored_high_cyl;
    int stored_geometry_valid;
    uint32_t issues;
    /* Blocks read by the audit, in read order. Staged hash is set only on success. */
    uint32_t metadata_fingerprint,staged_metadata_fingerprint;
} DollyPfs3ResizeReport;

DollyAllocationFamily dolly_allocation_family(uint32_t dos_type);

/* Read the signature from one sector at the RDB reserved-block position.
 * The signature only classifies the layout. Validate it before use. */
DollyBlockStatus dolly_pfs_read_root_type(DollyBlockSource *source,uint64_t start,
    uint64_t length,uint32_t block_bytes,uint32_t reserved,uint32_t *type);

/* Identify an existing volume for overwrite review from its boot and
 * root sectors. A zero result means unrecognized. An unreadable label
 * is empty. This does not qualify the filesystem for mounting or edits. */
uint32_t dolly_pfs_overwrite_info(DollyBlockSource *source,uint64_t start,
    uint64_t length,uint32_t block_bytes,uint32_t reserved,char label[32]);

/* Returns NULL on success. No trusted allocation data is returned on failure. */
const char *dolly_allocation_probe(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,uint32_t reserved,uint64_t destination_bytes,
    DollyAllocationReport *report,void (*progress)(unsigned));

/* Relative byte ranges arrive in order. Keep them provisional until the
 * complete bitmap and its free count have been validated. */
typedef int (*DollyAllocationVisit)(void *context,uint64_t offset,uint64_t length);
const char *dolly_pfs3_copy_plan(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyAllocationReport *report,void (*progress)(unsigned),DollyAllocationVisit visit,void *context,
    uint32_t *fingerprint);
/* Read-only limits for supported PFS/3 layouts, including the reserved
 * bitmap and sector references retained for deleted files. */
const char *dolly_pfs3_resize_preview(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,DollyPfs3ResizeReport *report,void (*progress)(unsigned));
/* Stage a resize of a supported PFS/3 layout as a read-only volume.
 * The caller retains and isolates source until the view is closed.
 * A completed preflight is returned in report even if staging is refused. */
const char *dolly_pfs3_open_resized_source(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,DollyPfs3ResizeReport *report,DollyBlockSource **view,
    void (*progress)(unsigned));
typedef struct DollyPfs3RdbGeometry {
    uint64_t start_bytes;
    uint32_t heads,blocks_per_track,low_cyl,high_cyl;
} DollyPfs3RdbGeometry;
/* Validate stored geometry for a zero-based, bounded Smart Copy source.
 * When view is requested, return an overlay only if the stored fields
 * need updating. The caller retains the source until the view is closed. */
const char *dolly_pfs3_copy_geometry(DollyBlockSource *source,
    const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    DollyBlockSource **view,uint32_t *fingerprint);
/* Experimental opt-in staging. Only the read-only view drops qualified
 * deleted entries. Stored geometry requires both verified RDB endpoints.
 * The reviewed preview and output report must be distinct. The caller
 * retains and isolates the source. */
const char *dolly_pfs3_stage_cleanup_resize(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    const DollyPfs3ResizeReport *reviewed,DollyPfs3ResizeReport *report,DollyBlockSource **view);
/* Preview-only staging of stored geometry using verified 512-byte RDB
 * endpoints. The reader uses absolute device offsets or exposes the
 * entire partition as a zero-based extent of exactly length bytes. */
const char *dolly_pfs3_preview_rdb_resize(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    DollyPfs3ResizeReport *report,DollyBlockSource **view,void (*progress)(unsigned));
/* Verify the PFS/3 Smart Copy layout and read its volume label.
 * The root is at relative block 2, using 512-byte blocks. */
const char *dolly_pfs3_mount_info(DollyBlockSource *source,uint64_t start,uint64_t length,
    char label[32]);
/* Edit only the length-prefixed label in a verified PFS/1 root sector. */
int dolly_pfs3_rename_volume(void *block,size_t bytes,const char *old_label,const char *new_label);

/* Geometry supported by the SFS write planners and destination verification. */
int dolly_sfs_supported_block_size(uint32_t dos_type,uint64_t block_bytes);
/* Recognize the volume from a matching root for overwrite review.
 * The label is empty if the root object cannot supply a valid label. */
int dolly_sfs_overwrite_info(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,char label[32]);
/* Read-only root evidence. Even a structurally valid lone root is only a
 * candidate; the report never authorizes repair or proves file ownership. */
typedef enum DollySfsRootStatus {
    DOLLY_SFS_ROOT_UNREADABLE,
    DOLLY_SFS_ROOT_BAD_IDENTITY,
    DOLLY_SFS_ROOT_BAD_CHECKSUM,
    DOLLY_SFS_ROOT_UNSUPPORTED_VERSION,
    DOLLY_SFS_ROOT_WRONG_GEOMETRY,
    DOLLY_SFS_ROOT_CANDIDATE
} DollySfsRootStatus;
typedef struct DollySfsRootAudit {
    DollySfsRootStatus first,last;
    uint32_t last_block;
    int anchors_agree;
    int allocation_checked, counter_mismatch;
    uint32_t bitmap,admin,object,extent,index;
    const char *allocation_problem;
} DollySfsRootAudit;
/* start is the reader offset; volume_start is the partition's absolute byte
 * position on disk. A successful call can still report incomplete evidence. */
const char *dolly_sfs_audit_roots(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t volume_start,uint32_t dos_type,uint32_t block_bytes,DollySfsRootAudit *audit);
/* source starts at offset zero; volume_start is its absolute disk position.
 * Requires a clean transaction marker even when visit is NULL. */
const char *dolly_sfs_copy_plan(DollyBlockSource *source,uint64_t volume_start,uint32_t dos_type,
    uint32_t block_bytes,DollyAllocationReport *report,void (*progress)(unsigned),
    DollyAllocationVisit visit,void *context,uint32_t *fingerprint);
/* Recheck the allocation metadata read by the strict PFS/3 or SFS copy plan. */
const char *dolly_allocation_verify_copy(DollyBlockSource *target,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,uint32_t expected_fingerprint);
/* Validate a clean volume at an absolute offset in a whole-device reader. */
const char *dolly_sfs_volume_info(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,DollySfsVolume *volume);
/* Edit only a verified root object block from a clean, offline volume.
 * Failure leaves the buffer unchanged. */
int dolly_sfs_rename_volume(void *block,uint32_t dos_type,uint32_t block_bytes,uint32_t object_block,
    const char *old_label,const char *new_label);
/* Read-only view with both SFS roots staged for an equal-size move. The caller
 * retains the original source and keeps it isolated until copying finishes. */
const char *dolly_sfs_open_relocated_source(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t from,uint64_t to,uint32_t dos_type,uint32_t block_bytes,DollyBlockSource **view);

/* PFS-only audit ceiling (8 GiB at 512 bytes). The two per-sector
 * bitsets together require at most 4 MiB; other bounded maps are extra. */
/* Keep relocation planning bounded on classic machines. The ownership
 * bitsets each need at most 2 KiB at this 512-byte-sector qualification limit. */
#define DOLLY_PFS_RELOCATION_MAX_BLOCKS UINT32_C(16384)
#define DOLLY_PFS_AUDIT_MAX_BLOCKS UINT32_C(16777216)

/* Read-only check of PFS/1 allocation and its reachable regular file tree.
 * Messages and block offsets are borrowed and relative to the partition.
 * Phase/poll events have no message. Returning false stops the audit. */
typedef enum DollyPfsAuditLevel {
    DOLLY_PFS_AUDIT_INFO, DOLLY_PFS_AUDIT_ISSUE, DOLLY_PFS_AUDIT_LIMIT,
    DOLLY_PFS_AUDIT_BITMAP_PHASE, DOLLY_PFS_AUDIT_ENTRIES_PHASE, DOLLY_PFS_AUDIT_POLL
} DollyPfsAuditLevel;
typedef int (*DollyPfsAuditNotify)(void *,DollyPfsAuditLevel,uint32_t,const char *);
int dolly_pfs3_audit(DollyBlockSource *,uint64_t start,uint64_t length,
                      DollyPfsAuditNotify,void *);

/* Read-only reference-assisted scope check. Both PFS/3 states must be
 * clean, have the same reserved/data boundaries, and differ only inside
 * the reserved metadata area (not even the boot sectors may differ).
 * The live tree must be empty and the trusted reference nonempty.
 * The result cannot be submitted to a writer. */
typedef struct DollyPfsUnformatReport {
    uint32_t first_metadata, past_metadata, changed_metadata;
    uint32_t reference_entries;
} DollyPfsUnformatReport;
int dolly_pfs3_unformat_scope(DollyBlockSource *current,uint64_t current_start,
    DollyBlockSource *reference,uint64_t reference_start,uint64_t length,
    DollyPfsAuditNotify,void *,DollyPfsUnformatReport *);

/* Read-only forensic evidence from a clean, empty PFS volume. Counts
 * detached root directory records and corroboration through a surviving
 * index/anode pair, never a choice of historical generation or a write plan. */
typedef struct DollyPfsUnformatSurvey {
    uint32_t first_metadata, past_metadata, scanned_slots;
    uint32_t detached_roots, indexed_roots, broken_root_indexes;
    /* Only valid when exactly one root was corroborated; partition-relative. */
    uint32_t root_sector, index_sector, anode_sector, root_datestamp;
    /* Compact single-MI layouts only. Evidence, not authorization. */
    uint32_t candidate_bitmaps, matching_bitmaps, corroborated_entries, bitmap_sector;
} DollyPfsUnformatSurvey;
int dolly_pfs3_unformat_survey(DollyBlockSource *,uint64_t start,uint64_t length,
    DollyPfsAuditNotify,void *,DollyPfsUnformatSurvey *);

/* Bounded preview of an audited projection, not a selection or write plan.
 * Entries preserve order of discovery. Escaped paths are for display only. */
enum { DOLLY_PFS_UNFORMAT_PREVIEW_MAX=32 };
typedef enum DollyPfsUnformatEntryKind {
    DOLLY_PFS_UNFORMAT_FILE,DOLLY_PFS_UNFORMAT_DRAWER,
    DOLLY_PFS_UNFORMAT_FILE_LINK,DOLLY_PFS_UNFORMAT_DRAWER_LINK
} DollyPfsUnformatEntryKind;
typedef struct DollyPfsUnformatReview {
    unsigned count,omitted;
    struct {
        uint32_t node,bytes,sector,entry_offset;
        DollyPfsUnformatEntryKind kind;
        char path[256];
    } rows[DOLLY_PFS_UNFORMAT_PREVIEW_MAX];
} DollyPfsUnformatReview;

/* Read-only projection of a corroborated, compact PFS/3 candidate.
 * The caller keeps source open and immutable until the view is closed.
 * No payload is copied; the view has the same size as the source. */
int dolly_pfs3_unformat_open_candidate(DollyBlockSource *,uint64_t start,uint64_t length,
    DollyPfsAuditNotify,void *,DollyBlockSource **view);
int dolly_pfs3_unformat_open_candidate_review(DollyBlockSource *,uint64_t start,uint64_t length,
    DollyPfsAuditNotify,void *,DollyBlockSource **view,DollyPfsUnformatReview *);

typedef struct DollyPfsUnformatOmission {
    uint32_t node;
    const char *path; /* Exact rendered path from the verified review. */
} DollyPfsUnformatOmission;

/* One audited overlay for the entire selection. No payload writes.
 * At least one regular file must remain; links, truncated reviews,
 * ambiguous owners, and oversized patch footprints are refused. */
int dolly_pfs3_unformat_preview_omit_many(DollyBlockSource *,uint64_t start,uint64_t length,
    const DollyPfsUnformatOmission *,unsigned,DollyPfsAuditNotify,void *,
    DollyBlockSource **view,DollyPfsUnformatReview *);

/* Host/diagnostic selective projection; no write authorization or IFF.
 * Omits one reviewed regular file in a compact, fully checked tree.
 * Its directory block, anode block and at most one bitmap page are
 * copied into the overlay; surviving payload is never modified. */
int dolly_pfs3_unformat_preview_omit(DollyBlockSource *,uint64_t start,uint64_t length,
    uint32_t node,const char *reviewed_path,DollyPfsAuditNotify,void *,
    DollyBlockSource **view,DollyPfsUnformatReview *);


/* Typed evidence, not a repair authorization. Filled only after the
 * isolated mismatch and stable root have been verified. */
typedef struct DollyPfsCounterEvidence {
    uint32_t observed;
    unsigned char root[512];
    int has_stored_geometry;
    uint32_t stored_heads,stored_track,stored_low_cyl;
} DollyPfsCounterEvidence;
int dolly_pfs3_audit_counter(DollyBlockSource *,uint64_t start,uint64_t length,
    DollyPfsAuditNotify,void *,DollyPfsCounterEvidence *);

/* Optional diagnostics only: survey one missing PFS/3 MI link without
 * satisfying the live audit or producing patches. */
int dolly_pfs3_audit_with_missing_mi_survey(DollyBlockSource *,uint64_t,uint64_t,
    DollyPfsAuditNotify,void *);

/* Read-only proposal. The callback receives partition-relative 512-byte
 * metadata sectors. Discard all proposals unless the audit succeeds. */
typedef struct DollyPfsBitmapEvidence {
    int (*patch)(void *,uint32_t,const unsigned char *,const unsigned char *);
    void *context;
    uint32_t newly_used;
} DollyPfsBitmapEvidence;
int dolly_pfs3_audit_bitmap(DollyBlockSource *,uint64_t,uint64_t,
    DollyPfsAuditNotify,void *,DollyPfsBitmapEvidence *);

/* Target supplied by the active root, never by scanning orphan blocks. */
typedef struct DollyPfsIndexSequenceEvidence {
    uint32_t sector, width, expected;
    unsigned char index[1024], root[512];
} DollyPfsIndexSequenceEvidence;
int dolly_pfs3_audit_index_sequence(DollyBlockSource *,uint64_t,uint64_t,
    DollyPfsAuditNotify,void *,DollyPfsIndexSequenceEvidence *);

typedef struct DollySfsResizeReport {
    DollyAllocationReport allocation;
    uint32_t source_fingerprint,staged_fingerprint;
    uint32_t source_bitmap_pages,destination_bitmap_pages;
    uint32_t source_bitmap_block,destination_bitmap_block;
    uint32_t recycled_files,recycled_blocks;
    uint32_t shrink_tail_occupied,recycled_tail_blocks;
    /* Block-count floors with other allocations fixed. Zero is unavailable. */
    uint32_t placement_minimum,placement_minimum_without_recycled;
    int shrink_tail_checked,recycled_tail_verified;
} DollySfsResizeReport;

/* True when verified recycled file data accounts for the shrink blocker.
 * The caller still needs to qualify and review the cleanup operation. */
int dolly_sfs_resize_can_try_recycle(const DollySfsResizeReport *report,uint64_t target_bytes,
                                    uint32_t block_bytes);

typedef struct DollySfsRecycleFile {
    char name[256];
    uint64_t bytes;
    uint32_t object_id,allocated_blocks,tail_blocks;
} DollySfsRecycleFile;

/* Read-only purge plan. Visits only after the complete plan is verified.
 * The file record is borrowed for the duration of the callback. */
const char *dolly_sfs_plan_purge(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t target_bytes,uint32_t dos_type,uint32_t block_bytes,DollySfsResizeReport *report,
    void (*visit)(const DollySfsRecycleFile *,void *),void *context);

/* Stage a clean SFS/0 v3 or SFS/2 v4 volume at a new size and position.
 * Growth can move the bitmap to the added area. Shrink can move it to
 * consecutive free blocks in the retained area.
 * A checked shrink tail and recycle-bin counts are returned even if staging
 * fails later. The tail includes the new end root position and excludes
 * the old end root and bitmap pages released by the plan.
 * The caller owns and isolates the source until the read-only view is closed. */
const char *dolly_sfs_open_resized_source(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t from,uint64_t to,uint64_t destination_bytes,uint32_t dos_type,uint32_t block_bytes,
    DollyBlockSource **view,
    DollySfsResizeReport *report,void (*progress)(unsigned));
const char *dolly_sfs_verify_resize(DollyBlockSource *target,uint64_t start,uint64_t length,uint32_t dos_type,
    const DollySfsResizeReport *report);

/* Read-only check of an offline working copy at the same disk position
 * as the source image. On success, return a verified shrink plan and
 * the number of blocks freed by the handler. Both readers stay open. */
const char *dolly_sfs_check_purged_copy(DollyBlockSource *source,DollyBlockSource *working,
    uint64_t start,uint64_t length,uint64_t target_bytes,uint32_t dos_type,uint32_t block_bytes,
    DollySfsResizeReport *report,uint32_t *released_blocks);
/* The source reader may start at the partition, even with a nonzero
 * absolute start. The working image keeps the volume at that absolute
 * start, or is a partition-sized file relocated to zero. Only the
 * volume is compared. The view borrows the offline working image. */
const char *dolly_sfs_open_purged_source(DollyBlockSource *source,DollyBlockSource *working,
    uint64_t source_offset,uint64_t start,uint64_t length,uint64_t destination_start,uint64_t target_bytes,
    uint32_t dos_type,uint32_t block_bytes,DollySfsResizeReport *report,uint32_t *released_blocks,
    DollyBlockSource **view);

/* Stage a shrink with the audited recycle-bin entries removed in memory.
 * The view owns its metadata and borrows the isolated source. */
const char *dolly_sfs_open_without_recycled(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t start,uint64_t destination_start,uint64_t target_bytes,uint32_t dos_type,uint32_t block_bytes,
    DollySfsResizeReport *report,uint32_t *released_blocks,DollyBlockSource **view);

#endif
