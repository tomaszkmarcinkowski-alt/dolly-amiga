#ifndef DOLLY_UNFORMAT_FFS_H
#define DOLLY_UNFORMAT_FFS_H

#include "dolly_disk_vet.h"

typedef enum DollyUnformatFfsResult {
    DOLLY_UNFORMAT_FFS_REFUSED = 0,
    DOLLY_UNFORMAT_FFS_READY,
    DOLLY_UNFORMAT_FFS_STOPPED
} DollyUnformatFfsResult;

enum { DOLLY_UNFORMAT_FFS_MAX_PATCHES = DOLLY_VET_BITMAP_MAX_PAGES + 1 };
typedef struct DollyUnformatFfsPlan {
    unsigned count;
    /* Bitmap pages first; root last. Offsets refer to the current source. */
    DollyVetRootChecksumPlan patches[DOLLY_UNFORMAT_FFS_MAX_PATCHES];
} DollyUnformatFfsPlan;

/* Builds a read-only proposal for a freshly quick-formatted DOS/0..7
 * volume and an independently trusted pre-format reference. Both audits
 * must pass, the current tree must be empty and the old one nonempty.
 * All bytes outside the shared root, inline bitmap pages and qualifying root cache must match.
 * No journal/write authority is conferred by READY. */
DollyUnformatFfsResult dolly_unformat_ffs_plan(DollyBlockSource *,
    const DollyVetLayout *, DollyBlockSource *, const DollyVetLayout *,
    const DollyVetHooks *, DollyUnformatFfsPlan *);

/* Offline RDB selected partition only. The caller must obtain and verify
 * the persistent journal on another durable volume before any write.
 * Both apply and cold undo require the independently trusted reference. */
int dolly_unformat_ffs_journal_plan(DollyBlockSource *, const DollyVetLayout *,
    DollyBlockSource *, const DollyVetLayout *, const DollyVetHooks *,
    const char *endpoint, uint32_t map_crc, DollyVetBitmapJournal *);
DollyVetSectorResult dolly_unformat_ffs_disk_write(DollyBlockSource *,
    DollyBlockSource *, const DollyVetLayout *, const DollyVetBitmapJournal *,
    const DollyVetSectorIO *, int verified_external_journal, int undo,
    int (*poll)(void *,uint64_t), void *);

#endif
