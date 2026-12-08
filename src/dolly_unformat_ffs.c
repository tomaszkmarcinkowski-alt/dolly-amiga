#include "dolly_unformat_ffs.h"
#include <string.h>

enum { SECTOR = 512, WORDS = 128, FIRST_BUCKET = 6, BITMAP_FLAG = 78,
       FIRST_MAP = 79, MAP_EXT = 104, ROOT_CACHE = 126, BITS_PER_MAP = 4064 };

static uint32_t beword(const unsigned char *p, unsigned w)
{
    p += w * 4u;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int empty_tree(const unsigned char *root)
{
    for (unsigned w = FIRST_BUCKET; w < BITMAP_FLAG; ++w)
        if (beword(root, w)) return 0;
    return 1;
}

static int checked(DollyVetReport r, uint32_t type)
{
    return r.outcome == DOLLY_VET_CHECKED && r.reached_end && !r.issues && r.dos_type == type;
}

static int read_sector(DollyBlockSource *s, uint64_t off, unsigned char *p)
{
    return dolly_block_read(s, off, p, SECTOR).status == DOLLY_BLOCK_OK;
}

typedef struct Scan {
    const DollyVetHooks *outer;
    uint64_t base;
    int stopped;
} Scan;

static int scan_poll(void *context, DollyVetStage stage, uint64_t bytes)
{
    Scan *s = context;
    if (s->outer && s->outer->poll &&
        !s->outer->poll(s->outer->context, stage, s->base + bytes)) {
        s->stopped = 1;
        return 0;
    }
    return 1;
}

static void scan_line(void *context, DollyVetLevel level, uint32_t sector, const char *line)
{
    const Scan *s = context;
    if (s->outer && s->outer->line)
        s->outer->line(s->outer->context, level, sector, line);
}

static void propose(DollyUnformatFfsPlan *p, uint64_t off,
                    const unsigned char *current, const unsigned char *old)
{
    DollyVetRootChecksumPlan *patch = p->patches + p->count++;
    patch->offset = off;
    memcpy(patch->before, current, SECTOR);
    memcpy(patch->after, old, SECTOR);
}

DollyUnformatFfsResult dolly_unformat_ffs_plan(DollyBlockSource *cur,
    const DollyVetLayout *c, DollyBlockSource *ref, const DollyVetLayout *r,
    const DollyVetHooks *hooks, DollyUnformatFfsPlan *out)
{
    unsigned char live_root[SECTOR], old_root[SECTOR], live[SECTOR], old[SECTOR];
    uint64_t root, ref_root;
    Scan scan = {hooks, 0, 0};
    const DollyVetHooks audit = {&scan, scan_poll, scan_line};
    if (!out) return DOLLY_UNFORMAT_FFS_REFUSED;
    out->count = 0;
    if (!cur || !ref || cur == ref || !c || !r || c->length != r->length ||
        c->block_bytes != SECTOR || r->block_bytes != SECTOR ||
        c->reserved != r->reserved || !dolly_vet_root_sector_offset(cur, c, &root) ||
        !dolly_vet_root_sector_offset(ref, r, &ref_root) ||
        root - c->start != ref_root - r->start ||
        !read_sector(cur, c->start, live) || !read_sector(ref, r->start, old) ||
        memcmp(live, old, SECTOR)) return DOLLY_UNFORMAT_FFS_REFUSED;
    const uint32_t type = beword(live, 0);
    if (type < UINT32_C(0x444f5300) || type > UINT32_C(0x444f5307)) goto refused;
    const uint32_t blocks = (uint32_t)(c->length / SECTOR);
    const unsigned maps = (blocks - c->reserved - 1u) / BITS_PER_MAP + 1u;
    if (maps > DOLLY_VET_BITMAP_MAX_PAGES ||
        !read_sector(cur, root, live_root) || !read_sector(ref, ref_root, old_root) ||
        !empty_tree(live_root) || empty_tree(old_root) ||
        beword(live_root, MAP_EXT) || beword(old_root, MAP_EXT)) goto refused;
    for (unsigned i = 0; i < maps; ++i)
        if (beword(live_root, FIRST_MAP + i) != beword(old_root, FIRST_MAP + i)) goto refused;

    const uint32_t cache = type == UINT32_C(0x444f5304) ||
                           type == UINT32_C(0x444f5305) ? beword(live_root, ROOT_CACHE) : 0;
    if ((type == UINT32_C(0x444f5304) || type == UINT32_C(0x444f5305)) &&
        (!cache || cache != beword(old_root, ROOT_CACHE))) goto refused;

    DollyVetReport report = dolly_vet_volume(cur, c, &audit);
    if (!checked(report, type)) goto refused;
    scan.base = report.bytes_read;
    report = dolly_vet_volume(ref, r, &audit);
    if (!checked(report, type)) goto refused;
    scan.base += report.bytes_read;

    for (uint32_t i = 0; i < blocks; ++i) {
        const uint64_t off = (uint64_t)i * SECTOR;
        if (!scan_poll(&scan, DOLLY_VET_HISTORY, off * 2u) ||
            !read_sector(cur, c->start + off, live) ||
            !read_sector(ref, r->start + off, old)) goto refused;
        if (c->start + off == root) {
            if (memcmp(live, live_root, SECTOR) || memcmp(old, old_root, SECTOR))
                goto refused;
            continue;
        }
        if (!memcmp(live, old, SECTOR)) continue;
        unsigned map = 0;
        while (map < maps && beword(old_root, FIRST_MAP + map) != i) ++map;
        if (map == maps) {
            /* The quick-formatted root owns one empty cache block. It
             * cannot authorize a different root's cache or other metadata. */
            if (i != cache || beword(live, 0) != 33u || beword(old, 0) != 33u ||
                beword(live, 1) != i || beword(old, 1) != i ||
                beword(live, 2) != (root - c->start) / SECTOR ||
                beword(old, 2) != beword(live, 2) ||
                beword(live, 3) || beword(live, 4)) goto refused;
        }
        if (out->count >= DOLLY_UNFORMAT_FFS_MAX_PATCHES - 1u) goto refused;
        propose(out, c->start + off, live, old);
    }
    if (!scan_poll(&scan, DOLLY_VET_HISTORY, c->length * 2u) ||
        !read_sector(cur, root, live) || memcmp(live, live_root, SECTOR) ||
        !read_sector(ref, ref_root, old) || memcmp(old, old_root, SECTOR)) goto refused;
    propose(out, root, live_root, old_root);
    return DOLLY_UNFORMAT_FFS_READY;
refused:
    out->count = 0;
    return scan.stopped ? DOLLY_UNFORMAT_FFS_STOPPED : DOLLY_UNFORMAT_FFS_REFUSED;
}
