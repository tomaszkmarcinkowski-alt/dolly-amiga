#ifndef DOLLY_PLUGIN_RUNTIME_H
#define DOLLY_PLUGIN_RUNTIME_H
#include "dolly_plugin_api.h"

/* Each loaded segment owns its binding. A staged view keeps it live until cleanup. */
extern const DollyPluginHost *dolly_plugin_host;
int dolly_plugin_host_compatible(const DollyPluginHost *services);
#endif
