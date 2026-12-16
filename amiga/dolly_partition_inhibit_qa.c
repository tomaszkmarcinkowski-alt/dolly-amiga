/* Private non-writing probe for supported disposable QA hardfiles. */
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
static int read_raw(const DollyPhysicalEntry *d,ULONG offset,const char *magic) {
    struct MsgPort *mp=CreateMsgPort();
    struct IOStdReq *r=mp?(void *)CreateIORequest(mp,sizeof(*r)):NULL;
    unsigned char *b=AllocMem(512,MEMF_CHIP);
    int ok=0;
    if(r && b && OpenDevice(d->driver,d->unit,(struct IORequest *)r,0)==0) {
        r->io_Command=CMD_READ;r->io_Offset=offset;r->io_Length=512;r->io_Data=b;
        ok=DoIO((struct IORequest *)r)==0 && r->io_Actual==512 && !memcmp(b,magic,4);
        CloseDevice((struct IORequest *)r);
    }
    if(b)FreeMem(b,512);
    if(r)DeleteIORequest((struct IORequest *)r);
    if(mp)DeleteMsgPort(mp);
    return ok;
}
int main(int argc,char **argv) {
    const char *target="QAOFF:DIR/AN", *sibling="QANEXT:DIR/AN";
    const char *name="QAOFF:", *magic="DOS\1";
    ULONG part_type=0x444f5301u;
    uint64_t expected_start=16u*512,expected_length=128u*512;
    int busy=argc==2 && !strcmp(argv[1],"BUSY");
    if(argc==3) {
        expected_start=512u*512;
        busy=1;
        sibling="SYS:S/Startup-Sequence";
        if(!strcmp(argv[1],"SFS0") || !strcmp(argv[1],"SFS2")) {
            int v=argv[1][3]=='2';
            name="SFSTEST:";
            magic=v?"SFS\2":"SFS\0";
            part_type=v?0x53465302u:0x53465300u;
            expected_length=15872u*512;
        } else if(!strcmp(argv[1],"PFS3")) {
            name="PFQA0:";
            magic="PFS\1";
            part_type=0x50465303u;
            expected_length=16384u*512;
        } else return 20;
        target=argv[2];
        if(strncasecmp(target,name,strlen(name)) || !target[strlen(name)])return 20;
    } else if(argc!=1 && !busy)return 20;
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
    if(!dolly_logical_extent(name,&d,&start,&len,&block,NULL) ||
       start!=expected_start || len!=expected_length || block!=512 ||
       !visible(target) || !visible(sibling) ||
       !dolly_amiga_mounted_extents(&d,start,len,1,&before) || before.count!=1)
        goto done;
    if(argc!=3 && (!dolly_logical_extent("QANEXT:",&neighbor,&ns,&nl,&nb,NULL) ||
       strcasecmp(d.driver,neighbor.driver) || d.unit!=neighbor.unit ||
       ns!=144u*512 || nl!=len || nb!=512))goto done;
    selected=before.entries[0];
    if(strcasecmp(selected.device,name) || !selected.volume[0] ||
       selected.dos_type!=part_type ||
       selected.start!=start || selected.length!=len)goto done;
    if(busy && !(held=Open((CONST_STRPTR)target,MODE_OLDFILE)))goto done;
    const int inhibit=dolly_amiga_inhibit_mount(&selected,1);
    LONG held_read=0;
    printf("Inhibit=%d busy=%d\n",inhibit,busy);
    if(!inhibit)goto done;
    suspended=1;
    const int a=visible(target),b=visible(sibling),raw=read_raw(&d,(ULONG)start,magic);
    const int map=dolly_amiga_mounted_extents(&d,start,len,1,&after) && after.count==1 &&
                  after.entries[0].entry==selected.entry &&
                  after.entries[0].handler==selected.handler && !after.entries[0].volume[0];
    printf("held target fresh-open=%d sibling fresh-open=%d raw-read=%d registration=%d\n",a,b,raw,map);
    if(held) {
        unsigned char byte=0;
        held_read=Read(held,&byte,1);
        printf("pre-existing handle read=%ld\n",held_read);
        if(argc==3) {Close(held);held=0;}
    }
    const int hidden=dolly_amiga_wait_mount_publication(&d,&selected,1,&after);
    DollyMountedVolume wrong=selected;
    wrong.start+=512;
    const int changed=dolly_amiga_wait_mount_publication(&d,&wrong,1,&after);
    printf("held publication=%d wrong extent=%d\n",hidden,changed);
    if(!a && b && raw && map && (!busy || held_read==-1) &&
       hidden==DOLLY_MOUNT_PENDING && changed==DOLLY_MOUNT_CHANGED)code=0;
done:
    if(suspended) {
        const int resumed=dolly_amiga_inhibit_mount(&selected,0);
        const int published=resumed?dolly_amiga_wait_mount_publication(&d,&selected,21,&after):
                                    DOLLY_MOUNT_PENDING;
        const int a=published==DOLLY_MOUNT_PUBLISHED && visible(target),b=visible(sibling);
        printf("resumed=%d target=%d sibling=%d publication=%d\n",resumed,a,b,published);
        if(!resumed || !a || !b)code=20;
    }
    if(held)Close(held);
    p->pr_WindowPtr=old;
    if(code)puts("QUALIFICATION FAILED");
    return code;
}
