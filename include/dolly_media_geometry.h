#ifndef DOLLY_MEDIA_GEOMETRY_H
#define DOLLY_MEDIA_GEOMETRY_H
#include <stdint.h>
/* Populated only by an explicit user Query. Capacity is independent
 * of SCSI INQUIRY; no changes to the disk are made.
 */
typedef enum DollyGeometrySource {
    DOLLY_GEOMETRY_UNKNOWN=0,
    DOLLY_GEOMETRY_TRACKDISK=1,
    DOLLY_GEOMETRY_SCSI_CAPACITY10=2
} DollyGeometrySource;
typedef struct DollyMediaGeometry {
    uint64_t block_count;
    uint32_t block_bytes;
    unsigned char capacity_valid;
    unsigned char capacity_source;
    uint32_t cylinders,heads,sectors_per_track;
    uint32_t physical_sector_bytes; /* Zero when the driver cannot report it. */
    unsigned char sector_size_conflict;
} DollyMediaGeometry;

static inline int dolly_media_supports_512(const DollyMediaGeometry *geometry) {
    return geometry && geometry->capacity_valid && geometry->block_bytes==512u &&
           !geometry->sector_size_conflict &&
           (!geometry->physical_sector_bytes || geometry->physical_sector_bytes==512u);
}

/* IDENTIFY word 106 and words 117/118. Return zero for invalid metadata. */
static inline uint32_t dolly_ata_physical_sector_bytes(uint16_t descriptor,uint32_t words) {
    if((descriptor&0xc000u)!=0x4000u)return 0;
    unsigned exponent=(descriptor&0x2000u)?descriptor&15u:0u;
    if(!(descriptor&0x1000u))words=256u;
    if(words<256u || words>(UINT32_MAX>>(exponent+1u)))return 0;
    return words<<(exponent+1u);
}
#endif
