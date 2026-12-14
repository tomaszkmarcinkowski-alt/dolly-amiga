#ifndef DOLLY_AMIGA_DISK_VET_H
#define DOLLY_AMIGA_DISK_VET_H
#include <stdint.h>
#include "dolly_endpoint.h"
#include "dolly_apple_media.h"
struct Window;
/* Zero-based row, -1 cancel, -2 unavailable, -3 no volume fits. */
int dolly_amiga_pick_apple_volume(struct Window *,const DollyAppleMap *,uint64_t limit);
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
int dolly_amiga_unformat_reference_selected(const DollyEndpoint *);
#endif
