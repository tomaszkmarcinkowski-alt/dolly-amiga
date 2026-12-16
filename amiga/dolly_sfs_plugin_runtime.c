#include "dolly_plugin_runtime.h"
#include "dolly_allocation_probe.h"

#include "dolly_format.h"
#include "../src/dolly_sfs_live_census.h"
#include "dolly_sha256.h"
#include <string.h>

#include <stdio.h>
#include <stdlib.h>

struct DollyPluginPlan {
    uint64_t from,to,length,target_length;
    uint32_t dos_type,block_bytes,source_fingerprint,target_fingerprint;
    int staged;
    unsigned moved_extents;
    DollySfsShrinkStamp relocation_stamp;
    unsigned char projected_digest[DOLLY_SHA256_BYTES];
    DollySfsResizeReport resize;
    const char *resize_problem;
    DollySfsResizeReport direct_resize;
    uint32_t recovery_options,recovery_choice,released;
    DollyBlockSource *working_source;
    char recovery_details[512];
};

static const char *smart_copy(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(plan);
        return NULL;
    }
    const uint32_t type=request->dos_type,width=request->block_bytes;
    const uint64_t from=request->source_disk_start,to=request->target_disk_start,length=request->length;
    if(!request->source || !dolly_sfs_supported_block_size(type,width) ||
       request->source_sector_bytes!=512u || request->target_sector_bytes!=512u ||
       length!=request->target_length)
        return "Unsupported SFS Smart Copy geometry.";

    if(request->phase==DOLLY_PLUGIN_VERIFY) {
        if(!plan || !plan->staged || type!=plan->dos_type || width!=plan->block_bytes ||
           length!=plan->length || from!=plan->from || to!=plan->to || request->start!=to)
            return "Invalid SFS Smart Copy verification request.";
        return dolly_allocation_verify_copy(request->source,request->start,length,type,width,
                                             plan->target_fingerprint);
    }
    if(!result || request->start || dolly_block_size(request->source)!=length || !request->range)
        return "SFS Smart Copy requires a bounded partition reader and a range callback.";
    const int staging=request->phase==DOLLY_PLUGIN_STAGE;
    if(staging) {
        if(!plan || plan->staged || from!=plan->from || to!=plan->to || length!=plan->length ||
           type!=plan->dos_type || width!=plan->block_bytes)
            return "The SFS Smart Copy extent changed during confirmation.";
    } else if(request->phase!=DOLLY_PLUGIN_PLAN || plan) {
        return "Invalid SFS Smart Copy planning request.";
    }

    DollyAllocationReport report;
    uint32_t fingerprint;
    const int relocating=staging && from!=to;
    const char *error=dolly_sfs_copy_plan(request->source,from,type,width,&report,request->progress,
        relocating?NULL:request->range,request->context,&fingerprint);
    if(error)return error;

    if(staging) {
        if(fingerprint!=plan->source_fingerprint)
            return "The SFS allocation metadata changed during confirmation.";
        uint32_t target_fingerprint=fingerprint;
        if(relocating) {
            DollyBlockSource *view=NULL;
            DollyAllocationReport moved;
            error=dolly_sfs_open_relocated_source(request->source,0,length,from,to,type,width,&view);
            if(!error)
                error=dolly_sfs_copy_plan(view,to,type,width,&moved,NULL,request->range,
                                           request->context,&target_fingerprint);
            if(!error && (moved.blocks!=report.blocks || moved.occupied!=report.occupied ||
                          moved.copy_ranges!=report.copy_ranges))
                error="The staged SFS allocation differs from the confirmed copy plan.";
            if(error) {
                dolly_block_close(view);
                return error;
            }
            result->view=view;
        }
        plan->target_fingerprint=target_fingerprint;
        plan->staged=1;
    } else {
        plan=calloc(1,sizeof(*plan));
        if(!plan)return "Not enough memory for the SFS Smart Copy plan.";
        *plan=(DollyPluginPlan){.from=from,.to=to,.length=length,.dos_type=type,
            .block_bytes=width,.source_fingerprint=fingerprint};
        result->plan=plan;
    }
    result->blocks=report.blocks;
    result->allocated=report.occupied;
    result->ranges=report.copy_ranges;
    result->block_bytes=report.block_bytes;
    result->dos_type=type;
    result->fingerprint=fingerprint;
    return NULL;
}

static int review_resize(const DollyPluginRequest *request,const DollySfsResizeReport *report,
                         const char *problem) {
    if(!request->finding)return 1;
    if(problem && !request->finding(request->context,"SFS resize blocked",problem))return 0;
    const uint32_t width=request->block_bytes;
    char details[460];
    if(!problem) {
        char free_space[40];
        dolly_format_block_amount(free_space,report->allocation.blocks-report->allocation.occupied,width);
        snprintf(details,sizeof(details),
                 "Free after resize: %s.\nBitmap pages: %lu to %lu. Start block: %lu to %lu.",
                 free_space,(unsigned long)report->source_bitmap_pages,
                 (unsigned long)report->destination_bitmap_pages,(unsigned long)report->source_bitmap_block,
                 (unsigned long)report->destination_bitmap_block);
        if(!request->finding(request->context,"SFS resize details",details))return 0;
    }
    if(!report->recycled_files)return 1;
    char allocated[40];
    dolly_format_block_amount(allocated,report->recycled_blocks,width);
    if(report->recycled_tail_verified && report->placement_minimum &&
       report->placement_minimum_without_recycled) {
        char tail[40],current[40],smaller[40];
        dolly_format_block_amount(tail,report->recycled_tail_blocks,width);
        dolly_format_block_amount(current,report->placement_minimum,width);
        dolly_format_block_amount(smaller,report->placement_minimum_without_recycled,width);
        snprintf(details,sizeof(details),
                 "Recycle bin: %lu files, %s allocated. Verified recycled file data beyond the new boundary: %s.\n"
                 "Minimum by block placement: %s with the bin intact, %s without its file data.",
                 (unsigned long)report->recycled_files,allocated,tail,current,smaller);
    } else {
        snprintf(details,sizeof(details),"Recycle bin: %lu files, %s allocated.%s",
                 (unsigned long)report->recycled_files,allocated,problem?
                 " Recycled data beyond the new boundary could not be fully verified.":
                 " The selected size fits with the recycle bin intact.");
    }
    return request->finding(request->context,"SFS recycle bin",details);
}

static const char *open_resize_view(const DollyPluginRequest *request,uint32_t choice,
    DollyBlockSource **view,DollySfsResizeReport *report,uint32_t *released) {
    const uint64_t from=request->source_disk_start,to=request->target_disk_start;
    *released=0;
    if(choice==DOLLY_PLUGIN_RECYCLE_DIRECT)
        return dolly_sfs_open_without_recycled(request->source,request->start,request->length,from,to,
            request->target_length,request->dos_type,request->block_bytes,report,released,view);
    if(choice==DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE)
        return dolly_sfs_open_purged_source(request->source,request->working_source,request->start,
            from,request->length,to,request->target_length,request->dos_type,request->block_bytes,
            report,released,view);
    return dolly_sfs_open_resized_source(request->source,request->start,request->length,from,to,
        request->target_length,request->dos_type,request->block_bytes,view,report,request->progress);
}

static int same_resize(const DollySfsResizeReport *left,const DollySfsResizeReport *right) {
    return left->source_fingerprint==right->source_fingerprint &&
           left->staged_fingerprint==right->staged_fingerprint;
}

static void offer_recovery(const DollyPluginRequest *request,DollyPluginPlan *plan,DollyPluginResult *result) {
    DollyBlockSource *view=NULL;
    const char *direct_error=open_resize_view(request,DOLLY_PLUGIN_RECYCLE_DIRECT,&view,
                                              &plan->direct_resize,&plan->released);
    dolly_block_close(view);
    plan->recovery_options=DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE;
    if(!direct_error)plan->recovery_options|=DOLLY_PLUGIN_RECYCLE_DIRECT;
    const DollySfsResizeReport *report=&plan->resize;
    char allocated[40],current[40],smaller[40];
    dolly_format_block_amount(allocated,report->recycled_blocks,request->block_bytes);
    dolly_format_block_amount(current,report->placement_minimum,request->block_bytes);
    dolly_format_block_amount(smaller,report->placement_minimum_without_recycled,request->block_bytes);
    snprintf(plan->recovery_details,sizeof(plan->recovery_details),
        "The selected size cuts through recycled file data.\n"
        "Recycle bin: %lu files, %s allocated.\n"
        "Minimum by block placement: %s with the bin intact, %s without its file data.\n"
        "Select an offline copy after emptying its bin. The source will be preserved.%s%.140s",
        (unsigned long)report->recycled_files,allocated,current,smaller,direct_error?"\n":"",
        direct_error?direct_error:"");
    result->recovery=DOLLY_PLUGIN_RECOVERY_SFS_RECYCLE_BIN;
    result->recovery_options=plan->recovery_options;
    result->recovery_details=plan->recovery_details;
}

static const char *plan_recovery(const DollyPluginRequest *request,DollyPluginPlan *plan,
                                  DollyPluginResult *result) {
    const uint32_t choice=request->recovery_choice;
    const int direct=choice==DOLLY_PLUGIN_RECYCLE_DIRECT;
    if(!plan->resize_problem ||
       (!direct && choice!=DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE) ||
       !(plan->recovery_options&choice) || (direct?request->working_source!=NULL:!request->working_source))
        return "Invalid SFS recycle-bin recovery choice.";
    DollySfsResizeReport report;
    DollyBlockSource *view=NULL;
    uint32_t released;
    const char *error=open_resize_view(request,choice,&view,&report,&released);
    dolly_block_close(view);
    if(error)return error;
    if(direct && (released!=plan->released || !same_resize(&report,&plan->direct_resize)))
        return "The SFS recycle-bin plan changed during selection.";
    char amount[40],details[240];
    dolly_format_block_amount(amount,released,request->block_bytes);
    snprintf(details,sizeof(details),"%s Released on the clone: %s. The source keeps its recycle bin.",
        direct?"Dolly will rebuild the SFS recycle-bin metadata in memory.":
               "The working image has an empty recycle bin and the shrink fits.",amount);
    if(request->finding && !request->finding(request->context,
          direct?"Empty recycle bin on destination":"Purged SFS working image",details))
        return "Cannot collect the SFS recovery review.";
    if(!review_resize(request,&report,NULL))return "Cannot collect the SFS resize plan.";

    plan->resize=report;
    plan->resize_problem=NULL;
    plan->released=released;
    plan->recovery_choice=choice;
    plan->working_source=request->working_source;
    result->plan=plan;
    result->write_ready=1;
    if(direct)result->write_requirements=DOLLY_PLUGIN_REQUIRE_READBACK;
    return NULL;
}

static int relocation_geometry(const DollyPluginRequest *r) {
    return r->operation==DOLLY_PLUGIN_SHRINK_SLOT && !r->start &&
           r->source && dolly_block_size(r->source)==r->length &&
           r->target_length<r->length && r->block_bytes==512u &&
           r->source_rdb.heads && r->target_rdb.heads &&
           !r->source_rdb.preallocated_blocks && !r->target_rdb.preallocated_blocks &&
           !r->working_source && r->recovery_choice==DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
}

static int show_relocation(const DollyPluginRequest *r,unsigned moved) {
    if(!moved || !r->finding)return 1;
    char details[180];
    snprintf(details,sizeof(details),
             "Dolly will relocate %lu complete file extents and rebuild their references and the allocation bitmap. The source will not be modified.",
             (unsigned long)moved);
    return r->finding(r->context,"SFS block relocation",details);
}

/* Read every projected byte at STAGE and every durable target byte at VERIFY.
 * The transfer also flushes and compares each bounded write as it goes. */
static const char *relocation_digest(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                     unsigned char digest[DOLLY_SHA256_BYTES]) {
    const size_t batch=16384u;
    unsigned char *buf=malloc(batch);
    if(!buf)return "Not enough memory to verify the SFS relocation.";
    DollySha256 sha;
    dolly_sha256_init(&sha);
    const char *problem=NULL;
    for(uint64_t done=0;done<bytes;) {
        const size_t n=bytes-done<batch?(size_t)(bytes-done):batch;
        DollyBlockReadResult read=dolly_block_read(source,start+done,buf,n);
        if(read.status!=DOLLY_BLOCK_OK || read.bytes_read!=n) {
            problem="Could not read the entire SFS relocation extent.";
            break;
        }
        dolly_sha256_update(&sha,buf,n);
        done+=n;
    }
    if(!problem)dolly_sha256_final(&sha,digest);
    free(buf);
    return problem;
}

static const char *resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    if(request->operation==DOLLY_PLUGIN_PREVIEW_SLOT && request->phase!=DOLLY_PLUGIN_PREVIEW)
        return "The standalone SFS preview is read-only.";
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(plan);
        return NULL;
    }
    const uint32_t type=request->dos_type,width=request->block_bytes;
    const uint64_t from=request->source_disk_start,to=request->target_disk_start,length=request->length;
    const uint64_t target_length=request->target_length;
    if(!dolly_sfs_supported_block_size(type,width))
        return "Unsupported SFS resize block size or DosType.";
    if(request->phase==DOLLY_PLUGIN_RENDER_PREVIEW) {
        if(!plan || width!=plan->block_bytes || type!=plan->dos_type)
            return "Invalid SFS resize preview request.";
        return show_relocation(request,plan->moved_extents) &&
            review_resize(request,&plan->resize,plan->resize_problem)?NULL:
            "Cannot collect the SFS resize preview.";
    }
    if(!request->source || request->source_sector_bytes!=512u || request->target_sector_bytes!=512u ||
       (type==UINT32_C(0x53465302) &&
        (request->source_rdb.preallocated_blocks>1u || request->target_rdb.preallocated_blocks>1u)))
        return "SFS resize requires 512-byte sectors. SFS/2 allows at most one preallocated end block.";
    if(request->phase==DOLLY_PLUGIN_VERIFY) {
        if(!plan || !plan->staged || type!=plan->dos_type || width!=plan->block_bytes ||
           from!=plan->from || to!=plan->to || request->start!=to ||
           length!=plan->target_length || target_length!=length)
            return "Invalid SFS resize verification request.";
        if(plan->moved_extents) {
            unsigned char actual[DOLLY_SHA256_BYTES];
            const char *error=relocation_digest(request->source,request->start,length,actual);
            if(error)return error;
            if(memcmp(actual,plan->projected_digest,sizeof(actual)))
                return "SFS relocation readback differs from the verified projection.";
        }
        return dolly_sfs_verify_resize(request->source,request->start,length,type,&plan->resize);
    }
    if(!result || (request->operation==DOLLY_PLUGIN_GROW_SLOT && target_length<=length) ||
       (request->operation==DOLLY_PLUGIN_SHRINK_SLOT && target_length>=length))
        return "Invalid SFS resize direction.";
    if(request->phase==DOLLY_PLUGIN_PLAN_RECOVERY || request->phase==DOLLY_PLUGIN_STAGE) {
        if(!plan || plan->staged || from!=plan->from || to!=plan->to ||
           length!=plan->length || target_length!=plan->target_length ||
           type!=plan->dos_type || width!=plan->block_bytes)
            return "The SFS resize extent changed during confirmation.";
        if(request->phase==DOLLY_PLUGIN_PLAN_RECOVERY)return plan_recovery(request,plan,result);
        if(plan->resize_problem || request->working_source!=plan->working_source)
            return "The SFS recovery plan or working image changed during confirmation.";
        DollySfsResizeReport checked;
        if(plan->moved_extents) {
            if(!relocation_geometry(request))return "The SFS relocation geometry changed.";
            const DollyVetLayout layout={request->start,length,width,request->reserved,type};
            unsigned moved;
            const char *error=dolly_sfs_stage_census_shrink(request->source,&layout,from,to,target_length,
                    NULL,&plan->relocation_stamp,&result->view,&checked,&moved);
            if(!error && (moved!=plan->moved_extents || !same_resize(&checked,&plan->resize)))
                error="The SFS relocation differs from the confirmed plan.";
            if(!error)error=relocation_digest(result->view,0,target_length,plan->projected_digest);
            if(error) {
                dolly_block_close(result->view);
                result->view=NULL;
                return error;
            }
            plan->staged=1;
            return NULL;
        }
        uint32_t released;
        const char *error=open_resize_view(request,plan->recovery_choice,&result->view,&checked,&released);
        if(error)return error;
        if(released!=plan->released || !same_resize(&checked,&plan->resize)) {
            dolly_block_close(result->view);
            result->view=NULL;
            return "The SFS resize plan changed during confirmation.";
        }
        plan->staged=1;
        return NULL;
    }
    if(plan || (request->phase!=DOLLY_PLUGIN_PLAN && request->phase!=DOLLY_PLUGIN_PREVIEW))
        return "Invalid SFS resize planning request.";
    DollySfsResizeReport report;
    DollyBlockSource *view=NULL;
    uint32_t released;
    const char *problem=open_resize_view(request,0,&view,&report,&released);
    const char *census_problem=NULL;
    dolly_block_close(view);
    DollySfsShrinkStamp stamp={{0}};
    unsigned moved=0;
    if(problem && request->phase==DOLLY_PLUGIN_PLAN && relocation_geometry(request)) {
        const DollyVetLayout layout={request->start,length,width,request->reserved,type};
        DollySfsResizeReport relocated;
        census_problem=dolly_sfs_plan_census_shrink(request->source,&layout,
                           from,to,target_length,NULL,&stamp,&relocated,&moved);
        if(!census_problem && moved) {
            report=relocated;
            problem=NULL;
        } else {
            moved=0;
        }
    }
    if(request->phase==DOLLY_PLUGIN_PREVIEW)
        return review_resize(request,&report,problem)?NULL:"Cannot collect the SFS resize preview.";
    if(!problem && (!show_relocation(request,moved) || !review_resize(request,&report,NULL)))
        return "Cannot collect the SFS resize plan.";
    plan=calloc(1,sizeof(*plan));
    if(!plan)return "Not enough memory for the SFS resize plan.";
    *plan=(DollyPluginPlan){.from=from,.to=to,.length=length,.target_length=target_length,
        .dos_type=type,.block_bytes=width,.resize=report,.resize_problem=problem,
        .moved_extents=moved,.relocation_stamp=stamp};
    result->plan=plan;
    result->write_ready=problem==NULL;
    if(moved) {
        result->write_requirements=DOLLY_PLUGIN_REQUIRE_READBACK | DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK;
        snprintf(result->plan_details,sizeof(result->plan_details),"SFS: %lu file extents relocated.",
                 (unsigned long)moved);
    }
    if(problem && dolly_sfs_resize_can_try_recycle(&report,target_length,width))
        offer_recovery(request,plan,result);
    else if(census_problem)
        plan->resize_problem=census_problem;
    return NULL;
}

const char *dolly_sfs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!dolly_plugin_host_compatible(services) || (dolly_plugin_host && dolly_plugin_host!=services) ||
       !request || request->operation>DOLLY_PLUGIN_SHRINK_SLOT)
        return "Invalid SFS plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=dolly_plugin_host;
    dolly_plugin_host=services;
    const char *error=request->operation==DOLLY_PLUGIN_COPY_SLOT?
        smart_copy(request,result):resize(request,result);
    if(!error && result && result->view)previous=services;
    if(request->phase==DOLLY_PLUGIN_RELEASE)previous=NULL;
    dolly_plugin_host=previous;
    return error;
}
