#include "dolly_operation_plugin.h"
#include "dolly_plugin_runtime.h"

static const DollyOperationHost *host;

int dolly_undelete_plugin_entry(const DollyOperationHost *services,uint32_t action,const void *args) {
    if(!args || host || dolly_plugin_host || !services || services->size!=sizeof(*services) ||
       !dolly_plugin_host_compatible(services->common))return 0;
    const DollyUndeleteAuditServices *audit=services->audit;
    if(!audit || audit->size!=sizeof(*audit) || !audit->begin || !audit->poll || !audit->status ||
       !audit->read || !audit->block_free || !audit->line || !audit->finish)return 0;
    host=services;
    dolly_plugin_host=services->common;
    int ok=0;
    if(action==DOLLY_UNDELETE_SCAN || action==DOLLY_UNFORMAT_SCAN) {
        const DollyUndeleteScan *a=args;
        if(a->source && a->report) {
            *a->report=dolly_undelete_scan_engine(audit,a->source,a->hooks,a->pick,a->pick_context,
                                                   a->found,a->found_context,action==DOLLY_UNFORMAT_SCAN);
            ok=1;
        }
    } else if(action==DOLLY_UNDELETE_READ || action==DOLLY_UNFORMAT_READ) {
        const DollyUndeleteRead *a=args;
        if(a->source && a->report) {
            *a->report=dolly_undelete_read_engine(audit,a->source,a->layout,a->hooks,a->requests,a->count,a->sink,
                                               action==DOLLY_UNFORMAT_READ);
            ok=1;
        }
    }
    dolly_plugin_host=NULL;
    host=NULL;
    return ok;
}
