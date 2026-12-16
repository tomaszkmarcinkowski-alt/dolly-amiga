/* Compile with host BlockSource, not native runtime interposition. */
#include "dolly_plugin_runtime.h"
#include <assert.h>

const DollyPluginHost *dolly_plugin_host;
int dolly_plugin_host_compatible(const DollyPluginHost *s) {return s!=NULL;}
extern const char *dolly_ffs_plugin_entry(const DollyPluginHost *,const DollyPluginRequest *,DollyPluginResult *);

void test_ffs_relocation_host_grant(DollyBlockSource *source,uint64_t start,uint64_t length,
                                    uint64_t smaller,uint32_t bytes,uint32_t type,uint64_t ordinary) {
    const DollyPluginHost host={0};
    DollyPluginRequest q={.phase=DOLLY_PLUGIN_PLAN,.operation=DOLLY_PLUGIN_SHRINK_SLOT,
        .source=source,.start=start,.length=length,.target_length=smaller,
        .source_sector_bytes=512,.target_sector_bytes=512,.block_bytes=bytes,.reserved=2,.dos_type=type};
    DollyPluginResult r;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r));
    assert(r.plan && !r.write_ready && !r.write_requirements);
    q.plan=r.plan;q.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_ffs_plugin_entry(&host,&q,NULL));
    q.plan=NULL;q.phase=DOLLY_PLUGIN_PLAN;q.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r));
    assert(r.plan && r.write_ready &&
           r.write_requirements==(DOLLY_PLUGIN_REQUIRE_READBACK | DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK));
    q.plan=r.plan;q.phase=DOLLY_PLUGIN_STAGE;q.recovery_choice=0;
    assert(dolly_ffs_plugin_entry(&host,&q,&r) && !r.view);
    q.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r) && r.view);
    dolly_block_close(r.view);
    q.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_ffs_plugin_entry(&host,&q,NULL));
    q.plan=NULL;q.phase=DOLLY_PLUGIN_PLAN;q.operation=DOLLY_PLUGIN_GROW_SLOT;q.recovery_choice=0;
    q.target_length=q.length+128u*512u;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r));
    assert(r.plan && r.write_ready && !r.write_requirements);
    q.plan=r.plan;q.phase=DOLLY_PLUGIN_STAGE;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r) && r.view);
    dolly_block_close(r.view);
    q.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_ffs_plugin_entry(&host,&q,NULL));
    q.plan=NULL;q.phase=DOLLY_PLUGIN_PLAN;q.operation=DOLLY_PLUGIN_SHRINK_SLOT;q.recovery_choice=0;
    q.target_length=ordinary;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r));
    assert(r.plan && r.write_ready && !r.write_requirements);
    q.plan=r.plan;q.phase=DOLLY_PLUGIN_STAGE;
    assert(!dolly_ffs_plugin_entry(&host,&q,&r) && r.view);
    dolly_block_close(r.view);
    q.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_ffs_plugin_entry(&host,&q,NULL));
}

#ifndef DOLLY_TEST_EMBED_FFS_PLUGIN_GRANT
int main(int argc,char **argv) {
    assert(argc==2);
    DollyBlockSource *source=NULL;
    assert(dolly_block_open_file(argv[1],&source)==DOLLY_BLOCK_OK);
    const uint64_t length=dolly_block_size(source);
    test_ffs_relocation_host_grant(source,0,length,704u*512u,512u,0x444f5303u,length-32u*512u);
    dolly_block_close(source);
    return 0;
}
#endif
