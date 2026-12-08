#include "dolly_unformat_pfs_patch.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Image {
    unsigned char *bytes;
    size_t size;
    uint64_t poison_at;
    int bad;
} Image;

static Image load(const char *path) {
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END));
    const long length=ftell(f);
    assert(length>0 && !fseek(f,0,SEEK_SET));
    unsigned char *bytes=malloc((size_t)length);
    assert(bytes && fread(bytes,1,(size_t)length,f)==(size_t)length && fclose(f)==0);
    return (Image){.bytes=bytes,.size=(size_t)length};
}

static DollyBlockReadResult read_at(void *raw,uint64_t at,void *buf,size_t n) {
    Image *im=raw;
    if(im->bad && im->poison_at>=at && im->poison_at-at<n)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy(buf,im->bytes+at,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}

static void leave_open(void *context) {(void)context;}

static int stop(void *raw,DollyUnformatPfsStage stage,uint64_t at,uint64_t total) {
    (void)raw;(void)at;(void)total;return stage!=DOLLY_UNFORMAT_PFS_VERIFY;
}

static int mutate(void *raw,DollyUnformatPfsStage stage,uint64_t at,uint64_t total) {
    Image *im=raw;
    (void)at;(void)total;
    if(stage==DOLLY_UNFORMAT_PFS_VERIFY && !im->bad) {
        im->bytes[im->size-1u]^=1u; /* Changed after the preview, outside the selected metadata. */
        im->bad=1;
        im->poison_at=UINT64_MAX; /* Allow the later full compare to see the changed byte. */
    }
    return 1;
}

static unsigned priority(const DollyUnformatPfsPatchPlan *plan,uint64_t offset) {
    return offset==plan->root_start?2u:offset<plan->root_end?1u:0u;
}

int main(int argc,char **argv) {
    assert(argc==3);
    Image current=load(argv[1]),reference=load(argv[2]);
    assert(current.size==reference.size);
    unsigned char *live_saved=malloc(current.size),*ref_saved=malloc(reference.size),
      *full=malloc(reference.size);
    DollyUnformatPfsPatchPlan *plan=malloc(sizeof(*plan));
    assert(live_saved && ref_saved && full && plan);
    memcpy(live_saved,current.bytes,current.size);
    memcpy(ref_saved,reference.bytes,reference.size);
    DollyBlockSource *live=NULL,*ref=NULL;
    assert(dolly_block_open_backend(current.size,read_at,leave_open,&current,&live)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(reference.size,read_at,leave_open,&reference,&ref)==DOLLY_BLOCK_OK);
    assert(dolly_unformat_pfs_patch_plan(live,ref,1u,NULL,NULL,plan)==DOLLY_UNFORMAT_PFS_READY);
    const unsigned count=plan->count;
    assert(count==plan->proof.scope.changed_metadata && count);
    assert(plan->root_start==plan->proof.start+1024u && plan->root_start<plan->root_end);
    const uint64_t data=plan->proof.start+(uint64_t)plan->proof.scope.past_metadata*512u;
    assert(data<current.size);
    memcpy(full,current.bytes,current.size); /* Independent shadow, not the planner's reader. */
    for(unsigned i=0;i<count;++i) {
        const DollyUnformatPfsPatch *patch=&plan->patches[i];
        assert(patch->offset%512u==0 && patch->offset>=plan->root_start && patch->offset<data);
        if(i) {
            const uint64_t previous=plan->patches[i-1].offset;
            assert(priority(plan,patch->offset)>priority(plan,previous) ||
                   (priority(plan,patch->offset)==priority(plan,previous) && patch->offset>previous));
        }
        assert(!memcmp(patch->before,live_saved+patch->offset,512u) &&
               !memcmp(patch->after,ref_saved+patch->offset,512u) &&
               memcmp(patch->before,patch->after,512u));
        memcpy(full+patch->offset,patch->after,512u);
        printf("%llu%s",(unsigned long long)(patch->offset/512u),i==count-1u?"\n":",");
    }
    assert(!memcmp(full,ref_saved,reference.size));
    assert(!memcmp(current.bytes,live_saved,current.size) &&
           !memcmp(reference.bytes,ref_saved,reference.size));
    /* Undo the previews in reverse in a scratch buffer only. */
    for(unsigned n=count;n>0;--n) {
        const DollyUnformatPfsPatch *patch=&plan->patches[n-1u];
        assert(!memcmp(full+patch->offset,patch->after,512u));
        memcpy(full+patch->offset,patch->before,512u);
    }
    assert(!memcmp(full,live_saved,current.size));

    const uint64_t negatives[]={0u,data,current.size-1u};
    for(unsigned i=0;i<sizeof(negatives)/sizeof(negatives[0]);++i) {
        current.bytes[negatives[i]]^=1u;
        assert(dolly_unformat_pfs_patch_plan(live,ref,1u,NULL,NULL,plan)==DOLLY_UNFORMAT_PFS_REFUSED);
        assert(!plan->count && !plan->proof.disk_bytes);
        current.bytes[negatives[i]]^=1u;
    }
    assert(dolly_unformat_pfs_patch_plan(live,ref,1u,stop,NULL,plan)==DOLLY_UNFORMAT_PFS_STOPPED);
    assert(!plan->count);
    assert(dolly_unformat_pfs_patch_plan(live,ref,1u,mutate,&current,plan)==DOLLY_UNFORMAT_PFS_REFUSED);
    assert(!plan->count && current.bad);
    current.bad=0;current.bytes[current.size-1u]^=1u;
    reference.bad=1;reference.poison_at=data;
    assert(dolly_unformat_pfs_patch_plan(live,ref,1u,NULL,NULL,plan)==DOLLY_UNFORMAT_PFS_REFUSED);
    assert(!plan->count);
    reference.bad=0;
    /* Stock compact fixture has at least 26 physically untouched free
     * reserved sectors deep in its pool. A coherent but too-large
     * candidate must refuse rather than truncate the journal envelope. */
    if(data>96u*512u && data-96u*512u>=32u*512u) {
        assert(dolly_unformat_pfs_patch_plan(live,ref,1u,NULL,NULL,plan)==DOLLY_UNFORMAT_PFS_READY);
        if(data-plan->root_start>300u*512u) {
            for(unsigned j=0;j<DOLLY_UNFORMAT_PFS_PATCH_MAX+1u;++j)
                current.bytes[plan->root_start+(128u+j)*512u]^=1u;
            DollyUnformatPfsPlan scope;
            assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&scope)==DOLLY_UNFORMAT_PFS_READY &&
                   scope.scope.changed_metadata>DOLLY_UNFORMAT_PFS_PATCH_MAX);
            assert(dolly_unformat_pfs_patch_plan(live,ref,1u,NULL,NULL,plan)==DOLLY_UNFORMAT_PFS_REFUSED);
            assert(!plan->count);
            memcpy(current.bytes,live_saved,current.size);
        }
    }
    assert(!memcmp(current.bytes,live_saved,current.size) &&
           !memcmp(reference.bytes,ref_saved,reference.size));
    dolly_block_close(live);dolly_block_close(ref);
    free(current.bytes);free(reference.bytes);free(live_saved);free(ref_saved);free(full);free(plan);
    puts("PFS/3 Unformat read-only patch evidence matched the complete reference.");
    return 0;
}
