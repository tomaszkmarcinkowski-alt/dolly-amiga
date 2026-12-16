#include "dolly_relocation_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(EXIT_FAILURE); \
    } \
} while (0)
#define LENGTH(a) (sizeof(a) / sizeof((a)[0]))

enum { BLOCK_BYTES = 16, SOURCE_BLOCKS = 12 };
typedef struct Source {
    unsigned char bytes[BLOCK_BYTES * SOURCE_BLOCKS];
    uint64_t stop;
    DollyBlockStatus stop_status;
    unsigned closed;
} Source;

static DollyBlockReadResult read_source(void *context, uint64_t offset,
                                        void *buffer, size_t bytes)
{
    Source *source = context;
    DollyBlockReadResult result = {DOLLY_BLOCK_OK, bytes};
    CHECK(!source->closed);
    CHECK(offset <= sizeof(source->bytes) &&
          bytes <= sizeof(source->bytes) - offset);
    if (offset + bytes > source->stop) {
        result.status = source->stop_status;
        result.bytes_read = offset < source->stop ?
                            (size_t)(source->stop - offset) : 0;
    }
    memcpy(buffer, source->bytes + (size_t)offset, result.bytes_read);
    return result;
}

static void close_source(void *context)
{
    Source *source = context;
    ++source->closed;
}

int main(void)
{
    Source backing = {{0}, UINT64_MAX, DOLLY_BLOCK_EIO, 0};
    DollyBlockSource *source = NULL, *view = NULL;
    const DollyRelocationRun runs[] = {
        {{0, 1}, DOLLY_RELOCATION_FIXED, 0, 2},
        {{3, 1}, DOLLY_RELOCATION_FIXED, 0, 3},
        {{6, 1}, DOLLY_RELOCATION_FIXED, 0, 4},
        {{9, 2}, DOLLY_RELOCATION_EVACUATE, 1, 5},
        {{11, 1}, DOLLY_RELOCATION_EVACUATE, 0, 6}
    };
    const DollyRelocationRange holes[] = {{1, 1}, {4, 2}};
    DollyRelocationMove moves[4];
    unsigned char before[sizeof(backing.bytes)];
    unsigned char expected[sizeof(backing.bytes)];
    unsigned char got[20 * BLOCK_BYTES];
    DollyBlockReadResult result;
    size_t i, at, n;

    for (i = 0; i < sizeof(backing.bytes); ++i)
        backing.bytes[i] = (unsigned char)(i + 1);
    memcpy(before, backing.bytes, sizeof(before));
    CHECK(dolly_block_open_backend(sizeof(backing.bytes), read_source,
                                   close_source, &backing, &source) == DOLLY_BLOCK_OK);
    CHECK(dolly_relocation_plan(SOURCE_BLOCKS, 8, runs, LENGTH(runs),
                                holes, LENGTH(holes), moves, LENGTH(moves), &n) ==
          DOLLY_RELOCATION_OK && n == 2);
    /* Whole moves are allocated first, so destination ordering reverses. */
    CHECK(moves[0].source == 9 && moves[0].destination == 4);
    CHECK(moves[1].source == 11 && moves[1].destination == 1);
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES, 8, moves, n, &view) ==
          DOLLY_BLOCK_OK);
    CHECK(dolly_block_size(view) == 8 * BLOCK_BYTES);

    memcpy(expected, before, sizeof(expected));
    memcpy(expected + 4 * BLOCK_BYTES, before + 9 * BLOCK_BYTES, 2 * BLOCK_BYTES);
    memcpy(expected + BLOCK_BYTES, before + 11 * BLOCK_BYTES, BLOCK_BYTES);
    memset(moves, 0, sizeof(moves)); /* The view owns a copy. */
    for (at = 0; at < 8 * BLOCK_BYTES; ++at) {
        for (i = 1; i <= 8 * BLOCK_BYTES - at; ++i) {
            result = dolly_block_read(view, at, got, i);
            CHECK(result.status == DOLLY_BLOCK_OK && result.bytes_read == i);
            CHECK(memcmp(got, expected + at, i) == 0);
        }
    }
    result = dolly_block_read(view, 8 * BLOCK_BYTES - 2, got, 4);
    CHECK(result.status == DOLLY_BLOCK_ESHORT && result.bytes_read == 2);

    backing.stop = 11 * BLOCK_BYTES + 3;
    result = dolly_block_read(view, BLOCK_BYTES - 4, got, 8);
    CHECK(result.status == DOLLY_BLOCK_EIO && result.bytes_read == 7);
    CHECK(memcmp(got, expected + BLOCK_BYTES - 4, 7) == 0);
    backing.stop_status = DOLLY_BLOCK_ESHORT;
    result = dolly_block_read(view, BLOCK_BYTES, got, BLOCK_BYTES);
    CHECK(result.status == DOLLY_BLOCK_ESHORT && result.bytes_read == 3);
    backing.stop = UINT64_MAX;
    CHECK(memcmp(before, backing.bytes, sizeof(before)) == 0);
    dolly_block_close(view);
    CHECK(!backing.closed);

    moves[0] = (DollyRelocationMove){9, 14, 2, 5};
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES, 16, moves, 1, &view) ==
          DOLLY_BLOCK_OK);
    result = dolly_block_read(view, 11 * BLOCK_BYTES, got, 5 * BLOCK_BYTES);
    CHECK(result.status == DOLLY_BLOCK_OK && result.bytes_read == 5 * BLOCK_BYTES);
    CHECK(memcmp(got, before + 11 * BLOCK_BYTES, BLOCK_BYTES) == 0);
    for (i = BLOCK_BYTES; i < 3 * BLOCK_BYTES; ++i)
        CHECK(got[i] == 0);
    CHECK(memcmp(got + 3 * BLOCK_BYTES, before + 9 * BLOCK_BYTES,
                 2 * BLOCK_BYTES) == 0);
    dolly_block_close(view);
    CHECK(!backing.closed);

    moves[1] = (DollyRelocationMove){11, 15, 1, 6};
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES, 16, moves, 2, &view) ==
          DOLLY_BLOCK_EINVAL && view == NULL);
    moves[0].destination = 10;
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES, 16, moves, 1, &view) ==
          DOLLY_BLOCK_EINVAL && view == NULL);
    moves[0].destination = 4;
    moves[0].count = 4;
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES, 16, moves, 1, &view) ==
          DOLLY_BLOCK_EINVAL && view == NULL);
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES, UINT64_MAX, NULL, 0, &view) ==
          DOLLY_BLOCK_EINVAL && view == NULL);
    CHECK(dolly_relocation_view_open(source, BLOCK_BYTES - 1, 20, NULL, 0, &view) ==
          DOLLY_BLOCK_EINVAL && view == NULL);
    dolly_block_close(source);
    CHECK(backing.closed == 1);
    puts("relocation projection OK");
    return EXIT_SUCCESS;
}
