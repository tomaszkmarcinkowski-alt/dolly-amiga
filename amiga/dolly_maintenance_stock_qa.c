/* Private adapter for a single disposable WinUAE disk image, with no
 * pass-through. Stock Exec devices do not grant an exclusive raw lease.
 * Never link this adapter into a shipping binary. */
#include "dolly_maintenance_endpoint_qa.h"
#include "dolly_amiga_partition_scan.h"
#include "dolly_disk_vet.h"
#include "dolly_amiga_physical_catalog.h"
#include "dolly_scsi_cache_report.h"
#include <exec/io.h>
#include <exec/memory.h>
#include <devices/scsidisk.h>
#include <dos/dosextens.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

enum { BS=512, FIRST=512, PART_SECTORS=128, MIN_DISK=768, MARKER=15 };
static const char marker[]="DOLLY-WINUAE-STOCK-TEST-ONLY-08b96e5a89";
static DollyScannedRdbDisk *session;
static DollyBlockSource *disk;
static DollyVetSectorIO io;
static uint64_t cap;
static char driver[32];
static int trace;

static DollyPhysicalEntry dev;
static DollyMountList mounts;
static DollyMountedVolume selected;
static int inhibited;

static int qa_inhibited(void) {
    return inhibited &&
        dolly_amiga_wait_mount_hidden(&dev,&selected,1,&mounts)==DOLLY_MOUNT_HIDDEN;
}

static int acquire_mounted_fixture(uint64_t phase) {
    LONG error=0;
    strcpy(dev.driver,driver);
    dev.unit=0;
    if(!dolly_amiga_mounted_extents(&dev,FIRST*BS,PART_SECTORS*BS,1,&mounts) ||
       mounts.count!=1 || (phase==1 ? !mounts.entries[0].volume[0] : mounts.entries[0].volume[0]!=0) ||
       mounts.entries[0].start!=FIRST*BS || mounts.entries[0].length!=PART_SECTORS*BS ||
       mounts.entries[0].block_bytes!=BS || mounts.entries[0].dos_type!=0x444f5301UL)
        return 0;
    selected=mounts.entries[0];
#ifdef DOLLY_QA_GUI_UNFORMAT
    if(phase!=2 || strcmp(driver,"scsi.device") || strcmp(selected.device,"1:"))return 0;
#endif
    printf("INHIBIT initial %s %s\n",selected.device,selected.volume[0]?selected.volume:"<none>");
    /* The named FFS fixture is already ABRT after a cold Resume boot.
     * Retain its exact handler/extent and compare publication to the expected
     * post-commit name. The complete ABRT input is verified before writes. */
    if(phase==2)strcpy(selected.volume,"CURRENT:");
    fflush(stdout);
    inhibited=dolly_amiga_inhibit_mount_ex(&selected,1,&error);
    const int hidden=inhibited &&
        dolly_amiga_wait_mount_hidden(&dev,&selected,101,&mounts)==DOLLY_MOUNT_HIDDEN;
    printf("INHIBIT acquired=%d hidden=%d error=%ld\n",inhibited,hidden,error);
    fflush(stdout);
    return hidden;
}

int dolly_qa_endpoint_live(void) {
    return session && io.idle && io.idle(io.context);
}

int dolly_qa_endpoint_end(void) {
    dolly_block_close(disk);disk=NULL;
    dolly_amiga_close_scanned_rdb_disk(session);session=NULL;
    io=(DollyVetSectorIO){0};
    cap=0;
    trace=0;
    if(!inhibited)return 1;
    struct Process *self=(struct Process *)FindTask(NULL);
    APTR previous=self->pr_WindowPtr;
    self->pr_WindowPtr=(APTR)-1;
    const int released=dolly_amiga_inhibit_mount(&selected,0);
    self->pr_WindowPtr=previous;
    inhibited=0;
    printf("INHIBIT released=%d\n",released);
    if(!released)return 0;
    const DollyMountPublication published=dolly_amiga_wait_mount_publication(&dev,&selected,21,&mounts);
    printf("INHIBIT publication=%d\n",(int)published);
    return 1;
}

int dolly_qa_endpoint_begin(const unsigned char *id,uint64_t size,
                            uint64_t start,uint64_t length,uint64_t phase) {
    (void)id;
    if(session || start!=FIRST*BS || length!=PART_SECTORS*BS ||
       size<MIN_DISK*BS || size>512u*1024u || phase<1 || phase>3)return 0;
    FILE *f=fopen("QAAPP:driver.txt","rb");
    if(!f)return 0;
    const size_t n=fread(driver,1,sizeof(driver)-1,f);
    const int more=fgetc(f)!=EOF,closed=fclose(f);
    if(more || closed || !n)return 0;
    driver[n]=0;
    driver[strcspn(driver,"\r\n")]=0;
    if(strcmp(driver,"scsi.device") && strcmp(driver,"a4091.device"))return 0;
    f=fopen("QAAPP:mounted","rb");
    const int mounted=f!=NULL;
    if(f && fclose(f))return 0;
#ifdef DOLLY_QA_GUI_UNFORMAT
    if(!mounted)return 0;
#endif
    if(mounted && (phase>2 || !acquire_mounted_fixture(phase))) {
        dolly_qa_endpoint_end();
        puts("STOCK refused: mounted fixture not verified.");
        return 0;
    }
    const char *why=mounted?
        dolly_qa_open_inhibited_vet_disk(driver,0,qa_inhibited,&session,&disk):
        dolly_amiga_open_scanned_vet_disk(driver,0,&session,&disk);
    if(why){printf("STOCK refused: %s\n",why);dolly_qa_endpoint_end();return 0;}
    cap=dolly_block_size(disk);
    dolly_amiga_scanned_vet_io(session,start,&io);
    f=fopen("QAAPP:prestate.hdf","rb");
    unsigned char want[BS],got[BS];
    int ok=f && cap==size && dolly_qa_endpoint_read(MARKER*BS,got,BS) &&
           memcmp(got,marker,sizeof(marker))==0;
    for(uint64_t at=0;ok && at<cap;at+=BS)
        ok=fread(want,1,BS,f)==BS && dolly_qa_endpoint_read(at,got,BS) &&
           memcmp(got,want,BS)==0;
    if(f) {
        if(fgetc(f)!=EOF || ferror(f))ok=0;
        if(fclose(f))ok=0;
    }
    printf("STOCK %s capacity=%lu prestate=%d\n",driver,(unsigned long)cap,ok);
    if(!ok)dolly_qa_endpoint_end();
    trace=ok;
    return ok;
}

int dolly_qa_endpoint_read(uint64_t at,void *out,size_t len) {
    if(!dolly_qa_endpoint_live() || len!=BS || at%BS || at>cap || len>cap-at)return 0;
    const DollyBlockReadResult r=dolly_block_read(disk,at,out,len);
    const int ok=r.status==DOLLY_BLOCK_OK && r.bytes_read==len;
    if(ok && trace && at>=FIRST*BS && at<(FIRST+PART_SECTORS)*BS)
        printf("ORDER R %lu %02x%02x%02x%02x\n",(unsigned long)(at/BS),
               ((unsigned char *)out)[0],((unsigned char *)out)[1],
               ((unsigned char *)out)[2],((unsigned char *)out)[3]);
    return ok;
}

int dolly_qa_endpoint_write(uint64_t at,const void *in,size_t len) {
    if(!dolly_qa_endpoint_live() || at<FIRST*BS || at>=(FIRST+PART_SECTORS)*BS ||
       len!=BS || at%BS)return 0;
    dolly_amiga_scanned_vet_io(session,at,&io);
    const int ok=io.write(io.context,at,in,len);
    if(ok && trace)
        printf("ORDER W %lu %02x%02x%02x%02x\n",(unsigned long)(at/BS),
               ((const unsigned char *)in)[0],((const unsigned char *)in)[1],
               ((const unsigned char *)in)[2],((const unsigned char *)in)[3]);
    return ok;
}

int dolly_qa_endpoint_flush(void) {
    /* CMD_UPDATE + exact readback in the existing write path. This tests
     * only a clean emulator close/reopen, not power-loss durability. */
    const int ok=dolly_qa_endpoint_live() && io.flush(io.context);
    if(trace)printf("ORDER F %d\n",ok);
    return ok;
}

int dolly_qa_endpoint_compete(void) {
    /* No driver interlock is claimed here; the presence of a second
     * ordinary opener is tested separately by dolly_qa_stock_competitor. */
    return dolly_qa_endpoint_live();
}

int dolly_qa_stock_competitor(void) {
    if(!dolly_qa_endpoint_live())return 0;
    struct MsgPort *port=CreateMsgPort();
    struct IORequest *req=port?CreateIORequest(port,sizeof(struct IOStdReq)):NULL;
    const int opened=req && OpenDevice(driver,0,req,0)==0;
    const int detected=opened && !dolly_qa_endpoint_live();
    if(opened)CloseDevice(req);
    if(req)DeleteIORequest(req);
    if(port)DeleteMsgPort(port);
    printf("STOCK other open=%d observed=%d frozen=%d\n",opened,detected,!dolly_qa_endpoint_live());
    return detected && !dolly_qa_endpoint_live();
}

/* Private read-only diagnostic: no transaction, Inhibit, flush, mode
 * change or WRITE is issued. Do not equate any answer with durability. */
int dolly_qa_stock_cache_report(const char *driver_name) {
    if(!driver_name || !*driver_name)return 20;
    struct MsgPort *port=CreateMsgPort();
    struct IOStdReq *req=port?(struct IOStdReq *)CreateIORequest(port,sizeof(*req)):NULL;
    unsigned char *dma=AllocMem(128,MEMF_CHIP|MEMF_CLEAR);
    const int opened=req && dma && !OpenDevice((STRPTR)driver_name,0,(struct IORequest *)req,0);
    if(opened) {
        struct SCSICmd sc={0};
        unsigned char *cdb=dma+64;
        dolly_scsi_cache_report_cdb(cdb);
        sc.scsi_Data=(UWORD *)dma;sc.scsi_Length=DOLLY_SCSI_CACHE_REPORT_BYTES;
        sc.scsi_Command=cdb;sc.scsi_CmdLength=DOLLY_SCSI_CACHE_CDB_BYTES;
        sc.scsi_Flags=SCSIF_READ|SCSIF_AUTOSENSE;
        sc.scsi_SenseData=dma+80;sc.scsi_SenseLength=32;
        req->io_Command=HD_SCSICMD;req->io_Data=&sc;req->io_Length=sizeof(sc);
        const int error=DoIO((struct IORequest *)req);
        const DollyScsiCacheReport report=dolly_scsi_cache_parse_report(dma,sc.scsi_Actual,
                                                                     error,sc.scsi_Status);
        printf("CACHECAP %s unit=0 io=%d status=%u bytes=%lu report=%d qualified=0\n",
               driver_name,error,(unsigned)sc.scsi_Status,(unsigned long)sc.scsi_Actual,(int)report);
        if(sc.scsi_SenseActual>=14u)
            printf("CACHECAP sense=%02x %02x %02x\n",dma[82]&15u,dma[92],dma[93]);
        CloseDevice((struct IORequest *)req);
    }
    if(req)DeleteIORequest((struct IORequest *)req);
    if(port)DeleteMsgPort(port);
    if(dma)FreeMem(dma,128);
    return opened?0:20;
}
