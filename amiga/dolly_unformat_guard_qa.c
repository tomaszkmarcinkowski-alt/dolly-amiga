/* Private emulator harness; no production write authority.
 * E modes only use one explicitly provisioned disposable WinUAE copy.
 * The separate stock target requires a marker and exact expected prestate
 * before writing. It must not be used with physical device pass-through. */
#include "dolly_unformat_reference_txn.h"
#include "dolly_maintenance_endpoint_qa.h"
#include "dolly_unformat_selective_txn.h"
#include "dolly_amiga_physical_catalog.h"
#include "dolly_unformat_resume_iff.h"
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <intuition/intuition.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct IntuitionBase *IntuitionBase;
struct Library *AslBase;

enum { BS=512, LIMIT=512*1024, PATH_CAP=256 };
typedef struct Blob { unsigned char *buf; size_t len; } Blob;
typedef struct QA {
    Blob disk,ref,receipt;
    unsigned writes;
    int ask_stop,asked,ffs,endpoint,batch;
    int loss_at, loss_mode, injected, owns_inhibit, lost;
    DollyPhysicalEntry unit;
    DollyMountedVolume selected;
    DollyMountList snapshots;
} QA;
static const unsigned char identity[32]="Dolly private DURF WinUAE QA v1";
static const DollyVetLayout ffs_ref={0,128u*BS,BS,2,UINT32_C(0x444f5301)};
static const char work[]="DURFTEST:", export_dir[]="DURFSAVE:";

static int load(const char *path,Blob *b) {
    FILE *f=fopen(path,"rb");
    if(!f)return 0;
    long len=-1;
    if(!fseek(f,0,SEEK_END))len=ftell(f);
    if(len>0 && len<=LIMIT && !fseek(f,0,SEEK_SET)) {
        b->buf=malloc((size_t)len);
        if(b->buf && fread(b->buf,1,(size_t)len,f)==(size_t)len)b->len=(size_t)len;
    }
    const int ok=fclose(f)==0 && b->len!=0;
    if(!ok){free(b->buf);*b=(Blob){0};}
    return ok;
}
static int save_new(const char *path,const Blob *b) {
    BPTR exists=Lock(path,ACCESS_READ);
    if(exists){UnLock(exists);return 0;}
    if(IoErr()!=ERROR_OBJECT_NOT_FOUND)return 0;
    BPTR f=Open(path,MODE_NEWFILE);
    if(!f)return 0;
    const int written=Write(f,b->buf,(LONG)b->len)==(LONG)b->len && Flush(f);
    const int closed=Close(f)!=0;
    Blob check={0};
    const int ok=written && closed && load(path,&check) && check.len==b->len &&
                 !memcmp(check.buf,b->buf,b->len);
    free(check.buf);
    return ok;
}
static int working_path(const char *name,char path[PATH_CAP]) {
    strcpy(path,work);
    return AddPart(path,name,PATH_CAP)!=0;
}
/* Component under test: the AmigaDOS filesystem guard, not a raw
 * exclusive-open claim. Each actual write below is still confined to RAM. */
static int snapshot(QA *q,int want_volume) {
    DollyMountList *s=&q->snapshots;
    if(!dolly_amiga_mounted_extents(&q->unit,16u*BS,128u*BS,1,s) || s->count!=1)
        return 0;
    const DollyMountedVolume *m=&s->entries[0];
    const DollyMountedVolume *p=&q->selected;
    return m->entry==p->entry && m->handler==p->handler && m->handler &&
           !strcasecmp(m->device,p->device) && m->start==p->start && m->length==p->length &&
           m->block_bytes==p->block_bytes && m->dos_type==p->dos_type &&
           (want_volume?m->volume[0] && !strcmp(m->volume,p->volume):!m->volume[0]);
}
static int acquire_inhibit(QA *q) {
    DollyDosFsGeometry fs;
    uint64_t start,len;
    ULONG block;
    if(!dolly_logical_extent_fs("QAOFF:",&q->unit,&start,&len,&block,NULL,&fs) ||
       strcasecmp(q->unit.driver,"uaehf.device") || start!=16u*BS || len!=128u*BS ||
       block!=BS || fs.dos_type!=ffs_ref.dos_type ||
       !dolly_amiga_mounted_extents(&q->unit,start,len,1,&q->snapshots) ||
       q->snapshots.count!=1)return 0;
    q->selected=q->snapshots.entries[0];
    if(strcasecmp(q->selected.device,"QAOFF:") || q->selected.start!=start ||
       q->selected.length!=len || !snapshot(q,1) ||
       !dolly_amiga_inhibit_mount(&q->selected,1))return 0;
    q->owns_inhibit=1;
    return snapshot(q,0);
}
static int io_guard(QA *q) {
    if(!q->disk.buf && !q->endpoint)return 0;
#ifdef DOLLY_QA_EXEC_TRANSACTION
    if(q->endpoint && !dolly_qa_endpoint_live())return 0;
#endif
    if(!q->loss_mode)return 1;
    if(!q->owns_inhibit || q->lost || !snapshot(q,0)) {
        q->lost=1;
        return 0;
    }
    return 1;
}
static void inject_loss(QA *q) {
    /* Only the disposable read-only shadow device is affected. */
    if(q->owns_inhibit && dolly_amiga_inhibit_mount(&q->selected,0)) {
        BPTR file=Open("QAOFF:DIR/AN",MODE_OLDFILE);
        if(file)Close(file);
        q->injected=file!=0 && snapshot(q,1);
        /* Keep the token marked owned in the simulation. The next guard
         * check must independently detect that its volume reappeared. */
    }
}
static int exclusive(void *ctx,const unsigned char id[32],uint64_t size) {
    const QA *q=ctx;
    /* This is private fixture authority only, not a physical interlock. */
#ifdef DOLLY_QA_EXEC_TRANSACTION
    if(q->endpoint && !dolly_qa_endpoint_live())return 0;
#endif
    return (q->disk.buf || q->endpoint) && size==q->disk.len && !memcmp(id,identity,sizeof(identity));
}
static int memory_ok(void *ctx) {return io_guard(ctx);}
static int flush_ok(void *ctx) {
    QA *q=ctx;
    return io_guard(q) && (!q->endpoint || dolly_qa_endpoint_flush());
}
static int sector_read(void *ctx,uint64_t at,void *out,size_t len) {
    QA *q=ctx;
    if(!io_guard(q) || at>q->disk.len || len>q->disk.len-at || at%BS || len!=BS)return 0;
    if(q->endpoint)return dolly_qa_endpoint_read(at,out,len);
    memcpy(out,q->disk.buf+(size_t)at,len);
    return 1;
}
static int sector_write(void *ctx,uint64_t at,const void *in,size_t len) {
    QA *q=ctx;
    if(!io_guard(q) || at>q->disk.len || len>q->disk.len-at || at%BS || len!=BS)return 0;
    if(q->endpoint) {
        if(!dolly_qa_endpoint_write(at,in,len))return 0;
    } else memcpy(q->disk.buf+(size_t)at,in,len);
    ++q->writes;
    if(q->loss_mode && q->loss_at>0 && q->writes==(unsigned)q->loss_at)inject_loss(q);
    return 1;
}
static DollyBlockReadResult reference_read(void *ctx,uint64_t at,void *out,size_t len) {
    const QA *q=ctx;
    if(at>q->ref.len || len>q->ref.len-at)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy(out,q->ref.buf+(size_t)at,len);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,len};
}
static void leave_open(void *ctx) {(void)ctx;}
static int receipt_matches(const QA *q,const void *in,size_t len) {
    /* Exact fixture approval is provisioned separately by this QA's PLAN
     * step. This models a receipt; it is not a storage authentication API. */
    return len==q->receipt.len && !memcmp(in,q->receipt.buf,len);
}
static int match_receipt(void *ctx,DollyUnformatReferenceDurability mode,const void *in,size_t len) {
    (void)mode;return receipt_matches(ctx,in,len);
}
static int match_ffs_receipt(void *ctx,DollyUnformatSelectiveDurability mode,const void *in,size_t len) {
    QA *q=ctx;
    const int ok=receipt_matches(q,in,len);
    if(ok && q->loss_mode && !q->loss_at && mode==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED)
        inject_loss(q);
#ifdef DOLLY_QA_EXEC_FENCE
    if(ok && q->endpoint && mode==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED)
        return dolly_qa_endpoint_arm();
#endif
    return ok;
}
static LONG question(const char *message,const char *buttons) {
    struct EasyStruct e={sizeof(e),0,(STRPTR)"Dolly Unformat - private QA",
                         (STRPTR)message,(STRPTR)buttons};
    return EasyRequestArgs(NULL,&e,NULL,NULL);
}
static int stop_poll(void *ctx,DollyVetStage stage,uint64_t offset) {
    QA *q=ctx;
    (void)stage;(void)offset;
    if(!q->ask_stop || q->writes<(q->ffs?3u:2u) || q->asked)return 1;
    q->asked=1;
    if(q->batch)return 0;
    return question("The test copy is marked ABRT.\nStop after the first patch?","Continue|Stop")==1;
}
static int export_iff(const Blob *iff) {
    if(question("Unformat stopped. The test image remains marked ABRT.\nSave an IFF file for resuming?","Yes|No")!=1)
        return 0;
    struct FileRequester *f=AllocAslRequestTags(ASL_FileRequest,TAG_DONE);
    if(!f)return -1;
    int result=0;
    if(AslRequestTags(f,ASLFR_TitleText,(ULONG)"Save restore file",
                       ASLFR_InitialDrawer,(ULONG)export_dir,
                       ASLFR_InitialFile,(ULONG)"resume.iff",
                       ASLFR_DoSaveMode,TRUE,TAG_DONE)) {
        char path[PATH_CAP];
        BPTR selected=Lock(f->fr_Drawer,ACCESS_READ),expected=Lock(export_dir,ACCESS_READ);
        result=-1;
        if(selected && expected && SameLock(selected,expected)==LOCK_SAME &&
           f->fr_File && *f->fr_File && !strchr((const char *)f->fr_File,':') && !strchr((const char *)f->fr_File,'/')) {
            strcpy(path,export_dir);
            if(AddPart(path,f->fr_File,PATH_CAP) && save_new(path,iff))result=1;
        }
        if(selected)UnLock(selected);
        if(expected)UnLock(expected);
    }
    FreeAslRequest(f);
    return result;
}
static int prepare(QA *q,const DollyUnformatReferenceOffline *off,DollyBlockSource *ref,Blob *iff) {
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j));
    if(!j)return 0;
    Blob txn={0};
    int ok=0;
    if(dolly_unformat_reference_prepare(off,q->disk.len,identity,1u,ref,NULL,j)!=DOLLY_UNFORMAT_REFERENCE_READY)
        goto done;
    txn.len=dolly_unformat_reference_journal_size(j);
    txn.buf=malloc(txn.len);
    if(!txn.buf || !dolly_unformat_reference_journal_encode(j,txn.buf,txn.len))goto done;
    unsigned char p[BS];
    if(!sector_read(q,j->layout.start,p,BS))goto done;
    const uint32_t type=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    const DollyUnformatResumeIff v={j->layout.start,j->layout.length,type,DOLLY_UNFORMAT_RESUME_DUR1,
        p,q->ref.buf+(size_t)j->layout.start,txn.buf,txn.len};
    iff->len=dolly_unformat_resume_iff_size(&v);
    iff->buf=malloc(iff->len);
    ok=iff->buf && dolly_unformat_resume_iff_encode(&v,iff->buf,iff->len);
done:
    free(txn.buf);free(j);
    return ok;
}
static int prepare_ffs(QA *q,const DollyVetSectorIO *io,DollyBlockSource *ref,Blob *iff) {
    /* Known synthetic QA fixture: one file selected by exact header #67.
     * The real UI selection and physical adapter are not linked here. */
    const DollyUnformatFfsSelectedHeader keep={67u,q->ref.buf+67u*BS};
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    if(!j)return 0;
    int ok=0;
    Blob txn={0};
    if(dolly_unformat_selective_prepare(io,q->disk.len,identity,1u,ref,&ffs_ref,&keep,1u,NULL,j)
        !=DOLLY_UNFORMAT_FFS_READY)goto done;
    txn.len=dolly_unformat_selective_journal_size(j);
    txn.buf=malloc(txn.len);
    if(!txn.buf || !dolly_unformat_selective_journal_encode(j,txn.buf,txn.len))goto done;
    unsigned char p[BS];
    if(!sector_read(q,j->target.start,p,BS))goto done;
    const DollyUnformatResumeIff view={j->target.start,j->target.length,ffs_ref.dos_type,
        DOLLY_UNFORMAT_RESUME_DUF1,p,p,txn.buf,txn.len};
    iff->len=dolly_unformat_resume_iff_size(&view);
    iff->buf=malloc(iff->len);
    ok=iff->buf && dolly_unformat_resume_iff_encode(&view,iff->buf,iff->len);
done:
    free(txn.buf);free(j);
    return ok;
}
static int matches_disk(QA *q,const Blob *expected) {
    unsigned char sector[BS];
    if(!expected->buf || expected->len!=q->disk.len)return 0;
    for(size_t at=0;at<expected->len;at+=BS)
        if(!sector_read(q,at,sector,BS) || memcmp(sector,expected->buf+at,BS))return 0;
    return 1;
}
static int separate_controller_volume(void) {
    /* Inputs, immutable fixture approval, export and controller backing
     * are separate WinUAE directory volumes, not partitions of the image. */
    const char *names[]={work,export_dir,"QACTRL:","QAAPP:",
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
                        "QAHOST:"
#elif defined(DOLLY_QA_EXEC_FENCE)
                        "QAFENCE:"
#endif
    };
    BPTR locks[sizeof(names)/sizeof(*names)]={0};
    int ok=1;
    for(size_t i=0;i<sizeof(locks)/sizeof(*locks) && ok;++i) {
        locks[i]=Lock(names[i],SHARED_LOCK);
        if(!locks[i])ok=0;
        for(size_t j=0;j<i && ok;++j)
            if(SameLock(locks[i],locks[j])!=LOCK_DIFFERENT)ok=0;
    }
    for(size_t i=0;i<sizeof(locks)/sizeof(*locks);++i)if(locks[i])UnLock(locks[i]);
    return ok;
}
#ifdef DOLLY_QA_STOCK_TRANSACTION
int dolly_qa_stock_competitor(void);
int dolly_qa_stock_cache_report(const char *);
#endif
int main(int argc,char **argv) {
#ifdef DOLLY_QA_STOCK_TRANSACTION
    if(argc==3 && !strcmp(argv[1],"CACHECAP"))return dolly_qa_stock_cache_report(argv[2]);
#endif
    if(argc<2 || argc>3 || (argc==3 && strcmp(argv[2],"FFS")))return 20;
    const int batch=!strcmp(argv[1],"EBATCH");
#ifdef DOLLY_QA_STOCK_TRANSACTION
    const int competitor=!strcmp(argv[1],"BUSY");
    const int inspect=!strcmp(argv[1],"CHECK");
#else
    const int competitor=0,inspect=0;
#endif
#ifdef DOLLY_QA_EXEC_FENCE
    const int seal=!strcmp(argv[1],"ESEAL"),park_terminal=!strcmp(argv[1],"EPARK");
#else
    const int seal=0,park_terminal=0;
#endif
    const int endpoint=competitor || batch || seal || park_terminal ||
        !strcmp(argv[1],"ESTOP") || !strcmp(argv[1],"ERESUME") || !strcmp(argv[1],"EUNDO");
    const int undo=!strcmp(argv[1],"EUNDO");
#ifdef DOLLY_QA_EXEC_MOUNTED
    if(argc!=3 || !endpoint || !(batch || undo || seal || park_terminal || !strcmp(argv[1],"ERESUME")))return 20;
    ((struct Process *)FindTask(NULL))->pr_WindowPtr=(APTR)-1;
#endif
    const int plan=!strcmp(argv[1],"PLAN"),stop=!strcmp(argv[1],"STOP") || batch || !strcmp(argv[1],"ESTOP");
    const int loss0=!strcmp(argv[1],"LOSS0"),loss3=!strcmp(argv[1],"LOSS3");
    const int loss=loss0||loss3;
#ifdef DOLLY_QA_STOCK_TRANSACTION
    if(argc!=3 || (!plan && !endpoint && !inspect))return 20;
#endif
    if(!plan && !stop && !loss && !endpoint && !inspect && strcmp(argv[1],"RESUME"))return 20;
    if(loss && argc!=3)return 20;
    QA q={.ffs=argc==3,.batch=batch};
    Blob iff={0},expected={0};
    DollyBlockSource *ref=NULL;
    char path[PATH_CAP];
    int rc=20,eligible=0;
    BPTR w=Lock(work,ACCESS_READ),e=Lock(export_dir,ACCESS_READ);
    const int separate=w && e && SameLock(w,e)==LOCK_DIFFERENT;
    if(w)UnLock(w);
    if(e)UnLock(e);
    if(!separate || !working_path(endpoint || stop || plan || loss?"quick.hdf":"stopped.hdf",path) ||
       !load(path,&q.disk) || !working_path("reference.hdf",path) || !load(path,&q.ref) ||
       (q.ffs?q.ref.len!=ffs_ref.length:q.disk.len!=q.ref.len) ||
       dolly_block_open_backend(q.ref.len,reference_read,leave_open,&q,&ref)!=DOLLY_BLOCK_OK)
        goto done;
    const DollyUnformatReferenceOffline off={{&q,memory_ok,flush_ok,sector_read,sector_write},exclusive,NULL};
    if(plan) {
        if((q.ffs?prepare_ffs(&q,&off.sector,ref,&iff):prepare(&q,&off,ref,&iff)) && working_path("approved.iff",path) && save_new(path,&iff)) {
            puts("PLAN: fixture approval stored; no writes to the image.");rc=0;
        }
        goto done;
    }
    if(inspect) {
        /* Cold inspection of an HDF copy: cannot acquire or write a controller. */
        const DollyVetSectorIO reader={&q,memory_ok,NULL,sector_read,NULL};
        if(!separate_controller_volume() || !load("QAAPP:approved.iff",&q.receipt) ||
           !load("DURFSAVE:resume.iff",&iff))goto done;
        const DollyVetSectorResult result=dolly_unformat_selective_verify_restore(
            &reader,q.disk.len,identity,ref,&ffs_ref,iff.buf,iff.len,match_ffs_receipt,&q,NULL);
        if(result==DOLLY_VET_SECTOR_VERIFIED && !q.writes) {
            puts("CHECK: restore file, ABRT prefix and reference verified; no disk writes.");
            rc=0;
        }
        goto done;
    }
    if(endpoint) {
        DollyUnformatResumeIff approval={0};
        const int volumes=separate_controller_volume();
        const int approval_loaded=volumes && load("QAAPP:approved.iff",&q.receipt);
        const int decoded=approval_loaded &&
            dolly_unformat_resume_iff_decode(q.receipt.buf,q.receipt.len,&approval);
        const int engine_matches=decoded &&
            approval.engine==(q.ffs?DOLLY_UNFORMAT_RESUME_DUF1:DOLLY_UNFORMAT_RESUME_DUR1);
#ifdef DOLLY_QA_EXEC_HOST_ANCHOR
        printf("Host anchor QA preflight: distinct-volumes=%d approved-file=%d decoded=%d engine=%d.\n",
               volumes,approval_loaded,decoded,engine_matches);
#endif
        if(!engine_matches ||
           !dolly_qa_endpoint_begin(identity,q.disk.len,approval.start,approval.length,
                                    (stop || competitor)?1u:((undo || seal)?3u:2u)))goto done;
        q.endpoint=1;
#ifdef DOLLY_QA_STOCK_TRANSACTION
        if(competitor) {
            rc=dolly_qa_stock_competitor()?0:20;
            goto done;
        }
#endif
        if(!dolly_qa_endpoint_compete() || (stop && !matches_disk(&q,&q.disk)))goto done;
    } else if(!working_path("approved.iff",path) || !load(path,&q.receipt))goto done;
    if(loss) {
        if(!prepare_ffs(&q,&off.sector,ref,&iff))goto done;
        q.loss_mode=1;q.loss_at=loss3?3:0;
        if(!acquire_inhibit(&q))goto done;
    } else if(stop) {
        if(!batch) {
            IntuitionBase=(void *)OpenLibrary("intuition.library",39);
            AslBase=OpenLibrary("asl.library",39);
        }
        if((!batch && (!IntuitionBase || !AslBase)) ||
           !(q.ffs?prepare_ffs(&q,&off.sector,ref,&iff):prepare(&q,&off,ref,&iff)))goto done;
        q.ask_stop=1;
    } else if(!load("DURFSAVE:resume.iff",&iff) ||
              (q.ffs && !undo && (!working_path("expected.hdf",path) || !load(path,&expected))))goto done;
    const DollyVetHooks h={&q,stop_poll,NULL};
    const DollyVetSectorResult result=seal?dolly_unformat_selective_verify_terminal(&off.sector,
        q.disk.len,identity,ref,&ffs_ref,iff.buf,iff.len,DOLLY_UNFORMAT_SELECTIVE_RESUME,
        match_ffs_receipt,&q,&h):q.ffs?dolly_unformat_selective_execute_guarded(&off.sector,
        q.disk.len,identity,ref,&ffs_ref,iff.buf,iff.len,
        (stop || loss)?DOLLY_UNFORMAT_SELECTIVE_APPLY:(undo?DOLLY_UNFORMAT_SELECTIVE_UNDO:DOLLY_UNFORMAT_SELECTIVE_RESUME),
        match_ffs_receipt,&q,&h,&eligible):dolly_unformat_reference_execute_guarded(&off,q.disk.len,
        identity,ref,iff.buf,iff.len,stop?DOLLY_UNFORMAT_REFERENCE_APPLY:(undo?DOLLY_UNFORMAT_REFERENCE_UNDO:DOLLY_UNFORMAT_REFERENCE_RESUME),
        match_receipt,&q,&h,&eligible);
    const Blob *target=undo?&q.disk:(q.ffs?&expected:&q.ref);
    if(endpoint) {
        unsigned char boot[BS];
        DollyUnformatResumeIff packet={0};
        const int competed=dolly_qa_endpoint_compete();
        int verified=0;
        if(stop && eligible && result==DOLLY_VET_SECTOR_UNCERTAIN)
            verified=dolly_unformat_resume_iff_decode(iff.buf,iff.len,&packet) &&
                     sector_read(&q,packet.start,boot,BS) && !memcmp(boot,"ABRT",4);
        else if(!stop && !eligible && result==DOLLY_VET_SECTOR_VERIFIED)
            verified=(!seal || !q.writes) && matches_disk(&q,target);
#ifdef DOLLY_QA_EXEC_MOUNTED
#ifdef DOLLY_QA_EXEC_FENCE
        if(verified && !stop)verified=dolly_unformat_resume_iff_decode(iff.buf,iff.len,&packet) &&
                                    dolly_qa_endpoint_terminal_boot(packet.final_sector,BS);
#endif
        dolly_qa_endpoint_disposition(competed && verified?((stop || park_terminal)?-1:(undo?2:1)):0);
#endif
        const int closed=dolly_qa_endpoint_end();
        q.endpoint=0;
        if(competed && verified && closed) {
            const int saved=stop?(batch?save_new("DURFSAVE:resume.iff",&iff):export_iff(&iff)):0;
#ifdef DOLLY_QA_STOCK_TRANSACTION
            printf("STOCK %s: offline=1 closed=1 writes=%u submitted=%d.\n",argv[1],q.writes,saved);
#else
            printf("ENDPOINT %s: isolated=1 closed=1 writes=%u submitted=%d.\n",argv[1],q.writes,saved);
#endif
            rc=saved>=0 && (!batch || saved==1)?0:20;
        } else printf("ENDPOINT result=%d offer=%d isolated=%d verified=%d closed=%d writes=%u\n",
                      (int)result,eligible,competed,verified,closed,q.writes);
        goto done;
    }
    if(loss) {
        const DollyVetSectorResult want=loss3?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
        /* The host verifies the exact extent, not just the write counter. */
        const unsigned char *boot=q.disk.buf+16u*BS;
        if(q.injected && q.lost && !eligible && result==want &&
           q.writes==(unsigned)q.loss_at && !memcmp(boot,loss3?"ABRT":"DOS\1",4) &&
           (!loss3 || (working_path("loss3.hdf",path) && save_new(path,&q.disk)))) {
            printf("LOSS%d: filesystem remounted; stopped at %u writes with no resume offer.\n",q.loss_at,q.writes);
            rc=0;
        }
    } else if(stop && eligible && result==DOLLY_VET_SECTOR_UNCERTAIN &&
       working_path("stopped.hdf",path) && save_new(path,&q.disk)) {
        const int saved=export_iff(&iff);
        printf("STOP: image copy saved; IFF export = %d.\n",saved);
        rc=saved>=0?0:20;
    } else if(!stop && !eligible && result==DOLLY_VET_SECTOR_VERIFIED &&
              q.disk.len==target->len && !memcmp(q.disk.buf,target->buf,q.disk.len) &&
              working_path("resumed.hdf",path) && save_new(path,&q.disk)) {
        puts("RESUME: verified byte-identical to reference.");rc=0;
    }
done:
    if(q.endpoint)(void)dolly_qa_endpoint_end();
    /* Loss injection released the disposable inhibit already; no second
     * release. An ordinary failed test relinquishes only its own inhibit. */
    if(q.owns_inhibit && !q.injected)(void)dolly_amiga_inhibit_mount(&q.selected,0);
    if(AslBase)CloseLibrary(AslBase);
    if(IntuitionBase)CloseLibrary((struct Library *)IntuitionBase);
    if(ref)dolly_block_close(ref);
    free(expected.buf);free(iff.buf);free(q.disk.buf);free(q.ref.buf);free(q.receipt.buf);
    if(rc)puts("QA refused or failed; do not treat any new output as verified.");
#ifdef DOLLY_QA_EXEC_MOUNTED
    dolly_qa_endpoint_park(rc);
#endif
    return rc;
}
