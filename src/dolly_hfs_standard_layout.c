#include "dolly_hfs_standard_layout.h"

enum { BLOCK_LIMIT=65535, FIXED_SECTORS=5, BITS_PER_BITMAP_SECTOR=4096,
       LEAF_RECORDS_PER_NODE=3, INDEX_CHILDREN_PER_NODE=10 };

static uint32_t round_up(uint32_t n,uint32_t step) {
    return n/step+(n%step!=0);
}

static uint32_t layout_sectors(uint32_t blocks,uint32_t block_sectors) {
    return FIXED_SECTORS+round_up(blocks,BITS_PER_BITMAP_SECTOR)+blocks*block_sectors;
}

static uint32_t allocation_capacity(uint32_t sectors,uint32_t block_sectors) {
    uint32_t lo=0,hi=BLOCK_LIMIT;
    while(lo<hi) {
        uint32_t blocks=lo+(hi-lo+1)/2;
        if(layout_sectors(blocks,block_sectors)<=sectors)lo=blocks;
        else hi=blocks-1;
    }
    return lo;
}

static uint32_t planned_blocks(const DollyHfsPlusCatalogReport *report,
                               unsigned size_class,uint32_t catalog_nodes) {
    uint32_t block_sectors=1u<<size_class;
    uint64_t forks=report->target_fork_blocks[size_class];
    uint32_t metadata=round_up(catalog_nodes,block_sectors)+1; /* Empty overflow B-tree. */
    if(forks>BLOCK_LIMIT-metadata)return 0;
    return (uint32_t)forks+metadata;
}

const char *dolly_hfs_plan_standard_layout(const DollyHfsPlusCatalogReport *report,
                                          uint64_t target,DollyHfsStandardLayout *out) {
    if(!out)return "Missing HFS Standard layout report.";
    *out=(DollyHfsStandardLayout){0};
    if(!report || !report->ownership_verified ||
       (uint64_t)report->files+report->folders+1u>DOLLY_HFS_PLUS_CATALOG_LIMIT)
        return "A verified, bounded HFS Plus allocation report is required.";

    /* Give each directory/file an HFS thread. A 512-byte node has a
     * 14-byte descriptor plus two bytes per offset. Even a 31-byte
     * key and a 102-byte file record fit three to a leaf. Ten index
     * keys plus child pointers also fit. This deliberately reserves
     * more space than packing variable-size keys optimally. */
    uint32_t records=2u*(report->files+report->folders+1u);
    uint32_t leaves=round_up(records,LEAF_RECORDS_PER_NODE);
    uint32_t indexes=0,level=leaves;
    while(level>1) {
        level=round_up(level,INDEX_CHILDREN_PER_NODE);
        indexes+=level;
    }
    uint32_t catalog=1+leaves+indexes; /* One header node with inline node map. */
    if(catalog>2048u)return "HFS catalog exceeds the initial B-tree node-map limit.";

    uint32_t minimum=DOLLY_HFS_FILEDISK_LIMIT_SECTORS;
    for(unsigned i=0;i<DOLLY_HFS_LAYOUT_SIZE_CLASSES;i++) {
        uint32_t used=planned_blocks(report,i,catalog);
        if(used) {
            uint32_t sectors=layout_sectors(used,1u<<i);
            if(sectors<minimum)minimum=sectors;
        }
    }
    if(minimum==DOLLY_HFS_FILEDISK_LIMIT_SECTORS)
        return "Source cannot fit in a supported HFS Standard FileDisk below 2 GiB.";
    out->minimum_geometry_sectors=minimum;
    out->minimum_filedisk_sectors=minimum<DOLLY_HFS_FILEDISK_MIN_SECTORS?
                                DOLLY_HFS_FILEDISK_MIN_SECTORS:minimum;
    if(!target)target=out->minimum_filedisk_sectors;
    if(target>=DOLLY_HFS_FILEDISK_LIMIT_SECTORS)
        return "A ShapeShifter FileDisk must be smaller than 2 GiB.";
    if(target<out->minimum_filedisk_sectors)
        return "The selected target is smaller than the planned minimum.";

    /* Choose the smallest block size that can use the whole target
     * without leaving a gap large enough for another allocation block. */
    uint32_t sectors=(uint32_t)target;
    for(unsigned i=0;i<DOLLY_HFS_LAYOUT_SIZE_CLASSES;i++) {
        uint32_t block=1u<<i,used=planned_blocks(report,i,catalog);
        if(!used)continue;
        uint32_t total=allocation_capacity(sectors,block);
        if(total<used || (total==BLOCK_LIMIT && sectors-layout_sectors(total,block)>=block))continue;
        uint32_t cat_blocks=round_up(catalog,block);
        out->target_sectors=sectors;
        out->block_sectors=block;
        out->total_blocks=total;
        out->used_blocks=used;
        out->free_blocks=total-used;
        out->bitmap_sectors=round_up(total,BITS_PER_BITMAP_SECTOR);
        out->allocation_start_sector=3+out->bitmap_sectors;
        out->alternate_mdb_sector=sectors-2;
        out->catalog_records=records;
        out->catalog_leaves=leaves;
        out->catalog_index_nodes=indexes;
        out->catalog_nodes=catalog;
        out->catalog_blocks=cat_blocks;
        out->overflow_start_block=cat_blocks;
        out->overflow_blocks=1;
        out->first_fork_block=cat_blocks+1;
        out->fork_blocks=used-out->first_fork_block;
        return NULL;
    }
    return "No supported allocation geometry fits the selected target.";
}
