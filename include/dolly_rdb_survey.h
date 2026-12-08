#ifndef DOLLY_RDB_SURVEY_H
#define DOLLY_RDB_SURVEY_H

#include "dolly_block_source.h"

#define DOLLY_RDB_SURVEY_MAX_CANDIDATES 1024u
#define DOLLY_RDB_PLACEMENT_MAX_SECTORS 256u

typedef enum DollyRdbSurveyStatus {
    DOLLY_SURVEY_COMPLETE, DOLLY_SURVEY_STOPPED, DOLLY_SURVEY_READ_FAILED,
    DOLLY_SURVEY_NO_MEMORY, DOLLY_SURVEY_INVALID_RANGE, DOLLY_SURVEY_CANDIDATE_LIMIT
} DollyRdbSurveyStatus;

typedef enum DollyRdbCandidateRelation {
    DOLLY_CANDIDATE_UNASSESSED, DOLLY_CANDIDATE_NO_EARLIER_OVERLAP,
    DOLLY_CANDIDATE_POSSIBLE_OVERLAP, DOLLY_CANDIDATE_START_INSIDE,
    DOLLY_CANDIDATE_CONTAINED
} DollyRdbCandidateRelation;

typedef enum DollyRdbPartStatus {
    DOLLY_PART_NO_EVIDENCE, DOLLY_PART_CORROBORATES, DOLLY_PART_CONFLICT
} DollyRdbPartStatus;

typedef struct DollyRdbPartSettings {
    uint32_t host_id, part_flags, device_flags, env_last;
    uint32_t buffers, buffer_memory, interleave, max_transfer, mask;
    int32_t boot_priority;
    /* Optional on disk. Check env_last before using these values. */
    uint32_t baud, control, boot_blocks;
} DollyRdbPartSettings;

typedef struct DollyRdbPartEvidence {
    DollyRdbPartStatus status;
    uint32_t descriptor_lba, blocks, heads, blocks_per_track;
    uint32_t low_cylinder, high_cylinder;
    char device[32];
    DollyRdbPartSettings settings;
    int settings_conflict;
    uint32_t conflicting_settings_lba;
} DollyRdbPartEvidence;

typedef struct DollyRdbCandidate {
    uint64_t start_lba;          /* sectors of 512 bytes, absolute */
    uint32_t dos_type, root_block, bitmap_pages;
    /* Structural bounds under a reserved=2, 512-byte block model.
     * Midpoint alternatives are hints only (both zero if incompatible). */
    uint32_t min_blocks, max_blocks, midpoint_min, midpoint_max;
    DollyRdbCandidateRelation relation;
    uint64_t enclosing_lba; /* One earlier candidate supporting relation. */
    int later_conflict;     /* An unresolved collision with a later start. */
    DollyRdbPartEvidence part;
    char volume[31];             /* Display-safe volume label, not a PART name */
} DollyRdbCandidate;

typedef enum DollyRdbPlanFlag {
    DOLLY_RDB_PLAN_INCOMPLETE=1u<<0,
    DOLLY_RDB_PLAN_NO_PARTITIONS=1u<<1,
    DOLLY_RDB_PLAN_UNSUPPORTED_EXTENT=1u<<2,
    DOLLY_RDB_PLAN_GEOMETRY_CONFLICT=1u<<3,
    DOLLY_RDB_PLAN_EXTENT_OVERLAP=1u<<4,
    DOLLY_RDB_PLAN_UNMATCHED_PART=1u<<5,
    DOLLY_RDB_PLAN_UNUSABLE_PART=1u<<6,
    DOLLY_RDB_PLAN_SETTINGS_CONFLICT=1u<<7
} DollyRdbPlanFlag;

typedef enum DollyRdbPlacementFlag {
    DOLLY_RDB_PLACE_NOT_CHECKED=1u<<0,
    DOLLY_RDB_PLACE_EXISTING_RDSK=1u<<1,
    DOLLY_RDB_PLACE_FOREIGN_MAP=1u<<2,
    DOLLY_RDB_PLACE_AUXILIARY=1u<<3,
    DOLLY_RDB_PLACE_NO_HEADER=1u<<4,
    DOLLY_RDB_PLACE_NO_ROOM=1u<<5
} DollyRdbPlacementFlag;

/* Only populated for a completely validated read-only placement plan.
 * The header is sector[0]; following entries are new PART locations
 * in the same order as the candidate plan rows. */
typedef struct DollyRdbPlacement {
    unsigned flags, prefix_sectors, blank_sectors, required, count;
    unsigned sector[DOLLY_RDB_PLACEMENT_MAX_SECTORS];
} DollyRdbPlacement;

/* A flag-free layout is ready for human review, never for direct writes. */
typedef struct DollyRdbSurveyPlan {
    unsigned flags, exact_entries, undecided, unmatched_parts, unusable_parts;
    unsigned settings_conflicts;
    uint32_t heads, blocks_per_track, image_cylinders;
    DollyRdbPlacement placement;
} DollyRdbSurveyPlan;

typedef struct DollyRdbSurveyReport {
    uint64_t sectors_scanned, signature_hits, candidates, zero_root_pointers;
    uint64_t failed_lba;
    DollyBlockStatus source_status;
    DollyRdbSurveyStatus status;
    unsigned part_matches, part_conflicts;
    int relationships_checked;
    unsigned contained, starts_inside, possible_overlap, shortlist;
    DollyRdbSurveyPlan plan;
} DollyRdbSurveyReport;

typedef struct DollyRdbSurveyHooks {
    void *context;
    int (*poll)(void *, uint64_t sectors_scanned);
    /* Delivered after scanning, in LBA order. No overlap claims are
     * made for a partial, failed or cancelled survey. Copy if retained. */
    void (*candidate)(void *, const DollyRdbCandidate *);
} DollyRdbSurveyHooks;

/* May enter a review shortlist, not a reconstruction writer. */
static inline int dolly_rdb_candidate_shortlisted(const DollyRdbCandidate *c) {
    return c && c->relation==DOLLY_CANDIDATE_NO_EARLIER_OVERLAP &&
           !c->later_conflict && c->part.status!=DOLLY_PART_CONFLICT && !c->part.settings_conflict;
}
/* Use exact-evidence rows only when the complete report has zero plan flags. */
static inline int dolly_rdb_candidate_plan_member(const DollyRdbCandidate *c) {
    return c && c->relation!=DOLLY_CANDIDATE_UNASSESSED &&
           c->relation!=DOLLY_CANDIDATE_CONTAINED && c->part.status==DOLLY_PART_CORROBORATES;
}

/* Probe each boot-sector start in the specified range; follow metadata within
 * the image, including beyond the search range. Never opens a write handle. */
DollyRdbSurveyReport dolly_rdb_survey(DollyBlockSource *, uint64_t first_lba,
                                     uint64_t sector_count, const DollyRdbSurveyHooks *);

/* Observer sees each main scan batch, once and in image order. */
DollyRdbSurveyReport dolly_rdb_survey_observed(DollyBlockSource *,uint64_t,uint64_t,
    const DollyRdbSurveyHooks *,void (*)(void *,const void *,size_t));

#endif
