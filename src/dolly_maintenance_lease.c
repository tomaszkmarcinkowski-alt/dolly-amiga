#include "dolly_maintenance_lease.h"
#include <string.h>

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

static int acquire(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch,
                   const unsigned char *id,uint64_t bytes,uint64_t first,uint64_t len,
                   unsigned stable_disk) {
    if(!s || !s->online || s->in_io || s->owner || owner<=s->last_owner || epoch!=s->epoch ||
       !id || memcmp(id,s->id,sizeof(s->id)) || bytes!=s->bytes ||
       !range(s,first,len))return 0;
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
        if(first || len || buffer || (s->owner && client!=s->owner))return 0;
    } else {
        if((op!=DOLLY_MAINTENANCE_READ && op!=DOLLY_MAINTENANCE_WRITE) ||
           !range(s,first,len) || !buffer)return 0;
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

int dolly_maintenance_release(DollyMaintenanceLease *s,uint64_t owner,uint64_t epoch) {
    if(!s || !s->online || s->in_io || !owner || s->owner!=owner ||
       epoch!=s->epoch)return 0;
    if(!dolly_maintenance_dispatch(s,owner,epoch,1,DOLLY_MAINTENANCE_FLUSH,0,0,NULL)) {
        dolly_maintenance_revoke(s);
        return 0;
    }
    s->owner=0;s->first=0;s->length=0;s->stable_disk=0;
    return 1;
}

void dolly_maintenance_revoke(DollyMaintenanceLease *s) {
    if(s)s->online=0;
}
