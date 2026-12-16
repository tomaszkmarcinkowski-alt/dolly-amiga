#ifndef DOLLY_UNDELETE_ENGINE_H
#define DOLLY_UNDELETE_ENGINE_H

#include "dolly_disk_vet.h"

/* Stable snapshot from an opaque read-only audit. The bitmaps are borrowed
 * until finish; they are used only when the audited 512-byte view is ready. */
typedef struct DollyUndeleteAudit {
    void *state;
    DollyVetReport current;
    DollyVetLayout layout;
    uint32_t root;
    const unsigned char *metadata, *claimed;
    unsigned char *scratch; /* 512-byte work buffer when metadata is present */
} DollyUndeleteAudit;

typedef struct DollyUndeleteAuditServices {
    uint32_t size;
    void (*begin)(DollyBlockSource *,const DollyVetLayout *,const DollyVetHooks *,
                  DollyVetPick,void *,DollyUndeleteAudit *);
    int (*poll)(void *);
    DollyVetOutcome (*status)(const void *);
    int (*read)(void *,uint64_t,void *,size_t,uint32_t);
    int (*block_free)(void *,uint32_t,int *);
    void (*line)(void *,DollyVetLevel,uint32_t,const char *);
    void (*finish)(void *,DollyVetReport *);
} DollyUndeleteAuditServices;

extern const DollyUndeleteAuditServices dolly_vet_undelete_audit_services;

DollyVetHistoryReport dolly_undelete_scan_engine(const DollyUndeleteAuditServices *,
    DollyBlockSource *,const DollyVetHooks *,DollyVetPick,void *,DollyVetHistoryFound,void *,
    int historical_dirs_only);
DollyVetReport dolly_undelete_read_engine(const DollyUndeleteAuditServices *,
    DollyBlockSource *,const DollyVetLayout *,const DollyVetHooks *,
    const DollyVetUndeleteRequest *,unsigned,const DollyVetUndeleteSink *,int historical_dirs_only);

static inline int dolly_vet_history_exportable(const DollyVetHistoryCandidate *c) {
    return c->data_blocks && (c->ofs_verified==c->data_blocks ||
           c->ffs_sampled==c->size/512u+(c->size%512u!=0u));
}

#endif
