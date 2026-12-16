/* POSIX host-only integration with the existing selective QA fixture.
 * The only live requests to the scratch disk go through this worker. */
#include "dolly_unformat_device_txn.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    DollyMaintenanceLease gate;
    DollyUnformatDeviceTxn txn;
    int disk_fd,receipt_fd,fence_fd;
    uint64_t epoch,token;
    unsigned writes,deny_clear;
    size_t bytes;
    const unsigned char *approved;
    const char *receipt_path;
} PrivateWorker;

/* Test-only controller ledger, independent from the backing disk and receipt.
 * It survives reopening the three scratch files. The ordinary fd API here
 * is not a production power-loss-safe ledger format. */
static DollyFenceState worker_fence_load(void *data,DollyMaintenanceFence *out) {
    const PrivateWorker *w=data;
    unsigned char state;
    if(pread(w->fence_fd,&state,1,0)!=1)return DOLLY_FENCE_UNCERTAIN;
    if(state==DOLLY_FENCE_EMPTY)return DOLLY_FENCE_EMPTY;
    if(state!=DOLLY_FENCE_ACTIVE ||
       pread(w->fence_fd,out,sizeof(*out),1)!=(ssize_t)sizeof(*out))return DOLLY_FENCE_UNCERTAIN;
    return DOLLY_FENCE_ACTIVE;
}

static int same_fence(const DollyMaintenanceFence *a,const DollyMaintenanceFence *b) {
    return a->bytes==b->bytes && a->first==b->first && a->length==b->length &&
           a->sector==b->sector && !memcmp(a->id,b->id,sizeof(a->id));
}

static int worker_fence_store(void *data,DollyFenceChange change,const DollyMaintenanceFence *wanted) {
    PrivateWorker *w=data;
    DollyMaintenanceFence seen;
    const DollyFenceState old=worker_fence_load(w,&seen);
    const unsigned char state=change==DOLLY_FENCE_SET?DOLLY_FENCE_ACTIVE:DOLLY_FENCE_EMPTY;
    if(change==DOLLY_FENCE_SET) {
        if(w->writes || old!=DOLLY_FENCE_EMPTY ||
           pwrite(w->fence_fd,wanted,sizeof(*wanted),1)!=(ssize_t)sizeof(*wanted))return 0;
    } else if(w->deny_clear || old!=DOLLY_FENCE_ACTIVE || !same_fence(&seen,wanted))return 0;
    return pwrite(w->fence_fd,&state,1,0)==1 && !fsync(w->fence_fd) &&
           worker_fence_load(w,&seen)==(DollyFenceState)state &&
           (state==DOLLY_FENCE_EMPTY || same_fence(&seen,wanted));
}

static void assert_offline_target(PrivateWorker *w) {
    unsigned char check[BS];
    assert(!dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_READ,W_BOOT,BS,check));
    assert(!dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_WRITE,NEIGHBOR*BS,BS,check));
    assert(dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_READ,NEIGHBOR*BS,BS,check) && !memcmp(check,original[NEIGHBOR],BS));
}

static int backing_io(void *data,DollyMaintenanceOp op,uint64_t at,uint64_t len,void *buf) {
    PrivateWorker *w=data;
    switch(op) {
        case DOLLY_MAINTENANCE_READ:
            return pread(w->disk_fd,buf,(size_t)len,(off_t)at)==(ssize_t)len;
        case DOLLY_MAINTENANCE_WRITE:
            assert(w->gate.fenced && at>=W_BOOT && at+len<=NEIGHBOR*BS);
            ++w->writes;
            return pwrite(w->disk_fd,buf,(size_t)len,(off_t)at)==(ssize_t)len;
        case DOLLY_MAINTENANCE_FLUSH:
            return fsync(w->disk_fd)==0;
    }
    return 0;
}
static int reserved(void *data) {
    const PrivateWorker *w=data;
    return w->gate.online && w->gate.owner==w->token && w->gate.epoch==w->epoch &&
           w->gate.first==W_BOOT && w->gate.length==NB*BS && w->gate.stable_disk;
}
static int guarded_read(void *data,uint64_t at,void *out,size_t len) {
    PrivateWorker *w=data;
    return dolly_maintenance_dispatch(&w->gate,w->token,w->epoch,1,
                                     DOLLY_MAINTENANCE_READ,at,len,out);
}
static int trusted_test_receipt(void *data,DollyUnformatSelectiveDurability action,
                                const void *packet,size_t n) {
    PrivateWorker *w=data;
    struct stat record;
    unsigned char *copy;
    if(n!=w->bytes || memcmp(w->approved,packet,n) || !reserved(w))return 0;
    if(action==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED) {
        struct stat original_record;
        if(w->writes || fstat(w->receipt_fd,&original_record) ||
           pwrite(w->receipt_fd,packet,n,0)!=(ssize_t)n || fsync(w->receipt_fd))return 0;
        const int closed=close(w->receipt_fd);
        w->receipt_fd=closed? -1:open(w->receipt_path,O_RDONLY|O_NOFOLLOW);
        if(w->receipt_fd<0 || fstat(w->receipt_fd,&record) ||
           original_record.st_dev!=record.st_dev || original_record.st_ino!=record.st_ino)return 0;
    }
    if(fstat(w->receipt_fd,&record) || record.st_size!=(off_t)n)return 0;
    copy=malloc(n);
    assert(copy);
    /* Independent trust anchor in this test: exact bytes approved by the
     * harness, not a checksum sourced from the receipt file. */
    int result=pread(w->receipt_fd,copy,n,0)==(ssize_t)n && !memcmp(copy,packet,n);
    free(copy);
    if(!result)return 0;
    return action==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED || w->gate.fenced!=0;
}
static int allow_first_two_writes(void *data,DollyVetStage stage,uint64_t n) {
    (void)stage;(void)n;
    return ((PrivateWorker *)data)->writes<2;
}
static int worker_start(PrivateWorker *w,const struct stat *identity,uint64_t epoch) {
    struct stat opened;
    w->epoch=epoch;w->token=epoch+1;w->writes=0;
    if(fstat(w->disk_fd,&opened) || opened.st_dev!=identity->st_dev ||
       opened.st_ino!=identity->st_ino || opened.st_size!=(off_t)sizeof(disk) ||
       !dolly_maintenance_open_fenced(&w->gate,media,sizeof(disk),BS,w->epoch,backing_io,w,
                                worker_fence_load,worker_fence_store,w) ||
       (epoch!=10u && !w->gate.fenced))return 0;
    DollyMaintenanceTarget t={.extent={.bytes=sizeof(disk),.first=W_BOOT,.length=NB*BS,.sector=BS},
                              .epoch=epoch};
    memcpy(t.extent.id,media,sizeof(media));
    DollyMaintenanceOffer offer={t,DOLLY_MAINTENANCE_CONTRACT_V1,DOLLY_MAINTENANCE_REQUIRED};
    assert(!dolly_unformat_device_claim(&w->txn,&w->gate,w->token,DOLLY_MAINTENANCE_FIXTURE,&t,&offer));
    ++offer.target.epoch;
    assert(!dolly_unformat_device_claim(&w->txn,&w->gate,w->token,DOLLY_MAINTENANCE_QUALIFIED,&t,&offer));
    DollyMaintenanceTarget stale=offer.target;
    assert(!dolly_unformat_device_claim(&w->txn,&w->gate,w->token,DOLLY_MAINTENANCE_QUALIFIED,&stale,&offer));
    offer.target.epoch=epoch;
    assert(w->gate.owner==0);
    return dolly_unformat_device_claim(&w->txn,&w->gate,w->token,DOLLY_MAINTENANCE_QUALIFIED,&t,&offer);
}
static DollyBlockReadResult guarded_image_read(void *data,uint64_t at,void *out,size_t len) {
    if(len!=BS || at%BS || !guarded_read(data,at,out,len))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,len};
}
static void file_backed_guarded(DollyBlockSource *r) {
    for(unsigned undo=0;undo<2;++undo) {
        char file[]="/tmp/dolly-worker-disk-XXXXXX",receipt[]="/tmp/dolly-worker-receipt-XXXXXX";
        char fence[]="/tmp/dolly-worker-fence-XXXXXX";
        const unsigned char empty=DOLLY_FENCE_EMPTY;
        struct stat identity;
        PrivateWorker w={.disk_fd=mkstemp(file),.receipt_fd=mkstemp(receipt),
                         .fence_fd=mkstemp(fence),.receipt_path=receipt};
        int offer=0;
        assert(w.disk_fd>=0 && w.receipt_fd>=0 && w.fence_fd>=0 && !fstat(w.disk_fd,&identity));
        assert(pwrite(w.fence_fd,&empty,1,0)==1 && !fsync(w.fence_fd));
        assert(pwrite(w.disk_fd,original,sizeof(original),0)==sizeof(original) && !fsync(w.disk_fd));
        assert(worker_start(&w,&identity,10));
        const DollyVetSectorIO io={&w,reserved,NULL,guarded_read,NULL};
        const DollyVetHooks stop={&w,allow_first_two_writes,NULL};
        DollyBlockSource *image=NULL;
        void *packet=NULL;
        size_t size=0;
        const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]};
        const char *paths[]={"DIR/AN"};
        assert(dolly_block_open_backend(sizeof(disk),guarded_image_read,leave,&w,&image)==DOLLY_BLOCK_OK);
        assert(dolly_unformat_selective_review_image(image,media,1,&j.target,r,&keep,paths,1,NULL,
                    &packet,&size)==DOLLY_UNFORMAT_FFS_READY && packet && size);
        dolly_block_close(image);
        const unsigned char *iff=packet;
        w.approved=iff;w.bytes=size;
        assert(dolly_unformat_device_execute(&w.txn,r,&flat,iff,size,DOLLY_UNFORMAT_SELECTIVE_RESUME,
              trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED && !w.writes);
        --w.bytes;
        assert(dolly_unformat_device_execute(&w.txn,r,&flat,iff,size,DOLLY_UNFORMAT_SELECTIVE_APPLY,
              trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED && !w.writes && !w.gate.fenced);
        ++w.bytes;
        assert(dolly_unformat_device_execute(&w.txn,r,&flat,iff,size,DOLLY_UNFORMAT_SELECTIVE_APPLY,
              trusted_test_receipt,&w,&stop,&offer)==DOLLY_VET_SECTOR_UNCERTAIN);
        assert(offer && w.writes==2 && guarded_read(&w,W_BOOT,snap[BASE],BS) && !memcmp(snap[BASE],"ABRT",4));
        assert(!dolly_maintenance_release(&w.gate,w.token,w.epoch));
        assert(dolly_unformat_device_detach(&w.txn));
        assert_offline_target(&w);
        /* Reopen all descriptors and use the persisted fence in a fresh
         * controller epoch. Guest reboot is intentionally not claimed. */
        assert(!close(w.disk_fd) && !close(w.receipt_fd) && !close(w.fence_fd));
        w.disk_fd=open(file,O_RDONLY);w.receipt_fd=open(receipt,O_RDONLY);
        w.fence_fd=open(fence,O_RDWR);
        assert(w.disk_fd>=0 && w.receipt_fd>=0 && w.fence_fd>=0 && worker_start(&w,&identity,11));
        assert_offline_target(&w);
        assert(pread(w.disk_fd,snap,sizeof(snap),0)==sizeof(snap));
        assert(dolly_unformat_selective_verify_terminal(&io,sizeof(disk),media,r,&flat,iff,size,
              DOLLY_UNFORMAT_SELECTIVE_RESUME,trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,iff,size,
              trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_VERIFIED && !w.writes);
        assert(pread(w.disk_fd,disk,sizeof(disk),0)==sizeof(disk) && !memcmp(snap,disk,sizeof(disk)));
        dolly_maintenance_revoke(&w.gate);
        assert(!dolly_unformat_device_detach(&w.txn));
        assert(!close(w.disk_fd));
        w.disk_fd=open(file,O_RDWR);
        assert(w.disk_fd>=0 && worker_start(&w,&identity,12));
        assert(!dolly_maintenance_dispatch(&w.gate,11,10,1,DOLLY_MAINTENANCE_WRITE,W_BOOT,BS,original[BASE]));
        const DollyUnformatSelectiveMode mode=undo?DOLLY_UNFORMAT_SELECTIVE_UNDO:DOLLY_UNFORMAT_SELECTIVE_RESUME;
        w.approved=iff+1;w.bytes=size-1;
        assert(dolly_unformat_device_execute(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED && !offer && !w.writes);
        w.approved=iff;w.bytes=size;
        assert(!close(w.receipt_fd));
        w.receipt_fd=open(receipt,O_RDWR);
        assert(w.receipt_fd>=0);
        const unsigned char changed=(unsigned char)(iff[0]^1u);
        assert(pwrite(w.receipt_fd,&changed,1,0)==1 && !fsync(w.receipt_fd));
        assert(dolly_unformat_device_execute(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED && !offer && !w.writes);
        assert(pwrite(w.receipt_fd,iff,1,0)==1 && !fsync(w.receipt_fd) && !close(w.receipt_fd));
        w.receipt_fd=open(receipt,O_RDONLY);
        assert(w.receipt_fd>=0);
        assert(dolly_unformat_device_execute(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED && !offer);
        assert_offline_target(&w);
        /* Simulate dying just after the terminal boot write was flushed
         * but before releasing the independently persisted controller fence. */
        const unsigned prior_writes=w.writes;
        assert(prior_writes>0);
        dolly_maintenance_revoke(&w.gate);
        assert(!dolly_unformat_device_detach(&w.txn));
        assert(!close(w.disk_fd) && !close(w.fence_fd));
        w.disk_fd=open(file,O_RDWR);w.fence_fd=open(fence,O_RDWR);
        assert(w.disk_fd>=0 && w.fence_fd>=0 && worker_start(&w,&identity,13));
        assert_offline_target(&w);
        const DollyUnformatSelectiveMode wrong=undo?DOLLY_UNFORMAT_SELECTIVE_RESUME:DOLLY_UNFORMAT_SELECTIVE_UNDO;
        assert(dolly_unformat_device_seal(&w.txn,r,&flat,iff,size,
              wrong,trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_REFUSED && !w.writes);
        assert(dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,iff,size,
              trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_REFUSED && !w.writes);
        --w.bytes;
        assert(dolly_unformat_device_seal(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_REFUSED && !w.writes);
        ++w.bytes;
        /* Fault injection outside the controller: a corrupt neighboring
         * byte must not allow the transaction fence to be cleared. */
        const unsigned char injected=(unsigned char)(original[NEIGHBOR][7]^1u);
        assert(pwrite(w.disk_fd,&injected,1,NEIGHBOR*BS+7)==1);
        assert(dolly_unformat_device_seal(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_REFUSED && !w.writes);
        assert(pwrite(w.disk_fd,original[NEIGHBOR]+7,1,NEIGHBOR*BS+7)==1);
        w.deny_clear=1;
        assert(dolly_unformat_device_seal(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_UNCERTAIN && !w.writes);
        assert(!w.gate.online && !dolly_unformat_device_detach(&w.txn));
        assert(!close(w.disk_fd) && !close(w.fence_fd));
        w.disk_fd=open(file,O_RDWR);w.fence_fd=open(fence,O_RDWR);
        assert(w.disk_fd>=0 && w.fence_fd>=0 && worker_start(&w,&identity,14));
        assert_offline_target(&w);
        w.deny_clear=0;
        assert(dolly_unformat_device_seal(&w.txn,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_VERIFIED && !w.writes && !w.txn.lease);
        assert(dolly_maintenance_dispatch(&w.gate,1,w.epoch,0,DOLLY_MAINTENANCE_READ,0,sizeof(snap),snap));
        assert(!memcmp(snap,undo?original:recovered,sizeof(snap)));
        DollyMaintenanceFence cleared;
        assert(worker_fence_load(&w,&cleared)==DOLLY_FENCE_EMPTY);
        assert(!close(w.disk_fd) && !close(w.receipt_fd) && !close(w.fence_fd));
        assert(!unlink(file) && !unlink(receipt) && !unlink(fence));
        free(packet);
    }
}
