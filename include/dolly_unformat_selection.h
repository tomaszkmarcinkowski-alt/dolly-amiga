#ifndef DOLLY_UNFORMAT_SELECTION_H
#define DOLLY_UNFORMAT_SELECTION_H
#include <stddef.h>
#include <stdint.h>

typedef enum DollyUnformatEligibility {
    DOLLY_UNFORMAT_REBUILD_ELIGIBLE,
    DOLLY_UNFORMAT_EXPORT_ONLY,
    DOLLY_UNFORMAT_OVERWRITTEN,
    DOLLY_UNFORMAT_UNVERIFIED
} DollyUnformatEligibility;

typedef struct DollyUnformatDate {
    int32_t days; /* Amiga DateStamp. Negative denotes unavailable. */
    uint16_t minutes,ticks;
} DollyUnformatDate;
typedef struct DollyUnformatFile {
    const char *path; /* Exact relative path. Borrowed for the review lifetime. */
    uint32_t source_block;
    uint64_t bytes;
    DollyUnformatDate modified;
    DollyUnformatEligibility eligibility;
} DollyUnformatFile;
typedef struct DollyUnformatRow {
    const DollyUnformatFile *file;
    size_t input_index;
    unsigned version,versions; /* Only groups with versions>1 display the number. */
    int selected,international;
} DollyUnformatRow;

typedef enum DollyUnformatSelectResult {
    DOLLY_UNFORMAT_SELECT_OK,
    DOLLY_UNFORMAT_SELECT_REFUSED,
    DOLLY_UNFORMAT_SELECT_COLLISION
} DollyUnformatSelectResult;

/* Read-only review model. Rows are sorted by destination path, then newest
 * valid DateStamp, then original block and input order. Dates rank entries,
 * never certify them. No allocation, no writes, and no default selection. */
int dolly_unformat_review(const DollyUnformatFile *,size_t count,int international,DollyUnformatRow *);
DollyUnformatSelectResult dolly_unformat_choose(DollyUnformatRow *,size_t count,
                                                size_t row,int selected);
/* Preview selection never grants a right to write. An export-only row
 * may be included in the draft; the actual rebuild gate still rejects it. */
DollyUnformatSelectResult dolly_unformat_preview_choose(DollyUnformatRow *,size_t count,size_t row,int selected);

/* Walks the proposed tree without disk I/O. Parent directories precede
 * files, and case-equivalent parent paths are emitted once. A directory
 * path is the first len bytes of path; file is NULL for directories.
 * A file node carries the exact selected header key and evidence. */
typedef int (*DollyUnformatDraftNode)(void *ctx,const char *path,size_t len,
                                       const DollyUnformatFile *file);
int dolly_unformat_draft(const DollyUnformatRow *,size_t count,
                          DollyUnformatDraftNode emit,void *ctx);

/* Read-only draft names. Siblings are identified by their actual parent.
 * Files' numbers are display-only; directories' numbers become draft names. */
typedef enum DollyUnformatNameKind {
    DOLLY_UNFORMAT_NAME_RESERVED, DOLLY_UNFORMAT_NAME_DIRECTORY, DOLLY_UNFORMAT_NAME_FILE
} DollyUnformatNameKind;
typedef struct DollyUnformatName {
    const char *name;
    size_t parent; /* index in this array or SIZE_MAX for volume root */
    uint32_t source_block;
    DollyUnformatDate modified;
    DollyUnformatNameKind kind;
    unsigned number; /* output: zero for unique names */
} DollyUnformatName;
enum { DOLLY_UNFORMAT_NAME_MAX=107 };
unsigned dolly_unformat_ffs_name_limit(uint32_t dos_type);
int dolly_unformat_version_name(char *out,size_t cap,const char *name,
                               unsigned number,unsigned limit);
int dolly_unformat_number_names(DollyUnformatName *,size_t count,int international,unsigned limit);

DollyUnformatDate dolly_unformat_ffs_directory_date(const unsigned char [512],
                                                     uint32_t dos_type,uint32_t block);
/* Reads a checksum-verified DOS/0..7 file header's modification date. */
DollyUnformatDate dolly_unformat_ffs_display_date(const unsigned char [512],uint32_t dos_type,uint32_t block);

#endif
