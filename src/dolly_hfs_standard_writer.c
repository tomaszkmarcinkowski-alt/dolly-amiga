#include "dolly_hfs_standard_writer.h"
#include "dolly_hfs_plus.h"
#include "dolly_hfs_classic_name.h"
#include "dolly_mac_catalog_internal.h"
#include <stdlib.h>
#include <string.h>

enum { HFS_MAX_KEY=37, INDEX_KEY_BYTES=38, LEAF_FANOUT=3, INDEX_FANOUT=10 };

typedef struct TargetFork {
    MacFork from;
    uint32_t first,count;
} TargetFork;
typedef struct ClassicRec {
    unsigned char bytes[140]; /* 38-byte key + 102-byte file record. */
    unsigned length;
} ClassicRec;
typedef struct Convert {
    MacSpan source;
    unsigned char source_header[SECTOR];
    unsigned char mdb[SECTOR],overflow[SECTOR],boot[2*SECTOR];
    unsigned char *bitmap,*catalog;
    TargetFork *forks;
    ClassicRec *records;
    uint32_t count,capacity,nforks,next,root_files,root_dirs,next_id;
    DollyHfsStandardLayout plan;
    MacNameMode names;
    const char *refusal;
} Convert;

static void put16(unsigned char *p,uint32_t x) {
    p[0]=(unsigned char)(x>>8);
    p[1]=(unsigned char)x;
}
static void put32(unsigned char *p,uint32_t x) {
    put16(p,x>>16);
    put16(p+2,x);
}
static unsigned cat_key(unsigned char *p,uint32_t parent,const unsigned char *name,unsigned n) {
    p[0]=(unsigned char)(6+n);
    put32(p+2,parent);
    p[6]=(unsigned char)n;
    if(n)memcpy(p+7,name,n);
    return (p[0]+2u)&~1u;
}
static int capture(void *ctx,uint32_t parent,const unsigned char *name,unsigned n,
                   unsigned kind,const unsigned char *r,unsigned len) {
    Convert *v=ctx;
    (void)len;
    if(v->count+2>v->capacity || n>31)return 0;
    /* Unsupported dates and BSD metadata are checked by the inventory. */
    for(unsigned i=0;i<n;++i)
        if(!(v->names==MAC_NAME_ROMAN?dolly_classic_roman_rank(name[i]):dolly_classic_name_rank(name[i])))return 0;
    uint32_t id=u32(r+8);
    if(id==UINT32_MAX)return 0;
    if(id>=v->next_id)v->next_id=id+1;
    ClassicRec *item=&v->records[v->count++];
    unsigned k=cat_key(item->bytes,parent,name,n);
    unsigned char *p=item->bytes+k;
    put16(p,kind<<8);
    if(kind==1) {
        uint32_t children=u32(r+4);
        if(children>65535u)return 0;
        put16(p+2,u16(r+2)&1u);
        put16(p+4,children);
        put32(p+6,id);
        memcpy(p+10,r+12,8);
        memcpy(p+18,r+28,4);
        memcpy(p+22,r+48,32);
        item->length=k+70;
        if(parent==2)++v->root_dirs;
    }else {
        /* Alias payloads contain external/catalog references. Do not claim
         * compatibility merely because their two forks are copyable. */
        if(u16(r+56)&0x8000u) {
            v->refusal="Alias records are outside the initial HFS Standard writer subset.";
            return 0;
        }
        p[2]=(unsigned char)(2u|(u16(r+2)&1u));
        memcpy(p+4,r+48,16);
        put32(p+20,id);
        memcpy(p+44,r+12,8);
        memcpy(p+52,r+28,4);
        memcpy(p+56,r+64,16);
        for(unsigned i=0;i<2;++i) {
            unsigned off=88+i*80;
            uint64_t logical=u64(r+off);
            if(logical>0x7fffffffu)return 0;
            uint64_t block_bytes=(uint64_t)v->plan.block_sectors*SECTOR;
            if(logical) {
                TargetFork *f=&v->forks[v->nforks++];
                if(!dolly_mac_inline_fork(&v->source,&f->from,1,r+off+16,logical))return 0;
                f->count=(uint32_t)((logical+block_bytes-1)/block_bytes);
                if(f->count>v->plan.used_blocks-v->next ||
                   (uint64_t)f->count*block_bytes>0x7fffffffu)return 0;
                f->first=v->next;
                v->next+=f->count;
                put32(p+26+i*10,(uint32_t)logical);
                put32(p+30+i*10,(uint32_t)(f->count*block_bytes));
                put16(p+74+i*12,f->first);
                put16(p+76+i*12,f->count);
            }
        }
        item->length=k+102;
        if(parent==2)++v->root_files;
    }
    ClassicRec *thread=&v->records[v->count++];
    k=cat_key(thread->bytes,id,NULL,0);
    p=thread->bytes+k;
    p[0]=(unsigned char)(kind+2);
    put32(p+10,parent);
    p[14]=(unsigned char)n;
    memcpy(p+15,name,n);
    thread->length=k+46;
    return 1;
}

static int record_order_for(const void *pa,const void *pb,unsigned (*rank)(unsigned)) {
    const ClassicRec *a=pa,*b=pb;
    uint32_t x=u32(a->bytes+2),y=u32(b->bytes+2);
    if(x!=y)return x<y?-1:1;
    unsigned m=a->bytes[6],n=b->bytes[6];
    for(unsigned i=0;i<m && i<n;++i) {
        x=rank(a->bytes[7+i]);y=rank(b->bytes[7+i]);
        if(x!=y)return x<y?-1:1;
    }
    return m<n?-1:m>n;
}

static int record_order(const void *a,const void *b) {
    return record_order_for(a,b,dolly_classic_name_rank);
}
static int roman_record_order(const void *a,const void *b) {
    return record_order_for(a,b,dolly_classic_roman_rank);
}

static int node_append(unsigned char *node,unsigned index,unsigned *cursor,
                       const unsigned char *record,unsigned length) {
    unsigned end=*cursor+length;
    if(end>SECTOR-2*(index+2))return 0;
    put16(node+SECTOR-2*(index+1),*cursor);
    memcpy(node+*cursor,record,length);
    put16(node+SECTOR-2*(index+2),end);
    *cursor=end;
    return 1;
}
static void tree_header(unsigned char *node,unsigned max_key,uint32_t nodes,
                        uint32_t used,unsigned depth,uint32_t root,uint32_t leaves,uint32_t records) {
    node[8]=1;
    put16(node+10,3);
    put16(node+14,depth);
    put32(node+16,root);
    put32(node+20,records);
    put32(node+24,leaves?1:0);
    put32(node+28,leaves);
    put16(node+32,SECTOR);
    put16(node+34,max_key);
    put32(node+36,nodes);
    put32(node+40,nodes-used);
    for(uint32_t i=0;i<used;++i)node[248+i/8]|=(unsigned char)(0x80u>>(i%8u));
    put16(node+510,14);
    put16(node+508,120);
    put16(node+506,248);
    put16(node+504,504);
}
static int build_catalog(Convert *v) {
    const DollyHfsStandardLayout *p=&v->plan;
    int (*order)(const void *,const void *)=v->names==MAC_NAME_ROMAN?roman_record_order:record_order;
    qsort(v->records,v->count,sizeof(*v->records),order);
    for(unsigned i=1;i<v->count;++i)
        if(!order(&v->records[i-1],&v->records[i]))return 0;
    uint32_t at=0;
    for(uint32_t i=1;i<=p->catalog_leaves;++i) {
        unsigned char *node=v->catalog+i*SECTOR;
        uint32_t count=v->count-at;
        if(count>LEAF_FANOUT)count=LEAF_FANOUT;
        put32(node,i<p->catalog_leaves?i+1:0);
        put32(node+4,i>1?i-1:0);
        node[8]=255;
        node[9]=1;
        put16(node+10,count);
        unsigned cursor=14;
        for(uint32_t j=0;j<count;++j,++at)
            if(!node_append(node,j,&cursor,v->records[at].bytes,v->records[at].length))return 0;
    }
    if(at!=v->count)return 0;
    uint32_t first=1,n=p->catalog_leaves,next=first+n;
    unsigned depth=1;
    while(n>1) {
        uint32_t parents=(n+INDEX_FANOUT-1)/INDEX_FANOUT;
        uint32_t child=first,start=next;
        ++depth;
        for(uint32_t i=0;i<parents;++i,++next) {
            uint32_t left=n-(child-first),groups=parents-i;
            uint32_t count=(left+groups-1)/groups;
            if(!count || count>INDEX_FANOUT || next>=p->catalog_nodes)return 0;
            unsigned char *node=v->catalog+next*SECTOR;
            put32(node,i+1<parents?next+1:0);
            put32(node+4,i?next-1:0);
            node[9]=(unsigned char)depth;
            put16(node+10,count);
            unsigned cursor=14;
            for(uint32_t j=0;j<count;++j,++child) {
                const unsigned char *key=v->catalog+child*SECTOR+14;
                unsigned char record[42]={0};
                memcpy(record,key,key[0]+1u);
                record[0]=HFS_MAX_KEY;
                put32(record+INDEX_KEY_BYTES,child);
                if(!node_append(node,j,&cursor,record,sizeof(record)))return 0;
            }
        }
        first=start;
        n=parents;
    }
    if(next!=p->catalog_nodes)return 0;
    tree_header(v->catalog,HFS_MAX_KEY,p->catalog_blocks*p->block_sectors,p->catalog_nodes,depth,next-1,p->catalog_leaves,v->count);
    tree_header(v->overflow,7,p->block_sectors,1,0,0,0,0);
    return 1;
}

static void build_boot(Convert *v,uint32_t folder) {
    if(!folder)return;
    const unsigned char *system=NULL;
    unsigned systems=0,finders=0;
    for(uint32_t i=0;i<v->count;++i) {
        const unsigned char *key=v->records[i].bytes;
        const unsigned char *r=key+((key[0]+2u)&~1u);
        if(u32(key+2)!=folder || r[0]!=2)continue;
        if(!memcmp(r+4,"zsys",4)) {
            ++systems;
            if(key[6]==6 && !memcmp(key+7,"System",6))system=r;
        }
        if(key[6]==6 && !memcmp(key+7,"Finder",6) &&
           !memcmp(r+4,"FNDR",4) && (u32(r+26) || u32(r+36)))++finders;
    }
    if(!system || systems!=1 || finders!=1 || !u32(system+36))return;
    uint32_t first=u16(system+86);
    for(uint32_t i=0;i<v->nforks;++i) {
        const TargetFork *fork=&v->forks[i];
        if(fork->first==first) {
            (void)dolly_mac_read_system_boot(&v->source,&fork->from,v->boot);
            return;
        }
    }
}

static void build_mdb(Convert *v,const DollyHfsPlusCatalogReport *report) {
    unsigned char *p=v->mdb;
    const DollyHfsStandardLayout *l=&v->plan;
    uint32_t b=l->block_sectors*SECTOR;
    put16(p,0x4244);
    memcpy(p+2,v->source_header+16,8);
    put16(p+10,0x0100u|(u32(v->source_header+4)&0x8000u));
    put16(p+12,v->root_files);
    put16(p+14,3);
    put16(p+16,l->free_blocks?l->used_blocks:0);
    put16(p+18,l->total_blocks);
    put32(p+20,b);
    put32(p+24,b);
    put16(p+28,l->allocation_start_sector);
    put32(p+30,v->next_id);
    put16(p+34,l->free_blocks);
    p[36]=(unsigned char)strlen(report->volume_name);
    memcpy(p+37,report->volume_name,p[36]);
    memcpy(p+64,v->source_header+24,4);
    put32(p+70,1);
    put32(p+74,b);
    put32(p+78,b);
    put16(p+82,v->root_dirs);
    put32(p+84,report->files);
    put32(p+88,report->folders);
    put32(p+92,report->classic_folder);
    put32(p+130,l->overflow_blocks*b);
    put16(p+134,l->overflow_start_block);
    put16(p+136,l->overflow_blocks);
    put32(p+146,l->catalog_blocks*b);
    put16(p+152,l->catalog_blocks);
    for(uint32_t i=0;i<l->used_blocks;++i)v->bitmap[i/8]|=(unsigned char)(0x80u>>(i%8u));
}

static void overlay(uint64_t offset,unsigned char *out,size_t count,uint64_t at,
                    const void *data,size_t size) {
    uint64_t lo=offset>at?offset:at, hi=offset+count<at+size?offset+count:at+size;
    if(lo<hi)memcpy(out+(size_t)(lo-offset),(const unsigned char *)data+(size_t)(lo-at),
                    (size_t)(hi-lo));
}

static uint64_t fork_start(const Convert *v,const TargetFork *f) {
    return ((uint64_t)v->plan.allocation_start_sector+(uint64_t)f->first*v->plan.block_sectors)*SECTOR;
}

static DollyBlockReadResult convert_read(void *ctx,uint64_t offset,void *buffer,size_t count) {
    Convert *v=ctx;
    const DollyHfsStandardLayout *l=&v->plan;
    unsigned char *out=buffer;
    uint64_t allocation=(uint64_t)l->allocation_start_sector*SECTOR;
    memset(out,0,count);
    overlay(offset,out,count,0,v->boot,sizeof(v->boot));
    overlay(offset,out,count,2u*SECTOR,v->mdb,sizeof(v->mdb));
    overlay(offset,out,count,(uint64_t)l->alternate_mdb_sector*SECTOR,v->mdb,sizeof(v->mdb));
    overlay(offset,out,count,3u*SECTOR,v->bitmap,l->bitmap_sectors*SECTOR);
    overlay(offset,out,count,allocation,v->catalog,l->catalog_nodes*SECTOR);
    overlay(offset,out,count,allocation+(uint64_t)l->overflow_start_block*l->block_sectors*SECTOR,
            v->overflow,sizeof(v->overflow));
    uint32_t first=0,last=v->nforks;
    while(first<last) {
        uint32_t mid=first+(last-first)/2;
        const TargetFork *f=&v->forks[mid];
        if(fork_start(v,f)+f->from.logical<=offset)first=mid+1;
        else last=mid;
    }
    for(uint32_t i=first;i<v->nforks;++i) {
        const TargetFork *f=&v->forks[i];
        uint64_t at=fork_start(v,f), lo=at>offset?at:offset;
        uint64_t hi=offset+count<at+f->from.logical?offset+count:at+f->from.logical;
        if(at>=offset+count)break;
        if(lo<hi && !dolly_mac_read_fork(&v->source,&f->from,lo-at,out+(size_t)(lo-offset),
                                      (size_t)(hi-lo)))return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,count};
}

static void convert_close(void *ctx) {
    Convert *v=ctx;
    free(v->forks);
    free(v->records);
    free(v->catalog);
    free(v->bitmap);
    free(v);
}

static int same_omissions(const DollyHfsPlusLossReview *expected,const DollyHfsPlusLossReview *found) {
    if(!expected)return 1;
    if(!found || expected->count!=found->count)return 0;
    for(unsigned i=0;i<found->count;++i) {
        const DollyHfsPlusLoss *a=&expected->items[i],*b=&found->items[i];
        if(a->catalog_id!=b->catalog_id || a->kind!=b->kind || a->value_bytes!=b->value_bytes ||
           strncmp(a->path,b->path,sizeof(a->path)) ||
           strncmp(a->attribute,b->attribute,sizeof(a->attribute)) ||
           memcmp(a->value_sha256,b->value_sha256,sizeof(a->value_sha256)))return 0;
    }
    return 1;
}

static const char *open_standard_conversion(DollyBlockSource *source,uint64_t sectors,
                                              DollyHfsStandardLayout *plan,
                                              DollyBlockSource **view,uint32_t *classic_folder,
                                              const DollyHfsPlusLossReview *approved,MacNameMode names) {
    if(!source || !plan || !view || !classic_folder)return "Invalid conversion request.";
    *view=NULL;
    *classic_folder=0;
    memset(plan,0,sizeof(*plan));
    uint64_t bytes=dolly_block_size(source);
    DollyHfsPlusHeaders headers;
    DollyHfsPlusCatalogReport report,verified;
    uint32_t bad_id;
    const char *why=dolly_hfs_plus_read_conversion_headers(source,0,bytes,&headers);
    if(why)return why;
    DollyHfsPlusLossReview *observed=NULL;
    if(approved) {
        if(!approved->count || approved->count>DOLLY_HFS_PLUS_LOSS_LIMIT)
            return "Missing or invalid HFS Plus omission approval.";
        observed=malloc(sizeof(*observed));
        if(!observed)return "Not enough memory to verify the approved omissions.";
    }
    static const char changed[]="The approved HFS Plus omissions no longer match the source.";
    why=dolly_hfs_plus_read_inventory(source,0,bytes,1,&report,&bad_id,observed,NULL,NULL,names);
    if(!why && !same_omissions(approved,observed))why=changed;
    if(!why)why=dolly_hfs_plan_standard_layout(&report,sectors,plan);
    Convert *v=why?NULL:calloc(1,sizeof(*v));
    if(!v) {
        free(observed);
        return why?why:"Not enough memory for HFS Standard conversion.";
    }
    v->source=(MacSpan){source,0,bytes,0,headers.allocation_block_bytes,headers.total_blocks,NULL};
    v->plan=*plan;
    v->names=names;
    v->capacity=plan->catalog_records;
    v->next=plan->first_fork_block;
    v->next_id=16;
    v->records=calloc(v->capacity,sizeof(*v->records));
    v->forks=calloc(v->capacity,sizeof(*v->forks));
    v->catalog=calloc(plan->catalog_nodes,SECTOR);
    v->bitmap=calloc(plan->bitmap_sectors,SECTOR);
    why="Not enough memory for HFS Standard conversion.";
    if(!v->records || !v->forks || !v->catalog || !v->bitmap)goto error;
    why="Cannot read the HFS Plus volume header.";
    if(dolly_block_read(source,2u*SECTOR,v->source_header,SECTOR).status!=DOLLY_BLOCK_OK)goto error;
    why=dolly_hfs_plus_read_inventory(source,0,bytes,1,&verified,&bad_id,observed,capture,v,names);
    if(why) { if(v->refusal)why=v->refusal; goto error; }
    if(!same_omissions(approved,observed)){why=changed;goto error;}
    free(observed);
    observed=NULL;
    unsigned char after[SECTOR];
    why="The HFS Plus inventory changed during conversion planning.";
    if(v->count!=v->capacity || v->next!=plan->used_blocks ||
       report.files!=verified.files || report.folders!=verified.folders ||
       report.classic_folder!=verified.classic_folder ||
       strcmp(report.volume_name,verified.volume_name) ||
       u32(v->source_header+40)!=v->source.block || u32(v->source_header+44)!=v->source.blocks ||
       dolly_block_read(source,2u*SECTOR,after,SECTOR).status!=DOLLY_BLOCK_OK ||
       memcmp(after,v->source_header,SECTOR))goto error;
    why="Cannot represent this catalog in the current HFS Standard writer.";
    if(!build_catalog(v))goto error;
    build_mdb(v,&verified);
    build_boot(v,verified.classic_folder);
    free(v->records);
    v->records=NULL;
    why="Cannot open the HFS Standard conversion view.";
    if(dolly_block_open_backend((uint64_t)plan->target_sectors*SECTOR,convert_read,
                                convert_close,v,view)!=DOLLY_BLOCK_OK)goto error;
    *classic_folder=verified.classic_folder;
    return NULL;
error:
    free(observed);
    convert_close(v);
    return why;
}


const char *dolly_hfs_open_standard_conversion(DollyBlockSource *source,uint64_t sectors,
                                              DollyHfsStandardLayout *plan,
                                              DollyBlockSource **view,uint32_t *classic_folder) {
    return open_standard_conversion(source,sectors,plan,view,classic_folder,NULL,MAC_NAME_ASCII);
}

const char *dolly_hfs_open_standard_conversion_approved(DollyBlockSource *source,uint64_t sectors,
                                              DollyHfsStandardLayout *plan,
                                              DollyBlockSource **view,uint32_t *classic_folder,
                                              const DollyHfsPlusLossReview *approved) {
    if(!approved) {
        if(view)*view=NULL;
        return "Missing HFS Plus omission approval.";
    }
    return open_standard_conversion(source,sectors,plan,view,classic_folder,approved,MAC_NAME_ASCII);
}

const char *dolly_hfs_open_standard_conversion_macce_qa(DollyBlockSource *source,uint64_t sectors,
                                              DollyHfsStandardLayout *plan,
                                              DollyBlockSource **view,uint32_t *classic_folder) {
    return open_standard_conversion(source,sectors,plan,view,classic_folder,NULL,MAC_NAME_CE);
}

const char *dolly_hfs_open_standard_conversion_macroman(DollyBlockSource *source,uint64_t sectors,
                                              DollyHfsStandardLayout *plan,
                                              DollyBlockSource **view,uint32_t *classic_folder) {
    return open_standard_conversion(source,sectors,plan,view,classic_folder,NULL,MAC_NAME_ROMAN);
}
