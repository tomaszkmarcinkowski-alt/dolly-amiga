#include "dolly_pfs3_resize.h"
#include "dolly_format.h"

#include <stdio.h>
#include <string.h>

static const char *stage_resize(const DollyPfs3ResizeInput *input,
    const DollyPfs3ResizeReport *reviewed,DollyPfs3ResizeReport *report,DollyBlockSource **view,
    void (*progress)(unsigned)) {
    const DollyPfs3RdbGeometry *from=input->from.heads?&input->from:NULL;
    const DollyPfs3RdbGeometry *to=input->to.heads?&input->to:NULL;
    if(reviewed)
        return dolly_pfs3_stage_cleanup_resize(input->source,input->start,input->length,
            input->target_length,from,to,reviewed,report,view);
    return dolly_pfs3_preview_rdb_resize(input->source,input->start,input->length,
        input->target_length,from,to,report,view,progress);
}

const char *dolly_pfs3_inspect_resize(const DollyPfs3ResizeInput *input,
    DollyPfs3ResizeReport *report,void (*progress)(unsigned)) {
    DollyBlockSource *view=NULL;
    const char *error=stage_resize(input,NULL,report,&view,progress);
    dolly_block_close(view);
    return error;
}

const char *dolly_pfs3_plan_resize(const DollyPfs3ResizeInput *input,
    DollyPfs3ResizePlan *plan,void (*progress)(unsigned)) {
    *plan=(DollyPfs3ResizePlan){0};
    const char *error=dolly_pfs3_inspect_resize(input,&plan->report,progress);
    if(error && (plan->report.issues&DOLLY_PFS3_RESIZE_DELETED_TAIL) &&
       plan->report.deleted_cleanup_candidates) {
        DollyPfs3ResizeReport cleanup;
        DollyBlockSource *view=NULL;
        error=stage_resize(input,&plan->report,&cleanup,&view,NULL);
        dolly_block_close(view);
        if(!error) {
            plan->report=cleanup;
            plan->cleanup=1;
        }
    }
    plan->write_ready=error==NULL;
    return error;
}

const char *dolly_pfs3_restage_resize(const DollyPfs3ResizeInput *input,
    const DollyPfs3ResizePlan *plan,DollyBlockSource **view) {
    DollyPfs3ResizeReport checked;
    const DollyPfs3ResizeReport *reviewed=&plan->report;
    *view=NULL;
    if(!plan->write_ready)return "The PFS/3 resize plan is for preview only.";
    if(input->length!=(uint64_t)reviewed->allocation.blocks*512u ||
       input->target_length!=(uint64_t)reviewed->destination_blocks*512u)
        return "The PFS/3 resize extent changed during confirmation.";
    const char *error=stage_resize(input,plan->cleanup?reviewed:NULL,&checked,view,NULL);
    if(error)return error;
    if(checked.issues!=reviewed->issues || checked.metadata_fingerprint!=reviewed->metadata_fingerprint ||
       checked.staged_metadata_fingerprint!=reviewed->staged_metadata_fingerprint) {
        dolly_block_close(*view);
        *view=NULL;
        return "The PFS/3 resize plan changed during confirmation.";
    }
    return NULL;
}

int dolly_pfs3_verify_staged_resize(DollyBlockSource *target,uint64_t start,uint64_t length,
    const DollyPfs3ResizePlan *plan) {
    DollyPfs3ResizeReport checked;
    const uint32_t geometry=plan->report.issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY;
    return plan->write_ready && length==(uint64_t)plan->report.destination_blocks*512u &&
           !dolly_pfs3_resize_preview(target,start,length,length,&checked,NULL) &&
           checked.issues==geometry && (!geometry || checked.stored_geometry_valid) &&
           checked.metadata_fingerprint==plan->report.staged_metadata_fingerprint;
}

int dolly_pfs3_review_geometry_update(const DollyPfs3ResizePlan *plan,
    const DollyPfs3RdbGeometry *target,DollyPfs3ResizeFinding emit,void *context) {
    const DollyPfs3ResizeReport *report=&plan->report;
    char message[460];
    snprintf(message,sizeof(message),
        "Stored source geometry: %lu heads, %lu blocks per track, cylinders %lu to %lu.\n"
        "Geometry written into the clone: %lu heads, %lu blocks per track, cylinders %lu to %lu.\n"
        "The destination PART record is preserved. Read-back verification is required.",
        (unsigned long)report->stored_heads,(unsigned long)report->stored_blocks_per_track,
        (unsigned long)report->stored_low_cyl,(unsigned long)report->stored_high_cyl,
        (unsigned long)target->heads,(unsigned long)target->blocks_per_track,
        (unsigned long)target->low_cyl,(unsigned long)target->high_cyl);
    return emit(context,"PFS/3 geometry update",message);
}

int dolly_pfs3_review_resize_limits(const DollyPfs3ResizeReport *plan,const char *problem,
    DollyPfs3ResizeFinding emit,void *context) {
    /* Allow the full numeric summary and every applicable finding at once. */
    char message[1536],target[40],free_space[40];
    if(problem)return emit(context,"PFS/3 resize limits",problem);
    uint32_t issues=plan->issues;
    dolly_format_block_amount(target,plan->destination_blocks,plan->allocation.block_bytes);
    if(issues&(DOLLY_PFS3_RESIZE_OCCUPIED_TAIL|DOLLY_PFS3_RESIZE_SPARSE_BITMAP))
        strcpy(free_space,"unavailable");
    else dolly_format_block_amount(free_space,plan->destination_free,plan->allocation.block_bytes);
    const int written=snprintf(message,sizeof(message),
        "%s to %s blocks. Projected free blocks: %s.\n"
        "Bitmap pages: %lu -> %lu. Destination index blocks: %lu (limit %lu).\n"
        "Reserved blocks needed: %lu. Released: %lu. Free in reserved bitmap: %lu; root: %lu (%lu B each).\n"
        "Deleted-file entries read: %lu. Pointing to allocated data: %lu. Beyond destination: %lu.\n"
        "Special directory entries excluded from the ownership check: %lu.\n"
        "Entries passing the preliminary cleanup check: %lu.\n"
        "%s%s%s%s%s%s%s%s%s%s%s%s%s%s%s",
        plan->destination_blocks>plan->allocation.blocks?"Grow":"Shrink",target,free_space,
        (unsigned long)plan->source_bitmap_pages,(unsigned long)plan->destination_bitmap_pages,
        (unsigned long)plan->destination_index_blocks,(unsigned long)plan->index_limit,
        (unsigned long)plan->additional_reserved_blocks,
        (unsigned long)plan->released_reserved_blocks,
        (unsigned long)plan->bitmap_reserved_free,(unsigned long)plan->declared_reserved_free,
        (unsigned long)plan->reserved_block_bytes,
        (unsigned long)plan->deleted_entries,(unsigned long)plan->deleted_reused,
        (unsigned long)plan->deleted_outside,
        (unsigned long)plan->special_entries_unchecked,
        (unsigned long)plan->deleted_cleanup_candidates,
        issues&DOLLY_PFS3_RESIZE_RESERVED_AREA?"Destination would leave too little space beyond the reserved area.\n":"",
        issues&DOLLY_PFS3_RESIZE_OCCUPIED_TAIL?"Occupied blocks would be lost.\n":"",
        issues&DOLLY_PFS3_RESIZE_INDEX_LIMIT?"The bitmap would exceed the supported index layout.\n":"",
        issues&DOLLY_PFS3_RESIZE_RESERVE_SHORT?"The bitmap has too few free reserved blocks.\n":"",
        issues&DOLLY_PFS3_RESIZE_SPARSE_BITMAP?"The source has missing bitmap pages.\n":"",
        issues&DOLLY_PFS3_RESIZE_FREE_MARGIN?"The result would fall below the source free-space margin.\n":"",
        issues&DOLLY_PFS3_RESIZE_RESERVE_COUNT?"The reserved bitmap free count disagrees with the root.\n":"",
        issues&DOLLY_PFS3_RESIZE_DELETED_TAIL?"Deleted-file references extend beyond the destination.\n":"",
        issues&DOLLY_PFS3_RESIZE_DELETED_MAP?"Deleted-file metadata could not be fully verified.\n":"",
        issues&DOLLY_PFS3_RESIZE_SHARED_DELETED_ANODE?"Deleted-file entries share allocation metadata.\n":"",
        issues&DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE?"A live file and a deleted entry share allocation metadata.\n":"",
        (plan->deleted_outside || plan->deleted_reused) && !plan->directory_tree_verified?
            "Directory reachability could not be verified.\n":"",
        issues&DOLLY_PFS3_RESIZE_PENDING?"The source has a postponed metadata operation.\n":"",
        issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY?
            (plan->stored_geometry_valid?"Stored PFS/3 geometry matches the source size.\n":
             "Stored PFS/3 geometry is missing, unsupported, or disagrees with the source size.\n"):"",
        issues?"Preview only.":"Allocation and deleted-file references fit these limits. Preview only.");
    if(written<0 || (size_t)written>=sizeof(message))
        return emit(context,"PFS/3 resize limits","Resize details could not be displayed. Preview only.");
    return emit(context,"PFS/3 resize limits",message);
}
