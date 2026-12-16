/* Private Exec device QA: fixed RAM or a dedicated disposable DOS file.
 * No ROM resident, disk mapping, autoload, raw media or production linkage. */
#include "dolly_maintenance_lease.h"
#ifdef DOLLY_QA_BINDING_PROBE
#include "dolly_maintenance_binding.h"
enum { QA_BINDING = 0x5d10 };
#endif
#ifdef DOLLY_QA_EXEC_TRANSACTION
#include "dolly_maintenance_endpoint_qa.h"
#endif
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
enum { QA_CLAIM=0x5d00, QA_RELEASE, QA_READ, QA_WRITE, QA_FLUSH, QA_PROBE, QA_ARM, QA_PARK, QA_FINISH };
#ifdef DOLLY_QA_EXEC_FENCE
#define QA_LAST QA_FINISH
#else
#define QA_LAST QA_PROBE
#endif
static const char name[]="dolly-test-maint.device";
enum { TRACE_MAX=96, QUEUE_MAX=8 };
#ifdef DOLLY_QA_EXEC_TRANSACTION
static const char backing_name[]="QACTRL:transaction.hdf";
static const char backing_alias[]="QACTRL:TRANSACTION.HDF";
static const unsigned char id[32]="Dolly private DURF WinUAE QA v1";
#else
static const char backing_name[]="QACTRL:exec-scratch.hdf";
static const char backing_alias[]="QACTRL:EXEC-SCRATCH.HDF";
static const unsigned char id[32]="Private Dolly Exec RAM QA";
#endif
typedef struct PendingIo {
    struct IOStdReq *io;
    UWORD cmd;
    int owner;
} PendingIo;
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
    struct Task *worker;
    PendingIo pending[QUEUE_MAX];
    unsigned pending_count;
    int start_ok,stop,close_ok;
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
    unsigned worker_stage;
#endif
    int mounted_profile,admit_legacy;
    BYTE started,finished;
    BPTR backing;
    unsigned char binding[32];
} QaDevice;

static QaDevice *starting_device;
#ifndef DOLLY_QA_EXEC_TRANSACTION
static unsigned char scratch[BYTES],fixture[MOUNT_BYTES],reference[MOUNT_BYTES];
#endif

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
    if(d->capacity==MOUNT_BYTES && (!d->worker || d->admit_legacy) &&
       !io->io_Message.mn_Length &&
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
    if(d->installed && !d->dev.dd_Library.lib_OpenCnt && !d->pending_count) {
        Remove(&d->dev.dd_Library.lib_Node);
        d->installed=0;
    }
    return 0;
}

static void execute_io(QaDevice *d,struct IOStdReq *io,UWORD cmd,int from_owner) {
    const ULONG len=io->io_Length,at=io->io_Offset;
    const int special=cmd>=QA_CLAIM && cmd<=QA_LAST;
    const int privileged=from_owner &&
        (io==d->maintenance_io || (cmd==QA_CLAIM && !d->maintenance_io));
#ifdef DOLLY_QA_BINDING_PROBE
    if(cmd==QA_BINDING) {
        /* Private protocol exercise against the already-bound scratch
         * unit. This fixture reports only identity, never write capability. */
        if(!from_owner || !d->gate.online || io->io_Device!=&d->dev)return;
        if(len!=DOLLY_MAINTENANCE_BINDING_BYTES || !io->io_Data || at) {
            io->io_Error=IOERR_BADLENGTH;
            return;
        }
        unsigned char *p=io->io_Data;
        uint64_t echo=0;
        for(unsigned i=0;i<8;++i)echo=(echo<<8)|p[i];
        for(unsigned i=8;i<len;++i)if(p[i])return;
        DollyMaintenanceOffer observed={{{{0},d->gate.bytes,FIRST,LEN,d->gate.sector},
                                         d->gate.epoch},
                                        DOLLY_MAINTENANCE_CONTRACT_V1,
                                        DOLLY_MAINTENANCE_MEDIA_ID};
        memcpy(observed.target.extent.id,d->gate.id,sizeof(observed.target.extent.id));
        if(dolly_maintenance_report_binding(p,len,echo,&observed)) {
            io->io_Actual=len;
            io->io_Error=0;
        }
        return;
    }
#endif
    if(!special || privileged) {
        if(cmd==QA_CLAIM && !d->maintenance_io && d->next_cookie!=UINT64_MAX &&
           dolly_maintenance_acquire_stable_disk(&d->gate,++d->next_cookie,
                d->gate.epoch,d->binding,d->capacity,at,len)) {
            d->maintenance_io=io;
            io->io_Error=0;
        } else if(cmd==QA_PROBE && d->gate.online && d->gate.owner==d->next_cookie &&
                  d->maintenance_io==io) {
            io->io_Error=0;
#ifdef DOLLY_QA_EXEC_FENCE
        } else if(cmd==QA_ARM && dolly_maintenance_arm(&d->gate,d->next_cookie,d->gate.epoch)) {
            io->io_Error=0;
        } else if(cmd==QA_PARK && dolly_maintenance_park(&d->gate,d->next_cookie,d->gate.epoch)) {
            io->io_Error=0;
        } else if(cmd==QA_FINISH && dolly_maintenance_finish_verified(&d->gate,d->next_cookie,
                                                        d->gate.epoch,io->io_Data,len)) {
            io->io_Error=0;
#endif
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
        } else if(d->capacity==MOUNT_BYTES && (!d->worker || d->mounted_profile) &&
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

LONG dolly_qa_exec_abortio_c(QaDevice *d,struct IOStdReq *io) {
    Forbid();
    for(unsigned i=0;i<d->pending_count;++i) {
        if(d->pending[i].io!=io)continue;
        for(unsigned j=i+1;j<d->pending_count;++j)d->pending[j-1]=d->pending[j];
        --d->pending_count;
        io->io_Actual=0;
        io->io_Error=IOERR_ABORTED;
        ReplyMsg(&io->io_Message);
        Permit();
        return 0;
    }
    /* Already running or replied. An in-flight DOS write cannot safely
     * be cancelled; it owns the request until the worker replies. */
    Permit();
    return IOERR_NOCMD;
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
    const int special=(wire>=QA_CLAIM && wire<=QA_LAST)
#ifdef DOLLY_QA_BINDING_PROBE
        || wire==QA_BINDING
#endif
        ;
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
        io->io_Actual=0;
        if(!d->worker)execute_io(d,io,cmd,caller==d->maintenance_task);
        else if(d->pending_count<QUEUE_MAX && io->io_Message.mn_ReplyPort && !d->stop) {
            /* The client retains the request/buffer until its one reply.
             * Never do a DOS operation in the caller's BeginIO context. */
            io->io_Flags&=(UBYTE)~IOF_QUICK;
            d->pending[d->pending_count++]=(PendingIo){io,cmd,caller==d->maintenance_task};
            Signal(d->worker,SIGBREAKF_CTRL_E);
            Permit();
            return;
        } else io->io_Error=IOERR_UNITBUSY;
    }
    if(t){t->error=io->io_Error;if(t->accepted)t->actual=io->io_Actual;}
    if(!(io->io_Flags&IOF_QUICK))ReplyMsg(&io->io_Message);
    Permit();
}

#ifdef DOLLY_QA_EXEC_TRANSACTION
static int file_exact(BPTR h,ULONG size) {
    /* Independent, read-only host-provisioned control for this specific
     * session (quick-format or independently compared interrupted bytes).
     * Compare on the already locked handle; no reopened mutable source. */
    BPTR control=Open("QAAPP:prestate.hdf",MODE_OLDFILE);
    if(!control)return 0;
    unsigned char actual[BS],expected[BS],extra;
    int ok=1;
    for(ULONG pos=0;ok && pos<size;pos+=BS) {
        ok=Read(h,actual,BS)==BS && Read(control,expected,BS)==BS &&
           !memcmp(actual,expected,BS) && (pos!=0 || !memcmp(actual,"RDSK",4));
    }
    ok=ok && Read(h,&extra,1)==0 && Read(control,&extra,1)==0;
    return Close(control)!=0 && ok;
}
#else
static int file_exact(BPTR h,int written) {
    unsigned char block[BS],extra;
    if(Seek(h,0,OFFSET_BEGINNING)<0)return 0;
    for(ULONG at=0;at<BYTES;at+=BS) {
        if(Read(h,block,BS)!=BS)return 0;
        const unsigned char expected=at>=NEXT?0x57:(written && at==FIRST?0x5a:0);
        for(unsigned i=0;i<BS;++i)if(block[i]!=expected)return 0;
    }
    return Read(h,&extra,1)==0;
}

#endif

static int file_io(void *ctx,DollyMaintenanceOp op,uint64_t at,uint64_t len,void *buf) {
    QaDevice *d=ctx;
    int ok;
    if(op==DOLLY_MAINTENANCE_FLUSH) {
        ok=Flush(d->backing)!=0;
        if(ok)++d->updates;
    } else if(Seek(d->backing,(LONG)at,OFFSET_BEGINNING)<0)ok=0;
    else if(op==DOLLY_MAINTENANCE_READ) {
        ok=Read(d->backing,buf,(LONG)len)==(LONG)len;
        if(ok)++d->reads;
    } else {
        ok=Write(d->backing,buf,(LONG)len)==(LONG)len;
        if(ok)++d->writes;
    }
    if(!ok)dolly_maintenance_revoke(&d->gate);
    return ok;
}

#ifdef DOLLY_QA_EXEC_FENCE
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
#include "dolly_maintenance_host_rpc_qa.h"

static DollyFenceState read_ledger(void *ctx,DollyMaintenanceFence *out) {
    const QaDevice *d=ctx;
    const int state=dolly_qa_host_fence_exchange(DOLLY_QA_HOST_READ);
    if(state==1)return DOLLY_FENCE_EMPTY;
    if(state!=2)return DOLLY_FENCE_UNCERTAIN;
    memset(out,0,sizeof(*out));
    memcpy(out->id,d->binding,sizeof(out->id));
    out->bytes=d->capacity;out->first=FIRST;out->length=MOUNT_LEN;out->sector=BS;
    return DOLLY_FENCE_ACTIVE;
}

static int write_ledger(void *ctx,DollyFenceChange mode,const DollyMaintenanceFence *wanted) {
    const QaDevice *d=ctx;
    if(wanted->bytes!=d->capacity || wanted->first!=FIRST || wanted->length!=MOUNT_LEN ||
       wanted->sector!=BS || memcmp(wanted->id,d->binding,sizeof(wanted->id)))return 0;
    if(mode==DOLLY_FENCE_SET)return dolly_qa_host_fence_exchange(DOLLY_QA_HOST_ARM)==2;
    if(mode==DOLLY_FENCE_CLEAR)return dolly_qa_host_fence_exchange(DOLLY_QA_HOST_CLEAR)==1;
    return 0;
}
#else
/* This exact private fixture's expected identity and extent are compiled
 * in. The separate scratch ledger is initialized by the QA host, never
 * created as a side effect of a missing or invalid record. This proves
 * a cold guest reboot, not a physical power-loss-safe ledger. */
static const char ledger[]="QAFENCE:fence.state";
static const char ledger_clear[]="DOLLY-FENCE-CLEAR-v1";
static const char ledger_active[]="DOLLY-FENCE-ACTIV-v1";

static DollyFenceState ledger_state(BPTR f) {
    char got[sizeof(ledger_clear)],extra;
    if(!f || Seek(f,0,OFFSET_BEGINNING)<0 || Read(f,got,sizeof(got))!=(LONG)sizeof(got) ||
       Read(f,&extra,1)!=0)return DOLLY_FENCE_UNCERTAIN;
    if(!memcmp(got,ledger_clear,sizeof(got)))return DOLLY_FENCE_EMPTY;
    if(!memcmp(got,ledger_active,sizeof(got)))return DOLLY_FENCE_ACTIVE;
    return DOLLY_FENCE_UNCERTAIN;
}

static DollyFenceState read_ledger(void *ctx,DollyMaintenanceFence *out) {
    const QaDevice *d=ctx;
    const BPTR f=Open(ledger,MODE_OLDFILE);
    const DollyFenceState s=ledger_state(f);
    if(!f || !Close(f))return DOLLY_FENCE_UNCERTAIN;
    if(s==DOLLY_FENCE_ACTIVE) {
        memset(out,0,sizeof(*out));
        memcpy(out->id,d->binding,sizeof(out->id));
        out->bytes=d->capacity;out->first=FIRST;out->length=MOUNT_LEN;out->sector=BS;
    }
    return s;
}

static int write_ledger(void *ctx,DollyFenceChange mode,const DollyMaintenanceFence *wanted) {
    const QaDevice *d=ctx;
    if(wanted->bytes!=d->capacity || wanted->first!=FIRST || wanted->length!=MOUNT_LEN ||
       wanted->sector!=BS || memcmp(wanted->id,d->binding,sizeof(wanted->id)))return 0;
    const BPTR lock=Lock(ledger,ACCESS_WRITE);
    const BPTR f=lock?OpenFromLock(lock):0;
    if(!f){if(lock)UnLock(lock);return 0;}
    const int arm=mode==DOLLY_FENCE_SET;
    const int okay=ledger_state(f)==(arm?DOLLY_FENCE_EMPTY:DOLLY_FENCE_ACTIVE) &&
                   Seek(f,0,OFFSET_BEGINNING)>=0 &&
                   Write(f,(APTR)(arm?ledger_active:ledger_clear),sizeof(ledger_clear))==(LONG)sizeof(ledger_clear) &&
                   Flush(f);
    const int closed=Close(f)!=0;
    DollyMaintenanceFence confirmed;
    return okay && closed && read_ledger(ctx,&confirmed)==(arm?DOLLY_FENCE_ACTIVE:DOLLY_FENCE_EMPTY);
}
#endif
#endif

static LONG persistent_worker(void) {
    QaDevice *d=starting_device;
    struct Process *p=(struct Process *)FindTask(NULL);
    p->pr_WindowPtr=(APTR)-1;
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
    d->worker_stage=1;
#endif
    BPTR lock=Lock(backing_name,EXCLUSIVE_LOCK);
    if(lock) {
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
        d->worker_stage=2;
#endif
        d->backing=OpenFromLock(lock);
        if(!d->backing)UnLock(lock);
    }
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
    if(d->backing)d->worker_stage=3;
#endif
#ifdef DOLLY_QA_EXEC_TRANSACTION
    d->start_ok=d->backing && file_exact(d->backing,d->capacity);
#ifdef DOLLY_QA_EXEC_FENCE
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
    if(d->start_ok)d->worker_stage=4;
#endif
    if(d->start_ok)d->start_ok=dolly_maintenance_open_fenced(&d->gate,d->binding,d->capacity,BS,
                                              d->gate.epoch,file_io,d,read_ledger,write_ledger,d);
#endif
#else
    d->start_ok=d->backing && file_exact(d->backing,0);
#endif
    if(d->start_ok)d->worker=&p->pr_Task;
    Signal(d->maintenance_task,1ul<<d->started);
    if(d->start_ok)for(;;) {
        Forbid();
        if(!d->pending_count) {
            const int stop=d->stop;
            Permit();
            if(stop)break;
            Wait(SIGBREAKF_CTRL_E);
            continue;
        }
        PendingIo req=d->pending[0];
        for(unsigned i=1;i<d->pending_count;++i)d->pending[i-1]=d->pending[i];
        --d->pending_count;
        Permit();
        execute_io(d,req.io,req.cmd,req.owner);
        ReplyMsg(&req.io->io_Message);
    }
    d->close_ok=d->backing && Close(d->backing);
    d->backing=0;
    Forbid();
    Signal(d->maintenance_task,1ul<<d->finished);
    return 0;
}

static int launch_worker(QaDevice *d) {
    d->started=AllocSignal(-1);d->finished=AllocSignal(-1);
    if(d->started>=0 && d->finished>=0) {
        starting_device=d;
        if(CreateNewProcTags(NP_Entry,(ULONG)persistent_worker,NP_Name,(ULONG)"Dolly private sector worker",
                             NP_StackSize,12288,TAG_DONE)) {
            Wait(1ul<<d->started);
            starting_device=NULL;
            if(d->start_ok)return 1;
            Wait(1ul<<d->finished);
        }
        starting_device=NULL;
    }
    if(d->started>=0)FreeSignal(d->started);
    if(d->finished>=0)FreeSignal(d->finished);
    return 0;
}

static int stop_worker(QaDevice *d) {
    if(!d->worker)return 1;
    Forbid();
    d->stop=1;
    Signal(d->worker,SIGBREAKF_CTRL_E);
    Permit();
    Wait(1ul<<d->finished);
    FreeSignal(d->started);FreeSignal(d->finished);
    d->worker=NULL;
    return d->close_ok;
}

static QaDevice *install(unsigned char *buffer,ULONG capacity,int persistent,uint64_t epoch) {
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
        memcpy(d->binding,id,sizeof(d->binding));
        d->installed=dolly_maintenance_init(&d->gate,d->binding,capacity,BS,epoch,persistent?file_io:ram_io,d);
    }
    Permit();
    if(d && d->installed && persistent && !launch_worker(d))d->installed=0;
    if(d && d->installed) {
        Forbid();
        if(FindName(&SysBase->DeviceList,(STRPTR)name))d->installed=0;
        else AddDevice(&d->dev);
        Permit();
        if(!d->installed)(void)stop_worker(d);
    }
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

static int denied_dos_access(void) {
    /* Independent DOS-process path to the exact known scratch object.
     * Abort before lease/write if this handler does not hold exclusivity. */
    BPTR l=Lock(backing_alias,SHARED_LOCK);
    if(l){UnLock(l);return 0;}
    if(IoErr()!=ERROR_OBJECT_IN_USE)return 0;
    BPTR f=Open(backing_alias,MODE_OLDFILE);
    if(f){Close(f);return 0;}
    return IoErr()==ERROR_OBJECT_IN_USE;
}

#ifndef DOLLY_QA_EXEC_TRANSACTION
static struct Task *console;
static BYTE ready,finished;
static struct Task *other;
static int opened,competitor_pass,alternate_blocked,persistent_run;

static LONG competitor(void) {
    unsigned char block[2*BS]={0};
    Handle h={0};
    other=FindTask(NULL);
    opened=connect(&h,0);
    const int before=opened && command(&h,CMD_READ,FIRST,BS,block,0)==0 &&
                     h.io->io_Actual==BS && block[0]==0;
    alternate_blocked=!persistent_run || denied_dos_access();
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
    QaDevice *d=install(fixture,sizeof(fixture),0,1);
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
#ifdef DOLLY_QA_BINDING_PROBE
static int qualify_binding(void) {
    QaDevice *d=install(scratch,BYTES,0,9);
    if(!d)return 20;
    Handle keeper={0};
    unsigned char frame[DOLLY_MAINTENANCE_BINDING_BYTES]={1};
    DollyMaintenanceTarget expected={{{0},BYTES,FIRST,LEN,BS},9};
    DollyMaintenanceOffer decoded={0};
    memcpy(expected.extent.id,id,sizeof(id));
    const uint64_t echo=UINT64_C(0x0100000000000000);
    const int ok=connect(&keeper,0) &&
        command(&keeper,QA_BINDING,0,sizeof(frame)-1,frame,0)==IOERR_BADLENGTH &&
        keeper.io->io_Actual==0 && frame[0]==1 &&
        command(&keeper,QA_BINDING,0,sizeof(frame),frame,1)==0 &&
        keeper.io->io_Actual==sizeof(frame) &&
        dolly_maintenance_parse_binding(&decoded,frame,sizeof(frame),echo,&expected) &&
        !dolly_maintenance_parse_binding(&decoded,frame,sizeof(frame),echo+1,&expected) &&
        dolly_maintenance_check_offer(DOLLY_MAINTENANCE_FIXTURE,&expected,&decoded)==
            DOLLY_MAINTENANCE_ADMIT_UNQUALIFIED &&
        dolly_maintenance_check_offer(DOLLY_MAINTENANCE_QUALIFIED,&expected,&decoded)==
            DOLLY_MAINTENANCE_ADMIT_CAPABILITIES &&
        !d->gate.owner && !d->gate.fenced && !d->writes && !d->reads && !d->updates;
    disconnect(&keeper);
    RemDevice(&d->dev);
    if(d->installed)for(;;)Wait(SIGBREAKF_CTRL_F);
    const ULONG size=d->dev.dd_Library.lib_NegSize+d->dev.dd_Library.lib_PosSize;
    FreeMem((char *)d-d->dev.dd_Library.lib_NegSize,size);
    printf("Exec read-only binding: %s\n",ok?"PASS":"FAIL");
    return ok?0:20;
}
#endif
int main(int argc,char **argv) {
#ifdef DOLLY_QA_BINDING_PROBE
    if(argc==2 && !strcmp(argv[1],"BINDING"))return qualify_binding();
#endif
    if(argc==2 && !strcmp(argv[1],"MOUNT"))return qualify_mount();
    if(argc==2 && !strcmp(argv[1],"VERIFY")) {
        BPTR h=Open(backing_name,MODE_OLDFILE);
        const int bytes=h && file_exact(h,1);
        const int closed=h && Close(h);
        printf("Exec persistent cold verify: exact=%d closed=%d\n",bytes,closed);
        return bytes && closed?0:20;
    }
    persistent_run=argc==2 && !strcmp(argv[1],"PERSIST");
    if(argc!=2 || (!persistent_run && strcmp(argv[1],"SCRATCH")))return 20;
    Handle keeper={0},invalid={0};
    int ok=0,isolated=0,snapshot=0,withdrawn=0,aborted=!persistent_run;
    memset(scratch+NEXT,0x57,BYTES-NEXT);
    QaDevice *d=install(scratch,sizeof(scratch),persistent_run,1);
    if(!d)return 20;
    console=FindTask(NULL);
    ready=AllocSignal(-1);finished=AllocSignal(-1);
    if(ready>=0 && finished>=0 && d->installed && !connect(&invalid,1) && connect(&keeper,0) &&
       CreateNewProcTags(NP_Entry,(ULONG)competitor,NP_Name,(ULONG)"Dolly Exec QA second client",
                         NP_StackSize,8192,TAG_DONE)) {
        Wait(1ul<<ready);
        const int leased=opened && alternate_blocked && command(&keeper,QA_CLAIM,FIRST,LEN,NULL,0)==0;
        Signal(other,SIGBREAKF_CTRL_E);
        Wait(1ul<<finished);
        isolated=competitor_pass && other!=console;
        if(leased) {
            unsigned char block[BS];
            memset(block,0xa5,sizeof(block));
            if(persistent_run) {
                /* A caller Forbid makes this a deterministic queued
                 * abort, without ever waiting while scheduling is off. */
                keeper.io->io_Command=QA_WRITE;
                keeper.io->io_Offset=FIRST;
                keeper.io->io_Length=BS;
                keeper.io->io_Data=block;
                Forbid();
                SendIO((struct IORequest *)keeper.io);
                const int sent_async=!(keeper.io->io_Flags&IOF_QUICK);
                AbortIO((struct IORequest *)keeper.io);
                Permit();
                aborted=WaitIO((struct IORequest *)keeper.io)==IOERR_ABORTED &&
                        sent_async && keeper.io->io_Actual==0 && d->writes==0;
            }
            memset(block,0x5a,sizeof(block));
            ok=aborted &&command(&keeper,QA_WRITE,0,BS,block,1)==IOERR_UNITBUSY &&
                command(&keeper,QA_WRITE,FIRST,BS,block,1)==0 &&
                command(&keeper,QA_FLUSH,0,0,NULL,0)==0 &&
                command(&keeper,QA_RELEASE,0,0,NULL,0)==0 &&
                command(&keeper,QA_WRITE,FIRST,BS,block,1)==IOERR_UNITBUSY &&
                command(&keeper,CMD_READ,FIRST,BS,block,0)==0 && block[0]==0x5a;
        }
    }
    if(!persistent_run)snapshot=exact(d);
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
    const int closed=stop_worker(d);
    if(persistent_run && closed && d->writes==1) {
        BPTR h=Open(backing_name,MODE_OLDFILE);
        snapshot=h && file_exact(h,1);
        if(h && !Close(h))snapshot=0;
    }
    const ULONG size=d->dev.dd_Library.lib_NegSize+d->dev.dd_Library.lib_PosSize;
    FreeMem((char *)d-d->dev.dd_Library.lib_NegSize,size);
    if(ready>=0)FreeSignal(ready);
    if(finished>=0)FreeSignal(finished);
    printf("Exec device QA: distinct task=%d isolated=%d exact=%d withdrawn=%d ok=%d\n",
           other!=NULL && other!=console,isolated,snapshot,withdrawn,ok);
    if(persistent_run)printf("Exec persistent QA: blocked=%d abort=%d closed=%d\n",
                             alternate_blocked,aborted,closed);
    return ok && isolated && snapshot && withdrawn && closed?0:20;
}
#else

static QaDevice *txn_device;
static Handle txn_keeper;
static ULONG txn_first,txn_size,txn_length;
static BYTE txn_done;
static int txn_competed;
#ifdef DOLLY_QA_EXEC_FENCE
static unsigned char terminal_boot[BS];
static int terminal_expected;
#endif
#ifdef DOLLY_QA_EXEC_MOUNTED
static int txn_resident,txn_inhibit,txn_disposition;
static ULONG mount_open_error,sibling_error;
static const char target_dos[]="DLYMNT:",sibling_dos[]="DLYNXT:";
static const char recovered_dos[]="DLYMNT:DIR/AN";

static int accessible(const char *path,ULONG *why) {
    BPTR lock=Lock((CONST_STRPTR)path,SHARED_LOCK);
    if(!lock){*why=(ULONG)IoErr();return 0;}
    *why=0;
    UnLock(lock);
    return 1;
}
static int fresh_names(void) {
    struct DosList *list=LockDosList(LDF_DEVICES|LDF_READ);
    const int ok=list && !FindDosEntry(list,"DLYMNT",LDF_DEVICES) &&
                         !FindDosEntry(list,"DLYNXT",LDF_DEVICES);
    if(list)UnLockDosList(LDF_DEVICES|LDF_READ);
    return ok;
}
static int mount_fixture(QaDevice *d,uint64_t epoch) {
    if(!fresh_names())return 0;
    /* Once Mount has run, the resident private worker and code must
     * outlive the FFS tasks. The QA process parks, not force-unmounts. */
    txn_resident=1;
    d->mounted_profile=1;
    d->admit_legacy=1;
    const LONG one=SystemTags((CONST_STRPTR)"C:Mount DLYMNT: FROM QABIN:MountList",
                     SYS_Input,Input(),SYS_Output,Output(),TAG_DONE);
    const LONG two=SystemTags((CONST_STRPTR)"C:Mount DLYNXT: FROM QABIN:MountList",
                     SYS_Input,Input(),SYS_Output,Output(),TAG_DONE);
    const int target=accessible(target_dos,&mount_open_error);
    const int sibling=accessible(sibling_dos,&sibling_error);
    d->admit_legacy=0;
    printf("Mounted start: terminal=%d target=%d error=%lu sibling=%d error=%lu reads=%u\n",
           epoch!=1,target,mount_open_error,sibling,sibling_error,d->reads);
    if(one || two || !sibling || target!=(epoch==1) || !d->reads)return 0;
    txn_inhibit=Inhibit((CONST_STRPTR)target_dos,DOSTRUE)!=0;
    return txn_inhibit && !accessible(target_dos,&mount_open_error) &&
           accessible(sibling_dos,&sibling_error);
}
static int check_mounted_finish(void) {
    ULONG why;
    if(!txn_resident || !txn_inhibit || !txn_disposition)return 0;
    if(txn_disposition<0) {
        /* Stop leaves the same handler inhibited. The next fresh
         * instance checks whether ABRT is readable before Inhibit. */
        const int quiet=!accessible(target_dos,&why);
        const int sibling=accessible(sibling_dos,&why);
        printf("Mounted stop: target_off=%d sibling=%d\n",quiet,sibling);
        return quiet && sibling;
    }
    if(!Inhibit((CONST_STRPTR)target_dos,FALSE))return 0;
    txn_inhibit=0;
    int target=0;
    for(unsigned i=0;i<30 && !target;++i) {
        target=accessible(target_dos,&why);
        if(!target)Delay(5);
    }
    const int found=target && accessible(recovered_dos,&why);
    const int sibling=accessible(sibling_dos,&why);
    printf("Mounted finish: target=%d file=%d sibling=%d\n",target,found,sibling);
    return target && sibling && found==(txn_disposition==1);
}
void dolly_qa_endpoint_disposition(int disposition) {
    txn_disposition=disposition;
}
void dolly_qa_endpoint_park(int status) {
    printf("EXECPARK code=%d\n",status);
    fflush(stdout);
    if(txn_resident)for(;;)Wait(SIGBREAKF_CTRL_F);
}
#endif

static int txn_destroy(void) {
    QaDevice *d=txn_device;
    if(!d)return 0;
    disconnect(&txn_keeper);
    txn_keeper=(Handle){0};
#ifdef DOLLY_QA_EXEC_MOUNTED
    if(txn_resident)return 1;
#endif
    Forbid();
    if(d->installed)RemDevice(&d->dev);
    const int withdrawn=!d->installed;
    Permit();
    if(!withdrawn) {
        /* Do not return into unloaded CLI vectors. This device is only
         * installed in intentionally disposable emulator profiles. */
        puts("Exec transaction QA still open; close this QA emulator.");
        for(;;)Wait(SIGBREAKF_CTRL_F);
    }
    const int closed=stop_worker(d);
    const ULONG bytes=d->dev.dd_Library.lib_NegSize+d->dev.dd_Library.lib_PosSize;
    FreeMem((char *)d-d->dev.dd_Library.lib_NegSize,bytes);
    txn_device=NULL;
    return closed;
}

int dolly_qa_endpoint_begin(const unsigned char *identity,uint64_t bytes,uint64_t at,
                            uint64_t len,uint64_t epoch) {
    if(txn_device || !identity || memcmp(identity,id,sizeof(id)) || bytes!=MOUNT_BYTES ||
       at!=FIRST || len!=MOUNT_LEN || epoch<1 || epoch>3) {
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
        printf("Host anchor QA endpoint binding refused: bytes=%lu first=%lu length=%lu epoch=%lu.\n",
               (ULONG)bytes,(ULONG)at,(ULONG)len,(ULONG)epoch);
#endif
        return 0;
    }
    txn_first=(ULONG)at;txn_size=(ULONG)bytes;txn_length=(ULONG)len;
    txn_device=install(NULL,txn_size,1,epoch);
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
    printf("Host anchor QA install: installed=%d worker-stage=%u rpc-stage=%u.\n",
           txn_device?txn_device->installed:0,txn_device?txn_device->worker_stage:0,
           dolly_qa_host_fence_stage());
#endif
    if(txn_device && txn_device->installed && connect(&txn_keeper,0) &&
       denied_dos_access() &&
#ifdef DOLLY_QA_EXEC_MOUNTED
       mount_fixture(txn_device,epoch) &&
#endif
#ifdef DOLLY_QA_EXEC_FENCE
       ((epoch==1u)==!txn_device->gate.fenced) &&
       (!txn_device->gate.fenced || dolly_qa_endpoint_compete()) &&
#endif
       command(&txn_keeper,QA_CLAIM,txn_first,txn_length,NULL,0)==0) {
#ifdef DOLLY_QA_EXEC_FENCE
        printf("Fence at boot: epoch=%lu active=%u; pre-claim checks passed.\n",
               (ULONG)epoch,txn_device->gate.fenced);
#endif
        return 1;
    }
    (void)txn_destroy();
    return 0;
}

#ifdef DOLLY_QA_EXEC_FENCE
int dolly_qa_endpoint_arm(void) {
    return txn_keeper.opened && command(&txn_keeper,QA_ARM,0,0,NULL,0)==0;
}
int dolly_qa_endpoint_terminal_boot(const void *sector,size_t len) {
    if(!sector || len!=BS)return 0;
    memcpy(terminal_boot,sector,BS);
    return terminal_expected=1;
}
#endif
int dolly_qa_endpoint_live(void) {
    return txn_keeper.opened && command(&txn_keeper,QA_PROBE,0,0,NULL,0)==0;
}
int dolly_qa_endpoint_read(uint64_t at,void *buf,size_t len) {
    return txn_keeper.opened && buf && at<txn_size && len==BS &&
           command(&txn_keeper,QA_READ,(ULONG)at,BS,buf,0)==0 && txn_keeper.io->io_Actual==BS;
}
int dolly_qa_endpoint_write(uint64_t at,const void *buf,size_t len) {
    return txn_keeper.opened && buf && at<txn_size && len==BS &&
           command(&txn_keeper,QA_WRITE,(ULONG)at,BS,(void *)buf,0)==0 && txn_keeper.io->io_Actual==BS;
}
int dolly_qa_endpoint_flush(void) {
    return txn_keeper.opened && command(&txn_keeper,QA_FLUSH,0,0,NULL,0)==0;
}

static LONG txn_rival(void) {
    struct Process *p=(struct Process *)FindTask(NULL);
    p->pr_WindowPtr=(APTR)-1;
    Handle h={0};
    unsigned char sector[2*BS]={0};
    const ULONG sibling=txn_first+txn_length;
    txn_competed=&p->pr_Task!=txn_device->maintenance_task &&
                 denied_dos_access() && connect(&h,0) &&
                 command(&h,QA_PROBE,0,0,NULL,0)==IOERR_NOCMD &&
                 command(&h,CMD_READ,txn_first,BS,sector,0)==IOERR_UNITBUSY &&
                 command(&h,CMD_WRITE,txn_first,BS,sector,0)==IOERR_UNITBUSY &&
                 command(&h,CMD_WRITE,txn_first-BS,2*BS,sector,1)==IOERR_UNITBUSY &&
                 command(&h,CMD_WRITE,sibling,BS,sector,0)==IOERR_UNITBUSY &&
                 command(&h,CMD_UPDATE,0,0,NULL,0)==IOERR_UNITBUSY &&
                 command(&h,TD_FORMAT,sibling,BS,sector,0)==IOERR_NOCMD &&
                 command(&h,QA_RELEASE,0,0,NULL,0)==IOERR_NOCMD &&
                 command(&h,CMD_READ,sibling,BS,sector,1)==0 && h.io->io_Actual==BS;
    disconnect(&h);
    Forbid();
    Signal(txn_device->maintenance_task,1ul<<txn_done);
    return 0;
}
int dolly_qa_endpoint_compete(void) {
    if(!txn_keeper.opened)return 0;
    txn_done=AllocSignal(-1);
    if(txn_done<0)return 0;
    txn_competed=0;
    if(CreateNewProcTags(NP_Entry,(ULONG)txn_rival,NP_Name,(ULONG)"Dolly private Exec rival",
                         NP_StackSize,8192,TAG_DONE))Wait(1ul<<txn_done);
    FreeSignal(txn_done);
#ifdef DOLLY_QA_EXEC_MOUNTED
    if(txn_competed)txn_competed=txn_inhibit && !accessible(target_dos,&mount_open_error) &&
                                accessible(sibling_dos,&sibling_error);
#endif
    return txn_competed;
}
int dolly_qa_endpoint_end(void) {
    unsigned char sector[BS]={0};
    if(!txn_keeper.opened)return 0;
#ifdef DOLLY_QA_EXEC_FENCE
    int released=0;
    if(txn_disposition<0) {
        released=command(&txn_keeper,QA_PARK,0,0,NULL,0)==0 && dolly_qa_endpoint_compete();
        printf("Fence after park: rivals blocked=%d\n",released);
    } else if(txn_disposition>0 && terminal_expected)
        released=command(&txn_keeper,QA_FINISH,0,BS,terminal_boot,0)==0;
    /* Any unverified exit revokes the owner at Close and retains the fence. */
#else
    const int released=command(&txn_keeper,QA_RELEASE,0,0,NULL,0)==0;
#endif
    const int late_refused=released &&
        command(&txn_keeper,QA_WRITE,txn_first,BS,sector,1)==IOERR_UNITBUSY;
#ifdef DOLLY_QA_EXEC_MOUNTED
    const int mounted_ok=released && late_refused && check_mounted_finish();
#else
    const int mounted_ok=1;
#endif
    const int closed=txn_destroy();
    return released && late_refused && closed && mounted_ok;
}
#endif
