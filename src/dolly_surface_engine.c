#include "dolly_surface_engine.h"
#include "dolly_read_retry.h"

int dolly_surface_engine_step(const DollySurfaceStep *step) {
    if(!step || !step->work || !step->read || !step->event)return 0;
    DollySurfaceWork *w=step->work;
    if(w->first_lba>UINT64_MAX-w->total || w->processed>w->total)return 0;
    if(w->failure!=DOLLY_BLOCK_OK || w->processed==w->total)return 1;
    const uint64_t lba=w->first_lba+w->processed;
    uint32_t count=w->fallback?1u:w->batch?w->batch:1u;
    if(count>w->total-w->processed)count=(uint32_t)(w->total-w->processed);
    if(w->outside_zero_fill) {
        if(lba>=w->device_end) {
            step->event(step->context,DOLLY_SURFACE_UNREADABLE,lba,count,DOLLY_BLOCK_ERANGE);
            w->errors+=count;
            w->processed+=count;
            return 1;
        }
        if(count>w->device_end-lba)count=(uint32_t)(w->device_end-lba);
    }
    const DollyBlockStatus status=step->read(step->context,lba,count);
    if(status!=DOLLY_BLOCK_OK) {
        if(!dolly_read_salvageable(status)) {
            if(dolly_read_retryable(status) && w->retry_pending<w->max_retries) {
                step->event(step->context,DOLLY_SURFACE_RETRY,lba,count,status);
                ++w->retry_pending;
                ++w->retries;
                return 1;
            }
            step->event(step->context,DOLLY_SURFACE_ABORTED,lba,count,status);
            w->failure=status;
            return 1;
        }
        if(count>1u) {
            step->event(step->context,DOLLY_SURFACE_BATCH_FAILED,lba,count,status);
            w->retry_pending=0;
            w->fallback=count;
            return 1;
        }
        if(w->retry_pending<w->max_retries) {
            step->event(step->context,DOLLY_SURFACE_RETRY,lba,1,status);
            ++w->retry_pending;
            ++w->retries;
            return 1;
        }
        step->event(step->context,DOLLY_SURFACE_UNREADABLE,lba,1,status);
        ++w->errors;
    } else if(w->retry_pending) {
        step->event(step->context,DOLLY_SURFACE_RECOVERED,lba,count,status);
    }
    w->retry_pending=0;
    if(w->fallback)--w->fallback;
    w->processed+=count;
    return 1;
}
