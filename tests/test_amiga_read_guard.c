#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_mount_snapshot.h"
#include <assert.h>
#include <string.h>

struct DosList { int id; };
struct MsgPort { int id; };
static struct DosList dos[4];
static struct MsgPort ports[4];
static const DollyPhysicalEntry dev={"uaehf.device",2,0};
static DollyMountList census;
static unsigned off[4],on[4],messages,fail_id,sticky_id,fail_resume,hide_checks;
static int unavailable,delayed;
static LONG inhibit_error;
static char last_message[150];

int dolly_amiga_mounted_extents(const DollyPhysicalEntry *device,uint64_t start,
                               uint64_t bytes,int inactive,DollyMountList *out) {
    assert(!strcmp(device->driver,dev.driver) && device->unit==2);
    assert(start==512 && bytes==1024 && !inactive);
    if(unavailable)return 0;
    *out=census;
    return 1;
}

int dolly_amiga_inhibit_mount_ex(const DollyMountedVolume *mount,int suspend,LONG *dos_error) {
    const unsigned i=(unsigned)(mount->entry-dos);
    assert(i<census.count && mount->handler==&ports[i]);
    if(dos_error)*dos_error=0;
    if(suspend) {
        ++off[i];
        if(i==fail_id) {
            if(dos_error)*dos_error=inhibit_error;
            return 0;
        }
        if(i!=sticky_id && !delayed)census.entries[i].volume[0]=0;
    } else {
        ++on[i];
        if(i==fail_resume)return 0;
        strcpy(census.entries[i].volume,"Data:");
    }
    return 1;
}

int dolly_amiga_inhibit_mount(const DollyMountedVolume *mount,int suspend) {
    return dolly_amiga_inhibit_mount_ex(mount,suspend,0);
}

DollyMountHidden dolly_amiga_wait_mount_hidden(const DollyPhysicalEntry *device,
    const DollyMountedVolume *expected,ULONG attempts,DollyMountList *scratch) {
    assert(!strcmp(device->driver,dev.driver) && device->unit==2 && attempts==101);
    ++hide_checks;
    DollyMountHidden state=DOLLY_MOUNT_HIDE_PENDING;
    for(unsigned i=0;i<attempts;++i) {
        *scratch=census;
        state=dolly_amiga_classify_mount_hidden(expected,scratch);
        if(state!=DOLLY_MOUNT_HIDE_PENDING)return state;
        if(delayed && i==3)census.entries[0].volume[0]=0;
    }
    return state;
}

int dolly_amiga_lock_uses_mount(BPTR lock,const DollyMountedVolume *mount) {
    return lock && (unsigned)(mount->entry-dos)+1u==lock;
}

int dolly_amiga_easy_request(struct Window *parent,const char *title,const char *body,
                            const char *first,const char *second,const char *third) {
    (void)parent;(void)second;(void)third;
    assert(title[0] && body[0] && !strcmp(first,"OK"));
    assert(strlen(body)<sizeof(last_message));
    strcpy(last_message,body);
    ++messages;
    return 1;
}

int dolly_amiga_suppress_same_unit_warning(void) { return 0; }
DollyWarning *dolly_warning_add(DollyWarnings *w,const char *t,const char *d,const char *b) {
    (void)w;(void)t;(void)d;(void)b;
    assert(0);
    return 0;
}
int dolly_physical_from_lock(BPTR lock,DollyPhysicalEntry *device,uint64_t *s,uint64_t *n) {
    (void)lock;(void)device;(void)s;(void)n;
    assert(0);
    return 0;
}

static void reset(unsigned n) {
    memset(&census,0,sizeof(census));
    memset(off,0,sizeof(off));
    memset(on,0,sizeof(on));
    fail_id=sticky_id=fail_resume=4;
    unavailable=messages=delayed=hide_checks=0;
    inhibit_error=0;
    last_message[0]=0;
    census.count=n;
    for(unsigned i=0;i<4;++i) {
        DollyMountedVolume *m=&census.entries[i];
        m->entry=&dos[i];
        m->handler=&ports[i];
        strcpy(m->device,"DF0:");
        m->device[2]=(char)('0'+i);
        strcpy(m->volume,"Data:");
        m->start=512;
        m->length=1024;
        m->dos_type=0x444f5301;
        m->block_bytes=512;
    }
}

static int acquire(DollyReadGuard **g,BPTR lock) {
    return dolly_amiga_guard_read(g,0,&dev,512,1024,lock);
}

int main(void) {
    DollyReadGuard *g=0;
    reset(2);
    DollyMountedVolume expected=census.entries[0];
    assert(dolly_amiga_classify_mount_hidden(&expected,&census)==DOLLY_MOUNT_HIDE_PENDING);
    /* A different mounted partition can have exactly the same label. */
    census.entries[0].volume[0]=0;
    assert(dolly_amiga_classify_mount_hidden(&expected,&census)==DOLLY_MOUNT_HIDDEN);
    census.entries[1].handler=census.entries[0].handler;
    assert(dolly_amiga_classify_mount_hidden(&expected,&census)==DOLLY_MOUNT_HIDE_CHANGED);
    reset(1);
    census.entries[0].start+=512;
    assert(dolly_amiga_classify_mount_hidden(&expected,&census)==DOLLY_MOUNT_HIDE_CHANGED);
    reset(1);
    delayed=1;
    assert(acquire(&g,0));
    assert(g && off[0]==1 && dolly_amiga_read_guard_check(g));
    dolly_amiga_read_guard_close(&g);
    assert(on[0]==1);

    reset(2);
    census.entries[1].volume[0]=0; /* Already offline; not ours to release. */
    assert(acquire(&g,0) && g && off[0]==1 && !off[1]);
    assert(dolly_amiga_read_guard_check(g));
    assert(!dolly_amiga_read_guard_allows_lock(g,1));
    assert(dolly_amiga_read_guard_has_mount(g,&census.entries[0]));
    assert(!dolly_amiga_read_guard_has_mount(g,&census.entries[2]));
    census.entries[1].block_bytes=1024; /* Reconfigured handler. */
    assert(!dolly_amiga_read_guard_check(g));
    dolly_amiga_read_guard_close(&g);
    dolly_amiga_read_guard_close(&g);
    assert(!g && on[0]==1 && !on[1] && !messages);

    reset(2);
    assert(!acquire(&g,2) && !g && !off[0] && !off[1] && messages==1);
    reset(2);
    fail_id=1;
    inhibit_error=ERROR_OBJECT_IN_USE;
    assert(!acquire(&g,0) && !g && off[0]==1 && off[1]==1 && on[0]==1 && !on[1]);
    assert(messages==1 && hide_checks==1 && strstr(last_message,"DF1: is in use."));
    reset(1);
    fail_id=0;
    inhibit_error=209;
    assert(!acquire(&g,0) && !g && off[0]==1 && !on[0]);
    assert(messages==1 && !hide_checks && strstr(last_message,"DOS error 209"));
    reset(1);
    fail_id=0; /* A refusal before sending the DOS packet has no DOS error. */
    assert(!acquire(&g,0) && !g && off[0]==1 && !on[0]);
    assert(messages==1 && !hide_checks && !strstr(last_message,"DOS error"));
    reset(1);
    sticky_id=0;
    assert(!acquire(&g,0) && !g && off[0]==1 && on[0]==1);

    reset(1);
    assert(acquire(&g,0));
    census.count=2; /* Newly mounted nearby handler. */
    assert(!dolly_amiga_read_guard_check(g));
    census.count=1;
    strcpy(census.entries[0].volume,"Returned:");
    assert(!dolly_amiga_read_guard_check(g));
    dolly_amiga_read_guard_close(&g);

    reset(0);
    assert(acquire(&g,0)); /* Unmounted raw media still reads. */
    unavailable=1;
    assert(!dolly_amiga_read_guard_check(g));
    dolly_amiga_read_guard_close(&g);
    assert(!acquire(&g,0) && !g && messages==1);

    reset(1);
    assert(acquire(&g,0));
    fail_resume=0;
    dolly_amiga_read_guard_close(&g);
    assert(!g && on[0]==1 && messages==1);
    return 0;
}
