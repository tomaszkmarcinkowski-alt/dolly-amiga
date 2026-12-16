#ifndef DOLLY_HFS_THREAD_JOURNAL_H
#define DOLLY_HFS_THREAD_JOURNAL_H

#include "dolly_hfs_audit.h"

enum { DOLLY_HFS_THREAD_JOURNAL_BYTES=2180, DOLLY_HFS_THREAD_SECTOR_BYTES=512 };
typedef struct DollyHfsThreadJournal {
    uint64_t bytes;
    uint32_t kind, header_sector, leaf_sector;
    unsigned char volume_hash[32];
    unsigned char before[2][DOLLY_HFS_THREAD_SECTOR_BYTES];
    unsigned char after[2][DOLLY_HFS_THREAD_SECTOR_BYTES];
} DollyHfsThreadJournal;

/* Strict, canonical FORM HFTX v1, big-endian. Codec integrity is not
 * authorization to write: admit rederives the exact HFS repair. */
int dolly_hfs_thread_journal_encode(const DollyHfsThreadJournal *,void *,size_t);
int dolly_hfs_thread_journal_decode(const void *,size_t,DollyHfsThreadJournal *);
const char *dolly_hfs_thread_journal_prepare(DollyBlockSource *,DollyHfsThreadJournal *);
const char *dolly_hfs_thread_journal_admit(DollyBlockSource *,const DollyHfsThreadJournal *,
                                          unsigned *applied_mask);

typedef struct DollyHfsThreadIo {
    void *context;
    int (*lease_alive)(void *);
    /* Read EXACTLY this many bytes from the durably published external
     * journal. The adapter must reject a short or overlong file. */
    int (*load_durable)(void *,void *,size_t);
    /* Write one whole sector to the same bound volume and flush it.
     * The adapter must reject a short write or failed flush. */
    int (*write_sync)(void *,uint64_t,const void *);
} DollyHfsThreadIo;

typedef enum DollyHfsThreadReplay {
    DOLLY_HFS_THREAD_DONE=0,
    DOLLY_HFS_THREAD_REFUSED,
    DOLLY_HFS_THREAD_INTERRUPTED,
    DOLLY_HFS_THREAD_UNVERIFIED
} DollyHfsThreadReplay;

/* This module never acquires an exclusive handle or publishes an IFF.
 * The caller holds one exclusive lease and has already durably published
 * the precise approved journal on independent storage. Reopen and compare
 * it before writing. On any uncertain result preserve it, never roll back
 * automatically. Undo restores the leaf/header preimages, not a healthy FS. */
DollyHfsThreadReplay dolly_hfs_thread_journal_replay(DollyBlockSource *,
    const DollyHfsThreadJournal *reviewed,const DollyHfsThreadIo *,int undo,const char **why);

#endif
