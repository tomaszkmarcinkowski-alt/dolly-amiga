#include "dolly_maintenance_admission.h"

#include <string.h>

int dolly_maintenance_target_valid(const DollyMaintenanceTarget *target)
{
    static const unsigned char no_id[DOLLY_MAINTENANCE_ID_BYTES] = {0};
    if (!target)
        return 0;
    const DollyMaintenanceFence *e = &target->extent;

    return target->epoch && e->sector && e->bytes && e->length &&
           e->first <= e->bytes && e->length <= e->bytes - e->first &&
           e->bytes % e->sector == 0 && e->first % e->sector == 0 &&
           e->length % e->sector == 0 &&
           memcmp(e->id, no_id, sizeof(no_id)) != 0;
}

int dolly_maintenance_targets_match(const DollyMaintenanceTarget *expected,
                                    const DollyMaintenanceTarget *actual)
{
    return dolly_maintenance_target_valid(expected) &&
           dolly_maintenance_target_valid(actual) &&
           actual->epoch == expected->epoch &&
           actual->extent.bytes == expected->extent.bytes &&
           actual->extent.sector == expected->extent.sector &&
           actual->extent.first == expected->extent.first &&
           actual->extent.length == expected->extent.length &&
           memcmp(actual->extent.id, expected->extent.id,
                  sizeof(actual->extent.id)) == 0;
}

DollyMaintenanceAdmission dolly_maintenance_check_offer(
        DollyMaintenanceQualification qualification,
        const DollyMaintenanceTarget *expected,
        const DollyMaintenanceOffer *offer)
{
    if (!offer)
        return DOLLY_MAINTENANCE_ADMIT_UNSUPPORTED;
    if (offer->abi != DOLLY_MAINTENANCE_CONTRACT_V1)
        return DOLLY_MAINTENANCE_ADMIT_ABI;
    if (qualification != DOLLY_MAINTENANCE_QUALIFIED)
        return DOLLY_MAINTENANCE_ADMIT_UNQUALIFIED;
    if ((offer->capabilities & DOLLY_MAINTENANCE_REQUIRED) != DOLLY_MAINTENANCE_REQUIRED)
        return DOLLY_MAINTENANCE_ADMIT_CAPABILITIES;

    if (!dolly_maintenance_targets_match(expected, &offer->target))
        return DOLLY_MAINTENANCE_ADMIT_TARGET;

    return DOLLY_MAINTENANCE_ADMIT_OK;
}
