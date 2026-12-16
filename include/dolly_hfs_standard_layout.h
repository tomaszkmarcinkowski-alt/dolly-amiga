#ifndef DOLLY_HFS_STANDARD_LAYOUT_H
#define DOLLY_HFS_STANDARD_LAYOUT_H

#include "dolly_hfs_plus_catalog.h"

enum { DOLLY_HFS_FILEDISK_MIN_SECTORS=1600, DOLLY_HFS_FILEDISK_LIMIT_SECTORS=4194304 };

typedef struct DollyHfsStandardLayout {
    uint32_t minimum_geometry_sectors; /* Lowest geometry for this layout policy. */
    uint32_t minimum_filedisk_sectors; /* Includes first-writer compatibility floor. */
    uint32_t target_sectors,block_sectors,total_blocks,used_blocks,free_blocks;
    uint32_t bitmap_sectors,allocation_start_sector,alternate_mdb_sector;
    uint32_t catalog_records,catalog_leaves,catalog_index_nodes,catalog_nodes;
    uint32_t catalog_blocks,overflow_start_block,overflow_blocks,first_fork_block,fork_blocks;
} DollyHfsStandardLayout;

/* A read-only layout for the first compact HFS Standard writer, not a
 * statement that the source has been approved for conversion. Target 0
 * selects the planned minimum; on a size refusal the minimum is still
 * available if a supported geometry exists. */
const char *dolly_hfs_plan_standard_layout(const DollyHfsPlusCatalogReport *report,
                                          uint64_t target_sectors,DollyHfsStandardLayout *out);
#endif
