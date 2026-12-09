#define _POSIX_C_SOURCE 200809L
#include "dolly_maintenance_fence_store.h"
#include "maintenance_fence_fixture_mac.h"

#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

/* QA only. These three files can be rolled back together and the fixture
 * key is public. This is deliberately not a production authority. */
typedef struct {
    int dir;
    unsigned persisted, halt_after;
} QaFiles;
static const char *names[] = {"mirror0", "mirror1", "anchor"};
enum {ANCHOR_BYTES = 40, INTERRUPTED = 45};

static int exact_read(QaFiles *f, unsigned slot, unsigned char *buf, size_t size)
{
    int fd = openat(f->dir, names[slot], O_RDONLY | O_NOFOLLOW);
    if(fd < 0) return 0;
    unsigned char extra;
    size_t off = 0;
    while(off < size) {
        ssize_t got = read(fd, buf + off, size - off);
        if(got <= 0) break;
        off += (size_t)got;
    }
    const int ok = off == size && read(fd, &extra, 1) == 0;
    return close(fd) == 0 && ok;
}

static int atomic_replace(QaFiles *f, unsigned slot, const unsigned char *buf, size_t size)
{
    int fd = openat(f->dir, "next", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if(fd < 0) return 0;
    int ok = 1;
    while(size) {
        ssize_t sent = write(fd, buf, size);
        if(sent <= 0) { ok = 0; break; }
        buf += sent;
        size -= (size_t)sent;
    }
    if(ok && fsync(fd) != 0) ok = 0;
    if(close(fd) != 0) ok = 0;
    if(ok && renameat(f->dir, "next", f->dir, names[slot]) == 0) {
        if(fsync(f->dir) != 0) return 0;
        if(++f->persisted == f->halt_after) _exit(INTERRUPTED);
        return 1;
    }
    unlinkat(f->dir, "next", 0);
    return 0;
}

static int read_frame(void *ctx, unsigned slot, unsigned char *buf)
{
    return slot < 2 && exact_read(ctx, slot, buf, DOLLY_FENCE_FRAME_BYTES);
}
static int write_frame(void *ctx, unsigned slot, const unsigned char *buf)
{
    return slot < 2 && atomic_replace(ctx, slot, buf, DOLLY_FENCE_FRAME_BYTES);
}
static int read_anchor(void *ctx, DollyFenceAnchor *a)
{
    unsigned char b[ANCHOR_BYTES];
    if(!exact_read(ctx, 2, b, sizeof(b))) return 0;
    a->generation = 0;
    for(unsigned i=0; i<8; ++i) a->generation = (a->generation << 8) | b[i];
    memcpy(a->tag, b+8, sizeof(a->tag));
    return a->generation != 0;
}
static int write_anchor(QaFiles *f, const DollyFenceAnchor *a)
{
    unsigned char b[ANCHOR_BYTES];
    for(unsigned i=0; i<8; ++i) b[i] = (unsigned char)(a->generation >> (56-i*8));
    memcpy(b+8, a->tag, sizeof(a->tag));
    return atomic_replace(f, 2, b, sizeof(b));
}
static int advance_anchor(void *ctx, const DollyFenceAnchor *old, const DollyFenceAnchor *next)
{
    DollyFenceAnchor current;
    /* Single process writes in these tests. This is not an interprocess CAS. */
    return read_anchor(ctx, &current) && current.generation == old->generation &&
        !memcmp(current.tag, old->tag, sizeof(current.tag)) &&
        old->generation < next->generation && write_anchor(ctx, next);
}

static DollyFenceStore store(QaFiles *f)
{
    return (DollyFenceStore){.context=f,.read_frame=read_frame,.persist_frame=write_frame,
        .read_anchor=read_anchor,.advance_anchor=advance_anchor,.authenticate=fixture_authenticate,
        .domain={7},.medium={.id={9},.bytes=131072,.sector=512}};
}

static void cold_expect(const char *dir, DollyFenceState expected)
{
    const pid_t child = fork();
    assert(child >= 0);
    if(!child) {
        char state[16];
        assert(snprintf(state,sizeof(state),"%d",(int)expected)>0);
        execl("/proc/self/exe","fence-restart","read",dir,state,(char *)0);
        _exit(127);
    }
    int status;
    assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
}

int main(int argc, char **argv)
{
    if(argc==4 && !strcmp(argv[1],"read")) {
        const DollyFenceState expected=(DollyFenceState)atoi(argv[3]);
        QaFiles f={.dir=open(argv[2],O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
        assert(f.dir >= 0);
        DollyFenceStore s=store(&f);
        DollyMaintenanceFence seen;
        assert(dolly_fence_store_load(&s,&seen)==expected);
        if(expected==DOLLY_FENCE_ACTIVE) assert(seen.first==8192 && seen.length==65536);
        assert(close(f.dir)==0);
        return 0;
    }
    assert(argc==1);
    char dir[]="/tmp/dolly-fence-qa-XXXXXX";
    assert(mkdtemp(dir));
    QaFiles f={.dir=open(dir,O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    assert(f.dir >= 0);
    DollyFenceStore s=store(&f);
    DollyMaintenanceFence extent=s.medium;
    extent.first=8192;extent.length=65536;
    unsigned char frame[2][DOLLY_FENCE_FRAME_BYTES];
    DollyFenceAnchor anchor[2];
    assert(dolly_fence_store_encode(&s,DOLLY_FENCE_EMPTY,&s.medium,1,frame[0],&anchor[0]));
    assert(dolly_fence_store_encode(&s,DOLLY_FENCE_ACTIVE,&extent,2,frame[1],&anchor[1]));
    cold_expect(dir,DOLLY_FENCE_UNCERTAIN);
    for(unsigned start=0; start<2; ++start) {
        for(unsigned stop=0; stop<=3; ++stop) {
            assert(write_frame(&f,0,frame[start]) && write_frame(&f,1,frame[start]));
            assert(write_anchor(&f,&anchor[start]));
            const pid_t child=fork();
            assert(child >= 0);
            if(!child) {
                assert(close(f.dir)==0);
                QaFiles child_files={.dir=open(dir,O_RDONLY | O_DIRECTORY | O_CLOEXEC),.halt_after=stop};
                assert(child_files.dir>=0);
                DollyFenceStore transaction=store(&child_files);
                assert(dolly_fence_store_persist(&transaction,
                    start?DOLLY_FENCE_CLEAR:DOLLY_FENCE_SET,&extent));
                assert(close(child_files.dir)==0);
                _exit(0);
            }
            int status;
            assert(waitpid(child,&status,0)==child && WIFEXITED(status));
            assert(WEXITSTATUS(status)==(stop?INTERRUPTED:0));
            cold_expect(dir,stop==1 || stop==2?DOLLY_FENCE_UNCERTAIN:
                start?DOLLY_FENCE_EMPTY:DOLLY_FENCE_ACTIVE);
        }
    }
    /* Restore only both old mirrors: rejected. Roll back the anchor with
     * those mirrors as well: old EMPTY is indistinguishable from genuine
     * EMPTY. This is the negative control for a same-host snapshot. */
    assert(write_anchor(&f,&anchor[1]));
    assert(write_frame(&f,0,frame[0]) && write_frame(&f,1,frame[0]));
    cold_expect(dir,DOLLY_FENCE_UNCERTAIN);
    assert(write_anchor(&f,&anchor[0]));
    cold_expect(dir,DOLLY_FENCE_EMPTY);
    assert(unlinkat(f.dir,names[1],0)==0);
    cold_expect(dir,DOLLY_FENCE_UNCERTAIN);
    assert(unlinkat(f.dir,names[0],0)==0 && unlinkat(f.dir,names[2],0)==0);
    assert(close(f.dir)==0 && rmdir(dir)==0);
    return 0;
}
