#ifndef DOLLY_UNFORMAT_FFS_SELECTIVE_H
#define DOLLY_UNFORMAT_FFS_SELECTIVE_H
#include "dolly_unformat_ffs.h"
enum {
    DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES=16,
    DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES=32,
    DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES=DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES+
        DOLLY_VET_BITMAP_MAX_PAGES+1
};
typedef struct DollyUnformatFfsSelectedHeader {
    uint32_t block; /* Volume-relative regular-file header key. */
    const unsigned char *exact_header; /* 512 trusted reference bytes, borrowed. */
} DollyUnformatFfsSelectedHeader;
typedef struct DollyUnformatFfsSelectivePlan {
    unsigned count,files,directories;
    /* File/directory metadata, bitmap pages, then root; current absolute offsets. */
    DollyVetRootChecksumPlan patch[DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES];
} DollyUnformatFfsSelectivePlan;
/* DOS/0 and DOS/1, same DosType on both inputs. Requires independently trusted stable reference and isolated
 * current readers. READY means the shadow passes audit, not permission to
 * write or undo. This is NOT a valid existing DVM3 payload. */
DollyUnformatFfsResult dolly_unformat_ffs_selective_plan(
    DollyBlockSource *,const DollyVetLayout *,DollyBlockSource *,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,unsigned,const DollyVetHooks *,
    DollyUnformatFfsSelectivePlan *);
/* Like plan(), also binds each header to the exact reviewed path.
 * Refuses aliases, substituted parent paths and unknown directory guesses. */
DollyUnformatFfsResult dolly_unformat_ffs_selective_review(
    DollyBlockSource *,const DollyVetLayout *,DollyBlockSource *,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,
    const DollyVetHooks *,DollyUnformatFfsSelectivePlan *);
int dolly_unformat_ffs_selective_same(const DollyUnformatFfsSelectivePlan *,
                                    const DollyUnformatFfsSelectivePlan *);
#endif
