#ifndef DOLLY_UNFORMAT_SELECTIVE_TXN_H
#define DOLLY_UNFORMAT_SELECTIVE_TXN_H
#include "dolly_unformat_ffs_selective.h"

enum { DOLLY_UNFORMAT_SELECTIVE_DIGEST_BYTES=32 };
typedef struct DollyUnformatSelectiveJournal {
    uint64_t disk_bytes;
    DollyVetLayout target,reference;
    uint32_t partition; /* One-based position in checked RDB PART chain. */
    unsigned selected_count;
    uint32_t selected[DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES];
    /* Opaque stable media identity from the caller, not an address/unit string. */
    unsigned char media_id[32],disk_sha256[32],reference_sha256[32];
    DollyUnformatFfsSelectivePlan plan;
} DollyUnformatSelectiveJournal;

typedef enum DollyUnformatSelectiveDurability {
    DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED,
    DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED,
    DOLLY_UNFORMAT_SELECTIVE_AUTHORIZE_VOLATILE
} DollyUnformatSelectiveDurability;
/* PERSIST must confirm the approved exact binary packet was saved,
 * flushed, and re-read on an independent durable store. AUTHENTICATE
 * must establish the same immutable trusted receipt (e.g. authenticated
 * checkpoint), not just validate its internal checksum or reopen a path. */
typedef int (*DollyUnformatSelectiveDurable)(void *,DollyUnformatSelectiveDurability,
                                              const void *,size_t);

DollyUnformatFfsResult dolly_unformat_selective_prepare(const DollyVetSectorIO *,
    uint64_t disk_bytes,const unsigned char media_id[32],unsigned partition,
    DollyBlockSource *trusted_reference,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,unsigned,const DollyVetHooks *,
    DollyUnformatSelectiveJournal *);
size_t dolly_unformat_selective_journal_size(const DollyUnformatSelectiveJournal *);
int dolly_unformat_selective_journal_encode(const DollyUnformatSelectiveJournal *,void *,size_t);
int dolly_unformat_selective_journal_decode(const void *,size_t,DollyUnformatSelectiveJournal *);

/* Every callback must bind the same continuously locked OFFLINE disk and
 * the caller must keep both readers stable. No direct physical/GUI adapter
 * exists. After first attempted write, any failure is UNCERTAIN. */
DollyVetSectorResult dolly_unformat_selective_execute(const DollyVetSectorIO *,
    uint64_t disk_bytes,const unsigned char media_id[32],
    DollyBlockSource *trusted_reference,const DollyVetLayout *,
    const void *packet,size_t packet_bytes,int undo,
    DollyUnformatSelectiveDurable,void *,const DollyVetHooks *);

typedef enum DollyUnformatSelectiveMode {
    DOLLY_UNFORMAT_SELECTIVE_APPLY,
    DOLLY_UNFORMAT_SELECTIVE_RESUME,
    DOLLY_UNFORMAT_SELECTIVE_UNDO
} DollyUnformatSelectiveMode;
/* Portable guarded DOS/0 through DOS/3 transaction. The
 * receipt covers all of DURF, including the DUF1 and original boot block.
 * Every callback must bind the same continuously locked OFFLINE disk.
 * The boot block's unchanged tail is reverified before ABRT is cleared.
 * offer signals explicit Stop with approved, verified guarded state only. */
DollyVetSectorResult dolly_unformat_selective_execute_guarded(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],DollyBlockSource *,const DollyVetLayout *,
    const void *,size_t,DollyUnformatSelectiveMode,DollyUnformatSelectiveDurable,void *,
    const DollyVetHooks *,int *);
/* Inspect an interrupted DOS/0 through DOS/3 state against the independent approved
 * receipt, trusted reference, and original medium. Does not flush or write;
 * VERIFIED describes this inspection only, never grants write authority.
 * The caller must keep both read views stable during inspection. */
DollyVetSectorResult dolly_unformat_selective_verify_restore(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],DollyBlockSource *,const DollyVetLayout *,
    const void *,size_t,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *);
/* Confirmed fresh native Apply: the exact reviewed receipt stays in RAM.
 * Unlike a staged HDF, no approved file is required before ABRT is written.
 * An explicit Stop offers export only after the remaining state verifies. */
DollyVetSectorResult dolly_unformat_selective_apply_native(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],DollyBlockSource *,const DollyVetLayout *,
    const void *,size_t,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *,int *);
/* Start a newly confirmed plan on an already-ABRT partition. Any
 * existing writes must be an exact prefix of this plan. final_only
 * requires an already complete body and permits only the boot write. */
DollyVetSectorResult dolly_unformat_selective_restart_native(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],DollyBlockSource *,const DollyVetLayout *,
    const void *,size_t,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *,int *,int final_only);
/* Read-only check after the boot marker was removed but the controller
 * fence survived. RESUME expects the complete recovered filesystem;
 * UNDO expects exact pre-state (also valid if the write never began).
 * An ABRT boot, partial state, changed RDB or bad receipt never qualifies.
 * Keep exclusive access across verification and fence clearance. */
DollyVetSectorResult dolly_unformat_selective_verify_terminal(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],DollyBlockSource *,const DollyVetLayout *,
    const void *,size_t,DollyUnformatSelectiveMode,DollyUnformatSelectiveDurable,void *,
    const DollyVetHooks *);
/* Check the receipt's 1-based RDB ordinal and byte extent against an
 * explicit selection. This is a scope filter, not an authenticity check. */
int dolly_unformat_selective_receipt_matches_partition(const void *,size_t,
    unsigned,uint64_t,uint64_t);
/* Inspect a regular offline disk image, with an independently retained,
 * exact operator-approved IFF copy. This verifies image contents, not
 * physical media identity. None of the provided inputs is writable. */
DollyVetSectorResult dolly_unformat_selective_inspect_image(DollyBlockSource *,
    DollyBlockSource *,const void *,size_t,const void *,size_t,const DollyVetHooks *);
/* Resume or undo on a private, already materialized, unmounted image copy.
 * The caller owns stable exclusive access. Never use as a device adapter;
 * discard the scratch image if anything returns other than VERIFIED. */
DollyVetSectorResult dolly_unformat_selective_restore_staged_image(const DollyVetSectorIO *,
    uint64_t,DollyBlockSource *,const void *,size_t,const void *,size_t,
    DollyUnformatSelectiveMode,const DollyVetHooks *);
/* Read-only preparation of the exact reviewed selection and intended partition.
 * id is the caller's nonzero transaction binding for this staged image (not
 * physical media identity). READY returns a heap-allocated IFF for the caller
 * to free. It is not approval and cannot grant write authority. */
DollyUnformatFfsResult dolly_unformat_selective_review_image(DollyBlockSource *,
    const unsigned char id[32],unsigned,const DollyVetLayout *,DollyBlockSource *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,const DollyVetHooks *,
    void **,size_t *);
/* Local OFS, or FFS empty-file metadata only: bind the reviewed selection and exact
 * pre-state without a historical reference. No writer is called here. */
DollyUnformatFfsResult dolly_unformat_ofs_local_review_image(DollyBlockSource *,
    const unsigned char[32],unsigned,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,const DollyVetHooks *,
    void **,size_t *);
/* Portable guarded transaction on a continuously isolated device or
 * mock. Fresh Apply requires exact volatile approval; Resume/Undo require
 * the independently approved IFF. No historical input or native adapter. */
DollyVetSectorResult dolly_unformat_ofs_local_execute(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],const void *,size_t,
    DollyUnformatSelectiveMode,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *,int *);
/* Fresh Start over on an ABRT-marked but fully consistent empty OFS/FFS
 * scaffold. The review substitutes only DosType; execution checks the
 * raw marker and exact original metadata and requires new approval. */
DollyUnformatFfsResult dolly_unformat_ofs_local_review_restart(DollyBlockSource *,
    const unsigned char[32],unsigned,const DollyVetLayout *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,const DollyVetHooks *,
    void **,size_t *);
DollyVetSectorResult dolly_unformat_ofs_local_restart_native(const DollyVetSectorIO *,
    uint64_t,const unsigned char[32],const void *,size_t,
    DollyUnformatSelectiveDurable,void *,const DollyVetHooks *,int *);
/* Read-only plan and exact raw-state proof for Start over without an IFF. */
DollyUnformatFfsResult dolly_unformat_selective_review_restart(DollyBlockSource *,
    const unsigned char[32],unsigned,const DollyVetLayout *,DollyBlockSource *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,
    const DollyVetHooks *,void **,size_t *,int final_only);
/* Read-only Start over proof on an exclusive staged DOS/4 or DOS/5 copy.
 * Derives a new, unapproved receipt, only while the original cache sectors
 * can be verified without substitution. Does not enable native writes. */
DollyUnformatFfsResult dolly_unformat_selective_review_cached_stage_restart(DollyBlockSource *,
    const unsigned char[32],unsigned,const DollyVetLayout *,DollyBlockSource *,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,
    const DollyVetHooks *,void **,size_t *);
/* Apply only to an unmounted, exclusively owned staged image. Require an
 * operator-approved exact receipt durably persisted/re-read by the caller
 * before writing ABRT. Preserve a stopped stage only if offer is true and
 * the caller independently verifies the retained stage after reopening. */
DollyVetSectorResult dolly_unformat_selective_apply_staged_image(const DollyVetSectorIO *,
    uint64_t,const unsigned char id[32],DollyBlockSource *,const DollyVetLayout *,
    const void *,size_t,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *,int *);
#endif
