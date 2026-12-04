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
typedef struct UndeleteOutput { DollyVetUndeleteTree *tree; unsigned omitted; } UndeleteOutput;

static void candidate(void *context,const DollyVetHistoryCandidate *c) {
    UndeleteOutput *out=context;
    if(!dolly_vet_undelete_tree_add(out->tree,c))++out->omitted;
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
static int show_tree(const DollyVetHistoryReport *report,UndeleteOutput *out) {
    if(!dolly_vet_undelete_tree_seal(out->tree)) {
        puts("[LIMIT] Not enough memory to display the result tree.");
        return 0;
    }
    puts("Undelete results (inferred paths; nothing written):");
    const unsigned n=dolly_vet_undelete_tree_rows(out->tree);
    for(unsigned i=0;i<n;++i) {
        const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(out->tree,i);
        printf("%*s%s",(int)(r->depth*2u),"",r->name);
        if(r->kind==DOLLY_VET_UNDELETE_FILE)
            printf(" (%"PRIu32" bytes; block %"PRIu32")\n",r->size,r->block);
        else puts(r->kind==DOLLY_VET_UNDELETE_UNKNOWN?"/ [unknown]":"/");
    }
    if(out->omitted || report->omitted)
        printf("[LIMIT] %"PRIu32" file leads not shown in the tree.\n",out->omitted+report->omitted);
    return 1;
}

int main(int argc,char **argv) {
    enum {FROM,UNDELETE,HISTORY,N};
    static const DollyDosArg args[N]={{"FROM",DOLLY_ARG_REQUIRED},{"UNDELETE",DOLLY_ARG_SWITCH},
                                     {"HISTORY",DOLLY_ARG_SWITCH}};
    const char *v[N];
    DollyBlockSource *s=NULL;
    if(dolly_dos_is_help(argc-1,argv+1)) {
        puts("dolly-vet FROM/A,UNDELETE/S,HISTORY/S");
        puts("Read-only OFS/FFS undelete scan of a plain volume or a single-partition HDF.");
        return 0;
    }
    const char *problem=dolly_dos_parse(argc-1,argv+1,args,N,v);
    if(problem || (!v[UNDELETE] && !v[HISTORY])) {
        fprintf(stderr,"%s\nUsage: dolly-vet FROM=image.hdf UNDELETE\n",
                problem?problem:"Specify UNDELETE to scan free blocks.");
        return 20;
    }
    const DollyBlockStatus status=dolly_block_open_file(v[FROM],&s);
    if(status!=DOLLY_BLOCK_OK) {
        fprintf(stderr,"Cannot open source read-only: %s\n",dolly_block_status_name(status));
        return 10;
    }
    (void)signal(SIGINT,interrupt_scan);
    puts("Dolly Undelete (read-only; preview only)");
    puts("Current metadata overlap is a block-role conflict. Historical payload bytes are not verified.");
    const DollyVetHooks hooks={NULL,poll,note};
    UndeleteOutput out={dolly_vet_undelete_tree_open(),0};
    const DollyVetHistoryReport r=dolly_vet_history_image_pick(s,&hooks,NULL,NULL,candidate,&out);
    dolly_block_close(s);
    printf("%s: free blocks scanned=%"PRIu32", candidates=%"PRIu32", omitted=%"PRIu32".\n",
           r.stopped?"Stopped":r.complete?"Completed":"Incomplete",r.free_scanned,r.candidates,r.omitted);
    const int shown=show_tree(&r,&out);
    dolly_vet_undelete_tree_close(out.tree);
    return r.complete && shown?0:5;
}
