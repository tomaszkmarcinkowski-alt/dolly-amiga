#ifndef DOLLY_UNFORMAT_SFS_H
#define DOLLY_UNFORMAT_SFS_H

#include "dolly_disk_vet.h"

enum { DOLLY_UNFORMAT_SFS_MAX_PATCHES = 64 };

typedef enum DollyUnformatSfsResult {
    DOLLY_UNFORMAT_SFS_REFUSED = 0,
    DOLLY_UNFORMAT_SFS_READY,
    DOLLY_UNFORMAT_SFS_STOPPED,
    DOLLY_UNFORMAT_SFS_IO_ERROR
} DollyUnformatSfsResult;

typedef struct DollyUnformatSfsPlan {
    unsigned count;
    DollyVetRootChecksumPlan patches[DOLLY_UNFORMAT_SFS_MAX_PATCHES];
} DollyUnformatSfsPlan;

enum { DOLLY_UNFORMAT_SFS_MAX_FRAGMENTS = 32 };

typedef enum DollyUnformatSfsJournalBlock {
    DOLLY_SFS_JOURNAL_ENCODING_UNSUPPORTED,
    DOLLY_SFS_JOURNAL_BLOCK_INVALID,
    DOLLY_SFS_JOURNAL_BLOCK_VALID,
    DOLLY_SFS_JOURNAL_BLOCK_IDENTICAL
} DollyUnformatSfsJournalBlock;

enum { DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS = 36 };

typedef struct DollyUnformatSfsFileLink {
    /* Empty corroborated entries have no data extent and no bitmap claim. */
    uint32_t object, container, first_block, blocks;
    uint64_t logical_bytes;
    uint8_t owner_bytes_missing, terminal_explicit, allocation_corroborated;
} DollyUnformatSfsFileLink;

/* Ordered exactly as in the retained directory. Name offsets index
 * NUL-terminated components in names (not paths). A nonempty review
 * describes only the projected subtree, never the full old volume. */
typedef struct DollyUnformatSfsReview {
    unsigned count;
    char directory[31];
    struct {
        unsigned name_offset;
        uint32_t object;
        uint64_t logical_bytes;
    } files[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
    char names[512];
} DollyUnformatSfsReview;

typedef struct DollyUnformatSfsEvidence {
    uint32_t first_fragment;
    unsigned fragments, operations;
    struct {
        uint32_t block;
        uint16_t encoded_bytes, retained_words;
        uint8_t from_zero;
        DollyUnformatSfsJournalBlock decoded32;
    } targets[DOLLY_UNFORMAT_SFS_MAX_PATCHES];
    unsigned file_links;
    DollyUnformatSfsFileLink links[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
    DollyUnformatSfsReview review; /* populated only after projection audit */
} DollyUnformatSfsEvidence;

/* Read-only: find one bounded detached TRST operation stream on a
 * verified empty SFS Quick Format scaffold. Report how each record
 * decodes under the native 32-bit run format observed in test captures.
 * READY describes framing, not freshness, recoverability or approval.
 * Temporary decoded blocks are never exposed as a patch or replayed. */
DollyUnformatSfsResult dolly_unformat_sfs_survey(DollyBlockSource *,
    const DollyVetLayout *,const DollyVetHooks *,DollyUnformatSfsEvidence *);

enum { DOLLY_SFS_LOCAL_PROJECTION_SECTORS = 7 };
/* Private transaction input: an audited read-only projection borrows
 * the immutable source until closed. It does not expose a writer. */
DollyUnformatSfsResult dolly_unformat_sfs_open_projection(DollyBlockSource *,
    const DollyVetLayout *,const DollyVetHooks *,DollyBlockSource **,DollyUnformatSfsReview *);

typedef struct DollyUnformatSfsSelection {
    uint32_t object;
    const char *name; /* Exact reviewed filename within the corroborated drawer. */
} DollyUnformatSfsSelection;

/* Read-only partial projection of selected regular files. The caller
 * keeps the selection and source immutable; no write is authorized. */
DollyUnformatSfsResult dolly_unformat_sfs_select_projection(DollyBlockSource *,
    const DollyVetLayout *,const DollyVetHooks *,const DollyUnformatSfsSelection *,unsigned,
    DollyBlockSource **,DollyUnformatSfsReview *);

/* For an immutable input, audit a partial normalized SFS reconstruction
 * in a temporary read-only overlay. No sectors leave this API and no writes are made.
 * A clean audit does not prove that the historical volume was complete. */
DollyUnformatSfsResult dolly_unformat_sfs_audit_projection(DollyBlockSource *,
    const DollyVetLayout *,const DollyVetHooks *,DollyUnformatSfsEvidence *);

/*
 * For two immutable whole-disk images with the same selected RDB layout and an
 * independently trusted full pre-format reference. Only the supported
 * same-variant SFS/0 or SFS/2 quick-format metadata footprint may differ.
 * All bytes outside the selected partition must be identical. The current
 * volume must be pristine and empty apart from its scaffold.
 * A READY plan does not authorize an in-place write.
 */
DollyUnformatSfsResult dolly_unformat_sfs_plan(DollyBlockSource *,
    const DollyVetLayout *, DollyBlockSource *, const DollyVetLayout *,
    const DollyVetHooks *, DollyUnformatSfsPlan *);

/* Revalidate the proposal against both source images, then write only to a
 * caller-owned new staging file. The caller must delete on any failure,
 * close and reopen read-only, call verify, then publish without overwriting.
 * These APIs cannot write to either source image. */
typedef int (*DollyUnformatSfsStage)(void *, const void *, size_t);
#ifdef DOLLY_QA_SFS_PROJECTION
/* Test fixture sink only, excluded from ordinary host and Amiga builds. */
DollyUnformatSfsResult dolly_unformat_sfs_qa_fixture(DollyBlockSource *,
    const DollyVetLayout *,const DollyVetHooks *,DollyUnformatSfsEvidence *,
    DollyUnformatSfsStage,void *);
#endif
DollyUnformatSfsResult dolly_unformat_sfs_stage(DollyBlockSource *,
    const DollyVetLayout *, DollyBlockSource *, const DollyVetLayout *,
    const DollyVetHooks *, const DollyUnformatSfsPlan *,
    DollyUnformatSfsStage, void *);
DollyUnformatSfsResult dolly_unformat_sfs_verify(DollyBlockSource *,
    DollyBlockSource *, const DollyVetLayout *, const DollyVetHooks *);

#endif
