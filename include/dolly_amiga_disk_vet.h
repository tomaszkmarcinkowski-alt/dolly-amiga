#ifndef DOLLY_AMIGA_DISK_VET_H
#define DOLLY_AMIGA_DISK_VET_H
#include <stdint.h>
#include "dolly_endpoint.h"
struct Window;
typedef enum DollyDiagnosticViewState {
    DOLLY_DIAGNOSTIC_VIEW_CLOSED,
    DOLLY_DIAGNOSTIC_VIEW_VISIBLE,
    DOLLY_DIAGNOSTIC_VIEW_HIDDEN
} DollyDiagnosticViewState;
typedef void (*DollyDiagnosticViewUpdate)(void *,DollyDiagnosticViewState,
    uint64_t current,uint64_t total,const char *status,int running,int refresh);
/* Shared monitor lifecycle. Disk Vet reports stages; RDB Recovery reports sectors. */
int dolly_amiga_disk_vet(struct Window *,const DollyEndpoint *source,unsigned details_id,unsigned stop_id,
                        DollyDiagnosticViewUpdate update,void *context);
int dolly_amiga_disk_vet_validate(struct Window *,const DollyEndpoint *source,unsigned details_id,
    unsigned stop_id,DollyDiagnosticViewUpdate update,void *context);
int dolly_amiga_disk_vet_unformat(struct Window *,const DollyEndpoint *source,unsigned details_id,
    unsigned stop_id,DollyDiagnosticViewUpdate update,void *context);
int dolly_amiga_disk_vet_history(struct Window *,const char *path,unsigned details_id,unsigned stop_id,
                                DollyDiagnosticViewUpdate update,void *context);
int dolly_amiga_rdb_recovery(struct Window *,const char *path,int physical,unsigned details_id,unsigned stop_id,
                            DollyDiagnosticViewUpdate update,void *context);
#ifdef DOLLY_QA_GUI_UNFORMAT
int dolly_amiga_unformat_sfs_qa_selected(const DollyEndpoint *);
#endif
#endif
