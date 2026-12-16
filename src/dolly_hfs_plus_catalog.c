#include "dolly_hfs_plus_catalog.h"
#include "dolly_hfs_plus.h"
#include "dolly_hfs_classic_name.h"
#include "dolly_mac_catalog_internal.h"
#include <stdlib.h>
#include <string.h>

enum { PLUS_ROOT=2, PLUS_BITMAP_MAX=512*1024 };
typedef struct PlusItem {
    uint32_t id,parent,children,actual_children;
    unsigned kind,flags,attribute_flags;
    char name[32];
    unsigned char extra_dates[8];
    unsigned char bsd_permissions[16];
} PlusItem;

typedef struct PlusIndex {
    PlusItem *items,*threads;
    unsigned count,thread_count,capacity;
    const MacSpan *span;
    DollyHfsPlusCatalogReport *report;
    unsigned char *claims;
    DollyHfsPlusLossReview *losses;
    MacCatalogRecordFn visit;
    void *visit_ctx;
    uint32_t bad_id,wrapped_legacy;
    unsigned legacy_systems,legacy_finders;
    MacFork legacy_system,legacy_finder;
    MacNameMode names;
    const char *why;
} PlusIndex;

static int inventory_refuse(PlusIndex *c,uint32_t id,const char *why) {
    c->bad_id=id;
    c->why=why;
    return 0;
}

/* Finder creates this exact invisible root artifact on both HFS formats
 * in Classic 8.1. Do not enable arbitrary control bytes for CE. The file
 * record independently corroborates the matching thread's name. */
static int finder_open_folder_name(const unsigned char *in,unsigned length) {
    static const unsigned char test[]="OpenFolderListDF\r";
    if(length!=sizeof(test)-1u)return 0;
    for(unsigned i=0;i<length;i++)
        if(u16(in+2u*i)!=test[i])return 0;
    return 1;
}

/* Diagnose unsupported names before narrowing to one-byte keys.
 * A decomposed Unicode name can fit after encoding even when its UTF-16
 * length exceeds the Classic byte limit. Do not prescribe truncation. */
static const char *plus_catalog_name(char *out,const unsigned char *in,unsigned length,unsigned max,MacNameMode names,int finder_cr) {
    if(!length)return "Empty HFS Plus catalog name.";
    int unicode=0;
    for(unsigned i=0;i<length;i++) {
        unsigned ch=u16(in+2*i);
        if(ch>=0xd800u && ch<=0xdfffu) {
            if(ch>0xdbffu || i+1>=length)
                return "Invalid UTF-16 in an HFS Plus catalog name.";
            const unsigned lo=u16(in+2*(i+1));
            if(lo<0xdc00u || lo>0xdfffu)
                return "Invalid UTF-16 in an HFS Plus catalog name.";
            ++i;
            unicode=1;
        }else if((ch<32 && (ch!=13 || (names!=MAC_NAME_ROMAN && !finder_cr))) || ch==127u || ch==':') {
            return "HFS Plus catalog name contains a control character or path separator.";
        }else if(ch>127u)unicode=1;
    }
    if(names!=MAC_NAME_ASCII) {
        unsigned n=0;
        for(unsigned i=0;i<length;) {
            unsigned used=0;
            unsigned cp=u16(in+2*i), next=i+1<length?u16(in+2*(i+1)):0;
            unsigned ch=names==MAC_NAME_ROMAN?dolly_classic_roman_byte(cp,next,&used):
                                               dolly_classic_polish_byte(cp,next,&used);
            if(!ch) {
                if(max==27u)return names==MAC_NAME_ROMAN?
                    "Volume name is outside the verified Macintosh Roman subset.":
                    "Volume name is outside the experimental Macintosh Central European subset.";
                return names==MAC_NAME_ROMAN?DOLLY_HFS_ROMAN_NAME_REFUSAL:DOLLY_HFS_CE_NAME_REFUSAL;
            }
            if(n>=max)return max==27u?"HFS Standard volume name exceeds 27 bytes.":
                                      "HFS Standard file or folder name exceeds 31 bytes.";
            out[n++]=(char)ch;
            i+=used;
        }
        out[n]=0;
        return NULL;
    }
    if(unicode)return "HFS Plus catalog name requires a Classic text encoding not yet supported for conversion.";
    if(length>max)return max==27u?"HFS Standard volume name exceeds 27 bytes.":
                                  "HFS Standard file or folder name exceeds 31 bytes.";
    for(unsigned i=0;i<length;i++)out[i]=(char)in[2*i+1];
    out[length]=0;
    return NULL;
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
static int start_ownership(PlusIndex *c,const unsigned char *h,MacFork *bitmap,MacFork *catalog,MacFork *attributes) {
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
        if(i==3)*attributes=fork;
        if((i==1 || i==3) && fork.logical) {
            int empty=empty_metadata_tree(v,&fork);
            if(empty<0)
                return inventory_refuse(c,ids[i],"Cannot verify an HFS Plus metadata tree.");
            if(!empty && (i==1 || !c->losses))return inventory_refuse(c,ids[i],i==1?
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
        if(chars>255 || length<10u+2u*chars)
            return inventory_refuse(c,parent,"Malformed HFS Plus catalog thread name.");
        int finder_cr=c->names==MAC_NAME_CE && kind==4 && thread->parent==PLUS_ROOT &&
                      finder_open_folder_name(r+10,chars);
        const char *name_error=plus_catalog_name(thread->name,r+10,chars,
                                                parent==PLUS_ROOT?27u:31u,c->names,finder_cr);
        if(name_error)return inventory_refuse(c,parent,name_error);
        return 1;
    }
    uint32_t id=u32(r+8);
    if(c->count>=c->capacity || (id<16 && !(id==PLUS_ROOT && kind==1 && parent==1)))
        return inventory_refuse(c,id,"Invalid catalog ID or item count.");
    PlusItem *item=&c->items[c->count++];
    *item=(PlusItem){.id=id,.parent=parent,.children=kind==1?u32(r+4):0u,.kind=kind};
    int finder_cr=c->names==MAC_NAME_CE && kind==2 && parent==PLUS_ROOT &&
                  finder_open_folder_name(name,namelen) && !memcmp(r+48,"FOLDMACS",8) &&
                  (u16(r+56)&0x4000u) && !u64(r+88) && u64(r+168);
    const char *name_error=plus_catalog_name(item->name,name,namelen,
                                            id==PLUS_ROOT?27u:31u,c->names,finder_cr);
    if(name_error)return inventory_refuse(c,id,name_error);
    /* Do not silently drop HFS+ catalog features. At this stage only
     * the classic lock and thread bits (Apple hfs_format.h) are modeled. */
    item->flags=u16(r+2);
    if(c->claims && (item->flags & ~(c->losses?15u:3u)))
        return inventory_refuse(c,id,"Catalog flags indicate unsupported attributes or metadata.");
    unsigned mode=u16(r+42)&0xf000u;
    if(mode && mode!=(kind==1?0x4000u:0x8000u))
        return inventory_refuse(c,id,"Special file type is outside the initial conversion subset.");
    if(c->losses)memcpy(item->extra_dates,r+20,sizeof(item->extra_dates));
    else if(c->visit && (u32(r+20) || u32(r+24)))
        return inventory_refuse(c,id,"Unrepresentable HFS Plus timestamps; no file was created.");
    if(c->visit || c->losses) {
        const unsigned rwx=u16(r+42)&0x01ffu;
        const int has_permissions=u32(r+32) || u32(r+36) || rwx;
        /* Apple TN1150 reserves BSD permissions in Classic. Documented
         * ordinary owner/group and rwx bits are reviewable, not special
         * mode bits, flags, links, device IDs or ambiguous zero file type. */
        if(u16(r+40) || (u16(r+42)&0x0e00u) || u32(r+44) ||
           (has_permissions && !mode))
            return inventory_refuse(c,id,"Unsupported HFS Plus BSD flags or special metadata; cannot omit safely.");
        if(has_permissions) {
            if(!c->losses)return inventory_refuse(c,id,"Unrepresentable HFS Plus BSD permissions; no file was created.");
            memcpy(item->bsd_permissions,r+32,sizeof(item->bsd_permissions));
        }
    }
    if(c->visit && !c->visit(c->visit_ctx,parent,(const unsigned char *)item->name,(unsigned)strlen(item->name),kind,r,length))
        return inventory_refuse(c,id,"Catalog item is outside the initial HFS Standard writer subset.");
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
    if(c->wrapped_legacy && parent==c->wrapped_legacy) {
        if(!memcmp(r+48,"zsys",4)) {
            if(++c->legacy_systems==1u && !memcmp(r+52,"MACS",4) &&
               !strcmp(item->name,"System"))c->legacy_system=resource;
        }else if(!memcmp(r+48,"FNDR",4)) {
            if(++c->legacy_finders==1u && !memcmp(r+52,"MACS",4) &&
               !strcmp(item->name,"Finder"))c->legacy_finder=data.logical?data:resource;
        }
    }
    report->files++;
    if(resource.logical)report->files_with_resources++;
    report->data_bytes+=data.logical;
    report->resource_bytes+=resource.logical;
    for(unsigned i=0;i<DOLLY_HFS_LAYOUT_SIZE_CLASSES;i++) {
        uint32_t block_bytes=SECTOR<<i;
        report->target_fork_blocks[i]+=(data.logical+block_bytes-1u)/block_bytes+
                                       (resource.logical+block_bytes-1u)/block_bytes;
    }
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

static int classic_names_equal(const char *a,const char *b,MacNameMode names) {
    while(*a && *b) {
        unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;
        if(names==MAC_NAME_ROMAN) {
            x=dolly_classic_roman_rank(x);
            y=dolly_classic_roman_rank(y);
        }else {
            if(x>='A' && x<='Z')x+='a'-'A';
            if(y>='A' && y<='Z')y+='a'-'A';
        }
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
            if(item->parent==c->items[j].parent && classic_names_equal(item->name,c->items[j].name,c->names))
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

static int item_path(PlusIndex *c,const PlusItem *item,char out[256]) {
    const PlusItem *part=item;
    size_t size=0;
    out[0]=0;
    /* The hierarchy was already verified by inventory_validate. */
    while(part) {
        size_t n=strlen(part->name);
        size_t add=n+(size!=0);
        if(add>255-size)return 0;
        for(size_t i=size+1;i>0;--i)out[add+i-1]=out[i-1];
        memcpy(out,part->name,n);
        if(size)out[n]=':';
        size+=add;
        if(part->id==PLUS_ROOT)return 1;
        part=inventory_find(c,part->parent);
    }
    return 0;
}

static int append_loss(PlusIndex *c,const PlusItem *item,DollyHfsPlusLossKind kind,
                       const char *name,const unsigned char *value,unsigned value_bytes) {
    uint32_t id=item->id;
    for(unsigned i=0;i<c->losses->count;i++) {
        const DollyHfsPlusLoss *row=&c->losses->items[i];
        if(row->catalog_id==id && row->kind==kind)
            return inventory_refuse(c,id,"Duplicate HFS Plus attribute record.");
    }
    if(c->losses->count>=DOLLY_HFS_PLUS_LOSS_LIMIT)
        return inventory_refuse(c,id,"Too many HFS Plus omissions for one complete review.");
    DollyHfsPlusLoss *row=&c->losses->items[c->losses->count];
    if(!item_path(c,item,row->path))
        return inventory_refuse(c,id,"HFS Plus item path is too long to show in full.");
    row->catalog_id=id;
    row->value_bytes=value_bytes;
    row->kind=kind;
    strcpy(row->attribute,name);
    dolly_sha256_once(value,row->value_bytes,row->value_sha256);
    c->losses->count++;
    return 1;
}

static int loss_record(void *context,const unsigned char *record,unsigned length) {
    PlusIndex *c=context;
    if(length<14)return inventory_refuse(c,8,"Truncated HFS Plus attribute key.");
    unsigned key=u16(record),chars=u16(record+12);
    uint32_t id=u32(record+4);
    if(u16(record+2) || !chars || chars>127 || key!=12u+chars*2u || key+2u>length)
        return inventory_refuse(c,id,"Invalid HFS Plus attribute key.");
    PlusItem *item=inventory_find(c,id);
    if(!item)return inventory_refuse(c,id,"HFS Plus attribute has no catalog owner.");
    char name[128];
    /* Use unambiguous ASCII labels for this first set of named attributes. */
    for(unsigned i=0;i<chars;i++) {
        unsigned ch=u16(record+14+2*i);
        if(ch<33 || ch>126)
            return inventory_refuse(c,id,"HFS Plus attribute name is outside the reviewable subset.");
        name[i]=(char)ch;
    }
    name[chars]=0;
    const unsigned char *value=record+key+2u;
    unsigned value_length=length-key-2u;
    if(u32(record+8) || value_length<16 || u32(value)!=0x10u ||
       u32(value+4) || u32(value+8) || u32(value+12)>value_length-16u ||
       (uint64_t)value_length-16u>u32(value+12)+1ull)
        return inventory_refuse(c,id,"Malformed or non-inline HFS Plus attribute cannot be omitted safely.");
    DollyHfsPlusLossKind kind;
    if(!strcmp(name,"com.apple.metadata:_kMDItemUserTags"))kind=DOLLY_HFS_PLUS_FINDER_TAGS;
    else if(!strcmp(name,"com.apple.metadata:kMDItemFinderComment"))kind=DOLLY_HFS_PLUS_FINDER_COMMENT;
    else if(!strcmp(name,"com.apple.system.Security"))kind=DOLLY_HFS_PLUS_ACL;
    else if(!strcmp(name,"com.apple.decmpfs") || !strcmp(name,"com.apple.ResourceFork") ||
            !strcmp(name,"com.apple.FinderInfo"))
        return inventory_refuse(c,id,"HFS Plus attribute may contain file data or Finder information; cannot omit it.");
    else return inventory_refuse(c,id,"Unknown HFS Plus attribute; no verified omission rule.");
    if(!append_loss(c,item,kind,name,value+16,u32(value+12)))return 0;
    item->attribute_flags|=kind==DOLLY_HFS_PLUS_ACL?12u:4u;
    return 1;
}

/* finderInfo[0] can also refer to an OS X directory. Do not infer
 * blessing from a name. Preserve the original mirrored legacy case.
 * Apple TN1150 allows an alternate HFS Plus header to omit mutable
 * Finder state: a verified Classic wrapper with a zero alternate hint
 * additionally needs unique local 8.1 System and Finder payloads. */
static void recover_legacy_blessing(PlusIndex *c,const unsigned char *h,const MacFork *catalog) {
    const uint32_t candidate=u32(h+80);
    if(c->report->classic_folder || !candidate || candidate==u32(h+100))return;
    const PlusItem *folder=inventory_find(c,candidate);
    if(!folder || folder->kind!=1)return;
    unsigned char alt[SECTOR],edge;
    const MacSpan *v=c->span;
    if(!dolly_mac_span_read(v,v->bytes-2u*SECTOR,alt,sizeof(alt)) ||
       u16(alt)!=0x482b || u16(alt+2)!=4 ||
       u32(alt+92) || u32(alt+100)==candidate)return;
    const uint32_t alternate_hint=u32(alt+80);
    if(alternate_hint==candidate) {
        if(dolly_mac_catalog_system(v,catalog,1,candidate).status
           !=DOLLY_MAC_SYSTEM_VERSION_FOUND)return;
    }else {
        if(alternate_hint || c->wrapped_legacy!=candidate || !c->report->ownership_verified ||
           u32(h+100) || u32(alt+100) || c->legacy_systems!=1u || c->legacy_finders!=1u ||
           !c->legacy_system.logical || !c->legacy_finder.logical ||
           !dolly_mac_read_system_boot(v,&c->legacy_system,NULL) ||
           !dolly_mac_read_fork(v,&c->legacy_finder,0,&edge,1) ||
           !dolly_mac_read_fork(v,&c->legacy_finder,c->legacy_finder.logical-1u,&edge,1))return;
    }
    c->report->classic_folder=candidate;
    strcpy(c->report->classic_name,folder->name);
}

static int review_losses(PlusIndex *c,const MacFork *attributes) {
    if(attributes->logical) {
        int empty=empty_metadata_tree(c->span,attributes);
        if(empty<0)return inventory_refuse(c,8,"Cannot verify the HFS Plus Attributes tree.");
        if(!empty && !dolly_mac_walk_leaves(c->span,attributes,1,loss_record,c))
            return c->why?0:inventory_refuse(c,8,"HFS Plus Attributes leaf chain is invalid or unreadable.");
    }
    for(unsigned i=0;i<c->count;i++) {
        PlusItem *item=&c->items[i];
        /* These two dates have no Classic equivalent (Apple TN1150).
         * Approval covers both on-disk values, even if only one is set. */
        const unsigned char *dates=item->extra_dates;
        if((u32(dates) || u32(dates+4)) &&
           !append_loss(c,item,DOLLY_HFS_PLUS_EXTRA_DATES,
                        "attributeModDate / accessDate",dates,8))
            return 0;
        const unsigned char *bsd=item->bsd_permissions;
        if((u32(bsd) || u32(bsd+4) || (u16(bsd+10)&0x01ffu)) &&
           !append_loss(c,item,DOLLY_HFS_PLUS_BSD_PERMS,
                        "BSD owner ID / group ID / rwx",bsd,sizeof(item->bsd_permissions)))
            return 0;
        /* Some systems set the attributes bit for an ACL, too. Require
         * evidence of an ACL for the security bit and of attributes for
         * a marked object; never silently accept flags with no record. */
        if(((item->flags^item->attribute_flags)&8u) ||
           (!(item->flags&12u)!=!(item->attribute_flags&12u)))
            return inventory_refuse(c,item->id,"Catalog attribute flags do not match the Attributes tree.");
    }
    return 1;
}

const char *dolly_hfs_plus_read_inventory(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                         int audit_ownership,DollyHfsPlusCatalogReport *out,
                                         uint32_t *bad_id,DollyHfsPlusLossReview *loss_review,
                                         MacCatalogRecordFn visit,void *visit_ctx,MacNameMode names) {
    unsigned char h[SECTOR];
    MacFork catalog,bitmap={0},attributes={0};
    uint32_t budget=MAX_TREE_SCAN;
    DollyHfsPlusCatalogReport report={0};
    if(!out || !bad_id)return "Missing catalog report.";
    *out=(DollyHfsPlusCatalogReport){0};
    *bad_id=0;
    if(loss_review)loss_review->count=0;
    if(loss_review && !audit_ownership)return "Omission review requires allocation verification.";
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       !fits(start,bytes,dolly_block_size(source)))return "Invalid catalog source range.";
    DollyHfsPlusHeaders headers;
    const char *header_error=dolly_hfs_plus_read_conversion_headers(source,start,bytes,&headers);
    if(header_error)return header_error;
    bytes=headers.volume_bytes;
    MacSpan volume={.source=source,.start=headers.volume_start,.bytes=bytes,.budget=&budget};
    if(!dolly_mac_span_read(&volume,2u*SECTOR,h,SECTOR) || u16(h)!=0x482b || u16(h+2)!=4)
        return "Cannot read the HFS Plus volume header.";
    volume.block=u32(h+40);
    volume.blocks=u32(h+44);
    if(volume.block<SECTOR || volume.block%SECTOR ||
       (uint64_t)volume.block*volume.blocks!=bytes ||
       !dolly_mac_inline_fork(&volume,&catalog,1,h+288,u64(h+272)))
        return "Catalog is out of bounds or needs extent overflow.";
    const uint64_t items=(uint64_t)u32(h+32)+u32(h+36)+1u;
    if(items>DOLLY_HFS_PLUS_CATALOG_LIMIT)return "Catalog exceeds the initial conversion item limit.";
    PlusIndex c={.capacity=(unsigned)items,.span=&volume,.report=&report,.losses=loss_review,
                 .visit=visit,.visit_ctx=visit_ctx,.names=names,
                 .wrapped_legacy=headers.volume_start!=start && !u32(h+92)?u32(h+80):0};
    c.items=calloc(c.capacity,sizeof(*c.items));
    c.threads=calloc(c.capacity,sizeof(*c.threads));
    const char *why=NULL;
    if(!c.items || !c.threads)why="Not enough memory to inspect the catalog.";
    else if(audit_ownership && !start_ownership(&c,h,&bitmap,&catalog,&attributes))why=c.why;
    else if(!dolly_mac_walk_catalog(&volume,&catalog,1,inventory_record,&c))
        why=c.why?c.why:"Catalog leaf chain is invalid, unreadable or outside the scan limit.";
    else if(!inventory_validate(&c,u32(h+92)))why=c.why;
    else if(report.files!=u32(h+32) || report.folders!=u32(h+36))
        why="Catalog file and directory totals differ from the volume header.";
    else if(loss_review && !review_losses(&c,&attributes))why=c.why;
    else if(audit_ownership && !finish_ownership(&c,&bitmap,u32(h+48)))why=c.why;
    if(!why) {
        recover_legacy_blessing(&c,h,&catalog);
        *out=report;
    }
    else if(loss_review)loss_review->count=0;
    *bad_id=c.bad_id;
    free(c.claims);
    free(c.threads);
    free(c.items);
    return why;
}

const char *dolly_hfs_plus_inspect_catalog(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                          int audit_ownership,DollyHfsPlusCatalogReport *out,
                                          uint32_t *bad_id,DollyHfsPlusLossReview *loss_review) {
    return dolly_hfs_plus_read_inventory(source,start,bytes,audit_ownership,out,bad_id,loss_review,NULL,NULL,MAC_NAME_ASCII);
}
