#include "dolly_unformat_ffs_selective.h"
#include "dolly_ffs_empty_header.h"
#include <stdlib.h>
#include <string.h>

#define FILE_ENTRY (UINT32_MAX-2u)
enum { BS=512, BUCKET_START=6, BUCKETS=72, MAP_START=79, NEXT_HASH=124, CACHE_EXT=126,
       PARENT=125, ENTRY_TYPE=127, NAME_BYTE=432, NAME_MAX=30, LONG_NAME_BYTE=328, LONG_NAME_MAX=107,
       BITS_PER_MAP=4064, DIRECTORY_SCAN_LIMIT=131072 };

typedef struct Node {
    uint32_t block,parent,kind,next;
    unsigned included, cached;
    unsigned char original[BS],after[BS];
} Node;
typedef struct Review {
    const DollyVetHooks *outer;
    DollyBlockSource *current,*ref;
    const DollyVetLayout *c,*r;
    DollyUnformatFfsSelectivePlan *out;
    uint64_t base,last;
    uint32_t root,blocks;
    unsigned count,scanned;
    int stopped,native;
    Node nodes[DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES];
} Review;

static uint32_t word(const unsigned char *p,unsigned n) {
    p+=4u*n;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void put(unsigned char *p,unsigned n,uint32_t v) {
    p+=4u*n;
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static uint32_t sum(const unsigned char *p) {
    uint32_t n=0;
    for(unsigned i=0;i<BS/4u;++i)n+=word(p,i);
    return n;
}
static void checksum(unsigned char *p) {
    put(p,5u,0u);
    put(p,5u,0u-sum(p));
}
static int poll(void *context,DollyVetStage stage,uint64_t relative) {
    Review *q=context;
    if(relative>q->last)q->last=relative;
    if(!q->stopped && q->outer && q->outer->poll &&
       !q->outer->poll(q->outer->context,stage,q->base+q->last))q->stopped=1;
    return !q->stopped;
}
static void next_stage(Review *q) {
    q->base+=q->last;
    q->last=0;
}
static void line(void *context,DollyVetLevel level,uint32_t block,const char *s) {
    const Review *q=context;
    if(q->outer && q->outer->line)q->outer->line(q->outer->context,level,block,s);
}
static int read_sector(Review *q,int reference,uint32_t block,unsigned char p[BS]) {
    const DollyVetLayout *l=reference?q->r:q->c;
    DollyBlockSource *s=reference?q->ref:q->current;
    return block<q->blocks && poll(q,DOLLY_VET_HISTORY,q->last+BS) &&
           dolly_block_read(s,l->start+(uint64_t)block*BS,p,BS).status==DOLLY_BLOCK_OK;
}
static int active_block(const Review *q,uint32_t block) {
    return block>=q->c->reserved && block<q->blocks;
}
static Node *node_by_block(Review *q,uint32_t block) {
    for(unsigned i=0;i<q->count;++i)if(q->nodes[i].block==block)return &q->nodes[i];
    return NULL;
}
static unsigned folded(const Review *q,unsigned b) {
    return ((b>='a' && b<='z') ||
            ((dolly_unformat_selective_intl(q->c->dos_type) ||
              dolly_unformat_selective_cached(q->c->dos_type) ||
              dolly_unformat_selective_long_names(q->c->dos_type)) &&
             b>=224u && b<=254u && b!=247u))?
            b-32u:b;
}
/* Only file and drawer entries use the LNFS tail. The root's
 * classic name and other current-format labels are never rewritten. */
static const unsigned char *entry_name(const Review *q,const unsigned char *p) {
    return p+(dolly_unformat_selective_long_names(q->c->dos_type)?LONG_NAME_BYTE:NAME_BYTE);
}
static int valid_name(const Review *q,const unsigned char *p,unsigned *bucket) {
    const unsigned char *name=entry_name(q,p);
    const unsigned n=name[0],max=dolly_unformat_selective_long_names(q->c->dos_type)?
        LONG_NAME_MAX:NAME_MAX;
    if(!n || n>max || (n==1 && name[1]=='.') ||
       (n==2 && !memcmp(name+1u,"..",2u)))return 0;
    unsigned h=n;
    for(unsigned i=1;i<=n;++i) {
        const unsigned b=name[i];
        if(b<32u || b==127u || b==':' || b=='/' || b==92u)return 0;
        h=(h*13u+folded(q,b))&2047u;
    }
    *bucket=h%BUCKETS;
    return 1;
}
static int case_equivalent(const Review *q,const unsigned char *a,const unsigned char *b) {
    const unsigned char *left=entry_name(q,a),*right=entry_name(q,b);
    const unsigned n=left[0];
    if(n!=right[0])return 0;
    for(unsigned i=1;i<=n;++i)
        if(folded(q,left[i])!=folded(q,right[i]))return 0;
    return 1;
}
static int entry(Review *q,uint32_t block,unsigned char p[BS]) {
    return active_block(q,block) && block!=q->root &&
           read_sector(q,1,block,p) && !sum(p) && word(p,0)==2u &&
           word(p,1)==block && (word(p,ENTRY_TYPE)==2u || word(p,ENTRY_TYPE)==FILE_ENTRY);
}

/* Read exact selected metadata; collect only its existing ancestors.
 * Membership in the original root-derived hash chains is proved below. */
static int collect(Review *q,const DollyUnformatFfsSelectedHeader *s) {
    uint32_t block=s->block,kind=FILE_ENTRY;
    for(unsigned depth=0;depth<DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES;++depth) {
        Node *n=node_by_block(q,block);
        if(n)return kind==2u && n->kind==2u;
        if(q->count>=DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES)return 0;
        n=&q->nodes[q->count++];
        n->block=block;
        unsigned bucket;
        if(!entry(q,block,n->original) || word(n->original,ENTRY_TYPE)!=kind ||
           !valid_name(q,n->original,&bucket) ||
           (q->native && dolly_unformat_selective_long_names(q->c->dos_type) &&
            n->original[LONG_NAME_BYTE]>DOLLY_UNFORMAT_FFS_NATIVE_LONG_NAME_MAX) ||
           (kind==FILE_ENTRY && memcmp(s->exact_header,n->original,BS)))return 0;
        n->parent=word(n->original,PARENT);
        n->kind=kind;
        memcpy(n->after,n->original,BS);
        if(n->parent==q->root)return 1;
        if(!active_block(q,n->parent) || n->parent==block)return 0;
        block=n->parent;
        kind=2u;
    }
    return 0;
}
/* GUI names (including reconstructed directory aliases) must not be
 * silently mapped to a different historical tree. Compare the selected
 * display path to the exact root-anchored components just collected. */
static int exact_path(Review *q,uint32_t block,const char *path) {
    if(!path || !*path)return 0;
    size_t end=strlen(path);
    for(unsigned depth=0;depth<q->count;++depth) {
        const Node *n=node_by_block(q,block);
        if(!n)return 0;
        size_t start=end;
        while(start && path[start-1u]!='/')--start;
        const unsigned char *name=entry_name(q,n->original);
        if(end-start!=name[0] || memcmp(path+start,name+1u,end-start))return 0;
        if(n->parent==q->root)return start==0;
        if(!start)return 0;
        end=start-1u;block=n->parent;
    }
    return 0;
}
static int node_order(const void *av,const void *bv) {
    const Node *a=av,*b=bv;
    return a->block==b->block?0:a->block<b->block?-1:1;
}

static int rooted(Review *q,const Node *n) {
    for(unsigned depth=0;depth<q->count;++depth) {
        if(n->parent==q->root)return 1;
        n=node_by_block(q,n->parent);
        if(!n || n->kind!=2u)return 0;
    }
    return 0;
}

static int prune(Review *q,uint32_t parent,const unsigned char old[BS],unsigned char after[BS]) {
    unsigned char sector[BS];
    for(unsigned b=0;b<BUCKETS;++b) {
        uint32_t block=word(old,BUCKET_START+b);
        Node *last=NULL;
        put(after,BUCKET_START+b,0u);
        while(block) {
            unsigned actual;
            if(++q->scanned>DIRECTORY_SCAN_LIMIT || !entry(q,block,sector) ||
               word(sector,PARENT)!=parent || !valid_name(q,sector,&actual) || b!=actual)
                return 0;
            Node *n=node_by_block(q,block);
            if(n) {
                if(n->parent!=parent || n->included || memcmp(n->original,sector,BS))return 0;
                if(last)last->next=block;
                else put(after,BUCKET_START+b,block);
                n->included=1;
                last=n;
            }
            block=word(sector,NEXT_HASH);
        }
        if(last)last->next=0u;
    }
    return 1;
}
/* Quick Format erased the root's hash table. A retained drawer's
 * backpointer and its surviving child chain allow a new partial tree.
 * A nonempty root-level OFS file can use the checksummed data chain
 * as a second witness: the bitmap ownership walk independently checks
 * the complete owner/sequence/length/next chain before any plan leaves.
 * A chain of canonical empty entries can instead use surviving
 * unique links from a selected, independently audited OFS file in
 * its own root bucket.
 * FFS payloads cannot serve as that witness; a selected FFS drawer
 * with a surviving bucket head and reciprocal child link can.
 * This is not a claim that the old root listed the entry. Competing
 * historical names are refused rather than ranked by timestamp. */
static int root_ofs_data_file(const Review *q,const Node *n) {
    return n->parent==q->root && n->kind==FILE_ENTRY && !(q->c->dos_type&1u) &&
           word(n->original,81u)!=0u;
}

static int root_empty_witness(const Review *q,const Node *n) {
    if(root_ofs_data_file(q,n))return 1;
    if(!(q->c->dos_type&1u) || n->parent!=q->root || n->kind!=2u)return 0;
    for(unsigned i=0;i<q->count;++i) {
        const Node *child=q->nodes+i;
        unsigned bucket;
        if(child->parent==n->block && valid_name(q,child->original,&bucket) &&
           word(n->original,BUCKET_START+bucket)==child->block)return 1;
    }
    return 0;
}

static int root_empty_file(const Review *q,const Node *n) {
    return n->parent==q->root && n->kind==FILE_ENTRY && !word(n->original,81u);
}

static int root_empty_chain(Review *q,const Node *n,const unsigned char *witness) {
    if(!root_empty_file(q,n))return 0;
    const uint32_t next=word(n->original,NEXT_HASH);
    if(next) {
        const Node *to=node_by_block(q,next);
        /* Require the full surviving suffix, not an unexplained cut. */
        if(!to || !root_empty_file(q,to) || witness[to-q->nodes]!=(n-q->nodes)+1)
            return 0;
    }
    for(unsigned depth=0;depth<q->count;++depth) {
        const unsigned from=witness[n-q->nodes];
        if(!from)return 0;
        n=q->nodes+from-1u;
        if(!root_empty_file(q,n))return root_empty_witness(q,n);
    }
    return 0;
}

static int local_root(Review *q,const unsigned char *live,unsigned char *after) {
    unsigned char sector[BS],witness[DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES]={0};
    if(word(live,104u))return 0; /* Bitmap extension not qualified. */
    for(unsigned b=0;b<BUCKETS;++b)if(word(live,BUCKET_START+b))return 0;
    for(uint32_t block=q->c->reserved;block<q->blocks;++block) {
        if(block==q->root)continue;
        if(!read_sector(q,0,block,sector))return 0;
        if(word(sector,0)!=2u || word(sector,1)!=block ||
           (word(sector,ENTRY_TYPE)!=2u && word(sector,ENTRY_TYPE)!=FILE_ENTRY) ||
           sum(sector))continue;
        const uint32_t parent=word(sector,PARENT);
        for(unsigned i=0;i<q->count;++i) {
            const Node *n=q->nodes+i;
            if(n->parent==parent && n->block!=block &&
               case_equivalent(q,n->original,sector))return 0;
        }
        /* A surviving forward link from a different directory
         * contradicts the selected header's root backpointer. */
        const uint32_t next=word(sector,NEXT_HASH);
        if(next) {
            const Node *n=node_by_block(q,next);
            if(n && n->parent==q->root && n->kind==FILE_ENTRY) {
                if(parent!=q->root)return 0;
                if(!word(n->original,81u)) {
                    const Node *from=node_by_block(q,block);
                    unsigned a,b;
                    if(!from || (!root_empty_witness(q,from) && !root_empty_file(q,from)) ||
                       memcmp(from->original,sector,BS) ||
                       !valid_name(q,sector,&a) || !valid_name(q,n->original,&b) ||
                       a!=b || witness[n-q->nodes])return 0;
                    witness[n-q->nodes]=(unsigned char)((from-q->nodes)+1u);
                }
            }
        }
        if(word(sector,ENTRY_TYPE)==2u)
            for(unsigned h=0;h<BUCKETS;++h) {
                const uint32_t child=word(sector,BUCKET_START+h);
                const Node *n=child?node_by_block(q,child):NULL;
                if(n && n->parent==q->root && n->kind==FILE_ENTRY)return 0;
            }
    }
    for(unsigned i=q->count;i>0;--i) {
        Node *n=q->nodes+i-1u;
        if(n->parent!=q->root)continue;
        unsigned bucket;
        if((n->kind!=2u && !root_ofs_data_file(q,n) && !root_empty_chain(q,n,witness)) ||
           !valid_name(q,n->original,&bucket))return 0;
        n->next=word(after,BUCKET_START+bucket);
        put(after,BUCKET_START+bucket,n->block);
        n->included=1;
    }
    return 1;
}

static int append(DollyUnformatFfsSelectivePlan *out,uint64_t offset,
                  const unsigned char before[BS],const unsigned char after[BS]) {
    if(!memcmp(before,after,BS))return 1;
    if(out->count>=DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES)return 0;
    for(unsigned i=0;i<out->count;++i)if(out->patch[i].offset==offset)return 0;
    DollyVetRootChecksumPlan *p=out->patch+out->count++;
    p->offset=offset;
    memcpy(p->before,before,BS);
    memcpy(p->after,after,BS);
    return 1;
}
/* Encode the authoritative fields; reserved bytes and the alignment
 * byte are not evidence. Return the number of significant bytes. */
static unsigned cache_record(unsigned char *out,unsigned left,const Node *entry) {
    const unsigned char *h=entry->original,*name=h+NAME_BYTE,*comment=h+328u;
    const unsigned n=name[0],m=comment[0];
    const uint32_t days=word(h,105u),mins=word(h,106u),ticks=word(h,107u);
    const unsigned bytes=25u+n+m;
    if(!n || n>NAME_MAX || m>79u || days>UINT16_MAX ||
       mins>=1440u || ticks>=3000u || ((bytes+1u)&~1u)>left)return 0;
    put(out,0,entry->block);
    put(out,1,entry->kind==2u?0u:word(h,81));
    put(out,2,word(h,80));
    out[16]=(unsigned char)(days>>8);out[17]=(unsigned char)days;
    out[18]=(unsigned char)(mins>>8);out[19]=(unsigned char)mins;
    out[20]=(unsigned char)(ticks>>8);out[21]=(unsigned char)ticks;
    out[22]=(unsigned char)entry->kind;
    memcpy(out+23u,name,1u+n);
    memcpy(out+24u+n,comment,1u+m);
    return bytes;
}

/* Keep the verified cache chain and its record order; rebuild its
 * selected records from authoritative headers. No new cache blocks are
 * allocated and no cache record is used to discover a file. */
static int rebuild_cache(Review *q,uint32_t owner,uint32_t block,
                         const DollyUnformatFfsPlan *proof) {
    unsigned char old[BS],live[BS],after[BS];
    /* Each selected directory must have a proven original chain. */
    if(!active_block(q,block))return 0;
    while(block) {
        if(++q->scanned>DIRECTORY_SCAN_LIMIT || !active_block(q,block) ||
           !read_sector(q,1,block,old) || sum(old) ||
           word(old,0)!=33u || word(old,1)!=block || word(old,2)!=owner ||
           !read_sector(q,0,block,live))return 0;
        const uint64_t offset=q->c->start+(uint64_t)block*BS;
        const unsigned char *expected=old;
        for(unsigned i=0;i<proof->count;++i) {
            const DollyVetRootChecksumPlan *p=proof->patches+i;
            if(p->offset==offset) {
                if(memcmp(old,p->after,BS))return 0;
                expected=p->before;
                break;
            }
        }
        if(memcmp(live,expected,BS))return 0;
        memset(after,0,sizeof(after));
        memcpy(after,old,20u);
        unsigned src=24u,dst=24u,count=0;
        const uint32_t records=word(old,3);
        if(records>(BS-24u)/26u)return 0;
        for(uint32_t i=0;i<records;++i) {
            if(BS-src<25u)return 0;
            const unsigned char *r=old+src;
            const unsigned n=r[23];
            if(!n || n>NAME_MAX || 25u+n>BS-src)return 0;
            const unsigned span=(26u+n+r[24u+n])&~1u;
            if(span>BS-src)return 0;
            src+=span;
            const Node *entry=node_by_block(q,word(r,0));
            if(!entry)continue;
            if(entry->parent!=owner || !entry->included)return 0;
            const unsigned bytes=cache_record(after+dst,BS-dst,entry);
            if(!bytes || entry->original[NAME_BYTE]!=n)return 0;
            dst+=(bytes+1u)&~1u;++count;
        }
        put(after,3,count);checksum(after);
        if(!append(q->out,offset,live,after))return 0;
        block=word(old,4);
    }
    return 1;
}
/* DOS/4: the empty root cache belongs to the new filesystem. Reuse
 * that page, and retain only cache records independently corroborated
 * by surviving directory hash chains and headers. Never follow a
 * cache-only file pointer. */
static int local_cache(Review *q,uint32_t owner,uint32_t block) {
    unsigned char live[BS],after[BS];
    unsigned pages=0;
    if(!active_block(q,block))return 0;
    while(block) {
        if(++pages>DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES ||
           !active_block(q,block) || !read_sector(q,0,block,live) || sum(live) ||
           word(live,0)!=33u || word(live,1)!=block || word(live,2)!=owner)
            return 0;
        const uint32_t records=word(live,3),next=word(live,4);
        if(records>(BS-24u)/26u || (owner==q->root && (records || next)))return 0;
        memset(after,0,sizeof(after));
        memcpy(after,live,20u);
        unsigned src=24u,dst=24u,count=0;
        if(owner==q->root) {
            for(unsigned i=0;i<q->count;++i) {
                Node *n=q->nodes+i;
                if(n->parent!=owner)continue;
                const unsigned bytes=cache_record(after+dst,BS-dst,n);
                if(!bytes)return 0;
                dst+=(bytes+1u)&~1u;++count;n->cached=1;
            }
        }
        for(uint32_t i=0;i<records;++i) {
            const unsigned left=BS-src;
            if(left<25u)return 0;
            const unsigned char *r=live+src;
            const unsigned n=r[23];
            if(!n || n>NAME_MAX || 25u+n>left)return 0;
            const unsigned m=r[24u+n],bytes=25u+n+m,span=(bytes+1u)&~1u;
            if(m>79u || span>left)return 0;
            src+=span;
            Node *e=node_by_block(q,word(r,0));
            if(!e)continue;
            if(e->parent!=owner || !e->included || e->cached ||
               cache_record(after+dst,BS-dst,e)!=bytes ||
               memcmp(r,after+dst,12u) || memcmp(r+16u,after+dst+16u,bytes-16u))
                return 0;
            dst+=span;++count;e->cached=1;
        }
        put(after,3,count);checksum(after);
        if(!append(q->out,q->c->start+(uint64_t)block*BS,live,after))return 0;
        block=next;
    }
    for(unsigned i=0;i<q->count;++i)
        if(q->nodes[i].parent==owner && !q->nodes[i].cached)return 0;
    return 1;
}
static DollyBlockReadResult overlay(void *context,uint64_t offset,void *buffer,size_t size) {
    Review *q=context;
    unsigned char *dst=buffer;
    DollyBlockReadResult r=dolly_block_read(q->current,offset,dst,size);
    if(r.status!=DOLLY_BLOCK_OK)return r;
    for(unsigned i=0;i<q->out->count;++i) {
        const DollyVetRootChecksumPlan *p=&q->out->patch[i];
        if(p->offset+BS<=offset || offset+size<=p->offset)continue;
        const uint64_t first=p->offset>offset?p->offset:offset;
        const uint64_t last=p->offset+BS<offset+size?p->offset+BS:offset+size;
        /* Never mask a changed before-image under the overlay. */
        const size_t n=(size_t)(last-first),d=(size_t)(first-offset),b=(size_t)(first-p->offset);
        if(memcmp(dst+d,p->before+b,n))return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0u};
        memcpy(dst+d,p->after+b,n);
    }
    return r;
}
static void leave_open(void *context) {(void)context;}
static int checked(DollyVetReport r,uint32_t expected) {
    return r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues && r.dos_type==expected;
}
static int geometry(DollyBlockSource *s,const DollyVetLayout *l) {
    if(!s || !l || !dolly_unformat_selective_staged_type(l->dos_type) || l->block_bytes!=BS ||
       l->start%BS || l->length%BS || l->reserved<2u || l->length/BS<=l->reserved)
        return 0;
    const uint64_t size=dolly_block_size(s);
    return l->start<=size && l->length<=size-l->start &&
           l->length/BS<=UINT32_MAX &&
           l->length/BS-l->reserved<=DOLLY_VET_BITMAP_MAX_PAGES*BITS_PER_MAP;
}
/* FFS data sectors contain no owner, sequence or checksum. A
 * reference-free reconstruction may reconnect a canonical empty file,
 * but cannot promote raw sectors to historical file contents. */
static int local_file_evidence(uint32_t type,const unsigned char *header) {
    if(!word(header,81u))return dolly_ffs_empty_data_fields(header);
    return !(type&1u);
}
static DollyUnformatFfsResult selective_plan(
    DollyBlockSource *cur,const DollyVetLayout *c,DollyBlockSource *ref,const DollyVetLayout *r,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,
    unsigned selected_count,const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out,int native,int local) {
    if(!out)return DOLLY_UNFORMAT_FFS_REFUSED;
    out->count=out->files=out->directories=0;
    if(!geometry(cur,c) ||
       (!local && (!geometry(ref,r) || cur==ref ||
                   r->dos_type!=c->dos_type || r->length!=c->length || r->reserved!=c->reserved)) ||
       !selected || !selected_count || selected_count>DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES)
        return DOLLY_UNFORMAT_FFS_REFUSED;
    for(unsigned i=0;i<selected_count;++i)if(!selected[i].exact_header)return DOLLY_UNFORMAT_FFS_REFUSED;

    Review *q=calloc(1,sizeof(*q));
    DollyUnformatFfsPlan *proof=local?NULL:malloc(sizeof(*proof));
    DollyBlockSource *view=NULL;
    DollyVetBitmapPlan bitmap={0};
    unsigned char old_root[BS],live_root[BS],after_root[BS],before[BS];
    DollyUnformatFfsResult result=DOLLY_UNFORMAT_FFS_REFUSED;
    if(!q || (!local && !proof))goto done;
    q->outer=hooks;q->current=cur;q->ref=local?cur:ref;q->c=c;q->r=local?c:r;q->out=out;
    q->blocks=(uint32_t)(c->length/BS);q->native=native;
    const DollyVetHooks chain={q,poll,line};
    uint64_t root_off=0;
    if(!local) {
        result=dolly_unformat_ffs_plan(cur,c,ref,r,&chain,proof);
        if(result!=DOLLY_UNFORMAT_FFS_READY)goto done;
        result=DOLLY_UNFORMAT_FFS_REFUSED;
        if(!proof->count)goto done;
        root_off=proof->patches[proof->count-1u].offset;
    } else if(!dolly_vet_root_sector_offset(cur,c,&root_off))goto done;
    q->root=(uint32_t)((root_off-c->start)/BS);
    next_stage(q);
    if(!checked(dolly_vet_validate_ffs(cur,c,0u,&chain,NULL,NULL,NULL),c->dos_type) ||
       !read_sector(q,0,q->root,live_root))goto done;
    if(!local) {
        const DollyVetRootChecksumPlan *root=proof->patches+proof->count-1u;
        next_stage(q);
        if(!checked(dolly_vet_validate_ffs(ref,r,0u,&chain,NULL,NULL,NULL),r->dos_type) ||
           memcmp(live_root,root->before,BS) || !read_sector(q,1,q->root,old_root) ||
           memcmp(old_root,root->after,BS))goto done;
    }
    for(unsigned i=0;i<selected_count;++i)
        if(!collect(q,&selected[i]) ||
           (local && !local_file_evidence(c->dos_type,selected[i].exact_header)) ||
           (paths && !exact_path(q,selected[i].block,paths[i])))goto done;
    qsort(q->nodes,q->count,sizeof(q->nodes[0]),node_order);
    for(unsigned i=0;i<q->count;++i) {
        if(!rooted(q,&q->nodes[i]))goto done;
        for(unsigned j=0;j<i;++j)
            if(q->nodes[i].parent==q->nodes[j].parent &&
               case_equivalent(q,q->nodes[i].original,q->nodes[j].original))goto done;
    }

    /* Keep the current quick-format label, timestamps and non-tree data. */
    memcpy(after_root,live_root,BS);
    if(!(local?local_root(q,live_root,after_root):prune(q,q->root,old_root,after_root)))goto done;
    for(unsigned i=0;i<q->count;++i) {
        Node *n=&q->nodes[i];
        if(n->kind==2u && !prune(q,n->block,n->original,n->after))goto done;
    }
    for(unsigned i=0;i<q->count;++i) {
        Node *n=&q->nodes[i];
        if(!n->included || !read_sector(q,0,n->block,before) || memcmp(before,n->original,BS))
            goto done;
        put(n->after,NEXT_HASH,n->next);checksum(n->after);
        if(!append(out,c->start+(uint64_t)n->block*BS,before,n->after))goto done;
    }
    if(dolly_unformat_selective_cached(c->dos_type)) {
        const uint32_t cache=word(live_root,CACHE_EXT);
        if(local?!local_cache(q,q->root,cache):
                 (cache!=word(old_root,CACHE_EXT) || !rebuild_cache(q,q->root,cache,proof)))goto done;
        for(unsigned i=0;i<q->count;++i) {
            const Node *n=q->nodes+i;
            if(n->kind==2u) {
                const uint32_t child_cache=word(n->original,CACHE_EXT);
                if(local?!local_cache(q,n->block,child_cache):
                         !rebuild_cache(q,n->block,child_cache,proof))goto done;
            }
        }
    }
    checksum(after_root);
    /* Temporarily put the proposed root before bitmap pages so the
     * ordinary ownership planner sees the reconstructed tree. */
    const unsigned root_at=out->count;
    if(!append(out,root_off,live_root,after_root) || out->count!=root_at+1u ||
       dolly_block_open_backend(dolly_block_size(cur),overlay,leave_open,q,&view)!=DOLLY_BLOCK_OK)
        goto done;
    next_stage(q);
    /* The existing ownership walk claims unchanged external LNFS
     * comments for the selected paths. It refuses collisions and
     * invalid comments; there is no new comment sector write. */
    const DollyVetHooks quiet={q,poll,NULL};
    if(!dolly_vet_bitmap_plan(view,c,&quiet,&bitmap) || !bitmap.count ||
       bitmap.newly_free || bitmap.invalid_bitmap)
        goto done;
    const unsigned maps=(q->blocks-c->reserved-1u)/BITS_PER_MAP+1u;
    for(unsigned i=0;i<bitmap.count;++i) {
        const DollyVetRootChecksumPlan *p=bitmap.patches+i;
        if(p->offset==root_off) {
            /* Only DOS/6's NumBlocksUsed update may accompany the
             * bitmap. Fold it into the final root, not a second write. */
            if(c->dos_type!=UINT32_C(0x444f5306) || i+1u!=bitmap.count ||
               memcmp(p->before,after_root,BS))goto done;
            put(after_root,117u,word(p->after,117u));checksum(after_root);
            if(memcmp(p->after,after_root,BS))goto done;
            continue;
        }
        unsigned m=0;
        while(m<maps && p->offset!=c->start+(uint64_t)word(live_root,MAP_START+m)*BS)++m;
        if(m==maps || !append(out,p->offset,p->before,p->after))goto done;
    }
    memmove(out->patch+root_at,out->patch+root_at+1u,
            (out->count-root_at-1u)*sizeof(out->patch[0]));
    --out->count;
    if(!append(out,root_off,live_root,after_root))goto done;
    next_stage(q);
    if(!checked(dolly_vet_validate_ffs(view,c,0u,&chain,NULL,NULL,NULL),c->dos_type))goto done;
    for(unsigned i=0;i<out->count;++i) {
        const DollyVetRootChecksumPlan *p=out->patch+i;
        if(!read_sector(q,0,(uint32_t)((p->offset-c->start)/BS),before) ||
           memcmp(p->before,before,BS))goto done;
    }
    out->files=selected_count;
    out->directories=q->count-selected_count;
    result=DOLLY_UNFORMAT_FFS_READY;
done:
    dolly_block_close(view);
    dolly_vet_bitmap_plan_free(&bitmap);
    free(proof);
    if(q && q->stopped)result=DOLLY_UNFORMAT_FFS_STOPPED;
    free(q);
    if(result!=DOLLY_UNFORMAT_FFS_READY)out->count=out->files=out->directories=0;
    return result;
}
DollyUnformatFfsResult dolly_unformat_ffs_selective_plan(
    DollyBlockSource *cur,const DollyVetLayout *c,DollyBlockSource *ref,const DollyVetLayout *r,
    const DollyUnformatFfsSelectedHeader *selected,unsigned count,const DollyVetHooks *hooks,
    DollyUnformatFfsSelectivePlan *out) {
    return selective_plan(cur,c,ref,r,selected,NULL,count,hooks,out,0,0);
}
DollyUnformatFfsResult dolly_unformat_ffs_selective_plan_native(
    DollyBlockSource *cur,const DollyVetLayout *c,DollyBlockSource *ref,const DollyVetLayout *r,
    const DollyUnformatFfsSelectedHeader *selected,unsigned count,const DollyVetHooks *hooks,
    DollyUnformatFfsSelectivePlan *out) {
    return selective_plan(cur,c,ref,r,selected,NULL,count,hooks,out,1,0);
}
DollyUnformatFfsResult dolly_unformat_ffs_selective_review(
    DollyBlockSource *cur,const DollyVetLayout *c,DollyBlockSource *ref,const DollyVetLayout *r,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned count,
    const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out) {
    if(!paths) {
        if(out)out->count=out->files=out->directories=0;
        return DOLLY_UNFORMAT_FFS_REFUSED;
    }
    return selective_plan(cur,c,ref,r,selected,paths,count,hooks,out,0,0);
}
DollyUnformatFfsResult dolly_unformat_ofs_local_review(DollyBlockSource *s,
    const DollyVetLayout *layout,const DollyUnformatFfsSelectedHeader *selected,
    const char *const *paths,unsigned count,const DollyVetHooks *hooks,
    DollyUnformatFfsSelectivePlan *out) {
    if(!paths) {
        if(out)out->count=out->files=out->directories=0;
        return DOLLY_UNFORMAT_FFS_REFUSED;
    }
    return selective_plan(s,layout,NULL,NULL,selected,paths,count,hooks,out,1,1);
}

DollyUnformatFfsResult dolly_unformat_ofs_local_rederive(DollyBlockSource *s,
    const DollyVetLayout *layout,const DollyUnformatFfsSelectedHeader *selected,
    unsigned count,const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out) {
    return selective_plan(s,layout,NULL,NULL,selected,NULL,count,hooks,out,1,1);
}

int dolly_unformat_ffs_selective_same(const DollyUnformatFfsSelectivePlan *a,
                                    const DollyUnformatFfsSelectivePlan *b) {
    if(!a || !b || !a->count || a->count>DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES ||
       a->count!=b->count || a->files!=b->files || a->directories!=b->directories)return 0;
    for(unsigned i=0;i<a->count;++i) {
        const DollyVetRootChecksumPlan *p=a->patch+i,*q=b->patch+i;
        if(p->offset!=q->offset || memcmp(p->before,q->before,BS) || memcmp(p->after,q->after,BS))
            return 0;
    }
    return 1;
}
