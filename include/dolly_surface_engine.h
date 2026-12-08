#ifndef DOLLY_SURFACE_ENGINE_H
#define DOLLY_SURFACE_ENGINE_H

#include "dolly_surface_log.h"

typedef struct DollySurfaceWork {
    uint64_t first_lba,total,device_end,processed;
    uint32_t batch,fallback,errors,retries;
    unsigned retry_pending,max_retries;
    int outside_zero_fill;
    DollyBlockStatus failure;
} DollySurfaceWork;

typedef struct DollySurfaceStep {
    DollySurfaceWork *work;
    void *context;
    /* One bounded host read. No device handle, buffer or write API crosses
     * the ABI. A backend must report short reads explicitly. */
    DollyBlockStatus (*read)(void *,uint64_t lba,uint32_t count);
    void (*event)(void *,DollySurfaceEventKind,uint64_t lba,uint32_t count,DollyBlockStatus);
} DollySurfaceStep;

/* Run one iteration only; the host handles Pause/Stop between calls. */
int dolly_surface_engine_step(const DollySurfaceStep *);
#endif
