#ifndef DOLLY_PLUGIN_API_H
#define DOLLY_PLUGIN_API_H

#define DOLLY_PLUGIN_ABI 11
#define DOLLY_PLUGIN_MANIFEST_BYTES 24
#define DOLLY_PLUGIN_TABLE_BYTES 40
#define DOLLY_PLUGIN_OPERATION_EXTENSION_BYTES 24
#define DOLLY_PLUGIN_PREVIEW_SLOT 0
#define DOLLY_PLUGIN_COPY_SLOT 1
#define DOLLY_PLUGIN_GROW_SLOT 2
#define DOLLY_PLUGIN_SHRINK_SLOT 3
#define DOLLY_PLUGIN_CAPABILITIES 15

#ifndef __ASSEMBLER__
#include "dolly_block_source.h"
#include <stdarg.h>

/* In-process MC68000 interface. Close views and release plans before unloading. */
typedef struct DollyPluginHost {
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
} DollyPluginHost;

typedef struct DollyPluginPlan DollyPluginPlan;

typedef void (*DollyPluginProgress)(unsigned percent);
typedef int (*DollyPluginRange)(void *context,uint64_t offset,uint64_t length);
typedef int (*DollyPluginFinding)(void *context,const char *title,const char *details);

enum {
    DOLLY_PLUGIN_PLAN, DOLLY_PLUGIN_STAGE, DOLLY_PLUGIN_VERIFY, DOLLY_PLUGIN_PREVIEW,
    DOLLY_PLUGIN_RENDER_PREVIEW, DOLLY_PLUGIN_RELEASE, DOLLY_PLUGIN_PLAN_RECOVERY
};

/* RDB partition fields. Zero heads means unavailable. */
typedef struct DollyPluginRdbGeometry {
    uint32_t heads,blocks_per_track,low_cyl,high_cyl;
    uint32_t block_bytes,sectors_per_block,sector_origin,preallocated_blocks;
} DollyPluginRdbGeometry;

enum {
    DOLLY_PLUGIN_REQUIRE_READBACK=1u,
    DOLLY_PLUGIN_DELAY_WRITE_APPROVAL=2u,
    DOLLY_PLUGIN_DELAY_IF_UNCONFIRMED=4u,
    /* Read the complete locked projection before submitting any writes. */
    DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK=8u
};

enum {
    DOLLY_PLUGIN_RECYCLE_DIRECT=1u,
    DOLLY_PLUGIN_RECYCLE_WORKING_IMAGE=2u,
    /* Relocation SHRINK PLAN/STAGE only: caller has checked separately selected
     * units and will retain its source guard, destination guard and handle.
     * Older ABI-11 callers leave this bit clear and keep ordinary resize. */
    DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS=4u
};

typedef struct DollyPluginRequest {
    uint32_t operation,phase; /* operation is the selected DOPT slot */
    DollyBlockSource *source;
    uint64_t start,length,target_length;
    uint64_t source_disk_start,target_disk_start;
    uint32_t source_sector_bytes,target_sector_bytes;
    DollyPluginRdbGeometry source_rdb,target_rdb;
    uint32_t block_bytes,reserved,dos_type;
    DollyPluginProgress progress;
    DollyPluginRange range;
    DollyPluginFinding finding;
    void *context;
    DollyPluginPlan *plan;
    uint32_t recovery_choice;
    DollyBlockSource *working_source;
} DollyPluginRequest;

enum {
    DOLLY_PLUGIN_RECOVERY_NONE,
    DOLLY_PLUGIN_RECOVERY_SFS_RECYCLE_BIN
};

typedef struct DollyPluginResult {
    uint64_t blocks,allocated,ranges;
    uint32_t block_bytes,dos_type,fingerprint;
    uint32_t write_ready,write_requirements,recovery,recovery_options;
    const char *recovery_details;
    char plan_details[96];
    DollyPluginPlan *plan;
    DollyBlockSource *view;
} DollyPluginResult;

typedef const char *(*DollyPluginEntry)(const DollyPluginHost *,
    const DollyPluginRequest *,DollyPluginResult *);
/* Probe is a pure, optional signature check over bytes supplied by Dolly. */
typedef uint32_t (*DollyPluginProbe)(const void *,uint32_t);
#endif
#endif
