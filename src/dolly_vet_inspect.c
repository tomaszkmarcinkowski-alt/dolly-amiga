#define _POSIX_C_SOURCE 200809L
#include "dolly_disk_vet.h"
#include "dolly_dos_args.h"
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#if !defined(__amigaos__) && !defined(__AMIGA__)
#define SFS_EXPORT_CLI 1
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif
#endif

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

#ifdef SFS_EXPORT_CLI
typedef struct SfsStage {
    char *partial;
    FILE *file;
    int owned;
} SfsStage;

static int stage_sfs(void *context,const unsigned char *data,uint32_t bytes) {
    SfsStage *stage=context;
    if(!stage->file) {
#ifdef _WIN32
        int fd=_open(stage->partial,_O_WRONLY|_O_CREAT|_O_EXCL|_O_BINARY,_S_IREAD|_S_IWRITE);
        if(fd<0)return 0;
        stage->owned=1;
        stage->file=_fdopen(fd,"wb");
        if(!stage->file)_close(fd);
#else
        int fd=open(stage->partial,O_WRONLY|O_CREAT|O_EXCL,0600);
        if(fd<0)return 0;
        stage->owned=1;
        stage->file=fdopen(fd,"wb");
        if(!stage->file)close(fd);
#endif
        if(!stage->file)return 0;
    }
    return fwrite(data,1u,bytes,stage->file)==bytes;
}

static uint32_t positive_u32(const char *text) {
    uint32_t n=0;
    if(!text)return 0;
    while(*text) {
        const unsigned char c=(unsigned char)*text++;
        if(c<'0' || c>'9' || n>(UINT32_MAX-(c-'0'))/10u)return 0;
        n=10u*n+(c-'0');
    }
    return n;
}

static int sfs_regular_image(const char *path) {
#ifdef _WIN32
    struct _stat64 st;
    return !_stat64(path,&st) && (st.st_mode&_S_IFMT)==_S_IFREG;
#else
    struct stat st;
    return !stat(path,&st) && S_ISREG(st.st_mode);
#endif
}

static int sfs_export(const char *image,const char *partition,const char *container,
                      const char *name,const char *target) {
    const uint32_t part=positive_u32(partition),block=positive_u32(container);
    const char suffix[]=".unverified";
    const char stage_suffix[]=".partial";
    const size_t n=target?strlen(target):0;
    if(!part || part>UINT_MAX || !block || !name || n<=sizeof(suffix)-1u ||
       strcmp(target+n-(sizeof(suffix)-1u),suffix) || n>SIZE_MAX-sizeof(stage_suffix)) {
        fputs("Use SFSEXPORT PARTITION=number CONTAINER=block NAME=basename TO=file.unverified.\n",stderr);
        return 20;
    }
    DollyBlockSource *source=NULL;
    if(!sfs_regular_image(image) || dolly_block_open_file(image,&source)!=DOLLY_BLOCK_OK) {
        fputs("SFSEXPORT requires an offline regular image opened read-only.\n",stderr);
        return 10;
    }
    SfsStage out={.partial=malloc(n+sizeof(stage_suffix))};
    if(!out.partial){dolly_block_close(source);return 10;}
    memcpy(out.partial,target,n);
    memcpy(out.partial+n,stage_suffix,sizeof(stage_suffix));
    const DollyVetSfsExportRequest request={(unsigned)part,block,name};
    const DollyVetHooks hooks={NULL,poll,note};
    (void)signal(SIGINT,interrupt_scan);
    const DollyVetSfsExportResult result=dolly_vet_sfs_export(source,&hooks,&request,stage_sfs,&out);
    dolly_block_close(source);
    const int staged=out.file && !fclose(out.file);
    int ok=0;
    if(result==DOLLY_VET_SFS_EXPORT_UNVERIFIED && staged && !interrupted) {
        /* Publish atomically and never replace a destination, even if an
         * existing entry is a hard link or symbolic link to the source. */
#ifdef _WIN32
        ok=MoveFileA(out.partial,target)!=0;
        if(ok)out.owned=0;
#else
        ok=link(out.partial,target)==0;
#endif
    }
    if(out.owned && remove(out.partial))
        fputs("Could not remove the provisional .partial file; do not use it.\n",stderr);
    free(out.partial);
    if(ok) {
        puts("Exported UNVERIFIED bytes. Metadata is not proof that original contents survived.");
        return 0;
    }
    fputs(result==DOLLY_VET_SFS_EXPORT_REJECTED?
          "No export: missing, changed or insufficient metadata or allocation evidence.\n":
          result==DOLLY_VET_SFS_EXPORT_INTERRUPTED || interrupted?"Export cancelled.\n":
          "Export not finalized: check the destination, free space and existing files.\n",stderr);
    return 5;
}
#endif

int main(int argc,char **argv) {
    enum {FROM,UNDELETE,HISTORY,SFSEXPORT,PARTITION,CONTAINER,NAME,TO,N};
    static const DollyDosArg args[N]={{"FROM",DOLLY_ARG_REQUIRED},{"UNDELETE",DOLLY_ARG_SWITCH},
                                     {"HISTORY",DOLLY_ARG_SWITCH},{"SFSEXPORT",DOLLY_ARG_SWITCH},
                                     {"PARTITION",DOLLY_ARG_KEYWORD},{"CONTAINER",DOLLY_ARG_KEYWORD},
                                     {"NAME",DOLLY_ARG_KEYWORD},{"TO",DOLLY_ARG_KEYWORD}};
    const char *v[N];
    DollyBlockSource *s=NULL;
    if(dolly_dos_is_help(argc-1,argv+1)) {
        puts("dolly-vet FROM/A,UNDELETE/S,HISTORY/S");
        puts("Read-only OFS/FFS undelete scan of a plain volume or a single-partition HDF.");
#ifdef SFS_EXPORT_CLI
        puts("dolly-vet FROM/A,SFSEXPORT/S,PARTITION/K/N,CONTAINER/K/N,NAME/K,TO/K");
        puts("Experimental export from an offline SFS RDB image to a new .unverified file.");
#endif
        return 0;
    }
    const char *problem=dolly_dos_parse(argc-1,argv+1,args,N,v);
    if(!problem && v[SFSEXPORT] && !v[UNDELETE] && !v[HISTORY]) {
#ifdef SFS_EXPORT_CLI
        return sfs_export(v[FROM],v[PARTITION],v[CONTAINER],v[NAME],v[TO]);
#else
        fputs("Experimental SFS export is only available in the host CLI.\n",stderr);
        return 20;
#endif
    }
    if(problem || (!v[UNDELETE] && !v[HISTORY]) || v[SFSEXPORT] ||
       v[PARTITION] || v[CONTAINER] || v[NAME] || v[TO]) {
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
