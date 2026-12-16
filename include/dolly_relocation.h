#ifndef DOLLY_RELOCATION_H
#define DOLLY_RELOCATION_H

#include <stddef.h>
#include <stdint.h>

/* All addresses use a single adapter-defined logical block unit and are
 * relative to the selected volume, never to the enclosing disk. */
typedef struct DollyRelocationRange {
    uint64_t first;
    uint64_t count;
} DollyRelocationRange;

typedef enum DollyRelocationPolicy {
    DOLLY_RELOCATION_FIXED = 0,
    DOLLY_RELOCATION_EVACUATE,
    DOLLY_RELOCATION_MOVE
} DollyRelocationPolicy;

typedef struct DollyRelocationRun {
    DollyRelocationRange source;
    DollyRelocationPolicy policy;
    int may_split;
    uint64_t owner; /* Opaque adapter identity, copied into the move. */
} DollyRelocationRun;

typedef struct DollyRelocationMove {
    uint64_t source;
    uint64_t destination;
    uint64_t count;
    uint64_t owner;
} DollyRelocationMove;

typedef enum DollyRelocationStatus {
    DOLLY_RELOCATION_OK = 0,
    DOLLY_RELOCATION_INVALID,
    DOLLY_RELOCATION_FIXED_OUTSIDE_TARGET,
    DOLLY_RELOCATION_NO_SPACE,
    DOLLY_RELOCATION_NO_CONTIGUOUS_SPACE,
    DOLLY_RELOCATION_OUTPUT_TOO_SMALL,
    DOLLY_RELOCATION_NO_MEMORY
} DollyRelocationStatus;

/* Build a data-move map without reading or writing a medium.
 *
 * The adapter supplies a complete, verified list of source runs (including
 * reserved and fixed metadata), plus target holes confirmed usable after
 * reserving its new metadata. Both arrays must be sorted by ascending block,
 * non-overlapping, and within their respective exclusive capacity. Holes
 * may not overlap ANY source run, even one scheduled to move; this permits
 * copy-before-reference-switch and prevents source/destination cycles.
 * Adjacent holes are coalesced. Input/output arrays must not alias.
 *
 * EVACUATE keeps a run in place if it fits. A splittable run crossing the
 * cutoff moves only its tail. MOVE relocates the whole run even if it fits,
 * allowing a defrag adapter to nominate runs and constrain target holes.
 * Unsplittable runs are placed before splittable runs, best fit first per
 * run. This deterministic greedy planner does not prove optimal packing;
 * NO_CONTIGUOUS_SPACE means this plan cannot satisfy the run constraints.
 *
 * On success moves are sorted by source. If output is too small, *needed
 * records the exact required count; retry with that capacity. For all other
 * failures *needed is zero. No output records are published on failure.
 */
DollyRelocationStatus dolly_relocation_plan(
    uint64_t source_capacity, uint64_t target_capacity,
    const DollyRelocationRun *runs, size_t run_count,
    const DollyRelocationRange *holes, size_t hole_count,
    DollyRelocationMove *moves, size_t move_capacity, size_t *needed);

/* Binary lookup in a successful plan. Unmapped blocks retain their offset.
 * This does not certify ownership or target bounds: the adapter must. */
uint64_t dolly_relocation_translate(const DollyRelocationMove *moves,
                                    size_t count, uint64_t source_block);

#endif
