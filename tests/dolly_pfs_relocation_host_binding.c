#include "dolly_pfs_relocation_host_binding.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

extern int dolly_pfs_relocation_open_host_preview(DollyBlockSource *,uint64_t,uint32_t,uint32_t,DollyBlockSource **);

typedef struct BoundProjection {
    int source_fd,target_fd;
    DollyBlockSource *input,*preview;
    struct stat source_id,target_id;
} BoundProjection;

static int same_inode(const struct stat *a,const struct stat *b) {
    return a->st_dev==b->st_dev && a->st_ino==b->st_ino;
}
static int same_version(const struct stat *a,const struct stat *b) {
    return same_inode(a,b) && a->st_size==b->st_size &&
           a->st_mtim.tv_sec==b->st_mtim.tv_sec && a->st_mtim.tv_nsec==b->st_mtim.tv_nsec &&
           a->st_ctim.tv_sec==b->st_ctim.tv_sec && a->st_ctim.tv_nsec==b->st_ctim.tv_nsec;
}
static int unchanged(int fd,const struct stat *expected) {
    struct stat current;
    return fstat(fd,&current)==0 && same_version(&current,expected);
}

static DollyBlockReadResult fd_read(int fd,uint64_t offset,void *out,size_t bytes) {
    size_t read=0;
    while(read<bytes) {
        size_t want=bytes-read;
        if(want>8192u)want=8192u;
        ssize_t got=pread(fd,(unsigned char *)out+read,want,(off_t)(offset+read));
        if(got<0 && errno==EINTR)continue;
        if(got<0)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,read};
        if(!got)return (DollyBlockReadResult){DOLLY_BLOCK_ESHORT,read};
        read+=(size_t)got;
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,read};
}
static DollyBlockReadResult source_read(void *ctx,uint64_t offset,void *out,size_t bytes) {
    BoundProjection *b=ctx;
    return fd_read(b->source_fd,offset,out,bytes);
}
static DollyBlockReadResult replay_read(void *ctx,uint64_t offset,void *out,size_t bytes) {
    BoundProjection *b=ctx;
    if(!unchanged(b->source_fd,&b->source_id) || !unchanged(b->target_fd,&b->target_id))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    DollyBlockReadResult result=dolly_block_read(b->preview,offset,out,bytes);
    if(!unchanged(b->source_fd,&b->source_id) || !unchanged(b->target_fd,&b->target_id))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return result;
}
static void borrow(void *ctx) {(void)ctx;}
static void release(void *ctx) {
    BoundProjection *b=ctx;
    dolly_block_close(b->preview);dolly_block_close(b->input);
    if(b->source_fd>=0)close(b->source_fd);
    if(b->target_fd>=0)close(b->target_fd);
    free(b);
}

static int hash_bytes(BoundProjection *b,DollyBlockSource *reader,uint64_t start,
                      uint64_t bytes,unsigned char digest[DOLLY_SHA256_BYTES]) {
    unsigned char buffer[4096];
    DollySha256 sha;
    dolly_sha256_init(&sha);
    for(uint64_t at=0;at<bytes;) {
        const size_t n=bytes-at<sizeof(buffer)?(size_t)(bytes-at):sizeof(buffer);
        DollyBlockReadResult r=reader?dolly_block_read(reader,start+at,buffer,n)
                                      :fd_read(b->target_fd,start+at,buffer,n);
        if(r.status!=DOLLY_BLOCK_OK)return 0;
        dolly_sha256_update(&sha,buffer,n);at+=n;
    }
    dolly_sha256_final(&sha,digest);
    return 1;
}

static BoundProjection *prepare(const char *source,const char *target,uint64_t start,
                                uint32_t source_blocks,uint32_t target_blocks,
                                DollyPfsRelocationBinding *observed) {
    if(!source || !target || !target_blocks || target_blocks>=source_blocks ||
       source_blocks>8192u || (start%512u))return NULL;
    const uint64_t src_bytes=(uint64_t)source_blocks*512u,dst_bytes=(uint64_t)target_blocks*512u;
    BoundProjection *b=calloc(1,sizeof(*b));
    if(!b)return NULL;
    b->target_fd=-1;
    b->source_fd=open(source,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(b->source_fd<0 || flock(b->source_fd,LOCK_SH|LOCK_NB)!=0)goto refuse;
    b->target_fd=open(target,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(b->target_fd<0 || flock(b->target_fd,LOCK_SH|LOCK_NB)!=0 ||
       fstat(b->source_fd,&b->source_id) || fstat(b->target_fd,&b->target_id) ||
       !S_ISREG(b->source_id.st_mode) || !S_ISREG(b->target_id.st_mode) ||
       same_inode(&b->source_id,&b->target_id) || b->source_id.st_size<0 ||
       start>(uint64_t)b->source_id.st_size || src_bytes>(uint64_t)b->source_id.st_size-start ||
       b->target_id.st_size!=(off_t)dst_bytes)goto refuse;
    /* These advisory locks and stamps are sufficient for this no-write
     * rehearsal, not proof of isolation against an uncooperative writer. */
    if(dolly_block_open_backend((uint64_t)b->source_id.st_size,source_read,borrow,b,&b->input)!=DOLLY_BLOCK_OK ||
       !hash_bytes(b,b->input,start,src_bytes,observed->source) ||
       !hash_bytes(b,NULL,0,dst_bytes,observed->target) ||
       !dolly_pfs_relocation_open_host_preview(b->input,start,source_blocks,target_blocks,&b->preview) ||
       !hash_bytes(b,b->preview,0,dst_bytes,observed->projection) ||
       !unchanged(b->source_fd,&b->source_id) || !unchanged(b->target_fd,&b->target_id))goto refuse;
    observed->source_id=b->source_id;observed->target_id=b->target_id;
    observed->start=start;observed->source_blocks=source_blocks;observed->target_blocks=target_blocks;
    observed->valid=1;
    return b;
refuse:
    release(b);return NULL;
}

int dolly_pfs_relocation_host_plan(const char *source,const char *target,uint64_t start,
                                  uint32_t source_blocks,uint32_t target_blocks,
                                  DollyPfsRelocationBinding *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    DollyPfsRelocationBinding observed={0};
    BoundProjection *b=prepare(source,target,start,source_blocks,target_blocks,&observed);
    if(!b)return 0;
    release(b);
    *plan=observed;return 1;
}

int dolly_pfs_relocation_host_restage(const char *source,const char *target,
                                     const DollyPfsRelocationBinding *plan,DollyBlockSource **view) {
    if(!plan || !plan->valid || !view)return 0;
    DollyPfsRelocationBinding checked={0};
    BoundProjection *b=prepare(source,target,plan->start,plan->source_blocks,plan->target_blocks,&checked);
    if(!b)return 0;
    if(!same_version(&plan->source_id,&checked.source_id) || !same_version(&plan->target_id,&checked.target_id) ||
       memcmp(plan->source,checked.source,DOLLY_SHA256_BYTES) ||
       memcmp(plan->target,checked.target,DOLLY_SHA256_BYTES) ||
       memcmp(plan->projection,checked.projection,DOLLY_SHA256_BYTES) ||
       dolly_block_open_backend((uint64_t)plan->target_blocks*512u,replay_read,release,b,view)!=DOLLY_BLOCK_OK) {
        release(b);return 0;
    }
    return 1;
}
