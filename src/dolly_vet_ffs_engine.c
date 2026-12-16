/* Shared OFS/FFS directory and allocation walk for Disk Vet and Undelete.
 * It only reads the source; cache patches are constructed in memory.
 */
#include "dolly_vet_ffs_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef DollyVetFfsState Vet;

#define ROOT_PAGES 25u
#define QUEUE_LIMIT 4096u

#include "dolly_vet_reader.inc"
#include "dolly_vet_ffs_shared.inc"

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

#include "dolly_vet_ffs_bitmap.inc"

/* Reconcile only after a complete ownership traversal. In particular,
 * do not label allocations as unowned when links could not be followed. */
static void validate_allocation(Vet *v,uint32_t bitmap_flag) {
    const uint32_t coverage=(v->words-1u)*32u;
    unsigned referenced_free=0,unexplained=0,unknown=0;
    for(uint32_t i=0;i<v->pages_count;++i) {
        if(!poll(v))return;
        if(!load_page(v,i)) {
            if(v->stopped)return;
            ++unknown;
            continue;
        }
        if(bitmap_flag!=UINT32_MAX)continue;
        const uint32_t first=v->layout.reserved+i*coverage;
        const uint32_t left=v->report.blocks-first;
        const uint32_t n=left<coverage?left:coverage;
        for(uint32_t j=0;j<n;++j) {
            if(!(j&511u) && !poll(v))return;
            const uint32_t block=first+j;
            const unsigned claimed=(v->claimed[block/8u]>>(block&7u))&1u;
            const unsigned free_block=(word(v->bitmap,1u+j/32u)>>(j&31u))&1u;
            if(claimed && free_block) {
                if(referenced_free++<8u)
                    emit(v,DOLLY_VET_ISSUE,block,"Referenced block is marked free in the bitmap.");
            } else if(!claimed && !free_block) {
                if(unexplained++<8u)
                    emit(v,DOLLY_VET_ISSUE,block,"Allocated block has no confirmed owner; left untouched.");
            }
        }
    }
    if(bitmap_flag!=UINT32_MAX) {
        emit(v,DOLLY_VET_INFO,v->root,"Ownership checked; invalid bitmap flag prevents trusting any allocation bits.");
    } else {
        char message[116];
        snprintf(message,sizeof(message),"Bitmap comparison: %u referenced free, %u unknown owners, %u unchecked pages.",
                 referenced_free,unexplained,unknown);
        emit(v,DOLLY_VET_INFO,v->root,message);
    }
}

static int expect_used(Vet *v,uint32_t b) {
    if(v->bitmap_plan_mode || v->version==DOLLY_VET_FFS_VALIDATE_VERSION)return 1;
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

static int verify_dos4_cache(const Vet *v) {
    return v->layout.block_bytes==512u && v->report.dos_type==DOS0+4u;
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
    if(verify_dos4_cache(v) && (kind==2u || kind==UINT32_MAX-2u)) {
        const unsigned char *comment=v->buf+328u;
        const unsigned n=r[24u+name_len];
        const unsigned days=(unsigned)r[16]<<8|r[17],
                       mins=(unsigned)r[18]<<8|r[19],ticks=(unsigned)r[20]<<8|r[21];
        if(n>79u || comment[0]!=n || memcmp(comment+1u,r+25u+name_len,n) ||
           word(r,2)!=word(v->buf,80u) || days!=word(v->buf,105u) ||
           mins!=word(v->buf,106u) || ticks!=word(v->buf,107u)) {
            emit(v,DOLLY_VET_ISSUE,cache,"DOS/4 cache protection, date, or comment disagrees with the entry.");
            return 0;
        }
    }
    /* Block zero cannot be a directory. Mark the match without a second
     * volume-sized bitmap or changing the traversal queue's memory bound. */
    entry->parent=0;
    return 1;
}

static int check_cache(Vet *v,uint32_t dir,uint32_t b,unsigned first,
                       const DollyFfsDataVisitor *visitor) {
    const uint32_t bytes=v->layout.block_bytes;
    unsigned char *cache=v->dircache;
    uint32_t previous=0;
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
        if(visitor && visitor->cache &&
           !visitor->cache(visitor->context,dir,previous,b))return 0;
        previous=b;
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

static unsigned cache_upper(unsigned c) {
    return ((c>='a' && c<='z') || (c>=224u && c<=254u && c!=247u))?c-32u:c;
}

static int name_hash_matches(const unsigned char *name,unsigned max_len,uint32_t bucket,
                             uint32_t slots,int intl) {
    const unsigned n=name[0];
    if(!n || n>max_len || !slots)return 0;
    unsigned h=n;
    for(unsigned i=1;i<=n;++i) {
        const unsigned c=name[i];
        if(!c || c==':' || c=='/')return 0;
        const unsigned upper=intl?cache_upper(c):((c>='a' && c<='z')?c-32u:c);
        h=(h*13u+upper)&0x7ffu;
    }
    return h%slots==bucket;
}

static int intl_hash_matches(const unsigned char *name,unsigned max_len,uint32_t bucket) {
    return name_hash_matches(name,max_len,bucket,72u,1);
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

static int cached_directory(Vet *v,uint32_t dir,const DollyFfsDataVisitor *visitor) {
    const uint32_t cache=word(v->buf,v->words-2u);
    const unsigned first=v->pending;
    memcpy(v->dircache,v->buf,v->layout.block_bytes);
    for(uint32_t i=6u;i<v->words-50u;++i) {
        uint32_t entry=word(v->dircache,i);
        while(entry) {
            if(!push(v,entry,dir) || !read_entry(v,entry,dir))return 0;
            if((((v->bitmap_plan_mode || v->cache_rebuild) && verify_dos4_cache(v)) ||
                (v->cache_rebuild && dir==v->cache_rebuild->directory)) &&
               !intl_hash_matches(v->buf+432u,30u,i-6u)) {
                emit(v,DOLLY_VET_ISSUE,entry,"Directory entry does not match its international hash bucket.");
                return 0;
            }
            if(visitor && !name_hash_matches(v->buf+4u*(v->words-20u),30u,i-6u,
                                             v->words-56u,1)) {
                emit(v,DOLLY_VET_ISSUE,entry,"Directory entry does not match its hash bucket.");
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
    if(check_cache(v,dir,cache,first,visitor))return 1;
    if(v->bad_cache_owner)*v->bad_cache_owner=dir;
    return 0;
}

/* For DOS/2 and DOS/6 plans, remember the bucket without growing the directory
 * queue: only the low 21 bits can be used by a valid parent block. */
enum { VET_PARENT_BITS=21u, VET_PARENT_MASK=(1u<<VET_PARENT_BITS)-1u };
static int verify_queued_hash(const Vet *v,const DollyFfsDataVisitor *visitor) {
    return (visitor && !v->dircache) || (v->bitmap_plan_mode && v->report.dos_type==DOS0+2u) ||
           ((v->bitmap_plan_mode || v->comment_patch) && v->report.dos_type==DOS0+6u);
}

static int push_hash_root(Vet *v,uint32_t entry,uint32_t parent,uint32_t bucket,
                          const DollyFfsDataVisitor *visitor) {
    if(!push(v,entry,parent))return 0;
    if(entry && verify_queued_hash(v,visitor))
        v->queue[v->pending-1u].parent=parent|(bucket<<VET_PARENT_BITS);
    return 1;
}

static int directory(Vet *v,uint32_t dir,const DollyFfsDataVisitor *visitor) {
    if(v->dircache)return cached_directory(v,dir,visitor);
    for(uint32_t i=6u;i<v->words-50u;++i)
        if(!push_hash_root(v,word(v->buf,i),dir,i-6u,visitor))return 0;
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

static int file_blocks(Vet *v,uint32_t header,const DollyFfsDataVisitor *visitor) {
    const uint32_t entries=v->words-56u;
    const uint32_t payload=v->layout.block_bytes-((v->report.dos_type&1u)?0u:24u);
    const uint32_t size=word(v->buf,v->words-47u);
    const uint32_t count=size/payload+(size%payload!=0u);
    uint32_t current=header,seen=0;
    const int verify_ofs=!(v->report.dos_type&1u) &&
        (v->bitmap_plan_mode || v->cache_rebuild || v->comment_patch || visitor);
    uint32_t chain=verify_ofs?word(v->buf,4u):0u, previous=0;
    if(visitor && count && (verify_ofs || word(v->buf,4u)) &&
       word(v->buf,4u)!=word(v->buf,v->words-51u)) {
        emit(v,DOLLY_VET_ISSUE,header,"First data pointer does not match the file list.");
        return 0;
    }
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
                v->cached_page=UINT32_MAX; /* OFS scratch buffer was overwritten */
            }
            if(visitor && !visitor->block(visitor->context,header,current,v->words-51u-i,previous,b))
                return 0;
            previous=b;
        }
        seen+=n;
        if(!next) {
            if(seen==count && !chain)return 1;
            emit(v,DOLLY_VET_ISSUE,current,"File is missing data block references.");
            return 0;
        }
        if(!mark_metadata(v,next,current) || !expect_used(v,next) || !read_block(v,next,v->buf))return 0;
        const uint32_t predecessor=current;
        current=next;
        if(word(v->buf,0)!=16u || word(v->buf,v->words-1u)!=UINT32_MAX-2u ||
           word(v->buf,1u)!=current || word(v->buf,v->words-3u)!=header ||
           !valid_checksum(v->buf,v->words)) {
            emit(v,DOLLY_VET_ISSUE,current,"Invalid file extension header, checksum, or parent link.");
            return 0;
        }
        if(visitor && visitor->extension &&
           !visitor->extension(visitor->context,header,predecessor,next))return 0;
    }
}

static void audit(Vet *v,const DollyFfsDataVisitor *visitor) {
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
    if(v->bitmap_plan_mode && (!bitmap_copy_repair_type(v->report.dos_type) ||
       v->pages_count>ROOT_PAGES || l->block_bytes!=512u)) {
        emit(v,DOLLY_VET_LIMIT,0,"Bitmap repair requires DOS/0 through /7, 512-byte blocks, and inline bitmap pages.");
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
    const int validate=v->version==DOLLY_VET_FFS_VALIDATE_VERSION;
    if(bitmap_flag!=UINT32_MAX && !(v->bitmap_plan_mode && bitmap_flag==0u)) {
        emit(v,DOLLY_VET_ISSUE,root,"The root marks the allocation bitmap as invalid.");
        if(!validate)return;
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
    if(!v->bitmap_plan_mode && !validate) {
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
    if(!read_block(v,root,v->buf) || !directory(v,root,visitor))return;
    while(v->pending) {
        const VetEntry e=v->queue[--v->pending];
        const int check_hash=verify_queued_hash(v,visitor);
        const uint32_t parent=check_hash?e.parent&VET_PARENT_MASK:e.parent;
        if(!expect_used(v,e.block) || !read_entry(v,e.block,parent))return;
        const uint32_t bucket=e.parent>>VET_PARENT_BITS;
        if(check_hash && !name_hash_matches(v->buf+4u*(v->words-(long_names?46u:20u)),
                                            long_names?107u:30u,bucket,v->words-56u,
                                            v->report.dos_type>=DOS0+2u)) {
            emit(v,DOLLY_VET_ISSUE,e.block,"Entry name does not match its hash bucket.");
            return;
        }
        const uint32_t kind=word(v->buf,v->words-1u);
        if(!v->dircache && !push_hash_root(v,word(v->buf,v->words-4u),parent,bucket,visitor))return;
        if(long_names && (kind==2u || kind==UINT32_MAX-2u) && !long_entry(v,e.block))return;
        if((kind==2u || kind==UINT32_MAX-2u) && visitor && visitor->entry &&
           !visitor->entry(visitor->context,e.block,parent,v->report.dos_type,
                           long_names?word(v->buf,v->words-18u):0u,kind==2u))return;
        if(kind==2u) {
            if(!directory(v,e.block,visitor))return;
        } else if(kind==UINT32_MAX-2u) {
            if(!file_blocks(v,e.block,visitor))return;
        } else {
            emit(v,DOLLY_VET_LIMIT,e.block,"Hard links, soft links and other special entries are not followed.");
        }
    }
    if(validate && !v->incomplete)validate_allocation(v,bitmap_flag);
    if(v->stopped)return;
    v->report.reached_end=1;
    if(v->dircache)emit(v,DOLLY_VET_INFO,root,"Directory cache records matched the reachable entries.");
    if(long_names)emit(v,DOLLY_VET_INFO,root,"Long names and comment blocks checked for regular entries.");
    emit(v,DOLLY_VET_INFO,root,"Reachable directory and file references checked; file contents were not checked.");
}

int dolly_vet_ffs_engine(DollyVetFfsState *v) {
    if(!v || (v->version!=DOLLY_VET_FFS_REQUEST_VERSION &&
       v->version!=DOLLY_VET_FFS_VALIDATE_VERSION) || v->size!=sizeof(*v) ||
       !v->source)return 0;
    audit(v,NULL);
    free(v->queue);v->queue=NULL;
    free(v->dircache);v->dircache=NULL;
    return 1;
}

int dolly_vet_ffs_relocation_audit(DollyVetFfsState *v,const DollyFfsDataVisitor *visitor) {
    if(!v || !v->source || v->version!=DOLLY_VET_FFS_VALIDATE_VERSION ||
       v->size!=sizeof(*v) || !visitor || !visitor->block)return 0;
    audit(v,visitor);
    free(v->queue);v->queue=NULL;
    free(v->dircache);v->dircache=NULL;
    return v->report.reached_end && !v->report.issues && !v->incomplete && !v->stopped;
}
