#ifndef DOLLY_RDB_HISTORY_H
#define DOLLY_RDB_HISTORY_H
#include "dolly_rdb.h"
#include "dolly_rdb_survey.h"

typedef enum DollyRdbBaselineStatus {
    DOLLY_RDB_BASELINE_ABSENT, DOLLY_RDB_BASELINE_CONSISTENT,
    DOLLY_RDB_BASELINE_DAMAGED, DOLLY_RDB_BASELINE_AMBIGUOUS,
    DOLLY_RDB_BASELINE_UNVERIFIED
} DollyRdbBaselineStatus;

typedef struct DollyRdbBaseline {
    DollyRdbBaselineStatus status;
    DollyRdbStatus parser_status;
    uint32_t collision_flags, capacity_flags;
    unsigned valid_headers, bad_headers, unsupported_headers;
    int ancillary_unverified;
} DollyRdbBaseline;

/* A consistent result covers RDSK, the active PART chain and extents
 * on a plain 512-byte image. It is not a filesystem or historical audit. */
DollyRdbBaseline dolly_rdb_baseline(DollyBlockSource *,DollyRdb *);

typedef enum DollyRdbHistoryClass {
    DOLLY_HISTORY_UNCLASSIFIED, DOLLY_HISTORY_CURRENT_START, DOLLY_HISTORY_SHARED_START,
    DOLLY_HISTORY_UNLISTED, DOLLY_HISTORY_UNLISTED_OVERLAP
} DollyRdbHistoryClass;

typedef struct DollyRdbHistoryMatch {
    DollyRdbHistoryClass kind;
    unsigned current_index; /* one-based for matching or unresolved shared start */
    int certain_overlap; /* at least part of the minimum candidate extent */
} DollyRdbHistoryMatch;

/* Only compare against a structurally consistent map and a complete
 * survey. Overlap describes addresses, never confirms overwritten data. */
DollyRdbHistoryMatch dolly_rdb_history_match(const DollyRdbBaseline *,const DollyRdb *,
                                            const DollyRdbCandidate *);
#endif
