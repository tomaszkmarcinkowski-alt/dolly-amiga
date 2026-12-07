#ifndef DOLLY_RDB_H
#define DOLLY_RDB_H
/* Host-side, read-only Amiga RDB inspection. No disk writes. */
#include "dolly_block_source.h"
#include <stdint.h>
#define DOLLY_RDB_MAX_PARTITIONS 128u
#define DOLLY_RDB_END UINT32_C(0xffffffff)
typedef enum DollyRdbStatus {
 DOLLY_RDB_OK=0, DOLLY_RDB_NOT_FOUND, DOLLY_RDB_BAD_ARGUMENT,
 DOLLY_RDB_BAD_BLOCK, DOLLY_RDB_BAD_CHECKSUM, DOLLY_RDB_OUT_OF_RANGE,
 DOLLY_RDB_CYCLE, DOLLY_RDB_TOO_MANY, DOLLY_RDB_READ_ERROR
} DollyRdbStatus;
typedef struct DollyPartition {
 uint32_t descriptor_block;
 uint32_t low_cylinder, high_cylinder, dos_type;
 uint32_t max_transfer_bytes; /* DosEnvec de_MaxTransfer, not raw I/O limit */
 uint8_t max_transfer_present;
 uint8_t dos_type_present; /* Distinguish absent DosType from value zero */
 uint32_t buffer_count, buffer_memory_type, dma_mask;
 uint32_t block_size_longwords, sectors_per_block, reserved_blocks, preallocated_blocks;
 uint32_t sector_origin;
 int32_t boot_priority;
 uint8_t boot_priority_present;
 uint8_t buffer_count_present, buffer_memory_type_present, dma_mask_present;
 uint64_t start_bytes, length_bytes;
 char name[32];
} DollyPartition;
typedef struct DollyRdb {
 uint64_t base_offset;
 uint32_t block_bytes, header_block, partition_head;
 uint32_t cylinders, heads, sectors;
 unsigned partition_count;
 DollyPartition partitions[DOLLY_RDB_MAX_PARTITIONS];
} DollyRdb;
/* Bounded scan [0,scan_blocks) relative to base_offset.
 * block_bytes is the device block size and RDB block-pointer unit.
 * All coordinates require checksum and bounds validation.
 */
DollyRdbStatus dolly_rdb_scan(DollyBlockSource *source,uint64_t base_offset,
 uint32_t block_bytes,uint32_t scan_blocks,DollyRdb *out);
/* Inspect declared extents even when they exceed the device. Metadata reads
 * remain bounded. Callers must never use these extents as I/O bounds. */
DollyRdbStatus dolly_rdb_scan_extents(DollyBlockSource *source,
 uint32_t block_bytes,uint32_t scan_blocks,DollyRdb *out);
const char *dolly_rdb_status_name(DollyRdbStatus status);

enum { DOLLY_RDB_COPY_SECTOR_BYTES=512 };
typedef struct DollyRdbCopyLayout {
 uint32_t dos_type, block_bytes, sectors_per_block, sector_origin;
 uint32_t reserved_blocks, preallocated_blocks;
} DollyRdbCopyLayout;
typedef struct DollyRdbCopyPlan {
 DollyRdbCopyLayout before, after;
 unsigned char replacement[DOLLY_RDB_COPY_SECTOR_BYTES];
} DollyRdbCopyPlan;
/* Stage a PART-only layout change with the same byte extent. Returns a
 * diagnostic on refusal. The caller must validate the surrounding RDB. */
const char *dolly_rdb_plan_copy_layout(const unsigned char *part,
 uint64_t start,uint64_t length,const DollyRdbCopyLayout *desired,DollyRdbCopyPlan *out);

typedef struct DollyRdbHandler {
 uint32_t version, segments, patch_flags;
} DollyRdbHandler;
/* Find the highest-version exact DosType with a bounded FSHD/LSEG chain.
 * The segment scan checks structure, checksums and the initial HUNK tag. */
DollyRdbStatus dolly_rdb_find_handler(DollyBlockSource *source,uint32_t header_block,
 uint32_t dos_type,DollyRdbHandler *out);
#endif
