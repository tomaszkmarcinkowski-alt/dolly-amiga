#include "dolly_disk_vet.h"
#include "dolly_rdb.h"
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
    uint32_t words, pages_count, cached_page;
    unsigned char *buf, *bitmap, *claimed;
    uint32_t *pages;
    VetEntry *queue;
    unsigned pending, capacity;
    int incomplete, stopped;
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
    v->report.bytes_read+=r.bytes_read;
    return r;
}

static void leave_open(void *ctx) { (void)ctx; }

static int read_at(Vet *v,uint64_t offset,void *buf,size_t n,uint32_t block) {
    DollyBlockReadResult r=counted_read(v,offset,buf,n);
    if(v->stopped)return 0;
    if(r.status==DOLLY_BLOCK_OK && r.bytes_read==n)return 1;
    emit(v,DOLLY_VET_LIMIT,block,"Unreadable or truncated block.");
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
        VetEntry *q=cap>QUEUE_LIMIT?NULL:realloc(v->queue,cap*sizeof(*q));
        if(!q) {
            emit(v,DOLLY_VET_LIMIT,parent,"Directory traversal queue limit reached.");
            return 0;
        }
        v->queue=q;v->capacity=cap;
    }
    v->queue[v->pending++]=(VetEntry){b,parent};
    return 1;
}

static int directory(Vet *v,uint32_t dir) {
    for(uint32_t i=6u;i<v->words-50u;++i)
        if(!push(v,word(v->buf,i),dir))return 0;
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
        if(!mark(v,next,current) || !expect_used(v,next) || !read_block(v,next,v->buf))return 0;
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
       l->start>cap || l->length>cap-l->start || l->length%l->block_bytes ||
       l->reserved<2u || l->length/l->block_bytes<=l->reserved ||
       l->length/l->block_bytes>BLOCK_LIMIT) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Unsupported volume geometry or audit size limit.");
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
    if(!v->buf || !v->bitmap || !v->pages || !v->claimed) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Insufficient memory for the read-only audit.");
        return;
    }
    if(!read_block(v,0,v->buf))return;
    root=word(v->buf,2u);
    if(!root)root=(v->report.blocks+l->reserved-1u)/2u;
    if(!mark(v,root,0) || !read_block(v,root,v->buf))return;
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
            if(!mark(v,b,root))return;
            v->pages[n++]=b;
        } else if(b) {
            emit(v,DOLLY_VET_ISSUE,root,"Unexpected allocation bitmap page reference.");
            return;
        }
    }
    ext=word(v->buf,v->words-24u);
    while(n<v->pages_count) {
        if(!mark(v,ext,root) || !read_block(v,ext,v->buf))return;
        for(uint32_t i=0;i<v->words-1u;++i) {
            uint32_t b=word(v->buf,i);
            if(n<v->pages_count) {
                if(!mark(v,b,ext))return;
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
    if(v->report.dos_type>=DOS0+4u) {
        emit(v,DOLLY_VET_LIMIT,root,"Directory-cache and long-name variants are bitmap-only in this audit.");
        return;
    }
    v->stage=DOLLY_VET_ENTRIES;
    emit(v,DOLLY_VET_INFO,root,"Checking directory links and file block references.");
    if(!read_block(v,root,v->buf) || !directory(v,root))return;
    while(v->pending) {
        const VetEntry e=v->queue[--v->pending];
        if(!expect_used(v,e.block) || !read_block(v,e.block,v->buf))return;
        if(word(v->buf,0)!=2u || word(v->buf,1u)!=e.block ||
           word(v->buf,v->words-3u)!=e.parent || !valid_checksum(v->buf,v->words)) {
            emit(v,DOLLY_VET_ISSUE,e.block,"Invalid directory entry header, checksum, or parent link.");
            return;
        }
        const uint32_t kind=word(v->buf,v->words-1u);
        if(!push(v,word(v->buf,v->words-4u),e.parent))return;
        if(kind==2u) {
            if(!directory(v,e.block))return;
        } else if(kind==UINT32_MAX-2u) {
            if(!file_blocks(v,e.block))return;
        } else {
            emit(v,DOLLY_VET_LIMIT,e.block,"Hard links, soft links and other special entries are not followed.");
        }
    }
    v->report.reached_end=1;
    emit(v,DOLLY_VET_INFO,root,"Reachable directory and file references checked; file contents were not checked.");
}

static DollyVetReport finish(Vet *v) {
    (void)poll(v);
    v->report.outcome=v->stopped?DOLLY_VET_STOPPED:v->incomplete?DOLLY_VET_INCOMPLETE:
                      v->report.issues?DOLLY_VET_FINDINGS:DOLLY_VET_CHECKED;
    free(v->buf);free(v->bitmap);free(v->claimed);free(v->pages);free(v->queue);
    return v->report;
}

DollyVetReport dolly_vet_volume(DollyBlockSource *s,const DollyVetLayout *l,
                               const DollyVetHooks *hooks) {
    Vet v={0};v.source=s;v.hooks=hooks;
    if(s && l){v.layout=*l;audit(&v);}
    else emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid read-only source.");
    return finish(&v);
}

DollyVetReport dolly_vet_image(DollyBlockSource *s,const DollyVetHooks *hooks) {
    Vet v={0};
    unsigned char first[512];
    const uint64_t size=dolly_block_size(s);
    v.source=s;v.hooks=hooks;
    if(!s) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid read-only source.");
        return finish(&v);
    }
    if(!read_at(&v,0,first,sizeof(first),DOLLY_VET_NO_BLOCK))return finish(&v);
    if(ofsffs(word(first,0))) {
        v.layout=(DollyVetLayout){0,size,512u,2u,word(first,0)};
    } else {
        DollyRdb *rdb=malloc(sizeof(*rdb));
        DollyBlockSource *counted=NULL;
        if(!rdb || dolly_block_open_backend(size,counted_read,leave_open,&v,&counted)!=DOLLY_BLOCK_OK) {
            free(rdb);
            emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Could not open RDB metadata reader.");
            return finish(&v);
        }
        const DollyRdbStatus result=dolly_rdb_scan(counted,0,512u,RDB_SCAN_LIMIT,rdb);
        if(result==DOLLY_RDB_OK && rdb->partition_count==1u) {
            const DollyPartition *p=&rdb->partitions[0];
            /* Only canonical 512-byte RDB geometry until the native picker
             * can provide an explicitly resolved filesystem extent. */
            if(p->low_cylinder>0u && p->start_bytes>=RDB_SCAN_LIMIT*512u &&
               ((uint64_t)rdb->header_block+1u)*512u<=p->start_bytes &&
               ((uint64_t)p->descriptor_block+1u)*512u<=p->start_bytes &&
               p->block_size_longwords==128u && p->sectors_per_block==1u &&
               !p->preallocated_blocks && ofsffs(p->dos_type))
                v.layout=(DollyVetLayout){p->start_bytes,p->length_bytes,512u,p->reserved_blocks,p->dos_type};
        }
        dolly_block_close(counted);
        free(rdb);
        if(!v.layout.length) {
            if(!v.stopped)emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                "Expected a raw OFS/FFS image or an unambiguous single-partition OFS/FFS RDB image.");
            return finish(&v);
        }
        emit(&v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Selected the only partition in the RDB image.");
    }
    if(!v.stopped)audit(&v);
    return finish(&v);
}
