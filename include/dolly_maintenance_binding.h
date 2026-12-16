#ifndef DOLLY_MAINTENANCE_BINDING_H
#define DOLLY_MAINTENANCE_BINDING_H

#include <stddef.h>
#include "dolly_maintenance_admission.h"

enum { DOLLY_MAINTENANCE_BINDING_BYTES = 96 };

/* The driver supplies observed media identity, epoch and one resolved
 * extent, not values copied from the caller or synthesized from geometry.
 * Echo is a nonzero, per-request correlation value, NOT authentication.
 * The caller still needs a reviewed transport to the already-open unit.
 * This interface cannot acquire a lease or perform any disk I/O. */
int dolly_maintenance_report_binding(unsigned char *, size_t, uint64_t echo,
                                     const DollyMaintenanceOffer *observed);

/* Refuses the whole frame unless its binding and echo match independently
 * observed values. Output is unchanged on failure. The decoded description
 * carries no qualification; apply Dolly's release-local policy separately. */
int dolly_maintenance_parse_binding(DollyMaintenanceOffer *, const unsigned char *,
        size_t, uint64_t expected_echo, const DollyMaintenanceTarget *expected);

#endif
