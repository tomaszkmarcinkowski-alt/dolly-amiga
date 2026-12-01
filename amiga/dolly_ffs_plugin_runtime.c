#include "dolly_ffs_plugin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This private module has no CRT startup. Calls are synchronous. A staged
 * view keeps these imports bound until the host closes the view and unloads. */
static const DollyFfsPluginHost *host;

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

static int compatible(const DollyFfsPluginHost *services) {
    return services && services->size==sizeof(*services) &&
           services->alloc && services->alloc_zero && services->resize && services->release &&
           services->copy_bytes && services->fill_bytes && services->sort && services->find &&
           services->read && services->size_of && services->open_backend && services->close && services->format;
}

/* The host copies any error or findings before unloading. */
const char *dolly_ffs_plugin_copy_entry(const DollyFfsPluginHost *services,
    const DollyFfsPluginRequest *request,DollyFfsReport *report) {
    if(host || !compatible(services) || !request || !request->source || !report)
        return "Invalid OFS/FFS Smart Copy request.";
    host=services;
    const char *error=dolly_ffs_copy_plan(request->source,request->start,request->length,
        request->block_bytes,request->reserved,request->dos_type,report,request->progress,
        request->range,request->context);
    host=NULL;
    return error;
}

const char *dolly_ffs_plugin_resize_entry(const DollyFfsPluginHost *services,
    const DollyFfsPluginRequest *request,uint32_t phase,DollyFfsReport *report,DollyBlockSource **view) {
    if(view)*view=NULL;
    if(!compatible(services) || (host && host!=services) || !request ||
       (!request->source && phase!=DOLLY_FFS_RENDER_PREVIEW) ||
       request->block_bytes!=512u || (request->dos_type!=0x444f5301u && request->dos_type!=0x444f5303u))
        return "Invalid OFS/FFS resize request.";
    const DollyFfsPluginHost *previous=host;
    const char *error="Incomplete OFS/FFS resize request.";
    host=services;
    switch(phase) {
    case DOLLY_FFS_PLAN:
    case DOLLY_FFS_PREVIEW:
        if(!report)break;
        error=dolly_ffs_analyze_with_progress(request->source,request->start,request->length,512u,
            request->reserved,request->dos_type,request->target_length,report,request->progress);
        if(error)break;
        if(phase==DOLLY_FFS_PLAN) {
            const int ready=dolly_ofs_ffs_resize_ready(report);
            if(request->write_ready)*request->write_ready=ready;
            if(ready && request->finding &&
               !dolly_ffs_review_relocation(report,request->finding,request->context))
                error="Cannot collect the FFS bitmap relocation finding.";
        } else if(request->finding &&
                  !dolly_ffs_review_preview(report,request->finding,request->context)) {
            error="Cannot collect the FFS analysis results.";
        }
        break;
    case DOLLY_FFS_RENDER_PREVIEW:
        if(request->reviewed && request->reviewed->dos_type==request->dos_type && request->finding)
            error=dolly_ffs_review_preview(request->reviewed,request->finding,request->context)?
                NULL:"Cannot collect the FFS analysis results.";
        break;
    case DOLLY_FFS_STAGE:
        if(!previous && request->reviewed && report && view &&
           request->reviewed->dos_type==request->dos_type &&
           dolly_ofs_ffs_resize_ready(request->reviewed)) {
            error=dolly_ofs_ffs_stage_resize(request->source,request->start,request->length,
                request->target_length,request->reviewed,report,view);
            if(!error)return NULL;
        }
        break;
    case DOLLY_FFS_VERIFY:
        if(request->reviewed && request->reviewed->dos_type==request->dos_type)
            error=dolly_ofs_ffs_verify_resize(request->source,request->start,request->length,
                request->reviewed)?NULL:"Cannot verify resized FFS metadata.";
        break;
    }
    host=previous;
    return error;
}
