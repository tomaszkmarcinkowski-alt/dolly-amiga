#ifndef DOLLY_UNFORMAT_REFERENCE_TXN_H
#define DOLLY_UNFORMAT_REFERENCE_TXN_H
#include "dolly_disk_vet.h"
#include "dolly_allocation_probe.h"
#include "dolly_sha256.h"
#include "dolly_unformat_sfs.h"

enum { DOLLY_UNFORMAT_REFERENCE_MAX_PATCHES=64, DOLLY_UNFORMAT_REFERENCE_ID_BYTES=32 };
typedef struct DollyUnformatReferenceJournal {
    uint64_t disk_bytes,root_end,area_end;
    unsigned partition;
    DollyVetLayout layout;
    unsigned char media_id[DOLLY_UNFORMAT_REFERENCE_ID_BYTES];
    unsigned char original_sha256[DOLLY_SHA256_BYTES],reference_sha256[DOLLY_SHA256_BYTES];
    unsigned count;
    DollyVetRootChecksumPlan patches[DOLLY_UNFORMAT_REFERENCE_MAX_PATCHES];
} DollyUnformatReferenceJournal;

typedef struct DollyUnformatReferenceOffline {
    DollyVetSectorIO sector;
    /* Adapter must retain exclusive access with NO mounted or registered
     * volumes, auto-mount inhibited, and bind the actual medium's stable
     * identity and capacity. The callback rechecks that state; unit/driver
     * strings or idle in the absence of a retained lock are insufficient. */
    int (*exclusive)(void *,const unsigned char media_id[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],
                     uint64_t disk_bytes);
    /* Optional bounded reads of consecutive complete sectors. */
    int (*read_aligned)(void *,uint64_t,void *,size_t);
} DollyUnformatReferenceOffline;

typedef enum DollyUnformatReferenceResult {
    DOLLY_UNFORMAT_REFERENCE_REFUSED=0,
    DOLLY_UNFORMAT_REFERENCE_READY,
    DOLLY_UNFORMAT_REFERENCE_STOPPED
} DollyUnformatReferenceResult;
typedef enum DollyUnformatReferenceMode {
    DOLLY_UNFORMAT_REFERENCE_APPLY,
    DOLLY_UNFORMAT_REFERENCE_RESUME,
    DOLLY_UNFORMAT_REFERENCE_UNDO,
    DOLLY_UNFORMAT_REFERENCE_START_OVER
} DollyUnformatReferenceMode;
typedef enum DollyUnformatReferenceDurability {
    DOLLY_UNFORMAT_REFERENCE_PERSIST_APPROVED,
    DOLLY_UNFORMAT_REFERENCE_AUTHENTICATE_STORED,
    DOLLY_UNFORMAT_REFERENCE_AUTHORIZE_VOLATILE
} DollyUnformatReferenceDurability;
/* PERSIST requires exact approval, exclusive independent durable storage,
 * flush, readback and a retained trusted receipt tied to this packet.
 * AUTHENTICATE verifies that same receipt after cold start.
 * AUTHORIZE_VOLATILE confirms the exact proposal already approved in memory.
 * A checksum or an ordinary file read alone is NOT approval. */
typedef int (*DollyUnformatReferenceDurable)(void *,DollyUnformatReferenceDurability,
                                              const void *,size_t);

/* Prepare reads only; it creates no backup and confers no write authority.
 * The whole-disk reference must be trusted independently beforehand. */
DollyUnformatReferenceResult dolly_unformat_reference_prepare(
    const DollyUnformatReferenceOffline *,uint64_t disk_bytes,
    const unsigned char media_id[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],
    unsigned partition,DollyBlockSource *trusted_reference,const DollyVetHooks *,
    DollyUnformatReferenceJournal *);
/* Read the embedded journal from a structurally valid reference/PFS/SFS
 * DURF envelope. This does not authenticate or authorize it. */
int dolly_unformat_reference_iff_journal(const void *,size_t,DollyUnformatReferenceJournal *);
size_t dolly_unformat_reference_journal_size(const DollyUnformatReferenceJournal *);
int dolly_unformat_reference_journal_encode(const DollyUnformatReferenceJournal *,void *,size_t);
int dolly_unformat_reference_journal_decode(const void *,size_t,DollyUnformatReferenceJournal *);

/* Produce the DURF envelope from a prepared DUR1 proposal. SFS
 * takes both root images from the plan; PFS takes the identical
 * untouched boot sector from the trusted whole-disk reference.
 * Returns a heap buffer owned by the caller; encoding is not approval. */
int dolly_unformat_reference_build_iff(const DollyUnformatReferenceJournal *,
                                      DollyBlockSource *,void **,size_t *);

/* This portable contract has no native adapter. Never mount an interrupted
 * image. A failed operation after any write attempt returns UNCERTAIN.
 * Keep independent reference + approved journal and stay offline until
 * successful full verification or rollback. The reference stays immutable. */
DollyVetSectorResult dolly_unformat_reference_execute(
    const DollyUnformatReferenceOffline *,uint64_t disk_bytes,
    const unsigned char media_id[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],DollyBlockSource *trusted_reference,
    const void *packet,size_t,DollyUnformatReferenceMode,DollyUnformatReferenceDurable,void *,
    const DollyVetHooks *);

/* Portable test adapter; not native write authority. The receipt callback
 * here covers the entire DURF (with DUR1 inside), held immutable by the
 * caller for the entire call. APPLY starts unmarked;
 * RESUME/UNDO require an exact guarded prefix. offer is set only after
 * explicit Stop with the ABRT and prefix still readable under the lock.
 * Expose an IFF export only if the caller can verify durable storage. */
DollyVetSectorResult dolly_unformat_reference_execute_guarded(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],DollyBlockSource *,
    const void *,size_t,DollyUnformatReferenceMode,DollyUnformatReferenceDurable,void *,
    const DollyVetHooks *,int *);

/* Fresh guarded Apply after explicit approval of the immutable DURF.
 * Does not require persisting an IFF to start; the caller can offer it
 * after a verified Stop. Resume still authenticates an independent
 * stored approval. The caller must enforce the same isolation contract. */
DollyVetSectorResult dolly_unformat_reference_apply_volatile(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],DollyBlockSource *,
    const void *,size_t,DollyUnformatReferenceDurable,void *,const DollyVetHooks *,int *);

/* PFS/3 without a pre-format image. Prepare only reads the isolated
 * medium and returns an unapproved local DURF. Apply/Resume/Undo rederive
 * the projected tree from the normalized on-disk preimage every time.
 * An independently approved IFF is required for a cold Resume/Undo. */
DollyUnformatReferenceResult dolly_unformat_pfs_local_prepare(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],unsigned partition,
    const DollyVetHooks *,DollyUnformatReferenceJournal *,void **,size_t *);
DollyUnformatReferenceResult dolly_unformat_pfs_local_prepare_review(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],unsigned partition,
    const DollyVetHooks *,DollyUnformatReferenceJournal *,void **,size_t *,DollyPfsUnformatReview *);
DollyVetSectorResult dolly_unformat_pfs_local_execute(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],const void *,size_t,
    DollyUnformatReferenceMode,DollyUnformatReferenceDurable,void *,const DollyVetHooks *,int *);

/* One verified PFS/3 file omitted from a compact projection. At least
 * one regular file must remain. The recipe is carried by a distinct DURF
 * engine; apply/resume/undo rederive it from the isolated preimage. */
DollyUnformatReferenceResult dolly_unformat_pfs_omit_prepare(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],unsigned partition,
    uint32_t node,const char *reviewed_path,const DollyVetHooks *,
    DollyUnformatReferenceJournal *,void **,size_t *,DollyPfsUnformatReview *);
/* For multiple omissions the caller keeps the selection and its paths
 * immutable through Prepare, separate from the retained review buffer. */
DollyUnformatReferenceResult dolly_unformat_pfs_omit_many_prepare(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],unsigned partition,
    const DollyPfsUnformatOmission *,unsigned,const DollyVetHooks *,
    DollyUnformatReferenceJournal *,void **,size_t *,DollyPfsUnformatReview *);
DollyVetSectorResult dolly_unformat_pfs_omit_execute(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],const void *,size_t,
    DollyUnformatReferenceMode,DollyUnformatReferenceDurable,void *,const DollyVetHooks *,int *);

/* Partial SFS/0 and SFS/2 rebuild. Portable only, deliberately not
 * bound to the native writer; the caller must explicitly approve a
 * partial, normalized reconstruction rather than a full restoration. */
DollyUnformatReferenceResult dolly_unformat_sfs_local_prepare(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],unsigned partition,
    const DollyVetHooks *,DollyUnformatReferenceJournal *,void **,size_t *,DollyUnformatSfsReview *);
DollyVetSectorResult dolly_unformat_sfs_local_execute(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],const void *,size_t,
    DollyUnformatReferenceMode,DollyUnformatReferenceDurable,void *,const DollyVetHooks *,int *);

/* Select a strict subset of the vetted SFS entries. This private
 * transaction contract is not yet a native GUI write route. */
DollyUnformatReferenceResult dolly_unformat_sfs_select_prepare(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],unsigned partition,
    const DollyUnformatSfsSelection *,unsigned,const DollyVetHooks *,
    DollyUnformatReferenceJournal *,void **,size_t *,DollyUnformatSfsReview *);
DollyVetSectorResult dolly_unformat_sfs_select_execute(
    const DollyUnformatReferenceOffline *,uint64_t,
    const unsigned char[DOLLY_UNFORMAT_REFERENCE_ID_BYTES],const void *,size_t,
    DollyUnformatReferenceMode,DollyUnformatReferenceDurable,void *,const DollyVetHooks *,int *);

/* Start over derives a fresh local plan from an ABRT-marked disk.
 * Exactly one review is supplied. Optional selection chooses SFS files
 * to retain or PFS files to omit, never both. START_OVER execution
 * requires new volatile approval and a zero-length written prefix. */
typedef struct DollyUnformatLocalRestartChoice {
    const DollyUnformatSfsSelection *keep;
    const DollyPfsUnformatOmission *omit;
    unsigned count;
} DollyUnformatLocalRestartChoice;
DollyUnformatReferenceResult dolly_unformat_local_restart_prepare(
    const DollyUnformatReferenceOffline *,uint64_t,const unsigned char[32],unsigned,
    const DollyVetHooks *,DollyUnformatReferenceJournal *,void **,size_t *,
    DollyUnformatSfsReview *,DollyPfsUnformatReview *,const DollyUnformatLocalRestartChoice *);

#endif
