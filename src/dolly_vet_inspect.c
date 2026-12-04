#include "dolly_disk_vet.h"
#include "dolly_dos_args.h"
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>

static volatile sig_atomic_t interrupted;
static void interrupt_scan(int signal_number) {
    (void)signal_number;
    interrupted=1;
}
static int poll(void *context,DollyVetStage stage,uint64_t read) {
    (void)context;(void)stage;(void)read;
    return !interrupted;
}
static void note(void *context,DollyVetLevel level,uint32_t block,const char *message) {
    (void)context;
    const char *tag=level==DOLLY_VET_INFO?"INFO":level==DOLLY_VET_ISSUE?"WARN":"LIMIT";
    if(block==DOLLY_VET_NO_BLOCK)printf("[%s] %s\n",tag,message);
    else printf("[%s] Block %"PRIu32": %s\n",tag,block,message);
}
static void candidate(void *context,const DollyVetHistoryCandidate *c) {
    (void)context;
    printf("Unlinked candidate \"%s\": header %"PRIu32", parent %"PRIu32
           ", %"PRIu32" bytes, %"PRIu32" data blocks\n",
           c->name,c->header,c->parent,c->size,c->data_blocks);
    printf("  Current metadata: %"PRIu32"; current file data: %"PRIu32
           "; allocated without known owner: %"PRIu32"; free: %"PRIu32
           " (OFS structure matches: %"PRIu32")\n",c->current_metadata,c->current_data,
           c->allocated_unattributed,c->free_blocks,c->ofs_verified);
    static const char *const roles[]={
        "current metadata","current file data","allocated, no verified owner",
        "free, content unverified","free, matching OFS structure"
    };
    for(uint32_t i=0;i<c->data_blocks;++i) {
        const DollyVetHistoryReference *r=&c->references[i];
        printf("    Data #%"PRIu32": volume block %"PRIu32" = %s\n",i+1u,r->block,roles[r->role]);
    }
}
int main(int argc,char **argv) {
    enum {FROM,HISTORY,N};
    static const DollyDosArg args[N]={{"FROM",DOLLY_ARG_REQUIRED},{"HISTORY",DOLLY_ARG_SWITCH}};
    const char *v[N];
    DollyBlockSource *s=NULL;
    if(dolly_dos_is_help(argc-1,argv+1)) {
        puts("dolly-vet FROM/A,HISTORY/S");
        puts("Read-only OFS/FFS history scan of a plain volume or a single-partition HDF.");
        return 0;
    }
    const char *problem=dolly_dos_parse(argc-1,argv+1,args,N,v);
    if(problem || !v[HISTORY]) {
        fprintf(stderr,"%s\nUsage: dolly-vet FROM=image.hdf HISTORY\n",
                problem?problem:"Specify HISTORY to scan free blocks.");
        return 20;
    }
    const DollyBlockStatus status=dolly_block_open_file(v[FROM],&s);
    if(status!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open source read-only: %s\n",dolly_block_status_name(status));
        return 10;
    }
    (void)signal(SIGINT,interrupt_scan);
    puts("Dolly Disk Vet History (read-only; evidence, not data recovery)");
    puts("Current metadata overlap is a block-role conflict. Historical payload bytes are not verified.");
    const DollyVetHooks hooks={NULL,poll,note};
    const DollyVetHistoryReport r=dolly_vet_history_image_pick(s,&hooks,NULL,NULL,candidate,NULL);
    dolly_block_close(s);
    printf("%s: free blocks scanned=%"PRIu32", candidates=%"PRIu32", omitted=%"PRIu32".\n",
           r.stopped?"Stopped":r.complete?"Completed":"Incomplete",r.free_scanned,r.candidates,r.omitted);
    return r.complete?0:5;
}
