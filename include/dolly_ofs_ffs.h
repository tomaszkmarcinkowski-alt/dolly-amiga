#ifndef DOLLY_OFS_FFS_H
#define DOLLY_OFS_FFS_H
#include "dolly_ffs_analyze.h"

int dolly_ofs_ffs_resize_ready(const DollyFfsReport *plan);
const char *dolly_ofs_ffs_stage_resize(DollyBlockSource *input,uint64_t start,uint64_t source_length,
    uint64_t target_length,const DollyFfsReport *reviewed,DollyFfsReport *verified,DollyBlockSource **view);
int dolly_ofs_ffs_verify_resize(DollyBlockSource *target,uint64_t start,uint64_t length,
    const DollyFfsReport *expected);
#endif
