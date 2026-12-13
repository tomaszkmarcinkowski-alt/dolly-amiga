#ifndef DOLLY_HFS_STANDARD_WRITER_H
#define DOLLY_HFS_STANDARD_WRITER_H
#include "dolly_hfs_standard_layout.h"

/* Prototype for a strict flat Classic subset. A complete target view is
 * projected without writing. Keep the borrowed source open and stable
 * until the view is closed, including through readback verification. */
const char *dolly_hfs_open_standard_conversion(DollyBlockSource *,uint64_t,DollyHfsStandardLayout *,
                                              DollyBlockSource **,uint32_t *);
/* Only for explicitly approved optional attributes. An exact reviewed
 * list (including attribute payload digests) must match both scans. */
const char *dolly_hfs_open_standard_conversion_approved(DollyBlockSource *,uint64_t,
                                              DollyHfsStandardLayout *,DollyBlockSource **,uint32_t *,
                                              const DollyHfsPlusLossReview *);
/* Host QA only: explicit Polish Macintosh CE subset; no omission approvals. */
const char *dolly_hfs_open_standard_conversion_macce_qa(DollyBlockSource *,uint64_t,
                                              DollyHfsStandardLayout *,DollyBlockSource **,uint32_t *);
/* Explicit English 8.1 Macintosh Roman subset; no omission approvals. */
const char *dolly_hfs_open_standard_conversion_macroman(DollyBlockSource *,uint64_t,
                                              DollyHfsStandardLayout *,DollyBlockSource **,uint32_t *);
#endif
