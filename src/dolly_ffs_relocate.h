#ifndef DOLLY_FFS_RELOCATE_H
#define DOLLY_FFS_RELOCATE_H
#include "dolly_ffs_analyze.h"

/* Build a source-size overlay, moving only proved file payload and file-list extensions outside the
 * cutoff into genuine free slots below it. The caller still runs the ordinary
 * FFS shrink to relocate root/bitmap and cut the selected partition. */
const char *dolly_ffs_relocate_payload(DollyBlockSource *,uint64_t,
                                      const DollyFfsReport *,
                                      DollyBlockSource **,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *);
int dolly_ffs_relocation_clean(DollyBlockSource *,uint64_t,uint64_t,
                               uint32_t,uint32_t,uint32_t);
#endif
