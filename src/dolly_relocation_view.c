#include "dolly_relocation_view.h"

#include <stdlib.h>
#include <string.h>

typedef struct DollyRelocationByteMove {
    uint64_t source, destination, length;
} DollyRelocationByteMove;

typedef struct DollyRelocationView {
    DollyBlockSource *source;
    uint64_t source_bytes;
    size_t move_count;
    DollyRelocationByteMove moves[];
} DollyRelocationView;

static void close_view(void *context)
{
    free(context);
}

static size_t first_move_not_ended(const DollyRelocationView *view,
                                  uint64_t offset)
{
    size_t first = 0, end = view->move_count;
    while (first < end) {
        const size_t middle = first + (end - first) / 2;
        const DollyRelocationByteMove *m = &view->moves[middle];
        if (m->destination + m->length <= offset)
            first = middle + 1;
        else
            end = middle;
    }
    return first;
}

static DollyBlockReadResult read_view(void *context, uint64_t offset,
                                      void *buffer, size_t bytes)
{
    const DollyRelocationView *view = context;
    unsigned char *dst = buffer;
    DollyBlockReadResult result = {DOLLY_BLOCK_OK, 0};
    size_t move = first_move_not_ended(view, offset);

    while (result.bytes_read < bytes) {
        size_t span = bytes - result.bytes_read;
        uint64_t src = offset;
        if (move < view->move_count) {
            const DollyRelocationByteMove *m = &view->moves[move];
            if (offset >= m->destination) {
                const uint64_t delta = offset - m->destination;
                const uint64_t left = m->length - delta;
                src = m->source + delta;
                if (left <= span) {
                    span = (size_t)left;
                    ++move;
                }
            } else if (m->destination - offset < span) {
                span = (size_t)(m->destination - offset);
            }
        }
        if (src < view->source_bytes) {
            DollyBlockReadResult chunk;
            if (view->source_bytes - src < span)
                span = (size_t)(view->source_bytes - src);
            chunk = dolly_block_read(view->source, src,
                                     dst + result.bytes_read, span);
            result.bytes_read += chunk.bytes_read;
            if (chunk.status != DOLLY_BLOCK_OK) {
                result.status = chunk.status;
                return result;
            }
        } else {
            memset(dst + result.bytes_read, 0, span);
            result.bytes_read += span;
        }
        offset += span;
    }
    return result;
}

static int by_destination(const void *left, const void *right)
{
    const DollyRelocationByteMove *a = left, *b = right;
    return (a->destination > b->destination) -
           (a->destination < b->destination);
}

DollyBlockStatus dolly_relocation_view_open(
    DollyBlockSource *source, uint32_t block_bytes, uint64_t target_blocks,
    const DollyRelocationMove *moves, size_t move_count, DollyBlockSource **out)
{
    const uint64_t source_bytes = dolly_block_size(source);
    uint64_t source_blocks, previous_end = 0;
    DollyRelocationView *view;
    DollyBlockStatus status;
    size_t i, src_index = 0;

    if (out == NULL)
        return DOLLY_BLOCK_EINVAL;
    *out = NULL;
    if (source_bytes == 0 || block_bytes == 0 ||
        source_bytes % block_bytes != 0 || target_blocks == 0 ||
        target_blocks > UINT64_MAX / block_bytes ||
        (move_count != 0 && moves == NULL) ||
        move_count > (SIZE_MAX - sizeof(*view)) / sizeof(*view->moves))
        return DOLLY_BLOCK_EINVAL;

    source_blocks = source_bytes / block_bytes;
    for (i = 0; i < move_count; ++i) {
        const DollyRelocationMove *m = &moves[i];
        if (m->count == 0 || m->source < previous_end ||
            m->source >= source_blocks || m->destination >= target_blocks ||
            m->count > source_blocks - m->source ||
            m->count > target_blocks - m->destination)
            return DOLLY_BLOCK_EINVAL;
        previous_end = m->source + m->count;
    }

    view = malloc(sizeof(*view) + move_count * sizeof(*view->moves));
    if (view == NULL)
        return DOLLY_BLOCK_ENOMEM;
    view->source = source;
    view->source_bytes = source_bytes;
    view->move_count = move_count;
    for (i = 0; i < move_count; ++i) {
        view->moves[i].source = moves[i].source * block_bytes;
        view->moves[i].destination = moves[i].destination * block_bytes;
        view->moves[i].length = moves[i].count * block_bytes;
    }
    if (move_count > 1)
        qsort(view->moves, move_count, sizeof(*view->moves), by_destination);
    previous_end = 0;
    for (i = 0; i < move_count; ++i) {
        const DollyRelocationByteMove *m = &view->moves[i];
        if (m->destination < previous_end) {
            free(view);
            return DOLLY_BLOCK_EINVAL;
        }
        previous_end = m->destination + m->length;
        while (src_index < move_count &&
               (moves[src_index].source + moves[src_index].count) *
                   block_bytes <= m->destination)
            ++src_index;
        if (src_index < move_count &&
            moves[src_index].source * block_bytes < previous_end) {
            free(view);
            return DOLLY_BLOCK_EINVAL;
        }
    }

    status = dolly_block_open_backend(target_blocks * block_bytes, read_view,
                                      close_view, view, out);
    if (status != DOLLY_BLOCK_OK)
        free(view);
    return status;
}
