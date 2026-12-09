/* Private adapter for a single disposable WinUAE disk image, with no
 * pass-through. Stock Exec devices do not grant an exclusive raw lease.
 * Never link this adapter into a shipping binary. */
#include "dolly_maintenance_endpoint_qa.h"
#include "dolly_amiga_partition_scan.h"
#include "dolly_disk_vet.h"
#include <exec/io.h>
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

int dolly_qa_endpoint_live(void) {
    return session && io.idle && io.idle(io.context);
}

int dolly_qa_endpoint_end(void) {
    dolly_block_close(disk);disk=NULL;
    dolly_amiga_close_scanned_rdb_disk(session);session=NULL;
    io=(DollyVetSectorIO){0};
    cap=0;
    trace=0;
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
    const char *why=dolly_amiga_open_scanned_vet_disk(driver,0,&session,&disk);
    if(why){printf("STOCK refused: %s\n",why);return 0;}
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
