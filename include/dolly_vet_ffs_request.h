#ifndef DOLLY_VET_FFS_REQUEST_H
#define DOLLY_VET_FFS_REQUEST_H

#include "dolly_disk_vet.h"

#define DOLLY_VET_FFS_REQUEST_VERSION 1u
/* Same state layout; version 2 opts in to independent ownership validation. */
#define DOLLY_VET_FFS_VALIDATE_VERSION 2u

/* Borrowed source and synchronous hooks. Evidence and scratch are allocated
 * with the host allocator, and may be inspected after the segment unloads.
 * No disk writer, destination handle, or module callback crosses the boundary. */
typedef struct VetEntry { uint32_t block, parent; } VetEntry;
typedef struct DollyVetFfsState {
    uint32_t version, size;
    DollyBlockSource *source;
    const DollyVetHooks *hooks;
    DollyVetReport report;
    DollyVetLayout layout;
    DollyVetStage stage;
    DollyBlockStatus last_read_status;
    uint32_t words, pages_count, cached_page, root;
    unsigned char *buf, *bitmap, *claimed, *dircache,*current_metadata;
    uint32_t *pages;
    VetEntry *queue;
    unsigned pending, capacity;
    int incomplete, stopped,history_mode,bitmap_plan_mode;
    unsigned char *bitmap_root_snapshot;
    DollyVetRootChecksumPlan *comment_patch;
    DollyVetCommentDetach *comment_detach;
    uint32_t *bad_cache_owner;
    DollyVetCachePlan *cache_rebuild;
} DollyVetFfsState;

int dolly_vet_ffs_engine(DollyVetFfsState *);
const char *dolly_vet_ffs_dispatch(DollyVetFfsState *);

#endif
