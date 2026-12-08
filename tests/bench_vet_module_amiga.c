#include "dolly_disk_vet.h"
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <stdio.h>
#include <stdlib.h>

struct Device *TimerBase;
static unsigned partition;
static uint32_t hash;
static int pick(void *ctx,const DollyVetPartition *choices,unsigned n) {
    (void)ctx;
    for(unsigned i=0;i<n;++i)if(choices[i].number==partition)return (int)i;
    return -1;
}
static void line(void *ctx,DollyVetLevel level,uint32_t block,const char *s) {
    (void)ctx;
    hash=(hash^block)*UINT32_C(16777619);
    hash=(hash^(uint32_t)level)*UINT32_C(16777619);
    while(*s)hash=(hash^(unsigned char)*s++)*UINT32_C(16777619);
}
int main(int argc,char **argv) {
    if(argc!=4)return 20;
    partition=(unsigned)atoi(argv[2]);
    unsigned repeats=(unsigned)atoi(argv[3]);
    if(!partition || !repeats)return 20;
    struct MsgPort *port=CreateMsgPort();
    struct timerequest *req=port?(struct timerequest *)CreateIORequest(port,sizeof(*req)):NULL;
    DollyBlockSource *src=NULL;
    int failed=1;
    if(req && !OpenDevice(TIMERNAME,UNIT_ECLOCK,&req->tr_node,0)) {
        TimerBase=req->tr_node.io_Device;
        if(dolly_block_open_file(argv[1],&src)==DOLLY_BLOCK_OK) {
            struct EClockVal start,end;
            const DollyVetHooks hooks={NULL,NULL,line};
            DollyVetSfsCatalog catalog;
            DollyVetReport r={0};
            hash=UINT32_C(2166136261);
            const ULONG hz=ReadEClock(&start);
            for(unsigned i=0;i<repeats;++i)r=dolly_vet_image_pick_catalog(src,&hooks,pick,NULL,NULL,&catalog);
            ReadEClock(&end);
            const uint64_t ticks=(((uint64_t)end.ev_hi<<32)|end.ev_lo)
                -(((uint64_t)start.ev_hi<<32)|start.ev_lo);
            if(hz && r.dos_type) {
                printf("ms=%lu repeats=%u dos=%08lx blocks=%lu issues=%lu end=%d outcome=%d bytes=%lu rows=%u hash=%08lx\n",
                    (unsigned long)(ticks*1000u/hz),repeats,(unsigned long)r.dos_type,
                    (unsigned long)r.blocks,(unsigned long)r.issues,r.reached_end,(int)r.outcome,
                    (unsigned long)r.bytes_read,catalog.count,(unsigned long)hash);
                failed=0;
            }
        }
        dolly_block_close(src);CloseDevice(&req->tr_node);
    }
    if(req)DeleteIORequest((struct IORequest *)req);
    if(port)DeleteMsgPort(port);
    return failed?20:0;
}
