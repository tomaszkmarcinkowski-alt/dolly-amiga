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
    return dolly_unformat_selective_type(type) || dolly_unformat_selective_cached(type) ||
           dolly_unformat_selective_long_names(type);
}
static inline int dolly_unformat_selective_staged_type(uint32_t type) {
    return dolly_unformat_selective_native_apply_type(type);
}
static inline int dolly_unformat_selective_intl(uint32_t type) {
    return type==UINT32_C(0x444f5302) || type==UINT32_C(0x444f5303);
}
enum {
    DOLLY_UNFORMAT_FFS_NATIVE_LONG_NAME_MAX=106,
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
/* DOS/0 through DOS/7, same DosType on both inputs. Requires independently trusted stable
 * reference and isolated current readers. READY means the shadow passes audit, not permission to
 * write or undo. This is NOT a valid existing DVM3 payload. */
DollyUnformatFfsResult dolly_unformat_ffs_selective_plan(
    DollyBlockSource *,const DollyVetLayout *,DollyBlockSource *,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,unsigned,const DollyVetHooks *,
    DollyUnformatFfsSelectivePlan *);
/* Like plan(), but qualify each selected LNFS file and ancestor for
 * in-place use under the tested native name limit. No name is altered. */
DollyUnformatFfsResult dolly_unformat_ffs_selective_plan_native(
    DollyBlockSource *,const DollyVetLayout *,DollyBlockSource *,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,unsigned,const DollyVetHooks *,
    DollyUnformatFfsSelectivePlan *);
/* Like plan(), also binds each header to the exact reviewed path.
 * Refuses aliases, substituted parent paths and unknown directory guesses. */
DollyUnformatFfsResult dolly_unformat_ffs_selective_review(
    DollyBlockSource *,const DollyVetLayout *,DollyBlockSource *,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,
    const DollyVetHooks *,DollyUnformatFfsSelectivePlan *);
/* Read-only partial DOS/0, DOS/2, DOS/4 or DOS/6 projection on an isolated current
 * volume. Requires an empty, clean root and explicit nonempty files with
 * exact surviving headers/paths, rooted through a retained drawer hash
 * chain. Applies the native long-name limit to DOS/6. Does not prove
 * historical freshness or authorize writes. */
DollyUnformatFfsResult dolly_unformat_ofs_local_review(
    DollyBlockSource *,const DollyVetLayout *,const DollyUnformatFfsSelectedHeader *,
    const char *const *,unsigned,const DollyVetHooks *,DollyUnformatFfsSelectivePlan *);
/* Read-only rederivation by key, only for replay of an independently
 * approved selection on its digest-verified original view. */
DollyUnformatFfsResult dolly_unformat_ofs_local_rederive(
    DollyBlockSource *,const DollyVetLayout *,const DollyUnformatFfsSelectedHeader *,
    unsigned,const DollyVetHooks *,DollyUnformatFfsSelectivePlan *);
int dolly_unformat_ffs_selective_same(const DollyUnformatFfsSelectivePlan *,
                                    const DollyUnformatFfsSelectivePlan *);
#endif
