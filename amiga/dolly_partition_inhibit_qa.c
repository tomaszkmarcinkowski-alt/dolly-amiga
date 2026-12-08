/* Private non-writing probe for one two-partition QA hardfile. */
#include "dolly_amiga_physical_catalog.h"
#include <dos/dosextens.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static int visible(const char *file) {
    BPTR h=Open((CONST_STRPTR)file,MODE_OLDFILE);
    if(!h)return 0;
    Close(h);return 1;
}
static int read_raw(const DollyPhysicalEntry *d,ULONG offset) {
    struct MsgPort *mp=CreateMsgPort();
    struct IOStdReq *r=mp?(void *)CreateIORequest(mp,sizeof(*r)):NULL;
    unsigned char *b=AllocMem(512,MEMF_CHIP);
    int ok=0;
    if(r && b && OpenDevice(d->driver,d->unit,(struct IORequest *)r,0)==0) {
        r->io_Command=CMD_READ;r->io_Offset=offset;r->io_Length=512;r->io_Data=b;
        ok=DoIO((struct IORequest *)r)==0 && r->io_Actual==512 && !memcmp(b,"DOS\1",4);
        CloseDevice((struct IORequest *)r);
    }
    if(b)FreeMem(b,512);
    if(r)DeleteIORequest((struct IORequest *)r);
    if(mp)DeleteMsgPort(mp);
    return ok;
}
int main(int argc,char **argv) {
    const char target[]="QAOFF:DIR/AN", sibling[]="QANEXT:DIR/AN";
    const int busy=argc==2 && !strcmp(argv[1],"BUSY");
    if(argc!=1 && !busy)return 20;
    DollyPhysicalEntry d={0},neighbor={0};
    DollyMountList before,after;
    uint64_t start,len,ns,nl;
    ULONG block,nb;
    DollyMountedVolume selected={0};
    struct Process *p=(struct Process *)FindTask(NULL);
    APTR old=p->pr_WindowPtr;
    BPTR held=0;
    int code=20,suspended=0;
    p->pr_WindowPtr=(APTR)-1;
    if(!dolly_logical_extent("QAOFF:",&d,&start,&len,&block,NULL) ||
       !dolly_logical_extent("QANEXT:",&neighbor,&ns,&nl,&nb,NULL) ||
       strcasecmp(d.driver,neighbor.driver) || d.unit!=neighbor.unit ||
       start!=16u*512 || ns!=144u*512 || len!=128u*512 || nl!=len ||
       block!=512 || nb!=512 || !visible(target) || !visible(sibling) ||
       !dolly_amiga_mounted_extents(&d,start,len,0,&before) || before.count!=1)
        goto done;
    selected=before.entries[0];
    if(strcasecmp(selected.device,"QAOFF:") || !selected.volume[0] ||
       selected.start!=start || selected.length!=len)goto done;
    if(busy && !(held=Open((CONST_STRPTR)target,MODE_OLDFILE)))goto done;
    const int inhibit=dolly_amiga_inhibit_mount(&selected,1);
    printf("Inhibit=%d busy=%d\n",inhibit,busy);
    if(!inhibit)goto done;
    suspended=1;
    const int a=visible(target),b=visible(sibling),raw=read_raw(&d,(ULONG)start);
    const int map=dolly_amiga_mounted_extents(&d,start,len,0,&after) && after.count==1 &&
                  after.entries[0].entry==selected.entry &&
                  after.entries[0].handler==selected.handler && !after.entries[0].volume[0];
    printf("held target fresh-open=%d sibling fresh-open=%d raw-read=%d registration=%d\n",a,b,raw,map);
    if(held) {
        unsigned char byte=0;
        const LONG n=Read(held,&byte,1);
        printf("pre-existing handle read=%ld\n",n);
    }
    if(!a && b && raw && map)code=0;
done:
    if(suspended) {
        const int resumed=dolly_amiga_inhibit_mount(&selected,0);
        const int a=visible(target),b=visible(sibling);
        printf("resumed=%d target=%d sibling=%d\n",resumed,a,b);
        if(!resumed || !a || !b)code=20;
    }
    if(held)Close(held);
    p->pr_WindowPtr=old;
    if(code)puts("QUALIFICATION FAILED");
    return code;
}
