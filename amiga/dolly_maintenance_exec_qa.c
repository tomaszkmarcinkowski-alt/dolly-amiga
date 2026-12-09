/* Private RAM-only Exec device lifecycle and range interlock QA. No ROM
 * resident, disk mapping, autoload, media I/O or production linkage. */
#include "dolly_maintenance_lease.h"
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <devices/trackdisk.h>
#include <exec/devices.h>
#include <exec/errors.h>
#include <exec/execbase.h>
#include <exec/io.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

enum { BS=512, FIRST=16*BS, LEN=8*BS, NEXT=FIRST+LEN, BYTES=32*BS };
enum { MOUNT_BYTES=272*BS, MOUNT_LEN=128*BS, MAX_IO=32*BS };
enum { QA_CLAIM=0x5d00, QA_RELEASE, QA_READ, QA_WRITE, QA_FLUSH };
static const char name[]="dolly-test-maint.device";
static const unsigned char id[32]="Private Dolly Exec RAM QA";
enum { TRACE_MAX=96 };
typedef struct CommandTrace {
    ULONG at,len,actual;
    UWORD wire,cmd,msglen;
    BYTE error;
    UBYTE bound,unit_ok,accepted,flags;
} CommandTrace;
typedef struct QaDevice {
    struct Device dev;
    struct Unit unit;
    DollyMaintenanceLease gate;
    struct Task *maintenance_task;
    struct IOStdReq *maintenance_io;
    struct IORequest *legacy_io[2];
    struct Task *legacy_task[2];
    uint64_t next_cookie;
    int installed;
    unsigned writes;
    unsigned char *contents;
    ULONG capacity;
    unsigned reads,updates,opens,denied_open,commands;
    ULONG last_unit;
    UWORD open_len,last_command,last_len;
    unsigned trace_count;
    CommandTrace trace[TRACE_MAX];
} QaDevice;

static unsigned char scratch[BYTES],fixture[MOUNT_BYTES],reference[MOUNT_BYTES];

extern void dolly_qa_exec_open(void),dolly_qa_exec_close(void),dolly_qa_exec_expunge(void);
extern void dolly_qa_exec_reserved(void),dolly_qa_exec_beginio(void),dolly_qa_exec_abortio(void);
extern QaDevice *dolly_qa_exec_make(const APTR *,ULONG);

static int ram_io(void *ctx,DollyMaintenanceOp op,uint64_t at,uint64_t len,void *buf) {
    QaDevice *d=ctx;
    if(op==DOLLY_MAINTENANCE_FLUSH){++d->updates;return 1;}
    if(op==DOLLY_MAINTENANCE_READ){memcpy(buf,d->contents+(size_t)at,(size_t)len);++d->reads;}
    else {memcpy(d->contents+(size_t)at,buf,(size_t)len);++d->writes;}
    return 1;
}

LONG dolly_qa_exec_open_c(QaDevice *d,struct IORequest *io,ULONG unit) {
    ++d->opens;
    d->last_unit=unit;
    d->open_len=io->io_Message.mn_Length;
    io->io_Error=IOERR_OPENFAIL;
    struct IORequest **legacy=NULL;
    /* In the private MOUNT mode only, FFS 40.1 opens and starts its
     * device request with a zero message length. Bind at most the two
     * fixture task identities and their open objects for Close. The
     * handler issues I/O from a copy of the object returned by OpenDevice.
     * This convention never authorizes a maintenance command. */
    if(d->capacity==MOUNT_BYTES && !d->gate.owner && !io->io_Message.mn_Length &&
       FindTask(NULL)!=d->maintenance_task) {
        for(unsigned i=0;i<2;++i)
            if(!d->legacy_io[i]){legacy=&d->legacy_io[i];break;}
    }
    if(d->installed && !unit && (legacy || io->io_Message.mn_Length>=sizeof(struct IOStdReq)) &&
       d->dev.dd_Library.lib_OpenCnt!=65535u) {
        if(legacy){*legacy=io;d->legacy_task[legacy-d->legacy_io]=FindTask(NULL);}
        ++d->dev.dd_Library.lib_OpenCnt;
        io->io_Unit=&d->unit;
        io->io_Error=0;
    }
    if(io->io_Error)++d->denied_open;
    return io->io_Error;
}

ULONG dolly_qa_exec_close_c(QaDevice *d,struct IORequest *io) {
    if(io->io_Unit==&d->unit && d->dev.dd_Library.lib_OpenCnt) {
        if(io==(struct IORequest *)d->maintenance_io) {
            /* Abandoned without an explicit flush/release: do not fall
             * through to ordinary writes. The whole QA unit is discarded. */
            if(d->gate.owner)dolly_maintenance_revoke(&d->gate);
            d->maintenance_io=NULL;
        }
        for(unsigned i=0;i<2;++i)
            if(d->legacy_io[i]==io){
                d->legacy_io[i]=NULL;
                d->legacy_task[i]=NULL;
            }
        --d->dev.dd_Library.lib_OpenCnt;
        io->io_Unit=NULL;
    }
    return 0;
}

ULONG dolly_qa_exec_expunge_c(QaDevice *d) {
    /* Exec calls this under Forbid. Allocation is owned by the CLI and
     * only freed after RemDevice returns and the node is unlinked. */
    if(d->installed && !d->dev.dd_Library.lib_OpenCnt) {
        Remove(&d->dev.dd_Library.lib_Node);
        d->installed=0;
    }
    return 0;
}

void dolly_qa_exec_beginio_c(QaDevice *d,struct IOStdReq *io) {
    /* Synchronous, strictly bounded CPU-only backend: no DOS, Wait or
     * blocking calls inside Forbid; no use from interrupt context. */
    Forbid();
    io->io_Message.mn_Node.ln_Type=NT_MESSAGE;
    io->io_Error=IOERR_NOCMD;
    ++d->commands;
    d->last_command=io->io_Command;
    d->last_len=io->io_Message.mn_Length;
    const UWORD wire=io->io_Command;
    const int special=wire>=QA_CLAIM && wire<=QA_FLUSH;
    const struct Task *caller=FindTask(NULL);
    const int legacy=!io->io_Message.mn_Length && !special &&
        io->io_Device==&d->dev && caller!=d->maintenance_task &&
        (caller==d->legacy_task[0] || caller==d->legacy_task[1]);
    CommandTrace *t=NULL;
    if(d->capacity==MOUNT_BYTES && d->trace_count<TRACE_MAX) {
        t=&d->trace[d->trace_count++];
        t->wire=t->cmd=wire;t->msglen=d->last_len;
        t->bound=legacy;t->unit_ok=io->io_Unit==&d->unit;t->flags=io->io_Flags;
    }
    if((legacy || io->io_Message.mn_Length>=sizeof(*io)) && io->io_Unit==&d->unit) {
        const ULONG len=io->io_Length,at=io->io_Offset;
        UWORD cmd=wire;
        /* The legacy FFS uses extended trackdisk commands on the bound,
         * non-removable fixture. They carry no different data route. */
        if(legacy) {
            switch(wire) {
            case ETD_READ: case ETD_WRITE: case ETD_UPDATE: case ETD_CLEAR:
            case ETD_MOTOR: case ETD_SEEK:
                cmd=wire&~TDF_EXTCOM;
                break;
            }
        }
        if(t){t->accepted=1;t->cmd=cmd;t->at=at;t->len=len;}
        const int privileged=caller==d->maintenance_task &&
                             (io==d->maintenance_io || (cmd==QA_CLAIM && !d->maintenance_io));
        io->io_Actual=0;
        if(!special || privileged) {
            if(cmd==QA_CLAIM && !d->maintenance_io && d->next_cookie!=UINT64_MAX &&
               dolly_maintenance_acquire_stable_disk(&d->gate,++d->next_cookie,
                    d->gate.epoch,id,d->capacity,at,len)) {
                d->maintenance_io=io;
                io->io_Error=0;
            } else if(cmd==QA_RELEASE && dolly_maintenance_release(&d->gate,d->next_cookie,d->gate.epoch)) {
                /* Keep the I/O binding until Close, so a late maintenance
                 * request still reaches the gate as a maintenance request. */
                io->io_Error=0;
            } else if(cmd==CMD_READ || cmd==CMD_WRITE || cmd==QA_READ || cmd==QA_WRITE) {
                if(!len || len%BS || len>MAX_IO)io->io_Error=IOERR_BADLENGTH;
                else if(at%BS || at>=d->capacity || len>d->capacity-at || !io->io_Data)io->io_Error=IOERR_BADADDRESS;
                else if(dolly_maintenance_dispatch(&d->gate,special?d->next_cookie:1,
                        d->gate.epoch,special,(cmd==CMD_READ || cmd==QA_READ)?
                        DOLLY_MAINTENANCE_READ:DOLLY_MAINTENANCE_WRITE,at,len,io->io_Data)) {
                    io->io_Actual=len;
                    io->io_Error=0;
                } else io->io_Error=IOERR_UNITBUSY;
            } else if(d->capacity==MOUNT_BYTES &&
                      (cmd==TD_CHANGESTATE || cmd==TD_PROTSTATUS || cmd==TD_MOTOR ||
                       cmd==TD_CHANGENUM || cmd==CMD_CLEAR || cmd==TD_REMOVE || cmd==TD_SEEK)) {
                /* No removable media, motor or track cache. State and
                 * protection report disk present and ordinary writable media. */
                if(cmd==TD_CHANGENUM)io->io_Actual=1;
                io->io_Error=0;
            } else if(cmd==CMD_UPDATE || cmd==QA_FLUSH) {
                if(dolly_maintenance_dispatch(&d->gate,special?d->next_cookie:1,
                   d->gate.epoch,special,DOLLY_MAINTENANCE_FLUSH,0,0,NULL))io->io_Error=0;
                else io->io_Error=IOERR_UNITBUSY;
            }
        }
    }
    if(t){t->error=io->io_Error;if(t->accepted)t->actual=io->io_Actual;}
    if(!(io->io_Flags&IOF_QUICK))ReplyMsg(&io->io_Message);
    Permit();
}

static QaDevice *install(unsigned char *buffer,ULONG capacity) {
    /* MakeLibrary takes absolute vector addresses followed by -1.
     * Each assembly entry converts Exec's register ABI to the C ABI. */
    const APTR vectors[]={
        (APTR)(uintptr_t)dolly_qa_exec_open,(APTR)(uintptr_t)dolly_qa_exec_close,
        (APTR)(uintptr_t)dolly_qa_exec_expunge,(APTR)(uintptr_t)dolly_qa_exec_reserved,
        (APTR)(uintptr_t)dolly_qa_exec_beginio,(APTR)(uintptr_t)dolly_qa_exec_abortio,
        (APTR)(intptr_t)-1
    };
    Forbid();
    if(FindName(&SysBase->DeviceList,(STRPTR)name)){Permit();return NULL;}
    QaDevice *d=dolly_qa_exec_make(vectors,sizeof(*d));
    if(d) {
        d->dev.dd_Library.lib_Node.ln_Name=(char *)name;
        d->dev.dd_Library.lib_Node.ln_Type=NT_DEVICE;
        d->dev.dd_Library.lib_Version=1;
        d->dev.dd_Library.lib_IdString=(APTR)"Dolly private maintenance QA";
        d->maintenance_task=FindTask(NULL);
        d->next_cookie=1;
        d->contents=buffer;d->capacity=capacity;
        d->installed=dolly_maintenance_init(&d->gate,id,capacity,BS,1,ram_io,d);
        if(d->installed)AddDevice(&d->dev);
    }
    Permit();
    return d;
}

typedef struct Handle {struct MsgPort *port;struct IOStdReq *io;int opened;} Handle;
static int connect(Handle *h,ULONG unit) {
    h->port=CreateMsgPort();
    if(h->port)h->io=(struct IOStdReq *)CreateIORequest(h->port,sizeof(*h->io));
    if(h->io)h->opened=OpenDevice((STRPTR)name,unit,(struct IORequest *)h->io,0)==0;
    return h->opened;
}
static void disconnect(Handle *h) {
    if(h->opened)CloseDevice((struct IORequest *)h->io);
    if(h->io)DeleteIORequest(h->io);
    if(h->port)DeleteMsgPort(h->port);
}

static int command(Handle *h,UWORD cmd,ULONG at,ULONG len,void *data,int async) {
    h->io->io_Command=cmd;
    h->io->io_Offset=at;
    h->io->io_Length=len;
    h->io->io_Data=data;
    h->io->io_Actual=0;
    if(async) {
        SendIO((struct IORequest *)h->io);
        return (BYTE)WaitIO((struct IORequest *)h->io);
    }
    return (BYTE)DoIO((struct IORequest *)h->io);
}

static struct Task *console;
static BYTE ready,finished;
static struct Task *other;
static int opened,competitor_pass;

static LONG competitor(void) {
    unsigned char block[2*BS]={0};
    Handle h={0};
    other=FindTask(NULL);
    opened=connect(&h,0);
    const int before=opened && command(&h,CMD_READ,FIRST,BS,block,0)==0 &&
                     h.io->io_Actual==BS && block[0]==0;
    Signal(console,1ul<<ready);
    Wait(SIGBREAKF_CTRL_E);
    if(before) {
        competitor_pass=command(&h,CMD_READ,FIRST,BS,block,1)==IOERR_UNITBUSY &&
            h.io->io_Actual==0 && command(&h,CMD_WRITE,FIRST,BS,block,0)==IOERR_UNITBUSY &&
            command(&h,CMD_WRITE,FIRST-BS,2u*BS,block,1)==IOERR_UNITBUSY &&
            command(&h,CMD_WRITE,NEXT,BS,block,0)==IOERR_UNITBUSY &&
            command(&h,CMD_UPDATE,0,0,NULL,1)==IOERR_UNITBUSY &&
            command(&h,TD_FORMAT,FIRST,BS,block,0)==IOERR_NOCMD &&
            command(&h,QA_WRITE,FIRST,BS,block,0)==IOERR_NOCMD &&
            command(&h,CMD_READ,NEXT,BS,block,1)==0 && h.io->io_Actual==BS && block[0]==0x57;
    }
    disconnect(&h);
    Forbid();
    Signal(console,1ul<<finished);
    return 0;
}
static int exact(const QaDevice *d) {
    for(unsigned i=0;i<BYTES;++i)
        if(d->contents[i]!=(i>=NEXT?0x57:(i>=FIRST && i<FIRST+BS?0x5a:0)))return 0;
    return d->writes==1;
}

static LONG read_marker(const char *path,unsigned char dst[BS]) {
    BPTR h=Open((CONST_STRPTR)path,MODE_OLDFILE);
    if(!h)return -1;
    const LONG n=Read(h,dst,BS);
    Close(h);
    return n;
}
static int load_fixture(void) {
    BPTR f=Open("QABIN:fixture.hdf",MODE_OLDFILE);
    unsigned char extra;
    if(!f)return 0;
    const int ok=Read(f,reference,sizeof(reference))==sizeof(reference) &&
                 Read(f,&extra,1)==0 && !memcmp(reference,"RDSK",4) &&
                 !memcmp(reference+FIRST,"DOS\1",4) &&
                 !memcmp(reference+FIRST+MOUNT_LEN,"DOS\1",4);
    Close(f);
    if(ok)memcpy(fixture,reference,sizeof(fixture));
    return ok;
}
static int checkpoint(const char *line) {
    BPTR log=Open("QARES:mount-result.txt",MODE_NEWFILE);
    if(!log)return 0;
    const LONG len=(LONG)strlen(line);
    const int ok=Write(log,(APTR)line,len)==len && Flush(log)!=0;
    return Close(log)!=0 && ok;
}
static int qualify_mount(void) {
    static const char target[]="DLYMNT:DIR/AN",sib[]="DLYNXT:DIR/AN";
    struct Process *p=(struct Process *)FindTask(NULL);
    APTR old=p->pr_WindowPtr;
    p->pr_WindowPtr=(APTR)-1;
    BPTR exists=Lock("QARES:mount-result.txt",SHARED_LOCK);
    if(exists){UnLock(exists);p->pr_WindowPtr=old;return 20;}
    if(!load_fixture()){checkpoint("FAIL fixture");p->pr_WindowPtr=old;return 20;}
    struct DosList *list=LockDosList(LDF_DEVICES|LDF_READ);
    const int unused=list && !FindDosEntry(list,"DLYMNT",LDF_DEVICES) &&
                            !FindDosEntry(list,"DLYNXT",LDF_DEVICES);
    if(list)UnLockDosList(LDF_DEVICES|LDF_READ);
    if(!unused){checkpoint("FAIL names already used");p->pr_WindowPtr=old;return 20;}
    QaDevice *d=install(fixture,sizeof(fixture));
    if(!d || !d->installed){checkpoint("FAIL device");p->pr_WindowPtr=old;return 20;}
    Handle keeper={0},normal={0};
    BPTR held=0;
    unsigned char marker[BS],neighbor[BS],scratch_read[BS];
    char result[384];
    int target_off=0,stale_off=0,sibling_ok=0,raw_ok=0,restored=0,exact_ok=0;
    int inhibit=0,leased=0,write_ok=0,base=0,resident=0,stage=0;
    if(!connect(&keeper,0) || !connect(&normal,0))goto done;
    stage=1;
    /* Once either Mount runs, keep executable storage alive until this
     * isolated VM exits; dismount varies by FFS version. Never force it. */
    resident=1;
    if(SystemTags((CONST_STRPTR)"C:Mount DLYMNT: FROM QABIN:MountList",SYS_Input,Input(),SYS_Output,Output(),TAG_DONE)!=0 ||
       SystemTags((CONST_STRPTR)"C:Mount DLYNXT: FROM QABIN:MountList",SYS_Input,Input(),SYS_Output,Output(),TAG_DONE)!=0)goto done;
    stage=2;
    const LONG n=read_marker(target,marker),m=read_marker(sib,neighbor);
    base=n>0 && m>0 && d->reads>0;
    if(!base || !(held=Open((CONST_STRPTR)target,MODE_OLDFILE)))goto done;
    stage=3;
    inhibit=Inhibit("DLYMNT:",DOSTRUE)!=0;
    if(!inhibit)goto done;
    leased=command(&keeper,QA_CLAIM,FIRST,MOUNT_LEN,NULL,0)==0;
    if(!leased)goto done;
    stage=4;
    target_off=read_marker(target,scratch_read)<0;
    stale_off=Read(held,scratch_read,1)<0;
    Close(held);held=0;
    sibling_ok=read_marker(sib,scratch_read)==m && !memcmp(neighbor,scratch_read,(size_t)m);
    raw_ok=command(&normal,CMD_READ,FIRST,BS,scratch_read,1)==IOERR_UNITBUSY &&
           command(&normal,CMD_WRITE,FIRST,BS,scratch_read,0)==IOERR_UNITBUSY &&
           command(&normal,CMD_READ,FIRST+MOUNT_LEN,BS,scratch_read,1)==0 &&
           !memcmp(scratch_read,reference+FIRST+MOUNT_LEN,BS);
    /* Same-sector rewrite tests routing without leaving an inconsistent FFS. */
    write_ok=command(&keeper,QA_READ,FIRST,BS,scratch_read,0)==0 &&
             command(&keeper,QA_WRITE,FIRST,BS,scratch_read,1)==0 &&
             command(&keeper,QA_FLUSH,0,0,NULL,0)==0;
    if(!command(&keeper,QA_RELEASE,0,0,NULL,0)) {
        leased=0;
        if(Inhibit("DLYMNT:",FALSE))inhibit=0;
        for(unsigned i=0;i<20 && !restored;++i) {
            restored=read_marker(target,scratch_read)==n && !memcmp(marker,scratch_read,(size_t)n);
            if(!restored)Delay(5);
        }
    }
done:
    if(held)Close(held);
    if(leased && command(&keeper,QA_RELEASE,0,0,NULL,0)==0)leased=0;
    if(inhibit && !leased)(void)Inhibit("DLYMNT:",FALSE);
    exact_ok=!memcmp(reference,fixture,sizeof(fixture));
    const int ok=base && target_off && stale_off && sibling_ok && raw_ok &&
                 write_ok && restored && exact_ok && d->writes==1;
    snprintf(result,sizeof(result),"MOUNT %s stage=%d base=%d target=%d old=%d sibling=%d raw=%d write=%d returned=%d exact=%d reads=%u writes=%u updates=%u opens=%u denied=%u commands=%u unit=%lu openlen=%u last=%u msglen=%u\n",
             ok?"PASS":"FAIL",stage,base,target_off,stale_off,sibling_ok,raw_ok,write_ok,restored,
             exact_ok,d->reads,d->writes,d->updates,d->opens,d->denied_open,d->commands,
             d->last_unit,d->open_len,d->last_command,d->last_len);
    disconnect(&normal);disconnect(&keeper);
    /* Read the committed prefix only; keep printf out of the I/O vector. */
    Forbid();
    const unsigned trace_count=d->trace_count;
    Permit();
    for(unsigned i=0;i<trace_count;++i) {
        const CommandTrace *t=&d->trace[i];
        printf("io %u wire=%u cmd=%u msg=%u bound=%u unit=%u accepted=%u flags=%u at=%lu len=%lu error=%d actual=%lu\n",
               i,t->wire,t->cmd,t->msglen,t->bound,t->unit_ok,t->accepted,t->flags,
               t->at,t->len,t->error,t->actual);
    }
    puts(result);fflush(stdout);
    (void)checkpoint(result);
    p->pr_WindowPtr=old;
    if(resident)for(;;)Wait(SIGBREAKF_CTRL_F);
    RemDevice(&d->dev);
    const ULONG size=d->dev.dd_Library.lib_NegSize+d->dev.dd_Library.lib_PosSize;
    FreeMem((char *)d-d->dev.dd_Library.lib_NegSize,size);
    return ok?0:20;
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"MOUNT"))return qualify_mount();
    if(argc!=2 || strcmp(argv[1],"SCRATCH"))return 20;
    Handle keeper={0},invalid={0};
    int ok=0,isolated=0,snapshot=0,withdrawn=0;
    memset(scratch+NEXT,0x57,BYTES-NEXT);
    QaDevice *d=install(scratch,sizeof(scratch));
    if(!d)return 20;
    console=FindTask(NULL);
    ready=AllocSignal(-1);finished=AllocSignal(-1);
    if(ready>=0 && finished>=0 && d->installed && !connect(&invalid,1) && connect(&keeper,0) &&
       CreateNewProcTags(NP_Entry,(ULONG)competitor,NP_Name,(ULONG)"Dolly Exec QA second client",
                         NP_StackSize,8192,TAG_DONE)) {
        Wait(1ul<<ready);
        const int leased=opened && command(&keeper,QA_CLAIM,FIRST,LEN,NULL,0)==0;
        Signal(other,SIGBREAKF_CTRL_E);
        Wait(1ul<<finished);
        isolated=competitor_pass && other!=console;
        if(leased) {
            unsigned char block[BS];
            memset(block,0x5a,sizeof(block));
            ok=command(&keeper,QA_WRITE,0,BS,block,1)==IOERR_UNITBUSY &&
                command(&keeper,QA_WRITE,FIRST,BS,block,1)==0 &&
                command(&keeper,QA_FLUSH,0,0,NULL,0)==0 &&
                command(&keeper,QA_RELEASE,0,0,NULL,0)==0 &&
                command(&keeper,QA_WRITE,FIRST,BS,block,1)==IOERR_UNITBUSY &&
                command(&keeper,CMD_READ,FIRST,BS,block,0)==0 && block[0]==0x5a;
        }
    }
    snapshot=exact(d);
    disconnect(&invalid);
    /* Expunge cannot remove the still-open device. */
    if(keeper.opened) {
        RemDevice(&d->dev);
        ok=ok && d->installed;
    }
    disconnect(&keeper);
    Forbid();
    if(d->installed)RemDevice(&d->dev);
    withdrawn=!d->installed && !FindName(&SysBase->DeviceList,(STRPTR)name);
    Permit();
    if(!withdrawn) {
        /* Do not return into AmigaDOS while exposing vectors to freed CLI
         * code. This is a private test; require an emulator reset on a leak. */
        puts("Exec device QA could not withdraw; reset this disposable emulator.");
        for(;;)Wait(SIGBREAKF_CTRL_F);
    }
    const ULONG size=d->dev.dd_Library.lib_NegSize+d->dev.dd_Library.lib_PosSize;
    FreeMem((char *)d-d->dev.dd_Library.lib_NegSize,size);
    if(ready>=0)FreeSignal(ready);
    if(finished>=0)FreeSignal(finished);
    printf("Exec device QA: distinct task=%d isolated=%d exact=%d withdrawn=%d ok=%d\n",
           other!=NULL && other!=console,isolated,snapshot,withdrawn,ok);
    return ok && isolated && snapshot && withdrawn?0:20;
}
