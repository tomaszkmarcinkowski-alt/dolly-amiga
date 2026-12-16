/* Compile with host BlockSource, not the native runtime interposition. */
#include "dolly_plugin_runtime.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const DollyPluginHost *dolly_plugin_host;
int dolly_plugin_host_compatible(const DollyPluginHost *s) {return s!=NULL;}
extern const char *dolly_pfs_plugin_entry(const DollyPluginHost *,const DollyPluginRequest *,DollyPluginResult *);

static DollyBlockReadResult aligned_read(void *ctx,uint64_t off,void *dst,size_t bytes) {
    if(off%512u || bytes%512u)return (DollyBlockReadResult){DOLLY_BLOCK_EINVAL,0};
    memcpy(dst,(unsigned char *)ctx+off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void borrow(void *ctx) {(void)ctx;}

static unsigned calls,last,phase_flags;
static void track_progress(unsigned percent) {
    assert(percent<=100u && (!calls || percent>last));
    if(!calls)assert(!percent);
    last=percent;++calls;
    if(percent>=25u && percent<=45u)phase_flags|=1u;
    if(percent>=70u && percent<100u)phase_flags|=2u;
}
static void reset_progress(void) {calls=last=phase_flags=0;}

int main(int argc,char **argv) {
    assert(argc>=2 && argc<=5);
    const unsigned long target_cyl=argc>=4?strtoul(argv[3],NULL,10):125ul;
    const unsigned long source_cyl=argc==5?strtoul(argv[4],NULL,10):128ul;
    assert(target_cyl>1 && target_cyl<source_cyl && source_cyl<=512);
    const size_t start=32u*512u, length=source_cyl*32u*512u, resized=target_cyl*32u*512u;
    unsigned char *src=malloc(length),*dst=calloc(1,start+resized);
    assert(src && dst);
    FILE *f=fopen(argv[1],"rb");
    assert(f && !fseek(f,(long)start,SEEK_SET) && fread(src,1,length,f)==length);
    fclose(f);
    DollyBlockSource *source=NULL,*target=NULL;
    assert(dolly_block_open_backend(length,aligned_read,borrow,src,&source)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(start+resized,aligned_read,borrow,dst,&target)==DOLLY_BLOCK_OK);
    const DollyPluginHost host={0};
    DollyPluginRequest request={.phase=DOLLY_PLUGIN_PLAN,.operation=DOLLY_PLUGIN_SHRINK_SLOT,
        .source=source,.length=length,.target_length=resized,.source_disk_start=start,.target_disk_start=start,
        .source_sector_bytes=512,.target_sector_bytes=512,.source_rdb={1,32,1,(uint32_t)source_cyl,512,1,0,2},
        .target_rdb={1,32,1,(uint32_t)target_cyl,512,1,0,2},.block_bytes=512,.reserved=2,.dos_type=0x50465303u};
    DollyPluginResult result;
    assert(!dolly_pfs_plugin_entry(&host,&request,&result));
    assert(result.plan && !result.write_ready && !result.write_requirements);
    request.plan=result.plan;
    request.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_pfs_plugin_entry(&host,&request,NULL));
    request.plan=NULL;
    request.phase=DOLLY_PLUGIN_PLAN;
    request.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    request.progress=track_progress;
    assert(!dolly_pfs_plugin_entry(&host,&request,&result));
    assert(calls>20u && last==100u && phase_flags==3u);
    reset_progress();
    assert(result.plan && result.write_ready && result.write_requirements==
        (DOLLY_PLUGIN_REQUIRE_READBACK | DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK));
    request.plan=result.plan;
    request.phase=DOLLY_PLUGIN_STAGE;
    request.recovery_choice=0;
    assert(dolly_pfs_plugin_entry(&host,&request,&result) && !result.view);
    assert(!calls);
    request.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    src[length-1]^=1;
    assert(dolly_pfs_plugin_entry(&host,&request,&result) && !result.view);
    assert(calls && last<100u && !(phase_flags&2u));
    reset_progress();
    src[length-1]^=1;
    ++request.target_rdb.high_cyl;
    assert(dolly_pfs_plugin_entry(&host,&request,&result) && !result.view);
    assert(!calls);
    --request.target_rdb.high_cyl;
    assert(!dolly_pfs_plugin_entry(&host,&request,&result) && result.view);
    assert(calls>20u && last==100u && phase_flags==3u);
    reset_progress();
    assert(dolly_block_read(result.view,0,dst+start,resized).status==DOLLY_BLOCK_OK);
    dolly_block_close(result.view);
    request.phase=DOLLY_PLUGIN_VERIFY;
    request.source=target;
    request.start=start;
    request.length=resized;
    assert(!dolly_pfs_plugin_entry(&host,&request,NULL));
    assert(!calls);
    dst[start+resized-1]^=1;
    assert(dolly_pfs_plugin_entry(&host,&request,NULL));
    dst[start+resized-1]^=1;
    if(argc>=3) {
        f=fopen(argv[2],"wb");
        assert(f && fwrite(dst+start,1,resized,f)==resized && !fclose(f));
    }
    request.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_pfs_plugin_entry(&host,&request,NULL));
    for(int grow=0;grow<=1;++grow) {
        request=(DollyPluginRequest){.phase=DOLLY_PLUGIN_PLAN,.operation=grow?DOLLY_PLUGIN_GROW_SLOT:DOLLY_PLUGIN_SHRINK_SLOT,
            .source=source,.length=length,.target_length=grow?length+32u*512u:length-32u*512u,
            .source_disk_start=start,.target_disk_start=start,
            .source_sector_bytes=512,.target_sector_bytes=512,.source_rdb={1,32,1,(uint32_t)source_cyl,512,1,0,2},
            .target_rdb={1,32,1,(uint32_t)(grow?source_cyl+1u:source_cyl-1u),512,1,0,2},.block_bytes=512,.reserved=2,.dos_type=0x50465303u};
        assert(!dolly_pfs_plugin_entry(&host,&request,&result));
        assert(result.plan && result.write_ready);
        request.plan=result.plan;
        request.phase=DOLLY_PLUGIN_STAGE;
        assert(!dolly_pfs_plugin_entry(&host,&request,&result) && result.view);
        dolly_block_close(result.view);
        request.phase=DOLLY_PLUGIN_RELEASE;
        assert(!dolly_pfs_plugin_entry(&host,&request,NULL));
    }
    dolly_block_close(target);dolly_block_close(source);
    free(dst);free(src);
    puts("PFS/3 stock plugin PLAN/STAGE/VERIFY passed; source drift, target geometry drift and wrong readback rejected.");
    return 0;
}
