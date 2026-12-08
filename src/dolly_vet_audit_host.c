#include "dolly_vet_audit_engine.h"
#include "dolly_vet_ffs_request.h"

const char *dolly_vet_audit_dispatch(DollyVetAuditState *state) {
    return dolly_vet_audit_engine(state)?NULL:"SFS/PFS audit unavailable.";
}

const char *dolly_vet_ffs_dispatch(DollyVetFfsState *state) {
    return dolly_vet_ffs_engine(state)?NULL:"OFS/FFS audit unavailable.";
}
