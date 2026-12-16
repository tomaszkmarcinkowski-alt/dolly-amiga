#ifndef DOLLY_PFS_RELOCATION_HOST_BINDING_H
#define DOLLY_PFS_RELOCATION_HOST_BINDING_H

#include "dolly_block_source.h"
#include "dolly_sha256.h"
#include <sys/stat.h>

/* Internal host rehearsal only. No write permission or handle is returned. */
typedef struct DollyPfsRelocationBinding {
    struct stat source_id,target_id;
    uint64_t start;
    uint32_t source_blocks,target_blocks;
    unsigned char source[DOLLY_SHA256_BYTES],target[DOLLY_SHA256_BYTES],projection[DOLLY_SHA256_BYTES];
    int valid;
} DollyPfsRelocationBinding;

int dolly_pfs_relocation_host_plan(const char *source,const char *target,uint64_t start,
                                  uint32_t source_blocks,uint32_t target_blocks,
                                  DollyPfsRelocationBinding *plan);
int dolly_pfs_relocation_host_restage(const char *source,const char *target,
                                     const DollyPfsRelocationBinding *plan,DollyBlockSource **view);
#endif
