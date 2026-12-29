#ifndef DOLLY_READ_RETRY_H
#define DOLLY_READ_RETRY_H
#include "dolly_block_source.h"
#define DOLLY_RETRY_MAX 255u
#define DOLLY_RETRY_DEFAULT 1u
static inline int dolly_read_salvageable(DollyBlockStatus status) {
    return status==DOLLY_BLOCK_EIO || status==DOLLY_BLOCK_ESHORT;
}
static inline int dolly_read_retryable(DollyBlockStatus status) {
    return dolly_read_salvageable(status) || status==DOLLY_BLOCK_EAMBIGUOUS;
}
static inline int dolly_read_retry_next(DollyBlockStatus status,unsigned *used,
    unsigned limit,uint32_t *counter) {
    if(!dolly_read_retryable(status) || *used>=limit)return 0;
    ++*used;
    if(counter && *counter!=UINT32_MAX)++*counter;
    return 1;
}
#endif
