#ifndef DOLLY_AMIGA_HFS_THREAD_H
#define DOLLY_AMIGA_HFS_THREAD_H

#include "dolly_amiga_hfs.h"

typedef struct DollyAmigaHfsThreadResult {
    DollyHfsThreadReplay replay;
    int journal_published,write_attempted;
    unsigned applied;
    char error[192];
} DollyAmigaHfsThreadResult;

/* The caller keeps owned AmigaDOS locks for the selected detached FileDisk
 * and the journal drawer. The drawer must be on a different non-RAM volume.
 * The name is a single component, never a pathname or assignment. */
int dolly_amiga_hfs_thread_preview(BPTR target,BPTR drawer,const char *name,
    DollyHfsThreadJournal *reviewed,int restore,DollyAmigaHfsThreadResult *result);
/* May replace target_lock with a verified shared lock or clear it on a
 * replacement/race. The journal is never removed, including on success.
 * A new journal requires the unchanged preimage and may never overwrite. */
int dolly_amiga_hfs_thread_apply(BPTR *target_lock,BPTR drawer,const char *name,
    const DollyHfsThreadJournal *reviewed,int restore,int undo,DollyAmigaHfsThreadResult *result);
#endif
