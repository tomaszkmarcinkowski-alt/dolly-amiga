#include "dolly_disk_vet.h"
#include <proto/exec.h>
#include <exec/memory.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ULONG lo_fast,lo_chip,lo_fast_block,lo_chip_block,samples;
static uint32_t hash;
static unsigned limit_rows;
struct hold { void *p; ULONG n; };
static struct hold holds[512];
static unsigned used;
static void cap(ULONG type, ULONG keep) {
    if(!keep)return;
    for(;;) {
        ULONG free=AvailMem(type),largest=AvailMem(type|MEMF_LARGEST);
        if(free<=keep+8 || largest<16 || used==512)return;
        ULONG n=(free-keep)&~7UL;
        if(n>largest)n=largest;
        void *p=AllocMem(n,type);
        if(!p)return;
        holds[used++]=(struct hold){p,n};
    }
}
static void sample(void) {
    ULONG f=AvailMem(MEMF_FAST),c=AvailMem(MEMF_CHIP);
    ULONG b=AvailMem(MEMF_FAST|MEMF_LARGEST),d=AvailMem(MEMF_CHIP|MEMF_LARGEST);
    if(f<lo_fast)lo_fast=f;
    if(c<lo_chip)lo_chip=c;
    if(b<lo_fast_block)lo_fast_block=b;
    if(d<lo_chip_block)lo_chip_block=d;
    ++samples;
}
static DollyBlockReadResult reader(void *ctx,uint64_t off,void *buf,size_t len) {
    sample();
    return dolly_block_read(ctx,off,buf,len);
}
static void noop(void *ctx){(void)ctx;}
static int poll(void *ctx,DollyVetStage stage,uint64_t bytes) {
    (void)ctx;(void)stage;(void)bytes;
    sample();return 1;
}
static void line(void *ctx,DollyVetLevel lvl,uint32_t block,const char *s) {
    (void)ctx;
    sample();
    if(lvl==DOLLY_VET_LIMIT) { ++limit_rows;printf("limit: %s\n",s); }
    hash=(hash^block)*UINT32_C(16777619);
    hash=(hash^(uint32_t)lvl)*UINT32_C(16777619);
    while(*s)hash=(hash^(unsigned char)*s++)*UINT32_C(16777619);
}
#include "dolly_amiga_plugin_catalog.h"
#include "dolly_amiga_operation_plugin.h"
#include <proto/dos.h>
typedef struct UndeleteProbe {
    DollyVetUndeleteRequest request;
    uint32_t size,hash,written;
    unsigned matches;
    int verified;
} UndeleteProbe;

static DollyBlockReadResult image_read(void *context,uint64_t offset,void *buffer,size_t bytes) {
    sample();
    FILE *f=context;
    if(offset>0x7ffffffful || fseek(f,(long)offset,SEEK_SET))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    const size_t n=fread(buffer,1,bytes,f);
    return (DollyBlockReadResult){n==bytes?DOLLY_BLOCK_OK:ferror(f)?DOLLY_BLOCK_EIO:DOLLY_BLOCK_ESHORT,n};
}
static void image_close(void *context){fclose(context);}

static void candidate(void *context,const DollyVetHistoryCandidate *c) {
    sample();
    UndeleteProbe *p=context;
    ++p->matches;
    p->request=(DollyVetUndeleteRequest){c->header,c->stamp};
    p->size=c->size;
}
static int stage(void *context,unsigned request,const unsigned char *data,uint32_t bytes) {
    sample();
    UndeleteProbe *p=context;
    if(request!=0u || bytes>p->size-p->written)return 0;
    for(uint32_t i=0;i<bytes;++i)p->hash=(p->hash^data[i])*UINT32_C(16777619);
    p->written+=bytes;
    return 1;
}
static void publish(void *context,unsigned request,DollyVetUndeleteResult result) {
    sample();
    UndeleteProbe *p=context;
    p->verified=request==0u && result==DOLLY_VET_UNDELETE_VERIFIED && p->written==p->size;
}
static int check_undelete(BPTR segment,uint32_t offset,const char *path) {
    FILE *f=fopen(path,"rb");
    if(!f)return 0;
    DollyBlockSource *source=NULL;
    long size;
    if(fseek(f,0,SEEK_END) || (size=ftell(f))<=0 ||
       dolly_block_open_backend((uint64_t)size,image_read,image_close,f,&source)!=DOLLY_BLOCK_OK) {
        fclose(f);
        return 0;
    }
    UndeleteProbe p={.hash=UINT32_C(2166136261)};
    DollyVetHistoryReport scan_report={0};
    DollyVetReport read_report={0};
    const DollyUndeleteScan scan={.source=source,.found=candidate,.found_context=&p,.report=&scan_report};
    const DollyVetUndeleteSink sink={&p,stage,publish};
    const DollyUndeleteRead read_request={source,&scan_report.layout,NULL,&p.request,1,&sink,&read_report};
    const int ok=dolly_amiga_operation_call(segment,offset,DOLLY_UNDELETE_SCAN,&scan,&dolly_vet_undelete_audit_services) &&
        scan_report.complete && p.matches==1u &&
        dolly_amiga_operation_call(segment,offset,DOLLY_UNDELETE_READ,&read_request,&dolly_vet_undelete_audit_services) &&
        read_report.outcome==DOLLY_VET_CHECKED && p.verified;
    dolly_block_close(source);
    printf("Undelete: candidates=%u bytes=%lu fnv1a=%08lx verified=%u\n",
           p.matches,(unsigned long)p.written,(unsigned long)p.hash,(unsigned)p.verified);
    return ok;
}

static uint32_t ranges;
static uint64_t copied;
static int range(void *ctx,uint64_t offset,uint64_t bytes) {
    (void)ctx;
    sample(); ++ranges; copied+=bytes;
    hash=(hash^(uint32_t)offset)*UINT32_C(16777619);
    hash=(hash^(uint32_t)bytes)*UINT32_C(16777619);
    return 1;
}
static void progress(unsigned value) {(void)value;sample();}
static int copy(DollyBlockSource *source) {
    DollyAmigaPlugin module={0};
    const char *why=dolly_amiga_plugin_select(0x444f5307u,DOLLY_PLUGIN_COPY_SLOT,&module);
    sample();
    if(why || !module.segment) {
        printf("Smart Copy missing: %s\n",why?why:"no module");
        return 0;
    }
    const DollyPluginRequest req={.phase=DOLLY_PLUGIN_PLAN,.source=source,
        .start=8192,.length=2359296,.block_bytes=512,.reserved=2,.dos_type=0x444f5307u,
        .progress=progress,.range=range};
    DollyPluginResult result={0};
    why=dolly_amiga_plugin_call(&module,&req,&result);
    sample();
    dolly_amiga_plugin_close(&module);
    printf("Smart Copy: ok=%d allocated=%lu ranges=%lu copy_bytes=%lu fnv1a=%08lx why=%s\n",
        !why,(ULONG)result.allocated,(ULONG)ranges,(ULONG)copied,(ULONG)hash,why?why:"none");
    return !why && ranges>0 && ranges==result.ranges;
}
int main(int argc,char **argv) {
    DollyBlockSource *src=NULL,*wrap=NULL;
    if(argc!=5)return 20;
    dolly_amiga_plugin_init();
    printf("warm output\n");
    if(dolly_block_open_file(argv[1],&src)!=DOLLY_BLOCK_OK)return 20;
    if(dolly_block_open_backend(dolly_block_size(src),reader,noop,src,&wrap)!=DOLLY_BLOCK_OK){dolly_block_close(src);return 20;}
    cap(MEMF_FAST,strtoul(argv[2],NULL,10)*1024UL);
    cap(MEMF_CHIP,strtoul(argv[3],NULL,10)*1024UL);
    ULONG f=AvailMem(MEMF_FAST),c=AvailMem(MEMF_CHIP);
    lo_fast=f;lo_chip=c;
    lo_fast_block=AvailMem(MEMF_FAST|MEMF_LARGEST);
    lo_chip_block=AvailMem(MEMF_CHIP|MEMF_LARGEST);
    hash=UINT32_C(2166136261);
    const DollyVetHooks h={NULL,poll,line};
    DollyVetReport r={0};
    int ok=0;
    if(!strcmp(argv[4],"vet")) {
        r=dolly_vet_image_pick(wrap,&h,NULL,NULL);
        ok=r.outcome==DOLLY_VET_CHECKED;
    } else if(!strcmp(argv[4],"copy"))ok=copy(wrap);
    else if(!strcmp(argv[4],"undelete")) {
        BPTR segment=0;uint32_t offset=0;
        const char *why=dolly_amiga_operation_open(DOLLY_OPERATION_UNDELETE,&segment,&offset);
        sample();
        if(segment) {
            ok=check_undelete(segment,offset,argv[1]);
            UnLoadSeg(segment);
        } else printf("Undelete unavailable: %s\n",why?why:"no module");
    }
    sample();
    ULONG af=AvailMem(MEMF_FAST),ac=AvailMem(MEMF_CHIP);
    while(used){--used;FreeMem(holds[used].p,holds[used].n);}
    printf("dos=%08lx blocks=%lu issues=%lu end=%d outcome=%d bytes=%lu hash=%08lx limits=%u samples=%lu\n",
       (ULONG)r.dos_type,(ULONG)r.blocks,(ULONG)r.issues,r.reached_end,(int)r.outcome,(ULONG)r.bytes_read,(ULONG)hash,limit_rows,samples);
    printf("fast start=%lu low=%lu after=%lu largest_low=%lu; chip start=%lu low=%lu after=%lu largest_low=%lu\n",
       f,lo_fast,af,lo_fast_block,c,lo_chip,ac,lo_chip_block);
    dolly_block_close(wrap);dolly_block_close(src);
    return ok?0:20;
}
