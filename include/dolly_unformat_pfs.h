#ifndef DOLLY_UNFORMAT_PFS_H
#define DOLLY_UNFORMAT_PFS_H
#include "dolly_allocation_probe.h"

/* Reference-assisted restoration to a NEW whole-disk HDF. Partition uses
 * the one-based RDB ordinal; 0 accepts only a single-partition image.
 * The caller must attest that its reference is the independently trusted
 * pre-format image, not just some structurally consistent PFS filesystem.
 * The supplied inputs are read only. No native disk/journal path. */
typedef enum DollyUnformatPfsStatus {
    DOLLY_UNFORMAT_PFS_REFUSED=0,
    DOLLY_UNFORMAT_PFS_READY,
    DOLLY_UNFORMAT_PFS_STOPPED,
    DOLLY_UNFORMAT_PFS_STAGE_ERROR
} DollyUnformatPfsStatus;
typedef enum DollyUnformatPfsStage {
    DOLLY_UNFORMAT_PFS_PROVE,
    DOLLY_UNFORMAT_PFS_COPY,
    DOLLY_UNFORMAT_PFS_VERIFY
} DollyUnformatPfsStage;
typedef int (*DollyUnformatPfsPoll)(void *,DollyUnformatPfsStage,uint64_t,uint64_t);

typedef struct DollyUnformatPfsPlan {
    uint64_t disk_bytes,start,length;
    unsigned partition;
    DollyPfsUnformatReport scope;
    /* Volatile change detection only; not authentication of the reference. */
    uint32_t current_crc,reference_crc;
} DollyUnformatPfsPlan;

typedef struct DollyUnformatPfsScratch {
    void *context;
    /* The adapter must hold a fresh, exclusive scratch file kept separate
     * from both checked inputs; none of these callbacks may
     * open, truncate, rename or write to a source or final path. */
    int (*write)(void *,uint64_t,const void *,size_t);
    int (*flush)(void *);
    DollyBlockReadFn readback;
} DollyUnformatPfsScratch;

/* Forensic preview on one explicitly selected extent. Never authorizes writes. */
DollyUnformatPfsStatus dolly_unformat_pfs_survey(DollyBlockSource *current,
    unsigned partition,DollyUnformatPfsPoll,void *,unsigned *selected,DollyPfsUnformatSurvey *);
/* Read-only synthetic view; keep current open and immutable. */
DollyUnformatPfsStatus dolly_unformat_pfs_open_candidate(DollyBlockSource *current,
    unsigned partition,DollyUnformatPfsPoll,void *,unsigned *selected,DollyBlockSource **view);
DollyUnformatPfsStatus dolly_unformat_pfs_probe(DollyBlockSource *current,
    DollyBlockSource *reference,unsigned partition,DollyUnformatPfsPoll,void *,
    DollyUnformatPfsPlan *);
DollyUnformatPfsStatus dolly_unformat_pfs_stage(DollyBlockSource *current,
    DollyBlockSource *reference,const DollyUnformatPfsPlan *,const DollyUnformatPfsScratch *,
    DollyUnformatPfsPoll,void *);
/* READY from stage permits publishing only that verified scratch file.
 * Discard it on every other result. READY from probe confers no I/O rights. */

#endif
