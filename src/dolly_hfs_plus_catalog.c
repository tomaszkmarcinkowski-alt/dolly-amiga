#include "dolly_hfs_plus_catalog.h"
#include "dolly_mac_catalog_internal.h"
#include <stdlib.h>
#include <string.h>

enum { PLUS_CATALOG_ITEMS=1024, PLUS_ROOT=2, PLUS_BITMAP_MAX=512*1024 };
typedef struct PlusItem {
    uint32_t id,parent,children,actual_children;
    unsigned kind;
    char name[32];
} PlusItem;

typedef struct PlusIndex {
    PlusItem *items,*threads;
    unsigned count,thread_count,capacity;
    const MacSpan *span;
    DollyHfsPlusCatalogReport *report;
    unsigned char *claims;
    uint32_t bad_id;
    const char *why;
} PlusIndex;

static int inventory_refuse(PlusIndex *c,uint32_t id,const char *why) {
    c->bad_id=id;
    c->why=why;
    return 0;
}

static int plus_ascii_name(char *out,const unsigned char *in,unsigned length,unsigned max) {
    if(!length || length>max)return 0;
    for(unsigned i=0;i<length;i++) {
        unsigned ch=u16(in+2*i);
        if(ch<32 || ch>126 || ch==':')return 0;
        out[i]=(char)ch;
    }
    out[length]=0;
    return 1;
}

static int inline_exact_fork(const MacSpan *v,const unsigned char *r,MacFork *fork) {
    uint64_t logical=u64(r);
    uint32_t blocks=u32(r+12);
    if(!logical) {
        if(blocks)return 0;
        for(unsigned i=16;i<80;i++)if(r[i])return 0;
        *fork=(MacFork){0};
        return 1;
    }
    uint64_t sum=0;
    if(!dolly_mac_inline_fork(v,fork,1,r+16,logical))return 0;
    for(unsigned i=0;i<8;i++)sum+=fork->length[i];
    return blocks==sum;
}

static int claim_blocks(PlusIndex *c,uint32_t id,uint32_t first,uint32_t n) {
    if(!c->claims)return 1;
    if(!fits(first,n,c->span->blocks))
        return inventory_refuse(c,id,"Allocation claim is outside the HFS Plus volume.");
    for(uint32_t block=first;block<first+n;++block) {
        unsigned bit=0x80u>>(block%8u);
        if(c->claims[block/8u]&bit)
            return inventory_refuse(c,id,"Overlapping HFS Plus allocation claims.");
        c->claims[block/8u]|=(unsigned char)bit;
    }
    return 1;
}

static int claim_fork(PlusIndex *c,uint32_t id,const MacFork *fork) {
    for(unsigned i=0;i<8;i++)
        if(!claim_blocks(c,id,fork->first[i],fork->length[i]))return 0;
    return 1;
}

static int empty_metadata_tree(const MacSpan *v,const MacFork *fork) {
    unsigned char h[SECTOR];
    if(!dolly_mac_read_fork(v,fork,0,h,sizeof(h)) ||
       h[8]!=1 || h[9]!=0 || u16(h+10)!=3 || u32(h+4))return -1;
    unsigned node=u16(h+32);
    uint32_t nodes=u32(h+36);
    if(node<SECTOR || (node&(node-1u)) || !nodes || (uint64_t)node*nodes!=fork->logical)
        return -1;
    if(u16(h+14) || u32(h+16) || u32(h+20) || u32(h+24) || u32(h+28))return 0;
    return 1;
}

/* Apple's TN1150 reserves the first three sectors and the last two,
 * rounded out to full HFS Plus allocation blocks. Claim their union. */
static int start_ownership(PlusIndex *c,const unsigned char *h,MacFork *bitmap,MacFork *catalog) {
    const MacSpan *v=c->span;
    uint64_t map_bytes=((uint64_t)v->blocks+7u)/8u;
    if(map_bytes>PLUS_BITMAP_MAX)
        return inventory_refuse(c,0u,"HFS Plus allocation map exceeds the initial audit limit.");
    c->claims=calloc((size_t)map_bytes,1);
    if(!c->claims)return inventory_refuse(c,0u,"Not enough memory to verify HFS Plus allocation.");
    uint32_t end_first=(uint32_t)((1535u+(uint64_t)v->block)/v->block);
    uint32_t start_last=(uint32_t)((v->bytes-2u*SECTOR)/v->block);
    if(start_last<end_first)start_last=end_first;
    if(!claim_blocks(c,0u,0u,end_first) || !claim_blocks(c,0u,start_last,v->blocks-start_last))
        return 0;
    /* Special CNIDs: allocation=6, extents=3, catalog=4, attributes=8, startup=7. */
    static const unsigned ids[]={6,3,4,8,7};
    for(unsigned i=0;i<5;i++) {
        MacFork fork;
        if(!inline_exact_fork(v,h+112+i*80,&fork))
            return inventory_refuse(c,ids[i],"A metadata fork is invalid or needs extent overflow.");
        if((i<=2 && !fork.logical) || (i==0 && fork.logical<map_bytes))
            return inventory_refuse(c,ids[i],"An essential HFS Plus metadata fork is missing or truncated.");
        if(i==4 && fork.logical)
            return inventory_refuse(c,ids[i],"A populated HFS Plus startup file cannot be carried across.");
        if(!claim_fork(c,ids[i],&fork))return 0;
        if(i==0)*bitmap=fork;
        if(i==2)*catalog=fork;
        if((i==1 || i==3) && fork.logical) {
            int empty=empty_metadata_tree(v,&fork);
            if(empty<0)
                return inventory_refuse(c,ids[i],"Cannot verify an HFS Plus metadata tree.");
            if(!empty)return inventory_refuse(c,ids[i],i==1?
                "Extent overflow or bad-block records are outside the initial conversion subset.":
                "Extended attributes are outside the initial conversion subset.");
        }
    }
    return 1;
}

static int finish_ownership(PlusIndex *c,const MacFork *bitmap,uint32_t recorded_free) {
    unsigned char found[SECTOR];
    uint32_t blocks=c->span->blocks;
    uint32_t map_bytes=(blocks+7u)/8u,used=0;
    for(uint32_t off=0;off<map_bytes;) {
        uint32_t n=map_bytes-off;
        if(n>sizeof(found))n=sizeof(found);
        if(!dolly_mac_read_fork(c->span,bitmap,off,found,n))
            return inventory_refuse(c,6u,"Cannot read the HFS Plus allocation bitmap.");
        for(unsigned j=0;j<n;j++) {
            unsigned mask=0xffu;
            if(off+j==map_bytes-1u && blocks%8u)mask=(0xffu<<(8u-blocks%8u))&0xffu;
            unsigned on_disk=found[j]&mask,claimed=c->claims[off+j]&mask;
            if(claimed&~on_disk)
                return inventory_refuse(c,6u,"A claimed HFS Plus block is marked free.");
            if(on_disk&~claimed)
                return inventory_refuse(c,6u,"An allocated HFS Plus block has no supported owner.");
            while(on_disk) {
                ++used;
                on_disk&=on_disk-1u;
            }
        }
        off+=n;
    }
    if(blocks-used!=recorded_free)
        return inventory_refuse(c,6u,"HFS Plus free-block count does not match the bitmap.");
    c->report->used_blocks=used;
    c->report->free_blocks=blocks-used;
    c->report->ownership_verified=1;
    return 1;
}

static int inventory_record(void *context,uint32_t parent,const unsigned char *name,
                            unsigned namelen,unsigned kind,const unsigned char *r,unsigned length) {
    PlusIndex *c=context;
    DollyHfsPlusCatalogReport *report=c->report;
    if(kind==3 || kind==4) {
        if(namelen || length<10 || c->thread_count>=c->capacity)
            return inventory_refuse(c,parent,"Malformed or excess HFS+ catalog thread.");
        PlusItem *thread=&c->threads[c->thread_count++];
        thread->id=parent;
        thread->parent=u32(r+4);
        thread->kind=kind-2;
        unsigned chars=u16(r+8);
        if(chars>255 || length<10u+2u*chars ||
           !plus_ascii_name(thread->name,r+10,chars,parent==PLUS_ROOT?27u:31u))
            return inventory_refuse(c,parent,"Catalog thread name is outside the initial HFS Standard subset.");
        return 1;
    }
    uint32_t id=u32(r+8);
    if(c->count>=c->capacity || (id<16 && !(id==PLUS_ROOT && kind==1 && parent==1)))
        return inventory_refuse(c,id,"Invalid catalog ID or item count.");
    PlusItem *item=&c->items[c->count++];
    *item=(PlusItem){.id=id,.parent=parent,.children=kind==1?u32(r+4):0u,.kind=kind};
    if(!plus_ascii_name(item->name,name,namelen,id==PLUS_ROOT?27u:31u))
        return inventory_refuse(c,id,"Name cannot be copied unchanged in the initial ASCII subset.");
    /* Do not silently drop HFS+ catalog features. At this stage only
     * the classic lock and thread bits (Apple hfs_format.h) are modeled. */
    if(c->claims && (u16(r+2)&~3u))
        return inventory_refuse(c,id,"Catalog flags indicate unsupported attributes or metadata.");
    unsigned mode=u16(r+42)&0xf000u;
    if(mode && mode!=(kind==1?0x4000u:0x8000u))
        return inventory_refuse(c,id,"Special file type is outside the initial conversion subset.");
    if(kind==1) {
        if(id!=PLUS_ROOT)report->folders++;
        return 1;
    }
    if(!memcmp(r+48,"hlnk",4) || !memcmp(r+48,"fdrp",4))
        return inventory_refuse(c,id,"Hard links are outside the initial conversion subset.");
    MacFork data,resource;
    if(!inline_exact_fork(c->span,r+88,&data) || !inline_exact_fork(c->span,r+168,&resource))
        return inventory_refuse(c,id,"A file fork is invalid or needs extent overflow.");
    if(data.logical>0x7fffffffu || resource.logical>0x7fffffffu)
        return inventory_refuse(c,id,"A file fork exceeds the initial Classic HFS size limit.");
    if(!claim_fork(c,id,&data) || !claim_fork(c,id,&resource))return 0;
    report->files++;
    if(resource.logical)report->files_with_resources++;
    report->data_bytes+=data.logical;
    report->resource_bytes+=resource.logical;
    return 1;
}

static int by_cnid(const void *pa,const void *pb) {
    const PlusItem *a=pa,*b=pb;
    return a->id<b->id?-1:a->id>b->id;
}

static PlusItem *inventory_find(PlusIndex *c,uint32_t id) {
    PlusItem k={.id=id};
    return bsearch(&k,c->items,c->count,sizeof(k),by_cnid);
}

static int caseless_ascii_equal(const char *a,const char *b) {
    while(*a && *b) {
        unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;
        if(x>='A' && x<='Z')x+='a'-'A';
        if(y>='A' && y<='Z')y+='a'-'A';
        if(x!=y)return 0;
    }
    return !*a && !*b;
}

static int inventory_validate(PlusIndex *c,uint32_t blessed) {
    DollyHfsPlusCatalogReport *r=c->report;
    if(c->count!=c->capacity || c->thread_count!=c->count)
        return inventory_refuse(c,0,"Catalog count or thread count differs from the volume header.");
    qsort(c->items,c->count,sizeof(*c->items),by_cnid);
    qsort(c->threads,c->thread_count,sizeof(*c->threads),by_cnid);
    if(c->items[0].id!=PLUS_ROOT)return inventory_refuse(c,PLUS_ROOT,"Missing root catalog folder.");
    for(unsigned i=0;i<c->count;i++) {
        PlusItem *item=&c->items[i],*thread=&c->threads[i];
        if((i && item->id==c->items[i-1].id) || item->id!=thread->id ||
           item->parent!=thread->parent || item->kind!=thread->kind ||
           strcmp(item->name,thread->name))
            return inventory_refuse(c,item->id,"Catalog item and thread do not agree.");
        if(item->id!=PLUS_ROOT) {
            PlusItem *parent=inventory_find(c,item->parent);
            if(!parent || parent->kind!=1)
                return inventory_refuse(c,item->id,"Missing or invalid parent folder.");
            parent->actual_children++;
            PlusItem *ancestor=parent;
            unsigned depth=0;
            while(ancestor->id!=PLUS_ROOT) {
                if(++depth>c->count || !(ancestor=inventory_find(c,ancestor->parent)) ||
                   ancestor->kind!=1)
                    return inventory_refuse(c,item->id,"Catalog ancestry does not reach the root.");
            }
        }
        for(unsigned j=0;j<i;j++)
            if(item->parent==c->items[j].parent && caseless_ascii_equal(item->name,c->items[j].name))
                return inventory_refuse(c,item->id,"Names collide in the same HFS Standard directory.");
    }
    for(unsigned i=0;i<c->count;i++) {
        PlusItem *item=&c->items[i];
        if(item->kind==1 && item->children!=item->actual_children)
            return inventory_refuse(c,item->id,"Folder child count is inconsistent.");
    }
    strcpy(r->volume_name,c->items[0].name);
    if(blessed) {
        const PlusItem *folder=inventory_find(c,blessed);
        if(!folder || folder->kind!=1)
            return inventory_refuse(c,blessed,"Classic blessing does not resolve to a catalog directory.");
        r->classic_folder=blessed;
        strcpy(r->classic_name,folder->name);
    }
    return 1;
}

const char *dolly_hfs_plus_inspect_catalog(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                          int audit_ownership,DollyHfsPlusCatalogReport *out,
                                          uint32_t *bad_id) {
    unsigned char h[SECTOR];
    MacFork catalog,bitmap={0};
    uint32_t budget=MAX_TREE_SCAN;
    DollyHfsPlusCatalogReport report={0};
    if(!out || !bad_id)return "Missing catalog report.";
    *out=(DollyHfsPlusCatalogReport){0};
    *bad_id=0;
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       !fits(start,bytes,dolly_block_size(source)))return "Invalid catalog source range.";
    MacSpan volume={.source=source,.start=start,.bytes=bytes,.budget=&budget};
    if(!dolly_mac_span_read(&volume,2u*SECTOR,h,SECTOR) || u16(h)!=0x482b || u16(h+2)!=4)
        return "Cannot read the HFS Plus volume header.";
    volume.block=u32(h+40);
    volume.blocks=u32(h+44);
    if(volume.block<SECTOR || volume.block%SECTOR ||
       (uint64_t)volume.block*volume.blocks!=bytes ||
       !dolly_mac_inline_fork(&volume,&catalog,1,h+288,u64(h+272)))
        return "Catalog is out of bounds or needs extent overflow.";
    const uint64_t items=(uint64_t)u32(h+32)+u32(h+36)+1u;
    if(items>PLUS_CATALOG_ITEMS)return "Catalog exceeds the initial conversion item limit.";
    PlusIndex c={.capacity=(unsigned)items,.span=&volume,.report=&report};
    c.items=calloc(c.capacity,sizeof(*c.items));
    c.threads=calloc(c.capacity,sizeof(*c.threads));
    const char *why=NULL;
    if(!c.items || !c.threads)why="Not enough memory to inspect the catalog.";
    else if(audit_ownership && !start_ownership(&c,h,&bitmap,&catalog))why=c.why;
    else if(!dolly_mac_walk_catalog(&volume,&catalog,1,inventory_record,&c))
        why=c.why?c.why:"Catalog leaf chain is invalid, unreadable or outside the scan limit.";
    else if(!inventory_validate(&c,u32(h+92)))why=c.why;
    else if(report.files!=u32(h+32) || report.folders!=u32(h+36))
        why="Catalog file and directory totals differ from the volume header.";
    else if(audit_ownership && !finish_ownership(&c,&bitmap,u32(h+48)))why=c.why;
    if(!why)*out=report;
    *bad_id=c.bad_id;
    free(c.claims);
    free(c.threads);
    free(c.items);
    return why;
}
