#ifndef DOLLY_SFS_RELOCATION_PREVIEW_H
#define DOLLY_SFS_RELOCATION_PREVIEW_H
#include "dolly_plugin_api.h"

/* Standalone native/host demonstration of the ABI-11 PREVIEW convention.
 * No manifest advertises it yet. Intentionally unsupported in every
 * other phase, with no plan handle, no staged view and no write permission. */
const char *dolly_sfs_relocation_preview_request(const DollyPluginRequest *,DollyPluginResult *);
#endif
