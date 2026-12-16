#ifndef DOLLY_UNFORMAT_PFS_PATCH_H
#define DOLLY_UNFORMAT_PFS_PATCH_H

#include "dolly_unformat_pfs.h"

/* Fits the existing bounded bitmap-journal envelope, but this type is
 * ONLY evidence: it is not a DVM or permission to write anything. */
enum { DOLLY_UNFORMAT_PFS_PATCH_MAX=26, DOLLY_UNFORMAT_PFS_PATCH_BYTES=512 };
typedef struct DollyUnformatPfsPatch {
    uint64_t offset;   /* Absolute within the current whole-disk HDF. */
    unsigned char before[DOLLY_UNFORMAT_PFS_PATCH_BYTES];
    unsigned char after[DOLLY_UNFORMAT_PFS_PATCH_BYTES];
} DollyUnformatPfsPatch;

typedef struct DollyUnformatPfsPatchPlan {
    DollyUnformatPfsPlan proof;
    uint64_t root_start,root_end;
    unsigned count;
    /* Non-root reserved sectors ascending; root cluster tail ascending;
     * root header last, if changed. Undo ordering is exactly reversed.
     * Intermediate states are NOT safe to mount. */
    DollyUnformatPfsPatch patches[DOLLY_UNFORMAT_PFS_PATCH_MAX];
} DollyUnformatPfsPatchPlan;

/* Requires explicit independent trust in the pre-format whole-disk
 * reference. Returns exact, bounded metadata pre/post-images only after
 * the complete shadow audits clean and matches the reference byte for
 * byte. A non-READY call leaves an empty result. No write surface. */
DollyUnformatPfsStatus dolly_unformat_pfs_patch_plan(DollyBlockSource *current,
    DollyBlockSource *reference,unsigned partition,DollyUnformatPfsPoll,void *,
    DollyUnformatPfsPatchPlan *);

#endif
