#ifndef DOLLY_IMAGE_CONVERT_PLAN_H
#define DOLLY_IMAGE_CONVERT_PLAN_H
#include <stdint.h>
#define DOLLY_IMAGE_CONVERT_BATCH 32768u
/* Plan one new AmigaDOS file, including exact uncompressed FORM DOLY
 * overhead. Flat RAW/HDF/ADF share the same 512-byte-sector encoding. */
int dolly_image_convert_plan(uint64_t bytes, int output_dly, uint64_t *encoded_bytes);
#endif
