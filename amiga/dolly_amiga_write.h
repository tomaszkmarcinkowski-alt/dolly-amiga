#ifndef DOLLY_AMIGA_WRITE_H
#define DOLLY_AMIGA_WRITE_H

#include "dolly_block_target.h"

struct IOStdReq;

/* Borrowed resources. The caller must hold the destination exclusively,
 * revalidate its identity and extent, and qualify CMD_WRITE/CMD_UPDATE
 * and the DMA buffer for this driver before invoking the adapter. */
typedef struct DollyAmigaWriteTarget {
    struct IOStdReq *request;
    void *bounce;
    size_t bounce_bytes;
    uint64_t capacity,start,length;
    uint32_t sector_bytes,max_transfer;
    uint32_t dma_mask,dma_alignment;
    int nsd64; /* READ64 and WRITE64 qualified on request */
    unsigned retry_limit; /* readback only: never blindly retry writes */
} DollyAmigaWriteTarget;

/* Absolute, sector-aligned read using the qualified target handle and DMA buffer. */
DollyBlockReadResult dolly_amiga_write_target_read(const DollyAmigaWriteTarget *target,
                       uint64_t offset,void *data,size_t bytes);

/* Confirm the normal transport update command before the first write. */
int dolly_amiga_write_target_update(const DollyAmigaWriteTarget *target);

/* Offset is relative to start. Data must not overlap the DMA buffer.
 * The caller must stop on any failure after submission. */
DollyBlockWriteStatus dolly_amiga_write_batch(const DollyAmigaWriteTarget *target,
                       uint64_t offset,const void *data,size_t bytes,int verify);

typedef enum DollyRdbCommitStatus {
    DOLLY_RDB_COMMIT_REJECTED,
    DOLLY_RDB_COMMIT_BUSY_OR_CHANGED,
    DOLLY_RDB_COMMIT_FLUSH_UNAVAILABLE,
    DOLLY_RDB_COMMIT_VERIFIED,
    DOLLY_RDB_COMMIT_ROLLED_BACK,
    DOLLY_RDB_COMMIT_RECOVERY_REQUIRED
} DollyRdbCommitStatus;

typedef struct DollyRdbCommitResult {
    DollyRdbCommitStatus status;
    int part_verified;
    unsigned final_verified;
} DollyRdbCommitResult;

/* Exact reread of the qualified target's reserved prefix at byte zero. */
int dolly_amiga_rdb_snapshot_matches(const DollyAmigaWriteTarget *target,
                                    const unsigned char *original,size_t bytes);

/* The caller has validated the PART change and stored a verified recovery
 * image. The target covers the reserved RDB at byte zero. */
DollyRdbCommitResult dolly_amiga_commit_rdb_part(const DollyAmigaWriteTarget *target,
    const unsigned char *original,size_t bytes,unsigned part,const unsigned char *replacement,
    int (*idle)(void *),void *context);
#endif
