/* Private RAM-only Exec device lifecycle and range interlock QA. No ROM
 * resident, disk mapping, autoload, media I/O or production linkage. */
#include "dolly_maintenance_lease.h"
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
enum { QA_CLAIM=0x5d00, QA_RELEASE, QA_READ, QA_WRITE, QA_FLUSH };
static const char name[]="dolly-test-maint.device";
static const unsigned char id[32]="Private Dolly Exec RAM QA";
typedef struct QaDevice {
    struct Device dev;
    struct Unit unit;
    DollyMaintenanceLease gate;
    struct Task *maintenance_task;
    struct IOStdReq *maintenance_io;
    uint64_t next_cookie;
    int installed;
    unsigned writes;
    unsigned char contents[BYTES];
} QaDevice;

extern void dolly_qa_exec_open(void),dolly_qa_exec_close(void),dolly_qa_exec_expunge(void);
extern void dolly_qa_exec_reserved(void),dolly_qa_exec_beginio(void),dolly_qa_exec_abortio(void);
extern QaDevice *dolly_qa_exec_make(const APTR *,ULONG);

static int ram_io(void *ctx,DollyMaintenanceOp op,uint64_t at,uint64_t len,void *buf) {
    QaDevice *d=ctx;
    if(op==DOLLY_MAINTENANCE_FLUSH)return 1;
    if(op==DOLLY_MAINTENANCE_READ)memcpy(buf,d->contents+(size_t)at,(size_t)len);
    else {memcpy(d->contents+(size_t)at,buf,(size_t)len);++d->writes;}
    return 1;
}

LONG dolly_qa_exec_open_c(QaDevice *d,struct IORequest *io,ULONG unit) {
    io->io_Error=IOERR_OPENFAIL;
    if(d->installed && !unit && io->io_Message.mn_Length>=sizeof(struct IOStdReq) &&
       d->dev.dd_Library.lib_OpenCnt!=65535u) {
        ++d->dev.dd_Library.lib_OpenCnt;
        io->io_Unit=&d->unit;
        io->io_Error=0;
    }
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
    if(io->io_Message.mn_Length>=sizeof(*io) && io->io_Unit==&d->unit) {
        const ULONG len=io->io_Length,at=io->io_Offset;
        const UWORD cmd=io->io_Command;
        const int privileged=FindTask(NULL)==d->maintenance_task &&
                             (io==d->maintenance_io || (cmd==QA_CLAIM && !d->maintenance_io));
        const int special=cmd>=QA_CLAIM && cmd<=QA_FLUSH;
        io->io_Actual=0;
        if(!special || privileged) {
            if(cmd==QA_CLAIM && !d->maintenance_io && d->next_cookie!=UINT64_MAX &&
               dolly_maintenance_acquire_stable_disk(&d->gate,++d->next_cookie,
                    d->gate.epoch,id,BYTES,at,len)) {
                d->maintenance_io=io;
                io->io_Error=0;
            } else if(cmd==QA_RELEASE && dolly_maintenance_release(&d->gate,d->next_cookie,d->gate.epoch)) {
                /* Keep the I/O binding until Close, so a late maintenance
                 * request still reaches the gate as a maintenance request. */
                io->io_Error=0;
            } else if(cmd==CMD_READ || cmd==CMD_WRITE || cmd==QA_READ || cmd==QA_WRITE) {
                if(len!=BS && len!=2u*BS)io->io_Error=IOERR_BADLENGTH;
                else if(at%BS || at>=BYTES || len>BYTES-at || !io->io_Data)io->io_Error=IOERR_BADADDRESS;
                else if(dolly_maintenance_dispatch(&d->gate,special?d->next_cookie:1,
                        d->gate.epoch,special,(cmd==CMD_READ || cmd==QA_READ)?
                        DOLLY_MAINTENANCE_READ:DOLLY_MAINTENANCE_WRITE,at,len,io->io_Data)) {
                    io->io_Actual=len;
                    io->io_Error=0;
                } else io->io_Error=IOERR_UNITBUSY;
            } else if(cmd==CMD_UPDATE || cmd==QA_FLUSH) {
                if(dolly_maintenance_dispatch(&d->gate,special?d->next_cookie:1,
                   d->gate.epoch,special,DOLLY_MAINTENANCE_FLUSH,0,0,NULL))io->io_Error=0;
                else io->io_Error=IOERR_UNITBUSY;
            }
        }
    }
    if(!(io->io_Flags&IOF_QUICK))ReplyMsg(&io->io_Message);
    Permit();
}

static QaDevice *install(void) {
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
        memset(d->contents+NEXT,0x57,BYTES-NEXT);
        d->installed=dolly_maintenance_init(&d->gate,id,BYTES,BS,1,ram_io,d);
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

int main(int argc,char **argv) {
    if(argc!=2 || strcmp(argv[1],"SCRATCH"))return 20;
    Handle keeper={0},invalid={0};
    int ok=0,isolated=0,snapshot=0,withdrawn=0;
    QaDevice *d=install();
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
