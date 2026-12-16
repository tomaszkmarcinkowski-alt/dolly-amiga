#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_hfs_mount_guard.h"
#include "dolly_amiga_hfs_mdb_commit.h"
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

typedef struct HfsMock {
    unsigned char disk[4096];
    uint64_t offsets[4];
    unsigned writes,fault,disappear_at;
    int audit_bad,rollback_bad;
    DollyBlockWriteStatus failure;
    DollyMountList before;
} HfsMock;

static int hfs_safe(void *context,int restoring) {
    HfsMock *mock=context;
    if(restoring && mock->rollback_bad)return 0;
    if(mock->disappear_at && mock->writes>=mock->disappear_at)return 0;
    return dolly_hfs_mount_still_offline(&mock->before,&census);
}

static DollyBlockWriteStatus hfs_write(void *context,uint64_t offset,const unsigned char *data) {
    HfsMock *mock=context;
    const unsigned i=mock->writes++;
    assert(i<4 && (offset==1024 || offset==2048));
    mock->offsets[i]=offset;
    if(mock->fault==i+1) {
        if(mock->failure!=DOLLY_WRITE_REJECTED)
            memcpy(mock->disk+offset,data,HFS_MDB_SECTOR/2); /* failed I/O can write */
        return mock->failure;
    }
    memcpy(mock->disk+offset,data,HFS_MDB_SECTOR);
    return DOLLY_WRITE_VERIFIED;
}

static int hfs_audit(void *context) {
    HfsMock *mock=context;
    return !mock->audit_bad && mock->disk[1024]==1 && mock->disk[2048]==2;
}

static void test_hfs_partition_repair(void) {
    HfsMock m;
    HfsFileMdbEdit edits[2]={{.offset=1024},{.offset=2048}};
    const DollyHfsMdbIo io={&m,hfs_safe,hfs_write,hfs_audit};
    const unsigned char original[sizeof(m.disk)]={0};
    unsigned char repaired[sizeof(m.disk)]={0};
    edits[0].after[0]=repaired[1024]=1;
    edits[1].after[0]=repaired[2048]=2;

    DollyMountList scratch;
    int locked;
    reset(0);memset(&m,0,sizeof(m));
    assert(dolly_hfs_acquire_mount(&dev,512,1024,&m.before,&scratch,&locked)==DOLLY_HFS_MOUNT_READY);
    assert(!locked && !off[0] && !on[0] && !hide_checks);
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_VERIFIED);
    assert(m.writes==2 && m.offsets[0]==2048 && m.offsets[1]==1024 &&
           !memcmp(m.disk,repaired,sizeof(m.disk)));

    reset(1);memset(&m,0,sizeof(m));
    census.entries[0].volume[0]=0; /* Registered driver, no DOS volume. */
    m.before=census;
    assert(dolly_hfs_acquire_mount(&dev,512,1024,&m.before,&scratch,&locked)==DOLLY_HFS_MOUNT_READY);
    assert(!locked && !off[0] && !on[0] && !hide_checks && hfs_safe(&m,0));
    strcpy(census.entries[0].volume,"Data:");
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_BLOCKED && !m.writes);

    reset(1);memset(&m,0,sizeof(m));m.before=census;fail_id=0;
    assert(dolly_hfs_acquire_mount(&dev,512,1024,&m.before,&scratch,&locked)==DOLLY_HFS_MOUNT_INHIBIT_REFUSED);
    assert(!locked && off[0]==1 && !on[0] && !hide_checks);
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_BLOCKED && !m.writes);
    assert(!memcmp(m.disk,original,sizeof(m.disk)));

    reset(1);m.before=census;sticky_id=0;
    assert(dolly_hfs_acquire_mount(&dev,512,1024,&m.before,&scratch,&locked)==DOLLY_HFS_MOUNT_STILL_VISIBLE);
    assert(locked && off[0]==1 && hide_checks==1 && !hfs_safe(&m,0));
    assert(dolly_amiga_inhibit_mount(&m.before.entries[0],0) && on[0]==1);

    reset(1);m.before=census;delayed=1;
    assert(dolly_hfs_acquire_mount(&dev,512,1024,&m.before,&scratch,&locked)==DOLLY_HFS_MOUNT_READY);
    assert(locked && off[0]==1 && hide_checks==1 && hfs_safe(&m,0));
    census.entries[0].dos_type=0;
    assert(!hfs_safe(&m,0));

    reset(0);
    const DollyBlockWriteStatus faults[]={DOLLY_WRITE_FAILED,DOLLY_WRITE_FLUSH_FAILED,
                                         DOLLY_WRITE_VERIFY_FAILED,DOLLY_WRITE_MISMATCH};
    for(unsigned i=0;i<sizeof(faults)/sizeof(faults[0]);++i) {
        for(unsigned j=1;j<=2;++j) {
            memset(&m,0,sizeof(m));m.fault=j;m.failure=faults[i];
            assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_ROLLED_BACK);
            assert(m.writes==j*2 && !memcmp(m.disk,original,sizeof(m.disk)));
        }
    }
    memset(&m,0,sizeof(m));m.audit_bad=1;
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_ROLLED_BACK);
    assert(m.writes==4 && !memcmp(m.disk,original,sizeof(m.disk)));

    memset(&m,0,sizeof(m));m.fault=1;m.failure=DOLLY_WRITE_REJECTED;
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_WRITE_REJECTED);
    assert(m.writes==1 && !memcmp(m.disk,original,sizeof(m.disk)));

    memset(&m,0,sizeof(m));m.fault=2;m.failure=DOLLY_WRITE_REJECTED;
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_ROLLED_BACK);
    assert(m.writes==3 && !memcmp(m.disk,original,sizeof(m.disk)));

    memset(&m,0,sizeof(m));m.audit_bad=1;m.fault=3;m.failure=DOLLY_WRITE_MISMATCH;
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_RECOVERY_REQUIRED);
    assert(m.writes==4);

    memset(&m,0,sizeof(m));m.audit_bad=1;m.rollback_bad=1;
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_RECOVERY_REQUIRED);
    assert(m.writes==2 && !memcmp(m.disk,repaired,sizeof(m.disk)));

    memset(&m,0,sizeof(m));m.disappear_at=1;
    assert(dolly_hfs_commit_mdb(&io,edits,3)==DOLLY_HFS_MDB_RECOVERY_REQUIRED);
    assert(m.writes==1 && m.disk[2048]==2 && !m.disk[1024]);
}

int main(void) {
    test_hfs_partition_repair();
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
