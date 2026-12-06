#include "dolly_disk_vet.h"
#include "dolly_rdb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DOS0 UINT32_C(0x444f5300)
#define ROOT_PAGES 25u
#define BLOCK_LIMIT UINT32_C(2097152) /* 256 KiB upper bound for claims. */
#define QUEUE_LIMIT 4096u
#define RDB_SCAN_LIMIT 16u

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
    int incomplete, stopped,history_mode;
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

static int cached_directory(Vet *v,uint32_t dir) {
    const uint32_t cache=word(v->buf,v->words-2u);
    const unsigned first=v->pending;
    memcpy(v->dircache,v->buf,v->layout.block_bytes);
    for(uint32_t i=6u;i<v->words-50u;++i) {
        uint32_t entry=word(v->dircache,i);
        while(entry) {
            if(!push(v,entry,dir) || !read_entry(v,entry,dir))return 0;
            entry=word(v->buf,v->words-4u);
        }
    }
    if(v->pending-first>1u)
        qsort(v->queue+first,v->pending-first,sizeof(*v->queue),entry_order);
    return check_cache(v,dir,cache,first);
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
        }
        seen+=n;
        if(!next) {
            if(seen==count)return 1;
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
    emit(v,DOLLY_VET_INFO,root,"Root header and checksum verified.");
    v->stage=DOLLY_VET_BITMAP;
    if(word(v->buf,v->words-50u)!=UINT32_MAX) {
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
    for(uint32_t i=0;i<v->pages_count;++i)if(!load_page(v,i))return;
    for(uint32_t i=l->reserved/8u;i<(v->report.blocks+7u)/8u;++i) {
        if((i&511u)==0u && !poll(v))return;
        unsigned found=v->claimed[i];
        for(unsigned j=0;found;++j,found>>=1)
            if((found&1u) && !expect_used(v,i*8u+j))return;
    }
    emit(v,DOLLY_VET_INFO,root,"Allocation bitmap checks complete.");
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
        if(p->block_size_longwords!=128u || p->sectors_per_block!=1u ||
           p->preallocated_blocks || !ofsffs(p->dos_type) || p->reserved_blocks<2u ||
           p->length_bytes/512u<=p->reserved_blocks)continue;
        if(p->length_bytes/512u>BLOCK_LIMIT){++oversized;continue;}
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
             "No eligible partition: OFS/FFS candidate exceeds the 2097152-block limit.":
             "No supported OFS/FFS partition in the RDB image.");
        goto done;
    }
    if(rdb->partition_count==1u)selected=0;
    else {
        if(oversized)
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Partitions above the 2097152-block limit are omitted.");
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
    v->layout=p->layout;
    snprintf(message,sizeof(message),"RDB partition #%u %s (DOS/%u).",
             p->number,p->name[0]?p->name:"(unnamed)",(unsigned)(p->layout.dos_type-DOS0));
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

DollyVetReport dolly_vet_image_pick(DollyBlockSource *s,const DollyVetHooks *hooks,
                                   DollyVetPick pick,void *context) {
    Vet v={.source=s,.hooks=hooks};
    if(prepare_image(&v,pick,context))audit(&v);
    return finish(&v);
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
