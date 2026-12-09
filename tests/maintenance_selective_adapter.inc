/* POSIX host-only integration with the existing selective QA fixture.
 * The only live requests to the scratch disk go through this worker. */
#include "dolly_maintenance_lease.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    DollyMaintenanceLease gate;
    int disk_fd,receipt_fd;
    uint64_t epoch,token;
    unsigned writes;
    size_t bytes;
    const unsigned char *approved;
    const char *receipt_path;
} PrivateWorker;

static int backing_io(void *data,DollyMaintenanceOp op,uint64_t at,uint64_t len,void *buf) {
    PrivateWorker *w=data;
    switch(op) {
        case DOLLY_MAINTENANCE_READ:
            return pread(w->disk_fd,buf,(size_t)len,(off_t)at)==(ssize_t)len;
        case DOLLY_MAINTENANCE_WRITE:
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
static int guarded_write(void *data,uint64_t at,const void *in,size_t len) {
    PrivateWorker *w=data;
    unsigned char checks[BS];
    /* Queue ordinary requests through the same gate before every real
     * mutation: no target read/write or sibling write; sibling read OK. */
    assert(!dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_READ,W_BOOT,BS,checks));
    assert(!dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_WRITE,W_BOOT,BS,ref[0]));
    assert(!dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_WRITE,NEIGHBOR*BS,BS,ref[0]));
    assert(dolly_maintenance_dispatch(&w->gate,1,w->epoch,0,
           DOLLY_MAINTENANCE_READ,NEIGHBOR*BS,BS,checks));
    assert(!memcmp(checks,original[NEIGHBOR],BS));
    return dolly_maintenance_dispatch(&w->gate,w->token,w->epoch,1,
                                     DOLLY_MAINTENANCE_WRITE,at,len,(void *)in);
}
static int guarded_flush(void *data) {
    PrivateWorker *w=data;
    return dolly_maintenance_dispatch(&w->gate,w->token,w->epoch,1,DOLLY_MAINTENANCE_FLUSH,0,0,NULL);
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
    return result;
}
static int allow_first_two_writes(void *data,DollyVetStage stage,uint64_t n) {
    (void)stage;(void)n;
    return ((PrivateWorker *)data)->writes<2;
}
static int worker_start(PrivateWorker *w,const struct stat *identity,uint64_t epoch) {
    struct stat opened;
    w->epoch=epoch;w->token=epoch+1;w->writes=0;
    return !fstat(w->disk_fd,&opened) && opened.st_dev==identity->st_dev &&
           opened.st_ino==identity->st_ino && opened.st_size==(off_t)sizeof(disk) &&
           dolly_maintenance_init(&w->gate,media,sizeof(disk),BS,w->epoch,backing_io,w) &&
           dolly_maintenance_acquire_stable_disk(&w->gate,w->token,w->epoch,media,sizeof(disk),W_BOOT,NB*BS);
}
static DollyBlockReadResult guarded_image_read(void *data,uint64_t at,void *out,size_t len) {
    if(len!=BS || at%BS || !guarded_read(data,at,out,len))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,len};
}
static void file_backed_guarded(DollyBlockSource *r) {
    for(unsigned undo=0;undo<2;++undo) {
        char file[]="/tmp/dolly-worker-disk-XXXXXX",receipt[]="/tmp/dolly-worker-receipt-XXXXXX";
        struct stat identity;
        PrivateWorker w={.disk_fd=mkstemp(file),.receipt_fd=mkstemp(receipt),
                         .receipt_path=receipt};
        int offer=0;
        assert(w.disk_fd>=0 && w.receipt_fd>=0 && !fstat(w.disk_fd,&identity));
        assert(pwrite(w.disk_fd,original,sizeof(original),0)==sizeof(original) && !fsync(w.disk_fd));
        assert(worker_start(&w,&identity,10));
        const DollyVetSectorIO io={&w,reserved,guarded_flush,guarded_read,guarded_write};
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
        assert(dolly_unformat_selective_apply_staged_image(&io,sizeof(disk),media,r,&j.target,iff,size,
              trusted_test_receipt,&w,&stop,&offer)==DOLLY_VET_SECTOR_UNCERTAIN);
        assert(offer && w.writes==2 && guarded_read(&w,W_BOOT,snap[BASE],BS) && !memcmp(snap[BASE],"ABRT",4));
        /* Close and reopen both descriptors and establish a new controller
         * epoch. Guest cold reboot is intentionally not claimed. */
        assert(!close(w.disk_fd) && !close(w.receipt_fd));
        w.disk_fd=open(file,O_RDONLY);w.receipt_fd=open(receipt,O_RDONLY);
        assert(w.disk_fd>=0 && w.receipt_fd>=0 && worker_start(&w,&identity,11));
        assert(pread(w.disk_fd,snap,sizeof(snap),0)==sizeof(snap));
        assert(dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,iff,size,
              trusted_test_receipt,&w,NULL)==DOLLY_VET_SECTOR_VERIFIED && !w.writes);
        assert(pread(w.disk_fd,disk,sizeof(disk),0)==sizeof(disk) && !memcmp(snap,disk,sizeof(disk)));
        assert(!close(w.disk_fd));
        w.disk_fd=open(file,O_RDWR);
        assert(w.disk_fd>=0 && worker_start(&w,&identity,12));
        assert(!dolly_maintenance_dispatch(&w.gate,11,10,1,DOLLY_MAINTENANCE_WRITE,W_BOOT,BS,original[BASE]));
        const DollyUnformatSelectiveMode mode=undo?DOLLY_UNFORMAT_SELECTIVE_UNDO:DOLLY_UNFORMAT_SELECTIVE_RESUME;
        w.approved=iff+1;w.bytes=size-1;
        assert(dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED && !offer && !w.writes);
        w.approved=iff;w.bytes=size;
        assert(!close(w.receipt_fd));
        w.receipt_fd=open(receipt,O_RDWR);
        assert(w.receipt_fd>=0);
        const unsigned char changed=(unsigned char)(iff[0]^1u);
        assert(pwrite(w.receipt_fd,&changed,1,0)==1 && !fsync(w.receipt_fd));
        assert(dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED && !offer && !w.writes);
        assert(pwrite(w.receipt_fd,iff,1,0)==1 && !fsync(w.receipt_fd) && !close(w.receipt_fd));
        w.receipt_fd=open(receipt,O_RDONLY);
        assert(w.receipt_fd>=0);
        assert(dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,iff,size,
              mode,trusted_test_receipt,&w,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED && !offer);
        assert(dolly_maintenance_release(&w.gate,w.token,w.epoch));
        assert(dolly_maintenance_dispatch(&w.gate,1,w.epoch,0,DOLLY_MAINTENANCE_READ,0,sizeof(snap),snap));
        assert(!memcmp(snap,undo?original:recovered,sizeof(snap)));
        assert(!close(w.disk_fd) && !close(w.receipt_fd) && !unlink(file) && !unlink(receipt));
        free(packet);
    }
}
