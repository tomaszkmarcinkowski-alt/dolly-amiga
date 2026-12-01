#include "dolly_ffs_findings.h"
#include <stdio.h>

int dolly_ffs_review_relocation(const DollyFfsReport *plan,DollyFfsFinding emit,void *context) {
    if(!plan->shrink_relocation_bitmap_ready)return 1;
    char details[480];
    snprintf(details,sizeof(details),
             "Metadata beyond the destination boundary must move.\n"
             "Bitmap pages: %lu. Extension blocks: %lu.\n"
             "Planned destination blocks: %lu to %lu (first and last).\n"
             "File data keeps its partition-relative block positions.",
             (unsigned long)plan->shrink_required_pages_outside,
             (unsigned long)plan->shrink_required_extensions_outside,
             (unsigned long)plan->shrink_first_relocation_slot,
             (unsigned long)plan->shrink_last_relocation_slot);
    return emit(context,"FFS bitmap move",details);
}
