#include "dolly_rdb_review.h"

int dolly_rdb_review_eligible(const DollyRdbSurveyReport *report,
                             const DollyRdbCandidate *rows,unsigned n) {
    if(!report || !rows || !n || report->status!=DOLLY_SURVEY_COMPLETE ||
       !report->relationships_checked || report->plan.flags || n!=report->plan.exact_entries)
        return 0;
    /* Check every row before even the first request. Never ask to accept
     * known-conflicting, nested, incomplete or duplicated evidence. */
    for(unsigned i=0;i<n;++i) {
        const DollyRdbCandidate *c=&rows[i];
        if(!dolly_rdb_candidate_plan_member(c) || c->part.settings_conflict ||
           !c->part.blocks || c->part.descriptor_lba>=c->start_lba ||
           (i && (c->start_lba<=rows[i-1u].start_lba ||
                  c->start_lba-rows[i-1u].start_lba<rows[i-1u].part.blocks)))
            return 0;
    }
    return 1;
}

DollyRdbReviewResult dolly_rdb_review_parts(const DollyRdbSurveyReport *report,
                                          const DollyRdbCandidate *rows,unsigned n,
                                          DollyRdbAskUse ask,void *context) {
    if(!ask || !dolly_rdb_review_eligible(report,rows,n))return DOLLY_RDB_REVIEW_BLOCKED;
    for(unsigned i=0;i<n;++i)
        if(ask(context,&rows[i])!=1)return DOLLY_RDB_REVIEW_DECLINED;
    return DOLLY_RDB_REVIEW_APPROVED;
}
