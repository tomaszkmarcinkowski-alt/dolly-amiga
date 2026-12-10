#ifndef DOLLY_UNFORMAT_RESTART_VIEW_H
#define DOLLY_UNFORMAT_RESTART_VIEW_H

#include "dolly_block_source.h"
#include <string.h>

/* Read-only scan and planning view after validating and inhibiting the exact DOS/1 PART.
 * The executor must authenticate raw on-disk bytes independently of this view. */
typedef struct DollyUnformatRestartView {
    DollyBlockSource *raw;
    uint64_t start;
} DollyUnformatRestartView;

static inline DollyBlockReadResult dolly_unformat_restart_read(void *context,
        uint64_t offset,void *buffer,size_t bytes) {
    DollyUnformatRestartView *view=context;
    DollyBlockReadResult r=dolly_block_read(view->raw,offset,buffer,bytes);
    if(r.status!=DOLLY_BLOCK_OK || offset>=view->start+4u ||
       (offset<view->start && view->start-offset>=r.bytes_read))return r;
    const size_t at=offset<view->start?(size_t)(view->start-offset):0;
    const size_t from=offset>view->start?(size_t)(offset-view->start):0;
    const size_t size=r.bytes_read-at<4u-from?r.bytes_read-at:4u-from;
    if(memcmp((unsigned char *)buffer+at,"ABRT"+from,size))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy((unsigned char *)buffer+at,"DOS\1"+from,size);
    return r;
}

static inline DollyBlockStatus dolly_unformat_restart_open(DollyUnformatRestartView *view,
        DollyBlockCloseFn no_close,DollyBlockSource **source) {
    const uint64_t size=dolly_block_size(view->raw);
    if(view->start>size || size-view->start<512u || view->start%512u)
        return DOLLY_BLOCK_ERANGE;
    unsigned char marker[4];
    DollyBlockReadResult r=dolly_block_read(view->raw,view->start,marker,sizeof(marker));
    if(r.status!=DOLLY_BLOCK_OK)return r.status;
    if(memcmp(marker,"ABRT",4))return DOLLY_BLOCK_EINVAL;
    return dolly_block_open_backend(size,dolly_unformat_restart_read,no_close,view,source);
}
#endif
