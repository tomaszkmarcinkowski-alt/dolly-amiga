#ifndef DOLLY_AMIGA_PLUGIN_CATALOG_H
#define DOLLY_AMIGA_PLUGIN_CATALOG_H
#include "dolly_plugin_catalog.h"
#include <dos/dos.h>

typedef int (*DollyPluginDiscovered)(void *context,const char *path,const DollyPluginDescriptor *descriptor);
/* Discovery reads no executable code. A callback can stop enumeration. */
int dolly_amiga_plugin_scan(DollyPluginDiscovered visit,void *context);
/* On success the caller owns the segment and must UnLoadSeg it. */
BPTR dolly_amiga_plugin_open(const char *path,const DollyPluginDescriptor *descriptor);
typedef struct DollyFfsModule {
    BPTR segment;
    uint32_t offset;
} DollyFfsModule;

enum { DOLLY_PLUGIN_COPY_SLOT=1, DOLLY_PLUGIN_GROW_SLOT=2, DOLLY_PLUGIN_SHRINK_SLOT=3 };
void dolly_amiga_plugin_init(void);
const char *dolly_amiga_ffs_module_open(uint32_t dos_type,unsigned slot,DollyFfsModule *module);
void dolly_amiga_ffs_module_close(DollyFfsModule *module);
const char *dolly_amiga_ffs_module_copy(const DollyFfsModule *module,
    const DollyFfsPluginRequest *request,DollyFfsReport *report);
const char *dolly_amiga_ffs_module_resize(const DollyFfsModule *module,
    const DollyFfsPluginRequest *request,uint32_t phase,DollyFfsReport *report,DollyBlockSource **view);
#endif
