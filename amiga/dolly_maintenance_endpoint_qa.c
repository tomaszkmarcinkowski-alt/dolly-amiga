/* Private AmigaOS QA, not an installed Exec device. All traffic to the
 * scratch backing file goes through one Exec message-port worker.
 * No raw devices, arbitrary paths or production authority. */
#include "dolly_maintenance_lease.h"
#include "dolly_maintenance_endpoint_qa.h"
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/ports.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

enum { BS=512, FIRST=16*BS, LEN=8*BS, END=FIRST+LEN, BYTES=32*BS, EPOCH=1 };
enum { READ, WRITE, FLUSH, ACQUIRE, RELEASE, QUIT, LEASE=0x100 };
#ifndef DOLLY_QA_TRANSACTION_ENDPOINT
static const char file[]="QACTRL:controller-qa.hdf";
static const unsigned char id[32]="Private WinUAE controller only";
#endif
typedef struct Request {
    struct Message msg;
    ULONG op,at,len;
    int success;
    unsigned char data[2*BS];
} Request;

static struct MsgPort *inbox;
static struct Task *owner;
static struct Task *client;
static BYTE ready,worker_done,client_done;
static int endpoint_ready,client_pass,worker_pass;
static DollyMaintenanceLease gate;
static BPTR backing;
static unsigned writes;
#ifdef DOLLY_QA_TRANSACTION_ENDPOINT
static ULONG scope_first, scope_len, fixture_bytes;
static uint64_t epoch;
static unsigned char fixture_id[32];
static struct MsgPort *qa_reply;
static const char scratch_path[]="QACTRL:transaction.hdf";
#else
#define scope_first FIRST
#define scope_len LEN
#define fixture_bytes BYTES
#define epoch EPOCH
#define fixture_id id
#endif

static void complete(BYTE bit) {
    /* Don't wake the console before the new process can leave its entry. */
    Forbid();
    Signal(owner,1ul<<bit);
}
#ifndef DOLLY_QA_TRANSACTION_ENDPOINT
static int get_byte_ok(const Request *r,unsigned char value) {
    for(ULONG i=0;i<r->len;++i)if(r->data[i]!=value)return 0;
    return 1;
}
#endif
static int backing_io(void *data,DollyMaintenanceOp op,uint64_t at,uint64_t n,void *buf) {
    (void)data;
    if(op==DOLLY_MAINTENANCE_FLUSH)return Flush(backing)!=0;
    if(Seek(backing,(LONG)at,OFFSET_BEGINNING)<0)return 0;
    if(op==DOLLY_MAINTENANCE_READ)return Read(backing,buf,(LONG)n)==(LONG)n;
    ++writes;
    return Write(backing,buf,(LONG)n)==(LONG)n;
}
static int initialize(void) {
#ifdef DOLLY_QA_TRANSACTION_ENDPOINT
    /* Open an existing explicitly provisioned disposable file, never
     * implicitly create one, mount it, or accept a caller-supplied path. */
    BPTR l=Lock(scratch_path,SHARED_LOCK);
    if(!l)return 0;
    UnLock(l);
    backing=Open(scratch_path,MODE_READWRITE);
    if(!backing || Seek(backing,0,OFFSET_END)<0 ||
       Seek(backing,0,OFFSET_BEGINNING)!=(LONG)fixture_bytes)return 0;
    return dolly_maintenance_init(&gate,fixture_id,fixture_bytes,BS,epoch,backing_io,NULL);
#else
    unsigned char block[BS];
    /* Use an empty, dedicated RAM or WinUAE QA directory. Refuse an
     * existing file before MODE_NEWFILE. */
    BPTR existing=Lock(file,SHARED_LOCK);
    if(existing){UnLock(existing);return 0;}
    if(IoErr()!=ERROR_OBJECT_NOT_FOUND)return 0;
    backing=Open(file,MODE_NEWFILE);
    if(!backing)return 0;
    for(unsigned n=0;n<BYTES;n+=BS) {
        memset(block,n>=END?0x57:0,BS);
        if(Write(backing,block,BS)!=BS)return 0;
    }
    const int flushed=Flush(backing)!=0;
    const int closed=Close(backing)!=0;
    backing=0;
    if(!flushed || !closed)return 0;
    backing=Open(file,MODE_READWRITE);
    if(!backing)return 0;
    return dolly_maintenance_init(&gate,id,BYTES,BS,EPOCH,backing_io,NULL);
#endif
}
static LONG worker(void) {
    struct Process *process=(struct Process *)FindTask(NULL);
    process->pr_WindowPtr=(APTR)-1;
    inbox=CreateMsgPort();
    endpoint_ready=inbox && initialize();
    Signal(owner,1ul<<ready);
    if(endpoint_ready) {
        int done=0;
        while(!done) {
            WaitPort(inbox);
            Request *r=(Request *)GetMsg(inbox);
            if(!r)continue;
            const struct Task *sender=r->msg.mn_ReplyPort->mp_SigTask;
            const int from_owner=sender==owner;
            const uint64_t cookie=from_owner?2u:1u;
            r->success=0;
            /* No ioctl/direct/format fallback. Unknown commands never
             * reach the backing file; ordinary commands use one path. */
            if(r->op==QUIT && from_owner)done=r->success=1;
            else if(r->op==ACQUIRE && from_owner && r->at==scope_first && r->len==scope_len)
                r->success=dolly_maintenance_acquire_stable_disk(&gate,2,epoch,fixture_id,fixture_bytes,scope_first,scope_len);
            else if(r->op==RELEASE && from_owner)
                r->success=dolly_maintenance_release(&gate,2,epoch);
            else {
                const unsigned op=r->op&~LEASE;
                const int lease=(r->op&LEASE)!=0;
                if((from_owner || (sender==client && !lease)) && op<=FLUSH && r->len<=sizeof(r->data))
                    r->success=dolly_maintenance_dispatch(&gate,cookie,epoch,lease,
                         (DollyMaintenanceOp)op,r->at,r->len,op==FLUSH?NULL:r->data);
            }
            ReplyMsg(&r->msg);
        }
    }
    worker_pass=backing && Close(backing);
    backing=0;
    if(inbox)DeleteMsgPort(inbox);
    inbox=NULL;
    complete(worker_done);
    return 0;
}
static int send(struct MsgPort *reply,Request *r,ULONG op,ULONG at,ULONG len) {
    r->msg.mn_ReplyPort=reply;r->msg.mn_Length=sizeof(*r);
    r->op=op;r->at=at;r->len=len;r->success=0;
    PutMsg(inbox,&r->msg);
    WaitPort(reply);
    return GetMsg(reply)==&r->msg && r->success;
}
static LONG competitor(void) {
    client=FindTask(NULL);
    Request r={0};
    struct MsgPort *reply=CreateMsgPort();
    if(reply) {
#ifdef DOLLY_QA_TRANSACTION_ENDPOINT
        const ULONG next=scope_first+scope_len;
        client_pass=!send(reply,&r,ACQUIRE,scope_first,scope_len) &&
                    !send(reply,&r,LEASE|WRITE,scope_first,BS) &&
                    !send(reply,&r,WRITE,scope_first,BS) &&
                    !send(reply,&r,WRITE,scope_first-BS,2*BS) &&
                    !send(reply,&r,WRITE,next,BS) &&
                    !send(reply,&r,READ,scope_first,BS) &&
                    !send(reply,&r,RELEASE,0,0) &&
                    !send(reply,&r,FLUSH,0,0) &&
                    !send(reply,&r,99,next,BS) &&
                    send(reply,&r,READ,next,BS);
#else
        client_pass=!send(reply,&r,ACQUIRE,FIRST,LEN) &&
                    !send(reply,&r,LEASE|WRITE,FIRST,BS) &&
                    !send(reply,&r,WRITE,FIRST,BS) &&
                    !send(reply,&r,WRITE,FIRST-BS,2*BS) &&
                    !send(reply,&r,WRITE,END,BS) &&
                    !send(reply,&r,READ,FIRST,BS) &&
                    !send(reply,&r,RELEASE,0,0) &&
                    !send(reply,&r,FLUSH,0,0) &&
                    !send(reply,&r,99,END,BS) &&
                    send(reply,&r,READ,END,BS) && get_byte_ok(&r,0x57);
#endif
        DeleteMsgPort(reply);
    }
    complete(client_done);
    return 0;
}
#ifdef DOLLY_QA_TRANSACTION_ENDPOINT
static void free_signals(void) {
    if(qa_reply)DeleteMsgPort(qa_reply);
    qa_reply=NULL;
    if(ready>=0)FreeSignal(ready);
    if(worker_done>=0)FreeSignal(worker_done);
    if(client_done>=0)FreeSignal(client_done);
}
int dolly_qa_endpoint_begin(const unsigned char *id_bytes,uint64_t size,uint64_t start,
                            uint64_t length,uint64_t generation) {
    /* Bounded fixed-size sandbox: a preceding and a following sibling
     * sector are needed by the separate competitor. */
    if(qa_reply || !id_bytes || !generation || size>512u*1024 || start<BS ||
       start>=size || !length || length>=size-start ||
       size%BS || start%BS || length%BS)return 0;
    fixture_bytes=(ULONG)size;
    scope_first=(ULONG)start;
    scope_len=(ULONG)length;
    epoch=generation;
    memcpy(fixture_id,id_bytes,sizeof(fixture_id));
    owner=FindTask(NULL);
    ready=AllocSignal(-1);worker_done=AllocSignal(-1);client_done=AllocSignal(-1);
    qa_reply=CreateMsgPort();
    if(ready<0 || worker_done<0 || client_done<0 || !qa_reply ||
       !CreateNewProcTags(NP_Entry,(ULONG)worker,NP_Name,(ULONG)"Dolly private sector worker",
                         NP_StackSize,12288,TAG_DONE)){
        free_signals();
        return 0;
    }
    Wait(1ul<<ready);
    if(endpoint_ready){
        Request r={0};
        if(send(qa_reply,&r,ACQUIRE,scope_first,scope_len))return 1;
        (void)send(qa_reply,&r,QUIT,0,0);
    }
    Wait(1ul<<worker_done);
    free_signals();
    return 0;
}
int dolly_qa_endpoint_read(uint64_t at,void *buf,size_t len) {
    Request r={0};
    if(!qa_reply || !buf || at>=fixture_bytes || len!=BS ||
       !send(qa_reply,&r,LEASE|READ,(ULONG)at,BS))return 0;
    memcpy(buf,r.data,len);
    return 1;
}
int dolly_qa_endpoint_write(uint64_t at,const void *buf,size_t len) {
    Request r={0};
    if(!qa_reply || !buf || at>=fixture_bytes || len!=BS)return 0;
    memcpy(r.data,buf,len);
    return send(qa_reply,&r,LEASE|WRITE,(ULONG)at,BS);
}
int dolly_qa_endpoint_flush(void) {
    Request r={0};
    return qa_reply && send(qa_reply,&r,LEASE|FLUSH,0,0);
}
int dolly_qa_endpoint_compete(void) {
    client_pass=0;
    if(!qa_reply || !CreateNewProcTags(NP_Entry,(ULONG)competitor,
       NP_Name,(ULONG)"Dolly competing QA client",NP_StackSize,8192,TAG_DONE))return 0;
    Wait(1ul<<client_done);
    return client!=owner && client_pass;
}
int dolly_qa_endpoint_end(void) {
    Request r={0};
    if(!qa_reply)return 0;
    const int flushed=send(qa_reply,&r,RELEASE,0,0);
    const int stale_refused=!send(qa_reply,&r,LEASE|WRITE,scope_first,BS);
    const int quit=send(qa_reply,&r,QUIT,0,0);
    Wait(1ul<<worker_done);
    free_signals();
    return flushed && stale_refused && quit && worker_pass;
}
#else
int main(int argc,char **argv) {
    if(argc!=2 || strcmp(argv[1],"SCRATCH"))return 20;
    owner=FindTask(NULL);
    ready=AllocSignal(-1);worker_done=AllocSignal(-1);client_done=AllocSignal(-1);
    struct MsgPort *reply=CreateMsgPort();
    if(ready<0 || worker_done<0 || client_done<0 || !reply)goto fail;
    if(!CreateNewProcTags(NP_Entry,(ULONG)worker,NP_Name,(ULONG)"Dolly private sector worker",
                         NP_StackSize,12288,TAG_DONE))goto fail;
    Wait(1ul<<ready);
    int ok=0;
    if(endpoint_ready) {
        Request r={0};
        const int leased=send(reply,&r,ACQUIRE,FIRST,LEN);
        if(leased) {
            if(CreateNewProcTags(NP_Entry,(ULONG)competitor,NP_Name,(ULONG)"Dolly competing QA client",
                                 NP_StackSize,8192,TAG_DONE))Wait(1ul<<client_done);
            memset(r.data,0x5a,BS);
            ok=client_pass && !send(reply,&r,LEASE|WRITE,0,BS) &&
               send(reply,&r,LEASE|WRITE,FIRST,BS) &&
               send(reply,&r,LEASE|FLUSH,0,0) &&
               send(reply,&r,LEASE|READ,FIRST,BS) && get_byte_ok(&r,0x5a);
            const int released=send(reply,&r,RELEASE,0,0);
            ok=ok && released && !send(reply,&r,LEASE|WRITE,FIRST,BS) &&
               send(reply,&r,READ,FIRST,BS) && get_byte_ok(&r,0x5a);
        }
        if(!send(reply,&r,QUIT,0,0))ok=0;
    }
    Wait(1ul<<worker_done);
    printf("private endpoint: distinct process=%d isolated=%d writes=%u closed=%d\n",
           client!=NULL && client!=owner,client_pass,writes,worker_pass);
    if(ok && worker_pass && writes==1) {
        DeleteMsgPort(reply);
        FreeSignal(ready);FreeSignal(worker_done);FreeSignal(client_done);
        return 0;
    }
fail:
    if(reply)DeleteMsgPort(reply);
    if(ready>=0)FreeSignal(ready);
    if(worker_done>=0)FreeSignal(worker_done);
    if(client_done>=0)FreeSignal(client_done);
    puts("QA refused or failed.");
    return 20;
}
#endif
