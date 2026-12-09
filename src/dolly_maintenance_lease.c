#include "dolly_maintenance_lease.h"
#include <string.h>
#include <stdlib.h>

static int range(const DollyMaintenanceLease *s,uint64_t first,uint64_t len) {
    return s->sector && len && first<s->bytes && len<=s->bytes-first &&
           !(first%s->sector) && !(len%s->sector);
}

int dolly_maintenance_init(DollyMaintenanceLease *s,const unsigned char *id,
                           uint64_t bytes,unsigned sector,uint64_t epoch,
                           DollyMaintenanceIo io,void *context) {
    static const unsigned char zero[DOLLY_MAINTENANCE_ID_BYTES]={0};
    if(!s || !id || !memcmp(id,zero,sizeof(zero)) || !io || !epoch ||
       sector<512 || (sector&(sector-1)) || !bytes || bytes%sector)return 0;
    memset(s,0,sizeof(*s));
    memcpy(s->id,id,sizeof(s->id));
    s->bytes=bytes;s->sector=sector;s->epoch=epoch;s->online=1;
    s->io=io;s->context=context;
    return 1;
}

int dolly_maintenance_open_fenced(DollyMaintenanceLease *s,const unsigned char *id,
    uint64_t bytes,unsigned sector,uint64_t epoch,DollyMaintenanceIo io,void *context,
    DollyFenceLoad load,DollyFencePersist persist,void *store) {
    if(!dolly_maintenance_init(s,id,bytes,sector,epoch,io,context)) {
        if(s)dolly_maintenance_revoke(s);
        return 0;
    }
    /* The load callback cannot dispatch I/O or grant a lease before admission. */
    s->online=0;
    if(!load || !persist)return 0;
    DollyMaintenanceFence f={0};
    const DollyFenceState state=load(store,&f);
    if(state!=DOLLY_FENCE_EMPTY &&
       (state!=DOLLY_FENCE_ACTIVE || memcmp(f.id,s->id,sizeof(s->id)) ||
        f.bytes!=bytes || f.sector!=sector || f.first<16u*(uint64_t)sector || !range(s,f.first,f.length)))return 0;
    s->persist_fence=persist;s->fence_store=store;
    if(state==DOLLY_FENCE_ACTIVE){s->fence=f;s->fenced=1;}
    s->online=1;
    return 1;
}

static int is_owner(const DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch) {
    return s && s->online && !s->in_io && owner && s->owner==owner && epoch==s->epoch;
}

static int save_fence(DollyMaintenanceLease *s,DollyFenceChange change,const DollyMaintenanceFence *f) {
    s->in_io=1;
    const int ok=s->persist_fence(s->fence_store,change,f);
    s->in_io=0;
    if(!ok || !s->online){dolly_maintenance_revoke(s);return 0;}
    return 1;
}

int dolly_maintenance_arm(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch) {
    if(!is_owner(s,owner,epoch) || !s->persist_fence || !s->stable_disk || s->fenced ||
       s->first<16u*(uint64_t)s->sector)return 0;
    DollyMaintenanceFence f={.bytes=s->bytes,.first=s->first,.length=s->length,.sector=s->sector};
    memcpy(f.id,s->id,sizeof(f.id));
    if(!save_fence(s,DOLLY_FENCE_SET,&f))return 0;
    s->fence=f;s->fenced=1;
    return 1;
}

static int acquire(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch,
                   const unsigned char *id,uint64_t bytes,uint64_t first,uint64_t len,
                   unsigned stable_disk) {
    if(!s || !s->online || s->in_io || s->owner || owner<=s->last_owner || epoch!=s->epoch ||
       !id || memcmp(id,s->id,sizeof(s->id)) || bytes!=s->bytes ||
       !range(s,first,len) ||
       (s->fenced && (!stable_disk || first!=s->fence.first || len!=s->fence.length)))return 0;
    s->owner=owner;s->last_owner=owner;s->first=first;s->length=len;s->stable_disk=stable_disk;
    return 1;
}

int dolly_maintenance_acquire(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch,
                              const unsigned char *id,uint64_t bytes,uint64_t first,uint64_t len) {
    return acquire(s,owner,epoch,id,bytes,first,len,0);
}

int dolly_maintenance_acquire_stable_disk(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch,
                              const unsigned char *id,uint64_t bytes,uint64_t first,uint64_t len) {
    return acquire(s,owner,epoch,id,bytes,first,len,1);
}

int dolly_maintenance_dispatch(DollyMaintenanceLease *s,uint64_t client,uint64_t epoch,
                               int lease_request,DollyMaintenanceOp op,
                               uint64_t first,uint64_t len,void *buffer) {
    if(!s || !s->online || s->in_io || !client || epoch!=s->epoch ||
       (lease_request ? client!=s->owner : client==s->owner))return 0;
    if(op==DOLLY_MAINTENANCE_FLUSH) {
        /* A flush is unit-wide. While reserved only maintenance may issue it. */
        if(first || len || buffer || ((s->owner || s->fenced) && !lease_request))return 0;
    } else {
        if((op!=DOLLY_MAINTENANCE_READ && op!=DOLLY_MAINTENANCE_WRITE) ||
           !range(s,first,len) || !buffer)return 0;
        if(s->persist_fence && lease_request && op==DOLLY_MAINTENANCE_WRITE && !s->fenced)return 0;
        if(s->fenced && !lease_request &&
           (op==DOLLY_MAINTENANCE_WRITE ||
            (first<s->fence.first+s->fence.length && s->fence.first<first+len)))return 0;
        if(s->owner) {
            uint64_t end=first+len,reserved_end=s->first+s->length;
            if(client==s->owner) {
                if((op!=DOLLY_MAINTENANCE_READ || !s->stable_disk) &&
                   (first<s->first || end>reserved_end))return 0;
            } else if((s->stable_disk && op==DOLLY_MAINTENANCE_WRITE) ||
                      (first<reserved_end && s->first<end))return 0;
        }
    }
    s->in_io=1;
    int ok=s->io(s->context,op,first,len,buffer);
    s->in_io=0;
    return ok && s->online;
}

static int drain(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch) {
    if(dolly_maintenance_dispatch(s,owner,epoch,1,DOLLY_MAINTENANCE_FLUSH,0,0,NULL))return 1;
    dolly_maintenance_revoke(s);
    return 0;
}

static void drop_owner(DollyMaintenanceLease *s) {
    s->owner=0;s->first=0;s->length=0;s->stable_disk=0;
}

int dolly_maintenance_release(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch) {
    if(!is_owner(s,owner,epoch) || s->fenced || !drain(s,owner,epoch))return 0;
    drop_owner(s);
    return 1;
}

int dolly_maintenance_park(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch) {
    if(!is_owner(s,owner,epoch) || !s->fenced || !drain(s,owner,epoch))return 0;
    drop_owner(s);
    return 1;
}

int dolly_maintenance_finish_verified(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch,
                                      const void *verified_boot,unsigned boot_bytes) {
    if(!is_owner(s,owner,epoch) || !s->fenced || !verified_boot || boot_bytes!=s->sector ||
       !memcmp(verified_boot,"ABRT",4))return 0;
    unsigned char *observed=malloc(boot_bytes);
    if(!observed)return 0;
    const int read_ok=drain(s,owner,epoch) &&
        dolly_maintenance_dispatch(s,owner,epoch,1,DOLLY_MAINTENANCE_READ,s->first,boot_bytes,observed);
    const int same=read_ok && !memcmp(observed,verified_boot,boot_bytes);
    free(observed);
    if(!read_ok){dolly_maintenance_revoke(s);return 0;}
    if(!same || !save_fence(s,DOLLY_FENCE_CLEAR,&s->fence))return 0;
    s->fenced=0;
    memset(&s->fence,0,sizeof(s->fence));
    drop_owner(s);
    return 1;
}

void dolly_maintenance_revoke(DollyMaintenanceLease *s) {
    if(s)s->online=0;
}
