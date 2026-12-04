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
    uint32_t words, pages_count, cached_page;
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
        if(!mark(v,b,dir) || !expect_used(v,b) || !read_block(v,b,cache))return 0;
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
    if(!mark(v,comment,header) || !expect_used(v,comment))return 0;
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
    if(v->history_mode && l->block_bytes==512u && v->report.dos_type<=DOS0+3u)
        v->current_metadata=calloc((v->report.blocks+7u)/8u,1u);
    if(!v->buf || !v->bitmap || !v->pages || !v->claimed) {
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

/* Return 1 for a candidate, 0 for an uncorroborated block, -1 for I/O/stop.
 * No links are followed beyond one bounded classic file header. */
static int history_candidate(Vet *v,uint32_t block,DollyVetHistoryCandidate *c) {
    const unsigned char *p=v->buf;
    if(!read_block(v,block,v->buf))return -1;
    if(word(p,0)!=2u || word(p,1)!=block || word(p,127)!=UINT32_MAX-2u ||
       word(p,126) || !valid_checksum(p,128u))return 0;
    const int ofs=(v->report.dos_type&1u)==0;
    const uint32_t payload=ofs?488u:512u;
    const uint32_t len=word(p,81), n=word(p,2), parent=word(p,125);
    const uint32_t sibling=word(p,124);
    if(!n || n>DOLLY_VET_HISTORY_INLINE_MAX || n!=len/payload+(len%payload!=0u) ||
       !block_valid(v,parent) || parent==block ||
       (sibling && (!block_valid(v,sibling) || sibling==block)))return 0;
    const unsigned name_len=p[432];
    if(!name_len || name_len>30u)return 0;
    for(unsigned i=0;i<name_len;++i) {
        const unsigned char ch=p[433+i];
        if(ch<32u || (ch>=127u && ch<160u) || ch==':' || ch=='/')return 0;
        c->name[i]=(char)ch;
    }

    /* Read the pointers before any candidate data can replace v->buf. */
    for(uint32_t i=0;i<n;++i) {
        const uint32_t b=word(p,77u-i);
        if(!block_valid(v,b) || b==block || b==parent)return 0;
        for(uint32_t j=0;j<i;++j)if(c->references[j].block==b)return 0;
        c->references[i].block=b;
    }
    if((ofs || word(p,4)) && word(p,4)!=c->references[0].block)return 0;

    c->header=block;c->parent=parent;c->size=len;c->data_blocks=n;
    for(uint32_t i=0;i<n;++i) {
        DollyVetHistoryReference *ref=&c->references[i];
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
        if(ofs) {
            if(!read_block(v,b,v->buf))return -1;
            const uint32_t used=i+1u<n?payload:len-i*payload;
            if(word(p,0)==8u && word(p,1)==block && word(p,2)==i+1u &&
               word(p,3)==used && word(p,4)==(i+1u<n?c->references[i+1u].block:0u) &&
               valid_checksum(p,128u)) {
                ++c->ofs_verified;ref->role=DOLLY_VET_HISTORY_OFS_MATCH;
            }
        }
    }
    return 1;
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
    out.current=v.report;
    if(v.report.outcome==DOLLY_VET_CHECKED && v.report.reached_end) {
        if(!v.current_metadata) {
            emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                "History needs enough memory and a classic DOS/0-3 volume with 512-byte blocks.");
        } else {
            v.stage=DOLLY_VET_HISTORY;
            emit(&v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Scanning free blocks for unlinked file headers.");
            uint32_t b=v.layout.reserved;
            for(;b<v.report.blocks;++b) {
                int free_now;
                if(!poll(&v) || !block_free(&v,b,&free_now))break;
                if(!free_now)continue;
                DollyVetHistoryCandidate c={0};
                const int match=history_candidate(&v,b,&c);
                if(match<0)break;
                ++out.free_scanned;
                if(match>0) {
                    if(++out.candidates>DISPLAY_LIMIT)++out.omitted;
                    else if(found)found(found_context,&c);
                }
            }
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
