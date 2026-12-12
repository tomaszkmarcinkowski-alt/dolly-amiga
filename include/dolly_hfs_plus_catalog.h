#ifndef DOLLY_HFS_PLUS_CATALOG_H
#define DOLLY_HFS_PLUS_CATALOG_H

#include "dolly_block_source.h"

typedef struct DollyHfsPlusCatalogReport {
    uint32_t files,folders,files_with_resources,classic_folder;
    uint64_t data_bytes,resource_bytes;
    char volume_name[28],classic_name[32];
} DollyHfsPlusCatalogReport;

/* After the strict flat HFS+ header preflight, inspect a bounded catalog
 * and its inline forks. Initial conversion subset is printable ASCII.
 * Diagnostic only: this does not certify allocations or authorize a write.
 * A failure leaves out empty and identifies the related catalog ID. */
const char *dolly_hfs_plus_inspect_catalog(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                          DollyHfsPlusCatalogReport *out,uint32_t *bad_id);
#endif
