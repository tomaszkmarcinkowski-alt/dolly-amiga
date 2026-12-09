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
typedef struct {
    unsigned char id[DOLLY_MAINTENANCE_ID_BYTES];
    uint64_t bytes,first,length,owner,last_owner,epoch;
    unsigned sector,online,in_io,stable_disk;
    DollyMaintenanceIo io;
    void *context;
} DollyMaintenanceLease;
/* One serialized worker per backing medium. Do not initialize a live
 * object again. epoch must not be reused across incarnations of a unit. */
int dolly_maintenance_init(DollyMaintenanceLease *,const unsigned char *,uint64_t,
                           unsigned,uint64_t,DollyMaintenanceIo,void *);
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
