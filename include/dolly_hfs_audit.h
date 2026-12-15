#ifndef DOLLY_HFS_AUDIT_H
#define DOLLY_HFS_AUDIT_H

#include "dolly_block_source.h"

typedef enum DollyHfsAuditStatus {
    DOLLY_HFS_AUDIT_OK,
    DOLLY_HFS_AUDIT_ISSUES,
    DOLLY_HFS_AUDIT_INVALID_SPAN,
    DOLLY_HFS_AUDIT_NOT_STANDARD,
    DOLLY_HFS_AUDIT_READ_ERROR
} DollyHfsAuditStatus;

enum {
    DOLLY_HFS_BAD_PRIMARY = 1u << 0,
    DOLLY_HFS_BAD_ALTERNATE = 1u << 1,
    DOLLY_HFS_MDB_LAYOUT_DIFFERS = 1u << 2,
    DOLLY_HFS_NOT_CLEANLY_UNMOUNTED = 1u << 3,
    DOLLY_HFS_FREE_COUNT_DIFFERS = 1u << 4,
    DOLLY_HFS_BAD_INLINE_EXTENTS = 1u << 5,
    DOLLY_HFS_METADATA_MARKED_FREE = 1u << 6,
    DOLLY_HFS_BAD_EXTENTS_TREE = 1u << 7,
    DOLLY_HFS_BAD_CATALOG_TREE = 1u << 8,
    DOLLY_HFS_TREE_CHECK_INCOMPLETE = 1u << 9,
    DOLLY_HFS_OWNERSHIP_INCOMPLETE = 1u << 10,
    DOLLY_HFS_BAD_CATALOG_RECORD = 1u << 11,
    DOLLY_HFS_SHARED_ALLOCATION = 1u << 12,
    DOLLY_HFS_CLAIMED_BLOCK_FREE = 1u << 13,
    DOLLY_HFS_UNCLAIMED_ALLOCATION = 1u << 14,
    DOLLY_HFS_BAD_OVERFLOW_RECORD = 1u << 15,
    DOLLY_HFS_ERASED_PRIMARY = 1u << 16,
    DOLLY_HFS_SIGNATURE_PRESERVES_BLESSING = 1u << 17,
    DOLLY_HFS_ERASED_ALTERNATE = 1u << 18,
    DOLLY_HFS_BAD_ALTERNATE_SIGNATURE = 1u << 19,
    DOLLY_HFS_BITMAP_REPAIR = 1u << 20,
    DOLLY_HFS_LEAF_BACKLINK_REPAIR = 1u << 21,
    DOLLY_HFS_LEAF_FORWARD_REPAIR = 1u << 22,
    DOLLY_HFS_NODE_MAP_REPAIR = 1u << 23,
    DOLLY_HFS_DIR_VALENCE_REPAIR = 1u << 24,
    DOLLY_HFS_DIR_THREAD_COPY_REPAIR = 1u << 25,
    DOLLY_HFS_INDEX_COPY_REPAIR = 1u << 26,
    DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR = 1u << 27,
    DOLLY_HFS_LEAF_COUNT_COPY_REPAIR = 1u << 28,
    DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR = 1u << 29,
    DOLLY_HFS_FILE_THREAD_COPY_REPAIR = 1u << 30
};

#define DOLLY_HFS_TREE_HEADER_REPAIR UINT32_C(0x80000000)

typedef struct DollyHfsAudit {
    unsigned issues;
    uint32_t allocation_block_bytes, bitmap_sector, allocation_start_sector;
    uint32_t allocated_blocks, free_blocks, recorded_free_blocks;
    uint32_t last_allocated_plus_one; /* Zero if all bits are clear. Not proof of ownership. */
    unsigned bitmap_scanned;
    unsigned trees_checked; /* Bit 0: Extents Overflow. Bit 1: Catalog. */
    uint32_t tree_leaf_records[2];
    unsigned ownership_scanned;
    uint32_t overflow_records_matched;
    uint32_t catalog_files, data_blocks, resource_blocks, unclaimed_blocks, claimed_free_blocks;
} DollyHfsAudit;

/* Only checks the MDB pair, allocation bitmap and six inline metadata
 * extents. A clean result never certifies either B-tree or file ownership.
 * start/bytes describe the exact guest volume, not its containing disk. */
DollyHfsAuditStatus dolly_hfs_audit(DollyBlockSource *source,uint64_t start,
                                   uint64_t bytes,DollyHfsAudit *out);
/* Additionally walks bounded B-tree topology; does not validate logical
 * key order, leaf payloads, ownership, or the tree's allocation bitmap. */
DollyHfsAuditStatus dolly_hfs_audit_trees(DollyBlockSource *source,uint64_t start,
                                         uint64_t bytes,DollyHfsAudit *out);
/* Cross-check file forks (inline and bounded user-file overflow extents)
 * and metadata against the bitmap. Not a complete filesystem validation. */
DollyHfsAuditStatus dolly_hfs_audit_ownership(DollyBlockSource *source,uint64_t start,
                                             uint64_t bytes,DollyHfsAudit *out);
/* Restore candidates additionally require catalog evidence for the MDB's
 * volume name, root counts, next CNID and Classic blessing. */
DollyHfsAuditStatus dolly_hfs_audit_mdb_candidate(DollyBlockSource *source,uint64_t bytes,
                                                 DollyHfsAudit *out);
/* Like the strict MDB audit; emits the independent ownership bitmap only
 * after every supported fork and overflow record has been accounted for.
 * Ownership may be verified even when the on-disk allocation bits differ. */
DollyHfsAuditStatus dolly_hfs_audit_claims(DollyBlockSource *,uint64_t,
                                         DollyHfsAudit *,unsigned char *,size_t);
typedef struct DollyHfsLeafLink {
    uint64_t offset; /* Sector start. */
    uint32_t observed,expected;
    unsigned field; /* Forward at +0, backward at +4. */
} DollyHfsLeafLink;
/* Recover exactly one link only when complete root traversal agrees with
 * every other backward/forward relationship and all declared leaf counts. */
int dolly_hfs_find_leaf_link(DollyBlockSource *,uint64_t,DollyHfsLeafLink *);
enum { DOLLY_HFS_NODE_MAP_START=248, DOLLY_HFS_NODE_MAP_BYTES=256,
       DOLLY_HFS_MAP_NODE_START=14, DOLLY_HFS_MAP_NODE_END=508,
       DOLLY_HFS_MAP_NODE_PADDED_END=506 };
typedef struct DollyHfsNodeMapPatch {
    uint64_t offset; /* Header or map node sector; zero means no differences. */
    unsigned char before[512],after[512];
} DollyHfsNodeMapPatch;
/* Strict proof for both complete node maps. Never clears a bit;
 * accepts edits to at most one sector and no changes to the chain. */
int dolly_hfs_prove_node_maps(DollyBlockSource *,uint64_t,DollyHfsNodeMapPatch *);
typedef enum DollyHfsCatalogGraphStatus {
    DOLLY_HFS_GRAPH_OK, DOLLY_HFS_GRAPH_INCOMPLETE, DOLLY_HFS_GRAPH_BAD_RECORD,
    DOLLY_HFS_GRAPH_BAD_ROOT, DOLLY_HFS_GRAPH_DUPLICATE_ID, DOLLY_HFS_GRAPH_BAD_PARENT,
    DOLLY_HFS_GRAPH_CYCLE, DOLLY_HFS_GRAPH_BAD_THREAD, DOLLY_HFS_GRAPH_BAD_VALENCE,
    DOLLY_HFS_GRAPH_BAD_KEY_ORDER, DOLLY_HFS_GRAPH_ORDER_INCOMPLETE
} DollyHfsCatalogGraphStatus;
/* Read-only catalog relationship check. No script collation or repair. */
DollyHfsCatalogGraphStatus dolly_hfs_audit_catalog_graph(DollyBlockSource *,
                                  uint64_t,uint64_t,uint32_t *bad_cnid);
/* Also prove key order where the measured Roman and CE ASCII ranks
 * agree. An unqualified comparison is a limit, not a corruption claim. */
DollyHfsCatalogGraphStatus dolly_hfs_audit_catalog_order(DollyBlockSource *,
                                  uint64_t,uint64_t,uint32_t *bad_cnid);
const char *dolly_hfs_catalog_graph_description(DollyHfsCatalogGraphStatus);
typedef struct DollyHfsDirValence {
    uint64_t sector_offset;
    uint32_t cnid;
    uint16_t field,observed,expected;
} DollyHfsDirValence;
/* One unambiguous directory item count, with verified graph and keys. */
int dolly_hfs_find_dir_valence(DollyBlockSource *,uint64_t,DollyHfsDirValence *);
typedef struct DollyHfsMissingThread {
    uint64_t header,leaf;
    uint32_t cnid,parent,leaf_records;
    uint16_t slot;
    unsigned char length,type,name[31];
} DollyHfsMissingThread;
/* One missing non-root directory or flagged file thread. Insert only
 * where a verified leaf can retain its original separator. */
int dolly_hfs_find_missing_thread(DollyBlockSource *,uint64_t,DollyHfsMissingThread *);
typedef struct DollyHfsIndexPatch {
    uint64_t sector;
    unsigned field,length;
    unsigned char before[36],after[36];
    uint32_t logical_sector,witness_sector; /* Catalog index mapping, when externally corroborated. */
} DollyHfsIndexPatch;
/* One fixed-size index separator pointing directly to a verified leaf. */
int dolly_hfs_find_index_separator(DollyBlockSource *,uint64_t,DollyHfsIndexPatch *);
DollyHfsAuditStatus dolly_hfs_audit_extent_index(DollyBlockSource *,uint64_t,uint64_t);
/* Identifies a candidate; allocation and node map proof is separate. */
int dolly_hfs_find_extent_separator(DollyBlockSource *,uint64_t,DollyHfsIndexPatch *);
typedef struct DollyHfsLeafHeaderPatch {
    uint64_t header;
    uint32_t observed,expected;
    unsigned field;
} DollyHfsLeafHeaderPatch;
/* A single header count or endpoint mismatch on otherwise intact inline trees. */
int dolly_hfs_find_leaf_header_patch(DollyBlockSource *,uint64_t,int,DollyHfsLeafHeaderPatch *);
int dolly_hfs_verify_node_maps(DollyBlockSource *,uint64_t);
typedef struct DollyHfsFreeCountRepair {
    DollyHfsAudit audit;
    DollyHfsAuditStatus audit_status;
    uint16_t previous_alternate;
    uint32_t repair_sector; /* Non-MDB repair sector, volume-relative. */
    uint16_t repair_field; /* Byte offset of directory valence, index key or B-tree header field. */
    uint32_t repair_aux_sector; /* Catalog thread header, or inline Extents witness. */
    uint32_t repair_logical_sector; /* Catalog index node number; zero without witness. */
    unsigned repair_key_length; /* Expected Pascal length + 1, only when repairing it. */
} DollyHfsFreeCountRepair;
/* Bounded repair routing inside hfs.plugin; never authorizes repair. */
int dolly_hfs_mdb_recovery_candidate(DollyBlockSource *source);
/* Flat HFS Standard with verified ownership. Projects isolated stale
 * free counts, a corroborated MDB signature or erased MDB, proven missing
 * allocation bits in one sector, or a redundant B-tree leaf link.
 * The view borrows the unchanged source; no device/image is patched here. */
const char *dolly_hfs_open_mdb_repair(DollyBlockSource *source,int allow_mdb_recovery,
                                     DollyHfsFreeCountRepair *plan,DollyBlockSource **view);

typedef struct DollyHfsBlessPatch {
    uint64_t offset;
    unsigned length;
    unsigned char before[28],after[28];
} DollyHfsBlessPatch;
/* Return only the validated edit. The caller must hold the
 * source exclusively across planning, write, readback and rollback. */
const char *dolly_hfs_plan_blessing(DollyBlockSource *,uint32_t,DollyHfsBlessPatch *);

const char *dolly_hfs_plan_blessing_at(DollyBlockSource *,uint64_t,uint64_t,uint32_t,DollyHfsBlessPatch *);

/* Internal resize census: visitor receives proved movable user and metadata extent descriptors.
 * Offsets are volume relative, with an optional redundant inline start field.
 * The visitor must discard all collected work if the final audit is not OK. */
typedef int (*DollyHfsResizeExtentFn)(void *context,uint32_t first,uint32_t count,
                                      uint64_t descriptor,uint64_t redundant_start);
DollyHfsAuditStatus dolly_hfs_resize_census(DollyBlockSource *source,uint64_t start,uint64_t bytes,
    DollyHfsAudit *out,unsigned char *map,size_t map_capacity,DollyHfsResizeExtentFn visit,void *context);

typedef enum DollyHfsResizeStatus {
    DOLLY_HFS_RESIZE_GEOMETRY_FITS,
    DOLLY_HFS_RESIZE_SOURCE_UNVERIFIED,
    DOLLY_HFS_RESIZE_TARGET_INVALID,
    DOLLY_HFS_RESIZE_NEEDS_RELOCATION,
    DOLLY_HFS_RESIZE_BITMAP_LIMIT
} DollyHfsResizeStatus;

typedef struct DollyHfsResizePlan {
    DollyHfsAudit audit;
    DollyHfsAuditStatus audit_status;
    uint64_t minimum_sectors, maximum_sectors, target_alternate_mdb_sector;
    uint32_t original_blocks, target_blocks, target_free_blocks;
} DollyHfsResizePlan;

/* Read-only geometry preview, not authorization to write. Sizes are bytes;
 * the report uses guest-relative 512-byte sectors. No block relocation or
 * bitmap expansion beyond the existing gap. Transport limits are separate. */
DollyHfsResizeStatus dolly_hfs_preview_resize(DollyBlockSource *source,uint64_t start,
                                              uint64_t bytes,uint64_t target_bytes,
                                              DollyHfsResizePlan *out);
/* Create and audit a read-only projection of an offline guest volume.
 * The view borrows the source until dolly_block_close(view). The caller
 * must keep it unchanged. NULL means success. No file or device writes. */
const char *dolly_hfs_open_resized_view(DollyBlockSource *source,uint64_t start,
                                       uint64_t bytes,uint64_t target_bytes,
                                       DollyHfsResizePlan *plan,DollyBlockSource **view);
#endif
