#include "dolly_unformat_device_txn.h"
#include "dolly_unformat_resume_iff.h"
#include <stdlib.h>
#include <string.h>

static int live(void *context)
{
    const DollyUnformatDeviceTxn *t=context;
    const DollyMaintenanceLease *s=t->lease;
    const DollyMaintenanceFence *e=&t->target.extent;
    return s && s->online && !s->in_io && s->persist_fence && s->stable_disk &&
           t->owner && t->owner==s->owner && t->target.epoch==s->epoch &&
           e->bytes==s->bytes && e->sector==s->sector &&
           e->first==s->first && e->length==s->length &&
           !memcmp(e->id,s->id,sizeof(e->id));
}

int dolly_unformat_device_claim(DollyUnformatDeviceTxn *t,DollyMaintenanceLease *s,
    uint64_t owner,DollyMaintenanceQualification qualification,
    const DollyMaintenanceTarget *target,const DollyMaintenanceOffer *offer)
{
    if(!t || t->lease || !s || dolly_maintenance_check_offer(qualification,target,offer)
         !=DOLLY_MAINTENANCE_ADMIT_OK)return 0;
    const DollyMaintenanceFence *e=&target->extent;
    if(!s->persist_fence || s->sector!=e->sector ||
       e->sector!=DOLLY_UNFORMAT_RESUME_IFF_SECTOR || e->first<16u*(uint64_t)e->sector ||
       !dolly_maintenance_acquire_stable_disk(s,owner,target->epoch,e->id,e->bytes,e->first,e->length))
        return 0;
    *t=(DollyUnformatDeviceTxn){s,*target,owner};
    return 1;
}

static int dispatch(DollyUnformatDeviceTxn *t,DollyMaintenanceOp op,uint64_t at,size_t n,void *buf)
{
    if(!live(t))return 0;
    if(dolly_maintenance_dispatch(t->lease,t->owner,t->target.epoch,1,op,at,n,buf))return 1;
    dolly_maintenance_revoke(t->lease);
    return 0;
}

static int guarded_read(void *c,uint64_t at,void *buf,size_t n)
{
    return dispatch(c,DOLLY_MAINTENANCE_READ,at,n,buf);
}
static int guarded_write(void *c,uint64_t at,const void *buf,size_t n)
{
    DollyUnformatDeviceTxn *t=c;
    return live(t) && t->lease->fenced &&
           dispatch(t,DOLLY_MAINTENANCE_WRITE,at,n,(void *)buf);
}
static int guarded_flush(void *c)
{
    return dispatch(c,DOLLY_MAINTENANCE_FLUSH,0,0,NULL);
}

typedef struct {
    DollyUnformatDeviceTxn *txn;
    DollyUnformatSelectiveDurable store;
    void *context;
} Approval;

static int approve(void *c,DollyUnformatSelectiveDurability action,const void *iff,size_t n)
{
    const Approval *a=c;
    DollyUnformatDeviceTxn *t=a->txn;
    if(!live(t) || !a->store ||
       (action==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED ? t->lease->fenced : !t->lease->fenced))
        return 0;
    if(!a->store(a->context,action,iff,n) || !live(t))return 0;
    if(action==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED)
        return dolly_maintenance_arm(t->lease,t->owner,t->target.epoch);
    return action==DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED && t->lease->fenced;
}

static int bound_packet(const DollyUnformatDeviceTxn *t,const void *data,size_t n,DollyUnformatResumeIff *iff)
{
    return dolly_unformat_resume_iff_decode(data,n,iff) && iff->engine==DOLLY_UNFORMAT_RESUME_DUF1 &&
           (dolly_unformat_selective_type(iff->original_dos_type) ||
            dolly_unformat_selective_cached(iff->original_dos_type)) &&
           iff->start==t->target.extent.first && iff->length==t->target.extent.length;
}

DollyVetSectorResult dolly_unformat_device_execute(DollyUnformatDeviceTxn *t,
    DollyBlockSource *reference,const DollyVetLayout *layout,const void *packet,size_t n,
    DollyUnformatSelectiveMode mode,DollyUnformatSelectiveDurable store,void *context,
    const DollyVetHooks *hooks,int *offer)
{
    if(offer)*offer=0;
    DollyUnformatResumeIff iff;
    if(!t || !live(t) || !store || !bound_packet(t,packet,n,&iff) ||
       (mode==DOLLY_UNFORMAT_SELECTIVE_APPLY ? t->lease->fenced : !t->lease->fenced))
        return DOLLY_VET_SECTOR_REFUSED;
    const DollyVetSectorIO io={t,live,guarded_flush,guarded_read,guarded_write};
    Approval approval={t,store,context};
    const DollyVetSectorResult result=dolly_unformat_selective_execute_guarded(&io,
        t->target.extent.bytes,t->target.extent.id,reference,layout,packet,n,
        mode,approve,&approval,hooks,offer);
    /* Uncertain I/O invalidates the lease; never advertise a resume file
     * from an unverified/quarantined controller. A deliberate Stop has a
     * verified ABRT state and is still able to park. */
    if(!live(t)) {
        if(offer)*offer=0;
        return DOLLY_VET_SECTOR_UNCERTAIN;
    }
    return result;
}

DollyVetSectorResult dolly_unformat_device_seal(DollyUnformatDeviceTxn *t,
    DollyBlockSource *reference,const DollyVetLayout *layout,const void *packet,size_t n,
    DollyUnformatSelectiveMode mode,DollyUnformatSelectiveDurable store,void *context,
    const DollyVetHooks *hooks)
{
    if(!t || !live(t) || !t->lease->fenced || !store || !packet ||
       !n || n>DOLLY_UNFORMAT_RESUME_IFF_MAX_BYTES ||
       (mode!=DOLLY_UNFORMAT_SELECTIVE_RESUME && mode!=DOLLY_UNFORMAT_SELECTIVE_UNDO))
        return DOLLY_VET_SECTOR_REFUSED;
    /* Use the exact same immutable bytes for the audit and final readback;
     * a caller cannot substitute its own terminal boot-sector proof. */
    unsigned char *copy=malloc(n);
    if(!copy)return DOLLY_VET_SECTOR_REFUSED;
    memcpy(copy,packet,n);
    DollyUnformatResumeIff iff;
    const DollyVetSectorIO reader={t,live,NULL,guarded_read,NULL};
    Approval approval={t,store,context};
    DollyVetSectorResult result=DOLLY_VET_SECTOR_REFUSED;
    if(bound_packet(t,copy,n,&iff)) {
        result=dolly_unformat_selective_verify_terminal(&reader,t->target.extent.bytes,
            t->target.extent.id,reference,layout,copy,n,mode,approve,&approval,hooks);
        if(!live(t))result=DOLLY_VET_SECTOR_UNCERTAIN;
        if(result==DOLLY_VET_SECTOR_VERIFIED) {
            if(dolly_maintenance_finish_verified(t->lease,t->owner,t->target.epoch,
                    iff.final_sector,DOLLY_UNFORMAT_RESUME_IFF_SECTOR))
                *t=(DollyUnformatDeviceTxn){0};
            else {
                dolly_maintenance_revoke(t->lease);
                result=DOLLY_VET_SECTOR_UNCERTAIN;
            }
        }
    }
    free(copy);
    return result;
}

int dolly_unformat_device_detach(DollyUnformatDeviceTxn *t)
{
    if(!t || !t->lease)return 0;
    DollyMaintenanceLease *s=t->lease;
    int ok=0;
    if(live(t)) {
        ok=s->fenced?dolly_maintenance_park(s,t->owner,t->target.epoch):
                     dolly_maintenance_release(s,t->owner,t->target.epoch);
        if(!ok)dolly_maintenance_revoke(s);
    } else if(s->epoch==t->target.epoch && s->owner==t->owner) {
        dolly_maintenance_revoke(s);
    }
    *t=(DollyUnformatDeviceTxn){0};
    return ok;
}
