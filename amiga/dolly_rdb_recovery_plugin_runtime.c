#include "dolly_operation_plugin.h"
#include "dolly_rdb_operation.h"
#include "dolly_plugin_runtime.h"

int dolly_rdb_recovery_plugin_entry(const DollyOperationHost *host,uint32_t action,const void *args) {
    if(!host || host->size!=sizeof(*host) || !args || dolly_plugin_host ||
       !dolly_plugin_host_compatible(host->common))return 0;
    dolly_plugin_host=host->common;
    int ok=0;
    if(action==DOLLY_RDB_OP_SCAN) {
        const DollyRdbScanRequest *r=args;
        if(r->source && r->report) {
            *r->report=dolly_rdb_survey_observed(r->source,r->first_lba,r->sectors,r->hooks,r->observe);
            ok=1;
        }
    } else if(action==DOLLY_RDB_OP_DRAFT) {
        const DollyRdbDraftRequest *r=args;
        if(r->draft && r->error) {
            *r->error=dolly_rdb_rebuild_plan(r->source,r->snapshot,r->captured,r->report,r->rows,r->count,r->draft);
            ok=1;
        }
    }
    dolly_plugin_host=NULL;
    return ok;
}
