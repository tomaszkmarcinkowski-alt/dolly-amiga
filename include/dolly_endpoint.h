#ifndef DOLLY_ENDPOINT_H
#define DOLLY_ENDPOINT_H
#include <stdint.h>
typedef enum DollyEndpointKind {
    DOLLY_ENDPOINT_NONE=0,
    DOLLY_ENDPOINT_UNIT=1,       /* physical device/unit */
    DOLLY_ENDPOINT_PARTITION=2,  /* RDB/MBR partition of a physical unit */
    DOLLY_ENDPOINT_FILE=3,
    DOLLY_ENDPOINT_LOGICAL=4     /* DOS mounted logical device */
} DollyEndpointKind;
typedef enum DollyEndpointMode {
    DOLLY_MODE_PHYSICAL=0,
    DOLLY_MODE_LOGICAL=1,
    DOLLY_MODE_PARTITION=2,
    DOLLY_MODE_FILE=3
} DollyEndpointMode;
typedef enum DollyImageFormat {
    DOLLY_IMAGE_RAW=0,
    DOLLY_IMAGE_HDF=1,
    DOLLY_IMAGE_ADF=2,
    DOLLY_IMAGE_IFF_DOLY=3,
    DOLLY_IMAGE_IFF_FAST=4,
    DOLLY_IMAGE_IFF_COMPACT=5
} DollyImageFormat;
typedef enum DollyOutsideRange {
    DOLLY_RANGE_STRICT=0,
    DOLLY_RANGE_ZERO_FILL=1,
    DOLLY_RANGE_AS_IS=2
} DollyOutsideRange;
typedef struct DollyEndpoint {
    DollyEndpointKind kind;
    uint8_t device;
    uint8_t unit;
    uint8_t partition;
    uint8_t logical;
    DollyImageFormat image_format; /* Selected output format; no writer yet. */
    char path[256];
    uint64_t partition_start_bytes,partition_length_bytes;
    uint64_t confirmed_capacity_bytes;
    DollyOutsideRange outside_range;
    uint32_t selected_rdb_dos_type; /* Picker hint only. Zero until RDB is known. */
} DollyEndpoint;
typedef enum DollyDemoOperation {
    DOLLY_DEMO_SCAN=0,
    DOLLY_DEMO_INVENTORY=1,
    DOLLY_DEMO_COPY=2,
    DOLLY_DEMO_RESTORE=3,
    DOLLY_DEMO_CREATE_IMAGE=4,
    DOLLY_DEMO_DISK_VET=5, /* Read-only filesystem audit, image only */
    DOLLY_DEMO_RDB_RECOVERY=6 /* Read-only draft from a plain image */
} DollyDemoOperation;
/* A mode mask is indexed by the stable DollyEndpointMode enum.
 * Berserk relaxes nonsensical combinations, never safety checks.
 * A zero mask means that role cannot be selected yet.
 */
#define DOLLY_MODE_BIT(mode) (1u << (unsigned)(mode))
unsigned dolly_allowed_modes(DollyDemoOperation operation,unsigned role,
                             DollyEndpointKind source_kind,unsigned berserk);
int dolly_mode_allowed(unsigned mask,DollyEndpointMode mode);
void dolly_endpoint_clear(DollyEndpoint *e);
int dolly_endpoint_set_unit(DollyEndpoint *e,unsigned device,unsigned unit);
int dolly_endpoint_set_partition(DollyEndpoint *e,unsigned device,
                                 unsigned unit,unsigned partition);
int dolly_endpoint_set_logical(DollyEndpoint *e,unsigned logical);
int dolly_endpoint_set_file(DollyEndpoint *e,const char *path);
DollyEndpointMode dolly_endpoint_mode(const DollyEndpoint *e);
int dolly_demo_needs_target(DollyDemoOperation op);
int dolly_demo_can_start(DollyDemoOperation op,
                         const DollyEndpoint *source,
                         const DollyEndpoint *target);
/* Selection-only checks. Resolve both endpoints and check physical ranges
 * before analyzing or copying. */
unsigned dolly_smart_copy_modes(void);
int dolly_smart_copy_can_start(const DollyEndpoint *source,const DollyEndpoint *target);
typedef enum DollyUnitRelation {
    DOLLY_UNIT_RANGE_UNKNOWN,
    DOLLY_UNIT_RANGE_OVERLAP,
    DOLLY_UNIT_RANGE_DISJOINT
} DollyUnitRelation;
DollyUnitRelation dolly_unit_relation(uint64_t first,uint64_t first_length,
                                    uint64_t second,uint64_t second_length);
#endif
