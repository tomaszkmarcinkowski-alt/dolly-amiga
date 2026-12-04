#ifndef DOLLY_AMIGA_DISK_VET_H
#define DOLLY_AMIGA_DISK_VET_H
#include <stdint.h>
struct Window;
typedef enum DollyRecoveryViewState {
    DOLLY_RECOVERY_VIEW_CLOSED,
    DOLLY_RECOVERY_VIEW_VISIBLE,
    DOLLY_RECOVERY_VIEW_HIDDEN
} DollyRecoveryViewState;
typedef void (*DollyRecoveryViewUpdate)(void *,DollyRecoveryViewState,
    uint64_t scanned,uint64_t total,const char *status,int running,int refresh);
int dolly_amiga_disk_vet(struct Window *,const char *path);
int dolly_amiga_rdb_recovery(struct Window *,const char *path,unsigned details_id,unsigned stop_id,
                            DollyRecoveryViewUpdate update,void *context);
#endif
