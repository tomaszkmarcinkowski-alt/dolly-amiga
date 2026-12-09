#define _POSIX_C_SOURCE 200809L
#include "dolly_maintenance_lease.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { SECTOR=512, START=16*SECTOR, PART=8*SECTOR, TOTAL=40*SECTOR };
enum { OTHER=2, DOLLY=3, DOLLY_SECOND=4, EPOCH=9 };
typedef struct {
    DollyMaintenanceLease lease;
    int fd,reads,writes,flushes,fail_flush,probe_inflight,revoke_during_io;
    unsigned char id[DOLLY_MAINTENANCE_ID_BYTES];
} Fixture;

static int io(void *ctx,DollyMaintenanceOp op,uint64_t pos,uint64_t len,void *buf) {
    Fixture *f=ctx;
    if(f->probe_inflight) {
        f->probe_inflight=0;
        assert(!dolly_maintenance_acquire(&f->lease,DOLLY,EPOCH,f->id,TOTAL,START,PART));
        assert(!dolly_maintenance_dispatch(&f->lease,OTHER,EPOCH,0,op,pos,len,buf));
        assert(!dolly_maintenance_release(&f->lease,DOLLY,EPOCH));
    }
    if(f->revoke_during_io)dolly_maintenance_revoke(&f->lease);
    switch(op) {
        case DOLLY_MAINTENANCE_READ:
            ++f->reads;return pread(f->fd,buf,(size_t)len,(off_t)pos)==(ssize_t)len;
        case DOLLY_MAINTENANCE_WRITE:
            ++f->writes;return pwrite(f->fd,buf,(size_t)len,(off_t)pos)==(ssize_t)len;
        case DOLLY_MAINTENANCE_FLUSH:
            ++f->flushes;return !f->fail_flush && fsync(f->fd)==0;
    }
    return 0;
}
static void check(const Fixture *f,int offset,int size,int fill) {
    unsigned char data[TOTAL];
    assert(pread(f->fd,data,(size_t)size,offset)==size);
    for(int i=0;i<size;++i)assert(data[i]==fill);
}

typedef struct {
    Fixture media;
    FILE *disk,*ledger;
    DollyFenceState state;
    DollyMaintenanceFence stored;
    int bad_load,fail_set,fail_clear,change_during_set,set_calls,clear_calls,writes_at_clear;
} FenceFixture;

static DollyFenceState load_fence(void *context,DollyMaintenanceFence *out) {
    FenceFixture *f=context;
    if(f->bad_load || !f->ledger)return DOLLY_FENCE_UNCERTAIN;
    unsigned char state;
    const int fd=fileno(f->ledger);
    if(pread(fd,&state,1,0)!=1)return DOLLY_FENCE_UNCERTAIN;
    if(state==DOLLY_FENCE_EMPTY)return DOLLY_FENCE_EMPTY;
    if(state!=DOLLY_FENCE_ACTIVE || pread(fd,out,sizeof(*out),1)!=(ssize_t)sizeof(*out))
        return DOLLY_FENCE_UNCERTAIN;
    return DOLLY_FENCE_ACTIVE;
}

static int persist_fence(void *context,DollyFenceChange change,const DollyMaintenanceFence *value) {
    FenceFixture *f=context;
    if(change==DOLLY_FENCE_SET)++f->set_calls;
    else ++f->clear_calls;
    /* The store is on a different file descriptor than the disk backend.
     * This is an fsync/readback test, NOT a proof of physical persistence. */
    unsigned char verify[SECTOR]={0};
    assert(!dolly_maintenance_dispatch(&f->media.lease,OTHER,f->media.lease.epoch,0,
              DOLLY_MAINTENANCE_WRITE,START+PART,SECTOR,verify));
    assert(!dolly_maintenance_park(&f->media.lease,f->media.lease.owner,f->media.lease.epoch));
    const int fd=fileno(f->ledger);
    DollyMaintenanceFence prior={0},after={0};
    const DollyFenceState previous=load_fence(f,&prior);
    unsigned char state;
    if(change==DOLLY_FENCE_SET) {
        if(previous!=DOLLY_FENCE_EMPTY || f->fail_set)return 0;
        state=DOLLY_FENCE_ACTIVE;
        f->stored=*value;
        if(pwrite(fd,value,sizeof(*value),1)!=(ssize_t)sizeof(*value))return 0;
    } else {
        if(previous!=DOLLY_FENCE_ACTIVE || f->fail_clear ||
           memcmp(prior.id,value->id,sizeof(value->id)) || prior.bytes!=value->bytes ||
           prior.first!=value->first || prior.length!=value->length || prior.sector!=value->sector)return 0;
        state=DOLLY_FENCE_EMPTY;
        f->writes_at_clear=f->media.writes;
    }
    if(f->change_during_set)dolly_maintenance_revoke(&f->media.lease);
    return pwrite(fd,&state,1,0)==1 && !fsync(fd) && load_fence(f,&after)==(DollyFenceState)state &&
           (state!=DOLLY_FENCE_ACTIVE || (after.first==value->first && after.length==value->length &&
               after.bytes==value->bytes && after.sector==value->sector &&
               !memcmp(after.id,value->id,sizeof(after.id))));
}

static int boot(FenceFixture *f,const unsigned char *id,uint64_t epoch) {
    return dolly_maintenance_open_fenced(&f->media.lease,id,TOTAL,SECTOR,epoch,io,&f->media,
                                        load_fence,persist_fence,f);
}
static void fenced_cases(void) {
    FenceFixture f={0};
    f.disk=tmpfile();f.ledger=tmpfile();assert(f.disk && f.ledger);
    f.media.fd=fileno(f.disk);f.media.id[0]=0x51;
    assert(ftruncate(f.media.fd,TOTAL)==0);
    const int fd=fileno(f.ledger);
    unsigned char b[2*SECTOR]={0},other[32]={0x28};
    const unsigned char empty=DOLLY_FENCE_EMPTY;
    #define LEASE(f,who,e,at,len) dolly_maintenance_acquire_stable_disk(&(f).media.lease,who,e,(f).media.id,TOTAL,at,len)
    #define IO(f,who,e,owned,op,at,len) dolly_maintenance_dispatch(&(f).media.lease,who,e,owned,op,at,len,b)
    #define WRITE(f,who,e,owned,at,len) IO(f,who,e,owned,DOLLY_MAINTENANCE_WRITE,at,len)
    #define READ(f,who,e,owned,at,len) IO(f,who,e,owned,DOLLY_MAINTENANCE_READ,at,len)
    /* Missing or unverified store is not silently treated as clear. */
    assert(!boot(&f,f.media.id,EPOCH) && !READ(f,OTHER,EPOCH,0,START,SECTOR));
    assert(pwrite(fd,&empty,1,0)==1 && !fsync(fd));
    assert(boot(&f,f.media.id,EPOCH));
    assert(LEASE(f,DOLLY,EPOCH,0,PART));
    assert(!dolly_maintenance_arm(&f.media.lease,DOLLY,EPOCH) && !WRITE(f,DOLLY,EPOCH,1,0,SECTOR));
    assert(dolly_maintenance_release(&f.media.lease,DOLLY,EPOCH));
    assert(LEASE(f,DOLLY_SECOND,EPOCH,START,PART));
    assert(!WRITE(f,DOLLY_SECOND,EPOCH,1,START,SECTOR));
    assert(!dolly_maintenance_arm(&f.media.lease,OTHER,EPOCH));
    assert(dolly_maintenance_arm(&f.media.lease,DOLLY_SECOND,EPOCH) && f.set_calls==1);
    assert(!dolly_maintenance_release(&f.media.lease,DOLLY_SECOND,EPOCH));
    memcpy(b,"ABRT",4);
    assert(WRITE(f,DOLLY_SECOND,EPOCH,1,START,SECTOR));
    assert(!WRITE(f,DOLLY_SECOND,EPOCH,1,START-SECTOR,sizeof(b)));
    assert(!WRITE(f,OTHER,EPOCH,0,START+PART,SECTOR));
    assert(dolly_maintenance_park(&f.media.lease,DOLLY_SECOND,EPOCH));
    assert(!WRITE(f,DOLLY_SECOND,EPOCH,1,START,SECTOR));
    assert(!READ(f,OTHER,EPOCH,0,START,SECTOR));
    assert(READ(f,OTHER,EPOCH,0,START+PART,SECTOR));
    /* Simulate a controller restart with a fresh epoch but existing storage. */
    dolly_maintenance_revoke(&f.media.lease);
    assert(!boot(&f,other,EPOCH+1) && !READ(f,OTHER,EPOCH+1,0,START,SECTOR));
    f.bad_load=1;
    assert(!boot(&f,f.media.id,EPOCH+1) && !READ(f,OTHER,EPOCH+1,0,START,SECTOR));
    f.bad_load=0;
    assert(boot(&f,f.media.id,EPOCH+1));
    assert(!READ(f,OTHER,EPOCH+1,0,START,SECTOR));
    assert(!READ(f,OTHER,EPOCH+1,0,START-SECTOR,sizeof(b)));
    assert(!WRITE(f,OTHER,EPOCH+1,0,START+PART,SECTOR));
    assert(READ(f,OTHER,EPOCH+1,0,START+PART,SECTOR));
    assert(!LEASE(f,DOLLY,EPOCH+1,START-SECTOR,PART));
    assert(!dolly_maintenance_acquire(&f.media.lease,DOLLY,EPOCH+1,f.media.id,TOTAL,START,PART));
    assert(LEASE(f,DOLLY,EPOCH+1,START,PART));
    assert(!WRITE(f,DOLLY,EPOCH,1,START,SECTOR));
    assert(READ(f,DOLLY,EPOCH+1,1,START,SECTOR) && !memcmp(b,"ABRT",4));
    assert(!dolly_maintenance_finish_verified(&f.media.lease,DOLLY,EPOCH+1,b,SECTOR));
    memset(b,0,SECTOR);
    assert(!dolly_maintenance_finish_verified(&f.media.lease,DOLLY,EPOCH+1,b,SECTOR));
    assert(!f.clear_calls && READ(f,DOLLY,EPOCH+1,1,0,SECTOR));
    /* Simulate verified metadata/boot restoration before the trusted
     * completion call; the fencing code is not an FFS audit engine. */
    memset(b,0,SECTOR);
    assert(WRITE(f,DOLLY,EPOCH+1,1,START,SECTOR));
    f.fail_clear=1;
    assert(!dolly_maintenance_finish_verified(&f.media.lease,DOLLY,EPOCH+1,b,SECTOR));
    assert(!READ(f,OTHER,EPOCH+1,0,START,SECTOR));
    f.fail_clear=0;
    assert(boot(&f,f.media.id,EPOCH+2) && !READ(f,OTHER,EPOCH+2,0,START,SECTOR));
    assert(LEASE(f,DOLLY,EPOCH+2,START,PART));
    assert(dolly_maintenance_finish_verified(&f.media.lease,DOLLY,EPOCH+2,b,SECTOR));
    assert(f.clear_calls==2 && f.writes_at_clear==2);
    assert(READ(f,OTHER,EPOCH+2,0,START,SECTOR));
    dolly_maintenance_revoke(&f.media.lease);
    assert(boot(&f,f.media.id,EPOCH+3) && READ(f,OTHER,EPOCH+3,0,START,SECTOR));
    assert(LEASE(f,DOLLY,EPOCH+3,START,PART));
    f.fail_set=1;
    assert(!dolly_maintenance_arm(&f.media.lease,DOLLY,EPOCH+3));
    assert(!WRITE(f,DOLLY,EPOCH+3,1,START,SECTOR) && f.media.writes==2);
    f.fail_set=0;
    assert(boot(&f,f.media.id,EPOCH+4) && LEASE(f,DOLLY,EPOCH+4,START,PART));
    f.change_during_set=1;
    assert(!dolly_maintenance_arm(&f.media.lease,DOLLY,EPOCH+4));
    assert(!WRITE(f,DOLLY,EPOCH+4,1,START,SECTOR) && f.media.writes==2);
    assert(boot(&f,f.media.id,EPOCH+5) && !READ(f,OTHER,EPOCH+5,0,START,SECTOR));
    check(&f.media,0,TOTAL,0);
    assert(!fclose(f.ledger) && !fclose(f.disk));
    #undef LEASE
    #undef IO
    #undef READ
    #undef WRITE
}

int main(void) {
    FILE *disk=tmpfile();
    assert(disk);
    Fixture f={.fd=fileno(disk),.id={0x51}};
    assert(ftruncate(f.fd,TOTAL)==0);
    unsigned char buf[2*SECTOR],wrong_id[DOLLY_MAINTENANCE_ID_BYTES]={0x52};
    memset(buf,0x33,sizeof(buf));
    assert(!dolly_maintenance_init(&f.lease,wrong_id,TOTAL,768,EPOCH,io,&f));
    assert(dolly_maintenance_init(&f.lease,f.id,TOTAL,SECTOR,EPOCH,io,&f));
    f.probe_inflight=1;
    assert(dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_READ,START,SECTOR,buf));
    memset(buf,0x33,sizeof(buf));
    assert(!dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH,wrong_id,TOTAL,START,PART));
    assert(!dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH,f.id,TOTAL-SECTOR,START,PART));
    assert(!dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH,f.id,TOTAL,START+1,PART));
    assert(dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH,f.id,TOTAL,START,PART));
    assert(!dolly_maintenance_acquire(&f.lease,OTHER,EPOCH,f.id,TOTAL,START,PART));
    assert(!dolly_maintenance_release(&f.lease,OTHER,EPOCH));
    assert(!dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_READ,START,SECTOR,buf));
    assert(!dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_WRITE,START-SECTOR,sizeof(buf),buf));
    assert(!dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_WRITE,START+PART-SECTOR,sizeof(buf),buf));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,START-SECTOR,SECTOR,buf));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,START+PART,SECTOR,buf));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH-1,1,DOLLY_MAINTENANCE_WRITE,START,SECTOR,buf));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,UINT64_MAX-SECTOR+1,sizeof(buf),buf));
    assert(!dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_FLUSH,0,0,NULL));
    assert(f.writes==0 && f.flushes==0);
    check(&f,0,TOTAL,0);

    f.probe_inflight=1;
    assert(dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,START,SECTOR,buf));
    memset(buf,0x44,sizeof(buf));
    assert(dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_WRITE,START+PART,SECTOR,buf));
    assert(f.writes==2);
    check(&f,0,START,0);check(&f,START,SECTOR,0x33);
    check(&f,START+SECTOR,PART-SECTOR,0);check(&f,START+PART,SECTOR,0x44);
    check(&f,START+PART+SECTOR,TOTAL-START-PART-SECTOR,0);
    assert(dolly_maintenance_release(&f.lease,DOLLY,EPOCH));
    assert(f.flushes==1);
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,START,SECTOR,buf));
    assert(f.writes==2);
    assert(dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_READ,START,SECTOR,buf));

    assert(!dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH,f.id,TOTAL,START,PART));
    assert(dolly_maintenance_acquire(&f.lease,DOLLY_SECOND,EPOCH,f.id,TOTAL,START,PART));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,START,SECTOR,buf));
    f.fail_flush=1;
    assert(!dolly_maintenance_release(&f.lease,DOLLY_SECOND,EPOCH));
    assert(!dolly_maintenance_dispatch(&f.lease,OTHER,EPOCH,0,DOLLY_MAINTENANCE_READ,START,SECTOR,buf));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH,1,DOLLY_MAINTENANCE_WRITE,START,SECTOR,buf));

    /* A fresh, independently rebound session must reject old capabilities. */
    assert(dolly_maintenance_init(&f.lease,f.id,TOTAL,SECTOR,EPOCH+1,io,&f));
    assert(!dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH,f.id,TOTAL,START,PART));
    assert(dolly_maintenance_acquire(&f.lease,DOLLY,EPOCH+1,f.id,TOTAL,START,PART));
    f.revoke_during_io=1;
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH+1,1,DOLLY_MAINTENANCE_READ,START,SECTOR,buf));
    assert(!dolly_maintenance_dispatch(&f.lease,DOLLY,EPOCH+1,1,DOLLY_MAINTENANCE_WRITE,START,SECTOR,buf));
    assert(!dolly_maintenance_release(&f.lease,DOLLY,EPOCH+1));
    assert(f.writes==2);
    assert(fclose(disk)==0);
    fenced_cases();
    return 0;
}
