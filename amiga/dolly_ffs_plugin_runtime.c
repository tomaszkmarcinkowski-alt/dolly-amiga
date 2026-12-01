#include "dolly_plugin_api.h"
#include "dolly_ofs_ffs.h"
#include "dolly_ffs_findings.h"
#include "dolly_format.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This private module has no CRT startup. Calls are synchronous. A staged
 * view keeps these imports bound until the host closes the view and unloads. */
static const DollyPluginHost *host;

void *malloc(size_t n) { return host->alloc(n); }
void *calloc(size_t n,size_t size) { return host->alloc_zero(n,size); }
void *realloc(void *ptr,size_t n) { return host->resize(ptr,n); }
void free(void *ptr) { host->release(ptr); }
void *memcpy(void *dst,const void *src,size_t n) { return host->copy_bytes(dst,src,n); }
void *memset(void *dst,int value,size_t n) { return host->fill_bytes(dst,value,n); }

void qsort(void *base,size_t count,size_t size,int (*compare)(const void *,const void *)) {
    host->sort(base,count,size,compare);
}

void *bsearch(const void *key,const void *base,size_t count,size_t size,
    int (*compare)(const void *,const void *)) {
    return host->find(key,base,count,size,compare);
}

DollyBlockReadResult dolly_block_read(DollyBlockSource *source,uint64_t offset,void *out,size_t bytes) {
    return host->read(source,offset,out,bytes);
}

uint64_t dolly_block_size(const DollyBlockSource *source) { return host->size_of(source); }

DollyBlockStatus dolly_block_open_backend(uint64_t bytes,DollyBlockReadFn read_fn,
    DollyBlockCloseFn close_fn,void *context,DollyBlockSource **out) {
    return host->open_backend(bytes,read_fn,close_fn,context,out);
}

void dolly_block_close(DollyBlockSource *source) { host->close(source); }

int snprintf(char *text,size_t capacity,const char *format,...) {
    va_list args;
    va_start(args,format);
    int status=host->format(text,capacity,format,args);
    va_end(args);
    return status;
}

static int compatible(const DollyPluginHost *services) {
    return services && services->size==sizeof(*services) &&
           services->alloc && services->alloc_zero && services->resize && services->release &&
           services->copy_bytes && services->fill_bytes && services->sort && services->find &&
           services->read && services->size_of && services->open_backend && services->close && services->format;
}

struct DollyPluginPlan {
    DollyFfsReport report;
    int geometry_writable,write_ready,staged;
};

static const char *copy_plan(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyFfsReport report;
    if(request->phase!=DOLLY_PLUGIN_PLAN || !request->source || !result)
        return "Invalid OFS/FFS Smart Copy request.";
    const char *error=dolly_ffs_copy_plan(request->source,request->start,request->length,
        request->block_bytes,request->reserved,request->dos_type,&report,request->progress,
        request->range,request->context);
    if(!error) {
        result->blocks=report.blocks;
        result->allocated=report.used;
        result->ranges=report.copy_runs;
        result->block_bytes=report.block_bytes;
        result->dos_type=report.dos_type;
    }
    return error;
}

static int writable_geometry(const DollyPluginRequest *request) {
    return request->block_bytes==512u && request->source_sector_bytes==512u &&
           request->target_sector_bytes==512u;
}

static int review_resize(const DollyPluginRequest *request,const DollyFfsReport *report,
                         int geometry_writable) {
    return (geometry_writable || request->finding(request->context,"FFS resize geometry",
            "A writable OFS/FFS resize requires 512-byte filesystem blocks and 512-byte "
            "sectors on both devices. This analysis is a read-only preview.")) &&
           dolly_ffs_review_preview(report,request->finding,request->context);
}

static const char *analyze_resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!result || !request->source)return "Incomplete OFS/FFS resize request.";
    DollyFfsReport report;
    const char *error=dolly_ffs_analyze_with_progress(request->source,request->start,request->length,
        request->block_bytes,request->reserved,request->dos_type,request->target_length,&report,request->progress);
    if(error)return error;
    const int geometry_writable=writable_geometry(request);
    if(request->phase==DOLLY_PLUGIN_PREVIEW) {
        if(request->finding && !review_resize(request,&report,geometry_writable))
            return "Cannot collect the FFS analysis results.";
        return NULL;
    }
    const int ready=geometry_writable && dolly_ofs_ffs_resize_ready(&report);
    if(ready && request->finding &&
       !dolly_ffs_review_relocation(&report,request->finding,request->context))
        return "Cannot collect the FFS bitmap relocation finding.";
    DollyPluginPlan *plan=calloc(1,sizeof(*plan));
    if(!plan)return "Not enough memory for the OFS/FFS resize plan.";
    plan->report=report;
    plan->geometry_writable=geometry_writable;
    plan->write_ready=ready;
    result->plan=plan;
    result->write_ready=ready;
    if(ready) {
        char root[21];
        dolly_format_decimal(root,report.grow_added_blocks?report.grow_root_block:report.shrink_root_block);
        snprintf(result->plan_details,sizeof(result->plan_details),"New root: %s.",root);
    }
    return NULL;
}

static const char *resize(const DollyPluginRequest *request,DollyPluginResult *result) {
    DollyPluginPlan *plan=request->plan;
    if(request->phase==DOLLY_PLUGIN_RELEASE) {
        free(plan);
        return NULL;
    }
    if(request->dos_type!=0x444f5301u && request->dos_type!=0x444f5303u)
        return "Invalid OFS/FFS resize request.";
    switch(request->phase) {
    case DOLLY_PLUGIN_PLAN:
    case DOLLY_PLUGIN_PREVIEW:
        if(!request->source ||
           (request->operation==DOLLY_PLUGIN_GROW_SLOT && request->target_length<=request->length) ||
           (request->operation==DOLLY_PLUGIN_SHRINK_SLOT && request->target_length>=request->length))
            break;
        return analyze_resize(request,result);
    case DOLLY_PLUGIN_RENDER_PREVIEW:
        if(plan && !plan->staged && request->finding && plan->report.dos_type==request->dos_type)
            return review_resize(request,&plan->report,plan->geometry_writable)?
                NULL:"Cannot collect the FFS analysis results.";
        break;
    case DOLLY_PLUGIN_STAGE:
        if(plan && plan->write_ready && !plan->staged && result && request->source &&
           plan->report.dos_type==request->dos_type && writable_geometry(request)) {
            DollyFfsReport verified;
            const char *error=dolly_ofs_ffs_stage_resize(request->source,request->start,request->length,
                request->target_length,&plan->report,&verified,&result->view);
            if(!error) {
                plan->report=verified;
                plan->staged=1;
            }
            return error;
        }
        break;
    case DOLLY_PLUGIN_VERIFY:
        if(plan && plan->staged && request->source && plan->report.dos_type==request->dos_type &&
           writable_geometry(request))
            return dolly_ofs_ffs_verify_resize(request->source,request->start,request->length,
                &plan->report)?NULL:"Cannot verify resized FFS metadata.";
        break;
    }
    return "Incomplete OFS/FFS resize request.";
}

/* A loaded plan is opaque to Dolly. A staged view keeps these imports
 * bound until the host closes the view and releases the plan. */
const char *dolly_ffs_plugin_entry(const DollyPluginHost *services,
    const DollyPluginRequest *request,DollyPluginResult *result) {
    if(!compatible(services) || (host && host!=services) || !request)
        return "Invalid OFS/FFS plugin request.";
    if(result)*result=(DollyPluginResult){0};
    const DollyPluginHost *previous=host;
    host=services;
    const char *error="Unsupported OFS/FFS plugin operation.";
    switch(request->operation) {
    case DOLLY_PLUGIN_COPY_SLOT:
        error=copy_plan(request,result);
        break;
    case DOLLY_PLUGIN_GROW_SLOT:
    case DOLLY_PLUGIN_SHRINK_SLOT:
        error=resize(request,result);
        break;
    }
    if(!error && ((result && result->view) || request->phase==DOLLY_PLUGIN_RELEASE))
        previous=result && result->view?services:NULL;
    host=previous;
    return error;
}
