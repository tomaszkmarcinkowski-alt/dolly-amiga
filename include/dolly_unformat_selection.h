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

/* Reads a verified classic DOS/0..5 header's modification date.
 * DOS/6 and DOS/7 are unavailable until their distinct layout is verified. */
DollyUnformatDate dolly_unformat_ffs_display_date(const unsigned char [512],uint32_t dos_type,uint32_t block);

#endif
