#include "dolly_unformat_ffs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BS = 512, N = 128, ROOT = 64, MAP = 65, DIR = 66,
       FH = 67, PAYLOAD = 68, SKIP = 16 };
static unsigned char reference[N][BS], target[N + SKIP + 1][BS];
static DollyUnformatFfsPlan plan;

typedef struct Fixture {
    unsigned char *data;
    uint64_t start, length;
    unsigned reads;
} Fixture;

static DollyBlockReadResult read_bounded(void *arg, uint64_t off, void *b, size_t n)
{
    Fixture *f = arg;
    assert(off >= f->start && off - f->start <= f->length &&
           n <= f->length - (off - f->start));
    ++f->reads;
    memcpy(b, f->data + (size_t)off, n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK, n};
}
static void leave_open(void *unused) { (void)unused; }
static void put(unsigned char *p, unsigned w, uint32_t v)
{
    p += w * 4u;
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}
static void sum(unsigned char *p, unsigned at)
{
    uint32_t v = 0;
    put(p, at, 0);
    for (unsigned i = 0; i < BS; i += 4u)
        v += (uint32_t)p[i] << 24 | (uint32_t)p[i+1] << 16 | (uint32_t)p[i+2] << 8 | p[i+3];
    put(p, at, 0u - v);
}
static void fresh(unsigned char root[BS], unsigned char map[BS], int quick)
{
    put(root, 0, 2);
    put(root, 3, 72);
    put(root, 6, quick ? 0u : DIR);
    put(root, 78, UINT32_MAX);
    put(root, 79, MAP);
    put(root, 127, 1);
    sum(root, 5);
    for (unsigned w = 1; w <= 4; ++w) {
        uint32_t bits = UINT32_MAX;
        for (unsigned i = ROOT; i <= (quick ? MAP : PAYLOAD); ++i)
            if ((i - 2u) / 32u + 1u == w) bits &= ~(UINT32_C(1) << ((i - 2u) % 32u));
        put(map, w, bits);
    }
    sum(map, 0);
}
static void fixture(unsigned type)
{
    memset(reference, 0, sizeof(reference));
    put(reference[0], 0, UINT32_C(0x444f5300) + type);
    put(reference[0], 2, ROOT);
    fresh(reference[ROOT], reference[MAP], 0);
    unsigned char *d = reference[DIR], *f = reference[FH], *p = reference[PAYLOAD];
    put(d, 0, 2); put(d, 1, DIR); put(d, 6, FH); put(d, 125, ROOT); put(d, 127, 2); sum(d, 5);
    put(f, 0, 2); put(f, 1, FH); put(f, 2, 1); put(f, 4, PAYLOAD); put(f, 77, PAYLOAD);
    put(f, 81, 1); put(f, 125, DIR); put(f, 127, UINT32_MAX - 2u); sum(f, 5);
    if (!(type & 1u)) {
        put(p, 0, 8); put(p, 1, FH); put(p, 2, 1); put(p, 3, 1);
        p[24] = 0xaa; sum(p, 5);
    } else p[0] = 0xaa;
    memset(target, 0xff, sizeof(target));
    memcpy(target + SKIP, reference, sizeof(reference));
    fresh(target[SKIP + ROOT], target[SKIP + MAP], 1);
}
static int stop_during_compare(void *unused, DollyVetStage stage, uint64_t bytes)
{
    (void)unused; (void)bytes;
    return stage != DOLLY_VET_HISTORY;
}

typedef struct Tx {
    Fixture *fixture;
    unsigned allowed, writes;
    int online;
} Tx;
static int offline(void *arg) { return !((Tx *)arg)->online; }
static int read_live(void *arg, uint64_t off, void *b, size_t n)
{
    return read_bounded(((Tx *)arg)->fixture, off, b, n).status == DOLLY_BLOCK_OK;
}
static int write_live(void *arg, uint64_t off, const void *b, size_t n)
{
    Tx *t = arg;
    assert(n == BS && (off == (SKIP + ROOT) * BS || off == (SKIP + MAP) * BS));
    if (t->writes == t->allowed) return 0;
    ++t->writes;
    memcpy(t->fixture->data + (size_t)off, b, n);
    return 1;
}
static void rdb(void)
{
    unsigned char *h = target[0], *p = target[1];
    memset(target, 0, SKIP * BS);
    memcpy(h, "RDSK", 4); put(h, 1, 128); put(h, 4, BS); put(h, 7, 1);
    put(h, 16, 9); put(h, 17, 16); put(h, 18, 1); sum(h, 2);
    memcpy(p, "PART", 4); put(p, 1, 128); put(p, 4, UINT32_MAX);
    p[36] = 3; memcpy(p + 37, "DH0", 3);
    put(p, 32, 16); put(p, 33, 128); put(p, 35, 1); put(p, 36, 1); put(p, 37, 16);
    put(p, 38, 2); put(p, 41, 1); put(p, 42, 8); put(p, 48, UINT32_C(0x444f5301)); sum(p, 2);
}
static void transaction(DollyBlockSource *s, DollyBlockSource *ref, Fixture *a,
                        DollyVetLayout *ls, const DollyVetLayout *rs)
{
    static unsigned char snapshot[sizeof(target)], packet[DOLLY_VET_BITMAP_JOURNAL_MAX];
    static DollyVetBitmapJournal j, decoded;
    fixture(1);
    rdb();
    memcpy(snapshot, target, sizeof(target));
    a->start = 0;
    a->length = sizeof(target);
    ls->dos_type = UINT32_C(0x444f5301);
    const DollyVetLayout bad = {ls->start + BS, ls->length, BS, 2, ls->dos_type};
    assert(!dolly_unformat_ffs_journal_plan(s, &bad, ref, rs, NULL, "test/0/DH0", 42, &j));
    assert(dolly_unformat_ffs_journal_plan(s, ls, ref, rs, NULL, "test/0/DH0", 42, &j));
    assert(j.count == 1 && j.kind == DOLLY_VET_JOURNAL_FFS_UNFORMAT);
    assert(dolly_vet_bitmap_disk_crc(s, &j, 0, NULL, NULL, &j.disk_crc));
    const size_t size = dolly_vet_bitmap_journal_size(&j);
    assert(size == 3072 && dolly_vet_bitmap_journal_encode(&j, packet, size));
    assert(!dolly_vet_repair_can_omit_file(&j));
    Tx tx = {a, 2, 0, 0};
    const DollyVetSectorIO io = {&tx, offline, offline, read_live, write_live};
    assert(dolly_vet_bitmap_disk_write(s, &j, &io, 1, 0, NULL, NULL) == DOLLY_VET_SECTOR_REFUSED);
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &j, &io, 0, 0, NULL, NULL) == DOLLY_VET_SECTOR_REFUSED);
    tx.online = 1;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &j, &io, 1, 0, NULL, NULL) == DOLLY_VET_SECTOR_REFUSED);
    tx.online = 0;
    target[N + SKIP][0] ^= 1;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &j, &io, 1, 0, NULL, NULL) == DOLLY_VET_SECTOR_REFUSED);
    target[N + SKIP][0] ^= 1;
    reference[PAYLOAD][0] ^= 1;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &j, &io, 1, 0, NULL, NULL) == DOLLY_VET_SECTOR_REFUSED);
    reference[PAYLOAD][0] ^= 1;
    assert(!tx.writes && !memcmp(snapshot, target, sizeof(target)));
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &j, &io, 1, 0, NULL, NULL) == DOLLY_VET_SECTOR_VERIFIED);
    assert(tx.writes == 2 && !memcmp(target + SKIP, reference, sizeof(reference)));
    assert(dolly_vet_bitmap_journal_decode(packet, size, &decoded));
    tx.writes = 0;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &decoded, &io, 1, 1, NULL, NULL) == DOLLY_VET_SECTOR_VERIFIED);
    assert(tx.writes == 2 && !memcmp(snapshot, target, sizeof(target)));
    tx.allowed = 1; tx.writes = 0;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &j, &io, 1, 0, NULL, NULL) == DOLLY_VET_SECTOR_UNCERTAIN);
    assert(tx.writes == 1);
    tx.allowed = 2; tx.writes = 0;
    target[SKIP + MAP][0] ^= 1;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &decoded, &io, 1, 1, NULL, NULL) == DOLLY_VET_SECTOR_REFUSED);
    assert(!tx.writes);
    target[SKIP + MAP][0] ^= 1;
    assert(dolly_unformat_ffs_disk_write(s, ref, rs, &decoded, &io, 1, 1, NULL, NULL) == DOLLY_VET_SECTOR_VERIFIED);
    assert(tx.writes == 1 && !memcmp(snapshot, target, sizeof(target)));
}

int main(void)
{
    Fixture a = {target[0], SKIP * BS, sizeof(reference), 0};
    Fixture b = {reference[0], 0, sizeof(reference), 0};
    DollyBlockSource *live, *old;
    assert(dolly_block_open_backend(sizeof(target), read_bounded, leave_open, &a, &live) == DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(sizeof(reference), read_bounded, leave_open, &b, &old) == DOLLY_BLOCK_OK);
    DollyVetLayout ls = {a.start, a.length, BS, 2, 0}, rs = {0, b.length, BS, 2, 0};
    for (unsigned type = 0; type <= 3; ++type) {
        fixture(type);
        assert(dolly_unformat_ffs_plan(live, &ls, old, &rs, NULL, &plan) == DOLLY_UNFORMAT_FFS_READY);
        assert(plan.count == 2 && plan.patches[0].offset == (SKIP + MAP) * BS);
        assert(plan.patches[1].offset == (SKIP + ROOT) * BS);
        for (unsigned i = 0; i < plan.count; ++i) {
            unsigned char *sec = target[plan.patches[i].offset / BS];
            assert(!memcmp(sec, plan.patches[i].before, BS));
            memcpy(sec, plan.patches[i].after, BS);
        }
        assert(!memcmp(target + SKIP, reference, sizeof(reference)));
        assert(target[SKIP - 1][0] == 0xff && target[SKIP + N][0] == 0xff);
        assert(dolly_vet_volume(live, &ls, NULL).outcome == DOLLY_VET_CHECKED);
        assert(dolly_unformat_ffs_plan(live, &ls, old, &rs, NULL, &plan) == DOLLY_UNFORMAT_FFS_REFUSED);
    }
    /* The former active file and a stale already-deleted file leave
     * the same header and payload after the root/map are reset. */
    fixture(1);
    unsigned char live_root[BS], live_map[BS];
    memcpy(live_root, target[SKIP + ROOT], BS);
    memcpy(live_map, target[SKIP + MAP], BS);
    fresh(reference[ROOT], reference[MAP], 1); /* unlink before quick format */
    put(reference[ROOT], 105, 123); sum(reference[ROOT], 5);
    assert(dolly_vet_volume(old, &rs, NULL).outcome == DOLLY_VET_CHECKED);
    assert(dolly_unformat_ffs_plan(live, &ls, old, &rs, NULL, &plan) == DOLLY_UNFORMAT_FFS_REFUSED);
    memcpy(reference[ROOT], live_root, BS);
    memcpy(reference[MAP], live_map, BS);
    assert(!memcmp(reference, target + SKIP, sizeof(reference)));

    fixture(1);
    target[SKIP + PAYLOAD][0] ^= 1u;
    /* FFS payload is opaque to the normal metadata audit. */
    assert(dolly_vet_volume(live, &ls, NULL).outcome == DOLLY_VET_CHECKED);
    assert(dolly_unformat_ffs_plan(live, &ls, old, &rs, NULL, &plan) == DOLLY_UNFORMAT_FFS_REFUSED && !plan.count);
    fixture(1);
    reference[DIR][0] ^= 1u;
    assert(dolly_unformat_ffs_plan(live, &ls, old, &rs, NULL, &plan) == DOLLY_UNFORMAT_FFS_REFUSED && !plan.count);
    fixture(1);
    const DollyVetHooks stop = {NULL, stop_during_compare, NULL};
    assert(dolly_unformat_ffs_plan(live, &ls, old, &rs, &stop, &plan) == DOLLY_UNFORMAT_FFS_STOPPED && !plan.count);
    fixture(1);
    assert(dolly_unformat_ffs_plan(live, &ls, NULL, &rs, NULL, &plan) == DOLLY_UNFORMAT_FFS_REFUSED && !plan.count);
    transaction(live, old, &a, &ls, &rs);
    dolly_block_close(live);
    dolly_block_close(old);
    puts("OFS/FFS Unformat: four variants, exact overlay, overwritten data, bad/missing reference and Stop");
    return 0;
}
