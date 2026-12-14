#include "dolly_rdb_review.h"
#include <assert.h>

typedef struct Decisions {
    const DollyRdbCandidate *rows;
    unsigned count, reject_at;
    int rejection;
} Decisions;

static int ask(void *context,const DollyRdbCandidate *c) {
    Decisions *d=context;
    assert(c==&d->rows[d->count]);
    return ++d->count==d->reject_at?d->rejection:1;
}

static DollyRdbCandidate row(uint64_t start,unsigned lba) {
    DollyRdbCandidate c={0};
    c.start_lba=start;
    c.relation=DOLLY_CANDIDATE_NO_EARLIER_OVERLAP;
    c.part.status=DOLLY_PART_CORROBORATES;
    c.part.descriptor_lba=lba;
    c.part.blocks=128;
    return c;
}

int main(void) {
    DollyRdbCandidate rows[]={row(32,1),row(160,2)};
    DollyRdbSurveyReport r={.relationships_checked=1,.plan={.exact_entries=2}};
    Decisions d={.rows=rows};
    assert(dolly_rdb_review_eligible(&r,rows,2));
    assert(!dolly_rdb_review_eligible(&r,rows,1));
    assert(!dolly_rdb_review_eligible(NULL,rows,2));
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_APPROVED && d.count==2);

    /* A refusal or modal dismissal clears the entire per-scan draft. */
    d=(Decisions){.rows=rows,.reject_at=1,.rejection=0};
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_DECLINED && d.count==1);
    d=(Decisions){.rows=rows,.reject_at=2,.rejection=0};
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_DECLINED && d.count==2);
    d=(Decisions){.rows=rows,.reject_at=2,.rejection=-1};
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_DECLINED && d.count==2);

    d=(Decisions){.rows=rows};
    assert(dolly_rdb_review_parts(&r,rows,1,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    assert(dolly_rdb_review_parts(&r,rows,2,NULL,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    r.status=DOLLY_SURVEY_STOPPED;
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    r.status=DOLLY_SURVEY_COMPLETE;r.relationships_checked=0;
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    r.relationships_checked=1;r.plan.flags=DOLLY_RDB_PLAN_SETTINGS_CONFLICT;
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    r.plan.flags=0;rows[1].part.settings_conflict=1;
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    rows[1].part.settings_conflict=0;rows[1].relation=DOLLY_CANDIDATE_CONTAINED;
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    rows[1]=row(159,2);
    assert(!dolly_rdb_review_eligible(&r,rows,2));
    assert(dolly_rdb_review_parts(&r,rows,2,ask,&d)==DOLLY_RDB_REVIEW_BLOCKED);
    assert(d.count==0);
    return 0;
}
