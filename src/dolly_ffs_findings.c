#include "dolly_ffs_findings.h"
#include "dolly_format.h"
#include <stdio.h>

int dolly_ffs_review_relocation(const DollyFfsReport *plan,DollyFfsFinding emit,void *context) {
    char details[480];
    if(plan->shrink_payload_blocks || plan->shrink_file_list_blocks || plan->shrink_file_headers || plan->shrink_directory_headers || plan->shrink_auxiliary_blocks) {
        snprintf(details,sizeof(details),
                 "Dolly must move %lu file data blocks, %lu file-list extensions, %lu file headers, %lu directories and %lu cache/comment blocks to fit the target. "
                 "The source stays unchanged; file contents, pointers and ownership are verified on the clone.",
                 (unsigned long)plan->shrink_payload_blocks,
                 (unsigned long)plan->shrink_file_list_blocks,
                 (unsigned long)plan->shrink_file_headers,
                 (unsigned long)plan->shrink_directory_headers,
                 (unsigned long)plan->shrink_auxiliary_blocks);
        if(!emit(context,"OFS/FFS data relocation",details))return 0;
    }
    if(!plan->shrink_relocation_bitmap_ready)return 1;
    snprintf(details,sizeof(details),
             "Metadata beyond the destination boundary must move.\n"
             "Bitmap pages: %lu. Extension blocks: %lu.\n"
             "Planned destination blocks: %lu to %lu (first and last).\n"
             "%s",
             (unsigned long)plan->shrink_required_pages_outside,
             (unsigned long)plan->shrink_required_extensions_outside,
             (unsigned long)plan->shrink_first_relocation_slot,
             (unsigned long)plan->shrink_last_relocation_slot,
             (plan->shrink_payload_blocks || plan->shrink_file_list_blocks || plan->shrink_file_headers || plan->shrink_directory_headers || plan->shrink_auxiliary_blocks) ? "File block moves are listed separately." :
                                           "File data keeps its partition-relative block positions.");
    return emit(context,"FFS bitmap move",details);
}

static int add_grow_metadata_plan(const DollyFfsReport *report,DollyFfsFinding emit,void *context) {
    char message[460],available[21],page_first[21],page_last[21],ext_first[21],ext_last[21];
    uint64_t first,last;
    uint64_t count=(uint64_t)report->grow_bitmap_pages+report->grow_bitmap_extensions;
    dolly_format_decimal(available,report->grow_tail_available);
    if(!count)return 1;
    if(count>report->grow_tail_available) {
        char needed[21];
        dolly_format_decimal(needed,count);
        snprintf(message,sizeof(message),
                 "The bitmap needs %s new metadata blocks. The added range has %s after "
                 "reserving the planned root. This layout needs space elsewhere.",
                 needed,available);
        return emit(context,"FFS bitmap placement blocked",message);
    }
    if(report->grow_bitmap_pages) {
        if(!dolly_ffs_grow_metadata_block(report,0,0,&first) ||
           !dolly_ffs_grow_metadata_block(report,0,report->grow_bitmap_pages-1u,&last))return 0;
        dolly_format_decimal(page_first,first);
        dolly_format_decimal(page_last,last);
        snprintf(message,sizeof(message),"New bitmap pages: blocks %s to %s in order.\n"
                 "The planned root block is excluded from the assignment.",page_first,page_last);
        if(!emit(context,"FFS bitmap page placement",message))return 0;
    }
    if(report->grow_bitmap_extensions) {
        if(!dolly_ffs_grow_metadata_block(report,1,0,&first) ||
           !dolly_ffs_grow_metadata_block(report,1,report->grow_bitmap_extensions-1u,&last))return 0;
        dolly_format_decimal(ext_first,first);
        dolly_format_decimal(ext_last,last);
        snprintf(message,sizeof(message),"New bitmap extension blocks: %s to %s in order.\n"
                 "The planned root block is excluded from the assignment.",ext_first,ext_last);
        if(!emit(context,"FFS bitmap extension placement",message))return 0;
    }
    return 1;
}

int dolly_ffs_review_preview(const DollyFfsReport *report,DollyFfsFinding emit,void *context) {
    char message[480],total[40],used[40],minimum[40],limit[40],outside[40],highest[21];
    dolly_format_block_amount(total,report->blocks,report->block_bytes);
    dolly_format_block_amount(used,report->used,report->block_bytes);
    dolly_format_decimal(highest,report->highest_used);
    dolly_format_block_amount(minimum,report->minimum_blocks,report->block_bytes);
    dolly_format_block_amount(limit,report->target_blocks,report->block_bytes);
    dolly_format_block_amount(outside,report->used_outside_target,report->block_bytes);
    snprintf(message,sizeof(message),
             "Read-only FFS bitmap analysis (DOS/%lu).\n"
             "Filesystem block: %lu B.\n"
             "Source blocks: %s total, %s allocated incl. metadata.\n"
             "Highest occupied block: %s.\n"
             "Minimum blocks in place: %s.\n"
             "Destination blocks: %s.\n"
             "Occupied blocks outside destination: %s.",
             (unsigned long)(report->dos_type&255u),(unsigned long)report->block_bytes,
             total,used,highest,minimum,limit,outside);
    if(!emit(context,"FFS bitmap analysis",message))return 0;

    static const char *const placements[]={
        "current root", "free in the source", "in the added range",
        "occupied by FFS metadata", "occupied by a data or directory block"
    };

    if(report->grow_added_blocks) {
        char added[21],root[21];
        dolly_format_decimal(added,report->grow_added_blocks);
        dolly_format_decimal(root,report->grow_root_block);
        snprintf(message,sizeof(message),
                 "Grow by %s blocks. Planned root: %s (%s).\n"
                 "Additional bitmap blocks: %lu. Extension blocks: %lu.\n"
                 "Actual resizing also needs filesystem metadata changes.",
                 added,root,placements[report->grow_root_placement],
                 (unsigned long)report->grow_bitmap_pages,
                 (unsigned long)report->grow_bitmap_extensions);
        if(!emit(context,"FFS growth plan",message) ||
           !add_grow_metadata_plan(report,emit,context))return 0;
        if(report->grow_root_placement<=DOLLY_FFS_ROOT_NEW_SPACE &&
           (uint64_t)report->grow_bitmap_pages+report->grow_bitmap_extensions<=report->grow_tail_available) {
            snprintf(message,sizeof(message),
                     "Built %lu affected bitmap pages, bitmap extensions and the prospective root in memory. "
                     "Bitmap references match the allocation plan. The old root remains allocated.\n"
                     "Root parent references to update: %lu.%s",
                     (unsigned long)report->grow_preview_bitmap_pages,
                     (unsigned long)report->grow_root_children,
                     report->grow_boot_payload!=DOLLY_FFS_BOOT_UNCHECKED ?
                     "\nThe boot block preview points to the prospective root." : "");
            if(!emit(context,"FFS metadata preview",message))return 0;
            char used_after[40],free_after[40];
            dolly_format_block_amount(used_after,report->grow_preview_used,report->block_bytes);
            dolly_format_block_amount(free_after,report->grow_preview_free,report->block_bytes);
            snprintf(message,sizeof(message),
                     "Used blocks (including reserved): %s.\nFree blocks: %s.\n"
                     "The preview bitmap matches the planned allocation.",
                     used_after,free_after);
            if(!emit(context,"FFS allocation after growth",message))return 0;
            if(report->grow_boot_payload==DOLLY_FFS_BOOT_NONZERO &&
               !emit(context,"FFS boot payload",
                   "The source boot area contains data after the header. It may contain "
                   "custom startup code with fixed block addresses. Dolly preserves these bytes "
                   "in the preview but cannot verify that the code would work after resizing."))
                return 0;
            if(report->grow_boot_payload==DOLLY_FFS_BOOT_UNCHECKED &&
               !emit(context,"FFS boot payload",
                   "The boot area layout has not been checked for this filesystem block size."))
                return 0;
        }
    } else if(report->target_blocks<report->blocks) {
        if(!report->shrink_bitmap_pages) {
            snprintf(message,sizeof(message),
                     "The destination must have room for the reserved blocks and the filesystem.");
        } else if(report->shrink_discarded_outside || report->shrink_root_outside) {
            char remaining[21];
            uint64_t other=report->used_outside_target-report->shrink_discarded_outside-
                           (unsigned)report->shrink_root_outside;
            dolly_format_decimal(remaining,other);
            snprintf(message,sizeof(message),
                     "Detached bitmap blocks beyond the destination: %lu.\n"
                     "%sOther occupied blocks beyond the destination: %s.",
                     (unsigned long)report->shrink_discarded_outside,
                     report->shrink_root_outside ? "The original root is beyond the destination.\n" : "",
                     remaining);
        } else if(report->used_outside_target) {
            char first[21];
            dolly_format_decimal(first,report->first_outside_target);
            snprintf(message,sizeof(message),
                     "First occupied block outside destination: %s.\n"
                     "Occupied blocks outside the selected extent require relocation.",
                     first);
        } else {
            snprintf(message,sizeof(message),
                     "All occupied blocks fit inside the destination extent.\n"
                     "Actual resizing also needs filesystem metadata changes.");
        }
        if(!emit(context,"FFS shrink assessment",message))return 0;
        if(report->shrink_bitmap_pages) {
            snprintf(message,sizeof(message),
                     "Proposed root block: %lu (%s).\n"
                     "Bitmap for the target: %lu pages and %lu extension blocks.",
                     (unsigned long)report->shrink_root_block,
                     report->shrink_root_reuses_bitmap ? "reuses a detached bitmap block" :
                     placements[report->shrink_root_placement],
                     (unsigned long)report->shrink_bitmap_pages,
                     (unsigned long)report->shrink_bitmap_extensions);
            if(!emit(context,"FFS shrink metadata plan",message))return 0;
            if(report->shrink_first_required_bitmap_outside) {
                unsigned long pages=(unsigned long)report->shrink_required_pages_outside;
                unsigned long extensions=(unsigned long)report->shrink_required_extensions_outside;
                unsigned long slots=(unsigned long)report->shrink_relocation_slots;
                char locations[110]="";
                if(slots)
                    snprintf(locations,sizeof(locations),
                             "First and last proposed slots: %lu and %lu.\n",
                             (unsigned long)report->shrink_first_relocation_slot,
                             (unsigned long)report->shrink_last_relocation_slot);
                snprintf(message,sizeof(message),
                         "Required bitmap blocks beyond destination: %lu pages, %lu extensions.\n"
                         "First affected filesystem block: %lu (relative to the partition).\n"
                         "Free placement slots inside destination: %lu of %lu.\n%s"
                         "%s",
                         pages,extensions,(unsigned long)report->shrink_first_required_bitmap_outside,
                         slots,pages+extensions,locations,
                         report->shrink_relocation_bitmap_ready ?
                         "Relocated references and allocation checked in memory." :
                         "Bitmap relocation is a plan only.");
                if(!emit(context,"FFS bitmap relocation plan",message))return 0;
            }
            if(report->shrink_bitmap_preview_ready || report->shrink_relocation_bitmap_ready) {
                const char *boot=report->shrink_boot_payload==DOLLY_FFS_BOOT_NONZERO ?
                    "Boot pointer updated in memory. Custom startup data may need review." :
                    report->shrink_boot_payload==DOLLY_FFS_BOOT_EMPTY ?
                    "Boot pointer updated in memory." : "Boot layout unchecked for this block size.";
                snprintf(message,sizeof(message),
                         "Built the shortened bitmap in memory. Reclaimed bitmap blocks: %lu.\n"
                         "Root parent references to update: %lu.\n%s%s",
                         (unsigned long)report->shrink_reclaimed_blocks,
                         (unsigned long)report->shrink_root_children,
                         report->shrink_root_outside ? "The new root replaces the out-of-range root.\n" : "",
                         boot);
                if(!emit(context,"FFS shrink metadata preview",message))return 0;
                char used_after[40],free_after[40];
                dolly_format_block_amount(used_after,report->target_blocks-report->shrink_preview_free,
                                  report->block_bytes);
                dolly_format_block_amount(free_after,report->shrink_preview_free,report->block_bytes);
                snprintf(message,sizeof(message),
                         "Used blocks (including reserved): %s.\nFree blocks: %s.",
                         used_after,free_after);
                if(!emit(context,"FFS allocation after shrink",message))return 0;
            }
        }
    }

    return 1;
}
