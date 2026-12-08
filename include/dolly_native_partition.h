#ifndef DOLLY_NATIVE_PARTITION_H
#define DOLLY_NATIVE_PARTITION_H

/* Validated native partition snapshot, independent of OS/device handles. */
#include "dolly_dma_policy.h"
#include <stdint.h>

#define DOLLY_PART_MAX 16u
typedef struct DollyNativePartition {
    char label[40];     /* RDB drive name, or explicit MBR entry */
    char summary[160];  /* formatted from validated on-disk fields */
    uint64_t start_bytes,length_bytes;
    uint32_t descriptor_block;
    uint32_t low_cyl,high_cyl,fs_block_bytes,sectors_per_block,reserved_blocks,preallocated_blocks,dos_type;
    uint32_t rdb_heads,rdb_blocks_per_track,rdb_sector_origin;
    uint32_t max_transfer,dma_mask;
    DollyIoHints io_hints;
    int32_t boot_priority;
    unsigned char dos_type_present,boot_priority_present;
    unsigned char max_transfer_present,dma_mask_present;
    uint8_t mbr_type;
    uint8_t mbr_slot;
    uint8_t mbr_active;
    uint8_t mbr_container;
    unsigned char is_rdb,outside_media;
    unsigned char rdb_bootable,rdb_automount,rdb_overlaps_reserved;
} DollyNativePartition;
typedef enum DollyNativePartitionFormat {
    DOLLY_NATIVE_PARTITION_NONE,
    DOLLY_NATIVE_PARTITION_RDB,
    DOLLY_NATIVE_PARTITION_MBR
} DollyNativePartitionFormat;
typedef struct DollyNativePartitionMap {
    unsigned count;
    DollyNativePartitionFormat format;
    uint32_t rdb_header_block;
    uint32_t rdb_backup_blocks; /* raw prefix length in 512-byte blocks */
    unsigned char mbr_backup_available,rdb_capacity_mismatch,no_partition_table;
    char status[96];
    DollyNativePartition parts[DOLLY_PART_MAX];
} DollyNativePartitionMap;

#endif
