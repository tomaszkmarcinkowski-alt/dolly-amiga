#ifndef DOLLY_MAINTENANCE_ADMISSION_H
#define DOLLY_MAINTENANCE_ADMISSION_H

#include "dolly_maintenance_lease.h"

enum { DOLLY_MAINTENANCE_CONTRACT_V1 = 1 };
enum {
    DOLLY_MAINTENANCE_EXCLUSIVE_PATHS = 1u << 0,
    DOLLY_MAINTENANCE_COLD_FENCE = 1u << 1,
    DOLLY_MAINTENANCE_MEDIA_ID = 1u << 2,
    DOLLY_MAINTENANCE_DURABLE_FLUSH = 1u << 3,
    DOLLY_MAINTENANCE_INDEPENDENT_STORE = 1u << 4,
    DOLLY_MAINTENANCE_REQUIRED = (1u << 5) - 1
};

typedef enum {
    DOLLY_MAINTENANCE_UNQUALIFIED = 0,
    DOLLY_MAINTENANCE_FIXTURE,
    DOLLY_MAINTENANCE_QUALIFIED
} DollyMaintenanceQualification;

typedef struct {
    DollyMaintenanceFence extent;
    uint64_t epoch;
} DollyMaintenanceTarget;

typedef struct {
    DollyMaintenanceTarget target;
    unsigned abi, capabilities;
} DollyMaintenanceOffer;

typedef enum {
    DOLLY_MAINTENANCE_ADMIT_OK,
    DOLLY_MAINTENANCE_ADMIT_UNSUPPORTED,
    DOLLY_MAINTENANCE_ADMIT_ABI,
    DOLLY_MAINTENANCE_ADMIT_UNQUALIFIED,
    DOLLY_MAINTENANCE_ADMIT_CAPABILITIES,
    DOLLY_MAINTENANCE_ADMIT_TARGET
} DollyMaintenanceAdmission;

/* Shared geometry and identity rules, neither function grants admission. */
int dolly_maintenance_target_valid(const DollyMaintenanceTarget *);
int dolly_maintenance_targets_match(const DollyMaintenanceTarget *,
                                    const DollyMaintenanceTarget *);

/* Local qualification is supplied by Dolly's reviewed backend integration,
 * never by an Exec reply, IFF or user setting. The offer comes from that
 * integration, as a decoded in-process descriptor, not a wire struct.
 * Admission is only a preflight: even OK gives no write permission. Acquire
 * and enforce an actual live lease, recheck media+epoch, and arm the durable
 * fence before dispatching any transaction writes. */
DollyMaintenanceAdmission dolly_maintenance_check_offer(
        DollyMaintenanceQualification qualification,
        const DollyMaintenanceTarget *expected,
        const DollyMaintenanceOffer *offer);

#endif
