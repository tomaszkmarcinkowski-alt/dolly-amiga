#include "dolly_plugin_runtime.h"
#include "dolly_pfs3_resize.h"
#include "dolly_format.h"
#include "dolly_sha256.h"

#include <stdio.h>
#include <stdlib.h>

struct DollyPluginPlan {
    DollyPfs3ResizePlan resize;
    const char *problem;
    uint64_t copy_length,copy_from,copy_to;
    DollyPfs3RdbGeometry copy_target_rdb;
    uint32_t copy_fingerprint,copy_target_fingerprint;
    int staged;
#ifdef DOLLY_PFS_RELOCATION_WRITER
    unsigned char source_digest[DOLLY_SHA256_BYTES], target_digest[DOLLY_SHA256_BYTES];
    DollyPfs3RdbGeometry relocated_from,relocated_to;
    uint64_t relocated_length,relocated_target_length;
#endif
#if defined(DOLLY_QA_PFS_RELOCATION_PREVIEW) || defined(DOLLY_PFS_RELOCATION_WRITER)
    uint32_t relocated_extents,relocated_blocks;
#endif
};

static DollyPfs3RdbGeometry geometry(const DollyPluginRdbGeometry *rdb,uint64_t start) {
    /* LowCyl zero can import the stored geometry. That handler path
     * needs separate qualification before writing. */
    if(!rdb->low_cyl || rdb->block_bytes!=512u || rdb->sectors_per_block!=1u || rdb->sector_origin)
        return (DollyPfs3RdbGeometry){0};
    return (DollyPfs3RdbGeometry){start,rdb->heads,rdb->blocks_per_track,rdb->low_cyl,rdb->high_cyl};
}

static const char *copy_plan(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    const uint64_t length=request->length,from=request->source_disk_start,to=request->target_disk_start;
    if(!request->source || length!=request->target_length)
        return "PFS/3 Smart Copy needs equal-size partitions.";
    if(request->phase==DOLLY_PLUGIN_VERIFY) {
        if(!plan || !plan->staged || length!=plan->copy_length || from!=plan->copy_from ||
           to!=plan->copy_to || request->start!=to)
            return "Invalid PFS/3 Smart Copy verification request.";
        return dolly_allocation_verify_copy(request->source,request->start,length,request->dos_type,
                                             request->block_bytes,plan->copy_target_fingerprint);
    }
    const int staging=request->phase==DOLLY_PLUGIN_STAGE;
    if(!result || request->start || dolly_block_size(request->source)!=length || !request->range)
        return "PFS/3 Smart Copy requires a bounded partition reader and a range callback.";
    if(staging) {
        if(!plan || plan->staged || length!=plan->copy_length || from!=plan->copy_from || to!=plan->copy_to)
            return "The PFS/3 Smart Copy extent changed during confirmation.";
    } else if(request->phase!=DOLLY_PLUGIN_PLAN || plan) {
        return "Invalid PFS/3 Smart Copy planning request.";
    }
    DollyAllocationReport report;
    uint32_t fingerprint;
    const char *error=dolly_pfs3_copy_plan(request->source,request->start,request->length,
        &report,request->progress,request->range,request->context,&fingerprint);
    if(error)return error;
    const DollyPfs3RdbGeometry source_rdb=geometry(&request->source_rdb,from);
    const DollyPfs3RdbGeometry target_rdb=geometry(&request->target_rdb,to);
    if(staging) {
        if(fingerprint!=plan->copy_fingerprint)return "The PFS/3 allocation changed during confirmation.";
        if(target_rdb.heads!=plan->copy_target_rdb.heads ||
           target_rdb.blocks_per_track!=plan->copy_target_rdb.blocks_per_track ||
           target_rdb.low_cyl!=plan->copy_target_rdb.low_cyl ||
           target_rdb.high_cyl!=plan->copy_target_rdb.high_cyl)
            return "The PFS/3 destination RDB changed during confirmation.";
        plan->copy_target_fingerprint=fingerprint;
        error=dolly_pfs3_copy_geometry(request->source,&source_rdb,&target_rdb,
                                       &result->view,&plan->copy_target_fingerprint);
        if(error)return error;
        plan->staged=1;
    } else {
        error=dolly_pfs3_copy_geometry(request->source,&source_rdb,&target_rdb,NULL,NULL);
        if(error)return error;
        plan=calloc(1,sizeof(*plan));
        if(!plan)return "Not enough memory for the PFS/3 Smart Copy plan.";
        plan->copy_length=length;
        plan->copy_from=from;
        plan->copy_to=to;
        plan->copy_target_rdb=target_rdb;
        plan->copy_fingerprint=fingerprint;
        result->plan=plan;
    }
    result->blocks=report.blocks;
    result->allocated=report.occupied;
    result->ranges=report.copy_ranges;
    result->block_bytes=report.block_bytes;
    result->dos_type=request->dos_type;
    result->fingerprint=fingerprint;
    return NULL;
}

static int review_limits(const DollyPluginRequest *request,const DollyPfs3ResizeReport *report,
                         const char *problem) {
    if(!request->finding)return 1;
    if(!dolly_pfs3_review_resize_limits(report,report->allocation.blocks?NULL:problem,
                                       request->finding,request->context))return 0;
    return !problem || !report->allocation.blocks ||
           request->finding(request->context,"PFS/3 staging refused",problem);
}

static const char *review_write_plan(const DollyPluginRequest *request,const DollyPfs3ResizeInput *input,
    DollyPluginResult *result,const DollyPfs3ResizePlan *plan) {
    const DollyPfs3ResizeReport *report=&plan->report;
    if(report->issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY) {
        result->write_requirements|=DOLLY_PLUGIN_REQUIRE_READBACK|DOLLY_PLUGIN_DELAY_IF_UNCONFIRMED;
        if(request->finding && !dolly_pfs3_review_geometry_update(plan,&input->to,
                                                                  request->finding,request->context))
            return "Cannot collect the PFS/3 geometry update review.";
    }
    if(plan->cleanup)
        result->write_requirements|=DOLLY_PLUGIN_REQUIRE_READBACK|DOLLY_PLUGIN_DELAY_WRITE_APPROVAL;
    if(!request->finding)return NULL;
    char free_space[40],deleted[220]="",details[460];
    dolly_format_block_amount(free_space,report->destination_free,512u);
    if(plan->cleanup) {
        snprintf(deleted,sizeof(deleted),
                 "\nProceed permanently omits %lu deleted-file entries from the clone. "
                 "Other recoverable entries and the source recycle bin are preserved.",
                 (unsigned long)report->deleted_cleanup_candidates);
    } else if(report->deleted_reused) {
        snprintf(deleted,sizeof(deleted),"\nDeleted-file entries pointing to allocated data: %lu.",
                 (unsigned long)report->deleted_reused);
    }
    snprintf(details,sizeof(details),
             "Free in bitmap after resize: %s.\nBitmap pages: %lu to %lu. "
             "Reserved blocks acquired: %lu. Released: %lu.%s",
             free_space,(unsigned long)report->source_bitmap_pages,
             (unsigned long)report->destination_bitmap_pages,(unsigned long)report->additional_reserved_blocks,
             (unsigned long)report->released_reserved_blocks,deleted);
    return request->finding(request->context,"PFS/3 resize details",details)?NULL:
        "Cannot collect the PFS/3 resize review.";
}

static int writable_layout(const DollyPluginRequest *request) {
    return request->block_bytes==512u && request->reserved==2u &&
           request->source_sector_bytes==512u && request->target_sector_bytes==512u;
}

#if defined(DOLLY_QA_PFS_RELOCATION_PREVIEW) || defined(DOLLY_PFS_RELOCATION_WRITER)
extern int dolly_pfs_relocation_open_preview(DollyBlockSource *,uint64_t,uint32_t,uint32_t,
                                               DollyBlockSource **,uint32_t *,uint32_t *);

static int exact_selected_extent(const DollyPfs3RdbGeometry *g,uint64_t length) {
    if(!g->heads || !g->blocks_per_track || !g->low_cyl || g->high_cyl<g->low_cyl ||
       g->start_bytes%512u || length%512u)return 0;
    const uint64_t cylinder=(uint64_t)g->heads*g->blocks_per_track;
    return cylinder && (g->start_bytes/512u)%cylinder==0 &&
           (g->start_bytes/512u)/cylinder==g->low_cyl && (length/512u)%cylinder==0 &&
           (length/512u)/cylinder==(uint64_t)g->high_cyl-g->low_cyl+1u;
}

#ifdef DOLLY_QA_PFS_RELOCATION_PREVIEW
static void qa_relocation_preview(const DollyPfs3ResizeInput *input,const DollyPfs3ResizeReport *report,
                                  uint32_t *extents,uint32_t *blocks) {
    if(report->issues!=DOLLY_PFS3_RESIZE_OCCUPIED_TAIL ||
       input->length/512u>DOLLY_PFS_RELOCATION_MAX_BLOCKS || input->target_length>=input->length ||
       !exact_selected_extent(&input->from,input->length) ||
       !exact_selected_extent(&input->to,input->target_length))return;
    DollyBlockSource *preview=NULL;
    (void)dolly_pfs_relocation_open_preview(input->source,input->start,(uint32_t)(input->length/512u),
        (uint32_t)(input->target_length/512u),&preview,extents,blocks);
    dolly_block_close(preview);
}

static int qa_render_relocation(const DollyPluginRequest *r,uint32_t extents,uint32_t blocks) {
    if(!r->finding || !extents)return 1;
    char details[210];
    snprintf(details,sizeof(details),
             "Verified relocation preview: %lu whole extents, %lu blocks. "
             "No writes are enabled. The source and destination remain unchanged.",
             (unsigned long)extents,(unsigned long)blocks);
    return r->finding(r->context,"PFS/3 relocation (QA preview only)",details);
}
#endif

#endif

#ifdef DOLLY_PFS_RELOCATION_WRITER
static int geometry_matches(DollyPfs3RdbGeometry a,DollyPfs3RdbGeometry b) {
    return a.start_bytes==b.start_bytes && a.heads==b.heads &&
           a.blocks_per_track==b.blocks_per_track && a.low_cyl==b.low_cyl && a.high_cyl==b.high_cyl;
}

typedef struct PfsResizeProgress {
    DollyPluginProgress notify;
    uint64_t done,total;
    unsigned base,last;
    int reported;
} PfsResizeProgress;

/* The bitmap callback has no context in ABI 11. The call is synchronous;
 * save and restore the active tracker so callbacks remain reentrant. */
static PfsResizeProgress *bitmap_tracker;

static void resize_progress(PfsResizeProgress *p,unsigned percent) {
    if(p && p->notify && (!p->reported || percent>p->last)) {
        p->reported=1;p->last=percent;
        p->notify(percent);
    }
}

static void resize_bitmap_progress(unsigned percent) {
    if(bitmap_tracker)resize_progress(bitmap_tracker,
        (percent<100u?percent:100u)*bitmap_tracker->base/100u);
}

static int read_digest(DollyBlockSource *source,uint64_t start,uint64_t length,
                       unsigned char digest[DOLLY_SHA256_BYTES],PfsResizeProgress *progress) {
    if(!source || start>dolly_block_size(source) ||
       length>dolly_block_size(source)-start || length%512u)return 0;
    unsigned char *buf=malloc(4096);
    if(!buf)return 0;
    DollySha256 sha;
    dolly_sha256_init(&sha);
    while(length) {
        size_t chunk=length<4096u?(size_t)length:4096u;
        if(dolly_block_read(source,start,buf,chunk).status!=DOLLY_BLOCK_OK) {
            free(buf);
            return 0;
        }
        dolly_sha256_update(&sha,buf,chunk);
        start+=chunk;
        length-=chunk;
        if(progress && progress->notify) {
            progress->done+=chunk;
            /* Both extents are bounded to the relocation writer's maximum.
             * Reserve 100 for successful checks, not just completed reads. */
            resize_progress(progress,progress->base+
                (unsigned)(progress->done*(99u-progress->base)/progress->total));
        }
    }
    free(buf);
    dolly_sha256_final(&sha,digest);
    return 1;
}

static int digest_matches(const unsigned char *a,const unsigned char *b) {
    for(unsigned i=0;i<DOLLY_SHA256_BYTES;i++)if(a[i]!=b[i])return 0;
    return 1;
}

static int open_relocation(const DollyPfs3ResizeInput *input,DollyBlockSource **view,uint32_t *extents,
                           uint32_t *blocks) {
    return !input->start && input->length==dolly_block_size(input->source) &&
           input->length/512u<=DOLLY_PFS_RELOCATION_MAX_BLOCKS && input->target_length<input->length &&
           exact_selected_extent(&input->from,input->length) &&
           exact_selected_extent(&input->to,input->target_length) &&
           dolly_pfs_relocation_open_preview(input->source,input->start,(uint32_t)(input->length/512u),
                           (uint32_t)(input->target_length/512u),view,extents,blocks) && *extents;
}
extern int dolly_pfs_relocation_audit_target(DollyBlockSource *,uint64_t,uint64_t,DollyPfsAuditNotify,void *);

static int clean_audit(void *ctx,DollyPfsAuditLevel level,uint32_t block,const char *msg) {
    (void)ctx;
    (void)block;
    (void)msg;
    return level!=DOLLY_PFS_AUDIT_ISSUE && level!=DOLLY_PFS_AUDIT_LIMIT;
}
#endif

static const char *preview(const DollyPluginRequest *request,DollyPluginResult *result) {
    if(request->phase!=DOLLY_PLUGIN_PREVIEW || !request->source || !result)
        return "Invalid PFS/3 preview request.";
    if(writable_layout(request) &&
       request->source_rdb.block_bytes==request->target_rdb.block_bytes &&
       request->source_rdb.sectors_per_block==request->target_rdb.sectors_per_block) {
        const DollyPfs3ResizeInput input={.source=request->source,.start=request->start,
            .length=request->length,.target_length=request->target_length,
            .from=geometry(&request->source_rdb,request->source_disk_start),
            .to=geometry(&request->target_rdb,request->target_disk_start)};
        DollyPfs3ResizeReport report;
        const char *problem=dolly_pfs3_inspect_resize(&input,&report,request->progress);
        return review_limits(request,&report,problem)?NULL:"Cannot collect the PFS/3 resize preview.";
    }
    DollyAllocationReport report;
    const char *error=dolly_allocation_probe(request->source,request->start,request->length,request->dos_type,
        request->block_bytes,request->reserved,request->target_length,&report,request->progress);
    if(error || !request->finding)return error;
    char occupied[40],outside[40],details[400];
    dolly_format_block_amount(occupied,report.occupied,report.block_bytes);
    dolly_format_block_amount(outside,report.outside_destination,report.block_bytes);
    snprintf(details,sizeof(details),
        "Occupied blocks: %s. Outside the destination extent: %s.\n"
        "A writable PFS/3 resize requires matching RDB block settings, 512-byte sectors and blocks, "
        "and two reserved sectors.",
        occupied,outside);
    return request->finding(request->context,"PFS/3 resize limits",details)?NULL:
        "Cannot collect the PFS/3 resize preview.";
}

static const char *resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    const DollyPfs3ResizeInput input={.source=request->source,.start=request->start,
        .length=request->length,.target_length=request->target_length,
        .from=geometry(&request->source_rdb,request->source_disk_start),
        .to=geometry(&request->target_rdb,request->target_disk_start)};
    switch(request->phase) {
    case DOLLY_PLUGIN_PLAN:
    case DOLLY_PLUGIN_PREVIEW:
        if(!request->source || !result ||
           (request->operation==DOLLY_PLUGIN_GROW_SLOT && request->target_length<=request->length) ||
           (request->operation==DOLLY_PLUGIN_SHRINK_SLOT && request->target_length>=request->length))
            break;
        if(request->phase==DOLLY_PLUGIN_PREVIEW) {
            DollyPfs3ResizeReport report;
            const char *problem=dolly_pfs3_inspect_resize(&input,&report,request->progress);
#ifdef DOLLY_QA_PFS_RELOCATION_PREVIEW
            uint32_t extents=0,blocks=0;
            if(problem && request->operation==DOLLY_PLUGIN_SHRINK_SLOT)
                qa_relocation_preview(&input,&report,&extents,&blocks);
            if(!qa_render_relocation(request,extents,blocks))return "Cannot collect PFS/3 relocation preview.";
#endif
            return review_limits(request,&report,problem)?NULL:"Cannot collect the PFS/3 resize preview.";
        }
        plan=calloc(1,sizeof(*plan));
        if(!plan)return "Not enough memory for the PFS/3 resize plan.";
#ifdef DOLLY_PFS_RELOCATION_WRITER
        PfsResizeProgress progress={0};
        const int report_relocation=request->progress && !input.start &&
            request->operation==DOLLY_PLUGIN_SHRINK_SLOT &&
            request->recovery_choice==DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS &&
            input.length/512u<=DOLLY_PFS_RELOCATION_MAX_BLOCKS && input.target_length<input.length;
        if(report_relocation) {
            progress=(PfsResizeProgress){.notify=request->progress,.total=input.length+input.target_length,.base=15u};
            PfsResizeProgress *previous=bitmap_tracker;
            resize_progress(&progress,0u);
            bitmap_tracker=&progress;
            plan->problem=dolly_pfs3_plan_resize(&input,&plan->resize,resize_bitmap_progress);
            bitmap_tracker=previous;
        } else
#endif
            plan->problem=dolly_pfs3_plan_resize(&input,&plan->resize,request->progress);
        if(plan->resize.write_ready) {
            const char *error=review_write_plan(request,&input,result,&plan->resize);
            if(error) {
                free(plan);
                return error;
            }
        }
#ifdef DOLLY_QA_PFS_RELOCATION_PREVIEW
        if(!plan->resize.write_ready && request->operation==DOLLY_PLUGIN_SHRINK_SLOT)
            qa_relocation_preview(&input,&plan->resize.report,&plan->relocated_extents,&plan->relocated_blocks);
#endif
        result->write_ready=plan->resize.write_ready;
#ifdef DOLLY_PFS_RELOCATION_WRITER
        if(!result->write_ready && request->operation==DOLLY_PLUGIN_SHRINK_SLOT &&
           request->recovery_choice==DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS &&
           plan->resize.report.issues==DOLLY_PFS3_RESIZE_OCCUPIED_TAIL) {
            DollyBlockSource *view=NULL;
            uint32_t extents=0,blocks=0;
            if(open_relocation(&input,&view,&extents,&blocks) &&
               read_digest(input.source,input.start,input.length,plan->source_digest,&progress) &&
               read_digest(view,0,input.target_length,plan->target_digest,&progress)) {
                plan->relocated_extents=extents;
                plan->relocated_blocks=blocks;
                plan->relocated_from=input.from;
                plan->relocated_to=input.to;
                plan->relocated_length=input.length;
                plan->relocated_target_length=input.target_length;
                if(request->finding && !request->finding(request->context,"PFS/3 block relocation",
                   "Whole live file extents will be moved. Destination readback is mandatory.")) {
                    dolly_block_close(view);
                    free(plan);
                    return "Cannot collect PFS/3 relocation review.";
                }
                snprintf(result->plan_details,sizeof(result->plan_details),
                         "PFS/3: moving %lu whole extents (%lu blocks).",
                         (unsigned long)extents,(unsigned long)blocks);
                result->write_ready=1;
                result->write_requirements=DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK | DOLLY_PLUGIN_REQUIRE_READBACK;
            }
            dolly_block_close(view);
        }
#endif
#ifdef DOLLY_PFS_RELOCATION_WRITER
        if(result->write_ready)resize_progress(&progress,100u);
#endif
        result->plan=plan;
        return NULL;
    case DOLLY_PLUGIN_RENDER_PREVIEW:
#ifdef DOLLY_QA_PFS_RELOCATION_PREVIEW
        if(plan && !plan->staged && !qa_render_relocation(request,plan->relocated_extents,plan->relocated_blocks))
            return "Cannot collect PFS/3 relocation preview.";
#endif
        if(plan && !plan->staged)
            return review_limits(request,&plan->resize.report,plan->problem)?NULL:
                "Cannot collect the PFS/3 resize preview.";
        break;
    case DOLLY_PLUGIN_STAGE:
#ifdef DOLLY_QA_PFS_RELOCATION_PREVIEW
        if(plan && plan->relocated_extents)return "PFS/3 relocation is preview only.";
#endif
#ifdef DOLLY_PFS_RELOCATION_WRITER
        if(plan && plan->relocated_extents) {
            unsigned char hash[DOLLY_SHA256_BYTES];
            uint32_t extents=0,blocks=0;
            DollyBlockSource *view=NULL;
            if(!result || !request->source || plan->staged ||
               request->recovery_choice!=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS ||
               plan->relocated_length!=input.length || plan->relocated_target_length!=input.target_length ||
               !geometry_matches(plan->relocated_from,input.from) || !geometry_matches(plan->relocated_to,input.to))
                return "PFS/3 relocation source or selected destination changed after review.";
            PfsResizeProgress progress={.notify=request->progress,.total=input.length+input.target_length};
            resize_progress(&progress,0u);
            if(!read_digest(input.source,input.start,input.length,hash,&progress) || !digest_matches(hash,plan->source_digest) ||
               !open_relocation(&input,&view,&extents,&blocks) ||
               extents!=plan->relocated_extents || blocks!=plan->relocated_blocks ||
               !read_digest(view,0,input.target_length,hash,&progress) || !digest_matches(hash,plan->target_digest)) {
                dolly_block_close(view);
                return "PFS/3 relocation source or selected destination changed after review.";
            }
            result->view=view;
            plan->staged=1;
            resize_progress(&progress,100u);
            return NULL;
        }
#endif
        if(plan && !plan->staged && request->source && result) {
            const char *error=dolly_pfs3_restage_resize(&input,&plan->resize,&result->view);
            if(!error)plan->staged=1;
            return error;
        }
        break;
    case DOLLY_PLUGIN_VERIFY:
#ifdef DOLLY_PFS_RELOCATION_WRITER
        if(plan && plan->relocated_extents) {
            unsigned char hash[DOLLY_SHA256_BYTES];
            return plan->staged && request->start==input.to.start_bytes &&
                geometry_matches(plan->relocated_to,input.to) &&
                plan->relocated_target_length==request->length &&
                read_digest(input.source,input.start,input.length,hash,NULL) && digest_matches(hash,plan->target_digest) &&
                dolly_pfs_relocation_audit_target(input.source,input.start,input.length,clean_audit,NULL) ?
                NULL : "Cannot verify the relocated PFS/3 destination.";
        }
#endif
        if(plan && plan->staged && request->source)
            return dolly_pfs3_verify_staged_resize(request->source,request->start,request->length,&plan->resize)?
                NULL:"Cannot verify resized PFS/3 metadata on the destination.";
        break;
    }
    return "Incomplete PFS/3 resize request.";
}

const char *dolly_pfs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) || (dolly_plugin_host && dolly_plugin_host!=services) || !request)
        return "Invalid PFS/3 plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=dolly_plugin_host;
    dolly_plugin_host=services;
    const char *error="Unsupported PFS/3 plugin operation.";
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(request->plan);
        previous=NULL;
        error=NULL;
    } else if(request->dos_type!=UINT32_C(0x50465303)) {
        error="Unsupported PFS/3 DosType.";
    } else if(request->operation==DOLLY_PLUGIN_PREVIEW_SLOT) {
        error=preview(request,result);
    } else if(request->block_bytes!=512u || request->reserved!=2u ||
              (request->phase!=DOLLY_PLUGIN_RENDER_PREVIEW && !writable_layout(request))) {
        error="PFS/3 requires 512-byte sectors and blocks and two reserved sectors.";
    } else if(request->operation==DOLLY_PLUGIN_COPY_SLOT) {
        error=copy_plan(request,result);
    } else if(request->operation==DOLLY_PLUGIN_GROW_SLOT || request->operation==DOLLY_PLUGIN_SHRINK_SLOT) {
        error=resize(request,result);
    }
    dolly_plugin_host=!error && result && result->view?services:previous;
    return error;
}
