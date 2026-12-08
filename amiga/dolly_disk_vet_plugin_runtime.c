#include "dolly_operation_plugin.h"
#include "dolly_vet_audit_engine.h"
#include "dolly_plugin_runtime.h"

int dolly_disk_vet_plugin_entry(const DollyOperationHost *host,uint32_t action,const void *args) {
    if(!host || host->size!=sizeof(*host) || action!=DOLLY_VET_OP_AUDIT || !args ||
       dolly_plugin_host || !dolly_plugin_host_compatible(host->common))return 0;
    dolly_plugin_host=host->common;
    const int ok=dolly_vet_audit_engine((DollyVetAuditState *)args);
    dolly_plugin_host=NULL;
    return ok;
}
