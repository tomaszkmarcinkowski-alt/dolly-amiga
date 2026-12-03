#ifndef DOLLY_DISK_VET_H
#define DOLLY_DISK_VET_H
#include "dolly_block_source.h"

typedef enum DollyVetStage {
    DOLLY_VET_SOURCE, DOLLY_VET_ROOT, DOLLY_VET_BITMAP, DOLLY_VET_ENTRIES
} DollyVetStage;
typedef enum DollyVetLevel {
    DOLLY_VET_INFO, DOLLY_VET_ISSUE, DOLLY_VET_LIMIT
} DollyVetLevel;
typedef enum DollyVetOutcome {
    DOLLY_VET_CHECKED, DOLLY_VET_FINDINGS, DOLLY_VET_INCOMPLETE, DOLLY_VET_STOPPED
} DollyVetOutcome;

#define DOLLY_VET_NO_BLOCK UINT32_MAX

typedef struct DollyVetLayout {
    uint64_t start, length;
    uint32_t block_bytes, reserved, dos_type; /* dos_type 0: detect from boot block */
} DollyVetLayout;
typedef struct DollyVetReport {
    uint64_t bytes_read; /* physical bytes returned, including repeated reads */
    uint32_t dos_type, blocks, issues;
    int reached_end; /* all supported traversal stages were visited */
    DollyVetOutcome outcome;
} DollyVetReport;
typedef struct DollyVetHooks {
    void *context;
    /* False requests a stop between bounded reads or at a phase boundary. */
    int (*poll)(void *, DollyVetStage, uint64_t bytes_read);
    /* Block numbers are relative to the selected volume, not the disk. */
    void (*line)(void *, DollyVetLevel, uint32_t block, const char *message);
} DollyVetHooks;

typedef struct DollyVetPartition {
    DollyVetLayout layout;
    char name[32]; /* Display-safe PART name. */
    unsigned number; /* One-based position in the RDB chain. */
} DollyVetPartition;
/* Called for multi-partition images with the supported partitions only.
 * Return a zero-based index into choices, or -1 to stop without reading a
 * filesystem. The array lives only for the call. Coordinates are read-only. */
typedef int (*DollyVetPick)(void *context, const DollyVetPartition *choices,
                            unsigned count);
DollyVetReport dolly_vet_image_pick(DollyBlockSource *, const DollyVetHooks *,
                                   DollyVetPick, void *pick_context);
/* Raw OFS/FFS or an unambiguous single-partition OFS/FFS RDB. */
DollyVetReport dolly_vet_image(DollyBlockSource *, const DollyVetHooks *);
DollyVetReport dolly_vet_volume(DollyBlockSource *, const DollyVetLayout *,
                               const DollyVetHooks *);
#endif
