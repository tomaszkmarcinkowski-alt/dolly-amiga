#ifndef DOLLY_HFS_PLUS_H
#define DOLLY_HFS_PLUS_H

#include "dolly_block_source.h"

typedef struct DollyHfsPlusHeaders {
    uint32_t allocation_block_bytes, total_blocks, free_blocks;
    uint32_t files, folders;
    uint64_t volume_start, volume_bytes; /* Qualified inner or flat byte range. */
    uint32_t classic_blessing; /* Explicit Classic System Folder candidate. */
} DollyHfsPlusHeaders;

/* First gate only: bounded flat or verified wrapped, clean, non-journaled HFS Plus v4.
 * The Classic Finder ID is a candidate, not a verified directory. This does
 * not read B-trees/bitmap, decide convertibility, or write anything.
 * Returns NULL on success, otherwise a diagnostic and an empty report. */
const char *dolly_hfs_plus_read_conversion_headers(DollyBlockSource *source,
                                                  uint64_t start,uint64_t bytes,
                                                  DollyHfsPlusHeaders *out);
#endif
