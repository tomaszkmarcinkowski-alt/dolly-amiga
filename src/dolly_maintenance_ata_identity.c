#include "dolly_maintenance_ata_identity.h"

#include <string.h>

/* ATA8-ACS 7.16.7.54: high word first, IEEE Registered (NAA 5).
 * Reject reserved-looking OUIs; this is intentionally a qualification
 * subset, not a general-purpose disk information decoder. */
static int valid_wwn(uint64_t wwn)
{
    const uint64_t oui = (wwn >> 36) & UINT64_C(0xffffff);
    return (wwn >> 60) == 5 && oui && oui != UINT64_C(0xffffff);
}

uint64_t dolly_ata_identify_wwn(const uint16_t *w, size_t count)
{
    if (!w || count != DOLLY_ATA_IDENTIFY_WORDS ||
        (w[0] != 0x848a && (w[0] & 0x8004)) ||
        (w[84] & 0xc100) != 0x4100 || (w[87] & 0xc100) != 0x4100)
        return 0;

    /* Word 255 is optional. Verify the byte sum if the signature is set. */
    if ((w[255] & 0xff) == 0xa5) {
        unsigned sum = 0;
        for (size_t i = 0; i < count; ++i)
            sum += (w[i] >> 8) + (w[i] & 0xffu);
        if (sum & 0xffu)
            return 0;
    }

    uint64_t wwn = 0;
    for (size_t i = 108; i <= 111; ++i)
        wwn = (wwn << 16) | w[i];
    return valid_wwn(wwn) ? wwn : 0;
}

int dolly_maintenance_match_ata_identity(uint64_t enrolled,
        const uint16_t *first, size_t first_count,
        const uint16_t *second, size_t second_count, unsigned char *out)
{
    if (!out || !valid_wwn(enrolled) || first == second ||
        dolly_ata_identify_wwn(first, first_count) != enrolled ||
        dolly_ata_identify_wwn(second, second_count) != enrolled)
        return 0;

    unsigned char id[DOLLY_MAINTENANCE_ID_BYTES] = "DOLLY-ATA-WWN1";
    for (size_t i = 0; i < 8; ++i)
        id[31-i] = (unsigned char)(enrolled >> (i*8));
    memcpy(out, id, sizeof(id));
    return 1;
}
