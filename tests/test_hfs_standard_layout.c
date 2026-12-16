#include "dolly_hfs_standard_layout.h"
#include <assert.h>

static void check(const DollyHfsStandardLayout *p) {
    assert(p->total_blocks<=65535u && p->used_blocks<=p->total_blocks);
    assert(p->bitmap_sectors==(p->total_blocks+4095u)/4096u);
    assert(p->used_blocks+p->free_blocks==p->total_blocks);
    assert(p->allocation_start_sector==3u+p->bitmap_sectors);
    assert(p->allocation_start_sector+p->total_blocks*p->block_sectors<=p->alternate_mdb_sector);
    assert(p->alternate_mdb_sector==p->target_sectors-2u);
    assert(p->first_fork_block==p->catalog_blocks+p->overflow_blocks);
    assert(p->first_fork_block+p->fork_blocks==p->used_blocks);
}

int main(void) {
    DollyHfsPlusCatalogReport report={0};
    DollyHfsStandardLayout plan={0};
    assert(dolly_hfs_plan_standard_layout(&report,4096,&plan));
    report.ownership_verified=1;
    assert(!dolly_hfs_plan_standard_layout(&report,0,&plan));
    check(&plan);
    assert(plan.minimum_geometry_sectors==9 && plan.catalog_leaves==1);
    /* 32 MiB of contiguous file data cannot fit at 512 B because the
     * payload alone would need 65,536 blocks. The minimum grows the block. */
    report.files=1;
    for(unsigned i=0;i<DOLLY_HFS_LAYOUT_SIZE_CLASSES;i++)report.target_fork_blocks[i]=65536u>>i;
    assert(!dolly_hfs_plan_standard_layout(&report,0,&plan));
    check(&plan);
    assert(plan.block_sectors==4 && plan.fork_blocks==16384u);
    assert(dolly_hfs_plan_standard_layout(&report,plan.minimum_filedisk_sectors-1u,&plan));
    /* Maximum bounded catalog cannot exhaust the inline node bitmap. */
    report.files=DOLLY_HFS_PLUS_CATALOG_LIMIT-1u;
    assert(!dolly_hfs_plan_standard_layout(&report,0,&plan));
    check(&plan);
    assert(plan.catalog_records==3072u && plan.catalog_leaves==1024u && plan.catalog_index_nodes==117u);
    assert(plan.catalog_nodes==1142u);
    ++report.files;
    assert(dolly_hfs_plan_standard_layout(&report,0,&plan));
    --report.files;
    for(unsigned i=0;i<DOLLY_HFS_LAYOUT_SIZE_CLASSES;i++)report.target_fork_blocks[i]=UINT64_MAX;
    assert(dolly_hfs_plan_standard_layout(&report,0,&plan) && !plan.minimum_filedisk_sectors);
    return 0;
}
