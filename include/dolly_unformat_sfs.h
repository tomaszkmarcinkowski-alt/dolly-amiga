#ifndef DOLLY_UNFORMAT_SFS_H
#define DOLLY_UNFORMAT_SFS_H

#include "dolly_disk_vet.h"

enum { DOLLY_UNFORMAT_SFS_MAX_PATCHES = 64 };

typedef enum DollyUnformatSfsResult {
    DOLLY_UNFORMAT_SFS_REFUSED = 0,
    DOLLY_UNFORMAT_SFS_READY,
    DOLLY_UNFORMAT_SFS_STOPPED,
    DOLLY_UNFORMAT_SFS_IO_ERROR
} DollyUnformatSfsResult;

typedef struct DollyUnformatSfsPlan {
    unsigned count;
    DollyVetRootChecksumPlan patches[DOLLY_UNFORMAT_SFS_MAX_PATCHES];
} DollyUnformatSfsPlan;

/*
 * For two immutable whole-disk images with the same selected RDB layout and an
 * independently trusted full pre-format reference. Only the supported
 * same-variant SFS/0 or SFS/2 quick-format metadata footprint may differ.
 * All bytes outside the selected partition must be identical. The current
 * volume must be pristine and empty apart from its scaffold.
 * A READY plan does not authorize an in-place write.
 */
DollyUnformatSfsResult dolly_unformat_sfs_plan(DollyBlockSource *,
    const DollyVetLayout *, DollyBlockSource *, const DollyVetLayout *,
    const DollyVetHooks *, DollyUnformatSfsPlan *);

/* Revalidate the proposal against both source images, then write only to a
 * caller-owned new staging file. The caller must delete on any failure,
 * close and reopen read-only, call verify, then publish without overwriting.
 * These APIs cannot write to either source image. */
typedef int (*DollyUnformatSfsStage)(void *, const void *, size_t);
DollyUnformatSfsResult dolly_unformat_sfs_stage(DollyBlockSource *,
    const DollyVetLayout *, DollyBlockSource *, const DollyVetLayout *,
    const DollyVetHooks *, const DollyUnformatSfsPlan *,
    DollyUnformatSfsStage, void *);
DollyUnformatSfsResult dolly_unformat_sfs_verify(DollyBlockSource *,
    DollyBlockSource *, const DollyVetLayout *, const DollyVetHooks *);

#endif
