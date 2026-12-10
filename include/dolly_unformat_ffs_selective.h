#ifndef DOLLY_UNFORMAT_FFS_SELECTIVE_H
#define DOLLY_UNFORMAT_FFS_SELECTIVE_H
#include "dolly_unformat_ffs.h"
/* Classic DOS/0–3 eligibility, including native Start over. Cached
 * DOS/4–5 support Apply and IFF Resume, but not native Start over. */
static inline int dolly_unformat_selective_type(uint32_t type) {
    return type>=UINT32_C(0x444f5300) && type<=UINT32_C(0x444f5303);
}
static inline int dolly_unformat_selective_cached(uint32_t type) {
    return type==UINT32_C(0x444f5304) || type==UINT32_C(0x444f5305);
}
static inline int dolly_unformat_selective_long_names(uint32_t type) {
    return type==UINT32_C(0x444f5306) || type==UINT32_C(0x444f5307);
}
static inline int dolly_unformat_selective_native_apply_type(uint32_t type) {
#if defined(DOLLY_QA_GUI_UNFORMAT) && defined(DOLLY_QA_LNFS_UNFORMAT)
    if(dolly_unformat_selective_long_names(type))return 1;
#endif
    return dolly_unformat_selective_type(type) || dolly_unformat_selective_cached(type);
}
static inline int dolly_unformat_selective_staged_type(uint32_t type) {
    return dolly_unformat_selective_native_apply_type(type) ||
           dolly_unformat_selective_long_names(type);
}
static inline int dolly_unformat_selective_intl(uint32_t type) {
    return type==UINT32_C(0x444f5302) || type==UINT32_C(0x444f5303);
}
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
/* DOS/0 through DOS/7, same DosType on both inputs. DOS/6–7 are
 * limited to the guarded staged-image writer. Requires independently trusted stable
 * reference and isolated current readers. READY means the shadow passes audit, not permission to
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
