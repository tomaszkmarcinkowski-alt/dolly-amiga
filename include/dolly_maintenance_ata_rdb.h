#ifndef DOLLY_MAINTENANCE_ATA_RDB_H
#define DOLLY_MAINTENANCE_ATA_RDB_H

#include "dolly_maintenance_ata_identity.h"
#include "dolly_maintenance_admission.h"
#include "dolly_rdb.h"

typedef struct {
    uint64_t epoch, bytes;
    uint32_t unit, sector;
} DollyAtaControllerView;

/* All callbacks must address the same bound unit under the same controller
 * worker lock. The epoch must change on loss/rebinding, including resets
 * that return the same unit number. Two agreeing reads are not a lock. */
typedef struct {
    void *context;
    int (*view)(void *, DollyAtaControllerView *);
    size_t (*identify)(void *, uint16_t *, size_t);
    DollyBlockReadFn read;
} DollyAtaReadProbe;

typedef struct {
    DollyAtaControllerView unit;
    uint64_t enrolled_wwn, first, length;
    uint32_t part_block;
} DollyAtaRdbExpected;

/* Caller-owned scratch, keep off a small Amiga task stack. */
typedef struct {
    unsigned char metadata[16*512], sector[512];
    uint16_t identify[2][DOLLY_ATA_IDENTIFY_WORDS];
    DollyRdb parsed;
} DollyAtaRdbScratch;

/* Only the restricted DOS/1 in-place candidate is inspected. Reads are
 * limited to the first 16 sectors; unusual metadata placement is refused.
 * Success is an identity-only observation, never admission to write. */
int dolly_maintenance_probe_ata_rdb(const DollyAtaReadProbe *,
        const DollyAtaRdbExpected *, DollyAtaRdbScratch *, DollyMaintenanceOffer *);

#endif
