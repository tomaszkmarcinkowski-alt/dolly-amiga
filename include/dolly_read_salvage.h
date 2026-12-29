#ifndef DOLLY_READ_SALVAGE_H
#define DOLLY_READ_SALVAGE_H
#include "dolly_read_retry.h"
typedef void (*DollyReadZeroFn)(void *context,uint64_t offset,DollyBlockStatus status);
/* One strict batch read; on an I/O/short failure, preserve complete prefix
 * sectors and isolate the unread portion. Never mask non-media errors.
 * The callback must apply the retry policy and recheck its read guard. */
DollyBlockReadResult dolly_read_salvage(DollyBlockReadFn read,void *context,
    uint64_t offset,void *buffer,size_t bytes,size_t sector,DollyReadZeroFn zeroed);
#endif
