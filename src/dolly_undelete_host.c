#include "dolly_undelete_engine.h"

DollyVetHistoryReport dolly_vet_history_image_pick(DollyBlockSource *s,const DollyVetHooks *hooks,
    DollyVetPick pick,void *pick_context,DollyVetHistoryFound found,void *found_context) {
    return dolly_undelete_scan_engine(&dolly_vet_undelete_audit_services,s,hooks,
                                     pick,pick_context,found,found_context,0);
}
DollyVetReport dolly_vet_undelete_read(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const DollyVetUndeleteRequest *requests,unsigned count,
    const DollyVetUndeleteSink *sink) {
    return dolly_undelete_read_engine(&dolly_vet_undelete_audit_services,s,layout,
                                     hooks,requests,count,sink,0);
}
