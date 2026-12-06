#ifndef DOLLY_DISK_VET_H
#define DOLLY_DISK_VET_H
#include "dolly_block_source.h"

typedef enum DollyVetStage {
    DOLLY_VET_SOURCE, DOLLY_VET_ROOT, DOLLY_VET_BITMAP, DOLLY_VET_ENTRIES,
    DOLLY_VET_HISTORY /* History scans only, after validating the current filesystem. */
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
/* Experimental, read-only scan of a successfully audited current volume.
 * Counts classify old references according to current allocation/ownership;
 * they do not prove historical content or that a quick format happened. */
enum {
    DOLLY_VET_HISTORY_INLINE_MAX=72,
    DOLLY_VET_HISTORY_NAME_MAX=107, /* LNFS name bytes, excluding terminator */
    DOLLY_VET_HISTORY_DEPTH_MAX=16
};
typedef enum DollyVetHistoryRole {
    DOLLY_VET_HISTORY_METADATA, DOLLY_VET_HISTORY_LIVE_DATA,
    DOLLY_VET_HISTORY_ALLOCATED, DOLLY_VET_HISTORY_FREE,
    DOLLY_VET_HISTORY_OFS_MATCH
} DollyVetHistoryRole;
typedef struct DollyVetHistoryReference {
    uint32_t block; /* relative to the selected volume */
    DollyVetHistoryRole role;
} DollyVetHistoryReference;
typedef struct DollyVetHistoryDirectory {
    uint32_t block;
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
} DollyVetHistoryDirectory;
typedef struct DollyVetHistoryPath {
    unsigned depth; /* directory components, starting at the root or unknown ancestor */
    int unresolved;
    uint32_t unknown_block;
    DollyVetHistoryDirectory dir[DOLLY_VET_HISTORY_DEPTH_MAX];
} DollyVetHistoryPath;
typedef struct DollyVetHistoryCandidate {
    uint32_t header,parent,size,data_blocks,stamp;
    uint32_t current_metadata,current_data,allocated_unattributed,free_blocks;
    uint32_t ofs_verified; /* subset of free_blocks; structural agreement only */
    uint32_t ffs_sampled; /* free raw blocks read for a change check, not historical ownership */
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
    const DollyVetHistoryReference *references; /* borrowed for the found callback */
    DollyVetHistoryPath path;
} DollyVetHistoryCandidate;
typedef void (*DollyVetHistoryFound)(void *,const DollyVetHistoryCandidate *);
typedef struct DollyVetHistoryReport {
    DollyVetReport current;
    DollyVetLayout layout; /* selected plain volume or RDB partition */
    uint32_t free_scanned,candidates,omitted;
    int complete,stopped;
} DollyVetHistoryReport;
DollyVetHistoryReport dolly_vet_history_image_pick(DollyBlockSource *,const DollyVetHooks *,
    DollyVetPick,void *pick_context,DollyVetHistoryFound,void *found_context);

/* Compact result tree for the Undelete UI. Add in scan order, then seal
 * once. Directory identity is its sector, not its name. Unknown ancestors
 * are synthetic nodes numbered in order of first appearance. */
typedef struct DollyVetUndeleteTree DollyVetUndeleteTree;
typedef enum DollyVetUndeleteKind {
    DOLLY_VET_UNDELETE_DIRECTORY, DOLLY_VET_UNDELETE_UNKNOWN, DOLLY_VET_UNDELETE_FILE
} DollyVetUndeleteKind;
typedef struct DollyVetUndeleteRow {
    const struct DollyVetUndeleteRow *parent;
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
    uint32_t block,size,stamp;
    int recoverable;
    unsigned depth;
    DollyVetUndeleteKind kind;
} DollyVetUndeleteRow;
DollyVetUndeleteTree *dolly_vet_undelete_tree_open(void);
int dolly_vet_undelete_tree_add(DollyVetUndeleteTree *,const DollyVetHistoryCandidate *);
int dolly_vet_undelete_tree_seal(DollyVetUndeleteTree *);
unsigned dolly_vet_undelete_tree_rows(const DollyVetUndeleteTree *);
const DollyVetUndeleteRow *dolly_vet_undelete_tree_row(const DollyVetUndeleteTree *,unsigned index);
void dolly_vet_undelete_tree_close(DollyVetUndeleteTree *);

typedef struct DollyVetUndeleteRequest { uint32_t header,stamp; } DollyVetUndeleteRequest;
typedef enum DollyVetUndeleteResult {
    DOLLY_VET_UNDELETE_REJECTED, DOLLY_VET_UNDELETE_VERIFIED,
    DOLLY_VET_UNDELETE_TARGET_ERROR, DOLLY_VET_UNDELETE_INTERRUPTED
} DollyVetUndeleteResult;
typedef struct DollyVetUndeleteSink {
    void *context;
    /* Bytes are provisional. Stage them privately, before returning.
     * Returning false suppresses further writes for this file. */
    int (*write)(void *,unsigned request,const unsigned char *,uint32_t size);
    /* Publish only VERIFIED. Discard any staged bytes on all other results,
     * including cancellation or a failed source read. */
    void (*finish)(void *,unsigned request,DollyVetUndeleteResult);
} DollyVetUndeleteSink;
/* Re-audits the selected volume before any callback. Inline OFS files
 * require structural matches; FFS requires a complete bounded chain and
 * free, unchanged data blocks. FFS cannot establish historical contents.
 * The source interface cannot write. */
DollyVetReport dolly_vet_undelete_read(DollyBlockSource *,const DollyVetLayout *,const DollyVetHooks *,
    const DollyVetUndeleteRequest *,unsigned count,const DollyVetUndeleteSink *);

#endif
