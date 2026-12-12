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
    DOLLY_HFS_METADATA_MARKED_FREE = 1u << 6
};

typedef struct DollyHfsAudit {
    unsigned issues;
    uint32_t allocation_block_bytes;
    uint32_t allocated_blocks, free_blocks, recorded_free_blocks;
    uint32_t last_allocated_plus_one; /* Zero if all bits are clear. Not proof of ownership. */
    unsigned bitmap_scanned;
} DollyHfsAudit;

/* Only checks the MDB pair, allocation bitmap and six inline metadata
 * extents. A clean result never certifies either B-tree or file ownership.
 * start/bytes describe the exact guest volume, not its containing disk. */
DollyHfsAuditStatus dolly_hfs_audit(DollyBlockSource *source,uint64_t start,
                                   uint64_t bytes,DollyHfsAudit *out);
#endif
