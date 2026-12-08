#ifndef DOLLY_VET_FFS_INTERNAL_H
#define DOLLY_VET_FFS_INTERNAL_H

/* Shared filesystem constants and core-only integration declarations. */
#include "dolly_vet_ffs_request.h"

#define DOS0 UINT32_C(0x444f5300)
#define CACHE_REPAIR_MAX_BLOCKS 8u
#define BLOCK_LIMIT UINT32_C(2097152) /* 256 KiB upper bound for claims. */

#endif
