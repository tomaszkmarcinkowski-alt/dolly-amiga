#include "dolly_operation_plugin.h"
#include "dolly_vet_ffs_request.h"
#include "dolly_plugin_runtime.h"

int dolly_ffs_vet_plugin_entry(const DollyOperationHost *host,uint32_t action,const void *args) {
    static int busy;
    if(!host || host->size!=sizeof(*host) || action!=DOLLY_VET_OP_OFS_FFS || !args ||
       busy || (dolly_plugin_host && dolly_plugin_host!=host->common) ||
       !dolly_plugin_host_compatible(host->common))return 0;
    const DollyPluginHost *previous=dolly_plugin_host;
    busy=1;
    dolly_plugin_host=host->common;
    const int ok=dolly_vet_ffs_engine((DollyVetFfsState *)args);
    dolly_plugin_host=previous;
    busy=0;
    return ok;
}
