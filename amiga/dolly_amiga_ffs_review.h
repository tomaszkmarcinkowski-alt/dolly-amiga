#ifndef DOLLY_AMIGA_FFS_REVIEW_H
#define DOLLY_AMIGA_FFS_REVIEW_H
#include "dolly_ffs_analyze.h"

typedef int (*DollyFfsFinding)(void *context,const char *title,const char *details);
int dolly_ffs_review_preview(const DollyFfsReport *plan,DollyFfsFinding emit,void *context);
int dolly_ffs_review_relocation(const DollyFfsReport *plan,DollyFfsFinding emit,void *context);
void dolly_format_block_amount(char text[40],uint64_t blocks,uint32_t block_bytes);

#endif
