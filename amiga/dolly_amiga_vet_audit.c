#include "dolly_amiga_operation_plugin.h"
#include "dolly_vet_audit_engine.h"
#include "dolly_vet_ffs_request.h"
#include <proto/dos.h>

static const char *dispatch(uint32_t module,uint32_t action,void *state) {
    BPTR segment;
    uint32_t offset;
    const char *why=dolly_amiga_operation_open(module,&segment,&offset);
    if(why)return why;
    const int ok=dolly_amiga_operation_call(segment,offset,action,state,NULL);
    UnLoadSeg(segment);
    return ok?NULL:"The installed Disk Vet audit plugin rejected the request.";
}

const char *dolly_vet_audit_dispatch(DollyVetAuditState *state) {
    const uint32_t type=state->layout.dos_type;
    if(type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))
        return dispatch(DOLLY_OPERATION_SFS_VET,DOLLY_VET_OP_AUDIT,state);
    if(type==UINT32_C(0x50465303))
        return dispatch(DOLLY_OPERATION_PFS_VET,DOLLY_VET_OP_AUDIT,state);
    return "No Disk Vet audit plugin supports this filesystem.";
}

const char *dolly_vet_ffs_dispatch(DollyVetFfsState *state) {
    const int nested=dolly_amiga_undelete_audit(state);
    if(nested>=0)return nested?NULL:"The installed OFS/FFS audit plugin rejected the request.";
    return dispatch(DOLLY_OPERATION_OFS_FFS_VET,DOLLY_VET_OP_OFS_FFS,state);
}
