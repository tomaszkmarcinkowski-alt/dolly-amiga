#include "dolly_plugin_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This private module has no CRT startup. Calls are synchronous. A staged
 * view keeps these imports bound until the host closes the view and unloads. */
const DollyPluginHost *dolly_plugin_host;

void *malloc(size_t n) { return dolly_plugin_host->alloc(n); }
void *calloc(size_t n,size_t size) { return dolly_plugin_host->alloc_zero(n,size); }
void *realloc(void *ptr,size_t n) { return dolly_plugin_host->resize(ptr,n); }
void free(void *ptr) { dolly_plugin_host->release(ptr); }
void *memcpy(void *dst,const void *src,size_t n) { return dolly_plugin_host->copy_bytes(dst,src,n); }
void *memset(void *dst,int value,size_t n) { return dolly_plugin_host->fill_bytes(dst,value,n); }

int strcmp(const char *left,const char *right) {
    while(*left && *left==*right) {
        ++left;
        ++right;
    }
    return (unsigned char)*left-(unsigned char)*right;
}

int strncmp(const char *left,const char *right,size_t n) {
    for(;n;--n,++left,++right) {
        const int difference=(unsigned char)*left-(unsigned char)*right;
        if(difference || !*left)return difference;
    }
    return 0;
}

void qsort(void *base,size_t count,size_t size,int (*compare)(const void *,const void *)) {
    dolly_plugin_host->sort(base,count,size,compare);
}

void *bsearch(const void *key,const void *base,size_t count,size_t size,
    int (*compare)(const void *,const void *)) {
    return dolly_plugin_host->find(key,base,count,size,compare);
}

DollyBlockReadResult dolly_block_read(DollyBlockSource *source,uint64_t offset,void *out,size_t bytes) {
    return dolly_plugin_host->read(source,offset,out,bytes);
}

uint64_t dolly_block_size(const DollyBlockSource *source) { return dolly_plugin_host->size_of(source); }

DollyBlockStatus dolly_block_open_backend(uint64_t bytes,DollyBlockReadFn read_fn,
    DollyBlockCloseFn close_fn,void *context,DollyBlockSource **out) {
    return dolly_plugin_host->open_backend(bytes,read_fn,close_fn,context,out);
}

void dolly_block_close(DollyBlockSource *source) { dolly_plugin_host->close(source); }

int snprintf(char *text,size_t capacity,const char *format,...) {
    va_list args;
    va_start(args,format);
    int status=dolly_plugin_host->format(text,capacity,format,args);
    va_end(args);
    return status;
}

int dolly_plugin_host_compatible(const DollyPluginHost *services) {
    return services && services->size==sizeof(*services) &&
           services->alloc && services->alloc_zero && services->resize && services->release &&
           services->copy_bytes && services->fill_bytes && services->sort && services->find &&
           services->read && services->size_of && services->open_backend && services->close && services->format;
}
