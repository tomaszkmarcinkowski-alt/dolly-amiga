#ifndef DOLLY_MAINTENANCE_ATA_IDENTITY_H
#define DOLLY_MAINTENANCE_ATA_IDENTITY_H

#include <stddef.h>
#include "dolly_maintenance_lease.h"

enum { DOLLY_ATA_IDENTIFY_WORDS = 256 };

/* Numerical ATA words already normalized by the controller transport,
 * never a cast from a raw byte buffer. Returns zero for missing, corrupt,
 * or unsupported identity. A valid WWN is a candidate, not an attestation. */
uint64_t dolly_ata_identify_wwn(const uint16_t *words, size_t count);

/* Controller worker only: independently enroll the expected physical WWN,
 * then supply two fresh IDENTIFY DEVICE reads taken under the same exclusive
 * controller binding, with no reset or change of medium in between.
 * On success produce an ATA-namespaced ID suitable for subsequent lease
 * comparisons. This helper neither verifies those transport properties nor
 * qualifies the backend, requests I/O, or admits writes. Leave output
 * untouched on refusal; never substitute model/serial, capacity, or HDF hash. */
int dolly_maintenance_match_ata_identity(uint64_t enrolled_wwn,
        const uint16_t *first, size_t first_count,
        const uint16_t *second, size_t second_count,
        unsigned char *out);

#endif
