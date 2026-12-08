#include "dolly_operation_plugin.h"
#include "dolly_inventory_engine.h"
#include "dolly_plugin_runtime.h"

int dolly_diagnostics_plugin_entry(const DollyOperationHost *host,uint32_t action,const void *args) {
    if(!host || host->size!=sizeof(*host) || !args)return 0;
#ifndef DOLLY_DIAG_INVENTORY_ONLY
    if(action==DOLLY_SURFACE_SCAN_STEP)return dolly_surface_engine_step(args);
#endif
#ifndef DOLLY_DIAG_SURFACE_ONLY
    if(dolly_plugin_host || !dolly_plugin_host_compatible(host->common))return 0;
    dolly_plugin_host=host->common;
    int status=0;
    switch(action) {
    case DOLLY_DIAG_INVENTORY_HEADER: status=dolly_inventory_diagnostic_header(args);break;
    case DOLLY_DIAG_INVENTORY_ROW: status=dolly_inventory_diagnostic_row(args);break;
    case DOLLY_DIAG_INVENTORY_DETAILS: status=dolly_inventory_diagnostic_details(args);break;
    default: break;
    }
    dolly_plugin_host=NULL;
    return status;
#else
    return 0;
#endif
}
