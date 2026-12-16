#ifndef DOLLY_SHA256_H
#define DOLLY_SHA256_H
#include <stddef.h>
#include <stdint.h>

enum { DOLLY_SHA256_BYTES=32 };
typedef struct DollySha256 {
    uint32_t h[8];
    unsigned char block[64];
    uint64_t bytes;
    unsigned used;
} DollySha256;

void dolly_sha256_init(DollySha256 *);
void dolly_sha256_update(DollySha256 *,const void *,size_t);
void dolly_sha256_final(DollySha256 *,unsigned char out[DOLLY_SHA256_BYTES]);
void dolly_sha256_once(const void *,size_t,unsigned char out[DOLLY_SHA256_BYTES]);

#endif
