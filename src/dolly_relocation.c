#include "dolly_relocation.h"

#include <stdlib.h>

static int range_valid(DollyRelocationRange r, uint64_t capacity)
{
    return r.count != 0 && r.first < capacity && r.count <= capacity - r.first;
}

static DollyRelocationStatus validate(
    uint64_t source_capacity, uint64_t target_capacity,
    const DollyRelocationRun *runs, size_t run_count,
    const DollyRelocationRange *holes, size_t hole_count)
{
    uint64_t last = 0;
    size_t i, j = 0;

    for (i = 0; i < run_count; ++i) {
        const DollyRelocationRun *r = &runs[i];
        if (!range_valid(r->source, source_capacity) ||
            r->source.first < last ||
            (r->policy != DOLLY_RELOCATION_FIXED &&
             r->policy != DOLLY_RELOCATION_EVACUATE &&
             r->policy != DOLLY_RELOCATION_MOVE))
            return DOLLY_RELOCATION_INVALID;
        last = r->source.first + r->source.count;
    }
    last = 0;
    for (i = 0; i < hole_count; ++i) {
        const DollyRelocationRange h = holes[i];
        if (!range_valid(h, target_capacity) || h.first < last)
            return DOLLY_RELOCATION_INVALID;
        last = h.first + h.count;
        while (j < run_count &&
               runs[j].source.first + runs[j].source.count <= h.first)
            ++j;
        if (j < run_count && runs[j].source.first < last)
            return DOLLY_RELOCATION_INVALID;
    }
    for (i = 0; i < run_count; ++i)
        if (runs[i].policy == DOLLY_RELOCATION_FIXED &&
            runs[i].source.first + runs[i].source.count > target_capacity)
            return DOLLY_RELOCATION_FIXED_OUTSIDE_TARGET;
    return DOLLY_RELOCATION_OK;
}

/* Return the number of working holes, coalescing adjacent extents. */
static size_t reset_holes(DollyRelocationRange *work,
                          const DollyRelocationRange *holes, size_t count)
{
    size_t i, n = 0;
    for (i = 0; i < count; ++i) {
        if (n != 0 && work[n - 1].first + work[n - 1].count == holes[i].first)
            work[n - 1].count += holes[i].count;
        else
            work[n++] = holes[i];
    }
    return n;
}

static int compare_moves(const void *left, const void *right)
{
    const DollyRelocationMove *a = left, *b = right;
    return (a->source > b->source) - (a->source < b->source);
}

static DollyRelocationRange movable_part(const DollyRelocationRun *run,
                                         uint64_t limit)
{
    DollyRelocationRange result = run->source;
    const uint64_t end = result.first + result.count;

    if (run->policy == DOLLY_RELOCATION_FIXED ||
        (run->policy == DOLLY_RELOCATION_EVACUATE && end <= limit))
        result.count = 0;
    else if (run->policy == DOLLY_RELOCATION_EVACUATE &&
             run->may_split && result.first < limit) {
        result.first = limit;
        result.count = end - limit;
    }
    return result;
}

static DollyRelocationStatus place(const DollyRelocationRun *runs, size_t n,
                                  DollyRelocationRange *work, size_t holes,
                                  uint64_t limit, DollyRelocationMove *moves,
                                  size_t *needed)
{
    uint64_t available = 0, demand = 0;
    size_t i, next = 0, out = 0;
    int split;

    for (i = 0; i < holes; ++i)
        available += work[i].count;
    for (i = 0; i < n; ++i)
        demand += movable_part(&runs[i], limit).count;
    if (available < demand)
        return DOLLY_RELOCATION_NO_SPACE;

    for (split = 0; split <= 1; ++split) {
        for (i = 0; i < n; ++i) {
            const DollyRelocationRun *r = &runs[i];
            const DollyRelocationRange part = movable_part(r, limit);
            uint64_t from = part.first, count = part.count;
            if ((r->may_split != 0) != split)
                continue;
            while (count != 0) {
                size_t j, slot = holes;
                uint64_t taken;
                if (split) {
                    while (next < holes && work[next].count == 0)
                        ++next;
                    slot = next;
                } else {
                    for (j = 0; j < holes; ++j)
                        if (work[j].count >= count &&
                            (slot == holes || work[j].count < work[slot].count))
                            slot = j;
                }
                if (slot == holes)
                    return DOLLY_RELOCATION_NO_CONTIGUOUS_SPACE;
                taken = work[slot].count < count ? work[slot].count : count;
                if (out == SIZE_MAX)
                    return DOLLY_RELOCATION_NO_MEMORY;
                if (moves != NULL) {
                    moves[out].source = from;
                    moves[out].destination = work[slot].first;
                    moves[out].count = taken;
                    moves[out].owner = r->owner;
                }
                ++out;
                from += taken;
                count -= taken;
                work[slot].first += taken;
                work[slot].count -= taken;
            }
        }
    }
    *needed = out;
    return DOLLY_RELOCATION_OK;
}

DollyRelocationStatus dolly_relocation_plan(
    uint64_t source_capacity, uint64_t target_capacity,
    const DollyRelocationRun *runs, size_t run_count,
    const DollyRelocationRange *holes, size_t hole_count,
    DollyRelocationMove *moves, size_t move_capacity, size_t *needed)
{
    DollyRelocationRange *work = NULL;
    DollyRelocationStatus status;
    size_t n;
    if (needed == NULL)
        return DOLLY_RELOCATION_INVALID;
    *needed = 0;
    if (source_capacity == 0 || target_capacity == 0 ||
        (run_count != 0 && runs == NULL) ||
        (hole_count != 0 && holes == NULL) ||
        (move_capacity != 0 && moves == NULL) ||
        run_count > SIZE_MAX / sizeof(*runs) ||
        hole_count > SIZE_MAX / sizeof(*holes) ||
        move_capacity > SIZE_MAX / sizeof(*moves))
        return DOLLY_RELOCATION_INVALID;
    status = validate(source_capacity, target_capacity, runs, run_count,
                      holes, hole_count);
    if (status != DOLLY_RELOCATION_OK)
        return status;
    if (hole_count != 0) {
        work = malloc(hole_count * sizeof(*work));
        if (work == NULL)
            return DOLLY_RELOCATION_NO_MEMORY;
    }
    n = reset_holes(work, holes, hole_count);
    status = place(runs, run_count, work, n, target_capacity, NULL, needed);
    if (status == DOLLY_RELOCATION_OK && *needed > move_capacity) {
        status = DOLLY_RELOCATION_OUTPUT_TOO_SMALL;
    } else if (status == DOLLY_RELOCATION_OK && *needed != 0) {
        n = reset_holes(work, holes, hole_count);
        /* Same immutable inputs and initial holes as the dry run. */
        status = place(runs, run_count, work, n, target_capacity, moves, needed);
        if (*needed > 1)
            qsort(moves, *needed, sizeof(*moves), compare_moves);
    }
    free(work);
    return status;
}

uint64_t dolly_relocation_translate(const DollyRelocationMove *moves,
                                    size_t count, uint64_t source_block)
{
    size_t first = 0;
    while (first < count) {
        const size_t middle = first + (count - first) / 2;
        const DollyRelocationMove *move = &moves[middle];
        if (source_block < move->source)
            count = middle;
        else if (source_block - move->source >= move->count)
            first = middle + 1;
        else
            return move->destination + (source_block - move->source);
    }
    return source_block;
}
