#ifndef DOLLY_FFS_PLUGIN_H
#define DOLLY_FFS_PLUGIN_H

#define DOLLY_PLUGIN_ABI 4
#define DOLLY_PLUGIN_MANIFEST_BYTES 24
#define DOLLY_PLUGIN_TABLE_BYTES 40

#ifndef __ASSEMBLER__
#include "dolly_ofs_ffs.h"
#include "dolly_ffs_findings.h"
#include <stdarg.h>

/* In-process MC68000 interface. Host services outlive any staged reader.
 * Close staged readers before unloading the module. */
typedef struct DollyFfsPluginHost {
    uint32_t size;
    void *(*alloc)(size_t);
    void *(*alloc_zero)(size_t,size_t);
    void *(*resize)(void *,size_t);
    void (*release)(void *);
    void *(*copy_bytes)(void *,const void *,size_t);
    void *(*fill_bytes)(void *,int,size_t);
    void (*sort)(void *,size_t,size_t,int (*)(const void *,const void *));
    void *(*find)(const void *,const void *,size_t,size_t,int (*)(const void *,const void *));
    DollyBlockReadResult (*read)(DollyBlockSource *,uint64_t,void *,size_t);
    uint64_t (*size_of)(const DollyBlockSource *);
    DollyBlockStatus (*open_backend)(uint64_t,DollyBlockReadFn,DollyBlockCloseFn,void *,DollyBlockSource **);
    void (*close)(DollyBlockSource *);
    int (*format)(char *,size_t,const char *,va_list);
} DollyFfsPluginHost;

typedef struct DollyFfsPluginRequest {
    DollyBlockSource *source;
    uint64_t start,length,target_length;
    uint32_t block_bytes,reserved,dos_type;
    DollyFfsProgress progress;
    DollyFfsRange range;
    void *context;
    const DollyFfsReport *reviewed;
    DollyFfsFinding finding;
    int *write_ready; /* Optional PLAN result, valid on success. */
} DollyFfsPluginRequest;

enum {
    DOLLY_FFS_PLAN, DOLLY_FFS_STAGE, DOLLY_FFS_VERIFY, DOLLY_FFS_PREVIEW,
    /* Render a report returned by PLAN. Requires reviewed and finding, performs no I/O. */
    DOLLY_FFS_RENDER_PREVIEW
};
#endif
#endif
