#include "dolly_maintenance_fence_store.h"

#include <string.h>

enum { TAG_OFFSET=96 };
static const unsigned char magic[8]={'D','L','F','E','N','C','E',1};

static uint64_t get(const unsigned char *p,unsigned n)
{
    uint64_t x=0;
    for(unsigned i=0;i<n;++i)x=(x<<8)|p[i];
    return x;
}

static void put(unsigned char *p,unsigned n,uint64_t x)
{
    while(n){p[--n]=(unsigned char)x;x>>=8;}
}

static int nonzero(const unsigned char *p,size_t n)
{
    unsigned v=0;
    for(size_t i=0;i<n;++i)v|=p[i];
    return v!=0;
}

static int same_tag(const unsigned char *a,const unsigned char *b)
{
    unsigned diff=0;
    for(size_t i=0;i<DOLLY_FENCE_DEDICATED_TAG_BYTES;++i)diff|=a[i]^b[i];
    return diff==0;
}

static int same_anchor(const DollyFenceAnchor *a,const DollyFenceAnchor *b)
{
    return a->generation==b->generation && same_tag(a->tag,b->tag);
}

static int bound(const DollyFenceStore *s,const DollyMaintenanceFence *f)
{
    return s && f && nonzero(s->domain,sizeof(s->domain)) &&
        nonzero(s->medium.id,sizeof(s->medium.id)) && !s->medium.first && !s->medium.length &&
        f->sector && f->bytes && f->sector==s->medium.sector && f->bytes==s->medium.bytes &&
        f->bytes%f->sector==0 && !memcmp(f->id,s->medium.id,sizeof(f->id));
}

static int geometry(const DollyFenceStore *s,DollyFenceState state,const DollyMaintenanceFence *f)
{
    if(!bound(s,f))return 0;
    if(state==DOLLY_FENCE_EMPTY)return !f->first && !f->length;
    return state==DOLLY_FENCE_ACTIVE && f->length &&
        f->first>=16u*(uint64_t)f->sector && f->first<=f->bytes &&
        f->length<=f->bytes-f->first && f->first%f->sector==0 && f->length%f->sector==0;
}

int dolly_fence_store_encode(const DollyFenceStore *s,DollyFenceState state,
    const DollyMaintenanceFence *f,uint64_t generation,unsigned char *frame,DollyFenceAnchor *anchor)
{
    if(!frame || !anchor || !generation || !geometry(s,state,f) || !s->authenticate)return 0;
    memcpy(frame,magic,sizeof(magic));
    put(frame+8,8,generation);
    put(frame+16,4,state==DOLLY_FENCE_ACTIVE?2u:1u);
    put(frame+20,4,f->sector);
    put(frame+24,8,f->bytes);
    put(frame+32,8,f->first);
    put(frame+40,8,f->length);
    memcpy(frame+48,f->id,sizeof(f->id));
    memcpy(frame+80,s->domain,sizeof(s->domain));
    if(!s->authenticate(s->context,frame,TAG_OFFSET,frame+TAG_OFFSET))return 0;
    anchor->generation=generation;
    memcpy(anchor->tag,frame+TAG_OFFSET,sizeof(anchor->tag));
    return 1;
}

static DollyFenceState load(DollyFenceStore *s,DollyMaintenanceFence *f,DollyFenceAnchor *a)
{
    unsigned char frame[DOLLY_FENCE_FRAME_BYTES], other[DOLLY_FENCE_FRAME_BYTES];
    unsigned char tag[DOLLY_FENCE_DEDICATED_TAG_BYTES];
    DollyFenceAnchor again={0};
    if(!s || !f || s->failed || !s->authenticate || !s->read_anchor || !s->read_frame ||
       !s->read_anchor(s->context,a) || !a->generation ||
       !s->read_frame(s->context,0,frame) || !s->read_frame(s->context,1,other) ||
       memcmp(frame,other,sizeof(frame)) || memcmp(frame,magic,sizeof(magic)) ||
       a->generation!=get(frame+8,8) || memcmp(frame+80,s->domain,sizeof(s->domain)) ||
       !s->authenticate(s->context,frame,TAG_OFFSET,tag) || !same_tag(tag,frame+TAG_OFFSET) ||
       !same_tag(a->tag,tag) || !s->read_anchor(s->context,&again) || !same_anchor(a,&again))
        return DOLLY_FENCE_UNCERTAIN;
    const uint64_t kind=get(frame+16,4);
    const DollyFenceState state=kind==1?DOLLY_FENCE_EMPTY:kind==2?DOLLY_FENCE_ACTIVE:DOLLY_FENCE_UNCERTAIN;
    DollyMaintenanceFence candidate={.sector=(unsigned)get(frame+20,4),.bytes=get(frame+24,8),
        .first=get(frame+32,8),.length=get(frame+40,8)};
    memcpy(candidate.id,frame+48,sizeof(candidate.id));
    if(!geometry(s,state,&candidate))return DOLLY_FENCE_UNCERTAIN;
    *f=candidate;
    return state;
}

DollyFenceState dolly_fence_store_load(void *store,DollyMaintenanceFence *f)
{
    DollyFenceAnchor a={0};
    return load(store,f,&a);
}

int dolly_fence_store_persist(void *store,DollyFenceChange change,const DollyMaintenanceFence *f)
{
    DollyFenceStore *s=store;
    DollyMaintenanceFence existing, proposed, reopened;
    DollyFenceAnchor old={0}, next={0}, actual={0};
    unsigned char frame[DOLLY_FENCE_FRAME_BYTES], check[DOLLY_FENCE_FRAME_BYTES];
    if(!geometry(s,DOLLY_FENCE_ACTIVE,f) || !s->persist_frame || !s->advance_anchor ||
       (change!=DOLLY_FENCE_SET && change!=DOLLY_FENCE_CLEAR))return 0;
    const DollyFenceState before=load(s,&existing,&old);
    if(old.generation==UINT64_MAX)return 0;
    if(change==DOLLY_FENCE_SET){
        if(before!=DOLLY_FENCE_EMPTY)return 0;
        proposed=*f;
    }else{
        if(before!=DOLLY_FENCE_ACTIVE || existing.first!=f->first || existing.length!=f->length)return 0;
        proposed=s->medium;
    }
    const DollyFenceState after=change==DOLLY_FENCE_SET?DOLLY_FENCE_ACTIVE:DOLLY_FENCE_EMPTY;
    if(!dolly_fence_store_encode(s,after,&proposed,old.generation+1,frame,&next))return 0;
    for(unsigned slot=0;slot<2;++slot)
        if(!s->persist_frame(s->context,slot,frame) || !s->read_frame(s->context,slot,check) ||
           memcmp(frame,check,sizeof(frame)))goto failed;
    if(!s->advance_anchor(s->context,&old,&next) || load(s,&reopened,&actual)!=after ||
       !same_anchor(&next,&actual) || reopened.first!=proposed.first || reopened.length!=proposed.length)goto failed;
    return 1;
failed:
    s->failed=1;
    return 0;
}

int dolly_fence_store_open(DollyFenceStore *store,DollyMaintenanceLease *lease,
    const unsigned char *id,uint64_t bytes,unsigned sector,uint64_t epoch,
    DollyMaintenanceIo io,void *context)
{
    if(!store || !id || memcmp(store->medium.id,id,sizeof(store->medium.id)) ||
       store->medium.bytes!=bytes || store->medium.sector!=sector)return 0;
    return dolly_maintenance_open_fenced(lease,id,bytes,sector,epoch,io,context,
        dolly_fence_store_load,dolly_fence_store_persist,store);
}
