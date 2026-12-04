#include "dolly_rdb_survey.h"
#include <assert.h>
#include <string.h>

#define START (UINT64_C(1)<<23) /* exactly 4 GiB in 512-byte sectors */
enum { BS=512, NB=128, ROOT=64, MAP=65 };

typedef struct Fixture {
    unsigned reads, candidates, stop_after, fail_on;
    DollyRdbCandidate found;
} Fixture;

static void put(unsigned char *p,unsigned word,uint32_t value) {
    p+=4u*word;
    p[0]=(unsigned char)(value>>24);p[1]=(unsigned char)(value>>16);
    p[2]=(unsigned char)(value>>8);p[3]=(unsigned char)value;
}

static DollyBlockReadResult read_at(void *ctx,uint64_t offset,void *dst,size_t bytes) {
    Fixture *f=ctx;
    assert(offset%BS==0 && bytes && bytes%BS==0);
    const uint64_t lba=offset/BS;
    assert(lba>=START && bytes/BS<=START+NB-lba);
    ++f->reads;
    memset(dst,0,bytes);
    if(f->reads==f->fail_on)return (DollyBlockReadResult){DOLLY_BLOCK_ESHORT,7};
    unsigned char *b=dst;
    for(unsigned i=0;i<bytes/BS;++i,b+=BS) {
        const uint64_t sector=lba+i-START;
        if(!sector){put(b,0,UINT32_C(0x444f5301));put(b,2,ROOT);}
        else if(sector==ROOT){
            put(b,0,2);put(b,3,72);put(b,78,UINT32_MAX);put(b,79,MAP);put(b,127,1);
            b[432]=1;b[433]='A';
            put(b,5,0u-(2u+72u+UINT32_MAX+MAP+1u+UINT32_C(0x01410000)));
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void leave_open(void *ctx){(void)ctx;}
static int poll(void *ctx,uint64_t scanned) {
    const Fixture *f=ctx;
    assert(scanned<=NB);
    return !f->stop_after || f->reads<f->stop_after;
}
static void found(void *ctx,const DollyRdbCandidate *c) {
    Fixture *f=ctx;
    ++f->candidates;f->found=*c;
}
static DollyRdbSurveyReport run(Fixture *f,uint64_t first,uint64_t count) {
    DollyBlockSource *s=NULL;
    const DollyRdbSurveyHooks hooks={f,poll,found};
    assert(dolly_block_open_backend((START+NB)*BS,read_at,leave_open,f,&s)==DOLLY_BLOCK_OK);
    const DollyRdbSurveyReport r=dolly_rdb_survey(s,first,count,&hooks);
    dolly_block_close(s);
    return r;
}

int main(void) {
    Fixture f={0};
    DollyRdbSurveyReport r=run(&f,START,1);
    assert(r.status==DOLLY_SURVEY_COMPLETE && r.sectors_scanned==1 && r.candidates==1);
    assert(f.reads==3 && f.candidates==1 && f.found.start_lba==START);
    assert(!r.relationships_checked && f.found.relation==DOLLY_CANDIDATE_UNASSESSED);
    assert(r.plan.placement.flags==DOLLY_RDB_PLACE_NOT_CHECKED && !r.plan.placement.count);
    assert(f.found.midpoint_min==127 && f.found.midpoint_max==128);
    assert(strcmp(f.found.volume,"A")==0);

    f=(Fixture){.stop_after=1};r=run(&f,START,1);
    assert(r.status==DOLLY_SURVEY_STOPPED && r.sectors_scanned==1 && f.reads==1 && !f.candidates);
    f=(Fixture){.stop_after=3};r=run(&f,START,NB);
    assert(r.status==DOLLY_SURVEY_STOPPED && r.sectors_scanned==32 && f.reads==3 && f.candidates==1);
    assert(!r.relationships_checked && f.found.relation==DOLLY_CANDIDATE_UNASSESSED);
    assert(r.plan.placement.flags==DOLLY_RDB_PLACE_NOT_CHECKED && !r.plan.placement.count);
    f=(Fixture){.fail_on=4};r=run(&f,START,NB);
    assert(r.status==DOLLY_SURVEY_READ_FAILED && f.candidates==1);
    assert(!r.relationships_checked && f.found.relation==DOLLY_CANDIDATE_UNASSESSED);
    assert(r.plan.placement.flags==DOLLY_RDB_PLACE_NOT_CHECKED && !r.plan.placement.count);
    f=(Fixture){.fail_on=3};r=run(&f,START,1);
    assert(r.status==DOLLY_SURVEY_READ_FAILED && r.source_status==DOLLY_BLOCK_ESHORT);
    assert(r.failed_lba==START+MAP && f.reads==3 && !f.candidates);
    f=(Fixture){0};r=run(&f,UINT64_MAX,1);
    assert(r.status==DOLLY_SURVEY_INVALID_RANGE && !f.reads);
    r=run(&f,START,UINT64_MAX);
    assert(r.status==DOLLY_SURVEY_INVALID_RANGE && !f.reads);
    return 0;
}
