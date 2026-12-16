#ifndef DOLLY_AMIGA_PLUGIN_CATALOG_H
#define DOLLY_AMIGA_PLUGIN_CATALOG_H
#include "dolly_plugin_catalog.h"
#include <dos/dos.h>

typedef int (*DollyPluginDiscovered)(void *context,const char *path,const DollyPluginDescriptor *descriptor);
/* Discovery reads no executable code. A callback can stop enumeration. */
int dolly_amiga_plugin_scan(DollyPluginDiscovered visit,void *context);
/* On success the caller owns the segment and must UnLoadSeg it. */
BPTR dolly_amiga_plugin_open(const char *path,const DollyPluginDescriptor *descriptor);
typedef struct DollyAmigaPlugin {
    BPTR segment;
    uint32_t offset,slot;
    unsigned catalog_index;
    DollyPluginPlan *plan;
} DollyAmigaPlugin;

typedef struct DollyAmigaPluginInfo {
    const char *path;
    uint32_t revision;
    unsigned loaded_segments;
} DollyAmigaPluginInfo;

/* Init and dispose require that no catalogue-owned segment is open. */
void dolly_amiga_plugin_init(void);
void dolly_amiga_plugin_dispose(void);
int dolly_amiga_plugin_info(unsigned index,DollyAmigaPluginInfo *info);
uint32_t dolly_amiga_plugin_capabilities(uint32_t dos_type);
int dolly_amiga_plugin_supports(uint32_t dos_type,unsigned slot);
const char *dolly_amiga_plugin_missing(uint32_t dos_type);
const char *dolly_amiga_plugin_select(uint32_t dos_type,unsigned slot,DollyAmigaPlugin *module);
void dolly_amiga_plugin_close(DollyAmigaPlugin *module);
const char *dolly_amiga_plugin_call(const DollyAmigaPlugin *module,const DollyPluginRequest *request,
    DollyPluginResult *result);
#endif
