#ifndef DOLLY_SFS_LIVE_CENSUS_H
#define DOLLY_SFS_LIVE_CENSUS_H
#include "dolly_disk_vet.h"
#include "dolly_allocation_probe.h"

/* Private Alpha 13 read-only adapter. No public GUI, writer or plugin-ABI
 * changes. All positions are relative to the selected volume. A successful
 * report describes every allocated block; it does not attest file contents. */
enum { DOLLY_SFS_CENSUS_LEAVES=8, DOLLY_SFS_CENSUS_EXTENTS=128, DOLLY_SFS_CENSUS_BRANCHES=16,
       DOLLY_SFS_CENSUS_EDGES=DOLLY_SFS_CENSUS_LEAVES+DOLLY_SFS_CENSUS_BRANCHES-1 };
typedef struct DollySfsCensusRange { uint32_t first,blocks; } DollySfsCensusRange;
typedef struct DollySfsCensusExtent {
    uint32_t first,blocks,next,previous,owner,object_block,head,extent_block;
    uint16_t object_offset,extent_offset;
} DollySfsCensusExtent;
typedef struct DollySfsCensusLeaf {
    uint32_t block,pivot;
    unsigned count;
} DollySfsCensusLeaf;
typedef struct DollySfsCensusBranch {
    uint32_t block;
    unsigned edge,count;
} DollySfsCensusBranch;
typedef struct DollySfsCensusEdge {
    uint32_t block,pivot;
    unsigned leaf;
} DollySfsCensusEdge;
typedef struct DollySfsLiveCensus {
    DollySfsCensusRange *fixed;
    DollySfsCensusExtent *extents;
    unsigned fixed_count,extent_count,files,leaf_count,branched,edge_count;
    DollySfsCensusBranch branches[DOLLY_SFS_CENSUS_BRANCHES];
    DollySfsCensusEdge edges[DOLLY_SFS_CENSUS_EDGES];
    DollySfsCensusLeaf leaves[DOLLY_SFS_CENSUS_LEAVES];
    uint32_t blocks,bitmap,bitmap_pages,extent_tree,root_object;
} DollySfsLiveCensus;

/* Give an empty report. NULL result means success; otherwise nothing is
 * published. Source must stay quiescent; the census never writes. */
const char *dolly_sfs_live_census(DollyBlockSource *,const DollyVetLayout *,
                                 uint64_t volume_start,const DollyVetHooks *,
                                 DollySfsLiveCensus *);
void dolly_sfs_live_census_free(DollySfsLiveCensus *);
/* Alpha 13 read-only plan/stage seam. A byte-exact selected-volume SHA-256
 * plus geometry and exact materialized patch/move bytes bind the reviewed
 * plan. Do not copy structs with padding into the stamp. A source must
 * still be held quiescent until the view is closed. */
typedef struct DollySfsShrinkStamp { unsigned char bytes[32]; } DollySfsShrinkStamp;
const char *dolly_sfs_plan_census_shrink(DollyBlockSource *,const DollyVetLayout *,
    uint64_t source_geometry,uint64_t destination_geometry,uint64_t target_bytes,
    const DollyVetHooks *,DollySfsShrinkStamp *,DollySfsResizeReport *,unsigned *moves);
const char *dolly_sfs_stage_census_shrink(DollyBlockSource *,const DollyVetLayout *,
    uint64_t source_geometry,uint64_t destination_geometry,uint64_t target_bytes,
    const DollyVetHooks *,const DollySfsShrinkStamp *,DollyBlockSource **,
    DollySfsResizeReport *,unsigned *moves);
#endif
