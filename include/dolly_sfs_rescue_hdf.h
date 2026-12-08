#ifndef DOLLY_SFS_RESCUE_HDF_H
#define DOLLY_SFS_RESCUE_HDF_H
#include "dolly_disk_vet.h"

enum { DOLLY_SFS_RESCUE_HDF_BATCH=16384 };
typedef struct DollySfsRescueHdf DollySfsRescueHdf;

/* Plans a fresh DOS/1 RDB image from linked evidence only. No I/O. */
const char *dolly_sfs_rescue_hdf_plan(const DollyVetSfsCandidate *const *,unsigned,
                                     DollySfsRescueHdf **);
uint64_t dolly_sfs_rescue_hdf_size(const DollySfsRescueHdf *);
/* Sends full, ordered batches to a provisional sink; user cancellation or
 * sink refusal is sticky. The caller owns cleanup and final publication. */
int dolly_sfs_rescue_hdf_begin(DollySfsRescueHdf *,
    int (*write)(void *,uint64_t,const void *,size_t),int (*poll)(void *),void *);
int dolly_sfs_rescue_hdf_stage(void *,unsigned,const unsigned char *,uint32_t);
int dolly_sfs_rescue_hdf_finish(DollySfsRescueHdf *);
void dolly_sfs_rescue_hdf_free(DollySfsRescueHdf *);
#endif
