#ifndef DOLLY_SFS_RESCUE_HDF_H
#define DOLLY_SFS_RESCUE_HDF_H
#include "dolly_disk_vet.h"

enum { DOLLY_SFS_RESCUE_HDF_BATCH=16384 };
typedef struct DollySfsRescueHdf DollySfsRescueHdf;

/* Plans a fresh DOS/1 RDB image from linked evidence only. No I/O. */
const char *dolly_sfs_rescue_hdf_plan(const DollyVetSfsCandidate *const *,unsigned,
                                     DollySfsRescueHdf **);
typedef struct DollyRebuildHdfEntry {
    const char *name;
    uint32_t size;
    int parent; /* -1 for root, otherwise an earlier directory entry */
    int directory;
} DollyRebuildHdfEntry;
enum { DOLLY_REBUILD_HDF_MAX_ENTRIES=256, DOLLY_REBUILD_HDF_MAX_FILES=128 };
/* Fresh FFS RDB image from exact selected paths. Payload chunks arrive in
 * non-directory entry order. Nothing is written during planning. */
const char *dolly_rebuild_hdf_plan(const DollyRebuildHdfEntry *,unsigned,
                                   uint32_t source_type,DollySfsRescueHdf **);
uint64_t dolly_sfs_rescue_hdf_size(const DollySfsRescueHdf *);
/* Sends full, ordered batches to a provisional sink; user cancellation or
 * sink refusal is sticky. The caller owns cleanup and final publication. */
int dolly_sfs_rescue_hdf_begin(DollySfsRescueHdf *,
    int (*write)(void *,uint64_t,const void *,size_t),int (*poll)(void *),void *);
int dolly_sfs_rescue_hdf_stage(void *,unsigned,const unsigned char *,uint32_t);
int dolly_sfs_rescue_hdf_finish(DollySfsRescueHdf *);
void dolly_sfs_rescue_hdf_free(DollySfsRescueHdf *);
#endif
