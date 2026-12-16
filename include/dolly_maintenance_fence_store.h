#ifndef DOLLY_MAINTENANCE_FENCE_STORE_H
#define DOLLY_MAINTENANCE_FENCE_STORE_H

#include <stddef.h>
#include "dolly_maintenance_lease.h"

enum { DOLLY_FENCE_FRAME_BYTES=128, DOLLY_FENCE_DOMAIN_BYTES=16,
       DOLLY_FENCE_DEDICATED_TAG_BYTES=32 };
typedef struct {
    uint64_t generation;
    unsigned char tag[DOLLY_FENCE_DEDICATED_TAG_BYTES];
} DollyFenceAnchor;

/* Adapter contract, not an available native storage backend. One serialized
 * controller owns this store. Mirrors are outside the target; read_frame
 * reads exact durable bytes, and persist_frame must flush before returning
 * success. The independent durable anchor is rollback-resistant, bound to
 * the store domain, and advance_anchor atomically compares the exact old
 * generation+tag before advancing. An uncertain anchor must fail its read.
 * authenticate uses a protected, domain-scoped MAC, never a plain checksum.
 * No provision, autorepair, or clear-on-error exists in this module. */
typedef struct {
    void *context;
    int (*read_frame)(void *,unsigned,unsigned char *);
    int (*persist_frame)(void *,unsigned,const unsigned char *);
    int (*read_anchor)(void *,DollyFenceAnchor *);
    int (*advance_anchor)(void *,const DollyFenceAnchor *,const DollyFenceAnchor *);
    int (*authenticate)(void *,const unsigned char *,size_t,unsigned char *);
    unsigned char domain[DOLLY_FENCE_DOMAIN_BYTES];
    DollyMaintenanceFence medium; /* pinned identity and geometry, first/length = 0 */
    int failed; /* ambiguous update quarantines this session */
} DollyFenceStore;

/* Encode exact records for independently reviewed offline provisioning.
 * Encoding does not install a frame or authorize ordinary access. */
int dolly_fence_store_encode(const DollyFenceStore *,DollyFenceState,
    const DollyMaintenanceFence *,uint64_t,unsigned char *,DollyFenceAnchor *);

/* Signature-compatible with DollyFenceLoad/Persist; controller still owns
 * approval before SET and exact terminal proof before CLEAR. */
DollyFenceState dolly_fence_store_load(void *,DollyMaintenanceFence *);
int dolly_fence_store_persist(void *,DollyFenceChange,const DollyMaintenanceFence *);

/* Check the configured store against the actual identity supplied by the
 * controller, including for a deliberately clear record. */
int dolly_fence_store_open(DollyFenceStore *,DollyMaintenanceLease *,const unsigned char *,
    uint64_t,unsigned,uint64_t,DollyMaintenanceIo,void *);

#endif
