#ifndef DOLLY_RDB_OPERATION_H
#define DOLLY_RDB_OPERATION_H

#include "dolly_rdb_rebuild.h"

typedef struct DollyRdbScanRequest {
    DollyBlockSource *source;
    uint64_t first_lba, sectors;
    const DollyRdbSurveyHooks *hooks;
    void (*observe)(void *,const void *,size_t);
    DollyRdbSurveyReport *report;
} DollyRdbScanRequest;

typedef struct DollyRdbDraftRequest {
    DollyBlockSource *source;
    const unsigned char *snapshot;
    unsigned captured;
    const DollyRdbSurveyReport *report;
    const DollyRdbCandidate *rows;
    unsigned count;
    DollyRdbRebuild *draft;
    /* Diagnostic pointer is borrowed until the module is unloaded.
     * A successful plan owns only host-allocated byte buffers. */
    const char **error;
} DollyRdbDraftRequest;

#endif
