#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "dolly_unformat_sfs.h"
#include "dolly_sha256.h"
#include <errno.h>
#include <fcntl.h>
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
static void interrupt(int signal_number) { (void)signal_number; stopped=1; }

static int poll(void *context, DollyVetStage stage, uint64_t n)
{
    (void)context; (void)stage; (void)n;
    return !stopped;
}

static DollyBlockReadResult fd_read(void *opaque,uint64_t at,void *buf,size_t n)
{
    const int fd=*(const int *)opaque;
    size_t read=0;
    while(read<n && !stopped) {
        const ssize_t len=pread(fd,(unsigned char *)buf+read,n-read,(off_t)(at+read));
        if(len<0) {
            if(errno==EINTR)continue;
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,read};
        }
        if(!len)break;
        read+=(size_t)len;
    }
    return (DollyBlockReadResult){read==n?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT,read};
}

static int fd_append(void *opaque, const void *buf, size_t n)
{
    const int fd=*(const int *)opaque;
    size_t done=0;
    while(done<n && !stopped) {
        const ssize_t len=write(fd,(const unsigned char *)buf+done,n-done);
        if(len<0) { if(errno==EINTR)continue; return 0; }
        if(!len)return 0;
        done+=(size_t)len;
    }
    return done==n;
}

static void leave_open(void *opaque) { (void)opaque; }

static int open_image(const char *path, Image *image)
{
    image->fd=open(path,O_RDONLY|O_NONBLOCK);
    return image->fd>=0 && fstat(image->fd,&image->identity)==0 &&
           S_ISREG(image->identity.st_mode) && image->identity.st_size>0 &&
           dolly_block_open_backend((uint64_t)image->identity.st_size,fd_read,leave_open,
                                    &image->fd,&image->source)==DOLLY_BLOCK_OK;
}

static int same_inode(const struct stat *a, const struct stat *b)
{
    return a->st_dev==b->st_dev && a->st_ino==b->st_ino;
}

#if defined(__APPLE__)
#define STAT_MTIME st_mtimespec
#define STAT_CTIME st_ctimespec
#else
#define STAT_MTIME st_mtim
#define STAT_CTIME st_ctim
#endif

static int stable(const Image *image)
{
    struct stat after;
    return fstat(image->fd,&after)==0 && same_inode(&after,&image->identity) &&
           after.st_size==image->identity.st_size &&
           after.STAT_MTIME.tv_sec==image->identity.STAT_MTIME.tv_sec &&
           after.STAT_MTIME.tv_nsec==image->identity.STAT_MTIME.tv_nsec &&
           after.STAT_CTIME.tv_sec==image->identity.STAT_CTIME.tv_sec &&
           after.STAT_CTIME.tv_nsec==image->identity.STAT_CTIME.tv_nsec;
}

static void cleanup(Image *image)
{
    dolly_block_close(image->source);
    if(image->fd>=0)close(image->fd);
}

static int get_layout(const Image *image, const DollyVetHooks *hooks, DollyVetLayout *layout)
{
    const DollyVetReport r=dolly_vet_image_pick_layout(image->source,hooks,NULL,NULL,layout);
    return r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues && layout->start &&
           (layout->dos_type==UINT32_C(0x53465300) || layout->dos_type==UINT32_C(0x53465302));
}

static int fingerprint_range(const Image *img,const DollyVetLayout *l,
                             const DollyUnformatSfsFileLink *x,unsigned char digest[32])
{
    unsigned char buf[4096];
    const uint64_t first=(uint64_t)x->first_block*l->block_bytes;
    if(!x->allocation_corroborated || first>=l->length || !x->logical_bytes ||
       x->logical_bytes>l->length-first ||
       x->logical_bytes>(uint64_t)x->blocks*l->block_bytes)return 0;
    DollySha256 sha;
    dolly_sha256_init(&sha);
    for(uint64_t read=0;read<x->logical_bytes;) {
        const size_t n=x->logical_bytes-read<sizeof(buf)?
            (size_t)(x->logical_bytes-read):sizeof(buf);
        const DollyBlockReadResult got=dolly_block_read(img->source,l->start+first+read,buf,n);
        if(stopped || got.status!=DOLLY_BLOCK_OK || got.bytes_read!=n)return 0;
        dolly_sha256_update(&sha,buf,n);
        read+=n;
    }
    dolly_sha256_final(&sha,digest);
    return 1;
}

static void usage(void)
{
    fputs("Usage: dolly-unformat-sfs --survey CURRENT-HDF\n"
          "       dolly-unformat-sfs --verify-projection CURRENT-HDF\n"
          "       dolly-unformat-sfs --probe CURRENT-HDF PRE-FORMAT-HDF\n"
          "       dolly-unformat-sfs --restore-from-trusted-reference CURRENT-HDF\n"
          "                         PRE-FORMAT-HDF NEW-HDF\n"
          "Requires offline, single-partition SFS/0 or SFS/2 RDB images.\n"
          "Survey and projection run without a pre-format reference. Never use live media.\n",
          stderr);
}

#ifdef DOLLY_QA_SFS_PROJECTION
static int make_projection_fixture(const char *src,const char *dest)
{
    Image input={.fd=-1}, output={.fd=-1};
    DollyVetLayout before,after;
    DollyUnformatSfsEvidence evidence;
    const DollyVetHooks hooks={NULL,poll,NULL};
    int fd=-1,created=0,rc=1;
    struct stat identity;
    if(!open_image(src,&input) || !get_layout(&input,&hooks,&before))goto done;
    if((fd=open(dest,O_WRONLY|O_CREAT|O_EXCL,0600))<0)goto done;
    created=1;
    if(dolly_unformat_sfs_qa_fixture(input.source,&before,&hooks,&evidence,fd_append,&fd)
       !=DOLLY_UNFORMAT_SFS_READY || fsync(fd)!=0 || fstat(fd,&identity)!=0)goto done;
    const int close_result=close(fd);
    fd=-1;
    if(close_result || !open_image(dest,&output) || !same_inode(&output.identity,&identity) ||
       !get_layout(&output,&hooks,&after) || after.start!=before.start ||
       after.length!=before.length || after.block_bytes!=before.block_bytes ||
       after.reserved!=before.reserved || after.dos_type!=before.dos_type ||
       !stable(&input) || !stable(&output) || stopped)goto done;
    printf("Disposable SFS/%u QA projection: %u files, reopened and audited.\n",
           (unsigned)(before.dos_type&255u),evidence.file_links);
    rc=0;
done:
    if(fd>=0)close(fd);
    cleanup(&input);cleanup(&output);
    if(rc && created)unlink(dest);
    if(rc)fputs("Could not stage a new audited QA projection.\n",stderr);
    return rc;
}
#endif

int main(int argc, char **argv)
{
#ifdef DOLLY_QA_SFS_PROJECTION
    const int stage_qa=argc==4 && !strcmp(argv[1],"--stage-projection-qa");
#else
    const int stage_qa=0;
#endif
    const int restore=argc>1 && !strcmp(argv[1],"--restore-from-trusted-reference");
    const int project=argc>1 && !strcmp(argv[1],"--verify-projection");
    const int survey=project || (argc>1 && !strcmp(argv[1],"--survey"));
    if(!stage_qa && (argc!=(restore?5:survey?3:4) ||
       (!restore && !survey && strcmp(argv[1],"--probe")))) { usage(); return 2; }
    struct sigaction action={0};
    action.sa_handler=interrupt;
    sigemptyset(&action.sa_mask);
    if(sigaction(SIGINT,&action,NULL) || sigaction(SIGTERM,&action,NULL))return 2;
#ifdef DOLLY_QA_SFS_PROJECTION
    if(stage_qa)return make_projection_fixture(argv[2],argv[3]);
#endif
    Image current={.fd=-1}, reference={.fd=-1}, staged={.fd=-1};
    DollyVetLayout l,r;
    DollyUnformatSfsPlan *plan=NULL;
    const DollyVetHooks hooks={NULL,poll,NULL};
    int fd=-1,created=0,rc=1;
    char *temp=NULL;
    const char *why="Could not open two different ordinary HDF input files.";
    if(survey) {
        DollyUnformatSfsEvidence evidence;
        why="Cannot identify a clean SFS partition in the current HDF.";
        if(!open_image(argv[2],&current) || !get_layout(&current,&hooks,&l))goto done;
        why=project?"The partial SFS projection could not be corroborated and audited.":
                    "No uniquely framed detached journal on a supported empty SFS scaffold.";
        const DollyUnformatSfsResult checked=project?
            dolly_unformat_sfs_audit_projection(current.source,&l,&hooks,&evidence):
            dolly_unformat_sfs_survey(current.source,&l,&hooks,&evidence);
        if(checked!=DOLLY_UNFORMAT_SFS_READY || !stable(&current))goto done;
        if(project) {
            printf("Read-only SFS/%u partial projection passed Disk Vet: %u files. No writes.\n",
                   (unsigned)(l.dos_type&255u),evidence.file_links);
            for(unsigned i=0;i<evidence.review.count;++i)
                printf("  %s/%s (%llu bytes)\n",evidence.review.directory,
                       evidence.review.names+evidence.review.files[i].name_offset,
                       (unsigned long long)evidence.review.files[i].logical_bytes);
            puts("Unverified entries are not restored. Later writes may overwrite recoverable data.");
            rc=0;goto done;
        }
        /* Read and check source identity before printing any fingerprint.
         * Hashes describe the current bytes, never historical freshness. */
        unsigned char digest[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS][32];
        why="Cannot read or verify the source for the historical file ranges.";
        for(unsigned i=0;i<evidence.file_links;++i)
            if(evidence.links[i].allocation_corroborated &&
               !fingerprint_range(&current,&l,&evidence.links[i],digest[i]))goto done;
        if(!stable(&current))goto done;
        printf("SFS/%u: %u detached TRST fragments at relative block %lu; %u framed operations.\n",
            (unsigned)(l.dos_type&255u),evidence.fragments,(unsigned long)evidence.first_fragment,
            evidence.operations);
        static const char *const findings[]={
            "unsupported encoding","metadata check failed","metadata header and checksum match",
            "identical to surviving metadata"
        };
        for(unsigned i=0;i<evidence.operations;++i)
            printf("  Block %lu: %u encoded bytes (%s), %u longwords retained; %s.\n",
                (unsigned long)evidence.targets[i].block,(unsigned)evidence.targets[i].encoded_bytes,
                evidence.targets[i].from_zero?"from zero":"delta",
                (unsigned)evidence.targets[i].retained_words,findings[evidence.targets[i].decoded32]);
        unsigned extents=0;
        for(unsigned i=0;i<evidence.file_links;++i)if(evidence.links[i].blocks)++extents;
        printf("Corroborated historical first extents: %u.\n",extents);
        for(unsigned i=0;i<evidence.file_links;++i) {
            const DollyUnformatSfsFileLink *x=&evidence.links[i];
            if(!x->blocks) {
                printf("  Object %lu in container %lu: corroborated empty file; no payload.\n",
                       (unsigned long)x->object,(unsigned long)x->container);
                continue;
            }
            printf("  Object %lu in container %lu: first extent %lu + %lu blocks;"
                   " %u owner bytes absent from delta; %s.\n",
                (unsigned long)x->object,(unsigned long)x->container,(unsigned long)x->first_block,
                (unsigned long)x->blocks,(unsigned)x->owner_bytes_missing,
                x->terminal_explicit?"explicit terminal link":"successor not corroborated");
            if(x->allocation_corroborated) {
                printf("    Journal bitmap agrees. Current payload SHA-256: ");
                for(unsigned j=0;j<32u;++j)printf("%02x",(unsigned)digest[i][j]);
                puts(".");
            } else puts("    Historical allocation not corroborated; payload not read.");
        }
        puts("Historical evidence only. No journal replay or image written.");
        rc=0;goto done;
    }
    if(!open_image(argv[2],&current) || !open_image(argv[3],&reference) ||
       same_inode(&current.identity,&reference.identity))goto done;
    why="Both inputs must audit cleanly as single-partition SFS RDB images.";
    if(!get_layout(&current,&hooks,&l) || !get_layout(&reference,&hooks,&r))goto done;
    why="Reference or current image failed the assisted-Unformat scope check.";
    if(!(plan=malloc(sizeof(*plan))) ||
       dolly_unformat_sfs_plan(current.source,&l,reference.source,&r,&hooks,plan)!=
       DOLLY_UNFORMAT_SFS_READY || !stable(&current) || !stable(&reference))goto done;
    printf("SFS/%u: %u rooted metadata sectors differ; other bytes match the reference.\n",
           (unsigned)(l.dos_type & 255u),plan->count);
    if(!restore) { puts("Read-only probe; no image written."); rc=0; goto done; }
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
    why="The staged copy did not match the reviewed plan.";
    if(dolly_unformat_sfs_stage(current.source,&l,reference.source,&r,&hooks,plan,
                                 fd_append,&fd)!=DOLLY_UNFORMAT_SFS_READY ||
       fsync(fd)!=0 || fstat(fd,&exists)!=0 || exists.st_nlink!=1)goto done;
    if(close(fd)!=0) { fd=-1; goto done; }
    fd=-1;
    why="The reopened staged image failed complete byte verification or an independent audit.";
    if(!open_image(temp,&staged) || !same_inode(&exists,&staged.identity) ||
       dolly_unformat_sfs_verify(staged.source,reference.source,&r,&hooks)!=DOLLY_UNFORMAT_SFS_READY ||
       !stable(&current) || !stable(&reference) || !stable(&staged))goto done;
    why="Could not publish new HDF without replacing an existing path.";
    if(stopped || lstat(temp,&exists)!=0 || !same_inode(&exists,&staged.identity) ||
       exists.st_nlink!=1 || link(temp,argv[4])!=0)goto done;
    puts("Verified new HDF written. Both input images left untouched.");
    rc=0;
done:
    if(fd>=0)close(fd);
    cleanup(&staged);
    if(created && unlink(temp)!=0)fputs("Could not remove scratch path.\n",stderr);
    free(temp);
    free(plan);
    cleanup(&current);
    cleanup(&reference);
    if(rc)fprintf(stderr,"%s No final image published.\n",stopped?"Interrupted.":why);
    return rc;
}
