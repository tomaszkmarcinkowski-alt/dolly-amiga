#ifndef DOLLY_RELOCATION_VIEW_H
#define DOLLY_RELOCATION_VIEW_H

#include "dolly_block_source.h"
#include "dolly_relocation.h"

/* A read-only view for streaming to a distinct clone target. source is
 * borrowed: keep it unchanged/open until the view is closed. Source
 * capacity must be block-aligned. target_blocks is the exact view size.
 *
 * moves must be a successful dolly_relocation_plan() result (sorted by
 * source); it is copied at open and need not outlive the view. Bounds and
 * overlapping move ranges are independently checked. The view cannot
 * certify that the adapter's filesystem census or free space was correct.
 *
 * Bytes in move destinations come from the old source offsets. Other
 * bytes keep the same source offsets (including vacated blocks within the
 * view); bytes beyond the original end are zero. Metadata rewrite,
 * sanitizing released blocks, persistence, and choosing a physically
 * distinct target are adapter responsibilities. No write API is supplied.
 */
DollyBlockStatus dolly_relocation_view_open(
    DollyBlockSource *source, uint32_t block_bytes, uint64_t target_blocks,
    const DollyRelocationMove *moves, size_t move_count, DollyBlockSource **out);

#endif
