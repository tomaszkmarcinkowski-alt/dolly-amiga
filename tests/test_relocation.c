#include "dolly_relocation.h"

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

static void shrink(void)
{
    const DollyRelocationRun runs[] = {
        {{0, 3}, DOLLY_RELOCATION_FIXED, 0, 10},
        {{5, 5}, DOLLY_RELOCATION_EVACUATE, 1, 11},
        {{18, 7}, DOLLY_RELOCATION_EVACUATE, 1, 12},
        {{28, 4}, DOLLY_RELOCATION_EVACUATE, 0, 13}
    };
    const DollyRelocationRange holes[] = {{3, 2}, {10, 2}, {12, 5}};
    DollyRelocationMove moves[4], untouched[4];
    size_t n = 0;
    memset(moves, 0x7f, sizeof(moves));
    memcpy(untouched, moves, sizeof(moves));
    CHECK(dolly_relocation_plan(40, 20, runs, LENGTH(runs), holes,
                                LENGTH(holes), NULL, 0, &n) ==
          DOLLY_RELOCATION_OUTPUT_TOO_SMALL);
    CHECK(n == 3);
    CHECK(dolly_relocation_plan(40, 20, runs, LENGTH(runs), holes,
                                LENGTH(holes), moves, 2, &n) ==
          DOLLY_RELOCATION_OUTPUT_TOO_SMALL);
    CHECK(n == 3 && memcmp(moves, untouched, sizeof(moves)) == 0);
    CHECK(dolly_relocation_plan(40, 20, runs, LENGTH(runs), holes,
                                LENGTH(holes), moves, LENGTH(moves), &n) ==
          DOLLY_RELOCATION_OK);
    CHECK(n == 3);
    CHECK(moves[0].source == 20 && moves[0].destination == 3 &&
          moves[0].count == 2 && moves[0].owner == 12);
    CHECK(moves[1].source == 22 && moves[1].destination == 14 &&
          moves[1].count == 3 && moves[1].owner == 12);
    CHECK(moves[2].source == 28 && moves[2].destination == 10 &&
          moves[2].count == 4 && moves[2].owner == 13);
    CHECK(dolly_relocation_translate(moves, n, 19) == 19);
    CHECK(dolly_relocation_translate(moves, n, 21) == 4);
    CHECK(dolly_relocation_translate(moves, n, 27) == 27);
    CHECK(dolly_relocation_translate(moves, n, 31) == 13);
}

static void refusals_and_limits(void)
{
    DollyRelocationRun run = {{20, 5}, DOLLY_RELOCATION_EVACUATE, 0, 1};
    DollyRelocationRange holes[] = {{0, 3}, {6, 2}, {8, 2}};
    DollyRelocationMove move, untouched;
    size_t n = 9;
    memset(&move, 0x55, sizeof(move));
    memcpy(&untouched, &move, sizeof(move));
    CHECK(dolly_relocation_plan(30, 20, &run, 1, holes, 1, &move, 1, &n) ==
          DOLLY_RELOCATION_NO_SPACE && n == 0);
    CHECK(dolly_relocation_plan(30, 20, &run, 1, holes, 3, &move, 1, &n) ==
          DOLLY_RELOCATION_NO_CONTIGUOUS_SPACE && n == 0);
    CHECK(memcmp(&move, &untouched, sizeof(move)) == 0);

    run.policy = DOLLY_RELOCATION_FIXED;
    CHECK(dolly_relocation_plan(30, 20, &run, 1, NULL, 0, NULL, 0, &n) ==
          DOLLY_RELOCATION_FIXED_OUTSIDE_TARGET && n == 0);
    run.policy = DOLLY_RELOCATION_MOVE;
    holes[2].first = 19;
    CHECK(dolly_relocation_plan(30, 30, &run, 1, holes, 3, &move, 1, &n) ==
          DOLLY_RELOCATION_INVALID && n == 0);
    holes[2].first = 7;
    CHECK(dolly_relocation_plan(30, 30, &run, 1, holes, 3, &move, 1, &n) ==
          DOLLY_RELOCATION_INVALID && n == 0);
    CHECK(dolly_relocation_plan(30, 20, NULL, 0, NULL, 0, NULL, 0, &n) ==
          DOLLY_RELOCATION_OK && n == 0);

    run.source.first = UINT64_MAX - 5;
    holes[0].first = UINT64_MAX - 11;
    holes[0].count = 5;
    CHECK(dolly_relocation_plan(UINT64_MAX, UINT64_MAX, &run, 1,
                                holes, 1, &move, 1, &n) ==
          DOLLY_RELOCATION_OK && n == 1);
    CHECK(dolly_relocation_translate(&move, n, UINT64_MAX - 1) ==
          UINT64_MAX - 7);
    CHECK(dolly_relocation_translate(&move, n, UINT64_MAX) == UINT64_MAX);
    run.source.count = 6;
    CHECK(dolly_relocation_plan(UINT64_MAX, UINT64_MAX, &run, 1,
                                holes, 1, &move, 1, &n) ==
          DOLLY_RELOCATION_INVALID && n == 0);
}

static uint32_t random_state = 23923;
static unsigned sample(unsigned max)
{
    random_state = random_state * UINT32_C(1664525) + UINT32_C(1013904223);
    return (random_state >> 16) % max;
}

static void verify_split_properties(void)
{
    unsigned trial;
    for (trial = 0; trial < 4000; ++trial) {
        enum { BLOCKS = 64 };
        DollyRelocationRun runs[BLOCKS];
        DollyRelocationRange holes[BLOCKS];
        DollyRelocationMove moves[BLOCKS];
        unsigned char want_move[BLOCKS] = {0}, was_free[BLOCKS] = {0};
        unsigned char source[BLOCKS] = {0}, result[BLOCKS] = {0};
        const unsigned cap = 1 + sample(BLOCKS);
        unsigned i, moving = 0, available = 0;
        size_t rows = 0, free_rows = 0, n = 0, j;
        DollyRelocationStatus status;

        for (i = 0; i < BLOCKS; ++i) {
            if (sample(4) == 0) {
                DollyRelocationRun *r = &runs[rows++];
                r->policy = sample(3) ? DOLLY_RELOCATION_EVACUATE
                                      : DOLLY_RELOCATION_MOVE;
                r->may_split = 1;
                r->source.first = i;
                r->source.count = 1;
                r->owner = i + 127;
                source[i] = (unsigned char)(i + 1);
                want_move[i] = (unsigned char)(i >= cap ||
                                                r->policy == DOLLY_RELOCATION_MOVE);
                moving += want_move[i];
            } else if (i < cap && sample(4) != 0) {
                holes[free_rows].first = i;
                holes[free_rows++].count = 1;
                was_free[i] = 1;
                ++available;
            }
        }
        status = dolly_relocation_plan(BLOCKS, cap, runs, rows, holes, free_rows,
                                       moves, LENGTH(moves), &n);
        if (moving > available) {
            CHECK(status == DOLLY_RELOCATION_NO_SPACE && n == 0);
            continue;
        }
        CHECK(status == DOLLY_RELOCATION_OK && n == moving);
        memcpy(result, source, cap);
        for (j = 0; j < n; ++j) {
            const DollyRelocationMove *m = &moves[j];
            CHECK(m->count == 1 && m->source < BLOCKS && m->destination < cap);
            CHECK(m->owner == m->source + 127);
            CHECK(want_move[m->source] && was_free[m->destination]);
            if (j != 0)
                CHECK(m->source > moves[j - 1].source);
            result[m->destination] = source[m->source];
            was_free[m->destination] = 0;
        }
        for (i = 0; i < BLOCKS; ++i)
            if (source[i] != 0) {
                const uint64_t at = dolly_relocation_translate(moves, n, i);
                CHECK(at < cap && result[at] == source[i]);
                CHECK((at != i) == (want_move[i] != 0));
            }
    }
}

int main(void)
{
    shrink();
    refusals_and_limits();
    verify_split_properties();
    puts("relocation planner OK");
    return EXIT_SUCCESS;
}
