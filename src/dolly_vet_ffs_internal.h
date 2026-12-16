#ifndef DOLLY_VET_FFS_INTERNAL_H
#define DOLLY_VET_FFS_INTERNAL_H

/* Shared filesystem constants and core-only integration declarations. */
#include "dolly_vet_ffs_request.h"

#define DOS0 UINT32_C(0x444f5300)
#define CACHE_REPAIR_MAX_BLOCKS 8u
#define BLOCK_LIMIT UINT32_C(2097152) /* 256 KiB upper bound for claims. */

/* Relocation-only validation; regular Disk Vet and plugin ABI are unchanged.
 * Each data pointer is visited after its unique ownership has been checked.
 * OFS data headers and forward chains are verified before callbacks. */
typedef struct DollyFfsDataVisitor {
    void *context;
    int (*block)(void *,uint32_t file,uint32_t list,uint32_t slot,
                 uint32_t previous,uint32_t data);
    int (*extension)(void *,uint32_t file,uint32_t predecessor,uint32_t extension);
    int (*entry)(void *,uint32_t block,uint32_t parent,uint32_t dos_type,uint32_t comment,int directory);
    int (*cache)(void *,uint32_t owner,uint32_t predecessor,uint32_t block);
} DollyFfsDataVisitor;
int dolly_vet_ffs_relocation_audit(DollyVetFfsState *,const DollyFfsDataVisitor *);

#endif
