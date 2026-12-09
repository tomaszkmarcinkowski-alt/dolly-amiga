#include "dolly_maintenance_binding.h"

#include <string.h>

/* Wire v1, big endian. No compiler layout, pointers, or trust fields. */
enum {
    ABI = 4, CAPS = 8, RESERVED1 = 12, ECHO = 16, EPOCH = 24,
    BYTES = 32, FIRST = 40, LENGTH = 48, SECTOR = 56, RESERVED2 = 60,
    ID = 64
};

static uint64_t read_be(const unsigned char *p, unsigned n)
{
    uint64_t value = 0;
    while (n--)
        value = (value << 8) | *p++;
    return value;
}

static void write_be(unsigned char *p, unsigned n, uint64_t value)
{
    while (n) {
        p[--n] = (unsigned char)value;
        value >>= 8;
    }
}

int dolly_maintenance_report_binding(unsigned char *out, size_t size,
        uint64_t echo, const DollyMaintenanceOffer *o)
{
    if (!out || size != DOLLY_MAINTENANCE_BINDING_BYTES || !echo || !o ||
        o->abi != DOLLY_MAINTENANCE_CONTRACT_V1 ||
        (o->capabilities & ~DOLLY_MAINTENANCE_REQUIRED) ||
        !(o->capabilities & DOLLY_MAINTENANCE_MEDIA_ID) ||
        !dolly_maintenance_target_valid(&o->target))
        return 0;
    const DollyMaintenanceFence *e = &o->target.extent;
    unsigned char frame[DOLLY_MAINTENANCE_BINDING_BYTES] = {0};
    memcpy(frame, "DMB1", 4);
    write_be(frame + ABI, 4, o->abi);
    write_be(frame + CAPS, 4, o->capabilities);
    write_be(frame + ECHO, 8, echo);
    write_be(frame + EPOCH, 8, o->target.epoch);
    write_be(frame + BYTES, 8, e->bytes);
    write_be(frame + FIRST, 8, e->first);
    write_be(frame + LENGTH, 8, e->length);
    write_be(frame + SECTOR, 4, e->sector);
    memcpy(frame + ID, e->id, sizeof(e->id));
    memcpy(out, frame, sizeof(frame));
    return 1;
}

int dolly_maintenance_parse_binding(DollyMaintenanceOffer *out,
        const unsigned char *p, size_t size, uint64_t echo,
        const DollyMaintenanceTarget *expected)
{
    if (!out || !p || size != DOLLY_MAINTENANCE_BINDING_BYTES ||
        !echo || !expected || memcmp(p, "DMB1", 4) != 0 ||
        read_be(p + ABI, 4) != DOLLY_MAINTENANCE_CONTRACT_V1 ||
        read_be(p + RESERVED1, 4) || read_be(p + RESERVED2, 4) ||
        read_be(p + ECHO, 8) != echo)
        return 0;

    uint64_t caps = read_be(p + CAPS, 4), sector = read_be(p + SECTOR, 4);
    if ((caps & ~(uint64_t)DOLLY_MAINTENANCE_REQUIRED) ||
        !(caps & DOLLY_MAINTENANCE_MEDIA_ID) ||
        (unsigned)sector != sector)
        return 0;

    DollyMaintenanceOffer o = {0};
    o.abi = DOLLY_MAINTENANCE_CONTRACT_V1;
    o.capabilities = (unsigned)caps;
    o.target.epoch = read_be(p + EPOCH, 8);
    o.target.extent.bytes = read_be(p + BYTES, 8);
    o.target.extent.first = read_be(p + FIRST, 8);
    o.target.extent.length = read_be(p + LENGTH, 8);
    o.target.extent.sector = (unsigned)sector;
    memcpy(o.target.extent.id, p + ID, sizeof(o.target.extent.id));
    if (!dolly_maintenance_targets_match(expected, &o.target))
        return 0;
    *out = o;
    return 1;
}
