#ifndef DOLLY_AMIGA_IMAGE_CONVERT_H
#define DOLLY_AMIGA_IMAGE_CONVERT_H
#include "dolly_endpoint.h"
#include <stdint.h>
struct Window;
struct DollyAmigaImageConvertJob;

typedef struct DollyAmigaImageConvert {
    struct DollyAmigaImageConvertJob *internal;
    uint64_t processed,total,output_bytes;
    uint32_t sector_bytes;
    const char *failure;
    const char *cleanup_failure;
    char failure_detail[160];
} DollyAmigaImageConvert;

/* Noninteractive: only inspect input format metadata. Reports RAW (any
 * compatible flat image, not its extension) or IFF_DOLY. */
int dolly_amiga_convert_probe(const DollyEndpoint *source,DollyImageFormat *detected,
                             const char **failure);
/* Zero-initialize before first use. Opening never overwrites a destination. */
int dolly_amiga_convert_open(DollyAmigaImageConvert *conversion,
                             const DollyEndpoint *source,const DollyEndpoint *target,
                             struct Window *parent);
/* Advance one batch: >0 more, 0 completely verified and published,
 * <0 failed and cleaned up. Cancel discards the staged file. */
int dolly_amiga_convert_step(DollyAmigaImageConvert *conversion);
void dolly_amiga_convert_cancel(DollyAmigaImageConvert *conversion);
#endif
