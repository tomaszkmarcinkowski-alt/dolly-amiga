#ifndef DOLLY_AMIGA_PLUGIN_CATALOG_H
#define DOLLY_AMIGA_PLUGIN_CATALOG_H
#include "dolly_plugin_catalog.h"
#include <dos/dos.h>

typedef int (*DollyPluginDiscovered)(void *context,const char *path,const DollyPluginDescriptor *descriptor);
/* Discovery reads no executable code. A callback can stop enumeration. */
int dolly_amiga_plugin_scan(DollyPluginDiscovered visit,void *context);
/* On success the caller owns the segment and must UnLoadSeg it. */
BPTR dolly_amiga_plugin_open(const char *path,const DollyPluginDescriptor *descriptor);
#endif
