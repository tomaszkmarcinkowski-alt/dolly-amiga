#ifndef DOLLY_RDB_SURVEY_H
#define DOLLY_RDB_SURVEY_H

#include "dolly_block_source.h"

typedef enum DollyRdbSurveyStatus {
    DOLLY_SURVEY_COMPLETE, DOLLY_SURVEY_STOPPED, DOLLY_SURVEY_READ_FAILED,
    DOLLY_SURVEY_NO_MEMORY, DOLLY_SURVEY_INVALID_RANGE
} DollyRdbSurveyStatus;

typedef struct DollyRdbCandidate {
    uint64_t start_lba;          /* sectors of 512 bytes, absolute */
    uint32_t dos_type, root_block, bitmap_pages;
    /* Structural bounds under a reserved=2, 512-byte block model.
     * Midpoint alternatives are hints only (both zero if incompatible). */
    uint32_t min_blocks, max_blocks, midpoint_min, midpoint_max;
    char volume[31];             /* Display-safe volume label, not a PART name */
} DollyRdbCandidate;

typedef struct DollyRdbSurveyReport {
    uint64_t sectors_scanned, signature_hits, candidates, zero_root_pointers;
    uint64_t failed_lba;
    DollyBlockStatus source_status;
    DollyRdbSurveyStatus status;
} DollyRdbSurveyReport;

typedef struct DollyRdbSurveyHooks {
    void *context;
    int (*poll)(void *, uint64_t sectors_scanned);
    void (*candidate)(void *, const DollyRdbCandidate *);
} DollyRdbSurveyHooks;

/* Probe each boot-sector start in the specified range; follow metadata within
 * the image, including beyond the search range. Never opens a write handle. */
DollyRdbSurveyReport dolly_rdb_survey(DollyBlockSource *, uint64_t first_lba,
                                     uint64_t sector_count, const DollyRdbSurveyHooks *);

#endif
