#include "dolly_ofs_ffs.h"
#include "dolly_ffs_relocate.h"

int dolly_ofs_ffs_resize_ready(const DollyFfsReport *plan) {
    return (plan->grow_preview_bitmap_pages || plan->shrink_bitmap_preview_ready ||
            plan->shrink_relocation_bitmap_ready) &&
        (plan->grow_added_blocks ? plan->grow_boot_payload :
         plan->shrink_boot_payload)==DOLLY_FFS_BOOT_EMPTY;
}

const char *dolly_ofs_ffs_stage_resize(DollyBlockSource *input,uint64_t start,uint64_t source_length,
    uint64_t target_length,const DollyFfsReport *reviewed,DollyFfsReport *verified,DollyBlockSource **view) {
    DollyFfsReport plan;
    const char *error=dolly_ffs_open_resized_source(input,start,source_length,
        reviewed->block_bytes,reviewed->reserved_blocks,target_length,1,&plan,view);
    if(error)return error;
    if(plan.root_block!=reviewed->root_block || plan.used!=reviewed->used ||
       plan.grow_root_block!=reviewed->grow_root_block ||
       plan.shrink_root_block!=reviewed->shrink_root_block ||
       plan.shrink_root_reuses_bitmap!=reviewed->shrink_root_reuses_bitmap ||
       plan.shrink_relocation_bitmap_ready!=reviewed->shrink_relocation_bitmap_ready ||
       plan.shrink_relocation_slots!=reviewed->shrink_relocation_slots ||
       plan.shrink_relocation_fingerprint!=reviewed->shrink_relocation_fingerprint ||
       plan.shrink_payload_blocks!=reviewed->shrink_payload_blocks ||
       plan.shrink_file_list_blocks!=reviewed->shrink_file_list_blocks ||
       plan.shrink_file_headers!=reviewed->shrink_file_headers ||
       plan.shrink_directory_headers!=reviewed->shrink_directory_headers ||
       plan.shrink_auxiliary_blocks!=reviewed->shrink_auxiliary_blocks ||
       plan.shrink_payload_fingerprint!=reviewed->shrink_payload_fingerprint ||
       plan.dos_type!=reviewed->dos_type)
        error="The FFS resize plan changed during confirmation.";
    if(!error)
        error=dolly_ffs_analyze(*view,0,target_length,reviewed->block_bytes,reviewed->reserved_blocks,
                               plan.dos_type,target_length,verified);
    if(!error) {
        uint64_t root=plan.grow_added_blocks?plan.grow_root_block:plan.shrink_root_block;
        uint64_t free_blocks=plan.grow_added_blocks?plan.grow_preview_free:plan.shrink_preview_free;
        if(verified->root_block!=root || verified->blocks-verified->used!=free_blocks ||
           ((plan.dos_type&~UINT32_C(1))==UINT32_C(0x444f5306) &&
            verified->lnfs_used_blocks!=verified->used-verified->reserved_blocks))
            error="The resized FFS allocation does not match the plan.";
    }
    if(!error) {
        verified->shrink_payload_blocks=plan.shrink_payload_blocks;
        verified->shrink_file_list_blocks=plan.shrink_file_list_blocks;
        verified->shrink_file_headers=plan.shrink_file_headers;
        verified->shrink_directory_headers=plan.shrink_directory_headers;
        verified->shrink_auxiliary_blocks=plan.shrink_auxiliary_blocks;
    }
    if(error) {
        dolly_block_close(*view);
        *view=NULL;
    }
    return error;
}

int dolly_ofs_ffs_verify_resize(DollyBlockSource *target,uint64_t start,uint64_t length,
    const DollyFfsReport *expected) {
    DollyFfsReport verified;
    return ((!expected->shrink_payload_blocks && !expected->shrink_file_list_blocks && !expected->shrink_file_headers && !expected->shrink_directory_headers && !expected->shrink_auxiliary_blocks) || dolly_ffs_relocation_clean(target,start,length,
                            expected->block_bytes,expected->reserved_blocks,expected->dos_type)) &&
           !dolly_ffs_analyze(target,start,length,expected->block_bytes,expected->reserved_blocks,
                            expected->dos_type,length,&verified) &&
           verified.blocks==expected->blocks && verified.root_block==expected->root_block &&
           verified.used==expected->used &&
           verified.lnfs_used_blocks==expected->lnfs_used_blocks;
}
