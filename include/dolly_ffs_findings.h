#ifndef DOLLY_FFS_FINDINGS_H
#define DOLLY_FFS_FINDINGS_H
#include "dolly_ffs_analyze.h"

/* Findings are borrowed strings. The sink must consume or copy them
 * during the call and return zero if it could not store the finding. */
typedef int (*DollyFfsFinding)(void *context,const char *title,const char *details);
int dolly_ffs_review_relocation(const DollyFfsReport *plan,DollyFfsFinding emit,void *context);

int dolly_ffs_review_preview(const DollyFfsReport *plan,DollyFfsFinding emit,void *context);

#endif
