#include "dolly_unformat_sfs.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR = 512, CHUNK = 16384, MAP_SPAN = 4000, MAP_HEADER = 12 };
#define SFS0 UINT32_C(0x53465300)
#define SFS2 UINT32_C(0x53465302)
#define OBJC UINT32_C(0x4f424a43)
#define ADMC UINT32_C(0x41444d43)
#define BTMP UINT32_C(0x42544d50)
#define HTAB UINT32_C(0x48544142)
#define BNDC UINT32_C(0x424e4443)
#define NDC  UINT32_C(0x4e444320)

typedef struct Scan {
    const DollyVetHooks *outer;
    uint64_t base;
    int stopped;
} Scan;

typedef struct Layout {
    uint32_t type, last, admin, object, extent, index, bitmaps, pages;
    uint32_t dir, hash;
} Layout;

static uint32_t beword(const unsigned char *p, unsigned off)
{
    p += off;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int read_bytes(DollyBlockSource *s, uint64_t off, void *p, size_t n)
{
    return dolly_block_read(s, off, p, n).status == DOLLY_BLOCK_OK;
}

static int on_poll(void *context, DollyVetStage stage, uint64_t n)
{
    Scan *s = context;
    if (s->outer && s->outer->poll &&
        !s->outer->poll(s->outer->context, stage, s->base + n)) {
        s->stopped = 1;
        return 0;
    }
    return 1;
}

static void on_line(void *context, DollyVetLevel level, uint32_t block, const char *line)
{
    const Scan *s = context;
    if (s->outer && s->outer->line)
        s->outer->line(s->outer->context, level, block, line);
}

static int same_extent(const DollyVetLayout *a, const DollyVetLayout *b)
{
    return a->start == b->start && a->length == b->length &&
           a->block_bytes == b->block_bytes && a->reserved == b->reserved &&
           a->dos_type == b->dos_type;
}

static int pick_extent(void *context,const DollyVetPartition *choices,unsigned count)
{
    const DollyVetLayout *expected=context;
    int match=-2;
    for(unsigned i=0;i<count;++i) {
        if(!same_extent(expected,&choices[i].layout))continue;
        if(match>=0)return -2;
        match=(int)i;
    }
    return match;
}

static int clean(DollyBlockSource *s, const DollyVetLayout *l, Scan *scan)
{
    const DollyVetHooks hooks = {scan, on_poll, on_line};
    DollyVetLayout selected = {0};
    const DollyVetReport r = dolly_vet_image_pick_layout(s, &hooks, pick_extent, (void *)l, &selected);
    scan->base += r.bytes_read;
    return same_extent(l, &selected) && r.outcome == DOLLY_VET_CHECKED &&
           r.reached_end && !r.issues && r.dos_type == l->dos_type;
}

static int zeroes(const unsigned char *p, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (p[i]) return 0;
    return 1;
}

static int header(const unsigned char *p, uint32_t id, uint32_t at, uint32_t type)
{
    uint32_t sum = type == SFS2 ? 2u : 1u;
    if (beword(p, 0) != id || beword(p, 8) != at) return 0;
    for (unsigned i = 0; i < SECTOR; i += 4u) sum += beword(p, i);
    return sum == 0;
}

static int same_roots(const unsigned char *now, const unsigned char *old)
{
    /* Creation time and its checksum are the only differences permitted
     * in either root. In particular all generation-independent options,
     * absolute disk bounds, and rooted object anchors remain exact. */
    return beword(now, 16u) > beword(old, 16u) &&
           !memcmp(now, old, 4) && !memcmp(now + 8, old + 8, 8) &&
           !memcmp(now + 20, old + 20, SECTOR - 20u);
}

static int compatible(DollyBlockSource *a, const DollyVetLayout *l,
                      DollyBlockSource *b, const DollyVetLayout *r)
{
    return a && b && a != b && l && r && l->start == r->start && l->length == r->length &&
           l->start != 0 && l->start % SECTOR == 0 && l->length % SECTOR == 0 &&
           l->length / SECTOR > 40u && l->length / SECTOR <= UINT32_MAX &&
           l->block_bytes == SECTOR && r->block_bytes == SECTOR && l->reserved == r->reserved &&
           l->dos_type == r->dos_type && (l->dos_type == SFS0 || l->dos_type == SFS2) &&
           dolly_block_size(a) == dolly_block_size(b) &&
           dolly_block_size(a) % SECTOR == 0 && l->start <= dolly_block_size(a) &&
           l->length <= dolly_block_size(a) - l->start;
}

static uint64_t blockat(const DollyVetLayout *l, uint32_t at)
{
    return l->start + (uint64_t)at * SECTOR;
}

static int scaffold(DollyBlockSource *s, const DollyVetLayout *l, const Layout *v, Scan *scan)
{
    unsigned char p[SECTOR];
    const unsigned name = v->type == SFS2 ? 51u : 49u;
    if (!read_bytes(s, blockat(l, v->hash), p, SECTOR) ||
        !header(p, HTAB, v->hash, v->type) || beword(p, 12) != 1u) return 0;
    unsigned hashes = 0;
    for (unsigned i = 16u; i < SECTOR; i += 4u) {
        const uint32_t n = beword(p, i);
        if (n && n != 2u) return 0;
        if (n) ++hashes;
    }
    if (hashes != 1u || !read_bytes(s, blockat(l, v->dir), p, SECTOR) ||
        !header(p, OBJC, v->dir, v->type) || beword(p, 12) != 1u ||
        beword(p, 16) || beword(p, 20) || beword(p, 28) != 2u ||
        p[name-1u] != 0x87u || memcmp(p+name, ".recycled", sizeof(".recycled")) ||
        !zeroes(p+name+sizeof(".recycled"), SECTOR-name-sizeof(".recycled"))) return 0;
    if (!read_bytes(s, blockat(l, v->extent), p, SECTOR) ||
        !header(p, BNDC, v->extent, v->type) ||
        p[12] || p[13] || p[14] != 1u || p[15] != (v->type == SFS2 ? 16u : 14u) ||
        !zeroes(p+16, SECTOR-16u)) return 0;
    for (uint32_t i = 0; i < v->pages; ++i) {
        const uint32_t first = i*MAP_SPAN, at = v->bitmaps + i;
        if (!on_poll(scan, DOLLY_VET_BITMAP, (uint64_t)i * SECTOR) ||
            !read_bytes(s, blockat(l, at), p, SECTOR) || !header(p, BTMP, at, v->type))
            return 0;
        for (uint32_t k = 0; k < MAP_SPAN && k <= v->last - first; ++k) {
            const uint32_t block = k + first;
            const int free_block = !!(p[MAP_HEADER + k/8u] & (0x80u >> (k%8u)));
            if (free_block != (block >= v->bitmaps + v->pages && block != v->last))
                return 0;
        }
    }
    scan->base += (uint64_t)v->pages * SECTOR;
    return 1;
}

static int setup(DollyBlockSource *cur, const DollyVetLayout *l, DollyBlockSource *ref,
                 Scan *scan, Layout *v)
{
    unsigned char a[SECTOR], b[SECTOR];
    v->type = l->dos_type;
    v->last = (uint32_t)(l->length / SECTOR) - 1u;
    v->pages = v->last / MAP_SPAN + 1u;
    if (v->pages > DOLLY_UNFORMAT_SFS_MAX_PATCHES - 8u ||
        !read_bytes(cur, l->start, a, SECTOR) || !read_bytes(ref, l->start, b, SECTOR) ||
        !header(a, v->type, 0, v->type) || !header(b, v->type, 0, v->type) ||
        !same_roots(a, b)) return 0;
    v->bitmaps = beword(a, 96); v->admin = beword(a, 100); v->object = beword(a, 104);
    v->extent = beword(a, 108); v->index = beword(a, 112);
    if (v->admin != 2u || v->object != 3u || v->extent != 6u || v->index != 7u ||
        v->bitmaps != 34u || v->pages >= v->last - v->bitmaps) return 0;
    const uint32_t current_stamp = beword(a,16), reference_stamp = beword(b,16);
    if (!read_bytes(cur, blockat(l,v->last), a, SECTOR) ||
        !read_bytes(ref, blockat(l,v->last), b, SECTOR) ||
        !header(a, v->type, v->last, v->type) || !header(b, v->type, v->last, v->type) ||
        !same_roots(a, b) || beword(a,16) != current_stamp ||
        beword(b,16) != reference_stamp) return 0;
    if (!read_bytes(cur, blockat(l,v->object), a, SECTOR) ||
        !read_bytes(ref, blockat(l,v->object), b, SECTOR) ||
        !header(a, OBJC, v->object, v->type) || !header(b, OBJC, v->object, v->type)) return 0;
    v->hash = beword(a, 36); v->dir = beword(a, 40);
    if (v->hash != v->object+1u || v->dir != v->index+1u ||
        v->hash != beword(b, 36) || v->dir != beword(b, 40) ||
        beword(a, SECTOR-28u) != v->last - v->bitmaps - v->pages ||
        beword(b, SECTOR-28u) >= beword(a, SECTOR-28u)) return 0;
    return scaffold(cur, l, v, scan);
}

static uint32_t allowed(const Layout *v, uint32_t at)
{
    if (!at || at == v->last) return v->type;
    if (at == v->admin) return ADMC;
    if (at == v->object || at == v->dir) return OBJC;
    if (at == v->hash) return HTAB;
    if (at == v->extent) return BNDC;
    if (at == v->index) return NDC;
    if (at >= v->bitmaps && at-v->bitmaps < v->pages) return BTMP;
    return 0;
}

#define TROK UINT32_C(0x54524f4b)
#define TRFA UINT32_C(0x54524641)
#define TRST UINT32_C(0x54525354)
enum { TRST_DATA = 16, TRST_PAYLOAD = SECTOR-TRST_DATA, OP_HEADER = 7 };

typedef struct Fragment {
    uint32_t block, next;
    unsigned incoming, seen;
} Fragment;

static unsigned fragment_slot(const Fragment *f,unsigned n,uint32_t block)
{
    for(unsigned i=0;i<n;++i)if(f[i].block==block)return i;
    return n;
}

static int sfs_survey_scaffold(DollyBlockSource *s,const DollyVetLayout *l,Layout *v,Scan *scan)
{
    unsigned char primary[SECTOR],p[SECTOR];
    const uint64_t size=dolly_block_size(s);
    if(!size || !l->start || l->start%SECTOR || l->length%SECTOR ||
       l->start>size || l->length>size-l->start ||
       l->length/SECTOR<=40u || l->length/SECTOR>UINT32_MAX ||
       l->block_bytes!=SECTOR || (l->dos_type!=SFS0 && l->dos_type!=SFS2))return 0;
    v->type=l->dos_type;
    v->last=(uint32_t)(l->length/SECTOR)-1u;
    v->pages=v->last/MAP_SPAN+1u;
    if(v->pages>DOLLY_UNFORMAT_SFS_MAX_PATCHES-8u ||
       !read_bytes(s,l->start,primary,SECTOR) || !header(primary,v->type,0,v->type) ||
       !read_bytes(s,blockat(l,v->last),p,SECTOR) || !header(p,v->type,v->last,v->type) ||
       memcmp(primary+12,p+12,SECTOR-12u))return 0;
    v->bitmaps=beword(primary,96);v->admin=beword(primary,100);v->object=beword(primary,104);
    v->extent=beword(primary,108);v->index=beword(primary,112);
    if(v->bitmaps!=34u || v->admin!=2u || v->object!=3u || v->extent!=6u ||
       v->index!=7u || v->pages>=v->last-v->bitmaps ||
       !read_bytes(s,blockat(l,v->object),p,SECTOR) || !header(p,OBJC,v->object,v->type) ||
       beword(p,SECTOR-28u)!=v->last-v->bitmaps-v->pages)return 0;
    v->hash=beword(p,36);v->dir=beword(p,40);
    return v->hash==4u && v->dir==8u &&
           read_bytes(s,blockat(l,5u),p,SECTOR) && header(p,TROK,5u,v->type) &&
           zeroes(p+12,SECTOR-12u) && scaffold(s,l,v,scan) && clean(s,l,scan);
}

/* The native samples use big-endian longword runs. Other SFS versions
 * are known to use word runs; do not silently try alternate formats and
 * promote whichever happens to give a valid additive checksum. */
static int sfs_unpack_longword_runs(const unsigned char *p,size_t n,
                                  unsigned char *block,int from_zero,uint16_t *retained,
                                  unsigned char *literal)
{
    size_t read=0, written=0;
    unsigned keeps=0;
    while(read<n && written<SECTOR) {
        const unsigned code=p[read++];
        const unsigned words=(code&63u)+1u, span=4u*words, kind=code>>6;
        if(span>SECTOR-written) return 0;
        if(kind==3u) {
            if(span>n-read)return 0;
            memcpy(block+written,p+read,span);
            read+=span;
        } else if(kind==1u) {
            if(from_zero)return 0; /* The from-zero encoder has no copy runs. */
            keeps+=words;
        } else memset(block+written,kind==2u?255:0,span);
        if(kind!=1u)memset(literal+written/4u,1,words);
        written+=span;
    }
    if(read!=n || written!=SECTOR)return 0;
    *retained=(uint16_t)keeps;
    return 1;
}

static int sfs_journal_metadata(const unsigned char *p,uint32_t at,const Layout *v)
{
    const uint32_t type=beword(p,0), rooted=allowed(v,at);
    return (rooted?type==rooted:
            (type==ADMC || type==OBJC || type==HTAB || type==BNDC || type==NDC)) &&
           header(p,type,at,v->type);
}

typedef struct JournalPage {
    uint32_t at;
    unsigned char data[SECTOR], literal[SECTOR/4u];
} JournalPage;

typedef struct JournalLinks {
    JournalPage extent, index, directory, hash, bitmap, top, root_hash;
    int ambiguous;
} JournalLinks;

static void save_journal_page(JournalLinks *w,JournalPage *page,const unsigned char *data,
                              const unsigned char *literal,uint32_t at)
{
    if(page->at) {w->ambiguous=1;return;}
    page->at=at;
    memcpy(page->data,data,SECTOR);
    memcpy(page->literal,literal,SECTOR/4u);
}

static int journal_has(const JournalPage *page,unsigned off,unsigned n)
{
    for(unsigned i=off;i<off+n;++i)if(!page->literal[i/4u])return 0;
    return 1;
}

static unsigned get16(const unsigned char *p)
{
    return (unsigned)p[0]*256u+p[1];
}

/* Require literal historical used bits. A bit retained from the
 * Quick Format scaffold has no authority over the old allocation. */
static int journal_allocation(const JournalPage *bitmap,const Layout *v,uint32_t first,uint32_t count)
{
    if(bitmap->at!=v->bitmaps || first>=MAP_SPAN || count>MAP_SPAN-first)return 0;
    for(uint32_t b=first;b<first+count;++b) {
        const unsigned off=MAP_HEADER+b/8u;
        if(!journal_has(bitmap,off,1u) || bitmap->data[off]&(0x80u>>(b%8u)))return 0;
    }
    return 1;
}

/* Limited to the independently corroborated subset of a flat journal.
 * No links are inferred for entries whose start, length or owner was
 * borrowed from the current BNDC. Missing successors remain unknown. */
static void corroborate_journal_links(const JournalLinks *w,const Layout *v,
                                     const Fragment *fragments,unsigned used,
                                     DollyUnformatSfsEvidence *out)
{
    const JournalPage *e=&w->extent, *x=&w->index;
    const unsigned char *dir=w->directory.data, *hash=w->hash.data;
    const unsigned sfs2=v->type==SFS2, stride=sfs2?16u:14u, name=sfs2?27u:25u;
    const unsigned extent_count=get16(e->data+12u);
    enum { SLOTS=(SECTOR-20)/10, BUCKETS=(SECTOR-16)/4 };
    if(w->ambiguous || !w->directory.at || !w->hash.at || !e->at || !x->at ||
       beword(dir,12)<2u || beword(hash,12)!=beword(dir,12) ||
       beword(dir,16) || beword(dir,20) ||
       beword(x->data,12)!=1u || beword(x->data,16)!=1u ||
       !journal_has(e,12u,4u) || e->data[14]!=1u || e->data[15]!=stride ||
       !extent_count || extent_count>(SECTOR-16u)/stride)return;

    /* Stage identities first: a duplicate or malformed record rejects
     * the pair, rather than yielding a partial list before the conflict. */
    unsigned offsets[SLOTS]={0};
    for(size_t at=24u;at+8u<=SECTOR;) {
        const unsigned char *p=dir+at;
        const uint32_t id=beword(p,4);
        if(!id)break;
        if(id>SLOTS || id<2u || offsets[id-1u] || SECTOR-at<name+2u ||
           p[name-1u]&224u)return;
        const unsigned char *end=memchr(p+name,0,SECTOR-at-name);
        if(!end || end==p+name)return;
        for(const unsigned char *c=p+name;c<end;++c)
            if(*c<32u || *c=='/' || *c==':' || *c=='\\')return;
        const unsigned char *comment=memchr(end+1u,0,SECTOR-(size_t)(end+1u-dir));
        if(!comment)return;
        offsets[id-1u]=(unsigned)at;
        at=((size_t)(comment-dir)+2u)&~(size_t)1u;
    }
    for(unsigned bucket=0;bucket<BUCKETS;++bucket) {
        const uint32_t id=beword(hash,16u+4u*bucket);
        if(id && (id>SLOTS || !offsets[id-1u]))return;
    }

    for(unsigned id=2;id<=SLOTS && out->file_links<DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS;++id) {
        if(!offsets[id-1u])continue;
        const unsigned char *p=dir+offsets[id-1u];
        const unsigned node=20u+10u*(id-1u);
        if(!journal_has(x,node+8u,2u))continue;
        const unsigned bucket=get16(x->data+node+8u)%BUCKETS;
        unsigned hashed=0;
        for(unsigned j=0;j<BUCKETS;++j)if(beword(hash,16u+j*4u)==id)++hashed;
        if(hashed!=1u || beword(hash,16u+bucket*4u)!=id)continue;
        unsigned missing=0, conflict=0;
        for(unsigned j=0;j<4u;++j) {
            const unsigned expect=(w->directory.at>>(24u-j*8u))&255u;
            if(!journal_has(x,node+j,1u))++missing;
            else if(x->data[node+j]!=expect)conflict=1;
        }
        if(conflict)continue;

        const uint32_t key=beword(p,12);
        const uint64_t size=sfs2?(uint64_t)beword(p,16)*65536u+get16(p+20u):beword(p,16);
        const uint32_t owner=UINT32_C(0x80000000)|id;
        if(!size) {
            /* The matching from-zero OBJC and surviving HTAB attest to
             * the empty entry. Do not ignore a contradictory old extent. */
            if(key)continue;
            for(unsigned j=0;j<extent_count;++j) {
                const unsigned at=16u+j*stride;
                if(journal_has(e,at+8u,4u) && beword(e->data+at,8u)==owner)conflict=1;
            }
            if(!conflict)out->links[out->file_links++]=(DollyUnformatSfsFileLink){
                .object=id,.container=w->directory.at,.owner_bytes_missing=(uint8_t)missing};
            continue;
        }
        const uint64_t wanted=(size+SECTOR-1u)/SECTOR;
        if(key<v->bitmaps+v->pages || key>=v->last || wanted>v->last-key)continue;
        for(unsigned j=0;j<used;++j)
            if(fragments[j].block>=key && fragments[j].block-key<wanted)conflict=1;
        for(unsigned j=0;j<out->operations;++j)
            if(out->targets[j].block>=key && out->targets[j].block-key<wanted)conflict=1;
        if(conflict)continue;
        unsigned matches=0, same_owner=0, overlaps=0, terminal=0, continuation=0;
        for(unsigned j=0;j<extent_count;++j) {
            const unsigned at=16u+j*stride;
            const unsigned char *q=e->data+at;
            if(journal_has(e,at+8u,4u)) {
                if(beword(q,8)==owner)++same_owner;
                /* The first run already accounts for the complete file
                 * size. An explicit backlink from another row conflicts. */
                if(beword(q,8)==key)++continuation;
            }
            if(!journal_has(e,at,4u) || !journal_has(e,at+12u,stride-12u))continue;
            const uint32_t start=beword(q,0), blocks=sfs2?beword(q,12):get16(q+12u);
            if(!blocks || start>=v->last || blocks>v->last-start)continue;
            if(start<key+wanted && key<start+blocks)++overlaps;
            if(start!=key || blocks!=wanted || !journal_has(e,at+8u,4u) ||
               beword(q,8)!=owner)continue;
            const int next_explicit=journal_has(e,at+4u,4u);
            if(next_explicit && beword(q,4))continue;
            terminal=(unsigned)next_explicit;
            ++matches;
        }
        if(matches==1u && same_owner==1u && overlaps==1u && !continuation)
            out->links[out->file_links++]=(DollyUnformatSfsFileLink){
                .object=id,.container=w->directory.at,.first_block=key,.blocks=(uint32_t)wanted,
                .logical_bytes=size,.owner_bytes_missing=(uint8_t)missing,
                .terminal_explicit=(uint8_t)terminal,
                .allocation_corroborated=(uint8_t)journal_allocation(&w->bitmap,v,key,(uint32_t)wanted)};
    }
}

static void sfs_put(unsigned char *p,uint32_t value)
{
    p[0]=(unsigned char)(value>>24);p[1]=(unsigned char)(value>>16);
    p[2]=(unsigned char)(value>>8);p[3]=(unsigned char)value;
}

static void seal_sector(unsigned char *p,uint32_t type)
{
    uint32_t sum=type==SFS2?2u:1u;
    sfs_put(p+4u,0);
    for(unsigned i=0;i<SECTOR;i+=4u)sum+=beword(p,i);
    sfs_put(p+4u,0u-sum);
}

enum { SFS_PROJECTION_SECTORS=DOLLY_SFS_LOCAL_PROJECTION_SECTORS,
       SFS_SELECTION_SECTORS=SFS_PROJECTION_SECTORS+2 };
typedef struct SfsProjection {
    DollyBlockSource *source;
    unsigned count;
    struct {
        uint64_t at;
        unsigned char bytes[SECTOR];
    } sectors[SFS_SELECTION_SECTORS];
} SfsProjection;

static DollyBlockReadResult projection_read(void *opaque,uint64_t at,void *buf,size_t n)
{
    const SfsProjection *p=opaque;
    const DollyBlockReadResult r=dolly_block_read(p->source,at,buf,n);
    if(r.status!=DOLLY_BLOCK_OK || r.bytes_read!=n)return r;
    for(unsigned i=0;i<p->count;++i) {
        const uint64_t start=p->sectors[i].at, end=start+SECTOR;
        const uint64_t lo=start>at?start:at, hi=end<at+n?end:at+n;
        if(hi>lo)memcpy((unsigned char *)buf+(size_t)(lo-at),p->sectors[i].bytes+(size_t)(lo-start),
                        (size_t)(hi-lo));
    }
    return r;
}

static void projection_close(void *opaque) {free(opaque);}

static const unsigned char *confirmed_parent(const JournalLinks *w,unsigned parent,
                                             unsigned name,unsigned *name_bytes,
                                             unsigned *hash16)
{
    const JournalPage *top=&w->top,*root_hash=&w->root_hash,*index=&w->index;
    const unsigned node=20u+(parent-1u)*10u;
    if(!top->at || !root_hash->at || !journal_has(index,node+8u,2u))return NULL;
    *hash16=get16(index->data+node+8u);
    const unsigned bucket=16u+4u*(*hash16%((SECTOR-16u)/4u));
    if(!journal_has(root_hash,bucket,4u) || beword(root_hash->data,bucket)!=parent)return NULL;
    const unsigned char *found=NULL;
    for(unsigned at=24u;at+name+1u<SECTOR;at+=2u) {
        const unsigned char *p=top->data+at;
        if(!journal_has(top,at+12u,8u) || beword(p,12)!=w->hash.at ||
           beword(p,16)!=w->directory.at || p[name-1u]!=128u ||
           !journal_has(top,at+name-1u,1u))continue;
        /* Corroborate at least the low object-ID half with the literal
         * bytes. The parent ID also comes from both checked child blocks. */
        if(!journal_has(top,at+6u,2u) || get16(p+6u)!=parent)continue;
        if(journal_has(top,at+4u,2u) && get16(p+4u))continue;
        const unsigned char *end=memchr(p+name,0,SECTOR-at-name);
        if(!end || end==p+name || end-(p+name)>30 ||
           !journal_has(top,at+name,(unsigned)(end-(p+name))+1u))continue;
        for(const unsigned char *q=p+name;q<end;++q)
            if(*q<32u || *q>=127u || *q=='/' || *q==':' || *q=='\\')return NULL;
        if(found)return NULL;
        found=p+name;*name_bytes=(unsigned)(end-(p+name));
    }
    return found;
}

static int name_hash_matches(const unsigned char *p,unsigned n,int sensitive,unsigned expect)
{
    if(!n || (p[0]=='.' && (n==1u || (n==2u && p[1]=='.'))))return 0;
    unsigned h=n;
    for(unsigned i=0;i<n;++i) {
        unsigned c=p[i];
        if(c<32u || c>=127u || c=='/' || c==':' || c=='\\')return 0;
        if(!sensitive && c>='a' && c<='z')c-=32u;
        h=(h*13u+c)&65535u;
    }
    return h==expect;
}

static int sfs_audit_partial_projection(DollyBlockSource *s,const DollyVetLayout *l,const Layout *v,
         Scan *scan,const JournalLinks *w,DollyUnformatSfsEvidence *e,DollyBlockSource **retained,
         const DollyUnformatSfsSelection *selection,unsigned count
#ifdef DOLLY_QA_SFS_PROJECTION
         ,DollyUnformatSfsStage sink,void *context
#endif
         )
{
    enum { ADM,ROOT,HASH,EXTENT,INDEX,DIR,MAP,CHILD_HASH,CHILD_DIR };
    const unsigned sfs2=v->type==SFS2,stride=sfs2?16u:14u,name=sfs2?27u:25u;
    const unsigned slots=(SECTOR-20u)/10u;
    if(!e->file_links || !w->directory.at ||
       !w->hash.at || w->hash.at==w->directory.at || w->directory.at<=v->dir ||
       w->hash.at<=v->dir)return 0;
    const uint32_t parent=beword(w->directory.data,12);
    if(parent<=2u || parent>slots || parent!=beword(w->hash.data,12))return 0;
    unsigned name_bytes=0,parent_hash=0;
    const unsigned char *label=confirmed_parent(w,parent,name,&name_bytes,&parent_hash);
    unsigned char primary[SECTOR];
    if(!label || !read_bytes(s,l->start,primary,SECTOR) || !header(primary,v->type,0,v->type))
        return 0;
    const int sensitive=!!(primary[20]&128u);
    if(!name_hash_matches(label,name_bytes,sensitive,parent_hash))return 0;
    /* Validate the entire historic directory before filtering it. A named
     * selection must match one corroborated object exactly, not guess by
     * a label or use a directory record without independent evidence. */
    unsigned entries=0,kept=0,names_used=0;
    uint64_t retain=0,matched=0;
    unsigned offsets[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS],ends[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
    for(unsigned at=24u;at+8u<=SECTOR;) {
        const unsigned char *p=w->directory.data+at;
        const uint32_t id=beword(p,4);
        if(!id)break;
        unsigned i=0;
        while(i<e->file_links && e->links[i].object!=id)++i;
        if(i==e->file_links || id==parent || SECTOR-at<name+2u ||
           (e->links[i].blocks && !e->links[i].allocation_corroborated))return 0;
        const unsigned char *end=memchr(p+name,0,SECTOR-at-name);
        if(!end || !name_hash_matches(p+name,(unsigned)(end-(p+name)),sensitive,
                                      get16(w->index.data+20u+10u*(id-1u)+8u)))return 0;
        const unsigned char *comment=memchr(end+1u,0,SECTOR-(size_t)(end+1u-w->directory.data));
        if(!comment || entries>=e->file_links)return 0;
        const unsigned next=(unsigned)((comment-w->directory.data+2u)&~(size_t)1u);
        int keep=!selection;
        for(unsigned j=0;j<count;++j)
            if(selection[j].object==id) {
                if(keep || !selection[j].name || strcmp(selection[j].name,(const char *)(p+name)))return 0;
                keep=1;
                matched|=UINT64_C(1)<<j;
            }
        if(keep) {
            const unsigned n=(unsigned)(end-(p+name))+1u;
            if(n>sizeof(e->review.names)-names_used)return 0;
            memcpy(e->review.names+names_used,p+name,n);
            e->review.files[kept].name_offset=names_used;
            e->review.files[kept].object=id;
            e->review.files[kept].logical_bytes=e->links[i].logical_bytes;
            offsets[kept]=at;ends[kept++]=next;
            names_used+=n;
            retain|=UINT64_C(1)<<i;
        }
        at=next;
        ++entries;
    }
    if(entries!=e->file_links || !kept ||
       (selection && matched!=((UINT64_C(1)<<count)-1u)))return 0;
    const int selective=kept!=entries;
    const uint32_t where[SFS_SELECTION_SECTORS]=
        {v->admin,v->object,v->hash,v->extent,v->index,v->dir,v->bitmaps,w->hash.at,w->directory.at};
    SfsProjection *p=calloc(1,sizeof(*p));
    if(!p)return 0;
    p->source=s;
    p->count=selective?SFS_SELECTION_SECTORS:SFS_PROJECTION_SECTORS;
    int passed=0;
    for(unsigned i=0;i<p->count;++i) {
        p->sectors[i].at=blockat(l,where[i]);
        const uint32_t type=i==CHILD_HASH?HTAB:i==CHILD_DIR?OBJC:allowed(v,where[i]);
        if(!read_bytes(s,p->sectors[i].at,p->sectors[i].bytes,SECTOR) ||
           !header(p->sectors[i].bytes,type,where[i],v->type))goto done;
    }
    if(selective) {
        unsigned char *child_hash=p->sectors[CHILD_HASH].bytes,*child_dir=p->sectors[CHILD_DIR].bytes;
        if(memcmp(child_hash,w->hash.data,SECTOR) || memcmp(child_dir,w->directory.data,SECTOR))goto done;
        memset(child_hash+16u,0,SECTOR-16u);
        memset(child_dir+24u,0,SECTOR-24u);
        unsigned out=24u;
        for(unsigned i=0;i<kept;++i) {
            const unsigned id=e->review.files[i].object,span=ends[i]-offsets[i];
            const unsigned child_bucket=16u+4u*(get16(w->index.data+20u+10u*(id-1u)+8u)%((SECTOR-16u)/4u));
            if(beword(child_hash,child_bucket) || span>SECTOR-out)goto done;
            sfs_put(child_hash+child_bucket,id);
            memcpy(child_dir+out,w->directory.data+offsets[i],span);
            out+=span;
        }
    }
    unsigned char *adm=p->sectors[ADM].bytes,*root=p->sectors[ROOT].bytes;
    unsigned char *ht=p->sectors[HASH].bytes,*bndc=p->sectors[EXTENT].bytes;
    unsigned char *ndc=p->sectors[INDEX].bytes,*dir=p->sectors[DIR].bytes,*map=p->sectors[MAP].bytes;
    const uint32_t base=beword(adm,24);
    if(beword(adm,12) || beword(adm,16) || (adm[20]!=2u && adm[20]!=32u) ||
       !zeroes(adm+32,SECTOR-32u) || w->hash.at<base || w->hash.at-base>=32u ||
       w->directory.at<base || w->directory.at-base>=32u)goto done;
    const uint32_t marks=(UINT32_C(0x80000000)>>(w->hash.at-base))|
                         (UINT32_C(0x80000000)>>(w->directory.at-base));
    if(beword(adm,28)&marks)goto done;
    sfs_put(adm+28u,beword(adm,28)|marks);
    const unsigned bucket=16u+4u*(parent_hash%((SECTOR-16u)/4u));
    if(beword(ht,bucket) || beword(ndc,12)!=1u || beword(ndc,16)!=1u ||
       beword(ndc,20)!=v->object || beword(ndc,30)!=v->dir)goto done;
    sfs_put(ht+bucket,parent);
    const unsigned end=(24u+name+sizeof(".recycled")+2u)&~1u;
    if(end+name+name_bytes+2u>SECTOR || !zeroes(dir+end,SECTOR-end))goto done;
    unsigned char *entry=dir+end;
    sfs_put(entry+4,parent);
    sfs_put(entry+8,15u); /* Normalized access fields, not historical metadata. */
    sfs_put(entry+12,w->hash.at);
    sfs_put(entry+16,w->directory.at);
    entry[name-1u]=128u;
    memcpy(entry+name,label,name_bytes);
    memset(ndc+40,0,SECTOR-40u);
    unsigned char *node=ndc+20u+10u*(parent-1u);
    sfs_put(node,v->dir);
    node[8]=(unsigned char)(parent_hash>>8);node[9]=(unsigned char)parent_hash;

    uint32_t used=0,previous_end=v->bitmaps+v->pages;
    unsigned runs=0;
    unsigned char selected[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS]={0};
    for(unsigned rank=0;rank<kept;++rank) {
        unsigned i=e->file_links;
        for(unsigned j=0;j<e->file_links;++j)
            if((retain&(UINT64_C(1)<<j)) && !selected[j] &&
               (i==e->file_links || e->links[j].first_block<e->links[i].first_block))i=j;
        if(i==e->file_links)goto done;
        const DollyUnformatSfsFileLink *x=&e->links[i];
        if(x->object<=2u || x->object==parent || x->object>slots)goto done;
        selected[i]=1;
        node=ndc+20u+10u*(x->object-1u);
        sfs_put(node,w->directory.at);
        memcpy(node+8,w->index.data+20u+10u*(x->object-1u)+8u,2u);
        if(!x->blocks) {
            if(x->first_block || x->logical_bytes)goto done;
            continue;
        }
        if(x->first_block<previous_end || x->first_block>=MAP_SPAN ||
           x->blocks>MAP_SPAN-x->first_block || runs>=(SECTOR-16u)/stride)goto done;
        previous_end=x->first_block+x->blocks;
        for(uint32_t b=x->first_block;b<previous_end;++b) {
            const unsigned bit=0x80u>>(b%8u);
            if(!(map[MAP_HEADER+b/8u]&bit))goto done;
            map[MAP_HEADER+b/8u]&=(unsigned char)~bit;
        }
        used+=x->blocks;
        unsigned char *run=bndc+16u+runs++*stride;
        sfs_put(run,x->first_block);
        sfs_put(run+4u,0); /* New terminal, not a reconstruction of an unknown old link. */
        sfs_put(run+8u,UINT32_C(0x80000000)|x->object);
        if(sfs2)sfs_put(run+12u,x->blocks);
        else {run[12]=(unsigned char)(x->blocks>>8);run[13]=(unsigned char)x->blocks;}
    }
    if(used>beword(root,SECTOR-28u))goto done;
    sfs_put(root+SECTOR-28u,beword(root,SECTOR-28u)-used);
    bndc[12]=0;bndc[13]=(unsigned char)runs;
    for(unsigned i=0;i<p->count;++i)seal_sector(p->sectors[i].bytes,v->type);
    DollyBlockSource *overlay=NULL;
    if(dolly_block_open_backend(dolly_block_size(s),projection_read,projection_close,p,&overlay)==DOLLY_BLOCK_OK) {
        passed=clean(overlay,l,scan);
#ifdef DOLLY_QA_SFS_PROJECTION
        if(passed && sink) {
            unsigned char *buf=malloc(CHUNK);
            const uint64_t size=dolly_block_size(overlay);
            if(!buf)passed=0;
            for(uint64_t at=0;passed && at<size;) {
                const size_t n=size-at<CHUNK?(size_t)(size-at):CHUNK;
                passed=on_poll(scan,DOLLY_VET_HISTORY,at) &&
                       read_bytes(overlay,at,buf,n) && sink(context,buf,n);
                at+=n;
            }
            free(buf);
        }
#endif
        passed=passed && !scan->stopped;
        if(passed) {
            memcpy(e->review.directory,label,name_bytes);
            e->review.count=kept;
        }
        if(passed && retained)*retained=overlay;
        else dolly_block_close(overlay);
        return passed;
    }
done:
    free(p);
    return passed;
}

static DollyUnformatSfsResult survey_journal(DollyBlockSource *s,const DollyVetLayout *l,
    const DollyVetHooks *hooks,DollyUnformatSfsEvidence *out,int project,DollyBlockSource **retained,
    const DollyUnformatSfsSelection *selection,unsigned count
#ifdef DOLLY_QA_SFS_PROJECTION
    ,DollyUnformatSfsStage sink,void *context
#endif
    )
{
    Scan scan={hooks,0,0};
    Layout v={0};
    Fragment chain[DOLLY_UNFORMAT_SFS_MAX_FRAGMENTS]={0};
    DollyUnformatSfsResult result=DOLLY_UNFORMAT_SFS_REFUSED;
    unsigned used=0, head=0, heads=0;
    if(!out)return result;
    memset(out,0,sizeof(*out));
    if(count>DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS || (!!selection!=!!count) ||
       !s || !l || !on_poll(&scan,DOLLY_VET_SOURCE,0) || !sfs_survey_scaffold(s,l,&v,&scan))
        return scan.stopped?DOLLY_UNFORMAT_SFS_STOPPED:result;
    unsigned char *buf=malloc((size_t)TRST_PAYLOAD*DOLLY_UNFORMAT_SFS_MAX_FRAGMENTS);
    if(!buf)return DOLLY_UNFORMAT_SFS_IO_ERROR;
    JournalLinks *links=calloc(1,sizeof(*links));
    if(!links) {free(buf);return DOLLY_UNFORMAT_SFS_IO_ERROR;}
    for(uint32_t first=0;first<=v.last;) {
        /* Reuse the stream allocation for bounded 16-sector scan reads. */
        const uint32_t remaining=v.last+1u-first;
        const uint32_t batch=remaining<16u?remaining:16u;
        const uint64_t progress=(uint64_t)first*SECTOR;
        if(!on_poll(&scan,DOLLY_VET_HISTORY,progress))goto done;
        if(!read_bytes(s,blockat(l,first),buf,(size_t)batch*SECTOR)) {
            result=DOLLY_UNFORMAT_SFS_IO_ERROR;goto done;
        }
        for(uint32_t j=0;j<batch;++j) {
            const unsigned char *p=buf+(size_t)j*SECTOR;
            const uint32_t id=beword(p,0), block=first+j;
            if((id!=TRST && id!=TRFA) || !header(p,id,block,v.type))continue;
            /* The empty map from scaffold() proves this whole range free. */
            if(id==TRFA || block<v.bitmaps+v.pages || block>=v.last ||
               used==DOLLY_UNFORMAT_SFS_MAX_FRAGMENTS)goto done;
            chain[used++]=(Fragment){.block=block,.next=beword(p,12)};
        }
        first+=batch;
    }
    for(unsigned i=0;i<used;++i)if(chain[i].next) {
        const unsigned k=fragment_slot(chain,used,chain[i].next);
        if(k==used || ++chain[k].incoming!=1u)goto done;
    }
    for(unsigned i=0;i<used;++i)if(!chain[i].incoming) {head=i;++heads;}
    if(heads!=1u)goto done;
    size_t bytes=0;
    unsigned visited=0, k=head;
    for(;;) {
        unsigned char p[SECTOR];
        if(chain[k].seen++ || !on_poll(&scan,DOLLY_VET_HISTORY,l->length))goto done;
        ++visited;
        if(!read_bytes(s,blockat(l,chain[k].block),p,SECTOR)) {
            result=DOLLY_UNFORMAT_SFS_IO_ERROR;goto done;
        }
        if(!header(p,TRST,chain[k].block,v.type) || beword(p,12)!=chain[k].next)goto done;
        memcpy(buf+bytes,p+TRST_DATA,TRST_PAYLOAD);
        bytes+=TRST_PAYLOAD;
        if(!chain[k].next)break;
        k=fragment_slot(chain,used,chain[k].next);
    }
    if(visited!=used)goto done;
    uint32_t previous=0;
    for(size_t at=0;at<bytes;) {
        if(zeroes(buf+at,(unsigned)(bytes-at)))break;
        if(bytes-at<OP_HEADER || out->operations==DOLLY_UNFORMAT_SFS_MAX_PATCHES)goto done;
        const unsigned length=(unsigned)buf[at]<<8|buf[at+1u];
        const uint32_t target=beword(buf+at,2);
        const unsigned flags=buf[at+6u];
        const size_t span=OP_HEADER+(length|1u);
        if(!length || span>bytes-at || flags>1u || target<=previous || target>=v.last ||
           target==5u || fragment_slot(chain,used,target)!=used)goto done;
        if(!on_poll(&scan,DOLLY_VET_HISTORY,l->length))goto done;
        unsigned char current[SECTOR], decoded[SECTOR], literal[SECTOR/4u]={0};
        if(!read_bytes(s,blockat(l,target),current,SECTOR)) {
            result=DOLLY_UNFORMAT_SFS_IO_ERROR;goto done;
        }
        if(flags)memset(decoded,0,SECTOR);
        else memcpy(decoded,current,SECTOR);
        const unsigned index=out->operations++;
        out->targets[index].block=target;
        out->targets[index].encoded_bytes=(uint16_t)length;
        out->targets[index].from_zero=(uint8_t)flags;
        if(sfs_unpack_longword_runs(buf+at+OP_HEADER,length,decoded,flags,
                                    &out->targets[index].retained_words,literal)) {
            out->targets[index].decoded32=!sfs_journal_metadata(decoded,target,&v)?
                DOLLY_SFS_JOURNAL_BLOCK_INVALID:
                memcmp(decoded,current,SECTOR)?DOLLY_SFS_JOURNAL_BLOCK_VALID:
                                               DOLLY_SFS_JOURNAL_BLOCK_IDENTICAL;
            if(!flags && target==v.extent && beword(decoded,0)==BNDC)
                save_journal_page(links,&links->extent,decoded,literal,target);
            else if(!flags && target==v.index && header(current,NDC,target,v.type) &&
                    beword(decoded,0)==NDC && beword(current,12u)==1u && beword(current,16u)==1u)
                save_journal_page(links,&links->index,decoded,literal,target);
            else if(!flags && target==v.bitmaps && header(current,BTMP,target,v.type) &&
                    beword(decoded,0)==BTMP)
                save_journal_page(links,&links->bitmap,decoded,literal,target);
            else if(!flags && target==v.dir && beword(decoded,0)==OBJC)
                save_journal_page(links,&links->top,decoded,literal,target);
            else if(!flags && target==v.hash && beword(decoded,0)==HTAB)
                save_journal_page(links,&links->root_hash,decoded,literal,target);
            else if(flags && out->targets[index].decoded32==DOLLY_SFS_JOURNAL_BLOCK_IDENTICAL) {
                if(beword(decoded,0)==OBJC)
                    save_journal_page(links,&links->directory,decoded,literal,target);
                else if(beword(decoded,0)==HTAB)
                    save_journal_page(links,&links->hash,decoded,literal,target);
            }
        }
        previous=target;at+=span;
    }
    if(!out->operations)goto done;
    out->first_fragment=chain[head].block;
    out->fragments=used;
    corroborate_journal_links(links,&v,chain,used,out);
    if(project && !sfs_audit_partial_projection(s,l,&v,&scan,links,out,retained,selection,count
#ifdef DOLLY_QA_SFS_PROJECTION
                                               ,sink,context
#endif
                                               ))goto done;
    result=DOLLY_UNFORMAT_SFS_READY;
done:
    free(links);
    free(buf);
    if(result!=DOLLY_UNFORMAT_SFS_READY)memset(out,0,sizeof(*out));
    return scan.stopped?DOLLY_UNFORMAT_SFS_STOPPED:result;
}

DollyUnformatSfsResult dolly_unformat_sfs_survey(DollyBlockSource *s,const DollyVetLayout *l,
    const DollyVetHooks *hooks,DollyUnformatSfsEvidence *out)
{
    return survey_journal(s,l,hooks,out,0,NULL,NULL,0
#ifdef DOLLY_QA_SFS_PROJECTION
                          ,NULL,NULL
#endif
                          );
}

DollyUnformatSfsResult dolly_unformat_sfs_audit_projection(DollyBlockSource *s,const DollyVetLayout *l,
    const DollyVetHooks *hooks,DollyUnformatSfsEvidence *out)
{
    return survey_journal(s,l,hooks,out,1,NULL,NULL,0
#ifdef DOLLY_QA_SFS_PROJECTION
                          ,NULL,NULL
#endif
                          );
}

static DollyUnformatSfsResult open_projection(DollyBlockSource *s,const DollyVetLayout *l,
    const DollyVetHooks *hooks,const DollyUnformatSfsSelection *selection,unsigned count,
    DollyBlockSource **out,DollyUnformatSfsReview *review)
{
    if(review)memset(review,0,sizeof(*review));
    if(!out)return DOLLY_UNFORMAT_SFS_REFUSED;
    *out=NULL;
    DollyUnformatSfsEvidence *e=malloc(sizeof(*e));
    if(!e)return DOLLY_UNFORMAT_SFS_IO_ERROR;
    const DollyUnformatSfsResult result=survey_journal(s,l,hooks,e,1,out,selection,count
#ifdef DOLLY_QA_SFS_PROJECTION
                                                       ,NULL,NULL
#endif
                                                       );
    if(review && result==DOLLY_UNFORMAT_SFS_READY)*review=e->review;
    free(e);
    return result;
}

DollyUnformatSfsResult dolly_unformat_sfs_open_projection(DollyBlockSource *s,
    const DollyVetLayout *l,const DollyVetHooks *hooks,DollyBlockSource **out,DollyUnformatSfsReview *review)
{
    return open_projection(s,l,hooks,NULL,0,out,review);
}

DollyUnformatSfsResult dolly_unformat_sfs_select_projection(DollyBlockSource *s,
    const DollyVetLayout *l,const DollyVetHooks *hooks,const DollyUnformatSfsSelection *selection,
    unsigned count,DollyBlockSource **out,DollyUnformatSfsReview *review)
{
    if(!selection || !count) {
        if(out)*out=NULL;
        if(review)memset(review,0,sizeof(*review));
        return DOLLY_UNFORMAT_SFS_REFUSED;
    }
    return open_projection(s,l,hooks,selection,count,out,review);
}

#ifdef DOLLY_QA_SFS_PROJECTION
DollyUnformatSfsResult dolly_unformat_sfs_qa_fixture(DollyBlockSource *s,const DollyVetLayout *l,
    const DollyVetHooks *hooks,DollyUnformatSfsEvidence *out,DollyUnformatSfsStage sink,void *context)
{
    if(!sink)return DOLLY_UNFORMAT_SFS_REFUSED;
    return survey_journal(s,l,hooks,out,1,NULL,NULL,0,sink,context);
}
#endif

static void propose(DollyUnformatSfsPlan *out, uint64_t off,
                    const unsigned char *a, const unsigned char *b)
{
    DollyVetRootChecksumPlan *patch = out->patches + out->count++;
    patch->offset = off;
    memcpy(patch->before, a, SECTOR);
    memcpy(patch->after, b, SECTOR);
}

DollyUnformatSfsResult dolly_unformat_sfs_plan(DollyBlockSource *cur,
    const DollyVetLayout *l, DollyBlockSource *ref, const DollyVetLayout *r,
    const DollyVetHooks *hooks, DollyUnformatSfsPlan *out)
{
    Scan scan = {hooks, 0, 0};
    Layout v;
    DollyUnformatSfsResult status = DOLLY_UNFORMAT_SFS_REFUSED;
    if (!out) return status;
    out->count = 0;
    if (!compatible(cur, l, ref, r) || !on_poll(&scan,DOLLY_VET_SOURCE,0) ||
        !setup(cur,l,ref,&scan,&v) || !clean(cur,l,&scan) || !clean(ref,r,&scan))
        return scan.stopped ? DOLLY_UNFORMAT_SFS_STOPPED : status;
    unsigned char *buf = malloc(2u * CHUNK);
    if (!buf) return DOLLY_UNFORMAT_SFS_IO_ERROR;
    const uint64_t size = dolly_block_size(cur);
    for (uint64_t off = 0; off < size;) {
        const size_t n = size-off < CHUNK ? (size_t)(size-off) : CHUNK;
        if (!on_poll(&scan,DOLLY_VET_HISTORY,off)) goto done;
        if (!read_bytes(cur,off,buf,n) || !read_bytes(ref,off,buf+CHUNK,n)) {
            status = DOLLY_UNFORMAT_SFS_IO_ERROR;
            goto done;
        }
        for (size_t j = 0; j < n; j += SECTOR) {
            const uint64_t pos = off + j;
            const unsigned char *a = buf+j, *b = buf+CHUNK+j;
            if (!memcmp(a,b,SECTOR)) continue;
            if (pos < l->start || pos-l->start >= l->length) goto done;
            const uint32_t at = (uint32_t)((pos-l->start)/SECTOR);
            const uint32_t id = allowed(&v,at);
            if (!id || !header(a,id,at,v.type) || !header(b,id,at,v.type) ||
                out->count == DOLLY_UNFORMAT_SFS_MAX_PATCHES) goto done;
            propose(out,pos,a,b);
        }
        off += n;
    }
    if (out->count >= 2u && out->patches[0].offset == l->start &&
        out->patches[out->count-1u].offset == blockat(l,v.last) &&
        on_poll(&scan,DOLLY_VET_HISTORY,size)) status = DOLLY_UNFORMAT_SFS_READY;
done:
    free(buf);
    if (status != DOLLY_UNFORMAT_SFS_READY) out->count = 0;
    return scan.stopped ? DOLLY_UNFORMAT_SFS_STOPPED : status;
}

static int same_plan(const DollyUnformatSfsPlan *a, const DollyUnformatSfsPlan *b)
{
    if (a->count != b->count) return 0;
    for (unsigned i = 0; i < a->count; ++i)
        if (a->patches[i].offset != b->patches[i].offset ||
            memcmp(a->patches[i].before,b->patches[i].before,SECTOR) ||
            memcmp(a->patches[i].after,b->patches[i].after,SECTOR)) return 0;
    return 1;
}

DollyUnformatSfsResult dolly_unformat_sfs_stage(DollyBlockSource *cur,
    const DollyVetLayout *l, DollyBlockSource *ref, const DollyVetLayout *r,
    const DollyVetHooks *hooks, const DollyUnformatSfsPlan *approved,
    DollyUnformatSfsStage write_stage, void *opaque)
{
    if (!approved || !write_stage || !approved->count ||
        approved->count > DOLLY_UNFORMAT_SFS_MAX_PATCHES) return DOLLY_UNFORMAT_SFS_REFUSED;
    DollyUnformatSfsPlan *fresh = malloc(sizeof(*fresh));
    if (!fresh) return DOLLY_UNFORMAT_SFS_IO_ERROR;
    DollyUnformatSfsResult result = dolly_unformat_sfs_plan(cur,l,ref,r,hooks,fresh);
    if (result != DOLLY_UNFORMAT_SFS_READY || !same_plan(approved,fresh)) {
        free(fresh);
        return result == DOLLY_UNFORMAT_SFS_READY ? DOLLY_UNFORMAT_SFS_REFUSED : result;
    }
    unsigned char *buf = malloc(2u * CHUNK);
    if (!buf) { free(fresh); return DOLLY_UNFORMAT_SFS_IO_ERROR; }
    Scan scan = {hooks, 0, 0};
    const uint64_t size = dolly_block_size(cur);
    unsigned patch = 0;
    result = DOLLY_UNFORMAT_SFS_IO_ERROR;
    for (uint64_t off = 0; off < size;) {
        const size_t n = size-off < CHUNK ? (size_t)(size-off) : CHUNK;
        if (!on_poll(&scan,DOLLY_VET_HISTORY,off) ||
            !read_bytes(cur,off,buf,n) || !read_bytes(ref,off,buf+CHUNK,n)) goto done;
        while (patch < fresh->count && fresh->patches[patch].offset-off < n) {
            const DollyVetRootChecksumPlan *p = fresh->patches + patch++;
            unsigned char *at = buf + (size_t)(p->offset-off);
            if (memcmp(at,p->before,SECTOR)) { result = DOLLY_UNFORMAT_SFS_REFUSED; goto done; }
            memcpy(at,p->after,SECTOR);
        }
        if (memcmp(buf,buf+CHUNK,n)) { result = DOLLY_UNFORMAT_SFS_REFUSED; goto done; }
        if (!write_stage(opaque,buf,n)) goto done;
        off += n;
    }
    if (patch == fresh->count && on_poll(&scan,DOLLY_VET_HISTORY,size))
        result = DOLLY_UNFORMAT_SFS_READY;
done:
    free(buf);
    free(fresh);
    return scan.stopped ? DOLLY_UNFORMAT_SFS_STOPPED : result;
}

DollyUnformatSfsResult dolly_unformat_sfs_verify(DollyBlockSource *staged,
    DollyBlockSource *ref, const DollyVetLayout *r, const DollyVetHooks *hooks)
{
    if (!compatible(staged,r,ref,r)) return DOLLY_UNFORMAT_SFS_REFUSED;
    unsigned char *buf = malloc(2u * CHUNK);
    if (!buf) return DOLLY_UNFORMAT_SFS_IO_ERROR;
    Scan scan = {hooks, 0, 0};
    const uint64_t size = dolly_block_size(staged);
    DollyUnformatSfsResult result = DOLLY_UNFORMAT_SFS_IO_ERROR;
    for (uint64_t off = 0; off < size;) {
        const size_t n = size-off < CHUNK ? (size_t)(size-off) : CHUNK;
        if (!on_poll(&scan,DOLLY_VET_HISTORY,off) ||
            !read_bytes(staged,off,buf,n) || !read_bytes(ref,off,buf+CHUNK,n)) goto done;
        if (memcmp(buf,buf+CHUNK,n)) { result = DOLLY_UNFORMAT_SFS_REFUSED; goto done; }
        off += n;
    }
    scan.base = size;
    result = clean(staged,r,&scan) ? DOLLY_UNFORMAT_SFS_READY : DOLLY_UNFORMAT_SFS_REFUSED;
done:
    free(buf);
    return scan.stopped ? DOLLY_UNFORMAT_SFS_STOPPED : result;
}
