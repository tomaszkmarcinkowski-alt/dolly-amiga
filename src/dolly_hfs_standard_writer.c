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
    uint32_t clear_relative_at; /* Offset in resource fork, or zero. */
} TargetFork;
typedef struct ClassicRec {
    unsigned char bytes[140]; /* 38-byte key + 102-byte file record. */
    unsigned length;
} ClassicRec;
typedef struct Convert {
    MacSpan source;
    unsigned char source_header[SECTOR];
    unsigned char mdb[SECTOR],overflow[SECTOR],boot[2*SECTOR];
    unsigned char *catalog;
    TargetFork *forks;
    ClassicRec *records;
    uint32_t count,capacity,nforks,fork_capacity,next,root_files,root_dirs,next_id;
    DollyHfsStandardLayout plan;
    MacNameMode names;
    unsigned alias_count;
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
    for(unsigned i=0;i<n;++i) {
        unsigned ch=name[i];
        if(v->names==MAC_NAME_ASCII && !((ch>='0' && ch<='9') ||
           (ch>='a' && ch<='z') || (ch>='A' && ch<='Z') ||
           ch==' ' || ch=='-' || ch=='.' || ch=='_'))return 0;
        if(!(v->names==MAC_NAME_ROMAN?dolly_classic_roman_rank(ch):dolly_classic_name_rank(ch)))return 0;
    }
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
        if(u16(r+56)&0x8000u)++v->alias_count;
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
                if(v->nforks==v->fork_capacity)return 0;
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

/* Validate the projected catalog, not just the input: the alias locators
 * must still match the exact Classic name bytes, dates and CNIDs we emit. */
typedef struct AliasItem {
    const ClassicRec *entry;
    uint32_t id;
} AliasItem;

static const unsigned char *classic_record(const ClassicRec *r) {
    return r->bytes+((r->bytes[0]+2u)&~1u);
}
static int alias_id_order(const void *pa,const void *pb) {
    const AliasItem *a=pa,*b=pb;
    return a->id<b->id?-1:a->id>b->id;
}
static const ClassicRec *alias_lookup(const AliasItem *items,unsigned n,uint32_t id) {
    AliasItem key={NULL,id};
    const AliasItem *hit=bsearch(&key,items,n,sizeof(*items),alias_id_order);
    return hit?hit->entry:NULL;
}
static uint32_t alias_ascend(const AliasItem *items,unsigned n,uint32_t id,unsigned levels) {
    if(!levels || levels>n)return 0;
    for(unsigned i=1;i<levels;++i) {
        if(id<=2)return 0;
        const ClassicRec *dir=alias_lookup(items,n,id);
        if(!dir || classic_record(dir)[0]!=1u)return 0;
        id=u32(dir->bytes+2);
    }
    return id;
}
static int alias_absolute_matches(const AliasItem *items,unsigned n,const ClassicRec *target,
                                  const unsigned char *path,unsigned bytes) {
    for(unsigned i=0;i<n;++i) {
        unsigned len=target->bytes[6];
        if(bytes<len || memcmp(path+bytes-len,target->bytes+7,len))return 0;
        bytes-=len;
        uint32_t parent=u32(target->bytes+2);
        if(parent==1u)return !bytes;
        if(!bytes || path[--bytes]!=':')return 0;
        target=alias_lookup(items,n,parent);
        if(!target || classic_record(target)[0]!=1u)return 0;
    }
    return 0;
}
static int alias_tags_match(const AliasItem *items,unsigned count,const ClassicRec *target,
                            const ClassicRec *parent,const unsigned char *a,unsigned bytes) {
    unsigned seen=0;
    for(unsigned i=150;i+4<=bytes;) {
        unsigned tag=u16(a+i),len=u16(a+i+2);
        i+=4;
        if(tag==65535u)return !len && i==bytes && seen==7u;
        if(tag>2u || (seen&(1u<<tag)) || !fits(i,len+(len&1u),bytes))return 0;
        const unsigned char *value=a+i;
        seen|=1u<<tag;
        if(tag==0u && (len!=parent->bytes[6] || memcmp(value,parent->bytes+7,len)))return 0;
        if(tag==1u) {
            uint32_t folder=u32(target->bytes+2);
            if(len%4u)return 0;
            for(unsigned j=0;j<len;j+=4) {
                if(folder<=2 || u32(value+j)!=folder)return 0;
                const ClassicRec *dir=alias_lookup(items,count,folder);
                if(!dir || classic_record(dir)[0]!=1u)return 0;
                folder=u32(dir->bytes+2);
            }
            if(folder!=2u)return 0;
        }
        if(tag==2u && !alias_absolute_matches(items,count,target,value,len))return 0;
        i+=len+(len&1u);
    }
    return 0;
}
static const char *check_alias(Convert *v,const AliasItem *items,unsigned count,
                               const ClassicRec *entry,const ClassicRec *root) {
    static const char malformed[]="Finder alias has no supported Classic alis record.";
    static const char target_error[]="Finder alias target does not match the source catalog.";
    unsigned char a[1024];
    const unsigned char *r=classic_record(entry);
    if(!u32(r+36))return malformed;
    unsigned first=u16(r+86);
    unsigned lo=0,hi=v->nforks;
    while(lo<hi) {
        unsigned mid=lo+(hi-lo)/2u;
        if(v->forks[mid].first<first)lo=mid+1u;
        else hi=mid;
    }
    if(lo==v->nforks || v->forks[lo].first!=first)return malformed;
    uint32_t bytes;
    uint64_t offset;
    TargetFork *projected=&v->forks[lo];
    const MacFork *fork=&projected->from;
    if(!dolly_mac_locate_resource(&v->source,fork,"alis",0,&offset,&bytes) ||
       bytes<154u || bytes>sizeof(a) || !dolly_mac_read_fork(&v->source,fork,offset,a,bytes) ||
       u32(a) || u16(a+4)!=bytes || u16(a+6)!=2u || u16(a+8)>1u ||
       memcmp(a+140,(const unsigned char[10]){0},10))return malformed;
    if(memcmp(a+42,"BD",2) || u16(a+44) || u32(a+134) || u16(a+138) ||
       !u32(a+38) || u32(a+38)!=u32(v->source_header+16) ||
       a[10]!=root->bytes[6] || memcmp(a+11,root->bytes+7,a[10]))
        return "Finder alias does not identify this fixed HFS Standard volume.";
    const uint32_t id=u32(a+114),parent_id=u32(a+46);
    const ClassicRec *target=alias_lookup(items,count,id),*parent=alias_lookup(items,count,parent_id);
    const unsigned folder=u16(a+8);
    if(!target || !parent || classic_record(parent)[0]!=1u ||
       u32(target->bytes+2)!=parent_id || a[50]!=target->bytes[6] ||
       memcmp(a+51,target->bytes+7,a[50]))return target_error;
    const unsigned char *t=classic_record(target);
    if(t[0]!=(folder?1u:2u) || !u32(a+118) ||
       u32(a+118)!=u32(t+(folder?10:44)) ||
       (folder?u64(a+122)!=0:(memcmp(a+122,t+4,8) || (u16(t+12)&0x8000u))))
        return target_error;
    if(!alias_tags_match(items,count,target,parent,a,bytes))
        return "Finder alias path does not match the source catalog.";
    unsigned from=u16(a+130),to=u16(a+132);
    if(from!=65535u || to!=65535u) {
        /* Only discard a conflicting optional hint after every primary
         * locator agrees. Reject unrecognized level fields rather than
         * interpreting them. The original source fork is never changed. */
        if(!from || !to || from>count || to>count)
            return "Finder alias has invalid relative path levels.";
        uint32_t common=alias_ascend(items,count,u32(entry->bytes+2),from);
        if(!common || common!=alias_ascend(items,count,parent_id,to))
            projected->clear_relative_at=(uint32_t)(offset+130u);
    }
    return NULL;
}
static const char *validate_aliases(Convert *v) {
    if(!v->alias_count)return NULL;
    AliasItem *items=malloc((v->count/2u)*sizeof(*items));
    if(!items)return "Not enough memory to verify Finder aliases.";
    unsigned count=0;
    /* Capture emits one actual entry followed by its thread. */
    for(unsigned i=0;i<v->count;i+=2) {
        const ClassicRec *entry=&v->records[i];
        const unsigned char *r=classic_record(entry);
        items[count++]=(AliasItem){entry,u32(r+(r[0]==1u?6:20))};
    }
    qsort(items,count,sizeof(*items),alias_id_order);
    const ClassicRec *root=alias_lookup(items,count,2u);
    const char *why=root?NULL:"Cannot identify the root of the Finder alias volume.";
    for(unsigned i=0;!why && i<count;++i) {
        const ClassicRec *entry=items[i].entry;
        const unsigned char *r=classic_record(entry);
        if(r[0]==2u && (u16(r+12)&0x8000u))why=check_alias(v,items,count,entry,root);
    }
    free(items);
    return why;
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
}

static void overlay(uint64_t offset,unsigned char *out,size_t count,uint64_t at,
                    const void *data,size_t size) {
    uint64_t lo=offset>at?offset:at, hi=offset+count<at+size?offset+count:at+size;
    if(lo<hi)memcpy(out+(size_t)(lo-offset),(const unsigned char *)data+(size_t)(lo-at),
                    (size_t)(hi-lo));
}

/* The writer always packs allocations into one prefix. Synthesize the
 * bitmap in the read-only projection; no RAM is needed for zero padding
 * or for bits that are always occupied, even on a large output image. */
static void overlay_bitmap(uint64_t offset,unsigned char *out,size_t count,
                           uint32_t used_blocks) {
    const uint64_t start=3u*SECTOR,complete=start+used_blocks/8u;
    const uint64_t lo=offset>start?offset:start;
    const uint64_t hi=offset+count<complete?offset+count:complete;
    if(lo<hi)memset(out+(size_t)(lo-offset),0xff,(size_t)(hi-lo));
    if(used_blocks%8u) {
        const unsigned char tail=(unsigned char)(0xffu<<(8u-used_blocks%8u));
        overlay(offset,out,count,complete,&tail,1u);
    }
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
    overlay_bitmap(offset,out,count,l->used_blocks);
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
        if(lo<hi && f->clear_relative_at) {
            static const unsigned char no_relative[4]={255,255,255,255};
            overlay(offset,out,count,at+f->clear_relative_at,no_relative,sizeof(no_relative));
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,count};
}

static void convert_close(void *ctx) {
    Convert *v=ctx;
    free(v->forks);
    free(v->records);
    free(v->catalog);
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
    v->source=(MacSpan){source,headers.volume_start,headers.volume_bytes,0,
                        headers.allocation_block_bytes,headers.total_blocks,NULL};
    v->plan=*plan;
    v->names=names;
    v->capacity=plan->catalog_records;
    v->next=plan->first_fork_block;
    v->next_id=16;
    /* Files can contribute one data fork each unless all those forks
     * were empty. Only observed nonempty resource forks need slots.
     * Directories and threads have no forks. Guard re-scan growth in
     * capture() before taking a slot. */
    v->fork_capacity=(report.data_bytes?report.files:0u)+report.files_with_resources;
    v->records=calloc(v->capacity,sizeof(*v->records));
    if(v->fork_capacity)v->forks=calloc(v->fork_capacity,sizeof(*v->forks));
    v->catalog=calloc(plan->catalog_nodes,SECTOR);
    why="Not enough memory for HFS Standard conversion.";
    if(!v->records || (v->fork_capacity && !v->forks) || !v->catalog)goto error;
    why="Cannot read the HFS Plus volume header.";
    if(dolly_block_read(source,headers.volume_start+2u*SECTOR,v->source_header,SECTOR).status!=DOLLY_BLOCK_OK)goto error;
    why=dolly_hfs_plus_read_inventory(source,0,bytes,1,&verified,&bad_id,observed,capture,v,names);
    if(why)goto error;
    if(!same_omissions(approved,observed)){why=changed;goto error;}
    free(observed);
    observed=NULL;
    unsigned char after[SECTOR];
    DollyHfsPlusHeaders after_headers;
    why="The HFS Plus inventory changed during conversion planning.";
    if(dolly_hfs_plus_read_conversion_headers(source,0,bytes,&after_headers) ||
       after_headers.volume_start!=headers.volume_start || after_headers.volume_bytes!=headers.volume_bytes ||
       v->count!=v->capacity || v->next!=plan->used_blocks ||
       report.files!=verified.files || report.folders!=verified.folders ||
       report.files_with_resources!=verified.files_with_resources ||
       report.classic_folder!=verified.classic_folder ||
       strcmp(report.volume_name,verified.volume_name) ||
       u32(v->source_header+40)!=v->source.block || u32(v->source_header+44)!=v->source.blocks ||
       dolly_block_read(source,headers.volume_start+2u*SECTOR,after,SECTOR).status!=DOLLY_BLOCK_OK ||
       memcmp(after,v->source_header,SECTOR))goto error;
    why=validate_aliases(v);
    if(why)goto error;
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
