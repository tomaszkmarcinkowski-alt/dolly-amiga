#ifndef DOLLY_UNFORMAT_RESTART_VIEW_H
#define DOLLY_UNFORMAT_RESTART_VIEW_H

#include "dolly_unformat_ffs_selective.h"
#include <string.h>

/* Read-only scan and planning view after validating and inhibiting the exact supported OFS/FFS PART.
 * The executor must authenticate raw on-disk bytes independently of this view. */
typedef struct DollyUnformatRestartView {
    DollyBlockSource *raw;
    uint64_t start;
    uint32_t dos_type; /* From the validated RDB PART, never guessed from ABRT. */
    const DollyVetRootChecksumPlan *patch;
    unsigned patch_count;
} DollyUnformatRestartView;

static inline DollyBlockReadResult dolly_unformat_restart_read(void *context,
        uint64_t offset,void *buffer,size_t bytes) {
    DollyUnformatRestartView *view=context;
    DollyBlockReadResult r=dolly_block_read(view->raw,offset,buffer,bytes);
    if(r.status!=DOLLY_BLOCK_OK || !bytes)return r;
    if(offset<view->start+4u && offset+bytes>view->start) {
        const size_t at=offset<view->start?(size_t)(view->start-offset):0;
        const size_t from=offset>view->start?(size_t)(offset-view->start):0;
        const size_t size=bytes-at<4u-from?bytes-at:4u-from;
        if(memcmp((unsigned char *)buffer+at,&"ABRT"[from],size))
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        const unsigned char signature[4]={'D','O','S',(unsigned char)view->dos_type};
        memcpy((unsigned char *)buffer+at,signature+from,size);
    }
    for(unsigned i=0;i<view->patch_count;++i) {
        const DollyVetRootChecksumPlan *p=view->patch+i;
        if(offset>=p->offset+512u || offset+bytes<=p->offset)continue;
        const uint64_t first=offset>p->offset?offset:p->offset;
        const uint64_t last=offset+bytes<p->offset+512u?offset+bytes:p->offset+512u;
        const size_t at=(size_t)(first-offset),from=(size_t)(first-p->offset),n=(size_t)(last-first);
        if(memcmp((unsigned char *)buffer+at,p->before+from,n))
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        memcpy((unsigned char *)buffer+at,p->after+from,n);
    }
    return r;
}

static inline DollyBlockStatus dolly_unformat_restart_open(DollyUnformatRestartView *view,
        DollyBlockCloseFn no_close,DollyBlockSource **source) {
    if(!view || !source || !dolly_unformat_selective_staged_type(view->dos_type))return DOLLY_BLOCK_EINVAL;
    const uint64_t size=dolly_block_size(view->raw);
    if(view->start>size || size-view->start<512u || view->start%512u)
        return DOLLY_BLOCK_ERANGE;
    unsigned char marker[4];
    DollyBlockReadResult r=dolly_block_read(view->raw,view->start,marker,sizeof(marker));
    if(r.status!=DOLLY_BLOCK_OK)return r.status;
    if(memcmp(marker,"ABRT",4))return DOLLY_BLOCK_EINVAL;
    return dolly_block_open_backend(size,dolly_unformat_restart_read,no_close,view,source);
}
static inline uint32_t dolly_restart_word(const unsigned char *p,unsigned word) {
    p+=4u*word;
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}

static inline void dolly_restart_put(unsigned char *p,unsigned word,uint32_t v) {
    p+=4u*word;p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}

typedef enum {
    DOLLY_RESTART_NO_OVERLAY=0,DOLLY_RESTART_DIRTY_ROOT,DOLLY_RESTART_FINAL_ROOT
} DollyUnformatRestartRoot;

/* Recognize a checksummed dirty empty root or valid nonempty root.
 * The derived empty version is a planning hypothesis, never authorization. */
static inline DollyUnformatRestartRoot dolly_unformat_restart_root(DollyBlockSource *boot_view,
        const DollyVetLayout *layout,DollyVetRootChecksumPlan *patch) {
    if(!layout || !dolly_unformat_selective_staged_type(layout->dos_type) ||
       !dolly_vet_root_sector_offset(boot_view,layout,&patch->offset) ||
       dolly_block_read(boot_view,patch->offset,patch->before,512u).status!=DOLLY_BLOCK_OK)return 0;
    const unsigned char *p=patch->before;
    if(dolly_restart_word(p,0)!=2u || dolly_restart_word(p,3)!=72u ||
       dolly_restart_word(p,104) || dolly_restart_word(p,127)!=1u)return 0;
    const uint32_t flag=dolly_restart_word(p,78);
    uint32_t sum=0,buckets=0;
    for(unsigned i=0;i<128u;++i) {
        const uint32_t w=dolly_restart_word(p,i);
        if(i>=6u && i<78u)buckets|=w;
        sum+=w;
    }
    if(sum || (buckets?flag!=UINT32_MAX:flag!=0u))return 0;
    memcpy(patch->after,p,512u);
    for(unsigned i=6u;i<78u;++i)dolly_restart_put(patch->after,i,0u);
    dolly_restart_put(patch->after,78u,UINT32_MAX);
    sum=0;
    for(unsigned i=0;i<128u;++i)if(i!=5u)sum+=dolly_restart_word(patch->after,i);
    dolly_restart_put(patch->after,5u,0u-sum);
    return buckets?DOLLY_RESTART_FINAL_ROOT:DOLLY_RESTART_DIRTY_ROOT;
}
/* The empty root owns itself, its direct bitmap pages and, on cached
 * volumes, its one verified empty cache. Leave bitmap padding unchanged.
 * Any normalized page must be matched against
 * an exact before/after image again before it can authorize writes. */
static inline int dolly_unformat_restart_empty_maps(DollyBlockSource *boot_view,
        const DollyVetLayout *layout,DollyVetRootChecksumPlan *patch,unsigned *count) {
    const uint32_t per_map=4064u,blocks=(uint32_t)(layout->length/512u);
    const uint32_t pages=(blocks-layout->reserved-1u)/per_map+1u;
    if(pages>DOLLY_VET_BITMAP_MAX_PAGES || pages>25u)return 0;
    uint32_t owned[27];
    owned[0]=(uint32_t)((patch[0].offset-layout->start)/512u);
    const unsigned char *root=patch[0].before;
    for(unsigned m=0;m<25u;++m) {
        const uint32_t b=dolly_restart_word(root,79u+m);
        if(m>=pages){if(b)return 0;continue;}
        if(b<layout->reserved || b>=blocks)return 0;
        for(unsigned j=0;j<=m;++j)if(owned[j]==b)return 0;
        owned[m+1u]=b;
    }
    unsigned owners=pages+1u;
    if(dolly_unformat_selective_cached(layout->dos_type)) {
        const uint32_t cache=dolly_restart_word(root,126u);
        if(cache<layout->reserved || cache>=blocks)return 0;
        for(unsigned j=0;j<owners;++j)if(owned[j]==cache)return 0;
        unsigned char page[512];
        if(dolly_block_read(boot_view,layout->start+(uint64_t)cache*512u,page,sizeof(page)).status
                !=DOLLY_BLOCK_OK ||
           dolly_restart_word(page,0)!=33u || dolly_restart_word(page,1)!=cache ||
           dolly_restart_word(page,2)!=owned[0] || dolly_restart_word(page,3) ||
           dolly_restart_word(page,4))return 0;
        uint32_t sum=0;
        for(unsigned w=0;w<128u;++w)sum+=dolly_restart_word(page,w);
        if(sum)return 0;
        owned[owners++]=cache;
    }
    unsigned n=1;
    for(unsigned m=0;m<pages;++m) {
        DollyVetRootChecksumPlan *p=patch+n;
        p->offset=layout->start+(uint64_t)owned[m+1u]*512u;
        if(dolly_block_read(boot_view,p->offset,p->before,512u).status!=DOLLY_BLOCK_OK)return 0;
        uint32_t sum=0;
        for(unsigned w=0;w<128u;++w)sum+=dolly_restart_word(p->before,w);
        if(sum)return 0;
        memcpy(p->after,p->before,512u);
        uint32_t bits=blocks-layout->reserved-m*per_map;
        if(bits>per_map)bits=per_map;
        for(unsigned w=0;w*32u<bits;++w) {
            const unsigned take=bits-w*32u;
            const uint32_t mask=take>=32u?UINT32_MAX:(UINT32_C(1)<<take)-1u;
            dolly_restart_put(p->after,w+1u,dolly_restart_word(p->after,w+1u)|mask);
        }
        for(unsigned j=0;j<owners;++j) {
            const uint32_t bit=owned[j]-layout->reserved;
            if(bit/per_map!=m)continue;
            const unsigned word=1u+(bit%per_map)/32u;
            const uint32_t mask=UINT32_C(1)<<(bit%32u);
            if(dolly_restart_word(p->before,word)&mask)return 0;
            dolly_restart_put(p->after,word,dolly_restart_word(p->after,word)&~mask);
        }
        sum=0;
        for(unsigned w=1;w<128u;++w)sum+=dolly_restart_word(p->after,w);
        dolly_restart_put(p->after,0u,0u-sum);
        if(memcmp(p->before,p->after,512u))++n;
    }
    *count=n;
    return 1;
}
#endif
