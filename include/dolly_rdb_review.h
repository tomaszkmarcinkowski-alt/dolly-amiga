#ifndef DOLLY_RDB_REVIEW_H
#define DOLLY_RDB_REVIEW_H
#include "dolly_rdb_survey.h"

typedef enum DollyRdbReviewResult {
    DOLLY_RDB_REVIEW_BLOCKED, DOLLY_RDB_REVIEW_DECLINED, DOLLY_RDB_REVIEW_APPROVED
} DollyRdbReviewResult;

/* Validate all rows before presenting any approval controls. */
int dolly_rdb_review_eligible(const DollyRdbSurveyReport *,const DollyRdbCandidate *,unsigned);

/* A review is per scan, not persistent, and never authorizes disk writes.
 * Only an unambiguous exact plan and a positive decision on every row may
 * produce the draft. The callback returns 1 for explicit approval. */
typedef int (*DollyRdbAskUse)(void *,const DollyRdbCandidate *);
DollyRdbReviewResult dolly_rdb_review_parts(const DollyRdbSurveyReport *,
                                          const DollyRdbCandidate *,unsigned,
                                          DollyRdbAskUse,void *);
#endif
