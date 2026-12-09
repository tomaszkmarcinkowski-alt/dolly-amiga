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
    return 0;
}
