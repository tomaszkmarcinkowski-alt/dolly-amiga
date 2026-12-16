#include "dolly_amiga_operation_plugin.h"
#include "dolly_dos_args.h"
#include "dolly_amiga_plugin_catalog.h"
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>

typedef struct Probe { unsigned count; int load,failed; } Probe;

static int report_plugin(void *context,const char *path,const DollyPluginDescriptor *descriptor) {
    Probe *probe=context;
    ++probe->count;
    printf("%s: DOS/3 capabilities %02lx\n",path,
           (unsigned long)dolly_plugin_capabilities(descriptor,0x444f5303u));
    if(probe->load) {
        BPTR segment=dolly_amiga_plugin_open(path,descriptor);
        if(segment)UnLoadSeg(segment);
        else probe->failed=1;
        puts(segment?"Loaded descriptor verified.":"Cannot validate loaded module.");
    }
    return 1;
}

#ifdef DOLLY_OPERATION_QA
typedef struct UndeleteProbe {
    DollyVetUndeleteRequest request;
    uint32_t size,hash,written;
    unsigned matches;
    int verified;
} UndeleteProbe;

static DollyBlockReadResult image_read(void *context,uint64_t offset,void *buffer,size_t bytes) {
    FILE *f=context;
    if(offset>0x7ffffffful || fseek(f,(long)offset,SEEK_SET))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    const size_t n=fread(buffer,1,bytes,f);
    return (DollyBlockReadResult){n==bytes?DOLLY_BLOCK_OK:ferror(f)?DOLLY_BLOCK_EIO:DOLLY_BLOCK_ESHORT,n};
}
static void image_close(void *context){fclose(context);}

static void candidate(void *context,const DollyVetHistoryCandidate *c) {
    UndeleteProbe *p=context;
    ++p->matches;
    p->request=(DollyVetUndeleteRequest){c->header,c->stamp};
    p->size=c->size;
}
static int stage(void *context,unsigned request,const unsigned char *data,uint32_t bytes) {
    UndeleteProbe *p=context;
    if(request!=0u || bytes>p->size-p->written)return 0;
    for(uint32_t i=0;i<bytes;++i)p->hash=(p->hash^data[i])*UINT32_C(16777619);
    p->written+=bytes;
    return 1;
}
static void publish(void *context,unsigned request,DollyVetUndeleteResult result) {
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

#endif

int main(int argc,char **argv) {
#ifdef DOLLY_OPERATION_QA
    static const char template[]="LOAD/S,UNDELETE/S,IMAGE/K";
    static const DollyDosArg spec[]={{"LOAD",DOLLY_ARG_SWITCH},{"UNDELETE",DOLLY_ARG_SWITCH},{"IMAGE",DOLLY_ARG_KEYWORD}};
#else
    static const char template[]="LOAD/S,UNDELETE/S,HFS/S";
    static const DollyDosArg spec[]={{"LOAD",DOLLY_ARG_SWITCH},{"UNDELETE",DOLLY_ARG_SWITCH},{"HFS",DOLLY_ARG_SWITCH}};
#endif
    const char *opt[sizeof(spec)/sizeof(*spec)];
    if(dolly_dos_is_help(argc-1,argv+1)){puts(template);return RETURN_OK;}
    const char *problem=dolly_dos_parse(argc-1,argv+1,spec,sizeof(spec)/sizeof(*spec),opt);
    if(problem){printf("%s Template: %s\n",problem,template);return RETURN_ERROR;}
#ifdef DOLLY_OPERATION_QA
    if(opt[2] && (!opt[0] || !opt[1])) {
        puts("IMAGE requires LOAD and UNDELETE.");
        return RETURN_ERROR;
    }
#endif
#ifndef DOLLY_OPERATION_QA
    if(opt[2]) {
        if(opt[1]) {
            puts("Choose HFS or UNDELETE, not both.");
            return RETURN_ERROR;
        }
        BPTR segment=0;
        uint32_t offset=0;
        const char *why=opt[0]?dolly_amiga_operation_open(DOLLY_OPERATION_HFS,&segment,&offset):
                               dolly_amiga_operation_status(DOLLY_OPERATION_HFS);
        if(segment)UnLoadSeg(segment);
        puts(why?why:opt[0]?"Loaded HFS descriptor verified.":"Compatible HFS descriptor.");
        return why?RETURN_FAIL:RETURN_OK;
    }
#endif
    if(opt[1]) {
        BPTR segment=0;
        uint32_t offset=0;
        const char *why=opt[0]?dolly_amiga_operation_open(DOLLY_OPERATION_UNDELETE,&segment,&offset):
                               dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE);
#ifdef DOLLY_OPERATION_QA
        const int checked=!opt[2] || (segment && check_undelete(segment,offset,opt[2]));
#else
        const int checked=1;
#endif
        if(segment)UnLoadSeg(segment);
        puts(why?why:opt[0]?"Loaded Undelete descriptor verified.":"Compatible Undelete descriptor.");
        return why || !checked?RETURN_FAIL:RETURN_OK;
    }
    Probe probe={.load=opt[0]!=NULL};
    if(!dolly_amiga_plugin_scan(report_plugin,&probe)) {
        puts("Cannot complete plugin discovery.");
        return RETURN_FAIL;
    }
    printf("%u compatible plugin descriptors.\n",probe.count);
    return probe.failed || (probe.load && !probe.count)?RETURN_FAIL:RETURN_OK;
}
