/* Host-only test: a child keeps one sector volatile until the explicit
 * host barrier; transport acknowledgement does not persist anything.
 * _exit then discards process state without normal cleanup. */
#include <sys/wait.h>

typedef struct {
    int fd;
    struct stat identity;
    unsigned submitted,cut_at;
    int cut_after_sync,pending;
    off_t offset;
    unsigned char bytes[BS];
    Tx receipt;
} FsyncFixture;

static int checkpoint_idle(void *context) {
    const FsyncFixture *f=context;
    struct stat live;
    return fstat(f->fd,&live)==0 && S_ISREG(live.st_mode) &&
           live.st_dev==f->identity.st_dev && live.st_ino==f->identity.st_ino &&
           live.st_size==(off_t)sizeof(disk);
}

static int checkpoint_ack(void *context) {
    return checkpoint_idle(context);
}

static int checkpoint_read(void *context,uint64_t at,void *out,size_t len) {
    FsyncFixture *f=context;
    if(len!=BS || at%BS || at>sizeof(disk)-BS)return 0;
    if(f->pending && (off_t)at==f->offset) {
        memcpy(out,f->bytes,len);return 1;
    }
    return pread(f->fd,out,len,(off_t)at)==(ssize_t)len;
}
static int checkpoint_write(void *context,uint64_t at,const void *in,size_t len) {
    FsyncFixture *f=context;
    if(f->pending || len!=BS || at%BS || at<W_BOOT || at>=NEIGHBOR*BS)return 0;
    memcpy(f->bytes,in,len);f->offset=(off_t)at;f->pending=1;++f->submitted;
    return 1;
}

static DollyUnformatSyncResult checkpoint_sync(void *context) {
    FsyncFixture *f=context;
    const int cut=f->pending && f->cut_at==f->submitted;
    if(cut && !f->cut_after_sync)_exit(41);
    if((f->pending && pwrite(f->fd,f->bytes,BS,f->offset)!=BS) || fsync(f->fd)!=0)
        return DOLLY_UNFORMAT_SYNC_FAILED;
    f->pending=0;
    if(cut)_exit(42);
    return DOLLY_UNFORMAT_SYNC_MEDIA_SYNCED;
}

static void test_fsync_checkpoints(DollyBlockSource *r) {
    const DollyUnformatResumeIff view={j.target.start,j.target.length,DOS1,DOLLY_UNFORMAT_RESUME_DUF1,
        original[BASE],original[BASE],NULL,0};
    const size_t payload_n=dolly_unformat_selective_journal_size(&j);
    unsigned char *payload=malloc(payload_n);
    assert(payload && dolly_unformat_selective_journal_encode(&j,payload,payload_n));
    DollyUnformatResumeIff encoded=view;encoded.payload=payload;encoded.payload_size=payload_n;
    const size_t len=dolly_unformat_resume_iff_size(&encoded);
    unsigned char *iff=malloc(len);
    assert(len && iff && dolly_unformat_resume_iff_encode(&encoded,iff,len));
    const unsigned last=j.plan.count+3u;
    /* Kill before and after each barrier with a pending write. */
    for(unsigned cut=1;cut<last;++cut)for(int after=0;after<=1;++after) {
        char file[]="/tmp/dolly-fsync-hdf-XXXXXX";
        FsyncFixture f={.fd=mkstemp(file),.cut_at=cut,.cut_after_sync=after};
        assert(f.fd>=0 && pwrite(f.fd,original,sizeof(original),0)==sizeof(original) &&
               fsync(f.fd)==0 && fstat(f.fd,&f.identity)==0);
        const pid_t child=fork();
        assert(child>=0);
        if(child==0) {
            DollyUnformatPersistence state;
            DollyVetSectorIO io;
            const DollyVetSectorIO transport={&f,checkpoint_idle,checkpoint_ack,
                                             checkpoint_read,checkpoint_write};
            reset(&f.receipt,0,0);
            assert(dolly_unformat_persistence_bind(&state,&transport,checkpoint_sync,&io));
            (void)dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,iff,len,
                 DOLLY_UNFORMAT_SELECTIVE_APPLY,store,&f.receipt,NULL,NULL);
            _exit(43); /* Cut was not reached. */
        }
        assert(close(f.fd)==0);
        int status=0;
        assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==41+after);
        f.fd=open(file,O_RDWR|O_NOFOLLOW);
        assert(f.fd>=0 && checkpoint_idle(&f) && pread(f.fd,snap,sizeof(snap),0)==sizeof(snap));
        if(cut==1u && !after)assert(!memcmp(snap,original,sizeof(snap)));
        else {
            assert(!memcmp(snap[BASE],"ABRT",4u) && !memcmp(snap,original,BASE*BS) &&
                   !memcmp(snap[NEIGHBOR],original[NEIGHBOR],NB*BS));
            DollyUnformatPersistence state;
            DollyVetSectorIO io;
            const DollyVetSectorIO transport={&f,checkpoint_idle,checkpoint_ack,
                                             checkpoint_read,checkpoint_write};
            f.cut_at=0;reset(&f.receipt,0,0);
            f.receipt.store=iff;f.receipt.store_size=len; /* Independent exact QA approval. */
            assert(dolly_unformat_persistence_bind(&state,&transport,checkpoint_sync,&io));
            assert(dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,iff,len,
                     DOLLY_UNFORMAT_SELECTIVE_RESUME,store,&f.receipt,NULL,NULL)
                     ==DOLLY_VET_SECTOR_VERIFIED);
            assert(f.pending && f.offset==W_BOOT && !memcmp(f.bytes,recovered[BASE],BS));
            assert(pread(f.fd,snap,sizeof(snap),0)==sizeof(snap) && !memcmp(snap[BASE],"ABRT",4u));
            memcpy(snap[BASE],recovered[BASE],4u);
            assert(!memcmp(snap,recovered,sizeof(snap)));
            /* A later, ordinary cache drain can make the final tag visible. */
            assert(checkpoint_sync(&f)==DOLLY_UNFORMAT_SYNC_MEDIA_SYNCED);
            assert(pread(f.fd,snap,sizeof(snap),0)==sizeof(snap) && !memcmp(snap,recovered,sizeof(snap)));
        }
        assert(close(f.fd)==0 && unlink(file)==0);
    }
    printf("POSIX HDF: %u abrupt exits around fsync barriers, cold readback and Resume PASS.\n",2u*(last-1u));
    free(iff);free(payload);
}
