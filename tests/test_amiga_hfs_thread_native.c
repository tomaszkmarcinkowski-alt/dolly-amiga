/* Run only on disposable WinUAE FastFileSystem volumes. Does not open any
 * physical Amiga device. Stage test aliases exactly as the QA docs indicate. */
#include "dolly_amiga_hfs_thread.h"
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TEST_FRESH, TEST_FINISH, TEST_UNDO, TEST_WRONG, TEST_CHANGED, TEST_BUSY, TEST_SAME, TEST_RACE };
typedef struct Case {
    const char *target,*journal;
    unsigned mode;
} Case;
static int alter_journal(const char *name) {
    char path[100];
    snprintf(path,sizeof(path),"VOLJOURNAL:%s",name);
    BPTR f=Open((STRPTR)path,MODE_OLDFILE);
    unsigned char b=0;
    int ok=f && Seek(f,99,OFFSET_BEGINNING)!=-1 && Read(f,&b,1)==1 &&
        Seek(f,99,OFFSET_BEGINNING)!=-1;
    b^=1;
    if(ok)ok=Write(f,&b,1)==1 && Flush(f);
    if(f && !Close(f))ok=0;
    return ok;
}
#ifdef DOLLY_HFTX_REOPEN_QA
static int race_armed,race_swapped;
void dolly_hftx_qa_reopen_gap(void) {
    if(!race_armed)return;
    race_armed=0;
    race_swapped=Rename((STRPTR)"VOLWORK:Race.hfv",(STRPTR)"VOLWORK:RaceOriginal.hfv") &&
                 Rename((STRPTR)"VOLWORK:RaceSpare.hfv",(STRPTR)"VOLWORK:Race.hfv");
}
#endif
static int test(const Case *c,BPTR drawer,BPTR local) {
    char target[100];
    snprintf(target,sizeof(target),"VOLWORK:%s.hfv",c->target);
    BPTR lock=Lock((STRPTR)target,ACCESS_READ),other=0;
    DollyHfsThreadJournal *j=malloc(sizeof(*j));
    DollyAmigaHfsThreadResult out={0};
    const int restore=c->mode!=TEST_FRESH && c->mode!=TEST_BUSY && c->mode!=TEST_SAME && c->mode!=TEST_RACE;
    int ok=0,prepared=0,applied=0;
    if(!lock || !j)goto done;
    prepared=dolly_amiga_hfs_thread_preview(lock,drawer,c->journal,j,restore,&out);
    if(c->mode==TEST_WRONG){ok=!prepared && !out.write_attempted;goto done;}
    if(!prepared)goto done;
    if(c->mode==TEST_BUSY && !(other=Lock((STRPTR)target,ACCESS_READ)))goto done;
    if(c->mode==TEST_CHANGED && !alter_journal(c->journal))goto done;
#ifdef DOLLY_HFTX_REOPEN_QA
    race_armed=c->mode==TEST_RACE;
#endif
    applied=dolly_amiga_hfs_thread_apply(&lock,c->mode==TEST_SAME?local:drawer,c->journal,
                                       j,restore,c->mode==TEST_UNDO,&out);
#ifdef DOLLY_HFTX_REOPEN_QA
    if(c->mode==TEST_RACE) {
        ok=race_swapped && !applied && !lock && !out.write_attempted && !out.journal_published;
        race_armed=0;
        goto done;
    }
#endif
    if(c->mode>=TEST_CHANGED)
        ok=!applied && lock && !out.write_attempted && !out.journal_published;
    else
        ok=applied && lock && out.write_attempted && out.replay==DOLLY_HFS_THREAD_DONE &&
           out.journal_published==(c->mode==TEST_FRESH);
done:
    printf("%s %s prepared=%d applied=%d write=%d published=%d shared=%d %s\n",
        ok?"PASS":"FAIL",c->target,prepared,applied,out.write_attempted,out.journal_published,
        lock!=0,out.error);
    fflush(stdout);
    if(other)UnLock(other);
    if(lock)UnLock(lock);
    free(j);
    return ok;
}
int main(void) {
    static const Case cases[]={
        {"FileFresh","FileFresh.iff",TEST_FRESH},{"DirFresh","DirFresh.iff",TEST_FRESH},
        {"FileFinish","FileFinish.iff",TEST_FINISH},{"DirFinish","DirFinish.iff",TEST_FINISH},
        {"FileUndo","FileUndo.iff",TEST_UNDO},{"DirUndo","DirUndo.iff",TEST_UNDO},
        {"Wrong","Wrong.iff",TEST_WRONG},{"Changed","Changed.iff",TEST_CHANGED},
        {"Busy","Busy.iff",TEST_BUSY},{"Same","Same.iff",TEST_SAME}
#ifdef DOLLY_HFTX_REOPEN_QA
        ,{"Race","Race.iff",TEST_RACE}
#endif
    };
    BPTR drawer=Lock((STRPTR)"VOLJOURNAL:",ACCESS_READ);
    BPTR local=Lock((STRPTR)"VOLWORK:",ACCESS_READ);
    unsigned passed=0;
    if(drawer && local)
        for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);++i)passed+=(unsigned)test(&cases[i],drawer,local);
    if(drawer)UnLock(drawer);
    if(local)UnLock(local);
    printf("HFTX native FileDisk %u/%u passed\n",passed,(unsigned)(sizeof(cases)/sizeof(*cases)));
    return passed==sizeof(cases)/sizeof(*cases)?0:20;
}
