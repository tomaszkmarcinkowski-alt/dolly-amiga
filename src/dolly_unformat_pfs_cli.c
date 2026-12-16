#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "dolly_unformat_pfs.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct Image {
    int fd;
    struct stat identity;
    DollyBlockSource *source;
} Image;

static volatile sig_atomic_t stopped;
static void interrupt(int signal_number) {(void)signal_number;stopped=1;}
static int poll(void *context,DollyUnformatPfsStage stage,uint64_t at,uint64_t total) {
    (void)context;(void)stage;(void)at;(void)total;return !stopped;
}

static DollyBlockReadResult fd_read(void *raw,uint64_t at,void *buf,size_t n) {
    const int fd=*(const int *)raw;
    size_t read=0;
    while(read<n && !stopped) {
        const ssize_t len=pread(fd,(unsigned char *)buf+read,n-read,(off_t)(at+read));
        if(len<0) {if(errno==EINTR)continue;return (DollyBlockReadResult){DOLLY_BLOCK_EIO,read};}
        if(!len)break;
        read+=(size_t)len;
    }
    return (DollyBlockReadResult){read==n?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT,read};
}

static int fd_write(void *raw,uint64_t at,const void *buf,size_t n) {
    const int fd=*(const int *)raw;
    size_t written=0;
    while(written<n && !stopped) {
        const ssize_t len=pwrite(fd,(const unsigned char *)buf+written,n-written,(off_t)(at+written));
        if(len<0) {if(errno==EINTR)continue;return 0;}
        if(!len)return 0;
        written+=(size_t)len;
    }
    return written==n;
}

static int fd_flush(void *raw) {return fsync(*(const int *)raw)==0;}
static void leave_open(void *raw) {(void)raw;}

static int open_image(const char *path,Image *image) {
    image->fd=open(path,O_RDONLY|O_NONBLOCK);
    return image->fd>=0 && fstat(image->fd,&image->identity)==0 &&
           S_ISREG(image->identity.st_mode) && image->identity.st_size>0 &&
           dolly_block_open_backend((uint64_t)image->identity.st_size,fd_read,leave_open,
                                    &image->fd,&image->source)==DOLLY_BLOCK_OK;
}

static int same_inode(const struct stat *a,const struct stat *b) {
    return a->st_dev==b->st_dev && a->st_ino==b->st_ino;
}

static int stable(const Image *image) {
    struct stat after;
    return fstat(image->fd,&after)==0 && same_inode(&after,&image->identity) &&
           after.st_size==image->identity.st_size &&
           after.st_mtim.tv_sec==image->identity.st_mtim.tv_sec &&
           after.st_mtim.tv_nsec==image->identity.st_mtim.tv_nsec &&
           after.st_ctim.tv_sec==image->identity.st_ctim.tv_sec &&
           after.st_ctim.tv_nsec==image->identity.st_ctim.tv_nsec;
}

static int stable_scratch(int fd,const char *path,uint64_t size) {
    struct stat a,b;
    return fstat(fd,&a)==0 && lstat(path,&b)==0 && same_inode(&a,&b) &&
           S_ISREG(a.st_mode) && a.st_nlink==1 && a.st_size>0 && (uint64_t)a.st_size==size;
}

static void cleanup(Image *image) {
    dolly_block_close(image->source);
    if(image->fd>=0)close(image->fd);
}

static void usage(void) {
    fputs("Usage: dolly-unformat-pfs --probe CURRENT-HDF PRE-FORMAT-HDF [PARTITION]\n"
          "       dolly-unformat-pfs --survey CURRENT-HDF [PARTITION]\n"
          "       dolly-unformat-pfs --verify-candidate CURRENT-HDF [PARTITION]\n"
          "       dolly-unformat-pfs --restore-from-trusted-reference CURRENT-HDF\n"
          "                         PRE-FORMAT-HDF NEW-HDF [PARTITION]\n"
          "PARTITION: one-based RDB ordinal; required when there is more than one.\n"
          "Supply the independently trusted pre-format reference. Never use live media.\n",
          stderr);
}

int main(int argc,char **argv) {
    const int restore=argc>1 && !strcmp(argv[1],"--restore-from-trusted-reference");
    const int survey=argc>1 && !strcmp(argv[1],"--survey");
    const int candidate=argc>1 && !strcmp(argv[1],"--verify-candidate");
    const int required=restore?5:(survey || candidate)?3:4;
    if(argc<required || argc>required+1 ||
       (!restore && !survey && !candidate && strcmp(argv[1],"--probe"))) {usage();return 2;}
    unsigned partition=0;
    if(argc==required+1) {
        const char *text=argv[argc-1];
        char *end=NULL;
        errno=0;
        const unsigned long n=strtoul(text,&end,10);
        if(errno || text[0]<'0' || text[0]>'9' || !end || *end || !n || n>UINT_MAX) {
            usage();return 2;
        }
        partition=(unsigned)n;
    }
    struct sigaction action={0};
    action.sa_handler=interrupt;
    sigemptyset(&action.sa_mask);
    if(sigaction(SIGINT,&action,NULL) || sigaction(SIGTERM,&action,NULL))return 2;
    Image current={.fd=-1},reference={.fd=-1};
    int fd=-1,created=0,rc=1;
    char *temp=NULL;
    const char *why="Could not open two different ordinary HDF input files.";
    if(candidate) {
        DollyBlockSource *view=NULL;
        unsigned selected=0;
        why="No unique PFS reconstruction passed the complete read-only audit.";
        const int valid=open_image(argv[2],&current) &&
            dolly_unformat_pfs_open_candidate(current.source,partition,poll,NULL,&selected,&view)==
                DOLLY_UNFORMAT_PFS_READY && stable(&current);
        dolly_block_close(view);
        if(!valid)goto done;
        printf("PFS/3 partition %u: projected filesystem passed the complete audit; no image written.\n",selected);
        rc=0;goto done;
    }
    if(survey) {
        DollyPfsUnformatSurvey found;
        unsigned selected=0;
        why="Not a stable, clean and empty supported PFS/3 partition.";
        if(!open_image(argv[2],&current) ||
           dolly_unformat_pfs_survey(current.source,partition,poll,NULL,&selected,&found)!=
              DOLLY_UNFORMAT_PFS_READY || !stable(&current))goto done;
        printf("PFS/3 partition %u: detached roots %lu, indexed roots %lu, broken root indexes %lu.\n",
            selected,(unsigned long)found.detached_roots,(unsigned long)found.indexed_roots,
                     (unsigned long)found.broken_root_indexes);
        if(found.indexed_roots==1u)
            printf("Partition-relative sectors: IB %lu -> AB %lu -> root DB %lu (datestamp %lu).\n",
                (unsigned long)found.index_sector,(unsigned long)found.anode_sector,
                (unsigned long)found.root_sector,(unsigned long)found.root_datestamp);
        if(found.candidate_bitmaps)
            printf("Detached bitmap indexes %lu, matching %lu, corroborated tree entries %lu.\n",
                (unsigned long)found.candidate_bitmaps,(unsigned long)found.matching_bitmaps,
                (unsigned long)found.corroborated_entries);
        puts("Historical evidence only; no generation selected and no image written.");
        rc=0;goto done;
    }
    if(!open_image(argv[2],&current) || !open_image(argv[3],&reference) ||
       same_inode(&current.identity,&reference.identity))goto done;
    DollyUnformatPfsPlan plan;
    why="Reference or current image failed the assisted-Unformat scope check.";
    if(dolly_unformat_pfs_probe(current.source,reference.source,partition,poll,NULL,&plan)!=
       DOLLY_UNFORMAT_PFS_READY || !stable(&current) || !stable(&reference))goto done;
    printf("PFS/3 partition %u: %lu reserved metadata sectors differ; %lu reference entries.\n",
           plan.partition,(unsigned long)plan.scope.changed_metadata,
                          (unsigned long)plan.scope.reference_entries);
    if(!restore) {puts("Read-only probe; no image written.");rc=0;goto done;}
    struct stat exists;
    why="Output path already exists or could not be checked.";
    if(lstat(argv[4],&exists)==0 || errno!=ENOENT)goto done;
    const size_t path_len=strlen(argv[4]);
    const char suffix[]=".dolly-part-XXXXXX";
    why="Could not create an exclusive scratch image next to the destination.";
    if(!path_len || path_len>SIZE_MAX-sizeof(suffix) ||
       !(temp=malloc(path_len+sizeof(suffix))))goto done;
    memcpy(temp,argv[4],path_len);
    memcpy(temp+path_len,suffix,sizeof(suffix));
    if((fd=mkstemp(temp))<0)goto done;
    created=1;
    const DollyUnformatPfsScratch scratch={&fd,fd_write,fd_flush,fd_read};
    why="Staged image did not pass byte verification and an independent Disk Vet audit.";
    if(dolly_unformat_pfs_stage(current.source,reference.source,&plan,&scratch,poll,NULL)!=
       DOLLY_UNFORMAT_PFS_READY || !stable(&current) || !stable(&reference) ||
       !stable_scratch(fd,temp,plan.disk_bytes))goto done;
    why="Could not close the verified scratch image.";
    if(close(fd)!=0) {fd=-1;goto done;}
    fd=-1;
    why="Could not publish new HDF without replacing an existing path.";
    if(stopped || link(temp,argv[4])!=0)goto done;
    puts("Verified new HDF published. Both input images left untouched.");
    rc=0;
done:
    if(fd>=0)close(fd);
    if(created && unlink(temp)!=0)fputs("Could not remove scratch path.\n",stderr);
    free(temp);
    cleanup(&current);cleanup(&reference);
    if(rc)fprintf(stderr,"%s No final image published.\n",stopped?"Interrupted.":why);
    return rc;
}
