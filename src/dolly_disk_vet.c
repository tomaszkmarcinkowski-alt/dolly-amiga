#include "dolly_disk_vet.h"
#include "dolly_allocation_probe.h"
#include "dolly_rdb.h"
#include "dolly_checksum.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DOS0 UINT32_C(0x444f5300)
#define ROOT_PAGES 25u
#define CACHE_REPAIR_MAX_BLOCKS 8u
#define BLOCK_LIMIT UINT32_C(2097152) /* 256 KiB upper bound for claims. */
#define QUEUE_LIMIT 4096u
#define RDB_SCAN_LIMIT 16u

typedef struct SfsExportPlan SfsExportPlan;

typedef struct VetEntry { uint32_t block, parent; } VetEntry;
typedef struct Vet {
    DollyBlockSource *source;
    const DollyVetHooks *hooks;
    DollyVetReport report;
    DollyVetLayout layout;
    DollyVetStage stage;
    DollyBlockStatus last_read_status;
    uint32_t words, pages_count, cached_page, root;
    unsigned char *buf, *bitmap, *claimed, *dircache,*current_metadata;
    uint32_t *pages;
    VetEntry *queue;
    unsigned pending, capacity;
    int incomplete, stopped,history_mode,bitmap_plan_mode;
    unsigned char *bitmap_root_snapshot;
    DollyVetRootChecksumPlan *comment_patch;
    DollyVetCommentDetach *comment_detach;
    uint32_t *bad_cache_owner;
    DollyVetCachePlan *cache_rebuild;
    SfsExportPlan *sfs_export;
    unsigned sfs_export_count;
    DollyVetSfsCatalog *sfs_catalog;
    unsigned partition_number;
    uint32_t sfs_snapshot;
    int sfs_verify_only;
    DollyVetSfsBitmapCopyPlan *sfs_bitmap_copy;
} Vet;

static uint32_t word(const unsigned char *p, uint32_t i) {
    p += 4u*i;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static int valid_checksum(const unsigned char *p,uint32_t words) {
    uint32_t sum=0;
    for(uint32_t i=0;i<words;++i)sum+=word(p,i);
    return sum==0;
}

static int ofsffs(uint32_t dos) { return dos>=DOS0 && dos<=DOS0+7u; }

/* The newer FFS variants use the ordinary bitmap representation, but carry
 * additional metadata. Audit follows that metadata; don't reclaim any
 * allocation whose ownership it cannot establish. DOS/2, /4 and /6 are
 * their separate OFS counterparts and are not enabled for repair here. */
static int bitmap_repair_type(uint32_t dos) {
    return dos==DOS0 || (ofsffs(dos) && (dos&1u));
}


static void emit(Vet *v,DollyVetLevel level,uint32_t block,const char *s) {
    if(level==DOLLY_VET_ISSUE && v->report.issues<UINT32_MAX)++v->report.issues;
    if(level==DOLLY_VET_LIMIT)v->incomplete=1;
    if(v->hooks && v->hooks->line)v->hooks->line(v->hooks->context,level,block,s);
}

static int poll(Vet *v) {
    if(!v->stopped && v->hooks && v->hooks->poll &&
       !v->hooks->poll(v->hooks->context,v->stage,v->report.bytes_read))v->stopped=1;
    return !v->stopped;
}

static DollyBlockReadResult counted_read(void *ctx,uint64_t offset,void *buf,size_t n) {
    Vet *v=ctx;
    DollyBlockReadResult r={DOLLY_BLOCK_EIO,0};
    if(!poll(v))return r;
    r=dolly_block_read(v->source,offset,buf,n);
    v->last_read_status=r.status;
    v->report.bytes_read+=r.bytes_read;
    return r;
}

static void leave_open(void *ctx) { (void)ctx; }

static int read_at(Vet *v,uint64_t offset,void *buf,size_t n,uint32_t block) {
    DollyBlockReadResult r=counted_read(v,offset,buf,n);
    if(v->stopped)return 0;
    if(r.status==DOLLY_BLOCK_OK && r.bytes_read==n)return 1;
    const char *why=r.status==DOLLY_BLOCK_ESHORT?"Short block read; the image may be truncated.":
        r.status==DOLLY_BLOCK_EUNSUPPORTED?"The source does not support this read.":
        r.status==DOLLY_BLOCK_ENOMEM?"Not enough memory to read this block.":
        "I/O error while reading this block.";
    emit(v,DOLLY_VET_LIMIT,block,why);
    return 0;
}

static int read_block(Vet *v,uint32_t block,void *buf) {
    return read_at(v,v->layout.start+(uint64_t)block*v->layout.block_bytes,
                   buf,v->layout.block_bytes,block);
}

static int block_valid(const Vet *v,uint32_t b) {
    return b>=v->layout.reserved && b<v->report.blocks;
}

static int mark(Vet *v,uint32_t block,uint32_t owner) {
    if(!block_valid(v,block)) {
        emit(v,DOLLY_VET_ISSUE,owner,"Block reference outside the volume.");
        return 0;
    }
    const unsigned char bit=(unsigned char)(1u<<(block&7u));
    if(v->claimed[block/8u]&bit) {
        emit(v,DOLLY_VET_ISSUE,block,"Repeated block reference: a cycle or conflicting ownership.");
        return 0;
    }
    v->claimed[block/8u]|=bit;
    return 1;
}

static void record_metadata(Vet *v,uint32_t block) {
    if(v->current_metadata)
        v->current_metadata[block/8u]|=(unsigned char)(1u<<(block&7u));
}

static int mark_metadata(Vet *v,uint32_t block,uint32_t owner) {
    if(!mark(v,block,owner))return 0;
    record_metadata(v,block);
    return 1;
}

static int load_page(Vet *v,uint32_t i) {
    if(v->cached_page==i)return 1;
    if(!read_block(v,v->pages[i],v->bitmap))return 0;
    if(!valid_checksum(v->bitmap,v->words)) {
        emit(v,DOLLY_VET_ISSUE,v->pages[i],"Invalid allocation bitmap checksum.");
        return 0;
    }
    v->cached_page=i;
    return 1;
}

static int expect_used(Vet *v,uint32_t b) {
    if(v->bitmap_plan_mode)return 1; /* ownership is independent of damaged bits */
    const uint32_t coverage=(v->words-1u)*32u;
    const uint32_t bit=b-v->layout.reserved;
    if(!load_page(v,bit/coverage))return 0;
    const uint32_t i=bit%coverage;
    if(word(v->bitmap,1u+i/32u)&(UINT32_C(1)<<(i&31u)))
        emit(v,DOLLY_VET_ISSUE,b,"Referenced block is marked free in the bitmap.");
    return 1;
}

static int push(Vet *v,uint32_t b,uint32_t parent) {
    if(!b)return 1;
    if(!mark(v,b,parent))return 0;
    if(v->pending==v->capacity) {
        const unsigned cap=v->capacity?2u*v->capacity:32u;
        if(cap>QUEUE_LIMIT) {
            emit(v,DOLLY_VET_LIMIT,parent,"Directory queue limit: 4096 pending entries.");
            return 0;
        }
        VetEntry *q=realloc(v->queue,cap*sizeof(*q));
        if(!q) {
            emit(v,DOLLY_VET_LIMIT,parent,"Not enough memory to grow the directory queue.");
            return 0;
        }
        v->queue=q;v->capacity=cap;
    }
    v->queue[v->pending++]=(VetEntry){b,parent};
    return 1;
}

static int read_entry(Vet *v,uint32_t block,uint32_t parent) {
    if(!read_block(v,block,v->buf))return 0;
    if(word(v->buf,0)==2u && word(v->buf,1u)==block &&
       word(v->buf,v->words-3u)==parent && valid_checksum(v->buf,v->words)) {
        record_metadata(v,block);
        return 1;
    }
    emit(v,DOLLY_VET_ISSUE,block,"Invalid directory entry header, checksum, or parent link.");
    return 0;
}

static int entry_order(const void *a,const void *b) {
    const uint32_t x=((const VetEntry *)a)->block,y=((const VetEntry *)b)->block;
    return x<y?-1:x>y?1:0;
}

static VetEntry *find_entry(Vet *v,unsigned lo,uint32_t block) {
    unsigned hi=v->pending;
    while(lo<hi) {
        const unsigned mid=lo+(hi-lo)/2u;
        if(v->queue[mid].block==block)return &v->queue[mid];
        if(v->queue[mid].block<block)lo=mid+1u;
        else hi=mid;
    }
    return NULL;
}

static int check_cache_record(Vet *v,const unsigned char *r,uint32_t name_len,
                              uint32_t dir,uint32_t cache,unsigned first) {
    const uint32_t block=word(r,0);
    VetEntry *entry=find_entry(v,first,block);
    if(!entry || !entry->parent) {
        emit(v,DOLLY_VET_ISSUE,cache,"Directory cache entry is duplicated or not in this directory.");
        return 0;
    }
    /* The authoritative hash chain has already bounded the block number.
     * Never follow a cache-only pointer. Compare only ordinary files and
     * directories; the main walk flags special entries as unsupported. */
    if(!read_entry(v,block,dir))return 0;
    const uint32_t kind=word(v->buf,v->words-1u);
    const unsigned char *name=v->buf+4u*(v->words-20u);
    if((kind==2u || kind==UINT32_MAX-2u) &&
       (r[22]!=(unsigned char)kind || name[0]!=name_len ||
        memcmp(name+1u,r+24u,name_len)!=0 ||
        word(r,1)!=(kind==2u?0u:word(v->buf,v->words-47u)))) {
        emit(v,DOLLY_VET_ISSUE,cache,"Directory cache type, name, or size disagrees with the entry.");
        return 0;
    }
    /* Block zero cannot be a directory. Mark the match without a second
     * volume-sized bitmap or changing the traversal queue's memory bound. */
    entry->parent=0;
    return 1;
}

static int check_cache(Vet *v,uint32_t dir,uint32_t b,unsigned first) {
    const uint32_t bytes=v->layout.block_bytes;
    unsigned char *cache=v->dircache;
    while(b) {
        if(!mark_metadata(v,b,dir) || !expect_used(v,b) || !read_block(v,b,cache))return 0;
        const uint32_t n=word(cache,3), next=word(cache,4);
        if(word(cache,0)!=33u || word(cache,1)!=b || word(cache,2)!=dir ||
           !valid_checksum(cache,v->words) || n>(bytes-24u)/26u) {
            emit(v,DOLLY_VET_ISSUE,b,"Invalid directory cache header, checksum, or record count.");
            return 0;
        }
        uint32_t off=24u;
        for(uint32_t i=0;i<n;++i) {
            const unsigned char *r=cache+off;
            const uint32_t left=bytes-off;
            if(!poll(v))return 0;
            if(left<25u)goto invalid_record;
            const uint32_t name_len=r[23];
            if(!name_len || name_len>30u || 25u+name_len>left)goto invalid_record;
            const uint32_t len=(25u+name_len+r[24u+name_len]+1u)&~1u;
            if(len>left)goto invalid_record;
            if(!check_cache_record(v,r,name_len,dir,b,first))return 0;
            off+=len;
            continue;
invalid_record:
            emit(v,DOLLY_VET_ISSUE,b,"Directory cache record exceeds its block or has an invalid name length.");
            return 0;
        }
        b=next;
    }
    for(unsigned i=first;i<v->pending;++i) {
        if(v->queue[i].parent) {
            emit(v,DOLLY_VET_ISSUE,dir,"Directory cache is missing a hash-chain entry.");
            return 0;
        }
        v->queue[i].parent=dir;
    }
    return 1;
}

static void set_word(unsigned char *,uint32_t,uint32_t);
static void set_sector_checksum(unsigned char *,unsigned);

static unsigned cache_upper(unsigned c) {
    return ((c>='a' && c<='z') || (c>=224u && c<=254u && c!=247u))?c-32u:c;
}

static int cache_hash_matches(const unsigned char *name,uint32_t bucket) {
    const unsigned n=name[0];
    if(!n || n>30u)return 0;
    unsigned h=n;
    for(unsigned i=1;i<=n;++i) {
        const unsigned c=name[i];
        if(!c || c==':' || c=='/')return 0;
        h=(h*13u+cache_upper(c))&0x7ffu;
    }
    return h%72u==bucket;
}

static int cache_name_repeated(const DollyVetCachePlan *p,unsigned pages,
                               const unsigned char *name) {
    for(unsigned i=0;i<pages;++i) {
        const unsigned char *b=p->patches[i].after;
        unsigned off=24u;
        for(uint32_t r=0;r<word(b,3u);++r) {
            const unsigned len=b[off+23u];
            if(len==name[0]) {
                unsigned k=0;
                while(k<len && cache_upper(b[off+24u+k])==cache_upper(name[1u+k]))++k;
                if(k==len)return 1;
            }
            off+=(26u+len+b[off+24u+len])&~1u;
        }
    }
    return 0;
}

static int regenerate_cache(Vet *v,uint32_t dir,uint32_t b,unsigned first) {
    DollyVetCachePlan *plan=v->cache_rebuild;
    unsigned blocks=0,page=0,offset=24u;
    if(!b)return 0; /* Never allocate a replacement or guess ownership. */
    while(b) {
        if(blocks==CACHE_REPAIR_MAX_BLOCKS || !mark_metadata(v,b,dir) ||
           !expect_used(v,b) || !read_block(v,b,v->dircache) ||
           word(v->dircache,0)!=33u || word(v->dircache,1)!=b ||
           word(v->dircache,2)!=dir)return 0;
        DollyVetRootChecksumPlan *p=&plan->patches[blocks++];
        p->offset=v->layout.start+(uint64_t)b*512u;
        memcpy(p->before,v->dircache,512u);
        memcpy(p->after,p->before,20u); /* retain type, key, owner and next */
        set_word(p->after,3u,0);
        b=word(p->before,4u);
    }
    for(unsigned i=first;i<v->pending;++i) {
        const uint32_t entry=v->queue[i].block;
        if(!read_entry(v,entry,dir))return 0;
        const unsigned char *e=v->buf,*name=e+432u,*comment=e+328u;
        const uint32_t kind=word(e,127u);
        const uint32_t days=word(e,105u),mins=word(e,106u),ticks=word(e,107u);
        if((kind!=2u && kind!=UINT32_MAX-2u) || !name[0] || name[0]>30u ||
           comment[0]>79u || days>UINT16_MAX || mins>=1440u || ticks>=3000u ||
           cache_name_repeated(plan,page+1u,name))return 0;
        const unsigned span=(26u+name[0]+comment[0])&~1u;
        if(offset+span>512u) {
            if(++page>=blocks)return 0; /* Never grow the chain. */
            offset=24u;
        }
        unsigned char *cache=plan->patches[page].after;
        unsigned char *r=cache+offset;
        set_word(r,0u,entry);
        set_word(r,1u,kind==2u?0u:word(e,81u));
        set_word(r,2u,word(e,80u)); /* protection */
        r[16]=(unsigned char)(days>>8);r[17]=(unsigned char)days;
        r[18]=(unsigned char)(mins>>8);r[19]=(unsigned char)mins;
        r[20]=(unsigned char)(ticks>>8);r[21]=(unsigned char)ticks;
        r[22]=(unsigned char)kind;
        memcpy(r+23u,name,1u+name[0]);
        memcpy(r+24u+name[0],comment,1u+comment[0]);
        set_word(cache,3u,word(cache,3u)+1u);
        offset+=span;
    }
    for(unsigned i=0;i<blocks;++i) {
        DollyVetRootChecksumPlan *p=&plan->patches[i];
        set_sector_checksum(p->after,5u);
        if(memcmp(p->before,p->after,512u))plan->patches[plan->count++]=*p;
    }
    return 1;
}

static int cached_directory(Vet *v,uint32_t dir) {
    const uint32_t cache=word(v->buf,v->words-2u);
    const unsigned first=v->pending;
    memcpy(v->dircache,v->buf,v->layout.block_bytes);
    for(uint32_t i=6u;i<v->words-50u;++i) {
        uint32_t entry=word(v->dircache,i);
        while(entry) {
            if(!push(v,entry,dir) || !read_entry(v,entry,dir))return 0;
            if(v->cache_rebuild && dir==v->cache_rebuild->directory &&
               !cache_hash_matches(v->buf+432u,i-6u)) {
                emit(v,DOLLY_VET_ISSUE,entry,"Directory entry does not match its international hash bucket.");
                return 0;
            }
            entry=word(v->buf,v->words-4u);
        }
    }
    if(v->pending-first>1u)
        qsort(v->queue+first,v->pending-first,sizeof(*v->queue),entry_order);
    if(v->cache_rebuild && dir==v->cache_rebuild->directory) {
        if(regenerate_cache(v,dir,cache,first))return 1;
        emit(v,DOLLY_VET_LIMIT,dir,"Directory cache could not be rebuilt safely in its existing blocks.");
        return 0;
    }
    if(check_cache(v,dir,cache,first))return 1;
    if(v->bad_cache_owner)*v->bad_cache_owner=dir;
    return 0;
}

static int directory(Vet *v,uint32_t dir) {
    if(v->dircache)return cached_directory(v,dir);
    for(uint32_t i=6u;i<v->words-50u;++i)
        if(!push(v,word(v->buf,i),dir))return 0;
    return 1;
}

/* LNFS packs two BSTRs into the 112 bytes before the optional comment
 * pointer. The root keeps the classic layout and never enters this check. */
static int long_entry(Vet *v,uint32_t header) {
    enum { NAC_BYTES=112, NAME_MAX_BYTES=107, COMMENT_MAX_BYTES=79, T_COMMENT=64 };
    const unsigned char *nac=v->buf+4u*(v->words-46u);
    const uint32_t name_len=nac[0];
    const uint32_t comment=word(v->buf,v->words-18u);
    if(!name_len || name_len>NAME_MAX_BYTES) {
        emit(v,DOLLY_VET_ISSUE,header,"Invalid long-name length in directory entry.");
        return 0;
    }
    const uint32_t inline_len=nac[1u+name_len];
    if(inline_len>COMMENT_MAX_BYTES || 2u+name_len+inline_len>NAC_BYTES ||
       (inline_len && comment)) {
        emit(v,DOLLY_VET_ISSUE,header,"Invalid inline comment length or conflicting comment locations.");
        return 0;
    }
    if(!comment)return 1;
    if(!mark_metadata(v,comment,header) || !expect_used(v,comment))return 0;
    /* Reuse the bitmap buffer to keep memory bounded and preserve the
     * current file/directory header. The next bitmap lookup must reload. */
    v->cached_page=UINT32_MAX;
    if(!read_block(v,comment,v->bitmap))return 0;
    if(word(v->bitmap,0)!=T_COMMENT || word(v->bitmap,1)!=comment ||
       word(v->bitmap,2)!=header || !valid_checksum(v->bitmap,v->words) ||
       v->bitmap[24]>COMMENT_MAX_BYTES) {
        /* Only the explicitly requested copy planner may bypass one
         * bad external block. It has already claimed the old block,
         * so another live claim still aborts the full integrity walk.
         * Never suppress unreadable I/O, invalid pointers or bad headers. */
        if(v->comment_patch && !v->comment_detach->block) {
            v->comment_patch->offset=v->layout.start+(uint64_t)header*512u;
            memcpy(v->comment_patch->before,v->buf,512u);
            v->comment_detach->block=comment;
            for(unsigned i=0;i<name_len;++i) {
                unsigned char c=nac[i+1u];
                v->comment_detach->name[i]=(c>=32u && c<127u)?(char)c:'?';
            }
            return 1;
        }
        emit(v,DOLLY_VET_ISSUE,comment,"Invalid long-name comment block, length, owner, or checksum.");
        return 0;
    }
    return 1;
}

static int file_blocks(Vet *v,uint32_t header) {
    const uint32_t entries=v->words-56u;
    const uint32_t payload=v->layout.block_bytes-((v->report.dos_type&1u)?0u:24u);
    const uint32_t size=word(v->buf,v->words-47u);
    const uint32_t count=size/payload+(size%payload!=0u);
    uint32_t current=header,seen=0;
    const int verify_ofs=v->bitmap_plan_mode && !(v->report.dos_type&1u);
    uint32_t chain=verify_ofs?word(v->buf,4u):0u;
    for(;;) {
        const uint32_t n=word(v->buf,2u);
        const uint32_t next=word(v->buf,v->words-2u);
        if(n>entries || n>count-seen || (next && (n!=entries || n==count-seen))) {
            emit(v,DOLLY_VET_ISSUE,current,"File pointer count does not match the file size.");
            return 0;
        }
        for(uint32_t i=0;i<n;++i) {
            if(!poll(v))return 0;
            uint32_t b=word(v->buf,v->words-51u-i);
            if(!mark(v,b,current) || !expect_used(v,b))return 0;
            if(verify_ofs) {
                if(!read_block(v,b,v->bitmap))return 0;
                const uint32_t remain=size-(seen+i)*payload;
                if(chain!=b || word(v->bitmap,0)!=8u || word(v->bitmap,1)!=header ||
                   word(v->bitmap,2)!=seen+i+1u || word(v->bitmap,3)!=(remain>payload?payload:remain) ||
                   !valid_checksum(v->bitmap,v->words)) {
                    emit(v,DOLLY_VET_ISSUE,b,"Invalid OFS data block or chain.");
                    return 0;
                }
                chain=word(v->bitmap,4u);
            }
        }
        seen+=n;
        if(!next) {
            if(seen==count && !chain)return 1;
            emit(v,DOLLY_VET_ISSUE,current,"File is missing data block references.");
            return 0;
        }
        if(!mark_metadata(v,next,current) || !expect_used(v,next) || !read_block(v,next,v->buf))return 0;
        current=next;
        if(word(v->buf,0)!=16u || word(v->buf,v->words-1u)!=UINT32_MAX-2u ||
           word(v->buf,1u)!=current || word(v->buf,v->words-3u)!=header ||
           !valid_checksum(v->buf,v->words)) {
            emit(v,DOLLY_VET_ISSUE,current,"Invalid file extension header, checksum, or parent link.");
            return 0;
        }
    }
}

static void audit(Vet *v) {
    const uint64_t cap=dolly_block_size(v->source);
    const DollyVetLayout *l=&v->layout;
    unsigned char boot[4];
    uint32_t root, ext, n=0, coverage;
    if(l->block_bytes<512u || l->block_bytes>4096u ||
       (l->block_bytes&(l->block_bytes-1u)) || l->start%512u ||
       l->length%l->block_bytes || l->reserved<2u ||
       l->length/l->block_bytes<=l->reserved) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Unsupported volume geometry.");
        return;
    }
    if(l->start>cap || l->length>cap-l->start) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Volume extends beyond the source; check the image length.");
        return;
    }
    if(l->length/l->block_bytes>BLOCK_LIMIT) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Volume exceeds the 2097152-block audit limit.");
        return;
    }
    v->report.blocks=(uint32_t)(l->length/l->block_bytes);
    v->words=l->block_bytes/4u;
    v->stage=DOLLY_VET_ROOT;
    if(!read_at(v,l->start,boot,sizeof(boot),0))return;
    v->report.dos_type=word(boot,0);
    if(!ofsffs(v->report.dos_type) || (l->dos_type && l->dos_type!=v->report.dos_type)) {
        emit(v,DOLLY_VET_LIMIT,0,"The boot signature is not the expected OFS/FFS type.");
        return;
    }
    emit(v,DOLLY_VET_INFO,0,"OFS/FFS signature recognized.");
    coverage=(v->words-1u)*32u;
    v->pages_count=(v->report.blocks-l->reserved-1u)/coverage+1u;
    if(v->bitmap_plan_mode && (!bitmap_repair_type(v->report.dos_type) ||
       v->pages_count>ROOT_PAGES || l->block_bytes!=512u)) {
        emit(v,DOLLY_VET_LIMIT,0,"Bitmap repair requires DOS/0, /1, /3, /5 or /7, 512-byte blocks, and inline bitmap pages.");
        return;
    }
    v->cached_page=UINT32_MAX;
    v->buf=malloc(l->block_bytes);
    v->bitmap=malloc(l->block_bytes);
    v->pages=calloc(v->pages_count,sizeof(*v->pages));
    v->claimed=calloc((v->report.blocks+7u)/8u,1u);
    if(v->history_mode && l->block_bytes==512u)
        v->current_metadata=calloc((v->report.blocks+7u)/8u,1u);
    if(!v->buf || !v->bitmap || !v->pages || !v->claimed ||
       (v->history_mode && l->block_bytes==512u && !v->current_metadata)) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Insufficient memory for the read-only audit.");
        return;
    }
    if(!read_block(v,0,v->buf))return;
    root=word(v->buf,2u);
    if(!root)root=(v->report.blocks+l->reserved-1u)/2u;
    if(!mark_metadata(v,root,0) || !read_block(v,root,v->buf))return;
    if(word(v->buf,0)!=2u || word(v->buf,v->words-1u)!=1u ||
       word(v->buf,3u)!=v->words-56u || !valid_checksum(v->buf,v->words)) {
        emit(v,DOLLY_VET_ISSUE,root,"Invalid root block type, hash size, or checksum.");
        return;
    }
    v->root=root;
    if(v->bitmap_root_snapshot)memcpy(v->bitmap_root_snapshot,v->buf,512u);
    emit(v,DOLLY_VET_INFO,root,"Root header and checksum verified.");
    v->stage=DOLLY_VET_BITMAP;
    const uint32_t bitmap_flag=word(v->buf,v->words-50u);
    if(bitmap_flag!=UINT32_MAX && !(v->bitmap_plan_mode && bitmap_flag==0u)) {
        emit(v,DOLLY_VET_ISSUE,root,"The root marks the allocation bitmap as invalid.");
        return;
    }
    for(uint32_t i=0;i<ROOT_PAGES;++i) {
        uint32_t b=word(v->buf,v->words-49u+i);
        if(n<v->pages_count) {
            if(!mark_metadata(v,b,root))return;
            v->pages[n++]=b;
        } else if(b) {
            emit(v,DOLLY_VET_ISSUE,root,"Unexpected allocation bitmap page reference.");
            return;
        }
    }
    ext=word(v->buf,v->words-24u);
    while(n<v->pages_count) {
        if(!mark_metadata(v,ext,root) || !read_block(v,ext,v->buf))return;
        for(uint32_t i=0;i<v->words-1u;++i) {
            uint32_t b=word(v->buf,i);
            if(n<v->pages_count) {
                if(!mark_metadata(v,b,ext))return;
                v->pages[n++]=b;
            } else if(b) {
                emit(v,DOLLY_VET_ISSUE,ext,"Unexpected bitmap extension entry.");
                return;
            }
        }
        ext=word(v->buf,v->words-1u);
    }
    if(ext) {
        emit(v,DOLLY_VET_ISSUE,root,"Unexpected trailing bitmap extension.");
        return;
    }
    if(!v->bitmap_plan_mode) {
        for(uint32_t i=0;i<v->pages_count;++i)if(!load_page(v,i))return;
        for(uint32_t i=l->reserved/8u;i<(v->report.blocks+7u)/8u;++i) {
            if((i&511u)==0u && !poll(v))return;
            unsigned found=v->claimed[i];
            for(unsigned j=0;found;++j,found>>=1)
                if((found&1u) && !expect_used(v,i*8u+j))return;
        }
        emit(v,DOLLY_VET_INFO,root,"Allocation bitmap checks complete.");
    }
    const int long_names=v->report.dos_type>=DOS0+6u;
    v->stage=DOLLY_VET_ENTRIES;
    if(long_names) {
        emit(v,DOLLY_VET_INFO,root,"Checking directory links, long names, comments, and file block references.");
    } else if(v->report.dos_type>=DOS0+4u) {
        v->dircache=malloc(l->block_bytes);
        if(!v->dircache) {
            emit(v,DOLLY_VET_LIMIT,root,"Could not allocate the directory cache reader.");
            return;
        }
        emit(v,DOLLY_VET_INFO,root,"Checking directory links, directory cache, and file block references.");
    } else emit(v,DOLLY_VET_INFO,root,"Checking directory links and file block references.");
    if(!read_block(v,root,v->buf) || !directory(v,root))return;
    while(v->pending) {
        const VetEntry e=v->queue[--v->pending];
        if(!expect_used(v,e.block) || !read_entry(v,e.block,e.parent))return;
        const uint32_t kind=word(v->buf,v->words-1u);
        if(!v->dircache && !push(v,word(v->buf,v->words-4u),e.parent))return;
        if(long_names && (kind==2u || kind==UINT32_MAX-2u) && !long_entry(v,e.block))return;
        if(kind==2u) {
            if(!directory(v,e.block))return;
        } else if(kind==UINT32_MAX-2u) {
            if(!file_blocks(v,e.block))return;
        } else {
            emit(v,DOLLY_VET_LIMIT,e.block,"Hard links, soft links and other special entries are not followed.");
        }
    }
    v->report.reached_end=1;
    if(v->dircache)emit(v,DOLLY_VET_INFO,root,"Directory cache records matched the reachable entries.");
    if(long_names)emit(v,DOLLY_VET_INFO,root,"Long names and comment blocks checked for regular entries.");
    emit(v,DOLLY_VET_INFO,root,"Reachable directory and file references checked; file contents were not checked.");
}

static DollyVetReport finish(Vet *v) {
    (void)poll(v);
    v->report.outcome=v->stopped?DOLLY_VET_STOPPED:v->incomplete?DOLLY_VET_INCOMPLETE:
                      v->report.issues?DOLLY_VET_FINDINGS:DOLLY_VET_CHECKED;
    free(v->buf);free(v->bitmap);free(v->claimed);free(v->pages);free(v->queue);free(v->dircache);
    free(v->current_metadata);
    return v->report;
}

DollyVetReport dolly_vet_volume(DollyBlockSource *s,const DollyVetLayout *l,
                               const DollyVetHooks *hooks) {
    Vet v={0};v.source=s;v.hooks=hooks;
    if(s && l){v.layout=*l;audit(&v);}
    else emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid read-only source.");
    return finish(&v);
}

/* Only the supported on-disk SFS variants use the SFS auditor. */
static int sfs_audit_type(uint32_t dos) {
    return dos==UINT32_C(0x53465300) || dos==UINT32_C(0x53465302);
}

static void audit_sfs_root(Vet *v,uint32_t block,DollySfsRootStatus status,int last) {
    static const char *const reason[]={
        "Unreadable.", "Wrong block type or self-block number.", "Invalid checksum.",
        "Unsupported root version.", "Does not match the partition geometry.",
        "Valid header, checksum and geometry; candidate only."
    };
    char line[116];
    snprintf(line,sizeof(line),"%s SFS root: %s",last?"End":"Start",reason[status]);
    DollyVetLevel level=status==DOLLY_SFS_ROOT_CANDIDATE?DOLLY_VET_INFO:
        (status==DOLLY_SFS_ROOT_UNREADABLE || status==DOLLY_SFS_ROOT_UNSUPPORTED_VERSION)?
        DOLLY_VET_LIMIT:DOLLY_VET_ISSUE;
    emit(v,level,block,line);
}

typedef struct SfsSurveyType {
    uint32_t magic;
    const char *label;
} SfsSurveyType;

enum { SURVEY_ROOT,SURVEY_ADMC,SURVEY_OBJC,SURVEY_HTAB,SURVEY_BTMP,
       SURVEY_BNDC,SURVEY_NDC,SURVEY_TROK,SURVEY_TRFA,SURVEY_TRST,SFS_SURVEY_TYPES };
static const SfsSurveyType sfs_survey_types[SFS_SURVEY_TYPES]={
    [SURVEY_ROOT]={UINT32_C(0x53465300),"SFS root"},
    [SURVEY_ADMC]={UINT32_C(0x41444d43),"ADMC"},
    [SURVEY_OBJC]={UINT32_C(0x4f424a43),"OBJC"},
    [SURVEY_HTAB]={UINT32_C(0x48544142),"HTAB"},
    [SURVEY_BTMP]={UINT32_C(0x42544d50),"BTMP"},
    [SURVEY_BNDC]={UINT32_C(0x424e4443),"BNDC"},
    [SURVEY_NDC]={UINT32_C(0x4e444320),"NDC"},
    [SURVEY_TROK]={UINT32_C(0x54524f4b),"TROK"},
    [SURVEY_TRFA]={UINT32_C(0x54524641),"TRFA"},
    [SURVEY_TRST]={UINT32_C(0x54525354),"TRST"}
};
enum { SFS_SURVEY_LOG_PER_TYPE=8, SFS_SURVEY_BATCH=16,
       SFS_SURVEY_MAP_BITS=(512-12)*8, SFS_SURVEY_NODE_SLOTS=(512-20)/10,
       SFS_SURVEY_HASH_BUCKETS=(512-16)/4,
       SFS_SURVEY_BRANCHES=(512-20)/4, SFS_SURVEY_LEVELS=6,
       SFS_SURVEY_DIRS=32, SFS_SURVEY_DIR_DEPTH=8, SFS_SURVEY_NODES=64, SFS_SURVEY_ENTRIES=256,
       SFS_SURVEY_BNDC_NODES=64, SFS_SURVEY_EXTENTS=256, SFS_SURVEY_JOURNAL_LIMIT=32,
       SFS_SURVEY_ADMIN_PAGES=16, SFS_SURVEY_ADMIN_REGIONS=128, SFS_SURVEY_ADMIN_SLOTS=32,
       SFS_SURVEY_NAME_LIMIT=SFS_SURVEY_DIRS*512,
       SFS_SURVEY_REPORT_LINES=56, SFS_SURVEY_PATH_CHUNK=72,
       SFS_SURVEY_REPORT_ENTRIES=24, SFS_SURVEY_HISTORICAL_ENTRIES=12,
       SFS_SURVEY_OVERLAP_ROWS=24, SFS_SURVEY_OVERLAPS_PER_FILE=12 };
#define SFS_SURVEY_FIRST_EXTENT UINT32_C(0x80000000)

typedef struct SfsRootAnchor {
    uint32_t bitmap,admin,object,extent,index;
} SfsRootAnchor;

typedef struct SfsIndexAnchor { uint32_t block,child; } SfsIndexAnchor;

typedef struct SfsSurvey {
    uint32_t seen[SFS_SURVEY_TYPES];
    uint32_t root_object,root_objects,node_indexes,bitmap_first,bitmap_last;
    SfsIndexAnchor anchors[SFS_SURVEY_LEVELS];
    uint32_t bndc[SFS_SURVEY_BNDC_NODES];
    uint32_t trst[SFS_SURVEY_JOURNAL_LIMIT];
    uint32_t objc[SFS_SURVEY_LOG_PER_TYPE],adm[SFS_SURVEY_ADMIN_PAGES],adm_head,adm_heads;
} SfsSurvey;

static int sfs_survey_header(const unsigned char *p,uint32_t block,uint32_t sfs2) {
    if(word(p,2)!=block)return 0;
    uint32_t checksum=sfs2?2u:1u;
    for(unsigned i=0;i<128u;++i)checksum+=word(p,i);
    return checksum==0;
}

/* Return the length of one bounded, word-aligned object record. */
static size_t sfs_survey_record(const unsigned char *p,size_t remaining,unsigned name_offset) {
    if(remaining<name_offset+2u)return 0;
    const unsigned char *name=p+name_offset;
    const unsigned char *end=memchr(name,0,remaining-name_offset);
    if(!end || end==name)return 0;
    const unsigned char *comment=memchr(end+1,0,remaining-(size_t)(end+1-p));
    if(!comment)return 0;
    size_t rounded=((size_t)(comment-p)+2u)&~(size_t)1u;
    return rounded<=remaining?rounded:0;
}

static int sfs_survey_root_object(const unsigned char *p,unsigned name_offset) {
    return !word(p,3) && !word(p,4) && !word(p,5) && word(p,7)==1u &&
           (p[24u+name_offset-1u]&128u) && sfs_survey_record(p+24,452u,name_offset);
}

static void sfs_survey_block(Vet *v,const unsigned char *p,uint32_t block,SfsSurvey *scan) {
    const uint32_t type=v->layout.dos_type, magic=word(p,0);
    const int sfs2=type==UINT32_C(0x53465302);
    unsigned kind=0;
    if(magic!=type) {
        for(kind=1;kind<SFS_SURVEY_TYPES && sfs_survey_types[kind].magic!=magic;++kind){}
        if(kind==SFS_SURVEY_TYPES)return;
    }
    if(!sfs_survey_header(p,block,sfs2))return;
    if(kind==0u) {
        const uint64_t start=(uint64_t)word(p,8)<<32|word(p,9);
        const uint64_t end=(uint64_t)word(p,10)<<32|word(p,11);
        if(p[12] || p[13]!=(sfs2?4u:3u) || start!=v->layout.start ||
           end!=start+v->layout.length || word(p,12)!=v->report.blocks ||
           word(p,13)!=512u)return;
    }
    if(kind==SURVEY_OBJC) {
        if(scan->seen[kind]<SFS_SURVEY_LOG_PER_TYPE)scan->objc[scan->seen[kind]]=block;
        if(sfs_survey_root_object(p,sfs2?27u:25u)) {
            scan->root_object=block;
            ++scan->root_objects;
        }
    } else if(kind==SURVEY_ADMC && scan->seen[kind]<SFS_SURVEY_ADMIN_PAGES) {
        scan->adm[scan->seen[kind]]=block;
        if(!word(p,4)) {
            scan->adm_head=block;
            ++scan->adm_heads;
        }
    } else if(kind==SURVEY_NDC && word(p,3)==1u) {
        if(scan->node_indexes<SFS_SURVEY_LEVELS) {
            uint32_t raw=word(p,5);
            uint32_t child=word(p,4)>1u && raw%16u<=1u?raw/16u:0u;
            scan->anchors[scan->node_indexes]=(SfsIndexAnchor){block,child};
        }
        ++scan->node_indexes;
    } else if(kind==SURVEY_BNDC && scan->seen[kind]<SFS_SURVEY_BNDC_NODES) {
        scan->bndc[scan->seen[kind]]=block;
    } else if(kind==SURVEY_TRST && scan->seen[kind]<SFS_SURVEY_JOURNAL_LIMIT) {
        scan->trst[scan->seen[kind]]=block;
    } else if(kind==SURVEY_BTMP) {
        if(!scan->seen[kind])scan->bitmap_first=block;
        scan->bitmap_last=block;
    }
    if(++scan->seen[kind]<=SFS_SURVEY_LOG_PER_TYPE) {
        char line[52];
        snprintf(line,sizeof(line),"%s candidate; ownership unknown.",sfs_survey_types[kind].label);
        emit(v,DOLLY_VET_INFO,block,line);
    }
}

typedef struct SfsSurveyEntry {
    uint32_t id,owner,parent,next,file_key,file_blocks;
    unsigned hash;
    uint16_t name_at,name_len;
    unsigned char indexed,hashed,regular,directory,path_ambiguous,conflict;
} SfsSurveyEntry;

typedef struct SfsSurveyAdminRegion { uint32_t base,used; } SfsSurveyAdminRegion;
typedef struct SfsSurveyAdmin {
    unsigned used;
    SfsSurveyAdminRegion region[SFS_SURVEY_ADMIN_REGIONS];
} SfsSurveyAdmin;

typedef struct SfsSurveyDir {
    uint32_t id,head,hash;
    unsigned depth,entries;
} SfsSurveyDir;

/* The live walker grows only reachable metadata. Keep it independent of
 * the historical scan and count both buffers during a grow, so a failed
 * allocation or an exhausted budget can never lead to a clean audit. */
#ifndef DOLLY_SFS_LIVE_BUDGET
#define DOLLY_SFS_LIVE_BUDGET (128u * 1024u)
#endif
typedef struct SfsLiveWorkspace {
    size_t bytes;
    const char *failure;
} SfsLiveWorkspace;

static void *sfs_live_grow(SfsLiveWorkspace *ws,void *old, const void *embedded,
                           unsigned *capacity,unsigned needed,size_t stride) {
    if(needed<=*capacity)return old;
    if(!ws)return NULL;
    unsigned next=*capacity;
    do {next*=2u;} while(next<needed);
    const size_t bytes=(size_t)next*stride;
    if(bytes>DOLLY_SFS_LIVE_BUDGET-ws->bytes) {
        ws->failure="SFS ownership workspace memory budget exhausted";
        return NULL;
    }
    void *p=calloc(next,stride);
    if(!p) {
        ws->failure="Not enough memory to grow the SFS ownership workspace";
        return NULL;
    }
    memcpy(p,old,(size_t)*capacity*stride);
    ws->bytes+=bytes;
    if(old!=embedded) {
        free(old);
        ws->bytes-=(size_t)*capacity*stride;
    }
    *capacity=next;
    return p;
}

typedef struct SfsSurveyGraph {
    uint32_t last,map,pages,declared_free;
    unsigned sfs2,live_audit,used,dir_first,dir_end,nodes,count,dirs,node_scale;
    unsigned ref_capacity,dir_capacity,entry_capacity;
    uint32_t *refs, refs_initial[4+2*SFS_SURVEY_DIRS+SFS_SURVEY_NODES+SFS_SURVEY_BNDC_NODES];
    SfsSurveyDir *directory, dir_initial[SFS_SURVEY_DIRS];
    SfsSurveyEntry *entries, entry_initial[SFS_SURVEY_ENTRIES];
    SfsLiveWorkspace *ws;
    const SfsSurvey *scan;
    unsigned char objc_indexed[SFS_SURVEY_LOG_PER_TYPE];
    uint32_t historical[SFS_SURVEY_LOG_PER_TYPE];
    unsigned historical_count,names_used,names_capacity,names_incomplete;
    char *names;
    SfsSurveyAdmin *admin;
} SfsSurveyGraph;

static void sfs_survey_init(SfsSurveyGraph *g) {
    g->refs=g->refs_initial;
    g->ref_capacity=sizeof(g->refs_initial)/sizeof(*g->refs);
    g->directory=g->dir_initial;
    g->dir_capacity=SFS_SURVEY_DIRS;
    g->entries=g->entry_initial;
    g->entry_capacity=SFS_SURVEY_ENTRIES;
    g->node_scale=16u;
}

static void sfs_survey_free(SfsSurveyGraph *g) {
    if(!g)return;
    if(g->refs!=g->refs_initial)free(g->refs);
    if(g->directory!=g->dir_initial)free(g->directory);
    if(g->entries!=g->entry_initial)free(g->entries);
    free(g->names);
    free(g->admin);
    free(g);
}

static SfsSurveyEntry *sfs_survey_entry(SfsSurveyGraph *g,uint32_t id) {
    for(unsigned i=0;i<g->count;++i)if(g->entries[i].id==id)return &g->entries[i];
    return NULL;
}

static int sfs_survey_claimed(const SfsSurveyGraph *g,uint32_t block) {
    for(unsigned i=0;i<g->used;++i)if(g->refs[i]==block)return 1;
    return 0;
}

static int sfs_survey_claim(SfsSurveyGraph *g,uint32_t block) {
    if(!block || block>=g->last || (block>=g->map && block-g->map<g->pages) ||
       (!g->live_audit && g->used==g->ref_capacity))return 0;
    if(sfs_survey_claimed(g,block))return 0;
    uint32_t *refs=sfs_live_grow(g->ws,g->refs,g->refs_initial,&g->ref_capacity,
                                g->used+1u,sizeof(*refs));
    if(!refs)return 0;
    g->refs=refs;
    g->refs[g->used++]=block;
    return 1;
}

static int sfs_survey_load(Vet *v,SfsSurveyGraph *g,unsigned char *page,
                           uint32_t block,unsigned kind) {
    return read_block(v,block,page) && word(page,0)==sfs_survey_types[kind].magic &&
           sfs_survey_header(page,block,g->sfs2);
}

/* Index pages with first object ID 1 form the leftmost chain. A leaf
 * on that chain is not itself a competing root. Cycles, a fork or a
 * detached candidate leave the root undetermined. */
static uint32_t sfs_survey_index_root(const SfsSurvey *scan) {
    uint32_t root=0;
    unsigned incoming[SFS_SURVEY_LEVELS]={0};
    for(unsigned i=0;i<scan->node_indexes;++i)
        if(scan->anchors[i].child) {
            unsigned j=0;
            while(j<scan->node_indexes && scan->anchors[j].block!=scan->anchors[i].child)++j;
            if(j==scan->node_indexes || ++incoming[j]>1u)return 0;
        }
    for(unsigned i=0;i<scan->node_indexes;++i)if(!incoming[i]) {
        if(root)return 0;
        root=scan->anchors[i].block;
    }
    uint32_t next=root;
    for(unsigned n=0;n<scan->node_indexes;++n) {
        if(!next)return 0;
        for(unsigned i=0;i<scan->node_indexes;++i)if(scan->anchors[i].block==next) {
            next=scan->anchors[i].child;
            break;
        }
    }
    return next?0:root;
}

static const char *sfs_survey_index(Vet *v,SfsSurveyGraph *g,unsigned char *scratch,
        uint32_t block,uint32_t first,uint32_t expected,unsigned level,uint32_t obj) {
    if(level==SFS_SURVEY_LEVELS || (!g->live_audit && g->nodes==SFS_SURVEY_NODES))
        return "SFS links not corroborated: object index exceeds survey limits.";
    unsigned char *page=scratch+512u*level;
    if(!sfs_survey_claim(g,block) || !sfs_survey_load(v,g,page,block,SURVEY_NDC) ||
       word(page,3)!=first)
        return "SFS links not corroborated: invalid or repeated object index block.";
    ++g->nodes;
    const uint32_t span=word(page,4);
    if(!span || (expected && span!=expected))
        return "SFS links not corroborated: invalid object index span.";
    if(span==1u) {
        if((uint64_t)first+SFS_SURVEY_NODE_SLOTS>UINT32_C(0x80000000))
            return "SFS links not corroborated: object IDs outside the index range.";
        for(unsigned i=0;i<SFS_SURVEY_NODE_SLOTS;++i) {
            const unsigned char *slot=page+20u+10u*i;
            const uint32_t id=first+i,owner=word(slot,0);
            if(id==1u) {
                if(owner!=obj)return "SFS links not corroborated: index and root object disagree.";
                continue;
            }
            if(owner)
                for(unsigned j=0;j<g->scan->seen[SURVEY_OBJC] && j<SFS_SURVEY_LOG_PER_TYPE;++j)
                    if(g->scan->objc[j]==owner)g->objc_indexed[j]=1;
            SfsSurveyEntry *entry=sfs_survey_entry(g,id);
            if(entry) {
                if(owner!=entry->owner || entry->indexed)
                    return "SFS links not corroborated: directory and object index disagree.";
                entry->indexed=1;
                entry->next=word(slot,1);
                entry->hash=((unsigned)slot[8]<<8)|slot[9];
            } else if(owner) {
                /* Native quick-format can leave all-ones in an unused
                 * NDC leaf slot. A live directory entry must still have
                 * an exact container backlink, checked above. */
                if(g->live_audit) {
                    if(owner==UINT32_MAX)continue;
                    return "object index refers to an unvisited entry";
                }
                for(unsigned j=g->dir_first;j<g->dir_end;++j)if(g->refs[j]==owner)
                    return "SFS links not corroborated: index references a missing directory entry.";
            }
        }
        return NULL;
    }
    if(span!=SFS_SURVEY_NODE_SLOTS &&
       (span%SFS_SURVEY_BRANCHES || span/SFS_SURVEY_BRANCHES<SFS_SURVEY_NODE_SLOTS))
        return "SFS links not corroborated: invalid object index span.";
    if(first==1u && !word(page,5))
        return "SFS links not corroborated: object index has no root object branch.";
    const uint32_t child_span=span==SFS_SURVEY_NODE_SLOTS?1u:span/SFS_SURVEY_BRANCHES;
    if(!level && g->live_audit) {
        /* Native SmartFilesystem 1.279 also uses a one-bit branch
         * encoding. Resolve this once against the leftmost child's own
         * address, checksum, start ID and span, never per branch. */
        const uint32_t raw=word(page,5);
        unsigned scale=0;
        for(unsigned candidate=2u;candidate<=16u;candidate*=8u) {
            const uint32_t child=raw/candidate;
            unsigned char *probe=scratch+512u;
            if(raw%candidate>1u || !child || child>=g->last ||
               sfs_survey_claimed(g,child) ||
               !sfs_survey_load(v,g,probe,child,SURVEY_NDC) ||
               word(probe,3)!=first || word(probe,4)!=child_span)
                continue;
            if(scale)return "ambiguous SFS object index branch encoding";
            scale=candidate;
        }
        if(!scale)return "invalid SFS object index branch encoding";
        g->node_scale=scale;
    }
    for(unsigned i=0;i<SFS_SURVEY_BRANCHES;++i) {
        const uint32_t raw=word(page,5u+i);
        if(!raw)continue;
        const uint64_t child_first=(uint64_t)first+(uint64_t)i*span;
        if(raw%g->node_scale>1u || child_first>=UINT32_C(0x80000000))
            return "SFS links not corroborated: invalid object index branch.";
        const char *why=sfs_survey_index(v,g,scratch,raw/g->node_scale,(uint32_t)child_first,
                                         child_span,level+1u,obj);
        if(why)return why;
    }
    return NULL;
}

/* ADMC and BTMP describe different things: BTMP reserves the entire
 * area; ADMC marks individual metadata slots used or free within it. */
static int sfs_survey_admin_slot(const SfsSurveyAdmin *admin,uint32_t block) {
    for(unsigned i=0;i<admin->used;++i) {
        const SfsSurveyAdminRegion *r=&admin->region[i];
        if(block>=r->base && block-r->base<SFS_SURVEY_ADMIN_SLOTS)
            return (r->used&(UINT32_C(0x80000000)>>(block-r->base)))?1:0;
    }
    return -1;
}

static const char *sfs_survey_read_admin(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                        unsigned char *page,SfsSurveyAdmin *admin) {
    const unsigned nodes=scan->seen[SURVEY_ADMC];
    uint32_t linked[SFS_SURVEY_ADMIN_PAGES];
    unsigned char visited[SFS_SURVEY_ADMIN_PAGES]={0};
    unsigned walked=0;
    uint32_t prev=0;
    for(uint32_t block=scan->adm_head;block;block=word(page,3)) {
        unsigned i=0;
        while(i<nodes && scan->adm[i]!=block)++i;
        if((g->live_audit ?
            (walked==SFS_SURVEY_ADMIN_PAGES || !sfs_survey_claim(g,block)) :
            (i==nodes || visited[i] || block>=g->last || sfs_survey_claimed(g,block))) ||
           !sfs_survey_load(v,g,page,block,SURVEY_ADMC) || word(page,4)!=prev ||
           /* The stock SFS format uses 2 here; both formats still
            * record 32 metadata slots in each 32-bit region mask. */
           (page[20]!=SFS_SURVEY_ADMIN_SLOTS && !(g->live_audit && page[20]==2u)))
            return "invalid or repeated ADMC block or chain link";
        if(!g->live_audit)visited[i]=1;
        linked[walked++]=block;
        for(unsigned w=6u;w+1u<128u;w+=2u) {
            uint32_t base=word(page,w),used=word(page,w+1u);
            if(!base) {
                if(used)return "invalid empty administrative region";
                continue;
            }
            if(base>=g->last || g->last-base<SFS_SURVEY_ADMIN_SLOTS ||
               (g->live_audit && base<v->layout.reserved) ||
               (base<g->map+g->pages && base+SFS_SURVEY_ADMIN_SLOTS>g->map))
                return "administrative region overlaps the bitmap or volume bounds";
            for(unsigned j=0;j<admin->used;++j) {
                uint32_t other=admin->region[j].base;
                if(base<other+SFS_SURVEY_ADMIN_SLOTS && other<base+SFS_SURVEY_ADMIN_SLOTS)
                    return "overlapping administrative regions";
            }
            if(admin->used==SFS_SURVEY_ADMIN_REGIONS)return "administrative region limit exceeded";
            admin->region[admin->used++]=(SfsSurveyAdminRegion){base,used};
        }
        prev=block;
    }
    if(!g->live_audit && walked!=nodes)return "detached or conflicting ADMC blocks";
    for(unsigned i=0;i<walked;++i)
        if(sfs_survey_admin_slot(admin,linked[i])!=1)
            return "the administrative map does not allocate its own blocks";
    uint32_t cached=UINT32_MAX;
    for(unsigned i=0;i<admin->used;++i) {
        const uint32_t base=admin->region[i].base;
        for(uint32_t b=base;b<base+SFS_SURVEY_ADMIN_SLOTS;++b) {
            const uint32_t index=b/SFS_SURVEY_MAP_BITS,bit=b%SFS_SURVEY_MAP_BITS;
            if(index!=cached) {
                if(!sfs_survey_load(v,g,page,g->map+index,SURVEY_BTMP))return "unreadable allocation bitmap";
                cached=index;
            }
            if(page[12u+bit/8u]&(128u>>(bit%8u)))return "bitmap does not reserve the administrative area";
        }
    }
    return NULL;
}

static const char *sfs_survey_check_admin(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                         unsigned char *page) {
    const unsigned nodes=scan->seen[SURVEY_ADMC];
    const char *why=NULL;
    SfsSurveyAdmin *admin=NULL;
    if(!nodes && !g->live_audit)why="no administrative map candidate";
    else if(nodes>SFS_SURVEY_ADMIN_PAGES)why="too many administrative map candidates";
    else if(scan->adm_heads!=1u || !scan->adm_head)why="no unique administrative map chain";
    else {
        admin=calloc(1,sizeof(*admin));
        if(admin)why=sfs_survey_read_admin(v,g,scan,page,admin);
        else why="not enough memory for the administrative map";
    }
    if(why) {
        free(admin);
        if(g->live_audit)return why;
        if(!v->stopped) {
            char line[116];
            snprintf(line,sizeof(line),"SFS ADMC not corroborated: %s.",why);
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        }
        return NULL; /* Ordinary graph evidence remains separate from ADMC. */
    }
    g->admin=admin;
    /* The two root positions are known from geometry, not ADMC. */
    for(unsigned i=2u;i<g->used;++i) {
        const uint32_t b=g->refs[i];
        const int state=sfs_survey_admin_slot(admin,b);
        if(state!=1) {
            emit(v,DOLLY_VET_INFO,b,state==0?"SFS ADMC conflict: linked metadata is marked free.":
                                          "SFS ADMC conflict: linked metadata is outside the administrative map.");
            return "SFS links not corroborated: administrative allocation contradicts linked metadata.";
        }
    }
    for(unsigned i=0;i<scan->seen[SURVEY_OBJC] && i<SFS_SURVEY_LOG_PER_TYPE;++i) {
        const uint32_t b=scan->objc[i];
        if(g->objc_indexed[i] && sfs_survey_admin_slot(admin,b)==0) {
            emit(v,DOLLY_VET_INFO,b,"SFS ADMC conflict: the object index references a free OBJC slot.");
            return "SFS links not corroborated: administrative allocation contradicts the object index.";
        }
    }
    if(g->live_audit)return NULL;
    emit(v,DOLLY_VET_INFO,scan->adm_head,"SFS ADMC: linked metadata slots are marked in use; freshness unknown.");
    for(unsigned i=0;i<scan->seen[SURVEY_OBJC] && i<SFS_SURVEY_LOG_PER_TYPE;++i) {
        const uint32_t b=scan->objc[i];
        if(sfs_survey_claimed(g,b))continue;
        const int state=sfs_survey_admin_slot(admin,b);
        if(state==0) {
            g->historical[g->historical_count++]=b;
            emit(v,DOLLY_VET_INFO,b,"Unlinked OBJC in a free ADMC slot; possible historical metadata.");
        } else if(state==1)emit(v,DOLLY_VET_INFO,b,g->objc_indexed[i]?
            "Indexed OBJC in an occupied ADMC slot; directory ownership not checked.":
            "Unlinked OBJC in an occupied ADMC slot; ownership unknown.");
    }
    return NULL;
}

/* Keep display paths reversible and unambiguous. Names with path
 * separators, controls or special components are not trusted as paths. */
static int sfs_survey_plain_name(const unsigned char *p,size_t n) {
    if(!n || (p[0]=='.' && (n==1u || (n==2u && p[1]=='.'))))return 0;
    for(size_t i=0;i<n;++i)
        if(p[i]<32u || (p[i]>=127u && p[i]<160u) || p[i]=='/' || p[i]==':' || p[i]=='\\')
            return 0;
    return 1;
}

static unsigned sfs_survey_fold(unsigned c) {
    if((c>='a' && c<='z') || (c>=224u && c<=254u && c!=247u))return c-32u;
    return c;
}

static int sfs_survey_same_name(const unsigned char *a,const unsigned char *b,size_t n) {
    for(size_t i=0;i<n;++i)if(sfs_survey_fold(a[i])!=sfs_survey_fold(b[i]))return 0;
    return 1;
}

static void sfs_survey_keep_name(SfsSurveyGraph *g,SfsSurveyEntry *entry,const unsigned char *name) {
    const size_t n=strlen((const char *)name);
    if(!sfs_survey_plain_name(name,n) || g->names_incomplete)return;
    const unsigned need=g->names_used+(unsigned)n;
    if(need>g->names_capacity) {
        unsigned capacity=g->names_capacity?g->names_capacity:512u;
        while(capacity<need && capacity<SFS_SURVEY_NAME_LIMIT)capacity*=2u;
        char *larger=capacity>=need?realloc(g->names,capacity):NULL;
        if(!larger) {
            /* Without all ordinary names the ambiguity check is incomplete. */
            g->names_incomplete=1;
            return;
        }
        g->names=larger;
        g->names_capacity=capacity;
    }
    for(unsigned i=0;i+1u<g->count;++i) {
        SfsSurveyEntry *other=&g->entries[i];
        if(other->parent==entry->parent && other->name_len==n &&
           sfs_survey_same_name(name,(const unsigned char *)g->names+other->name_at,n))
            other->path_ambiguous=entry->path_ambiguous=1;
    }
    entry->name_at=(uint16_t)g->names_used;
    entry->name_len=(uint16_t)n;
    memcpy(g->names+g->names_used,name,n);
    g->names_used+=(unsigned)n;
}

static uint64_t sfs_survey_file_bytes(const unsigned char *record,int sfs2) {
    const uint64_t bytes=word(record,4);
    return sfs2?(bytes<<16)|((uint32_t)record[20]<<8)|record[21]:bytes;
}

/* Follow only real directory records reached from object 1. Do not
 * follow aliases or the reserved recycle directory, and never graft an
 * OBJC found by the physical scan into this queue. */
static const char *sfs_survey_read_dirs(Vet *v,SfsSurveyGraph *g,unsigned char *page,
                                       uint32_t first,uint32_t hash) {
    const unsigned name=g->sfs2?27u:25u;
    g->directory[0]=(SfsSurveyDir){1u,first,hash,0u,0u};
    g->dirs=1;
    g->dir_first=g->used;
    for(unsigned n=0;n<g->dirs;++n) {
        SfsSurveyDir *d=&g->directory[n];
        uint32_t previous=0;
        for(uint32_t block=d->head;block;block=word(page,4)) {
            if(!g->live_audit && g->used-g->dir_first==SFS_SURVEY_DIRS)
                return "SFS links not corroborated: directory blocks exceed survey limits.";
            if(!sfs_survey_claim(g,block))
                return "SFS links not corroborated: overlapping or out-of-range references.";
            if(!sfs_survey_load(v,g,page,block,SURVEY_OBJC) ||
               word(page,3)!=d->id || word(page,5)!=previous)
                return n?"SFS links not corroborated: conflicting subdirectory chain.":
                         "SFS links not corroborated: conflicting top-level directory chain.";
            for(size_t at=24u;at+8u<=512u;) {
                const unsigned char *record=page+at;
                const uint32_t id=word(record,1);
                if(!id)break;
                const size_t length=sfs_survey_record(record,512u-at,name);
                SfsSurveyEntry *entries=sfs_live_grow(g->ws,g->entries,g->entry_initial,
                                      &g->entry_capacity,g->count+1u,sizeof(*entries));
                if(!entries)
                    return "SFS links not corroborated: directory entries exceed survey limits.";
                g->entries=entries;
                if(!length || id<2u || id>=UINT32_C(0x80000000) || sfs_survey_entry(g,id))
                    return "SFS links not corroborated: invalid or duplicate directory entry.";
                SfsSurveyEntry *entry=&g->entries[g->count++];
                entry->id=id;
                entry->owner=block;
                entry->parent=d->id;
                if(!g->live_audit)sfs_survey_keep_name(g,entry,record+name);
                ++d->entries;
                const unsigned flags=record[name-1u]&224u;
                if(!flags) {
                    const uint64_t blocks=(sfs_survey_file_bytes(record,g->sfs2)+511u)/512u;
                    entry->regular=1;
                    entry->file_blocks=blocks>UINT32_MAX?UINT32_MAX:(uint32_t)blocks;
                    entry->file_key=word(record,3);
                } else if(flags==128u &&
                          (g->live_audit || !(d->id==1u && id==2u && !strcmp((const char *)record+name,".recycled")))) {
                    if(d->depth==SFS_SURVEY_DIR_DEPTH)
                        return "SFS links not corroborated: directory depth exceeds survey limits.";
                    SfsSurveyDir *dirs=sfs_live_grow(g->ws,g->directory,g->dir_initial,
                                         &g->dir_capacity,g->dirs+1u,sizeof(*dirs));
                    if(!dirs)
                        return "SFS links not corroborated: directory count exceeds survey limits.";
                    g->directory=dirs;
                    d=&dirs[n];
                    /* Directories have the same pointers in both variants;
                     * do not interpret this union member as an SFS/2 file size. */
                    entry->directory=1;
                    g->directory[g->dirs++]=(SfsSurveyDir){
                       id,word(record,4),word(record,3),d->depth+1u,0u};
                } else if(g->live_audit)return "SFS special objects are outside ownership audit coverage.";
                at+=length;
            }
            previous=block;
        }
    }
    g->dir_end=g->used;
    for(unsigned n=0;n<g->dirs;++n) {
        const SfsSurveyDir *d=&g->directory[n];
        if(!d->hash && d->entries)
            return "SFS links not corroborated: nonempty directory has no hash table.";
        if(d->hash && !sfs_survey_claim(g,d->hash))
            return "SFS links not corroborated: overlapping or out-of-range references.";
    }
    return NULL;
}

static const char *sfs_survey_check_hashes(Vet *v,SfsSurveyGraph *g,unsigned char *page) {
    for(unsigned n=0;n<g->dirs;++n) {
        const SfsSurveyDir *d=&g->directory[n];
        if(!d->hash)continue;
        if(!sfs_survey_load(v,g,page,d->hash,SURVEY_HTAB) || word(page,3)!=d->id)
            return n?"SFS links not corroborated: invalid subdirectory hash table.":
                     "SFS links not corroborated: invalid top-level hash table.";
        unsigned hashed=0;
        for(unsigned bucket=0;bucket<SFS_SURVEY_HASH_BUCKETS;++bucket)
            for(uint32_t id=word(page,4u+bucket);id;) {
                SfsSurveyEntry *entry=sfs_survey_entry(g,id);
                if(!entry || entry->hashed || entry->parent!=d->id)
                    return "SFS links not corroborated: duplicate or unrelated hash entry.";
                if(entry->hash%SFS_SURVEY_HASH_BUCKETS!=bucket)
                    return "SFS links not corroborated: object index and hash table disagree.";
                entry->hashed=1;
                ++hashed;
                id=entry->next;
            }
        if(hashed!=d->entries)
            return "SFS links not corroborated: the hash table omits directory entries.";
    }
    return NULL;
}

/* Corroborate the bounded candidate tree and allocation maps, not
 * file payload or generation. Both on-disk roots are unused. */
static const char *sfs_survey_graph(Vet *v,const SfsSurvey *scan,unsigned char *page,SfsSurveyGraph *g) {
    const uint32_t last=v->report.blocks-1u,obj=scan->root_object,map=scan->bitmap_first;
    const uint32_t pages=last/SFS_SURVEY_MAP_BITS+1u;
    g->last=last;g->map=map;g->pages=pages;g->scan=scan;
    g->sfs2=v->layout.dos_type==UINT32_C(0x53465302);
    const uint32_t ndc=g->live_audit?scan->anchors[0].block:sfs_survey_index_root(scan);
    if(!ndc)return "SFS links not corroborated: competing or conflicting object index anchors.";
    g->refs[g->used++]=0;
    g->refs[g->used++]=last;
    if(last<=2u || obj>=last-2u || !sfs_survey_claim(g,obj) ||
       !sfs_survey_load(v,g,page,obj,SURVEY_OBJC) || !sfs_survey_root_object(page,g->sfs2?27u:25u))
        return "SFS links not corroborated: invalid root object container.";
    g->declared_free=word(page,(512u-28u)/4u);
    const uint32_t hash=word(page,9),dir=word(page,10),transaction=obj+2u;
    if(!hash || !dir || !sfs_survey_claim(g,transaction))
        return "SFS links not corroborated: overlapping or out-of-range references.";
    if(!read_block(v,transaction,page) || !sfs_survey_header(page,transaction,g->sfs2))
        return "SFS links not corroborated: no clean transaction marker.";
    const uint32_t tx=word(page,0);
    if(tx==sfs_survey_types[SURVEY_TRFA].magic || tx==sfs_survey_types[SURVEY_TRST].magic)
        return "SFS links not corroborated: pending or stored transaction at the anchored marker.";
    if(tx!=sfs_survey_types[SURVEY_TROK].magic)
        return "SFS links not corroborated: no clean transaction marker.";
    if(scan->seen[SURVEY_TRFA])
        return "SFS links not corroborated: unresolved TRFA found outside the clean marker.";
    if(scan->seen[SURVEY_TRST])
        for(unsigned i=12u;i<512u;++i)if(page[i])
            return "SFS links not corroborated: clean marker has unrecognized journal data.";
    const char *why=sfs_survey_read_dirs(v,g,page,dir,hash);
    if(why)return why;
    why=sfs_survey_index(v,g,page,ndc,1u,0,0,obj);
    if(why)return why;
    for(unsigned i=0;i<g->count;++i)if(!g->entries[i].indexed)
        return "SFS links not corroborated: directory and object index disagree.";
    why=sfs_survey_check_hashes(v,g,page);
    if(why)return why;
    /* The live bitmap pass checks these claims and all other data ranges
     * together; the recovery survey has its own corroboration rules. */
    if(g->live_audit)return sfs_survey_check_admin(v,g,scan,page);
    for(uint32_t i=0;i<pages;++i) {
        if(!sfs_survey_load(v,g,page,map+i,SURVEY_BTMP))
            return "SFS links not corroborated: invalid bitmap page.";
        for(unsigned j=0;j<g->used;++j) {
            uint32_t bit=g->refs[j]%SFS_SURVEY_MAP_BITS;
            if(g->refs[j]/SFS_SURVEY_MAP_BITS==i && (page[12u+bit/8u]&(128u>>(bit%8u))))
                return "SFS links not corroborated: bitmap marks linked metadata as free.";
        }
        /* A checksum-valid TRST by itself does not identify a live
         * journal. Only relax the survey with an anchored TROK and when
         * the candidate bitmap independently marks every fragment free.
         * This supplies read-only evidence, never authority to replay. */
        for(unsigned j=0;j<scan->seen[SURVEY_TRST];++j) {
            uint32_t b=scan->trst[j],bit=b%SFS_SURVEY_MAP_BITS;
            if(b/SFS_SURVEY_MAP_BITS==i && !(page[12u+bit/8u]&(128u>>(bit%8u))))
                return "SFS links not corroborated: TRST outside the clean marker is allocated.";
        }
        /* Bitmap pages must themselves be allocated, even across a map boundary. */
        const uint32_t first=i*SFS_SURVEY_MAP_BITS;
        const uint32_t start=map>first?map:first;
        const uint32_t end=map+pages<first+SFS_SURVEY_MAP_BITS?map+pages:first+SFS_SURVEY_MAP_BITS;
        for(uint32_t b=start;b<end;++b) {
            const uint32_t bit=b-first;
            if(page[12u+bit/8u]&(128u>>(bit%8u)))
                return "SFS links not corroborated: bitmap marks its own pages as free.";
        }
    }
    const char *admin_error=sfs_survey_check_admin(v,g,scan,page);
    if(v->stopped || admin_error)return admin_error;
    char line[116];
    if(scan->seen[SURVEY_TRST]) {
        snprintf(line,sizeof(line),"SFS journal: %lu detached TRST candidates in free blocks; not replayed.",
                 (unsigned long)scan->seen[SURVEY_TRST]);
        emit(v,DOLLY_VET_INFO,transaction,line);
    }
    snprintf(line,sizeof(line),"SFS coherent top-level candidate: %lu entries; freshness unknown.",
             (unsigned long)g->directory[0].entries);
    emit(v,DOLLY_VET_INFO,obj,line);
    snprintf(line,sizeof(line),"Linked SFS blocks: directory %lu, hash %lu, index %lu, bitmap %lu-%lu.",
             (unsigned long)dir,(unsigned long)hash,(unsigned long)ndc,
             (unsigned long)map,(unsigned long)(map+pages-1u));
    emit(v,DOLLY_VET_INFO,obj,line);
    snprintf(line,sizeof(line),"SFS link check: %u directory blocks, %u index blocks.",
             g->dir_end-g->dir_first,g->nodes);
    emit(v,DOLLY_VET_INFO,obj,line);
    if(g->dirs>1u) {
        snprintf(line,sizeof(line),"SFS subtree check: %u reachable subdirectories, %u entries below the top level.",
                 g->dirs-1u,g->count-g->directory[0].entries);
        emit(v,DOLLY_VET_INFO,obj,line);
    }
    return NULL;
}

typedef struct SfsSurveyExtent {
    uint32_t first,blocks,next,previous,owner;
} SfsSurveyExtent;

typedef struct SfsExtentSurvey {
    unsigned used,nodes,leaf_level,conflict;
    unsigned char incoming[SFS_SURVEY_BNDC_NODES],visited[SFS_SURVEY_BNDC_NODES];
    unsigned capacity;
    SfsSurveyExtent *items, initial[SFS_SURVEY_EXTENTS];
} SfsExtentSurvey;

static SfsExtentSurvey *sfs_extent_new(void) {
    SfsExtentSurvey *es=calloc(1,sizeof(*es));
    if(es) {
        es->items=es->initial;
        es->capacity=SFS_SURVEY_EXTENTS;
    }
    return es;
}

static void sfs_extent_free(SfsExtentSurvey *es) {
    if(!es)return;
    if(es->items!=es->initial)free(es->items);
    free(es);
}

static unsigned sfs_survey_bndc_find(const SfsSurvey *scan,uint32_t block) {
    unsigned n=0;
    while(n<scan->seen[SURVEY_BNDC] && scan->bndc[n]!=block)++n;
    return n;
}

static int sfs_survey_extent_page(const unsigned char *page,unsigned sfs2,
                                  unsigned *count,unsigned *stride) {
    *count=(unsigned)page[12]*256u+page[13];
    *stride=page[14]?(sfs2?16u:14u):8u;
    return page[14]<=1u && page[15]==*stride &&
           *count<=(512u-16u)/(*stride) && (*count || page[14]);
}

/* The survey has no trusted BNDC root pointer. Require one connected tree
 * over all checksum-valid BNDC candidates; do not select a convenient leaf
 * out of a second, possibly old, tree. */
static const char *sfs_survey_extent_root(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                        SfsExtentSurvey *es,unsigned char *page,unsigned *root) {
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    for(unsigned n=0;n<nodes;++n) {
        unsigned count,stride;
        if(!sfs_survey_load(v,g,page,scan->bndc[n],SURVEY_BNDC) ||
           !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
            return "invalid extent index page";
        if(!page[14])
            for(unsigned i=0;i<count;++i) {
                unsigned child=sfs_survey_bndc_find(scan,word(page+16u+i*stride,1));
                if(child==nodes || ++es->incoming[child]>1u)
                    return "missing or multiply referenced extent index page";
            }
    }
    *root=nodes;
    for(unsigned n=0;n<nodes;++n)if(!es->incoming[n]) {
        if(*root!=nodes)return "competing extent index roots";
        *root=n;
    }
    return *root==nodes?"no unique extent index root":NULL;
}

static const char *sfs_survey_extent_tree(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                      SfsExtentSurvey *es,unsigned char *scratch,unsigned n,unsigned depth,
                      uint32_t lower,uint32_t upper) {
    if(depth>=SFS_SURVEY_LEVELS)return "extent index exceeds depth limit";
    unsigned char *page=scratch+512u*depth;
    unsigned count,stride;
    const uint32_t block=scan?scan->bndc[n]:n;
    if((scan?es->visited[n]:
        (!sfs_survey_claim(g,block) ||
         sfs_survey_admin_slot(g->admin,block)!=1)) ||
       !sfs_survey_load(v,g,page,block,SURVEY_BNDC) ||
       !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
        return scan?"invalid or repeated extent index page":
                    "invalid, repeated or out-of-scope extent index page";
    if(scan)es->visited[n]=1;
    ++es->nodes;
    const unsigned leaf=page[14];
    if(leaf) {
        if((es->leaf_level && es->leaf_level!=depth+1u) || (!count && depth))
            return "inconsistent extent index leaf depth";
        es->leaf_level=depth+1u;
        SfsSurveyExtent *items=sfs_live_grow(g->ws,es->items,es->initial,&es->capacity,
                                          es->used+count,sizeof(*items));
        if(!items)return "extent record limit exceeded";
        es->items=items;
    }
    for(unsigned i=0;i<count;++i) {
        const unsigned char *record=page+16u+i*stride;
        const uint32_t key=word(record,0);
        if(key<lower || key>=upper || (leaf && !key))return "invalid extent index key order";
        if(leaf) {
            uint32_t blocks=g->sfs2?word(record,3):(uint32_t)record[12]*256u+record[13];
            if(!blocks || blocks>g->last-key)return "file extent outside the volume";
            es->items[es->used++]=(SfsSurveyExtent){key,blocks,word(record,1),word(record,2),0};
            lower=key+1u;
        } else {
            const uint32_t end=i+1u<count?word(record+stride,0):upper;
            unsigned child=scan?sfs_survey_bndc_find(scan,word(record,1)):word(record,1);
            if(end<=key || end>upper || (scan && child==scan->seen[SURVEY_BNDC]))
                return "invalid extent index branch";
            const char *why=sfs_survey_extent_tree(v,g,scan,es,scratch,child,depth+1u,key,end);
            if(why)return why;
            lower=end;
        }
    }
    return NULL;
}

static SfsSurveyExtent *sfs_survey_extent_at(SfsExtentSurvey *es,uint32_t block,int exact) {
    unsigned low=0,high=es->used;
    while(low<high) {
        const unsigned at=low+(high-low)/2u;
        if(es->items[at].first==block)return &es->items[at];
        if(es->items[at].first<block)low=at+1u;
        else high=at;
    }
    if(!exact && low && block-es->items[low-1u].first<es->items[low-1u].blocks)
        return &es->items[low-1u];
    return NULL;
}

static int sfs_survey_data_hits(const SfsSurveyExtent *e,uint32_t block) {
    return block>=e->first && block-e->first<e->blocks;
}

static const char *sfs_survey_extent_owners(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,
                                         unsigned *files) {
    char line[116];
    for(unsigned i=0;i<es->used;++i) {
        SfsSurveyExtent *head=&es->items[i];
        if(!(head->previous&SFS_SURVEY_FIRST_EXTENT))continue;
        const uint32_t id=head->previous&~SFS_SURVEY_FIRST_EXTENT;
        if(id<=1u)return "invalid extent owner ID";
        for(unsigned j=0;j<i;++j)if(es->items[j].previous==head->previous) {
            SfsSurveyEntry *entry=sfs_survey_entry(g,id);
            if(entry)entry->conflict=1;
            return "multiple extent chains for one object ID";
        }
        uint32_t previous=head->previous;
        uint64_t blocks=0;
        for(SfsSurveyExtent *e=head;;) {
            if(e->owner || e->previous!=previous) {
                SfsSurveyEntry *first=sfs_survey_entry(g,id),*other=sfs_survey_entry(g,e->owner);
                if(first)first->conflict=1;
                if(other)other->conflict=1;
                snprintf(line,sizeof(line),"SFS extent conflict: block %lu is claimed by incompatible chains.",
                         (unsigned long)e->first);
                emit(v,DOLLY_VET_INFO,e->first,line);
                return "extent chain ownership conflict";
            }
            e->owner=id;
            blocks+=e->blocks;
            if(!e->next)break;
            previous=e->first;
            e=sfs_survey_extent_at(es,e->next,1);
            if(!e) {
                SfsSurveyEntry *entry=sfs_survey_entry(g,id);
                if(entry)entry->conflict=1;
                return "extent chain refers to a missing block range";
            }
        }
        SfsSurveyEntry *entry=sfs_survey_entry(g,id);
        if(entry && (!entry->regular || entry->file_key!=head->first || blocks!=entry->file_blocks)) {
            entry->conflict=1;
            snprintf(line,sizeof(line),"SFS extent conflict: chain at %lu disagrees with object %lu.",
                     (unsigned long)head->first,(unsigned long)id);
            emit(v,DOLLY_VET_INFO,head->first,line);
            return "object record and extent chain disagree";
        }
    }
    for(unsigned i=0;i<es->used;++i)if(!es->items[i].owner)return "extent range has no linked owner";
    for(unsigned i=0;i<g->count;++i)if(g->entries[i].regular) {
        SfsSurveyEntry *entry=&g->entries[i];
        if(entry->file_key || entry->file_blocks) {
            SfsSurveyExtent *e=sfs_survey_extent_at(es,entry->file_key,0);
            if(e && e->owner!=entry->id) {
                entry->conflict=1; /* the existing owner is not itself contradicted */
                snprintf(line,sizeof(line),"SFS extent conflict: object %lu points to blocks of object %lu.",
                         (unsigned long)entry->id,(unsigned long)e->owner);
                emit(v,DOLLY_VET_INFO,e->first,line);
                return "file points to another object's extent chain";
            }
            if(!e || e->first!=entry->file_key || e->previous!=(entry->id|SFS_SURVEY_FIRST_EXTENT)) {
                entry->conflict=1;
                return "file has no matching extent chain";
            }
        }
        ++*files;
    }
    return NULL;
}

static const char *sfs_survey_extent_bounds(Vet *v,SfsSurveyGraph *g,
                                      SfsExtentSurvey *es,unsigned char *page) {
    uint32_t max_end=0;
    char line[116];
    /* Every checked extent is sorted by start key, including those whose
     * owner is not a top-level object. Compare all of them for overlap. */
    for(unsigned i=0;i<es->used;++i) {
        const SfsSurveyExtent *e=&es->items[i];
        const uint32_t end=e->first+e->blocks;
        if(e->first<max_end) {
            es->conflict=1;
            const uint32_t common_end=end<max_end?end:max_end;
            snprintf(line,sizeof(line),"SFS extent conflict: overlapping data blocks %lu-%lu.",
                     (unsigned long)e->first,(unsigned long)(common_end-1u));
            emit(v,DOLLY_VET_INFO,e->first,line);
            return "indexed data ranges overlap";
        }
        max_end=end;
        if(e->first<g->map+g->pages && end>g->map) {
            es->conflict=1;
            return "file extent overlaps bitmap metadata";
        }
        for(unsigned j=0;j<g->used;++j)
            if(sfs_survey_data_hits(e,g->refs[j])) {
                es->conflict=1;
                return "file extent overlaps linked metadata";
            }
        if(g->admin)
            for(unsigned j=0;j<g->admin->used;++j) {
                const uint32_t base=g->admin->region[j].base;
                if(e->first<base+SFS_SURVEY_ADMIN_SLOTS && end>base) {
                    es->conflict=1;
                    return "file extent overlaps a reserved administrative area";
                }
            }
    }
    if(g->live_audit)return NULL; /* The live audit compares the whole bitmap below. */
    uint32_t cached=UINT32_MAX;
    for(unsigned i=0;i<es->used;++i) {
        const SfsSurveyExtent *e=&es->items[i];
        for(uint32_t pos=e->first,end=pos+e->blocks;pos<end;) {
            const uint32_t index=pos/SFS_SURVEY_MAP_BITS;
            if(index!=cached) {
                if(!sfs_survey_load(v,g,page,g->map+index,SURVEY_BTMP))return "invalid extent bitmap page";
                cached=index;
            }
            const uint32_t base=index*SFS_SURVEY_MAP_BITS;
            const uint32_t limit=end-base<SFS_SURVEY_MAP_BITS?end-base:SFS_SURVEY_MAP_BITS;
            for(uint32_t bit=pos-base;bit<limit;) {
                unsigned char byte=page[12u+bit/8u];
                if(!(bit%8u) && limit-bit>=8u && !byte)bit+=8u;
                else {
                    if(byte&(128u>>(bit%8u))) {
                        es->conflict=1;
                        snprintf(line,sizeof(line),"SFS extent conflict: bitmap marks data block %lu as free.",
                                 (unsigned long)(base+bit));
                        emit(v,DOLLY_VET_INFO,base+bit,line);
                        return "bitmap marks indexed file data as free";
                    }
                    ++bit;
                }
            }
            pos=base+limit;
        }
    }
    return NULL;
}

static const char *sfs_survey_data(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                 SfsExtentSurvey *es,unsigned char *page,unsigned *files,uint32_t anchor) {
    unsigned root;
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    if(anchor) {
        root=sfs_survey_bndc_find(scan,anchor);
        if(root==nodes)return "surviving root points to a missing extent index";
    } else {
        const char *why=sfs_survey_extent_root(v,g,scan,es,page,&root);
        if(why)return why;
    }
    const char *why=sfs_survey_extent_tree(v,g,scan,es,page,root,0,0,g->last);
    if(why)return why;
    if(!anchor && es->nodes!=nodes)return "detached or cyclic extent index pages";
    for(unsigned n=0;n<nodes;++n) {
        if(!es->visited[n]) {
            if(!g->admin || sfs_survey_admin_slot(g->admin,scan->bndc[n])!=0)
                return "detached extent page is not in a verified free administrative slot";
            continue;
        }
        const uint32_t block=scan->bndc[n],index=block/SFS_SURVEY_MAP_BITS;
        const uint32_t bit=block%SFS_SURVEY_MAP_BITS;
        if(block>=g->last || !sfs_survey_claim(g,block))
            return "extent index overlaps known metadata";
        if(g->admin && sfs_survey_admin_slot(g->admin,block)!=1)
            return "administrative allocation contradicts the extent index";
        if(!sfs_survey_load(v,g,page,g->map+index,SURVEY_BTMP) ||
           (page[12u+bit/8u]&(128u>>(bit%8u))))
            return "extent index allocation not corroborated";
    }
    why=sfs_survey_extent_bounds(v,g,es,page);
    if(why)return why;
    return sfs_survey_extent_owners(v,g,es,files);
}

static SfsExtentSurvey *sfs_survey_check_data(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,unsigned char *page,uint32_t anchor) {
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    if(!nodes || nodes>SFS_SURVEY_BNDC_NODES) {
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,nodes?
             "SFS data ranges not corroborated: too many extent index candidates.":
             "SFS data ranges not corroborated: no extent index candidate.");
        return NULL;
    }
    SfsExtentSurvey *es=sfs_extent_new();
    if(!es) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to check SFS data ranges.");
        return NULL;
    }
    unsigned files=0;
    const unsigned graph_blocks=g->used;
    const char *why=sfs_survey_data(v,g,scan,es,page,&files,anchor);
    char line[116];
    if(!v->stopped) {
        if(why)snprintf(line,sizeof(line),"SFS data ranges not corroborated: %s.",why);
        else snprintf(line,sizeof(line),g->dirs>1u?
            "SFS data ranges: %u files checked across reachable directories; no conflicts found.":
            "SFS data ranges: %u top-level files checked; no conflicts found.",files);
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        if(why && es->conflict) {
            snprintf(line,sizeof(line),"SFS [Conflict] Allocation: %s; file ownership not assigned.",why);
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        }
    }
    if(!why && !v->stopped) {
        if(anchor)emit(v,DOLLY_VET_INFO,anchor,
            "SFS: surviving root, directory, extent tree and allocation agree.");
        return es;
    }
    g->used=graph_blocks; /* Do not treat uncorroborated index pages as linked metadata. */
    sfs_extent_free(es);
    return NULL;
}

/* Build the entire path from the checked parent graph, not from stale
 * parent IDs. The buffer shares the survey's now-unused batch workspace. */
static const char *sfs_survey_path(SfsSurveyGraph *g,const SfsSurveyEntry *entry,
                                  char *dst,size_t cap) {
    if(g->names_incomplete)return NULL;
    size_t pos=cap-1u;
    dst[pos]=0;
    for(unsigned depth=0;entry && depth<=SFS_SURVEY_DIR_DEPTH;++depth) {
        if(entry->path_ambiguous || !entry->name_len || entry->name_len>=pos)return NULL;
        pos-=entry->name_len;
        memcpy(dst+pos,g->names+entry->name_at,entry->name_len);
        dst[--pos]='/';
        if(entry->parent==1u)return dst+pos;
        entry=sfs_survey_entry(g,entry->parent);
        if(!entry || !entry->directory)return NULL;
    }
    return NULL;
}

static int sfs_survey_report_name(Vet *v,uint32_t block,const char *prefix,
                                  const char *name,size_t n,unsigned *budget) {
    const size_t chunks=(n+SFS_SURVEY_PATH_CHUNK-1u)/SFS_SURVEY_PATH_CHUNK;
    if(chunks>*budget)return 0;
    for(size_t at=0;at<n;at+=SFS_SURVEY_PATH_CHUNK) {
        const size_t count=n-at<SFS_SURVEY_PATH_CHUNK?n-at:SFS_SURVEY_PATH_CHUNK;
        char line[116];
        snprintf(line,sizeof(line),"%s%.*s",at?"SFS [More] ":prefix,(int)count,name+at);
        emit(v,DOLLY_VET_INFO,block,line);
        --*budget;
    }
    return 1;
}

/* A discarded directory record names the first data block, not a
 * contiguous run. Its byte size and object ID cannot recover a lost
 * extent chain. Compare only that one address with the candidate map.
 * Never read content, infer survival from a free bit, or reuse a chain
 * just because the current object ID matches the old one. */
static void sfs_survey_historical_start(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,
             const unsigned char *record,unsigned char *map,uint32_t *cached,uint32_t container) {
    const uint32_t first=word(record,3),id=word(record,1);
    const uint64_t size=sfs_survey_file_bytes(record,g->sfs2);
    char line[96];
    if(!first || !size) {
        emit(v,DOLLY_VET_INFO,container,first || size?
            "SFS [Historical data] Start or size inconsistent; allocation unknown.":
            "SFS [Historical data] Empty file record; no data block indicated.");
        return;
    }
    const char *state=NULL;
    if(first>=g->last)state="outside the usable data range.";
    else if((first>=g->map && first-g->map<g->pages) || sfs_survey_claimed(g,first) ||
           (g->admin && sfs_survey_admin_slot(g->admin,first)>=0))
        state="reserved for metadata.";
    else {
        const uint32_t index=first/SFS_SURVEY_MAP_BITS,bit=first%SFS_SURVEY_MAP_BITS;
        if(index!=*cached) {
            *cached=UINT32_MAX;
            if(sfs_survey_load(v,g,map,g->map+index,SURVEY_BTMP))*cached=index;
        }
        if(v->stopped)return;
        if(index!=*cached)state="allocation unknown.";
        else if(map[12u+bit/8u]&(128u>>(bit%8u)))state="bitmap says free; old contents unknown.";
        else {
            SfsSurveyExtent *extent=es?sfs_survey_extent_at(es,first,0):NULL;
            SfsSurveyEntry *owner=extent?sfs_survey_entry(g,extent->owner):NULL;
            if(owner && owner->regular && owner->id!=id) {
                snprintf(line,sizeof(line),"SFS [Historical data] Start %lu: claimed by linked file ID %lu.",
                         (unsigned long)first,(unsigned long)owner->id);
                emit(v,DOLLY_VET_INFO,container,line);
                return;
            }
            state=extent && extent->owner==id?
                "same object ID; continuity not proven.":
                "bitmap says allocated; owner not corroborated.";
        }
    }
    snprintf(line,sizeof(line),"SFS [Historical data] Start %lu: %s",(unsigned long)first,state);
    emit(v,DOLLY_VET_INFO,container,line);
}

/* Independently collect detached leaves from free administrative slots.
 * The live extent check above still sees all competing BNDC pages. A
 * historical leaf must not be referenced by any surviving BNDC branch. */
static SfsExtentSurvey *sfs_survey_old_leaves(Vet *v,SfsSurveyGraph *g,
                                      const SfsSurvey *scan,unsigned char *page) {
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    if(!g->historical_count || !g->admin || !nodes || nodes>SFS_SURVEY_BNDC_NODES)
        return NULL;
    unsigned char referenced[SFS_SURVEY_BNDC_NODES]={0};
    unsigned char free_leaf[SFS_SURVEY_BNDC_NODES]={0};
    for(unsigned n=0;n<nodes;++n) {
        unsigned count,stride;
        const uint32_t block=scan->bndc[n];
        if(!sfs_survey_load(v,g,page,block,SURVEY_BNDC) ||
           !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
            return NULL;
        if(page[14]) {
            if(count && !sfs_survey_claimed(g,block) &&
               sfs_survey_admin_slot(g->admin,block)==0)free_leaf[n]=1;
        } else {
            for(unsigned i=0;i<count;++i) {
                unsigned child=sfs_survey_bndc_find(scan,word(page+16u+i*stride,1));
                if(child<nodes)referenced[child]=1;
            }
        }
    }
    SfsExtentSurvey *old=NULL;
    for(unsigned n=0;n<nodes;++n) {
        if(!free_leaf[n] || referenced[n])continue;
        unsigned count,stride;
        if(!sfs_survey_load(v,g,page,scan->bndc[n],SURVEY_BNDC) || !page[14] ||
           !sfs_survey_extent_page(page,g->sfs2,&count,&stride))goto unavailable;
        if(!old) {
            old=sfs_extent_new();
            if(!old)goto unavailable;
        }
        if(count>SFS_SURVEY_EXTENTS-old->used)goto unavailable;
        uint32_t end=1u;
        for(unsigned j=0;j<count;++j) {
            const unsigned char *r=page+16u+j*stride;
            const uint32_t key=word(r,0);
            const uint32_t blocks=g->sfs2?word(r,3):(uint32_t)r[12]*256u+r[13];
            if(key<end || key>=g->last || !blocks || blocks>g->last-key)goto unavailable;
            end=key+blocks;
            old->items[old->used++]=(SfsSurveyExtent){key,blocks,word(r,1),word(r,2),0};
        }
    }
    return old;
unavailable:
    sfs_extent_free(old);
    return NULL;
}

static int sfs_survey_old_hits_metadata(const SfsSurveyGraph *g,const SfsSurveyExtent *e) {
    const uint32_t end=e->first+e->blocks;
    if(e->first<g->map+g->pages && end>g->map)return 1;
    for(unsigned i=0;i<g->used;++i)
        if(sfs_survey_data_hits(e,g->refs[i]))return 1;
    for(unsigned i=0;i<g->admin->used;++i) {
        const uint32_t base=g->admin->region[i].base;
        if(e->first<base+SFS_SURVEY_ADMIN_SLOTS && end>base)return 1;
    }
    return 0;
}

typedef struct SfsOverlap {
    uint32_t first,last,owner;
} SfsOverlap;

typedef struct SfsOverlapReport {
    char *path;
    size_t capacity;
    unsigned rows,omitted;
} SfsOverlapReport;

static void sfs_survey_overlap_line(Vet *v,SfsSurveyGraph *g,uint32_t container,
                                    const SfsOverlap *range,SfsOverlapReport *report) {
    if(!report->rows) {report->omitted=1;return;}
    const SfsSurveyEntry *entry=sfs_survey_entry(g,range->owner);
    const char *path=sfs_survey_path(g,entry,report->path,report->capacity);
    char prefix[40];
    snprintf(prefix,sizeof(prefix),"SFS [Overlap] %lu-%lu: ",
             (unsigned long)range->first,(unsigned long)range->last);
    if(path && sfs_survey_report_name(v,container,prefix,path,strlen(path),&report->rows))return;
    if(path)report->omitted=1;
    char fallback[68];
    snprintf(fallback,sizeof(fallback),"object ID %lu; path %s.",
             (unsigned long)range->owner,path?"omitted":"unavailable");
    (void)sfs_survey_report_name(v,container,prefix,fallback,strlen(fallback),&report->rows);
}

/* Up to 128 supplemental bitmap reads for the entire manifest. Any
 * unreadable or budget-limited span is counted as unknown, never free. */
static unsigned sfs_survey_old_allocation(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                     SfsExtentSurvey *live,uint32_t id,
                     const unsigned char *visited,unsigned char *map,uint32_t *cached,
                     unsigned *reads,uint32_t container,SfsOverlapReport *report) {
    SfsOverlap ranges[SFS_SURVEY_OVERLAPS_PER_FILE];
    unsigned ranges_used=0;
    uint32_t available=0,allocated=0,unknown=0,different=0,same=0;
    for(unsigned n=0;n<old->used && !v->stopped;++n) {
        if(!visited[n])continue;
        const SfsSurveyExtent *e=&old->items[n];
        uint32_t owner_end=0,owner_id=0;
        unsigned next_live=0;
        for(uint32_t pos=e->first,end=pos+e->blocks;pos<end && !v->stopped;) {
            const uint32_t index=pos/SFS_SURVEY_MAP_BITS;
            uint32_t bit=pos%SFS_SURVEY_MAP_BITS;
            uint32_t span=SFS_SURVEY_MAP_BITS-bit;
            if(span>end-pos)span=end-pos;
            if(index!=*cached && *reads) {
                --*reads;
                *cached=UINT32_MAX;
                if(sfs_survey_load(v,g,map,g->map+index,SURVEY_BTMP))*cached=index;
            }
            if(index!=*cached)unknown+=span;
            else {
                const uint32_t until=bit+span;
                for(;bit<until;++bit)
                    if(map[12u+bit/8u]&(128u>>(bit%8u)))++available;
                    else {
                        ++allocated;
                        if(live) {
                            const uint32_t block=index*SFS_SURVEY_MAP_BITS+bit;
                            if(block>=owner_end) {
                                owner_id=0;
                                while(next_live<live->used &&
                                      live->items[next_live].first+live->items[next_live].blocks<=block)
                                    ++next_live;
                                if(next_live==live->used)owner_end=g->last;
                                else {
                                    const SfsSurveyExtent *extent=&live->items[next_live];
                                    if(block<extent->first)owner_end=extent->first;
                                    else {
                                        owner_end=extent->first+extent->blocks;
                                        const SfsSurveyEntry *owner=sfs_survey_entry(g,extent->owner);
                                        if(owner && owner->regular && !owner->conflict)owner_id=owner->id;
                                    }
                                }
                            }
                            if(owner_id) {
                                if(owner_id!=id)++different;
                                else ++same;
                                if(ranges_used && ranges[ranges_used-1u].owner==owner_id &&
                                   ranges[ranges_used-1u].last+1u==block)
                                    ranges[ranges_used-1u].last=block;
                                else if(ranges_used<SFS_SURVEY_OVERLAPS_PER_FILE)
                                    ranges[ranges_used++]=(SfsOverlap){block,block,owner_id};
                                else report->omitted=1;
                            }
                        }
                    }
            }
            pos+=span;
        }
    }
    if(!v->stopped) {
        char line[116];
        if(live)
            snprintf(line,sizeof(line),
                "SFS [Historical allocation] free=%lu, allocated=%lu, unknown=%lu; see ownership below.",
                (unsigned long)available,(unsigned long)allocated,(unsigned long)unknown);
        else
            snprintf(line,sizeof(line),
                "SFS [Historical allocation] free=%lu, allocated=%lu, unknown=%lu; owners unverified.",
                (unsigned long)available,(unsigned long)allocated,(unsigned long)unknown);
        emit(v,DOLLY_VET_INFO,container,line);
        if(live) {
            snprintf(line,sizeof(line),"SFS [Historical owners] different ID=%lu, same ID=%lu, unresolved=%lu.",
                     (unsigned long)different,(unsigned long)same,(unsigned long)(allocated-different-same));
            emit(v,DOLLY_VET_INFO,container,line);
            if(same)emit(v,DOLLY_VET_INFO,container,"SFS: same object ID does not prove continuity.");
            for(unsigned i=0;i<ranges_used;++i)sfs_survey_overlap_line(v,g,container,&ranges[i],report);
            return same?3u:2u;
        }
        return 1;
    }
    return 0;
}

typedef enum SfsChainState { CHAIN_ABSENT, CHAIN_COMPLETE, CHAIN_PARTIAL, CHAIN_REJECTED } SfsChainState;
typedef struct SfsChainTrace {
    unsigned runs;
    uint32_t blocks,expected;
    unsigned char visited[SFS_SURVEY_EXTENTS],order[SFS_SURVEY_EXTENTS];
} SfsChainTrace;

/* Never extend a missing run using the file size or borrow from a live tree. */
static SfsChainState sfs_survey_old_trace(SfsSurveyGraph *g,const SfsExtentSurvey *old,
                                     const unsigned char *record,SfsChainTrace *trace) {
    if(!old)return CHAIN_ABSENT;
    uint32_t key=word(record,3);
    const uint32_t id=word(record,1);
    const uint64_t size=sfs_survey_file_bytes(record,g->sfs2);
    const uint64_t expected=(size+511u)/512u;
    trace->expected=(uint32_t)expected;
    if(!key || key>=g->last || !expected || expected>=g->last ||
       id>=SFS_SURVEY_FIRST_EXTENT)return CHAIN_ABSENT;
    const uint32_t tag=id|SFS_SURVEY_FIRST_EXTENT;
    unsigned heads=0;
    for(unsigned i=0;i<old->used;++i) {
        if(old->items[i].previous==tag)++heads;
    }
    uint32_t previous=tag;
    SfsChainState outcome=CHAIN_COMPLETE;
    while(key) {
        unsigned n=old->used,matches=0,matching_heads=0,incoming=0;
        for(unsigned i=0;i<old->used;++i) {
            if(old->items[i].first==key) {
                n=i;
                ++matches;
                if(old->items[i].previous==tag)++matching_heads;
            }
            if(old->items[i].next==key)++incoming;
        }
        if(!trace->runs && !matching_heads)return CHAIN_ABSENT;
        if(incoming!=(trace->runs?1u:0u)) {
            outcome=CHAIN_REJECTED;
            break;
        }
        if(!matches) {
            const SfsSurveyExtent missing={key,1u,0,0,0};
            outcome=trace->blocks<expected && !sfs_survey_old_hits_metadata(g,&missing)?
                CHAIN_PARTIAL:CHAIN_REJECTED;
            break;
        }
        const SfsSurveyExtent *e=&old->items[n];
        if(heads!=1u || matches!=1u || trace->visited[n] || e->previous!=previous ||
           e->blocks>expected-trace->blocks || sfs_survey_old_hits_metadata(g,e) ||
           e->next>=g->last) {
            outcome=CHAIN_REJECTED;
            break;
        }
        /* A competing record anywhere inside this run is also ambiguous. */
        for(unsigned i=0;i<old->used;++i)
            if(i!=n && old->items[i].first<e->first+e->blocks &&
               e->first<old->items[i].first+old->items[i].blocks) {
                outcome=CHAIN_REJECTED;
                break;
            }
        if(outcome==CHAIN_REJECTED)break;
        trace->visited[n]=1;
        trace->order[trace->runs++]=(unsigned char)n;
        trace->blocks+=e->blocks;
        previous=key;
        key=e->next;
    }
    if(outcome==CHAIN_COMPLETE && trace->blocks!=expected)outcome=CHAIN_REJECTED;
    return outcome;
}

static unsigned sfs_survey_old_chain(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                                     SfsExtentSurvey *live,
                                     const unsigned char *record,uint32_t container,
                                     unsigned char *map,uint32_t *cached,unsigned *reads,
                                     unsigned budget,SfsOverlapReport *report) {
    SfsChainTrace trace={0};
    const SfsChainState outcome=sfs_survey_old_trace(g,old,record,&trace);
    if(outcome==CHAIN_ABSENT)return 0;
    char line[116];
    if(outcome==CHAIN_REJECTED)
        snprintf(line,sizeof(line),"SFS [Historical chain] Rejected: conflicting or inconsistent extents.");
    else
        snprintf(line,sizeof(line),"SFS [Historical chain] %s: runs=%u, blocks=%lu/%lu; contents unknown.",
                 outcome==CHAIN_COMPLETE?"complete":"partial (missing link)",trace.runs,
                 (unsigned long)trace.blocks,(unsigned long)trace.expected);
    emit(v,DOLLY_VET_INFO,container,line);
    const unsigned lines=live?4u:2u;
    if(outcome!=CHAIN_REJECTED && budget>=lines) {
        return 1u+sfs_survey_old_allocation(v,g,old,live,word(record,1),trace.visited,map,cached,reads,container,report);
    }
    return 1;
}

static void sfs_survey_manifest(Vet *v,SfsSurveyGraph *g,unsigned char *page,SfsExtentSurvey *es,
                                 const SfsExtentSurvey *old,int anchored) {
    unsigned budget=SFS_SURVEY_REPORT_LINES,reported=0,omitted=0,historical=0,map_reads=128;
    char *path=(char *)page+512u;
    const size_t path_cap=512u*(SFS_SURVEY_BATCH-1u);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "SFS entry report: links and allocation are evidence, not proof of freshness.");
    /* Show attributed conflicts before spending the budget on entries. */
    for(unsigned pass=0;pass<2u;++pass)
        for(unsigned i=0;i<g->count;++i) {
            const SfsSurveyEntry *entry=&g->entries[i];
            if((!entry->regular && !entry->directory && !entry->conflict) ||
               ((pass==0u)!=(entry->conflict!=0)))continue;
            if(reported==SFS_SURVEY_REPORT_ENTRIES || !budget) {
                ++omitted;
                continue;
            }
            const char *prefix=entry->conflict?"SFS [Conflict] ":
                (entry->directory || es)?"SFS [Linked] ":"SFS [Links only] ";
            const char *name=sfs_survey_path(g,entry,path,path_cap);
            char unavailable[72];
            if(!name) {
                snprintf(unavailable,sizeof(unavailable),"object %lu; full path unavailable.",
                         (unsigned long)entry->id);
                name=unavailable;
            }
            if(sfs_survey_report_name(v,entry->owner,prefix,name,strlen(name),&budget))++reported;
            else ++omitted;
        }

    if(anchored && es && old)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "SFS overlap ranges are inclusive and relative to the partition start.");
    /* Read names from a few validated, free containers for evidence only.
     * Their recorded parent IDs are not resolved against the live graph. */
    const unsigned name_offset=g->sfs2?27u:25u;
    unsigned char *map=page+512u;
    /* Keep the old object and bitmap intact while building a live path. */
    SfsOverlapReport overlap={(char *)page+1024u,512u*(SFS_SURVEY_BATCH-2u),
                               SFS_SURVEY_OVERLAP_ROWS,0};
    uint32_t cached=UINT32_MAX;
    for(unsigned i=0;i<g->historical_count && !v->stopped;++i) {
        const uint32_t block=g->historical[i];
        if(historical==SFS_SURVEY_HISTORICAL_ENTRIES || !budget)break;
        if(!sfs_survey_load(v,g,page,block,SURVEY_OBJC))continue;
        for(size_t at=24u;at+8u<=512u && historical<SFS_SURVEY_HISTORICAL_ENTRIES && !v->stopped;) {
            uint32_t id=word(page+at,1);
            if(!id)break;
            const size_t length=sfs_survey_record(page+at,512u-at,name_offset);
            if(!length)break;
            const unsigned char *name=page+at+name_offset;
            size_t n=strlen((const char *)name);
            if(id>1u && sfs_survey_plain_name(name,n)) {
                const int regular=!(page[at+name_offset-1u]&224u);
                /* Keep the name and its evidence together when the report
                 * is close to the line limit. */
                const size_t chunks=(n+SFS_SURVEY_PATH_CHUNK-1u)/SFS_SURVEY_PATH_CHUNK;
                if(chunks+(regular?1u:0u)>budget ||
                   !sfs_survey_report_name(v,block,"SFS [Historical] ",(const char *)name,n,
                                            &budget)) {
                    ++omitted;
                    break;
                }
                ++historical;
                if(regular) {
                    if(budget) {
                        sfs_survey_historical_start(v,g,es,page+at,map,&cached,block);
                        --budget;
                        if(!v->stopped && budget)
                            budget-=sfs_survey_old_chain(v,g,old,anchored?es:NULL,page+at,block,
                                                       map,&cached,&map_reads,budget,&overlap);
                    } else ++omitted;
                }
            }
            at+=length;
        }
    }
    if(v->stopped)return;
    if(overlap.omitted)
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"SFS overlap details limited; totals still include unlisted ranges.");
    if(historical)
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Historical: extent records are clues; old paths and file contents unverified.");
    if(omitted || historical==SFS_SURVEY_HISTORICAL_ENTRIES || !budget)
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"SFS entry report limited; additional names or paths may be omitted.");
}

/* Only an explicitly selected historical record can populate this plan.
 * The CLI does not use or recreate its on-disk parent path. */
struct SfsExportPlan {
    const DollyVetSfsExportRequest *request;
    DollyVetLayout layout;
    uint64_t size;
    uint32_t bitmap, fingerprint;
    unsigned runs;
    struct {uint32_t first,blocks;} range[SFS_SURVEY_EXTENTS];
};

static void sfs_survey_export_plan(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                                   unsigned char *page,SfsExportPlan *p) {
    const uint32_t container=p->request->container;
    const char *name=p->request->name;
    const size_t name_len=strlen(name);
    unsigned found=0;
    for(unsigned i=0;i<g->historical_count;++i)
        if(g->historical[i]==container)found=1;
    if(!found || !old || !sfs_survey_load(v,g,page,container,SURVEY_OBJC))return;
    const unsigned name_offset=g->sfs2?27u:25u;
    const unsigned char *match=NULL;
    for(size_t at=24u;at+8u<=512u;) {
        const unsigned char *record=page+at;
        if(!word(record,1))break;
        const size_t length=sfs_survey_record(record,512u-at,name_offset);
        if(!length)return;
        const unsigned char *found_name=record+name_offset;
        if(strlen((const char *)found_name)==name_len &&
           sfs_survey_same_name(found_name,(const unsigned char *)name,name_len)) {
            if(match || strcmp((const char *)record+name_offset,name) ||
               word(record,1)<=1u || (record[name_offset-1u]&224u))return;
            match=record;
        }
        at+=length;
    }
    if(!match || !sfs_survey_plain_name((const unsigned char *)name,strlen(name)))return;
    SfsChainTrace trace={0};
    if(sfs_survey_old_trace(g,old,match,&trace)!=CHAIN_COMPLETE)return;
    for(unsigned i=0;i<trace.runs;++i) {
        const SfsSurveyExtent *e=&old->items[trace.order[i]];
        /* Do not export a range crossing detached journal or extent metadata. */
        const SfsSurvey *scan=g->scan;
        for(unsigned j=0;j<scan->seen[SURVEY_BNDC];++j)
            if(sfs_survey_data_hits(e,scan->bndc[j]))return;
        for(unsigned j=0;j<scan->seen[SURVEY_TRST];++j)
            if(sfs_survey_data_hits(e,scan->trst[j]))return;
        p->range[i].first=e->first;
        p->range[i].blocks=e->blocks;
    }
    p->layout=v->layout;
    p->bitmap=g->map;
    p->size=sfs_survey_file_bytes(match,g->sfs2);
    p->runs=trace.runs;
}

static int sfs_export_all_free(Vet *,const SfsExportPlan *);

static void sfs_survey_catalog(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                               unsigned char *page) {
    DollyVetSfsCatalog *list=v->sfs_catalog;
    if(!old || !v->partition_number || v->incomplete)return;
    SfsExportPlan *plan=calloc(1,sizeof(*plan));
    if(!plan)return;
    const unsigned name_offset=g->sfs2?27u:25u;
    /* Bound lookups even when several old containers are mostly stale. */
    unsigned attempts=0;
    for(unsigned i=0;i<g->historical_count && !v->stopped && !v->incomplete;++i) {
        const uint32_t block=g->historical[i];
        if(!sfs_survey_load(v,g,page,block,SURVEY_OBJC))break;
        for(size_t at=24u;at+8u<=512u && !v->stopped && !v->incomplete;) {
            const unsigned char *record=page+at;
            if(!word(record,1))break;
            const size_t length=sfs_survey_record(record,512u-at,name_offset);
            if(!length)break;
            const char *name=(const char *)record+name_offset;
            const size_t n=strlen(name);
            if(word(record,1)>1u && !(record[name_offset-1u]&224u) && n<=DOLLY_VET_SFS_NAME_MAX &&
               sfs_survey_plain_name((const unsigned char *)name,n)) {
                if(list->count==DOLLY_VET_SFS_CATALOG_MAX || attempts++==48u)goto done;
                const DollyVetSfsExportRequest request={v->partition_number,block,name};
                plan->runs=0;plan->request=&request;
                sfs_survey_export_plan(v,g,old,page+512u,plan);
                if(plan->runs && sfs_export_all_free(v,plan)) {
                    DollyVetSfsCandidate *row=&list->items[list->count++];
                    row->partition=v->partition_number;row->container=block;
                    row->snapshot=v->sfs_snapshot;row->size=plan->size;
                    memcpy(row->name,name,n+1u);
                }
            }
            at+=length;
        }
    }
done:
    free(plan);
}

static const char *sfs_survey_links(Vet *v,const SfsSurvey *scan,unsigned char *page,
                                    int complete_read,const SfsRootAnchor *anchor) {
    const uint32_t last=v->report.blocks-1u,map=scan->bitmap_first;
    const uint32_t pages=last/SFS_SURVEY_MAP_BITS+1u;
    if(scan->seen[SURVEY_TRST]>SFS_SURVEY_JOURNAL_LIMIT)
        return "SFS links not corroborated: too many TRST candidates for this survey.";
    if(scan->root_objects>1u || scan->seen[SURVEY_BTMP]>pages)
        return "SFS links not corroborated: competing root object or bitmap candidates.";
    if(scan->node_indexes>SFS_SURVEY_LEVELS)
        return "SFS links not corroborated: too many object index anchors.";
    if(!scan->root_objects || !scan->node_indexes || !map || scan->seen[SURVEY_BTMP]!=pages ||
       map>=last || pages>last-map || scan->bitmap_last-map!=pages-1u)
        return "SFS links not corroborated: missing root object, index or complete bitmap.";
    SfsSurveyGraph *g=calloc(1,sizeof(*g));
    if(!g) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to corroborate SFS links.");
        return NULL;
    }
    const char *why=NULL;
    if(anchor && (!complete_read || scan->root_object!=anchor->object || map!=anchor->bitmap ||
                  scan->adm_head!=anchor->admin || sfs_survey_index_root(scan)!=anchor->index))
        why="SFS ownership withheld: root anchors and independently found metadata disagree.";
    else {
        sfs_survey_init(g);
        why=sfs_survey_graph(v,scan,page,g);
    }
    if(!why && !v->stopped) {
        SfsExtentSurvey *checked=(!anchor || g->admin)?
            sfs_survey_check_data(v,g,scan,page,anchor?anchor->extent:0):NULL;
        SfsExtentSurvey *old=((!checked || anchor) && !v->stopped && complete_read)?
            sfs_survey_old_leaves(v,g,scan,page):NULL;
        if(!v->stopped) {
            if(v->sfs_export) {
                if(!anchor || checked)
                    for(unsigned i=0;i<v->sfs_export_count && !v->stopped && !v->incomplete;++i)
                        sfs_survey_export_plan(v,g,old,page,&v->sfs_export[i]);
            } else {
                if(v->sfs_catalog && complete_read && (!anchor || checked))sfs_survey_catalog(v,g,old,page);
                if(!v->stopped)sfs_survey_manifest(v,g,page,checked,old,anchor!=NULL);
            }
        }
        sfs_extent_free(old);
        sfs_extent_free(checked);
    }
    sfs_survey_free(g);
    return why;
}

static void survey_sfs_partition(Vet *v,const SfsRootAnchor *anchor) {
    unsigned char *batch=malloc(512u*SFS_SURVEY_BATCH);
    if(!batch) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to survey SFS metadata.");
        return;
    }
    SfsSurvey scan={0};
    DollyChecksum crc;
    const int fingerprint=v->sfs_export || v->sfs_catalog;
    if(fingerprint)dolly_checksum_init(&crc);
    uint32_t examined=0,unreadable=0;
    v->stage=DOLLY_VET_SFS_SURVEY;
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,anchor?
         "One SFS root candidate; scanning to check its links independently.":
         "No usable SFS roots; scanning the partition.");
    for(uint32_t first=0;first<v->report.blocks && !v->stopped;) {
        uint32_t count=v->report.blocks-first;
        if(count>SFS_SURVEY_BATCH)count=SFS_SURVEY_BATCH;
        uint64_t offset=v->layout.start+(uint64_t)first*512u;
        DollyBlockReadResult r=counted_read(v,offset,batch,512u*count);
        if(v->stopped)break;
        if(r.status==DOLLY_BLOCK_OK && r.bytes_read==512u*count) {
            if(fingerprint)(void)dolly_checksum_update(&crc,batch,512u*count);
            for(uint32_t i=0;i<count;++i)sfs_survey_block(v,batch+512u*i,first+i,&scan);
            examined+=count;
        } else {
            /* Split a failed batch to recover evidence either side of an
             * unreadable sector. Never parse data from a short read. */
            if(v->sfs_export || (r.status!=DOLLY_BLOCK_EIO && r.status!=DOLLY_BLOCK_ESHORT &&
                                 r.status!=DOLLY_BLOCK_OK)) {
                emit(v,DOLLY_VET_LIMIT,first,"Cannot continue the SFS metadata survey.");
                break;
            }
            int fatal=0;
            for(uint32_t i=0;i<count;++i) {
                r=counted_read(v,offset+512u*i,batch,512u);
                if(v->stopped)break;
                if(r.status==DOLLY_BLOCK_OK) {
                    sfs_survey_block(v,batch,first+i,&scan);
                    ++examined;
                } else if(r.status==DOLLY_BLOCK_EIO || r.status==DOLLY_BLOCK_ESHORT)
                    ++unreadable;
                else {
                    emit(v,DOLLY_VET_LIMIT,first+i,"Cannot continue the SFS metadata survey.");
                    fatal=1;
                    break;
                }
            }
            if(fatal)break;
        }
        first+=count;
    }
    if(v->stopped){free(batch);return;}
    char line[70];
    for(unsigned i=0;i<SFS_SURVEY_TYPES;++i)if(scan.seen[i]) {
        snprintf(line,sizeof(line),"%s candidates: %lu%s.",sfs_survey_types[i].label,
                 (unsigned long)scan.seen[i],scan.seen[i]>SFS_SURVEY_LOG_PER_TYPE?" (first 8 listed)":"");
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    snprintf(line,sizeof(line),"SFS survey: %lu of %lu blocks read.",
             (unsigned long)examined,(unsigned long)v->report.blocks);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    if(unreadable) {
        snprintf(line,sizeof(line),"Unreadable blocks skipped: %lu.",(unsigned long)unreadable);
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
    }
    const int complete_read=!unreadable && (!fingerprint || crc.bytes==512u*(uint64_t)examined);
    if(fingerprint && complete_read && examined==v->report.blocks) {
        v->sfs_snapshot=dolly_checksum_final(&crc);
        for(unsigned i=0;i<v->sfs_export_count;++i)v->sfs_export[i].fingerprint=v->sfs_snapshot;
    }
    const char *finding=examined==v->report.blocks?sfs_survey_links(v,&scan,batch,complete_read,anchor):
        "SFS links not corroborated: partition survey incomplete.";
    free(batch);
    if(v->stopped)return;
    if(finding)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,finding);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Candidates may be old; no repair plan was made.");
}

/* A lone checksum-valid root is not the authority by itself. Require
 * a readable peer with identical structure despite its bad checksum.
 * The partition survey must independently corroborate every anchor. */
static int sfs_survey_one_root(Vet *v,uint32_t good,uint32_t other,SfsRootAnchor *anchor) {
    unsigned char roots[1024];
    unsigned char *p=roots,*q=roots+512u;
    const uint32_t type=v->layout.dos_type;
    const int sfs2=type==UINT32_C(0x53465302);
    const uint32_t blocks=v->report.blocks;
    const uint64_t start=v->layout.start,end=start+v->layout.length;
    if(!read_block(v,good,p) || !read_block(v,other,q) ||
       word(p,0)!=type || word(q,0)!=type || word(q,2)!=other ||
       !sfs_survey_header(p,good,sfs2) || sfs_survey_header(q,other,sfs2) ||
       p[12] || p[13]!=(sfs2?4u:3u) ||
       ((uint64_t)word(p,8)<<32|word(p,9))!=start ||
       ((uint64_t)word(p,10)<<32|word(p,11))!=end ||
       word(p,12)!=blocks || word(p,13)!=512u ||
       memcmp(p+12,q+12,2u) || memcmp(p+16,q+16,496u))return 0;
    const uint32_t fields[]={word(p,24),word(p,25),word(p,26),word(p,27),word(p,28)};
    for(unsigned i=0;i<5u;++i) {
        if(!fields[i] || fields[i]>=blocks-1u)return 0;
        for(unsigned j=0;j<i;++j)if(fields[i]==fields[j])return 0;
    }
    *anchor=(SfsRootAnchor){fields[0],fields[1],fields[2],fields[3],fields[4]};
    return 1;
}

/* Each chain is reached from an indexed directory record, not from a sector
 * signature. Native SFS may store zero rather than an owner-ID marker on
 * the first extent. In either form only one live object may claim the chain. */
static const char *sfs_live_extent_owners(SfsSurveyGraph *g,SfsExtentSurvey *es,unsigned *files) {
    for(unsigned i=0;i<g->count;++i) {
        const SfsSurveyEntry *entry=&g->entries[i];
        if(!entry->regular)continue;
        ++*files;
        if(!entry->file_key && !entry->file_blocks)continue;
        SfsSurveyExtent *e=sfs_survey_extent_at(es,entry->file_key,1);
        uint32_t previous=0;
        uint64_t blocks=0;
        while(e) {
            if(e->owner || ((e->previous!=previous) &&
               (blocks || e->previous!=(entry->id|SFS_SURVEY_FIRST_EXTENT)))) {
                es->conflict=1;
                return "duplicate extent claim or conflicting chain owner";
            }
            e->owner=entry->id;
            blocks+=e->blocks;
            if(!e->next)break;
            previous=e->first;
            e=sfs_survey_extent_at(es,e->next,1);
        }
        if(!e || blocks!=entry->file_blocks) {
            es->conflict=1;
            return "indexed extent chain disagrees with the file size or start block";
        }
    }
    for(unsigned i=0;i<es->used;++i)
        if(!es->items[i].owner)return "indexed extent has no corroborated live owner";
    return NULL;
}

static void sfs_live_mark(unsigned char *map,uint32_t base,uint32_t limit,
                          uint32_t first,uint32_t end) {
    if(end<=base || first>=base+limit || first>=end)return;
    uint32_t lo=first>base?first-base:0u,hi=end-base<limit?end-base:limit;
    while(lo<hi && lo%8u) {
        map[lo/8u]|=(unsigned char)(128u>>(lo%8u));
        ++lo;
    }
    if(hi-lo>=8u) {
        const uint32_t bytes=(hi-lo)/8u;
        memset(map+lo/8u,255,bytes);
        lo+=8u*bytes;
    }
    for(;lo<hi;++lo)map[lo/8u]|=(unsigned char)(128u>>(lo%8u));
}

enum { SFS_SIMULATION_MAP_PAGES=16 };
typedef struct SfsBitmapSimulation {
    DollyVetRootChecksumPlan *patches;
    unsigned count;
    int ready;
} SfsBitmapSimulation;

static int verify_sfs_bitmap_simulation(Vet *,const SfsBitmapSimulation *);

static void sfs_seal_simulated_page(unsigned char *p,unsigned sfs2) {
    set_sector_checksum(p,1u);
    set_word(p,1u,word(p,1u)-(sfs2?2u:1u));
}

static DollyVetRootChecksumPlan *sfs_simulation_slot(Vet *v,SfsBitmapSimulation *sim,
                                                   uint32_t block) {
    if(!sim->patches && !sim->count)
        sim->patches=malloc((SFS_SIMULATION_MAP_PAGES+1u)*sizeof(*sim->patches));
    if(!sim->patches || sim->count>=SFS_SIMULATION_MAP_PAGES+1u)return NULL;
    DollyVetRootChecksumPlan *p=&sim->patches[sim->count++];
    p->offset=v->layout.start+512u*(uint64_t)block;
    return p;
}

static int sfs_live_bitmap(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,unsigned char *page,
                            unsigned files,SfsBitmapSimulation *sim) {
    unsigned char known[SFS_SURVEY_MAP_BITS/8u];
    unsigned extent=0;
    uint32_t missing=0,unknown=0,changed_pages=0,observed_free=0;
    static const unsigned char bit_count[16]={0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
    for(uint32_t i=0;i<g->pages;++i) {
        if(!sfs_survey_load(v,g,page,g->map+i,SURVEY_BTMP)) {
            if(!v->stopped)emit(v,DOLLY_VET_LIMIT,g->map+i,"SFS allocation comparison could not read a valid bitmap page.");
            return 0;
        }
        const uint32_t base=i*SFS_SURVEY_MAP_BITS;
        const uint32_t remain=g->last+1u-base;
        const uint32_t limit=remain<SFS_SURVEY_MAP_BITS?remain:SFS_SURVEY_MAP_BITS;
        memset(known,0,sizeof(known));
        sfs_live_mark(known,base,limit,0,v->layout.reserved);
        sfs_live_mark(known,base,limit,g->map,g->map+g->pages);
        for(unsigned j=0;j<g->used;++j)
            sfs_live_mark(known,base,limit,g->refs[j],g->refs[j]+1u);
        for(unsigned j=0;j<g->admin->used;++j) {
            const uint32_t start=g->admin->region[j].base;
            sfs_live_mark(known,base,limit,start,start+SFS_SURVEY_ADMIN_SLOTS);
        }
        while(extent<es->used && es->items[extent].first+es->items[extent].blocks<=base)++extent;
        for(unsigned j=extent;j<es->used && es->items[j].first<base+limit;++j) {
            const SfsSurveyExtent *e=&es->items[j];
            sfs_live_mark(known,base,limit,e->first,e->first+e->blocks);
        }
        const uint32_t missing_before=missing;
        for(uint32_t byte=0;byte<(limit+7u)/8u;++byte) {
            const unsigned free_bits=page[12u+byte],expected=known[byte];
            const uint32_t left=limit-byte*8u;
            const unsigned mask=left<8u?(255u<<(8u-left))&255u:255u;
            const unsigned free_valid=free_bits&mask;
            observed_free+=bit_count[free_valid>>4]+bit_count[free_valid&15u];
            if(((free_bits^expected)&mask)==mask)continue;
            for(unsigned bit=0;bit<8u && byte*8u+bit<limit;++bit) {
                unsigned mask=128u>>bit;
                const uint32_t block=base+byte*8u+bit;
                if((free_bits&expected)&mask) {
                    if(missing++<8u)
                        emit(v,DOLLY_VET_ISSUE,block,"SFS ownership: live block marked free in the bitmap.");
                } else if(!((free_bits|expected)&mask)) {
                    if(unknown++<8u)
                        emit(v,DOLLY_VET_INFO,block,"SFS ownership: allocated block without a confirmed owner.");
                }
            }
        }
        if(missing!=missing_before) {
            if(++changed_pages<=SFS_SIMULATION_MAP_PAGES && sim->count==changed_pages-1u && !v->sfs_verify_only) {
                DollyVetRootChecksumPlan *p=sfs_simulation_slot(v,sim,g->map+i);
                if(p) {
                    memcpy(p->before,page,512u);
                    memcpy(p->after,page,512u);
                    for(unsigned k=0;k<sizeof(known);++k)
                        p->after[12u+k]&=(unsigned char)~known[k];
                    sfs_seal_simulated_page(p->after,g->sfs2);
                }
            }
        }
    }
    char line[116];
    snprintf(line,sizeof(line),"SFS ownership: files %u, extents %u; live marked free %lu, allocated without owner %lu.",
             files,es->used,(unsigned long)missing,(unsigned long)unknown);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    /* Nothing in this preview is a writable plan. Do not propose even
     * the known fixes if unknown allocations prevent a complete audit. */
    if(unknown) {
        if(missing)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
            "SFS bitmap preview withheld: allocated blocks lack a confirmed owner.");
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
            "SFS allocation ownership is incomplete. Unknown blocks were not assumed free.");
    } else if(missing && !v->incomplete && !v->sfs_verify_only) {
        if(!poll(v))return 0;
        const uint32_t projected=observed_free-missing;
        snprintf(line,sizeof(line),"SFS bitmap preview (no writes): blocks to mark used: %lu; bitmap pages affected: %lu.",
                 (unsigned long)missing,(unsigned long)changed_pages);
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        snprintf(line,sizeof(line),"SFS free blocks: bitmap %lu -> %lu; recorded %lu (%s).",
                 (unsigned long)observed_free,(unsigned long)projected,
                 (unsigned long)g->declared_free,
                 projected==g->declared_free?"keep count":"adjust count");
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        if(sim->count!=changed_pages) {
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
                "SFS simulation unavailable: changes exceed the 16-page limit or memory is unavailable.");
        } else if(projected!=g->declared_free) {
            const uint32_t block=g->scan->root_object;
            DollyVetRootChecksumPlan *p=sfs_simulation_slot(v,sim,block);
            if(p && sfs_survey_load(v,g,p->before,block,SURVEY_OBJC) &&
               word(p->before,(512u-28u)/4u)==g->declared_free) {
                memcpy(p->after,p->before,512u);
                set_word(p->after,(512u-28u)/4u,projected);
                sfs_seal_simulated_page(p->after,g->sfs2);
                sim->ready=1;
            } else if(!v->stopped)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
                "SFS simulation withheld: could not confirm the original free-block counter.");
        } else sim->ready=1;
    }
    return !unknown;
}

static int audit_sfs_live(Vet *v,const DollySfsRootAudit *r) {
    const size_t base=sizeof(SfsSurveyGraph)+sizeof(SfsExtentSurvey)+sizeof(SfsSurveyAdmin)
                       +512u*SFS_SURVEY_LEVELS;
    if(base>DOLLY_SFS_LIVE_BUDGET) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"SFS ownership workspace memory budget exhausted.");
        return 0;
    }
    SfsLiveWorkspace ws={base,NULL};
    SfsSurveyGraph *g=calloc(1,sizeof(*g));
    if(g)sfs_survey_init(g);
    SfsExtentSurvey *es=sfs_extent_new();
    unsigned char *scratch=malloc(512u*SFS_SURVEY_LEVELS);
    int completed=0;
    SfsBitmapSimulation sim={0};
    if(!g || !es || !scratch) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory for SFS ownership audit.");
        goto done;
    }
    SfsSurvey linked={.root_object=r->object,.bitmap_first=r->bitmap,.adm_head=r->admin,.adm_heads=1};
    linked.anchors[0].block=r->index;
    g->live_audit=1;
    g->ws=&ws;
    v->stage=DOLLY_VET_ENTRIES;
    const char *why=sfs_survey_graph(v,&linked,scratch,g);
    if(!why && !v->stopped)why=sfs_survey_extent_tree(v,g,NULL,es,scratch,r->extent,0,0,g->last);
    if(!why && !v->stopped)why=sfs_survey_extent_bounds(v,g,es,scratch);
    unsigned files=0;
    if(!why && !v->stopped)why=sfs_live_extent_owners(g,es,&files);
    if(!v->stopped) {
        if(why) {
            if(ws.failure)why=ws.failure;
            char line[116];
            size_t len=strlen(why);
            if(len && why[len-1u]=='.')--len;
            snprintf(line,sizeof(line),"SFS ownership %s: %.*s.",
                     es->conflict?"conflict":"not fully checked",(int)len,why);
            emit(v,es->conflict?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
        } else {
            v->stage=DOLLY_VET_BITMAP;
            completed=sfs_live_bitmap(v,g,es,scratch,files,&sim);
        }
    }
done:
    sfs_survey_free(g);sfs_extent_free(es);free(scratch);
    if(sim.ready && !v->incomplete && !v->stopped) {
        const int checked=verify_sfs_bitmap_simulation(v,&sim);
        if(checked && poll(v) && v->sfs_bitmap_copy) {
            v->sfs_bitmap_copy->patches=sim.patches;
            v->sfs_bitmap_copy->count=sim.count;
            sim.patches=NULL;
        }
        if(!v->stopped)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,checked?
            "SFS bitmap simulation: re-audit passed in memory; no writes.":
            "SFS bitmap simulation: re-audit not clean or source changed; no writes.");
    }
    free(sim.patches);
    return completed && !v->stopped;
}

static void audit_sfs(Vet *v) {
    DollyBlockSource *counted=NULL;
    DollySfsRootAudit checked;
    const DollyVetLayout *l=&v->layout;
    v->report.dos_type=l->dos_type;
    v->report.blocks=(uint32_t)(l->length/l->block_bytes);
    v->stage=DOLLY_VET_ROOT;
    if(dolly_block_open_backend(dolly_block_size(v->source),counted_read,leave_open,v,&counted)
            !=DOLLY_BLOCK_OK) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Cannot open the SFS audit reader.");
        return;
    }
    const char *error=dolly_sfs_audit_roots(counted,l->start,l->length,l->start,l->dos_type,
                                            l->block_bytes,&checked);
    dolly_block_close(counted);
    if(v->stopped)return;
    if(error){emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,error);return;}
    audit_sfs_root(v,0,checked.first,0);
    audit_sfs_root(v,checked.last_block,checked.last,1);
    if(checked.first==DOLLY_SFS_ROOT_CANDIDATE && checked.last==DOLLY_SFS_ROOT_CANDIDATE &&
       !checked.anchors_agree)
        emit(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,"Plausible SFS roots disagree; neither is selected.");
    if(checked.allocation_problem)
        emit(v,(v->last_read_status!=DOLLY_BLOCK_OK ||
                !strncmp(checked.allocation_problem,"Not enough memory",17u))?
             DOLLY_VET_LIMIT:DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,checked.allocation_problem);
    const int live=l->block_bytes==512u; /* audit_sfs is called only for SFS/0 and SFS/2 */
    if(checked.allocation_checked) {
        v->stage=DOLLY_VET_BITMAP;
        v->report.reached_end=!live;
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
            "Matching roots, clean transaction marker, root object and allocation bitmap checked.");
    }
    if(live && (checked.allocation_checked || checked.counter_mismatch) &&
       !v->stopped && !v->incomplete) {
        v->report.reached_end=audit_sfs_live(v,&checked);
    }
    if(v->sfs_verify_only || v->sfs_bitmap_copy)return; /* No historical evidence in a copy plan. */
    const int first_survives=checked.first==DOLLY_SFS_ROOT_CANDIDATE &&
        checked.last==DOLLY_SFS_ROOT_BAD_CHECKSUM;
    const int last_survives=checked.last==DOLLY_SFS_ROOT_CANDIDATE &&
        checked.first==DOLLY_SFS_ROOT_BAD_CHECKSUM;
    if(first_survives || last_survives) {
        SfsRootAnchor anchor;
        if(sfs_survey_one_root(v,first_survives?0u:checked.last_block,
                               first_survives?checked.last_block:0u,&anchor))
            survey_sfs_partition(v,&anchor);
    } else if(checked.first!=DOLLY_SFS_ROOT_CANDIDATE && checked.last!=DOLLY_SFS_ROOT_CANDIDATE &&
       checked.first!=DOLLY_SFS_ROOT_UNSUPPORTED_VERSION && checked.last!=DOLLY_SFS_ROOT_UNSUPPORTED_VERSION)
        survey_sfs_partition(v,NULL);
    if(!v->stopped)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "SFS: bounded metadata evidence only; file contents not checked.");
}

static int pfs_audit_type(uint32_t dos) {return dos==UINT32_C(0x50465303);}

static int pfs_audit_message(void *ctx,DollyPfsAuditLevel level,uint32_t block,const char *line) {
    Vet *v=ctx;
    if(v->stopped)return 0;
    if(level==DOLLY_PFS_AUDIT_BITMAP_PHASE)v->stage=DOLLY_VET_BITMAP;
    else if(level==DOLLY_PFS_AUDIT_ENTRIES_PHASE)v->stage=DOLLY_VET_ENTRIES;
    else if(level!=DOLLY_PFS_AUDIT_POLL)emit(v,level==DOLLY_PFS_AUDIT_ISSUE?DOLLY_VET_ISSUE:
                level==DOLLY_PFS_AUDIT_LIMIT?DOLLY_VET_LIMIT:DOLLY_VET_INFO,block,line);
    return poll(v);
}

static void audit_pfs_with_counter(Vet *v,DollyPfsCounterEvidence *counter) {
    DollyBlockSource *counted=NULL;
    const DollyVetLayout *l=&v->layout;
    v->report.dos_type=l->dos_type;
    v->report.blocks=(uint32_t)(l->length/512u);
    v->stage=DOLLY_VET_ROOT;
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "PFS/3: allocation, reachable owners and linked deleted entries; file contents not checked.");
    if(dolly_block_open_backend(dolly_block_size(v->source),counted_read,leave_open,v,&counted)
        !=DOLLY_BLOCK_OK) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Cannot open the PFS audit reader.");
        return;
    }
    v->report.reached_end=dolly_pfs3_audit_counter(counted,l->start,l->length,pfs_audit_message,v,counter);
    dolly_block_close(counted);
}

static void audit_pfs(Vet *v) {audit_pfs_with_counter(v,NULL);}

/* Shared geometry policy for RDB and direct device selections. In
 * particular, SFS permits PreAlloc=1, while PFS/3 requires exactly two
 * reserved blocks and no preallocation. */
static int filesystem_geometry(uint32_t type,uint32_t reserved,uint32_t preallocated,
                               uint32_t origin,uint64_t blocks) {
    if(ofsffs(type))return !preallocated && reserved>=2u && blocks>reserved;
    if(sfs_audit_type(type))return !origin && preallocated<=1u && blocks>=2u;
    if(pfs_audit_type(type))return !origin && !preallocated && reserved==2u && blocks>=4u;
    return 0;
}

static uint32_t filesystem_limit(uint32_t dos_type) {
    return pfs_audit_type(dos_type)?DOLLY_PFS_AUDIT_MAX_BLOCKS:BLOCK_LIMIT;
}

DollyVetReport dolly_vet_device_volume(DollyBlockSource *s,const DollyVetLayout *layout,
                                      uint32_t preallocated,const DollyVetHooks *hooks) {
    Vet v={.source=s,.hooks=hooks};
    const uint64_t size=dolly_block_size(s);
    if(!s || !layout || layout->block_bytes!=512u || layout->start%512u ||
       layout->length%512u || layout->start>size || layout->length>size-layout->start ||
       !filesystem_geometry(layout->dos_type,layout->reserved,preallocated,0,layout->length/512u)) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Unsupported direct filesystem geometry or DosType.");
    } else if(layout->length/512u>filesystem_limit(layout->dos_type)) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Selected volume exceeds its filesystem audit size limit.");
    } else {
        v.layout=*layout;
        if(sfs_audit_type(layout->dos_type))audit_sfs(&v);
        else if(pfs_audit_type(layout->dos_type))audit_pfs(&v);
        else audit(&v);
    }
    return finish(&v);
}


/* Reject ambiguous extents before offering any candidates. The strict parser
 * has already verified that start + length is within the source. */
static int rdb_unambiguous(const DollyRdb *rdb) {
    uint64_t earliest=UINT64_MAX, metadata_end=((uint64_t)rdb->header_block+1u)*512u;
    for(unsigned i=0;i<rdb->partition_count;++i) {
        const DollyPartition *p=&rdb->partitions[i];
        const uint64_t end=p->start_bytes+p->length_bytes;
        const uint64_t descriptor_end=((uint64_t)p->descriptor_block+1u)*512u;
        if(!p->low_cylinder || p->start_bytes<RDB_SCAN_LIMIT*512u)return 0;
        if(p->start_bytes<earliest)earliest=p->start_bytes;
        if(descriptor_end>metadata_end)metadata_end=descriptor_end;
        for(unsigned j=0;j<i;++j) {
            const DollyPartition *q=&rdb->partitions[j];
            if(p->start_bytes<q->start_bytes+q->length_bytes && q->start_bytes<end)return 0;
        }
    }
    return metadata_end<=earliest;
}

static int rdb_pick(Vet *v,uint64_t size,DollyVetPick pick,void *context) {
    DollyRdb *rdb=malloc(sizeof(*rdb));
    DollyBlockSource *counted=NULL;
    DollyVetPartition *choices=NULL;
    unsigned count=0,oversized=0;
    int selected=-1,ok=0;
    char message[100];
    if(!rdb || dolly_block_open_backend(size,counted_read,leave_open,v,&counted)!=DOLLY_BLOCK_OK) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory for the RDB metadata reader.");
        goto done;
    }
    DollyRdbStatus result=dolly_rdb_scan(counted,0,512u,RDB_SCAN_LIMIT,rdb);
    if(v->stopped)goto done;
    if(result!=DOLLY_RDB_OK) {
        if(result==DOLLY_RDB_OUT_OF_RANGE)
            snprintf(message,sizeof(message),"RDB points beyond the image; check truncation or damaged metadata.");
        else if(result==DOLLY_RDB_READ_ERROR) {
            /* The RDB parser groups source errors and scratch allocation
             * failure. Preserve a concrete source error when it attempted
             * a read; do not infer damaged on-disk metadata from it. */
            if(v->last_read_status==DOLLY_BLOCK_OK)
                snprintf(message,sizeof(message),"Could not initialize the RDB metadata reader.");
            else
                snprintf(message,sizeof(message),"Could not read RDB metadata: %s.",
                         dolly_block_status_name(v->last_read_status));
        } else snprintf(message,sizeof(message),"RDB scan failed: %s.",dolly_rdb_status_name(result));
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,message);
        goto done;
    }
    if(!rdb_unambiguous(rdb)) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"RDB has overlapping partitions or overlaps its metadata.");
        goto done;
    }
    if(!rdb->partition_count) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No partitions in the RDB image.");
        goto done;
    }
    if(rdb->partition_count>1u && !pick) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Select a partition before auditing this RDB image.");
        goto done;
    }
    choices=calloc(rdb->partition_count,sizeof(*choices));
    if(!choices) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Could not allocate the partition choices.");
        goto done;
    }
    for(unsigned i=0;i<rdb->partition_count;++i) {
        const DollyPartition *p=&rdb->partitions[i];
        if(!poll(v))goto done;
        if(p->block_size_longwords!=128u || p->sectors_per_block!=1u)continue;
        if((v->history_mode && !ofsffs(p->dos_type)) ||
           !filesystem_geometry(p->dos_type,p->reserved_blocks,p->preallocated_blocks,
                                p->sector_origin,p->length_bytes/512u))continue;
        const uint32_t limit=filesystem_limit(p->dos_type);
        if(p->length_bytes/512u>limit){++oversized;continue;}
        DollyVetPartition *c=&choices[count++];
        c->layout=(DollyVetLayout){p->start_bytes,p->length_bytes,512u,p->reserved_blocks,p->dos_type};
        c->number=i+1u;
        for(unsigned j=0;j<sizeof(c->name)-1u && p->name[j];++j) {
            unsigned char ch=(unsigned char)p->name[j];
            c->name[j]=(ch<32u || ch==127u || (ch>=128u && ch<160u))?'?':p->name[j];
        }
    }
    if(!count) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,oversized?
             "No eligible partition: candidate exceeds its filesystem audit size limit.":
             (v->history_mode?"No supported OFS/FFS partition in the RDB image.":
              "No supported OFS/FFS, SFS or PFS/3 partition in the RDB source."));
        goto done;
    }
    if(rdb->partition_count==1u && !v->sfs_export)selected=0;
    else {
        if(oversized)
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Partitions above their filesystem audit size limit are omitted.");
        if(count+oversized<rdb->partition_count)
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Unsupported RDB partitions are not offered.");
        selected=pick(context,choices,count);
        if(selected==-1){v->stopped=1;goto done;}
    }
    if(selected<0 || (unsigned)selected>=count) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid partition selection was returned.");
        goto done;
    }
    if(!poll(v))goto done;
    const DollyVetPartition *p=&choices[selected];
    v->layout=p->layout;v->partition_number=p->number;
    snprintf(message,sizeof(message),"RDB partition #%u %s (%s/%u).",
             p->number,p->name[0]?p->name:"(unnamed)",ofsffs(p->layout.dos_type)?"DOS":pfs_audit_type(p->layout.dos_type)?"PFS":"SFS",(unsigned)(p->layout.dos_type&255u));
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    ok=1;
done:
    if(counted)dolly_block_close(counted);
    free(choices);free(rdb);
    return ok;
}

static int prepare_image(Vet *v,DollyVetPick pick,void *context) {
    unsigned char first[512];
    const uint64_t size=dolly_block_size(v->source);
    if(!v->source) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid read-only source.");
        return 0;
    }
    if(!read_at(v,0,first,sizeof(first),DOLLY_VET_NO_BLOCK))return 0;
    if(ofsffs(word(first,0)))v->layout=(DollyVetLayout){0,size,512u,2u,word(first,0)};
    else if(!rdb_pick(v,size,pick,context))return 0;
    return !v->stopped;
}

static DollyVetReport vet_pick_catalog(DollyBlockSource *s,const DollyVetHooks *hooks,
                         DollyVetPick pick,void *context,DollyVetLayout *layout,DollyVetSfsCatalog *catalog) {
    Vet v={.source=s,.hooks=hooks,.sfs_catalog=catalog};
    if(catalog)memset(catalog,0,sizeof(*catalog));
    if(layout)memset(layout,0,sizeof(*layout));
    if(prepare_image(&v,pick,context)) {
        if(layout)*layout=v.layout;
        if(sfs_audit_type(v.layout.dos_type))audit_sfs(&v);
        else if(pfs_audit_type(v.layout.dos_type))audit_pfs(&v);
        else audit(&v);
    }
    if(catalog && (v.stopped || v.incomplete))catalog->count=0;
    return finish(&v);
}

DollyVetReport dolly_vet_image_pick_catalog(DollyBlockSource *s,const DollyVetHooks *hooks,
                         DollyVetPick pick,void *context,DollyVetLayout *layout,DollyVetSfsCatalog *catalog) {
    return vet_pick_catalog(s,hooks,pick,context,layout,catalog);
}

DollyVetReport dolly_vet_disk_pick_layout(DollyBlockSource *s,const DollyVetHooks *hooks,
                         DollyVetPick pick,void *context,DollyVetLayout *layout) {
    return vet_pick_catalog(s,hooks,pick,context,layout,NULL);
}

DollyVetReport dolly_vet_image_pick_layout(DollyBlockSource *s,const DollyVetHooks *hooks,
                                    DollyVetPick pick,void *context,DollyVetLayout *layout) {
    return dolly_vet_image_pick_catalog(s,hooks,pick,context,layout,NULL);
}

DollyVetReport dolly_vet_image_pick(DollyBlockSource *s,const DollyVetHooks *hooks,
                                   DollyVetPick pick,void *context) {
    return dolly_vet_image_pick_layout(s,hooks,pick,context,NULL);
}

static int sfs_export_pick(void *context,const DollyVetPartition *choices,unsigned count) {
    const DollyVetSfsExportRequest *request=context;
    for(unsigned i=0;i<count;++i)
        if(choices[i].number==request->partition && sfs_audit_type(choices[i].layout.dos_type))
            return (int)i;
    return (int)count;
}

static int sfs_export_scan(Vet *v,SfsExportPlan *p,unsigned count) {
    v->sfs_export=p;v->sfs_export_count=count;
    v->stage=DOLLY_VET_SOURCE;
    if(!prepare_image(v,sfs_export_pick,(void *)p->request) || !sfs_audit_type(v->layout.dos_type))
        return 0;
    audit_sfs(v);
    for(unsigned i=0;i<count;++i)if(!p[i].runs)return 0;
    return !v->stopped && !v->incomplete;
}

static int sfs_export_all_free(Vet *v,const SfsExportPlan *p) {
    unsigned char bitmap[512];
    uint32_t cached=UINT32_MAX;
    for(unsigned n=0;n<p->runs;++n) {
        const uint32_t last=p->range[n].first+p->range[n].blocks;
        for(uint32_t pos=p->range[n].first;pos<last;) {
            const uint32_t page=pos/SFS_SURVEY_MAP_BITS;
            uint32_t bit=pos%SFS_SURVEY_MAP_BITS;
            uint32_t count=SFS_SURVEY_MAP_BITS-bit;
            if(count>last-pos)count=last-pos;
            if(cached!=page) {
                const uint32_t b=p->bitmap+page;
                if(!read_block(v,b,bitmap) || word(bitmap,0)!=sfs_survey_types[SURVEY_BTMP].magic ||
                   !sfs_survey_header(bitmap,b,v->layout.dos_type==UINT32_C(0x53465302)))return 0;
                cached=page;
            }
            const uint32_t end=bit+count;
            for(;bit<end;++bit)
                if(!(bitmap[12u+bit/8u]&(128u>>(bit%8u))))return 0;
            pos+=count;
        }
    }
    return 1;
}

static int sfs_export_same_plan(const SfsExportPlan *a,const SfsExportPlan *b) {
    return a->fingerprint==b->fingerprint && a->size==b->size && a->bitmap==b->bitmap &&
           a->layout.start==b->layout.start && a->layout.length==b->layout.length &&
           a->layout.dos_type==b->layout.dos_type && a->runs==b->runs &&
           !memcmp(a->range,b->range,a->runs*sizeof(a->range[0]));
}

static int sfs_export_read_runs(Vet *v,const SfsExportPlan *p,unsigned char *buf,
                                 int (*stage)(void *,unsigned,const unsigned char *,uint32_t),
                                 void *context,unsigned index,uint32_t *fingerprint) {
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    uint64_t remaining=p->size;
    for(unsigned i=0;i<p->runs;++i) {
        uint32_t first=p->range[i].first,blocks=p->range[i].blocks;
        while(blocks) {
            const uint32_t n=blocks>SFS_SURVEY_BATCH?SFS_SURVEY_BATCH:blocks;
            const uint32_t bytes=n*512u;
            const uint32_t portion=remaining<bytes?(uint32_t)remaining:bytes;
            if(!portion || !read_at(v,p->layout.start+(uint64_t)first*512u,buf,bytes,first) ||
               !poll(v) || dolly_checksum_update(&crc,buf,portion)!=0)return 0;
            if(stage && !stage(context,index,buf,portion))return -1;
            remaining-=portion;
            first+=n;
            blocks-=n;
        }
    }
    *fingerprint=dolly_checksum_final(&crc);
    return remaining==0;
}

static DollyVetSfsExportResult sfs_export_checked(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsExportRequest *requests,const DollyVetSfsCandidate *const *expected,
    unsigned count,int (*stage)(void *,unsigned,const unsigned char *,uint32_t),void *context) {
    if(!source || !stage || !requests || !count || count>DOLLY_VET_SFS_CATALOG_MAX)
        return DOLLY_VET_SFS_EXPORT_REJECTED;
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsExportRequest *r=&requests[i];
        if(!r->partition || r->partition!=requests[0].partition || !r->container ||
           !r->name || !*r->name || strlen(r->name)>=512u ||
           (expected && expected[i]->snapshot!=expected[0]->snapshot))
            return DOLLY_VET_SFS_EXPORT_REJECTED;
        for(unsigned j=0;j<i;++j)
            if(r->container==requests[j].container && !strcmp(r->name,requests[j].name))
                return DOLLY_VET_SFS_EXPORT_REJECTED;
    }
    Vet v={.source=source,.hooks=hooks};
    SfsExportPlan *plans=calloc(2u*count,sizeof(*plans));
    unsigned char *buf=malloc(512u*SFS_SURVEY_BATCH);
    uint32_t copied_crc[DOLLY_VET_SFS_CATALOG_MAX];
    DollyVetSfsExportResult result=DOLLY_VET_SFS_EXPORT_REJECTED;
    if(!plans || !buf)goto done;
    SfsExportPlan *a=plans,*b=plans+count;
    for(unsigned i=0;i<count;++i)a[i].request=b[i].request=&requests[i];
    if(!sfs_export_scan(&v,a,count))goto done;
    for(unsigned i=0;i<count;++i)
        if((expected && (expected[i]->snapshot!=a[i].fingerprint || expected[i]->size!=a[i].size)) ||
           !sfs_export_all_free(&v,&a[i]))goto done;
    for(unsigned i=0;i<count;++i) {
        const int copied=sfs_export_read_runs(&v,&a[i],buf,stage,context,i,&copied_crc[i]);
        if(copied<0)result=DOLLY_VET_SFS_EXPORT_TARGET_ERROR;
        if(copied<=0)goto done;
    }
    /* Check every plan against the same second survey, then compare each
     * provisional payload with another source read before any publication. */
    if(!sfs_export_scan(&v,b,count))goto done;
    for(unsigned i=0;i<count;++i) {
        uint32_t check_crc;
        if(!sfs_export_same_plan(&a[i],&b[i]) || !sfs_export_all_free(&v,&b[i]) ||
           sfs_export_read_runs(&v,&b[i],buf,NULL,NULL,i,&check_crc)<=0 ||
           copied_crc[i]!=check_crc)goto done;
    }
    if(poll(&v))result=DOLLY_VET_SFS_EXPORT_UNVERIFIED;
done:
    if(v.stopped)result=DOLLY_VET_SFS_EXPORT_INTERRUPTED;
    free(buf);
    free(plans);
    return result;
}

typedef struct SfsSingleStage {
    int (*stage)(void *,const unsigned char *,uint32_t);
    void *context;
} SfsSingleStage;

static int sfs_stage_single(void *ctx,unsigned index,const unsigned char *data,uint32_t bytes) {
    SfsSingleStage *s=ctx;
    (void)index;
    return s->stage(s->context,data,bytes);
}

DollyVetSfsExportResult dolly_vet_sfs_export(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsExportRequest *request,int (*stage)(void *,const unsigned char *,uint32_t),
    void *context) {
    SfsSingleStage s={stage,context};
    return sfs_export_checked(source,hooks,request,NULL,1u,stage?sfs_stage_single:NULL,&s);
}

DollyVetSfsExportResult dolly_vet_sfs_export_batch(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsCandidate *const *items,unsigned count,
    int (*stage)(void *,unsigned,const unsigned char *,uint32_t),void *context) {
    DollyVetSfsExportRequest requests[DOLLY_VET_SFS_CATALOG_MAX];
    if(!items || !count || count>DOLLY_VET_SFS_CATALOG_MAX)return DOLLY_VET_SFS_EXPORT_REJECTED;
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsCandidate *c=items[i];
        if(!c || !memchr(c->name,0,sizeof(c->name)))return DOLLY_VET_SFS_EXPORT_REJECTED;
        requests[i]=(DollyVetSfsExportRequest){c->partition,c->container,c->name};
    }
    return sfs_export_checked(source,hooks,requests,items,count,stage,context);
}

DollyVetSfsExportResult dolly_vet_sfs_export_candidate(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsCandidate *candidate,int (*stage)(void *,const unsigned char *,uint32_t),
    void *context) {
    SfsSingleStage s={stage,context};
    return dolly_vet_sfs_export_batch(source,hooks,&candidate,1u,stage?sfs_stage_single:NULL,&s);
}

typedef struct DollyVetRepairOverlay {
    DollyBlockSource *source;
    const DollyVetRootChecksumPlan *patches;
    unsigned count;
    const DollyVetRootChecksumPlan *extra;
    int preimage;
    Vet *audit_parent; /* Optional read-only simulation: exact preimages and shared cancellation. */
} DollyVetRepairOverlay;

static DollyBlockReadResult repair_overlay_read(void *context,uint64_t offset,
                                          void *data,size_t bytes) {
    DollyVetRepairOverlay *o=context;
    DollyBlockReadResult r=o->audit_parent?counted_read(o->audit_parent,offset,data,bytes):
                                             dolly_block_read(o->source,offset,data,bytes);
    if(r.status==DOLLY_BLOCK_OK)for(unsigned i=0;i<o->count+(o->extra!=NULL);++i) {
        const DollyVetRootChecksumPlan *p=i==o->count?o->extra:&o->patches[i];
        if(offset>=p->offset+512u || p->offset>=offset+bytes)continue;
        const uint64_t first=offset>p->offset?offset:p->offset;
        const uint64_t end=offset+bytes<p->offset+512u?offset+bytes:p->offset+512u;
        if(o->audit_parent && memcmp((const unsigned char *)data+(size_t)(first-offset),
                                      p->before+(size_t)(first-p->offset),(size_t)(end-first)))
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        memcpy((unsigned char *)data+(size_t)(first-offset),
               (o->preimage?p->before:p->after)+(size_t)(first-p->offset),(size_t)(end-first));
    }
    return r;
}

static int verify_sfs_bitmap_simulation(Vet *v,const SfsBitmapSimulation *sim) {
    DollyVetRepairOverlay overlay={.source=v->source,.patches=sim->patches,
                                   .count=sim->count,.audit_parent=v};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(dolly_block_size(v->source),repair_overlay_read,leave_open,&overlay,&view)
         !=DOLLY_BLOCK_OK)return 0;
    Vet staged={.source=view,.layout=v->layout,.sfs_verify_only=1};
    audit_sfs(&staged);
    dolly_block_close(view);
    return staged.report.reached_end && !staged.report.issues && !staged.incomplete && !v->stopped;
}

static int clean_overlay(DollyBlockSource *source,const DollyVetLayout *layout,
         const DollyVetHooks *hooks,const DollyVetRootChecksumPlan *patches,unsigned count) {
    DollyVetRepairOverlay overlay={.source=source,.patches=patches,.count=count};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(dolly_block_size(source),repair_overlay_read,leave_open,&overlay,&view)
         !=DOLLY_BLOCK_OK)return 0;
    const DollyVetReport r=dolly_vet_volume(view,layout,hooks);
    dolly_block_close(view);
    return r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.issues==0u;
}

static void set_word(unsigned char *p,uint32_t index,uint32_t value) {
    for(unsigned i=0;i<4u;++i)p[4u*index+i]=(unsigned char)(value>>(24u-i*8u));
}

static int same_repair_layout(const DollyVetLayout *a,const DollyVetLayout *b) {
    return a->start==b->start && a->length==b->length && a->dos_type==b->dos_type &&
           a->block_bytes==b->block_bytes && a->reserved==b->reserved;
}

static int pick_repair_layout(void *context,const DollyVetPartition *choices,unsigned count) {
    for(unsigned i=0;i<count;++i)
        if(same_repair_layout(&choices[i].layout,context))return (int)i;
    return -1;
}

void dolly_vet_sfs_bitmap_copy_free(DollyVetSfsBitmapCopyPlan *plan) {
    if(!plan)return;
    free(plan->patches);
    memset(plan,0,sizeof(*plan));
}

int dolly_vet_plan_sfs_bitmap_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetSfsBitmapCopyPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !sfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || !size || size%512u || size>INT32_MAX)return 0;
    Vet v={.source=source,.hooks=hooks,.sfs_bitmap_copy=plan};
    if(!prepare_image(&v,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&v.layout,layout))return 0;
    audit_sfs(&v);
    if(v.report.reached_end && plan->count && !v.incomplete && poll(&v)) {
        unsigned char raw[512];
        for(unsigned i=0;i<plan->count;++i) {
            const DollyVetRootChecksumPlan *patch=&plan->patches[i];
            if(patch->offset%512u || patch->offset<layout->start ||
               patch->offset-layout->start>=layout->length ||
               !read_at(&v,patch->offset,raw,sizeof(raw),DOLLY_VET_NO_BLOCK) ||
               memcmp(raw,patch->before,sizeof(raw)))goto reject;
        }
        if(poll(&v))return 1;
    }
reject:
    dolly_vet_sfs_bitmap_copy_free(plan);
    return 0;
}

int dolly_vet_plan_pfs_counter_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !pfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || layout->reserved!=2u || size%512u ||
       size>DOLLY_VET_PFS_COPY_MAX_BYTES)return 0;
    Vet before={.source=source,.hooks=hooks};
    DollyPfsCounterEvidence evidence={0};
    const int selected=prepare_image(&before,pick_repair_layout,(void *)layout) &&
        same_repair_layout(&before.layout,layout);
    if(selected)audit_pfs_with_counter(&before,&evidence);
    const DollyVetReport old=finish(&before);
    if(!selected || !old.reached_end || old.outcome!=DOLLY_VET_FINDINGS || old.issues!=1u ||
       word(evidence.root,0)!=UINT32_C(0x50465301))return 0;
    if(evidence.has_stored_geometry) {
        const uint64_t cylinder=(uint64_t)evidence.stored_heads*evidence.stored_track;
        const uint64_t start_sector=layout->start/512u;
        if(!cylinder || start_sector%cylinder ||
           start_sector/cylinder!=evidence.stored_low_cyl)return 0;
    }
    plan->offset=layout->start+1024u;
    memcpy(plan->before,evidence.root,512u);
    memcpy(plan->after,evidence.root,512u);
    set_word(plan->after,17u,evidence.observed);

    DollyVetRepairOverlay overlay={.source=source,.patches=plan,.count=1u};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)==DOLLY_BLOCK_OK) {
        Vet staged={.source=view,.hooks=hooks,.layout=*layout};
        audit_pfs(&staged);
        const DollyVetReport verified=finish(&staged);
        dolly_block_close(view);
        unsigned char root[512];
        if(verified.outcome==DOLLY_VET_CHECKED && verified.reached_end && !verified.issues &&
           dolly_block_read(source,plan->offset,root,512u).status==DOLLY_BLOCK_OK &&
           !memcmp(root,plan->before,512u))return 1;
    }
    memset(plan,0,sizeof(*plan));
    return 0;
}

static void set_sector_checksum(unsigned char *p,unsigned field) {
    uint32_t sum=0;
    for(unsigned i=0;i<128u;++i)if(i!=field)sum+=word(p,i);
    set_word(p,field,0u-sum);
}

int dolly_vet_root_sector_offset(DollyBlockSource *source,const DollyVetLayout *layout,
                                 uint64_t *offset) {
    if(!source || !offset)return 0;
    const uint64_t size=dolly_block_size(source);
    if(!layout || layout->block_bytes!=512u || layout->start%512u ||
       layout->length%512u || layout->start>size || layout->length>size-layout->start ||
       layout->reserved<2u || layout->length/512u<=layout->reserved ||
       layout->length/512u>BLOCK_LIMIT)return 0;
    unsigned char boot[12];
    if(dolly_block_read(source,layout->start,boot,sizeof(boot)).status!=DOLLY_BLOCK_OK ||
       !ofsffs(word(boot,0)) || (layout->dos_type && layout->dos_type!=word(boot,0)))return 0;
    const uint32_t blocks=(uint32_t)(layout->length/512u);
    uint32_t root=word(boot,2u);
    if(!root)root=(blocks+layout->reserved-1u)/2u;
    if(root<layout->reserved || root>=blocks)return 0;
    *offset=layout->start+(uint64_t)root*512u;
    return 1;
}

int dolly_vet_repair_root_checksum(DollyBlockSource *source,const DollyVetLayout *layout,
                               const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    if(!dolly_vet_root_sector_offset(source,layout,&plan->offset))return 0;
    if(dolly_block_read(source,plan->offset,plan->before,512u).status!=DOLLY_BLOCK_OK ||
       word(plan->before,0)!=2u || word(plan->before,127u)!=1u ||
       word(plan->before,3u)!=72u || valid_checksum(plan->before,128u))goto reject;
    memcpy(plan->after,plan->before,512u);
    set_sector_checksum(plan->after,5u);
    if(clean_overlay(source,layout,hooks,plan,1u))return 1;
reject:
    memset(plan,0,sizeof(*plan));
    return 0;
}

int dolly_vet_plan_sfs_root_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !sfs_audit_type(layout->dos_type) ||
       layout->block_bytes!=512u || !layout->start || layout->start%512u ||
       layout->length%512u || layout->length<1024u || layout->length/512u>BLOCK_LIMIT ||
       layout->start>size || layout->length>size-layout->start || size>INT32_MAX)return 0;

    Vet v={.source=source,.hooks=hooks,.layout=*layout,.stage=DOLLY_VET_ROOT};
    const uint32_t type=layout->dos_type,last=(uint32_t)(layout->length/512u)-1u;
    const uint32_t bias=type==UINT32_C(0x53465302)?2u:1u;
    unsigned char *roots=malloc(1024u);
    DollyBlockSource *view=NULL;
    int ok=0;
    if(!roots)goto done;
    if(!read_block(&v,0,roots) || !read_block(&v,last,roots+512u))goto done;
    uint32_t sums[2]={bias,bias};
    for(unsigned i=0;i<128u;++i) {
        sums[0]+=word(roots,i);
        sums[1]+=word(roots+512u,i);
    }
    if((sums[0]==0u)==(sums[1]==0u))goto done; /* Require exactly one invalid checksum. */
    const unsigned broken=sums[0]?0u:1u;
    const unsigned char *bad=roots+512u*broken,*peer=roots+512u*(1u-broken);
    /* Match all non-derivable contents to the surviving anchor, allowing
     * independent sequence fields (bytes 14..15). Never rewrite them. */
    if(memcmp(bad+12,peer+12,2u) || memcmp(bad+16,peer+16,16u) ||
       memcmp(bad+56,peer+56,456u))goto done;
    plan->offset=layout->start+(broken?layout->length-512u:0u);
    memcpy(plan->before,bad,512u);
    memcpy(plan->after,bad,512u);
    set_word(plan->after,0,type);
    set_word(plan->after,2,broken?last:0u);
    const uint64_t end=layout->start+layout->length;
    set_word(plan->after,8,(uint32_t)(layout->start>>32));
    set_word(plan->after,9,(uint32_t)layout->start);
    set_word(plan->after,10,(uint32_t)(end>>32));
    set_word(plan->after,11,(uint32_t)end);
    set_word(plan->after,12,last+1u);
    set_word(plan->after,13,512u);
    set_sector_checksum(plan->after,1u);
    set_word(plan->after,1,word(plan->after,1u)-bias);

    DollyVetRepairOverlay overlay={.source=source,.patches=plan,.count=1u};
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)
         !=DOLLY_BLOCK_OK)goto done;
    Vet staged={.source=view,.hooks=hooks,.layout=*layout};
    audit_sfs(&staged);
    DollyVetReport result=finish(&staged);
    if(result.outcome!=DOLLY_VET_CHECKED || !result.reached_end || result.issues)goto done;

    /* Additional independent evidence at the referenced administrative,
     * extent-index and object-index anchors. The staged audit checked
     * that these do not overlap and that the allocation map owns them. */
    const uint32_t ids[]={UINT32_C(0x41444d43),UINT32_C(0x424e4443),UINT32_C(0x4e444320)};
    const unsigned fields[]={25,27,28};
    for(unsigned a=0;a<3u;++a) {
        const uint32_t block=word(peer,fields[a]);
        if(!block || block>=last || !read_block(&v,block,roots+512u*broken))goto done;
        const unsigned char *metadata=roots+512u*broken;
        uint32_t sum=bias;
        for(unsigned j=0;j<128u;++j)sum+=word(metadata,j);
        if(sum || word(metadata,0)!=ids[a] || word(metadata,2)!=block)goto done;
    }
    ok=poll(&v);
done:
    dolly_block_close(view);
    free(roots);
    if(!ok)memset(plan,0,sizeof(*plan));
    return ok;
}

int dolly_vet_plan_comment_detach(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *patch,DollyVetCommentDetach *comment) {
    if(!patch || !comment)return 0;
    memset(patch,0,sizeof(*patch));
    memset(comment,0,sizeof(*comment));
    if(!source || !layout || layout->block_bytes!=512u || layout->dos_type!=DOS0+7u)return 0;
    Vet v={.source=source,.hooks=hooks,.layout=*layout,
           .comment_patch=patch,.comment_detach=comment};
    audit(&v);
    DollyVetReport r=finish(&v);
    if(comment->block && r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues) {
        unsigned char live[512];
        /* Don't propose a stale header if it changed during the walk. */
        if(dolly_block_read(source,patch->offset,live,sizeof(live)).status==DOLLY_BLOCK_OK &&
           !memcmp(live,patch->before,sizeof(live))) {
            memcpy(patch->after,patch->before,512u);
            set_word(patch->after,110u,0); /* external comment pointer */
            set_sector_checksum(patch->after,5u);
            if(clean_overlay(source,layout,hooks,patch,1u))return 1;
        }
    }
    memset(patch,0,sizeof(*patch));
    memset(comment,0,sizeof(*comment));
    return 0;
}

void dolly_vet_cache_plan_free(DollyVetCachePlan *p) {
    if(p){free(p->patches);memset(p,0,sizeof(*p));}
}

int dolly_vet_plan_cache_rebuild(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetCachePlan *p) {
    if(!p || p->patches)return 0;
    memset(p,0,sizeof(*p));
    if(!source || !layout || layout->block_bytes!=512u || layout->dos_type!=DOS0+5u)return 0;
    Vet initial={.source=source,.hooks=hooks,.layout=*layout,.bad_cache_owner=&p->directory};
    audit(&initial);
    DollyVetReport old=finish(&initial);
    if(!p->directory || old.outcome!=DOLLY_VET_FINDINGS || old.issues!=1u)goto refuse;
    p->patches=calloc(CACHE_REPAIR_MAX_BLOCKS,sizeof(*p->patches));
    if(!p->patches)goto refuse;
    Vet trial={.source=source,.hooks=hooks,.layout=*layout,.cache_rebuild=p};
    audit(&trial);
    DollyVetReport checked=finish(&trial);
    if(!p->count || checked.outcome!=DOLLY_VET_CHECKED || !checked.reached_end)goto refuse;
    if(clean_overlay(source,layout,hooks,p->patches,p->count))return 1;
refuse:
    dolly_vet_cache_plan_free(p);
    return 0;
}

void dolly_vet_bitmap_plan_free(DollyVetBitmapPlan *p) {
    if(p){free(p->patches);memset(p,0,sizeof(*p));}
}

int dolly_vet_bitmap_plan(DollyBlockSource *source,const DollyVetLayout *layout,
                         const DollyVetHooks *hooks,DollyVetBitmapPlan *p) {
    if(!p || !layout || !source || p->patches)return 0;
    memset(p,0,sizeof(*p));
    unsigned char root_snapshot[512];
    Vet v={.source=source,.hooks=hooks,.layout=*layout,.bitmap_plan_mode=1,
           .bitmap_root_snapshot=root_snapshot};
    audit(&v);
    int ok=0;
    if(!v.report.reached_end || v.report.issues || v.incomplete || v.stopped)goto done;
    p->patches=calloc(v.pages_count+1u,sizeof(*p->patches));
    if(!p->patches)goto done;
    const uint32_t coverage=127u*32u;
    const int reclaim=v.report.dos_type<=DOS0+1u;
    v.stage=DOLLY_VET_BITMAP;
    for(uint32_t page=0;page<v.pages_count;++page) {
        DollyVetRootChecksumPlan *patch=&p->patches[p->count];
        patch->offset=layout->start+(uint64_t)v.pages[page]*512u;
        if(!read_block(&v,v.pages[page],patch->before))goto done;
        if(!valid_checksum(patch->before,128u))p->invalid_bitmap=1;
        memcpy(patch->after,patch->before,512u);
        for(uint32_t i=0;i<coverage;i+=32u) {
            uint32_t field=1u+i/32u, bits=word(patch->before,field);
            uint32_t b=layout->reserved+page*coverage+i;
            if((i&511u)==0u && !poll(&v))goto done;
            /* Preserve tail bits outside the valid volume exactly; the
             * bitmap page can describe more blocks than the volume has. */
            for(unsigned k=0;k<32u && b<v.report.blocks;++k,++b) {
                uint32_t bit=UINT32_C(1)<<k;
                const int claimed=(v.claimed[b/8u]>>(b%8u))&1u;
                if(claimed && (bits&bit)){bits&=~bit;++p->newly_used;}
                else if(reclaim && !claimed && !(bits&bit)){bits|=bit;++p->newly_free;}
            }
            set_word(patch->after,field,bits);
        }
        set_sector_checksum(patch->after,0u);
        if(memcmp(patch->before,patch->after,512u))++p->count;
    }
    DollyVetRootChecksumPlan *root=&p->patches[p->count];
    root->offset=layout->start+(uint64_t)v.root*512u;
    if(!read_block(&v,v.root,root->before) || memcmp(root->before,root_snapshot,512u))goto done;
    const uint32_t flag=word(root->before,78u);
    if(flag==0u) {
        p->invalid_bitmap=1;
        memcpy(root->after,root->before,512u);
        set_word(root->after,78u,UINT32_MAX);
        set_sector_checksum(root->after,5u);
        ++p->count;
    } else if(flag!=UINT32_MAX)goto done;
    ok=poll(&v) && clean_overlay(source,layout,hooks,p->patches,p->count);
done:
    (void)finish(&v);
    if(!ok || v.stopped)dolly_vet_bitmap_plan_free(p);
    return ok && !v.stopped;
}

typedef struct VetCopyPoll {
    const DollyVetHooks *outer;
    int stopped;
} VetCopyPoll;

static int ffs_copy_poll(void *context,DollyVetStage stage,uint64_t bytes) {
    VetCopyPoll *p=context;
    if(!p->stopped && p->outer && p->outer->poll &&
       !p->outer->poll(p->outer->context,stage,bytes))p->stopped=1;
    return !p->stopped;
}

DollyVetFfsCopyKind dolly_vet_plan_ffs_copy(DollyBlockSource *source,
    const DollyVetLayout *layout,const DollyVetHooks *hooks,
    DollyVetRootChecksumPlan *single,DollyVetBitmapPlan *bitmap,
    DollyVetCachePlan *cache,DollyVetCommentDetach *comment) {
    if(!source || !layout || (layout->dos_type>>8)!=(DOS0>>8) ||
       layout->block_bytes!=512u || !single || !bitmap || !cache || !comment)
        return DOLLY_VET_FFS_COPY_NONE;
    VetCopyPoll poll_guard={hooks,0};
    const DollyVetHooks check={&poll_guard,ffs_copy_poll,NULL};
    if(dolly_vet_repair_root_checksum(source,layout,&check,single) && !poll_guard.stopped)
        return DOLLY_VET_FFS_COPY_ROOT;
    if(!poll_guard.stopped && dolly_vet_bitmap_plan(source,layout,&check,bitmap) &&
       !poll_guard.stopped && bitmap->count && (bitmap->invalid_bitmap || bitmap->newly_used))
        return DOLLY_VET_FFS_COPY_BITMAP;
    dolly_vet_bitmap_plan_free(bitmap);
    if(!poll_guard.stopped && dolly_vet_plan_cache_rebuild(source,layout,&check,cache) &&
       !poll_guard.stopped)return DOLLY_VET_FFS_COPY_CACHE;
    dolly_vet_cache_plan_free(cache);
    if(!poll_guard.stopped && dolly_vet_plan_comment_detach(source,layout,&check,single,comment) &&
       !poll_guard.stopped)return DOLLY_VET_FFS_COPY_COMMENT;
    return DOLLY_VET_FFS_COPY_NONE;
}

static int valid_sector_plan(const DollyVetRootChecksumPlan *p) {
    return p && p->offset && !(p->offset%512u) &&
        !memcmp(p->before,p->after,20u) &&
        !memcmp(p->before+24u,p->after+24u,488u) &&
        word(p->after,0)==2u && word(p->after,3u)==72u &&
        word(p->after,127u)==1u && !valid_checksum(p->before,128u) &&
        valid_checksum(p->after,128u);
}

static int valid_journal(const DollyVetJournal *j) {
    return j && valid_sector_plan(&j->plan) && j->endpoint[0] &&
        memchr(j->endpoint,0,sizeof(j->endpoint)) && j->layout.block_bytes==512u &&
        !(j->disk_bytes%512u) && !(j->layout.start%512u) &&
        !(j->layout.length%512u) && j->layout.start>=512u &&
        j->layout.start<=j->disk_bytes && j->layout.length<=j->disk_bytes-j->layout.start &&
        j->layout.reserved>=2u && j->layout.reserved<j->layout.length/512u &&
        ofsffs(j->layout.dos_type) && j->plan.offset>=j->layout.start+
            (uint64_t)j->layout.reserved*512u &&
        j->plan.offset<j->layout.start+j->layout.length;
}

static void journal_put(unsigned char *p,unsigned index,uint32_t n) {
    for(unsigned i=0;i<4u;++i)p[4u*index+i]=(unsigned char)(n>>(24u-i*8u));
}

int dolly_vet_journal_encode(const DollyVetJournal *j,void *data,size_t bytes) {
    if(!data || bytes!=DOLLY_VET_JOURNAL_BYTES || !valid_journal(j))return 0;
    unsigned char *p=data;
    memset(p,0,bytes);
    memcpy(p,"DVB2",4u);
    journal_put(p,1,j->disk_bytes);
    journal_put(p,2,j->disk_crc);
    journal_put(p,3,j->map_crc);
    journal_put(p,4,(uint32_t)j->layout.start);
    journal_put(p,5,(uint32_t)j->layout.length);
    journal_put(p,6,j->layout.reserved);
    journal_put(p,7,j->layout.dos_type);
    journal_put(p,8,(uint32_t)j->plan.offset);
    memcpy(p+40u,j->endpoint,strlen(j->endpoint)+1u);
    memcpy(p+512u,j->plan.before,512u);
    memcpy(p+1024u,j->plan.after,512u);
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,bytes))return 0;
    journal_put(p,9,dolly_checksum_final(&crc));
    return 1;
}

int dolly_vet_journal_decode(const void *data,size_t bytes,DollyVetJournal *j) {
    if(!data || !j || bytes!=DOLLY_VET_JOURNAL_BYTES)return 0;
    const unsigned char *p=data;
    if(memcmp(p,"DVB2",4u))return 0;
    DollyChecksum crc;
    const unsigned char zero[4]={0};
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,36u) || dolly_checksum_update(&crc,zero,4u) ||
       dolly_checksum_update(&crc,p+40u,bytes-40u) || dolly_checksum_final(&crc)!=word(p,9))
        return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=word(p,1);j->disk_crc=word(p,2);j->map_crc=word(p,3);
    j->layout=(DollyVetLayout){word(p,4),word(p,5),512u,word(p,6),word(p,7)};
    j->plan.offset=word(p,8);
    memcpy(j->endpoint,p+40u,sizeof(j->endpoint));
    memcpy(j->plan.before,p+512u,512u);
    memcpy(j->plan.after,p+1024u,512u);
    return valid_journal(j);
}

/* Compute the original disk CRC with the saved preimage substituted only
 * after verifying the complete live sector matches the expected version. */
int dolly_vet_journal_disk_crc(DollyBlockSource *source,const DollyVetRootChecksumPlan *plan,
     int undo,int (*keep_going)(void *,uint64_t),void *context,uint32_t *hash) {
    const uint64_t size=dolly_block_size(source);
    if(!source || !hash || !valid_sector_plan(plan) || size%512u ||
       plan->offset>=size)return 0;
    const size_t batch=16384u;
    unsigned char *buf=malloc(batch);
    if(!buf)return 0;
    int ok=0;
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    for(uint64_t off=0;off<size;) {
        const size_t n=size-off<batch?(size_t)(size-off):batch;
        if((keep_going && !keep_going(context,off)) ||
           dolly_block_read(source,off,buf,n).status!=DOLLY_BLOCK_OK)goto done;
        if(plan->offset>=off && plan->offset<off+n) {
            unsigned char *sector=buf+(size_t)(plan->offset-off);
            if(memcmp(sector,undo?plan->after:plan->before,512u))goto done;
            if(undo)memcpy(sector,plan->before,512u);
        }
        if(dolly_checksum_update(&crc,buf,n))goto done;
        off+=n;
    }
    if(keep_going && !keep_going(context,size))goto done;
    *hash=dolly_checksum_final(&crc);
    ok=1;
done:
    free(buf);
    return ok;
}

DollyVetSectorResult dolly_vet_root_sector_write(const DollyVetRootChecksumPlan *plan,
                     const DollyVetSectorIO *io,int backup_verified,int undo) {
    unsigned char actual[512];
    if(!backup_verified || !valid_sector_plan(plan) || !io || !io->idle ||
       !io->flush || !io->read || !io->write)return DOLLY_VET_SECTOR_REFUSED;
    const unsigned char *expected=undo?plan->after:plan->before;
    const unsigned char *replacement=undo?plan->before:plan->after;
    for(size_t i=0;i<sizeof(actual);++i)actual[i]=(unsigned char)~expected[i];
    if(!io->idle(io->context) || !io->flush(io->context) ||
       !io->read(io->context,plan->offset,actual,sizeof(actual)) ||
       memcmp(actual,expected,sizeof(actual)) || !io->idle(io->context))
        return DOLLY_VET_SECTOR_REFUSED;
    if(!io->write(io->context,plan->offset,replacement,sizeof(actual)) ||
       !io->idle(io->context) || !io->flush(io->context))
        return DOLLY_VET_SECTOR_UNCERTAIN;
    for(size_t i=0;i<sizeof(actual);++i)actual[i]=(unsigned char)~replacement[i];
    return io->read(io->context,plan->offset,actual,sizeof(actual)) &&
           !memcmp(actual,replacement,sizeof(actual)) && io->idle(io->context)?
           DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
}

static void bitmap_root_version(const DollyVetBitmapJournal *j,unsigned char *p,uint32_t flag) {
    memcpy(p,j->root.before,512u);
    set_word(p,78u,flag);
    set_sector_checksum(p,5u);
}

static int bitmap_at(const DollyVetBitmapJournal *j,uint64_t off) {
    return !(off%512u) && off>=j->layout.start+(uint64_t)j->layout.reserved*512u &&
           off<j->layout.start+j->layout.length;
}

static int valid_metadata_pages(const DollyVetBitmapJournal *j) {
    if(!j->count || word(j->root.before,78u)!=UINT32_MAX)return 0;
    const int cache=j->kind==DOLLY_VET_JOURNAL_CACHE;
    if(cache) {
        if(j->layout.dos_type!=DOS0+5u || j->count>CACHE_REPAIR_MAX_BLOCKS)return 0;
    } else if(j->kind!=DOLLY_VET_JOURNAL_COMMENT ||
              j->layout.dos_type!=DOS0+7u || j->count!=1u)return 0;
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        if(!bitmap_at(j,p->offset) || p->offset==j->root.offset ||
           !memcmp(p->before,p->after,512u) || !valid_checksum(p->after,128u))return 0;
        for(unsigned k=0;k<i;++k)if(j->page[k].offset==p->offset)return 0;
        const uint32_t key=(uint32_t)((p->offset-j->layout.start)/512u);
        if(word(p->before,1u)!=key || word(p->after,1u)!=key)return 0;
        if(cache) {
            if(word(p->before,0)!=33u || memcmp(p->before,p->after,12u) ||
               word(p->before,4u)!=word(p->after,4u))return 0;
        } else {
            const uint32_t type=word(p->before,127u);
            if(word(p->before,0)!=2u || (type!=2u && type!=UINT32_MAX-2u) ||
               !valid_checksum(p->before,128u) || !word(p->before,110u) ||
               word(p->after,110u))return 0;
            for(unsigned k=0;k<128u;++k)
                if(k!=5u && k!=110u && word(p->before,k)!=word(p->after,k))return 0;
        }
    }
    return 1;
}

static int special_journal_kind(uint32_t kind) {
    return kind==DOLLY_VET_JOURNAL_SFS_ROOT || kind==DOLLY_VET_JOURNAL_SFS_BITMAP ||
           kind==DOLLY_VET_JOURNAL_PFS_COUNTER;
}

static int valid_special_journal(const DollyVetBitmapJournal *j) {
    const uint64_t start=j->layout.start,end=start+j->layout.length;
    const uint32_t type=j->layout.dos_type;
    if(j->kind==DOLLY_VET_JOURNAL_PFS_COUNTER) {
        if(j->count || !pfs_audit_type(type) || j->layout.reserved!=2u ||
           j->layout.length/512u<4u || j->root.offset!=start+1024u)return 0;
    } else {
        if(!sfs_audit_type(type) || j->disk_bytes>INT32_MAX ||
           j->layout.length/512u<2u || j->layout.length/512u>BLOCK_LIMIT)return 0;
        if(j->kind==DOLLY_VET_JOURNAL_SFS_ROOT &&
           (j->count || (j->root.offset!=start && j->root.offset!=end-512u)))return 0;
        if(j->kind==DOLLY_VET_JOURNAL_SFS_BITMAP &&
           j->count>SFS_SIMULATION_MAP_PAGES)return 0;
    }
    for(unsigned i=0;i<=j->count;++i) {
        const DollyVetRootChecksumPlan *p=i==j->count?&j->root:&j->page[i];
        if(p->offset%512u || p->offset<start || p->offset>=end ||
           !memcmp(p->before,p->after,512u))return 0;
        for(unsigned k=0;k<i;++k)
            if(j->page[k].offset==p->offset)return 0;
    }
    return 1;
}

static int valid_bitmap_journal(const DollyVetBitmapJournal *j) {
    if(!j || !j->endpoint[0] || !memchr(j->endpoint,0,sizeof(j->endpoint)) ||
       !j->disk_bytes || j->disk_bytes%512u || j->layout.start%512u ||
       j->layout.length%512u || j->layout.start<512u || j->layout.start>=j->disk_bytes ||
       j->layout.length>j->disk_bytes-j->layout.start || j->layout.block_bytes!=512u ||
       j->count>DOLLY_VET_BITMAP_MAX_PAGES)return 0;
    if(special_journal_kind((uint32_t)j->kind))return valid_special_journal(j);
    if(j->layout.reserved<2u || j->layout.reserved>=j->layout.length/512u ||
       !bitmap_repair_type(j->layout.dos_type) || !bitmap_at(j,j->root.offset))return 0;
    const unsigned char *root=j->root.before;
    const uint32_t flag=word(root,78u);
    if((!j->count && flag==UINT32_MAX) || (flag && flag!=UINT32_MAX) ||
       word(root,0)!=2u || word(root,3u)!=72u || word(root,127u)!=1u ||
       !valid_checksum(root,128u))return 0;
    unsigned char final[512];
    bitmap_root_version(j,final,UINT32_MAX);
    if(memcmp(final,j->root.after,512u))return 0;
    if(j->kind!=DOLLY_VET_JOURNAL_BITMAP)return valid_metadata_pages(j);
    if(word(root,104u))return 0;
    const uint32_t blocks=(uint32_t)(j->layout.length/512u),coverage=127u*32u;
    const uint32_t pages=(blocks-j->layout.reserved-1u)/coverage+1u;
    if(pages>DOLLY_VET_BITMAP_MAX_PAGES || j->count>pages)return 0;
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        if(!bitmap_at(j,p->offset) || p->offset==j->root.offset ||
           !memcmp(p->before,p->after,512u) || !valid_checksum(p->after,128u))return 0;
        if(j->layout.dos_type>DOS0+1u) {
            /* The forward repair must not introduce free bits. Restore
             * still uses the original page verbatim, including damage. */
            for(unsigned w=1u;w<128u;++w)
                if(word(p->after,w)&~word(p->before,w))return 0;
        }
        for(unsigned k=0;k<i;++k)if(j->page[k].offset==p->offset)return 0;
        unsigned k=0;
        while(k<pages && j->layout.start+(uint64_t)word(root,79u+k)*512u!=p->offset)++k;
        if(k==pages)return 0;
    }
    return 1;
}

int dolly_vet_bitmap_journal_build(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetBitmapPlan *plan,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j) {
    const uint64_t size=dolly_block_size(s);
    uint64_t root;
    if(!s || !layout || !j || !plan || !plan->patches || !plan->count ||
       plan->count>DOLLY_VET_BITMAP_MAX_PAGES+1u ||
       size>UINT32_MAX || !endpoint || strlen(endpoint)>=sizeof(j->endpoint) ||
       !dolly_vet_root_sector_offset(s,layout,&root))return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
    strcpy(j->endpoint,endpoint);
    j->root.offset=root;
    if(dolly_block_read(s,root,j->root.before,512u).status!=DOLLY_BLOCK_OK)return 0;
    bitmap_root_version(j,j->root.after,UINT32_MAX);
    int had_root=0;
    for(unsigned i=0;i<plan->count;++i) {
        const DollyVetRootChecksumPlan *p=&plan->patches[i];
        if(p->offset==root) {
            if(had_root++ || memcmp(p->before,j->root.before,512u) ||
               memcmp(p->after,j->root.after,512u))return 0;
        } else {
            if(j->count>=DOLLY_VET_BITMAP_MAX_PAGES)return 0;
            j->page[j->count++]=*p;
        }
    }
    return had_root==(word(j->root.before,78u)==0) && valid_bitmap_journal(j);
}

int dolly_vet_metadata_journal_plan(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j,
    DollyVetCommentDetach *comment) {
    const uint64_t size=dolly_block_size(s);
    uint64_t root;
    if(comment)memset(comment,0,sizeof(*comment));
    if(!s || !layout || !j || !endpoint || strlen(endpoint)>=sizeof(j->endpoint) ||
       (layout->dos_type!=DOS0+5u && layout->dos_type!=DOS0+7u) ||
       size>UINT32_MAX || !dolly_vet_root_sector_offset(s,layout,&root))return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
    strcpy(j->endpoint,endpoint);
    j->root.offset=root;
    if(dolly_block_read(s,root,j->root.before,512u).status!=DOLLY_BLOCK_OK ||
       word(j->root.before,78u)!=UINT32_MAX)return 0;
    bitmap_root_version(j,j->root.after,UINT32_MAX);
    if(layout->dos_type==DOS0+5u) {
        DollyVetCachePlan cache={0};
        if(!dolly_vet_plan_cache_rebuild(s,layout,hooks,&cache))return 0;
        j->count=cache.count;j->kind=DOLLY_VET_JOURNAL_CACHE;
        memcpy(j->page,cache.patches,j->count*sizeof(*j->page));
        dolly_vet_cache_plan_free(&cache);
    } else {
        DollyVetCommentDetach c;
        if(!dolly_vet_plan_comment_detach(s,layout,hooks,&j->page[0],&c))return 0;
        j->count=1;j->kind=DOLLY_VET_JOURNAL_COMMENT;
        if(comment)*comment=c;
    }
    return valid_bitmap_journal(j);
}

int dolly_vet_special_journal_plan(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j) {
    const uint64_t size=dolly_block_size(s);
    if(!j)return 0;
    memset(j,0,sizeof(*j));
    if(!s || !layout || !endpoint || !*endpoint || strlen(endpoint)>=sizeof(j->endpoint) ||
       size>UINT32_MAX || (size%512u) || layout->block_bytes!=512u ||
       !(sfs_audit_type(layout->dos_type) || pfs_audit_type(layout->dos_type)))return 0;
    VetCopyPoll guard={hooks,0};
    const DollyVetHooks check={&guard,ffs_copy_poll,NULL};
    Vet v={.source=s,.hooks=&check};
    if(!prepare_image(&v,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&v.layout,layout))return 0;
    j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
    strcpy(j->endpoint,endpoint);
    if(pfs_audit_type(layout->dos_type)) {
        j->kind=DOLLY_VET_JOURNAL_PFS_COUNTER;
        if(!dolly_vet_plan_pfs_counter_copy(s,layout,&check,&j->root))goto reject;
    } else {
        DollyVetSfsBitmapCopyPlan plan={0};
        if(dolly_vet_plan_sfs_bitmap_copy(s,layout,&check,&plan)) {
            j->kind=DOLLY_VET_JOURNAL_SFS_BITMAP;
            j->count=plan.count-1u;
            if(j->count>DOLLY_VET_BITMAP_MAX_PAGES) {
                dolly_vet_sfs_bitmap_copy_free(&plan);
                goto reject;
            }
            j->root=plan.patches[j->count];
            memcpy(j->page,plan.patches,j->count*sizeof(*j->page));
            dolly_vet_sfs_bitmap_copy_free(&plan);
        } else {
            j->kind=DOLLY_VET_JOURNAL_SFS_ROOT;
            if(guard.stopped || !dolly_vet_plan_sfs_root_copy(s,layout,&check,&j->root))goto reject;
        }
    }
    if(valid_bitmap_journal(j) && poll(&v))return 1;
reject:
    memset(j,0,sizeof(*j));
    return 0;
}

size_t dolly_vet_bitmap_journal_size(const DollyVetBitmapJournal *j) {
    return valid_bitmap_journal(j)?
        1024u+1536u*j->count+(special_journal_kind((uint32_t)j->kind)?512u:0u):0;
}

int dolly_vet_bitmap_journal_encode(const DollyVetBitmapJournal *j,void *data,size_t bytes) {
    if(!data || !bytes || bytes!=dolly_vet_bitmap_journal_size(j))return 0;
    unsigned char *p=data;
    memset(p,0,bytes);
    const int special=special_journal_kind((uint32_t)j->kind);
    memcpy(p,special?"DVM3":j->kind==DOLLY_VET_JOURNAL_BITMAP?"DVM1":"DVM2",4u);
    if(j->kind!=DOLLY_VET_JOURNAL_BITMAP)journal_put(p,11,(uint32_t)j->kind);
    journal_put(p,1,j->disk_bytes);journal_put(p,2,j->disk_crc);journal_put(p,3,j->map_crc);
    journal_put(p,4,(uint32_t)j->layout.start);journal_put(p,5,(uint32_t)j->layout.length);
    journal_put(p,6,j->layout.reserved);journal_put(p,7,j->layout.dos_type);
    journal_put(p,8,(uint32_t)j->root.offset);journal_put(p,10,j->count);
    memcpy(p+44u+(j->kind!=DOLLY_VET_JOURNAL_BITMAP?4u:0u),j->endpoint,strlen(j->endpoint)+1u);
    memcpy(p+512u,j->root.before,512u);
    if(special)memcpy(p+1024u,j->root.after,512u);
    for(unsigned i=0;i<j->count;++i) {
        unsigned char *row=p+1024u+(special?512u:0u)+1536u*i;
        journal_put(row,0,(uint32_t)j->page[i].offset);
        memcpy(row+512u,j->page[i].before,512u);memcpy(row+1024u,j->page[i].after,512u);
    }
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,bytes))return 0;
    journal_put(p,9,dolly_checksum_final(&crc));
    return 1;
}

int dolly_vet_bitmap_journal_decode(const void *data,size_t bytes,DollyVetBitmapJournal *j) {
    if(!data || !j || bytes<DOLLY_VET_BITMAP_JOURNAL_MIN ||
       bytes>DOLLY_VET_BITMAP_JOURNAL_MAX)return 0;
    const unsigned char *p=data;
    const uint32_t count=word(p,10u),kind=word(p,11u);
    const int legacy=!memcmp(p,"DVM1",4u);
    const int metadata=!memcmp(p,"DVM2",4u);
    const int special=!memcmp(p,"DVM3",4u);
    if((!legacy && !metadata && !special) || (metadata && kind!=DOLLY_VET_JOURNAL_CACHE &&
        kind!=DOLLY_VET_JOURNAL_COMMENT) || (special && !special_journal_kind(kind)) ||
       count>DOLLY_VET_BITMAP_MAX_PAGES ||
       bytes!=1024u+1536u*count+(special?512u:0u))return 0;
    DollyChecksum crc;
    const unsigned char zero[4]={0};
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,36u) || dolly_checksum_update(&crc,zero,4u) ||
       dolly_checksum_update(&crc,p+40u,bytes-40u) || dolly_checksum_final(&crc)!=word(p,9u))
        return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=word(p,1);j->disk_crc=word(p,2);j->map_crc=word(p,3);
    j->layout=(DollyVetLayout){word(p,4),word(p,5),512u,word(p,6),word(p,7)};
    j->root.offset=word(p,8);j->count=count;
    j->kind=legacy?DOLLY_VET_JOURNAL_BITMAP:(DollyVetJournalKind)kind;
    memcpy(j->endpoint,p+44u+(legacy?0u:4u),sizeof(j->endpoint));
    memcpy(j->root.before,p+512u,512u);
    if(special)memcpy(j->root.after,p+1024u,512u);
    else bitmap_root_version(j,j->root.after,UINT32_MAX);
    for(unsigned i=0;i<count;++i) {
        const unsigned char *row=p+1024u+(special?512u:0u)+1536u*i;
        j->page[i].offset=word(row,0);
        memcpy(j->page[i].before,row+512u,512u);memcpy(j->page[i].after,row+1024u,512u);
    }
    return valid_bitmap_journal(j);
}

static int bitmap_normalize(const DollyVetRootChecksumPlan *p,unsigned char *buf,
                       uint64_t off,size_t n,int undo,const unsigned char *alternate) {
    if(p->offset<off || p->offset>=off+n)return 1;
    unsigned char *live=buf+(size_t)(p->offset-off);
    if(!memcmp(live,p->before,512u))return 1;
    if(!undo || (memcmp(live,p->after,512u) && (!alternate || memcmp(live,alternate,512u))))return 0;
    memcpy(live,p->before,512u);
    return 1;
}

int dolly_vet_bitmap_disk_crc(DollyBlockSource *s,const DollyVetBitmapJournal *j,int undo,
                              int (*poll)(void *,uint64_t),void *ctx,uint32_t *hash) {
    uint64_t root;
    if(!hash || !valid_bitmap_journal(j) || dolly_block_size(s)!=j->disk_bytes)return 0;
    const int special=special_journal_kind((uint32_t)j->kind);
    if(!special && (!dolly_vet_root_sector_offset(s,&j->layout,&root) ||
                    root!=j->root.offset))return 0;
    const size_t batch=16384u;
    unsigned char *buf=malloc(batch);
    if(!buf)return 0;
    unsigned char dirty[512];
    if(!special)bitmap_root_version(j,dirty,0);
    int ok=0;
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    for(uint64_t off=0;off<j->disk_bytes;) {
        const size_t n=j->disk_bytes-off<batch?(size_t)(j->disk_bytes-off):batch;
        if((poll && !poll(ctx,off)) || dolly_block_read(s,off,buf,n).status!=DOLLY_BLOCK_OK ||
           !bitmap_normalize(&j->root,buf,off,n,undo,special?NULL:dirty))goto done;
        for(unsigned i=0;i<j->count;++i)
            if(!bitmap_normalize(&j->page[i],buf,off,n,undo,NULL))goto done;
        if(dolly_checksum_update(&crc,buf,n))goto done;
        off+=n;
    }
    if(poll && !poll(ctx,j->disk_bytes))goto done;
    *hash=dolly_checksum_final(&crc);
    ok=1;
done:
    free(buf);
    return ok;
}

static int bitmap_verified_write(const DollyVetSectorIO *io,uint64_t off,
                                    const unsigned char *p) {
    unsigned char actual[512];
    return io->idle(io->context) && io->write(io->context,off,p,512u) &&
           io->idle(io->context) && io->flush(io->context) &&
           io->read(io->context,off,actual,512u) && !memcmp(actual,p,512u) &&
           io->idle(io->context);
}

typedef struct VerifyMetadataContext {
    int (*poll)(void *,uint64_t);
    void *context;
} VerifyMetadataContext;

static int verify_metadata_poll(void *raw,DollyVetStage stage,uint64_t bytes) {
    VerifyMetadataContext *v=raw;
    (void)stage;
    return !v->poll || v->poll(v->context,bytes);
}

static int verify_repair_plan(DollyBlockSource *s,const DollyVetBitmapJournal *j,
                                int (*poll)(void *,uint64_t),void *context) {
    DollyVetRepairOverlay source={.source=s,.patches=j->page,.count=j->count,
                                  .extra=&j->root,.preimage=1};
    DollyBlockSource *before=NULL;
    if(dolly_block_open_backend(j->disk_bytes,repair_overlay_read,leave_open,&source,
       &before)!=DOLLY_BLOCK_OK)return 0;
    DollyVetBitmapJournal *again=malloc(sizeof(*again));
    VerifyMetadataContext vc={poll,context};
    const DollyVetHooks hooks={&vc,verify_metadata_poll,NULL};
    int ok=0;
    if(again) {
        if(j->kind==DOLLY_VET_JOURNAL_BITMAP) {
            DollyVetBitmapPlan bitmap={0};
            ok=dolly_vet_bitmap_plan(before,&j->layout,&hooks,&bitmap) &&
                dolly_vet_bitmap_journal_build(before,&j->layout,&bitmap,
                                               j->endpoint,j->map_crc,again);
            dolly_vet_bitmap_plan_free(&bitmap);
        } else if(special_journal_kind((uint32_t)j->kind))
            ok=dolly_vet_special_journal_plan(before,&j->layout,&hooks,
                                             j->endpoint,j->map_crc,again);
        else ok=dolly_vet_metadata_journal_plan(before,&j->layout,&hooks,
                                               j->endpoint,j->map_crc,again,NULL);
        ok=ok && again->kind==j->kind && again->count==j->count &&
           again->root.offset==j->root.offset &&
           !memcmp(again->root.before,j->root.before,512u) &&
           !memcmp(again->root.after,j->root.after,512u);
    }
    for(unsigned i=0;ok && i<j->count;++i)
        ok=again->page[i].offset==j->page[i].offset &&
           !memcmp(again->page[i].before,j->page[i].before,512u) &&
           !memcmp(again->page[i].after,j->page[i].after,512u);
    free(again);dolly_block_close(before);
    return ok;
}

/* No on-disk dirty marker exists for these narrow repairs. With the
 * entire unit kept offline, apply exactly the reviewed pages in plan
 * order; roll them back in reverse. Only exact before/after mixtures
 * are recoverable with the journal. Torn or unknown sectors are refused. */
static DollyVetSectorResult special_write(const DollyVetBitmapJournal *j,
                                          const DollyVetSectorIO *io,int undo) {
    unsigned char actual[512];
    int changed=0;
    for(unsigned i=0;i<=j->count;++i) {
        const DollyVetRootChecksumPlan *p=i==j->count?&j->root:&j->page[i];
        if(!io->read(io->context,p->offset,actual,512u) ||
           (memcmp(actual,p->before,512u) && (!undo || memcmp(actual,p->after,512u))))
            return DOLLY_VET_SECTOR_REFUSED;
    }
    for(unsigned i=0;i<=j->count;++i) {
        const unsigned k=undo?j->count-i:i;
        const DollyVetRootChecksumPlan *p=k==j->count?&j->root:&j->page[k];
        const unsigned char *target=undo?p->before:p->after;
        if(!io->read(io->context,p->offset,actual,512u))goto lost;
        if(!memcmp(actual,target,512u)) {
            if(undo)continue;
            goto lost; /* Forward always starts from the exact preimage. */
        }
        if(memcmp(actual,undo?p->after:p->before,512u))goto lost;
        if(!bitmap_verified_write(io,p->offset,target))return DOLLY_VET_SECTOR_UNCERTAIN;
        changed=1;
    }
    for(unsigned i=0;i<=j->count;++i) {
        const DollyVetRootChecksumPlan *p=i==j->count?&j->root:&j->page[i];
        if(!io->read(io->context,p->offset,actual,512u) ||
           memcmp(actual,undo?p->before:p->after,512u))goto lost;
    }
    return io->idle(io->context)?DOLLY_VET_SECTOR_VERIFIED:
           changed?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
lost:
    return changed?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
}

DollyVetSectorResult dolly_vet_bitmap_disk_write(DollyBlockSource *s,
    const DollyVetBitmapJournal *j,const DollyVetSectorIO *io,int backup_verified,int undo,
    int (*poll)(void *,uint64_t),void *ctx) {
    uint32_t crc;
    if(!backup_verified || !io || !io->idle || !io->flush || !io->read || !io->write ||
       !io->idle(io->context) || !io->flush(io->context) ||
       !dolly_vet_bitmap_disk_crc(s,j,undo,poll,ctx,&crc) || crc!=j->disk_crc ||
       (j->kind!=DOLLY_VET_JOURNAL_BITMAP && !verify_repair_plan(s,j,poll,ctx)) ||
       !io->idle(io->context))return DOLLY_VET_SECTOR_REFUSED;
    if(special_journal_kind((uint32_t)j->kind))return special_write(j,io,undo);
    unsigned char actual[512],dirty[512];
    bitmap_root_version(j,dirty,0);
    const unsigned char *final=undo?j->root.before:j->root.after;
    int changed=0,needs_pages=0;
    if(!io->read(io->context,j->root.offset,actual,512u) ||
       (memcmp(actual,j->root.before,512u) &&
        (!undo || (memcmp(actual,j->root.after,512u) && memcmp(actual,dirty,512u)))))
        return DOLLY_VET_SECTOR_REFUSED;
    int is_dirty=!memcmp(actual,dirty,512u);
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        if(!io->read(io->context,p->offset,actual,512u) ||
           (memcmp(actual,p->before,512u) && (!undo || memcmp(actual,p->after,512u))))
            return DOLLY_VET_SECTOR_REFUSED;
        if(memcmp(actual,undo?p->before:p->after,512u))needs_pages=1;
    }
    if(needs_pages && !is_dirty) {
        if(!bitmap_verified_write(io,j->root.offset,dirty))return DOLLY_VET_SECTOR_UNCERTAIN;
        changed=1;
    }
    for(unsigned i=0;i<j->count && needs_pages;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        const unsigned char *target=undo?p->before:p->after;
        if(!io->read(io->context,p->offset,actual,512u))goto lost;
        if(!memcmp(actual,target,512u))continue;
        if(memcmp(actual,undo?p->after:p->before,512u))goto lost;
        if(!bitmap_verified_write(io,p->offset,target))return DOLLY_VET_SECTOR_UNCERTAIN;
        changed=1;
    }
    if(!io->read(io->context,j->root.offset,actual,512u))goto lost;
    if(!memcmp(actual,final,512u))
        return io->idle(io->context)?DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
    if(memcmp(actual,dirty,512u) && (!undo || memcmp(actual,j->root.after,512u)))goto lost;
    return bitmap_verified_write(io,j->root.offset,final)?
           DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
lost:
    return changed?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
}

int dolly_vet_repair_can_omit_file(const DollyVetBitmapJournal *j) {
    return valid_bitmap_journal(j) &&
           (!j->count || (!special_journal_kind((uint32_t)j->kind) &&
                          j->count==1u && !memcmp(j->root.before,j->root.after,512u)));
}

DollyVetSectorResult dolly_vet_repair_session_write(DollyBlockSource *s,
    const DollyVetBitmapJournal *j,const DollyVetSectorIO *io,int undo,
    int (*poll)(void *,uint64_t),void *ctx) {
    uint32_t crc;
    unsigned char actual[512];
    if(!dolly_vet_repair_can_omit_file(j) || !io || !io->idle || !io->flush ||
       !io->read || !io->write || !io->idle(io->context) || !io->flush(io->context) ||
       !dolly_vet_bitmap_disk_crc(s,j,undo,poll,ctx,&crc) || crc!=j->disk_crc ||
       !verify_repair_plan(s,j,poll,ctx) || !io->idle(io->context))return DOLLY_VET_SECTOR_REFUSED;
    if(special_journal_kind((uint32_t)j->kind))return special_write(j,io,undo);
    if(j->count && (!io->read(io->context,j->root.offset,actual,512u) ||
       memcmp(actual,j->root.before,512u)))return DOLLY_VET_SECTOR_REFUSED;
    const DollyVetRootChecksumPlan *p=j->count?j->page:&j->root;
    if(!io->read(io->context,p->offset,actual,512u))return DOLLY_VET_SECTOR_REFUSED;
    const unsigned char *target=undo?p->before:p->after;
    if(!memcmp(actual,target,512u))
        return io->idle(io->context)?DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_REFUSED;
    if(memcmp(actual,undo?p->after:p->before,512u))return DOLLY_VET_SECTOR_REFUSED;
    return bitmap_verified_write(io,p->offset,target)?
           DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
}

DollyVetReport dolly_vet_image(DollyBlockSource *s,const DollyVetHooks *hooks) {
    return dolly_vet_image_pick(s,hooks,NULL,NULL);
}

static int map_contains(const unsigned char *map,uint32_t block) {
    return (map[block/8u]&(1u<<(block&7u)))!=0u;
}

static int block_free(Vet *v,uint32_t block,int *is_free) {
    const uint32_t bit=block-v->layout.reserved;
    const uint32_t page=bit/4064u,index=bit%4064u;
    if(!load_page(v,page))return 0;
    *is_free=(word(v->bitmap,1u+index/32u)&(UINT32_C(1)<<(index&31u)))!=0u;
    return 1;
}

static int history_name(const Vet *v,const unsigned char *p,
                        char name[DOLLY_VET_HISTORY_NAME_MAX+1]) {
    const int lnfs=v->report.dos_type>=DOS0+6u;
    const unsigned offset=lnfs?328u:432u;
    const unsigned n=p[offset];
    if(!n || n>(lnfs?DOLLY_VET_HISTORY_NAME_MAX:30u))return 0;
    if(lnfs) {
        const unsigned comment=p[offset+1u+n];
        if(comment>79u || 2u+n+comment>112u || (comment && word(p,110)))return 0;
    }
    for(unsigned i=0;i<n;++i) {
        const unsigned char ch=p[offset+1u+i];
        if(ch<32u || (ch>=127u && ch<160u) || ch==':' || ch=='/')return 0;
        name[i]=(char)ch;
    }
    name[n]=0;
    return 1;
}

/* Follow candidate parent keys only through verified directory
 * headers. Allocated sectors must already have been validated as current
 * metadata; free sectors may contain an old directory. Names are leads,
 * not proof that a directory at a reused sector is the historical one. */
static uint32_t history_mix(uint32_t stamp,uint32_t word_value) {
    return (stamp^word_value)*UINT32_C(16777619);
}

static void history_path(Vet *v,DollyVetHistoryCandidate *c) {
    DollyVetHistoryPath *path=&c->path;
    uint32_t b=c->parent;
    while(b!=v->root) {
        if(b==c->header || path->depth==DOLLY_VET_HISTORY_DEPTH_MAX)goto invalid_chain;
        for(unsigned i=0;i<path->depth;++i)if(path->dir[i].block==b)goto invalid_chain;
        int free_now=0;
        if(!block_valid(v,b) || !block_free(v,b,&free_now) ||
           (!free_now && !map_contains(v->current_metadata,b)) ||
           !read_block(v,b,v->buf))break;
        const unsigned char *p=v->buf;
        if(word(p,0)!=2u || word(p,1)!=b || word(p,127)!=2u ||
           (word(p,126) && !(v->report.dos_type==DOS0+4u || v->report.dos_type==DOS0+5u)) ||
           !valid_checksum(p,128u) || !history_name(v,p,path->dir[path->depth].name))break;
        path->dir[path->depth++].block=b;
        b=word(p,125);
    }
    path->unresolved=b!=v->root;
    path->unknown_block=b;
    for(unsigned i=0;i<path->depth/2u;++i) {
        const unsigned j=path->depth-1u-i;
        const DollyVetHistoryDirectory item=path->dir[i];
        path->dir[i]=path->dir[j];path->dir[j]=item;
    }
    goto stamp;
invalid_chain:
    path->depth=0;
    path->unresolved=1;
    path->unknown_block=c->parent;
stamp:
    c->stamp=history_mix(c->stamp,path->unresolved?path->unknown_block:v->root);
    c->stamp=history_mix(c->stamp,path->depth+(path->unresolved?32u:0u));
    for(unsigned i=0;i<path->depth;++i) {
        c->stamp=history_mix(c->stamp,path->dir[i].block);
        for(unsigned j=0;path->dir[i].name[j];++j)
            c->stamp=history_mix(c->stamp,(unsigned char)path->dir[i].name[j]);
    }
}

static uint32_t history_block_stamp(uint32_t stamp,uint32_t block,const unsigned char *p) {
    stamp=history_mix(stamp,block);
    for(uint32_t w=0;w<128u;++w)stamp=history_mix(stamp,word(p,w));
    return stamp;
}

static int history_exportable(const DollyVetHistoryCandidate *c) {
    return c->data_blocks && (c->ofs_verified==c->data_blocks ||
           c->ffs_sampled==c->size/512u+(c->size%512u!=0u));
}

typedef struct HistoryStage {
    const DollyVetUndeleteSink *sink;
    unsigned index;
    int failed;
} HistoryStage;

static void history_stage(HistoryStage *out,const unsigned char *bytes,uint32_t size) {
    if(out && !out->failed && !out->sink->write(out->sink->context,out->index,bytes,size))
        out->failed=1;
}

typedef struct HistoryWork {
    DollyVetHistoryReference inline_refs[DOLLY_VET_HISTORY_INLINE_MAX];
    DollyVetHistoryReference *refs;
    unsigned char *seen;
    uint32_t capacity;
} HistoryWork;

static int history_grow(HistoryWork *w,uint32_t count,uint32_t volume) {
    if(!w->seen) {
        w->seen=malloc((volume+7u)/8u);
        if(!w->seen)return 0;
    }
    memset(w->seen,0,(volume+7u)/8u);
    if(count<=w->capacity)return 1;
    DollyVetHistoryReference *refs=realloc(w->refs,count*sizeof(*refs));
    if(!refs)return 0;
    w->refs=refs;
    w->capacity=count;
    return 1;
}

static void history_dispose(HistoryWork *w) {
    free(w->refs);free(w->seen);
}

static int history_mark(HistoryWork *w,uint32_t b) {
    unsigned char *byte=&w->seen[b/8u];
    const unsigned char mask=(unsigned char)(1u<<(b&7u));
    if((*byte&mask)!=0)return 0;
    *byte|=mask;
    return 1;
}

/* Return 1 for a candidate, 0 for an uncorroborated block, -1 for I/O/stop.
 * An incomplete FFS chain may be shown as evidence, but is never exported. */
static int history_candidate(Vet *v,uint32_t block,DollyVetHistoryCandidate *c,
                             HistoryWork *work,HistoryStage *target,
                             const unsigned char *prefetched) {
    const unsigned char *p=prefetched?prefetched:v->buf;
    if(!prefetched && !read_block(v,block,v->buf))return -1;
    if(word(p,0)!=2u || word(p,1)!=block || word(p,127)!=UINT32_MAX-2u ||
       !valid_checksum(p,128u))return 0;
    if(prefetched) {
        memcpy(v->buf,p,512u);
        p=v->buf;
    }
    const int ofs=(v->report.dos_type&1u)==0;
    const uint32_t payload=ofs?488u:512u, len=word(p,81), parent=word(p,125);
    const uint32_t total=len/payload+(len%payload!=0u), sibling=word(p,124);
    enum { INLINE=DOLLY_VET_HISTORY_INLINE_MAX };
    const uint32_t ext_max=total?(total-1u)/INLINE:0;
    const uint32_t first=word(p,4);
    uint32_t next=word(p,126), n=word(p,2), seen=0, ext_count=0;
    if(!total || (ofs && (total>INLINE || next)) ||
       n!=(total<INLINE?total:INLINE) ||
       !block_valid(v,parent) || parent==block ||
       (sibling && (!block_valid(v,sibling) || sibling==block)))return 0;
    if(!history_name(v,p,c->name))return 0;
    c->header=block;c->parent=parent;c->size=len;
    c->stamp=history_mix(word(p,5),block);
    if(!ofs)c->stamp=history_block_stamp(v->report.dos_type,block,p);
    /* A unique chain plus data cannot exceed the audited volume. This
     * bounds arithmetic and allocations from a bogus size field. */
    if(total+ext_max>=v->report.blocks-v->layout.reserved)goto bad_chain;
    const int longer=total>INLINE;
    if(longer && !history_grow(work,total,v->report.blocks)) {
        emit(v,DOLLY_VET_LIMIT,block,"Not enough memory to inspect this file's block references.");
        return -1;
    }
    DollyVetHistoryReference *refs=longer?work->refs:work->inline_refs;
    c->references=refs;
    for(;;) {
        for(uint32_t i=0;i<n;++i) {
            const uint32_t b=word(p,77u-i);
            if(!block_valid(v,b) || b==block || b==parent)goto bad_chain;
            if(longer && !history_mark(work,b))goto bad_chain;
            if(!longer)for(uint32_t j=0;j<seen;++j)if(refs[j].block==b)goto bad_chain;
            refs[seen++].block=b;
        }
        if(!next) {
            if(seen!=total)goto bad_chain;
            break;
        }
        if(!longer || seen>=total || ext_count>=ext_max || !block_valid(v,next) ||
           next==block || next==parent)goto bad_chain;
        int available=0;
        if(!poll(v))return -1;
        if(!history_mark(work,next) || map_contains(v->claimed,next))goto bad_chain;
        if(!block_free(v,next,&available))return -1;
        if(!available)goto bad_chain;
        if(!read_block(v,next,v->buf))return -1;
        if(word(p,0)!=16u || word(p,1)!=next || word(p,125)!=block ||
           word(p,127)!=UINT32_MAX-2u || !valid_checksum(p,128u))goto bad_chain;
        ++ext_count;
        c->stamp=history_block_stamp(c->stamp,next,p);
        n=word(p,2);next=word(p,126);
        const uint32_t left=total-seen;
        if(n!=(left<INLINE?left:INLINE))goto bad_chain;
    }
    if((ofs || first) && first!=refs[0].block)return 0;
    c->data_blocks=total;
    n=total;
    for(uint32_t i=0;i<n;++i) {
        DollyVetHistoryReference *ref=&refs[i];
        const uint32_t b=ref->block;
        if(!poll(v))return -1;
        if(map_contains(v->current_metadata,b)) {
            ++c->current_metadata;ref->role=DOLLY_VET_HISTORY_METADATA;continue;
        }
        if(map_contains(v->claimed,b)) {
            ++c->current_data;ref->role=DOLLY_VET_HISTORY_LIVE_DATA;continue;
        }
        int free_now;
        if(!block_free(v,b,&free_now))return -1;
        if(!free_now) {
            ++c->allocated_unattributed;ref->role=DOLLY_VET_HISTORY_ALLOCATED;continue;
        }
        ++c->free_blocks;ref->role=DOLLY_VET_HISTORY_FREE;
        const uint32_t used=i+1u<n?payload:len-i*payload;
        if(!read_block(v,b,v->buf))return -1;
        if(ofs) {
            if(word(p,0)==8u && word(p,1)==block && word(p,2)==i+1u &&
               word(p,3)==used && word(p,4)==(i+1u<n?refs[i+1u].block:0u) &&
               valid_checksum(p,128u)) {
                ++c->ofs_verified;ref->role=DOLLY_VET_HISTORY_OFS_MATCH;
                c->stamp=history_mix(c->stamp,word(p,5));
                history_stage(target,p+24u,used);
            }
        } else {
            /* FFS holds raw payload, without OFS ownership or checksums.
             * The scan stamp detects subsequent changes, not past reuse. */
            ++c->ffs_sampled;
            c->stamp=history_block_stamp(c->stamp,b,p);
            history_stage(target,p,used);
        }
    }
    return 1;
bad_chain:
    /* Preserve only the header lead; don't mark any partial chain as safe.
     * Malformed inline-only headers keep historical behavior. */
    return !ofs && (total>INLINE || ext_count) ? 1 : 0;
}

DollyVetHistoryReport dolly_vet_history_image_pick(DollyBlockSource *s,const DollyVetHooks *hooks,
    DollyVetPick pick,void *pick_context,DollyVetHistoryFound found,void *found_context) {
    enum { DISPLAY_LIMIT=128 };
    Vet v={.source=s,.hooks=hooks,.history_mode=1};
    DollyVetHistoryReport out={0};
    if(prepare_image(&v,pick,pick_context))audit(&v);
    (void)poll(&v);
    v.report.outcome=v.stopped?DOLLY_VET_STOPPED:v.incomplete?DOLLY_VET_INCOMPLETE:
                     v.report.issues?DOLLY_VET_FINDINGS:DOLLY_VET_CHECKED;
    out.current=v.report;out.layout=v.layout;
    if(v.report.outcome==DOLLY_VET_CHECKED && v.report.reached_end) {
        if(!v.current_metadata) {
            emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                "History needs enough memory and a DOS/0-7 volume with 512-byte blocks.");
        } else {
            v.stage=DOLLY_VET_HISTORY;
            emit(&v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Scanning free blocks for unlinked file headers.");
            enum { BATCH_SECTORS=32 };
            HistoryWork work={0};
            unsigned char *batch=malloc(BATCH_SECTORS*512u);
            uint32_t b=v.layout.reserved;
            while(b<v.report.blocks) {
                int free_now;
                if(!poll(&v) || !block_free(&v,b,&free_now))break;
                if(!free_now){++b;continue;}
                uint32_t count=1;
                if(batch) {
                    const uint32_t page_left=4064u-(b-v.layout.reserved)%4064u;
                    while(count<BATCH_SECTORS && count<page_left && count<v.report.blocks-b) {
                        if(!block_free(&v,b+count,&free_now) || !free_now)break;
                        ++count;
                    }
                    if(v.incomplete || !read_at(&v,v.layout.start+(uint64_t)b*512u,
                                              batch,count*512u,b))break;
                }
                /* Preserve order, poll between candidates, and keep the
                 * read window separate from the parser's metadata buffer. */
                for(uint32_t i=0;i<count;++i) {
                    if(!poll(&v))break;
                    DollyVetHistoryCandidate c={0};
                    const int match=history_candidate(&v,b,&c,&work,NULL,batch?batch+i*512u:NULL);
                    if(match<0)break;
                    ++b;++out.free_scanned;
                    if(match>0) {
                        if(++out.candidates>DISPLAY_LIMIT)++out.omitted;
                        else if(found) {
                            history_path(&v,&c);
                            if(!v.stopped)found(found_context,&c);
                            if(v.stopped || v.incomplete)break;
                        }
                    }
                }
                if(v.stopped || v.incomplete)break;
            }
            free(batch);
            history_dispose(&work);
            out.complete=b==v.report.blocks;
        }
    } else if(!v.stopped) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
             "History requires a completed, consistent current filesystem audit.");
    }
    const DollyVetReport end=finish(&v);
    out.stopped=end.outcome==DOLLY_VET_STOPPED;
    if(out.stopped)out.complete=0;
    return out;
}

typedef struct UndeleteNode {
    struct UndeleteNode *next,*child;
    DollyVetUndeleteRow row;
} UndeleteNode;

struct DollyVetUndeleteTree {
    UndeleteNode *root;
    const DollyVetUndeleteRow **rows;
    unsigned total,unknown_count,files;
    int sealed;
};

DollyVetUndeleteTree *dolly_vet_undelete_tree_open(void) {
    return calloc(1,sizeof(DollyVetUndeleteTree));
}

static void undelete_free_nodes(UndeleteNode *node) {
    while(node) {
        UndeleteNode *next=node->next;
        undelete_free_nodes(node->child);
        free(node);
        node=next;
    }
}

int dolly_vet_undelete_tree_add(DollyVetUndeleteTree *t,const DollyVetHistoryCandidate *c) {
    if(!t || !c || t->sealed || t->files>=10000u || c->path.depth>DOLLY_VET_HISTORY_DEPTH_MAX)return 0;
    UndeleteNode **link=&t->root,**created=NULL;
    const DollyVetUndeleteRow *parent=NULL;
    const unsigned unknown=c->path.unresolved?1u:0u,n=unknown+c->path.depth;
    const unsigned saved_total=t->total,saved_unknown=t->unknown_count;
    for(unsigned depth=0;depth<=n;++depth) {
        const DollyVetUndeleteKind kind=depth==n?DOLLY_VET_UNDELETE_FILE:
            unknown && !depth?DOLLY_VET_UNDELETE_UNKNOWN:DOLLY_VET_UNDELETE_DIRECTORY;
        const DollyVetHistoryDirectory *dir=kind==DOLLY_VET_UNDELETE_DIRECTORY?
            &c->path.dir[depth-unknown]:NULL;
        const uint32_t block=dir?dir->block:kind==DOLLY_VET_UNDELETE_FILE?c->header:c->path.unknown_block;
        while(*link && ((*link)->row.block!=block || (*link)->row.kind!=kind))link=&(*link)->next;
        if(!*link) {
            UndeleteNode *node=calloc(1,sizeof(*node));
            if(!node)goto fail;
            if(!created)created=link;
            *link=node;++t->total;
            node->row.kind=kind;node->row.depth=depth;node->row.block=block;node->row.parent=parent;
            if(kind==DOLLY_VET_UNDELETE_UNKNOWN) {
                if(t->unknown_count>=10000u)goto fail;
                snprintf(node->row.name,sizeof(node->row.name),"unknowndir-%04u",t->unknown_count++);
            } else {
                const char *name=dir?dir->name:c->name;
                memcpy(node->row.name,name,sizeof(node->row.name)-1u);
                if(kind==DOLLY_VET_UNDELETE_FILE) {
                    node->row.size=c->size;node->row.stamp=c->stamp;
                    node->row.recoverable=history_exportable(c);
                    ++t->files;
                }
            }
        }
        parent=&(*link)->row;link=&(*link)->child;
    }
    return 1;
fail:
    if(created){undelete_free_nodes(*created);*created=NULL;}
    t->total=saved_total;t->unknown_count=saved_unknown;
    return 0;
}

static void undelete_preorder(const UndeleteNode *node,const DollyVetUndeleteRow **rows,unsigned *pos) {
    for(;node;node=node->next) {
        rows[(*pos)++]=&node->row;
        undelete_preorder(node->child,rows,pos);
    }
}

int dolly_vet_undelete_tree_seal(DollyVetUndeleteTree *t) {
    if(!t)return 0;
    if(t->sealed)return 1;
    if(t->total) {
        t->rows=calloc(t->total,sizeof(*t->rows));
        if(!t->rows)return 0;
        unsigned pos=0;
        undelete_preorder(t->root,t->rows,&pos);
    }
    t->sealed=1;
    return 1;
}

unsigned dolly_vet_undelete_tree_rows(const DollyVetUndeleteTree *t) {
    return t && t->sealed?t->total:0u;
}

const DollyVetUndeleteRow *dolly_vet_undelete_tree_row(const DollyVetUndeleteTree *t,unsigned i) {
    return i<dolly_vet_undelete_tree_rows(t)?t->rows[i]:NULL;
}

void dolly_vet_undelete_tree_close(DollyVetUndeleteTree *t) {
    if(t){undelete_free_nodes(t->root);free(t->rows);free(t);}
}


DollyVetReport dolly_vet_undelete_read(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const DollyVetUndeleteRequest *requests,unsigned count,
    const DollyVetUndeleteSink *sink) {
    Vet v={.source=s,.hooks=hooks,.history_mode=1};
    if(!s || !layout || !requests || !sink || !sink->write || !sink->finish || !count || count>128u) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid recovery selection.");
        return finish(&v);
    }
    v.layout=*layout;
    audit(&v);
    if(!poll(&v) || !v.report.reached_end || v.incomplete || v.report.issues)return finish(&v);
    if(!v.current_metadata) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Recovery requires DOS/0-7 and 512-byte blocks.");
        return finish(&v);
    }
    HistoryWork work={0};
    v.stage=DOLLY_VET_HISTORY;
    for(unsigned i=0;i<count && poll(&v);++i) {
        const uint32_t b=requests[i].header;
        DollyVetHistoryCandidate c={0};
        HistoryStage target={.sink=sink,.index=i};
        int free_now=0,match=0;
        if(block_valid(&v,b)) {
            if(!block_free(&v,b,&free_now))break;
            if(free_now)match=history_candidate(&v,b,&c,&work,&target,NULL);
        }
        if(match>0 && history_exportable(&c))history_path(&v,&c);
        if(match<0 || !poll(&v) || v.incomplete) {
            sink->finish(sink->context,i,DOLLY_VET_UNDELETE_INTERRUPTED);
            break;
        }
        DollyVetUndeleteResult result=DOLLY_VET_UNDELETE_REJECTED;
        if(match>0 && history_exportable(&c) && c.stamp==requests[i].stamp)
            result=target.failed?DOLLY_VET_UNDELETE_TARGET_ERROR:DOLLY_VET_UNDELETE_VERIFIED;
        sink->finish(sink->context,i,result);
    }
    history_dispose(&work);
    return finish(&v);
}
