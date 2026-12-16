/* Private WinUAE test. Uses only named disposable DOS files, not raw writes. */
#include "dolly_amiga_physical_catalog.h"
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const char file[]="QAOFF:Dolly-Inhibit-Writer-QA";
static const char baseline[]="Before inhibit";
static volatile LONG stage,first_ok,first_write,flush_result,flush_error,held_write,held_error,closed;
static struct Task *writer_task;

static LONG writer(void)
{
    struct Process *p=(struct Process *)FindTask(NULL);
    p->pr_WindowPtr=(APTR)-1; /* Observe the return, not the DOS prompt. */
    writer_task=&p->pr_Task;
    BPTR h=Open((CONST_STRPTR)file,MODE_NEWFILE);
    first_write=h?Write(h,(APTR)baseline,sizeof(baseline)):-1;
    flush_result=h?Flush(h):0;
    flush_error=IoErr();
    first_ok=h && first_write==sizeof(baseline);
    stage=1;
    Wait(SIGBREAKF_CTRL_E);
    if(h && first_ok) {
        char late[]="After inhibit";
        held_write=Write(h,late,sizeof(late));
        held_error=IoErr();
    }
    stage=2;
    Wait(SIGBREAKF_CTRL_F);
    closed=h && Close(h);
    stage=3;
    return 0;
}

static int wait_stage(LONG n)
{
    for(unsigned i=0;i<100 && stage<n;++i)Delay(5);
    return stage>=n;
}

static int visible(const char *p)
{
    BPTR l=Lock((CONST_STRPTR)p,ACCESS_READ);
    if(l)UnLock(l);
    return l!=0;
}

int main(void)
{
    struct Process *self=(struct Process *)FindTask(NULL);
    self->pr_WindowPtr=(APTR)-1;
    DollyPhysicalEntry dev={0},sib={0};
    DollyMountList a,b;
    DollyMountedVolume selected={0};
    uint64_t start,len,other,otherlen;
    ULONG block,otherblock;
    int inhibit=0,hidden=0,writer_done=0,baseline_exact=0,sibling_ok=0,released=0;
    LONG inhibit_error=0;
    if(!dolly_logical_extent("QAOFF:",&dev,&start,&len,&block,NULL) ||
       !dolly_logical_extent("QANEXT:",&sib,&other,&otherlen,&otherblock,NULL) ||
       dev.unit!=sib.unit || strcasecmp(dev.driver,sib.driver) ||
       start!=16u*512 || other!=144u*512 || len!=128u*512 || otherlen!=len ||
       block!=512 || otherblock!=512 ||
       !dolly_amiga_mounted_extents(&dev,start,len,1,&a) || a.count!=1 ||
       !dolly_amiga_mounted_extents(&sib,other,otherlen,1,&b) || b.count!=1 ||
       a.entries[0].handler==b.entries[0].handler || !a.entries[0].volume[0] ||
       strcmp(a.entries[0].volume,b.entries[0].volume) || visible(file)) {
        puts("Inhibit writer fixture not suitable");
        return 20;
    }
    selected=a.entries[0];
    printf("same label=%s separate handlers=1\n",selected.volume);
    fflush(stdout);
    SetIoErr(0);
    const int initial=dolly_amiga_inhibit_mount(&selected,1);
    const LONG initial_error=IoErr();
    const int initial_hidden=initial &&
        dolly_amiga_wait_mount_hidden(&dev,&selected,101,&a)==DOLLY_MOUNT_HIDDEN;
    const int initial_sibling=visible("QANEXT:DIR/AN");
    const int initial_released=initial && dolly_amiga_inhibit_mount(&selected,0);
    printf("before writer Inhibit=%d IoErr=%ld hidden=%d sibling=%d released=%d\n",
           initial,initial_error,initial_hidden,initial_sibling,initial_released);
    fflush(stdout);
    if(initial && !initial_released)return 20;
    if(initial_released)
        (void)dolly_amiga_wait_mount_publication(&dev,&selected,21,&a);
    if(!CreateNewProcTags(NP_Entry,(ULONG)writer,NP_Name,(ULONG)"Dolly QA open writer",
                          NP_StackSize,8192,TAG_DONE) || !wait_stage(1))return 20;
    printf("baseline write=%ld Flush=%ld IoErr=%ld\n",first_write,flush_result,flush_error);
    if(first_ok) {
        SetIoErr(0);
        inhibit=dolly_amiga_inhibit_mount(&selected,1);
        inhibit_error=IoErr();
        printf("Inhibit returned %d IoErr=%ld\n",inhibit,inhibit_error);
        fflush(stdout);
        if(inhibit) {
            hidden=dolly_amiga_wait_mount_hidden(&dev,&selected,101,&a)==DOLLY_MOUNT_HIDDEN;
            sibling_ok=visible("QANEXT:DIR/AN") &&
                dolly_amiga_mounted_extents(&sib,other,otherlen,1,&b) && b.count==1 &&
                !strcmp(b.entries[0].volume,selected.volume);
            Signal(writer_task,SIGBREAKF_CTRL_E);
            writer_done=wait_stage(2);
            printf("inhibit=%d hidden=%d same-label sibling=%d reply=%d write=%ld IoErr=%ld\n",
                   inhibit,hidden,sibling_ok,writer_done,held_write,held_error);
            fflush(stdout);
            released=dolly_amiga_inhibit_mount(&selected,0);
        }
    }
    /* If the current handler refused Inhibit, release the test worker but
     * do not ask it to write anything to the unprotected volume. */
    if(!inhibit) {
        first_ok=0;
        Signal(writer_task,SIGBREAKF_CTRL_E);
    }
    Signal(writer_task,SIGBREAKF_CTRL_F);
    if(!wait_stage(3))return 20;
    if(!inhibit && inhibit_error==ERROR_OBJECT_IN_USE && closed) {
        /* FFS can keep work queued briefly after the final Close. This is
         * a deliberate second attempt on the scratch fixture, not a bypass. */
        Delay(250);
        SetIoErr(0);
        const int quiet=dolly_amiga_inhibit_mount(&selected,1);
        const LONG quiet_error=IoErr();
        hidden=quiet && dolly_amiga_wait_mount_hidden(&dev,&selected,101,&a)==DOLLY_MOUNT_HIDDEN;
        sibling_ok=visible("QANEXT:DIR/AN") &&
            dolly_amiga_mounted_extents(&sib,other,otherlen,1,&b) && b.count==1 &&
            !strcmp(b.entries[0].volume,selected.volume);
        released=quiet && dolly_amiga_inhibit_mount(&selected,0);
        printf("after writer closed inhibit=%d IoErr=%ld hidden=%d same-label sibling=%d\n",
               quiet,quiet_error,hidden,sibling_ok);
    }
    if(released && closed) {
        BPTR h=Open((CONST_STRPTR)file,MODE_OLDFILE);
        char bytes[sizeof(baseline)+1];
        baseline_exact=h && Read(h,bytes,sizeof(bytes))==sizeof(baseline) &&
                       !memcmp(bytes,baseline,sizeof(baseline));
        if(h)Close(h);
    }
    printf("released=%d closed=%ld baseline exact=%d\n",released,closed,baseline_exact);
    const int writer_excluded=inhibit ? writer_done && held_write==-1 :
                                         inhibit_error==ERROR_OBJECT_IN_USE;
    const int ok=writer_excluded && hidden && sibling_ok && released && closed && baseline_exact;
    puts(ok?"Inhibit open writer: PASS":"Inhibit open writer: FAIL");
    return ok?0:20;
}
