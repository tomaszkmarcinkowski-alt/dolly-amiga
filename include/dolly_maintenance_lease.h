#ifndef DOLLY_MAINTENANCE_LEASE_H
#define DOLLY_MAINTENANCE_LEASE_H

#include <stdint.h>

enum { DOLLY_MAINTENANCE_ID_BYTES=32 };
typedef enum {
    DOLLY_MAINTENANCE_READ, DOLLY_MAINTENANCE_WRITE, DOLLY_MAINTENANCE_FLUSH
} DollyMaintenanceOp;
/* All offsets/lengths are in bytes. Flush must confirm storage durability.
 * A driver must route every applicable request through the serialized
 * dispatcher; do not expose this backend through another unit or API.
 * The driver assigns an internal, monotonically increasing cookie per
 * lease grant, separate from ordinary handles; never accept request data. Mark lease commands explicitly
 * so that a late command cannot fall through as ordinary I/O. */
typedef int (*DollyMaintenanceIo)(void *,DollyMaintenanceOp,uint64_t,uint64_t,void *);
/* Trusted controller store. EMPTY must mean a verified, deliberately clear
 * record, never a missing, invalid or unreadable file. The store is independent
 * of the disk being repaired and is bound to the selected unit slot. */
typedef struct {
    unsigned char id[DOLLY_MAINTENANCE_ID_BYTES];
    uint64_t bytes,first,length;
    unsigned sector;
} DollyMaintenanceFence;
typedef enum { DOLLY_FENCE_UNCERTAIN, DOLLY_FENCE_EMPTY, DOLLY_FENCE_ACTIVE } DollyFenceState;
typedef enum { DOLLY_FENCE_SET, DOLLY_FENCE_CLEAR } DollyFenceChange;
typedef DollyFenceState (*DollyFenceLoad)(void *,DollyMaintenanceFence *);
/* Return true only after a power-loss-safe transition and exact readback.
 * After an ambiguous failure, load must not report EMPTY. CLEAR compares
 * the previously persisted exact fence before performing the transition. */
typedef int (*DollyFencePersist)(void *,DollyFenceChange,const DollyMaintenanceFence *);
typedef struct {
    unsigned char id[DOLLY_MAINTENANCE_ID_BYTES];
    uint64_t bytes,first,length,owner,last_owner,epoch;
    unsigned sector,online,in_io,stable_disk;
    DollyMaintenanceIo io;
    void *context;
    DollyMaintenanceFence fence;
    DollyFencePersist persist_fence;
    void *fence_store;
    unsigned fenced;
} DollyMaintenanceLease;
/* One serialized worker per backing medium. Do not initialize a live
 * object again. epoch must not be reused across incarnations of a unit. */
int dolly_maintenance_init(DollyMaintenanceLease *,const unsigned char *,uint64_t,
                           unsigned,uint64_t,DollyMaintenanceIo,void *);
/* Install before exposing ANY ordinary command path; fail closed if the
 * store cannot prove its state or belongs to a different medium. The legacy
 * init entry point below is not a production rollback interlock. */
int dolly_maintenance_open_fenced(DollyMaintenanceLease *,const unsigned char *,
        uint64_t,unsigned,uint64_t,DollyMaintenanceIo,void *,DollyFenceLoad,DollyFencePersist,void *);
/* Persist the partition fence before the first write, including ABRT. Call
 * only from the trusted owner after obtaining its independent receipt. */
int dolly_maintenance_arm(DollyMaintenanceLease *,uint64_t,uint64_t);
/* Release the owner but keep the fence through Stop, worker abandonment
 * and cold restart. No ordinary target reads or writes are admitted. */
int dolly_maintenance_park(DollyMaintenanceLease *,uint64_t,uint64_t);
/* Call only after a full verified Apply/Resume/Undo (or proved unchanged
 * pre-state). In addition to the worker audit, the controller flushes and
 * compares the exact verified terminal boot sector; ABRT is never accepted.
 * An unverified or uncertain completion must stay fenced. */
int dolly_maintenance_finish_verified(DollyMaintenanceLease *,uint64_t,uint64_t,
                                      const void *verified_boot,unsigned boot_bytes);
int dolly_maintenance_acquire(DollyMaintenanceLease *,uint64_t,uint64_t,
                              const unsigned char *,uint64_t,uint64_t,uint64_t);
/* Transaction mode: owner may read the entire digest domain; its writes
 * still cannot escape the partition. All non-owner writes are paused,
 * including sibling writes, to keep the full-disk digest stable. */
int dolly_maintenance_acquire_stable_disk(DollyMaintenanceLease *,uint64_t,uint64_t,
                              const unsigned char *,uint64_t,uint64_t,uint64_t);
int dolly_maintenance_dispatch(DollyMaintenanceLease *,uint64_t,uint64_t,int lease_request,
                               DollyMaintenanceOp,uint64_t,uint64_t,void *);
int dolly_maintenance_release(DollyMaintenanceLease *,uint64_t,uint64_t);
/* Quarantine on surprise media change/session loss or uncertain cleanup.
 * Finish/drain underlying I/O before rebinding a fresh controller object. */
void dolly_maintenance_revoke(DollyMaintenanceLease *);

#endif
