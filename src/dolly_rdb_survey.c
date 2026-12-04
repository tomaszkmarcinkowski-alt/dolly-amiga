#include "dolly_rdb_survey.h"
#include <stdlib.h>

enum {
    SECTOR=512, WORDS=128, RESERVED=2, COVERAGE=127*32, BATCH=32, ROOT_PAGES=25,
    MAX_BLOCKS=8388608, MAX_PAGES=(MAX_BLOCKS-RESERVED+COVERAGE-1)/COVERAGE,
    MAX_METADATA=MAX_PAGES+1+(MAX_PAGES-ROOT_PAGES+126)/127
};

typedef struct Survey {
    DollyBlockSource *source;
    const DollyRdbSurveyHooks *hooks;
    DollyRdbSurveyReport report;
    DollyRdbCandidate *candidates;
    unsigned candidate_count, candidate_capacity;
    unsigned char batch[BATCH*SECTOR], block[SECTOR];
    uint32_t pages[MAX_PAGES], metadata[MAX_METADATA];
    unsigned page_count, metadata_count;
} Survey;

static uint32_t word(const unsigned char *p,unsigned i) {
    p+=4u*i;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static int checksum(const unsigned char *p) {
    uint32_t sum=0;
    for(unsigned i=0;i<WORDS;++i)sum+=word(p,i);
    return sum==0;
}

static int keep_going(Survey *s) {
    if(s->hooks && s->hooks->poll &&
       !s->hooks->poll(s->hooks->context,s->report.sectors_scanned)) {
        s->report.status=DOLLY_SURVEY_STOPPED;
        return 0;
    }
    return 1;
}

static int read_sectors(Survey *s,uint64_t lba,void *dst,unsigned count) {
    if(!keep_going(s))return 0;
    const size_t bytes=(size_t)count*SECTOR;
    const DollyBlockReadResult r=dolly_block_read(s->source,lba*SECTOR,dst,bytes);
    if(r.status==DOLLY_BLOCK_OK && r.bytes_read==bytes)return 1;
    s->report.status=DOLLY_SURVEY_READ_FAILED;
    s->report.source_status=r.status;
    s->report.failed_lba=lba+r.bytes_read/SECTOR;
    return 0;
}

static int mark(Survey *s,uint32_t block,uint32_t max) {
    if(block<RESERVED || block>=max || s->metadata_count>=MAX_METADATA)return 0;
    for(unsigned i=0;i<s->metadata_count;++i)
        if(s->metadata[i]==block)return 0;
    s->metadata[s->metadata_count++]=block;
    return 1;
}

static int add_page(Survey *s,uint32_t block,uint32_t max,int *gap) {
    if(!block){*gap=1;return 1;}
    if(*gap || s->page_count>=MAX_PAGES || !mark(s,block,max))return 0;
    s->pages[s->page_count++]=block;
    return 1;
}

static int compare_block(const void *p,const void *q) {
    const uint32_t a=*(const uint32_t *)p,b=*(const uint32_t *)q;
    return a<b?-1:a>b?1:0;
}

static int verify_candidate(Survey *s,DollyRdbCandidate *c,uint32_t max) {
    unsigned char *b=s->block;
    int gap=0;
    s->page_count=0;s->metadata_count=0;
    if(!mark(s,c->root_block,max) ||
       !read_sectors(s,c->start_lba+c->root_block,b,1))return 0;
    if(word(b,0)!=2u || word(b,1)!=0 || word(b,3)!=72u ||
       word(b,78)!=UINT32_MAX || word(b,127)!=1u || !checksum(b))return 0;
    unsigned name_len=b[432];
    if(!name_len || name_len>=sizeof(c->volume))return 0;
    for(unsigned i=0;i<name_len;++i) {
        const unsigned char ch=b[433u+i];
        c->volume[i]=(ch<32u || (ch>=127u && ch<160u))?'?':(char)ch;
    }
    for(unsigned i=0;i<ROOT_PAGES;++i)
        if(!add_page(s,word(b,79u+i),max,&gap))return 0;
    uint32_t ext=word(b,104);
    while(ext) {
        if(gap || !mark(s,ext,max) || !read_sectors(s,c->start_lba+ext,b,1))return 0;
        const unsigned first=s->page_count;
        for(unsigned i=0;i<WORDS-1u;++i)
            if(!add_page(s,word(b,i),max,&gap))return 0;
        if(first==s->page_count)return 0;
        ext=word(b,127);
    }
    if(!s->page_count)return 0;

    /* Page count bounds volume length, but spare bits do not prove an
     * exact end: a zero means allocated OR outside the volume. */
    c->bitmap_pages=s->page_count;
    c->min_blocks=RESERVED+(s->page_count-1u)*COVERAGE+1u;
    c->max_blocks=RESERVED+s->page_count*COVERAGE;
    if(c->max_blocks>max)c->max_blocks=max;
    qsort(s->metadata,s->metadata_count,sizeof(s->metadata[0]),compare_block);
    const uint32_t last=s->metadata[s->metadata_count-1u];
    if(c->min_blocks<=last)c->min_blocks=last+1u;
    if(c->min_blocks>c->max_blocks)return 0;

    unsigned i=0;
    for(unsigned page=0;page<s->page_count;++page) {
        if(!read_sectors(s,c->start_lba+s->pages[page],b,1) || !checksum(b))return 0;
        const uint32_t start=RESERVED+page*COVERAGE;
        while(i<s->metadata_count && s->metadata[i]<start+COVERAGE) {
            const uint32_t bit=s->metadata[i++]-start;
            if(word(b,1u+bit/32u)&(UINT32_C(1)<<(bit%32u)))return 0;
        }
    }

    /* Conventional root floor((blocks + RESERVED - 1) / 2) gives
     * two possible lengths. A misplaced/noncentral root is not rejected. */
    uint32_t lo=2u*c->root_block-(RESERVED-1u),hi=lo+1u;
    if(lo<c->min_blocks)lo=c->min_blocks;
    if(hi>c->max_blocks)hi=c->max_blocks;
    if(lo<=hi){c->midpoint_min=lo;c->midpoint_max=hi;}
    return 1;
}

static void remember_candidate(Survey *s,const DollyRdbCandidate *c) {
    if(s->candidate_count==s->candidate_capacity) {
        if(s->candidate_capacity==DOLLY_RDB_SURVEY_MAX_CANDIDATES) {
            s->report.status=DOLLY_SURVEY_CANDIDATE_LIMIT;
            return;
        }
        const unsigned cap=s->candidate_capacity?2u*s->candidate_capacity:16u;
        DollyRdbCandidate *p=realloc(s->candidates,cap*sizeof(*p));
        if(!p){s->report.status=DOLLY_SURVEY_NO_MEMORY;return;}
        s->candidates=p;s->candidate_capacity=cap;
    }
    s->candidates[s->candidate_count++]=*c;
}

/* Midpoint estimates are not proven extents. Use only the broader
 * metadata bounds, in half-open sector intervals. For two starts A < B,
 * B must be within A even at their extreme lengths before we say so. */
int dolly_rdb_candidate_shortlisted(const DollyRdbCandidate *c) {
    return c && c->relation==DOLLY_CANDIDATE_NO_EARLIER_OVERLAP && !c->later_conflict;
}

static void check_relationships(Survey *s) {
    unsigned contained=0,starts_inside=0,possible=0,shortlist=0;
    for(unsigned i=0;i<s->candidate_count;++i) {
        if(!keep_going(s))return;
        DollyRdbCandidate *c=&s->candidates[i];
        c->relation=DOLLY_CANDIDATE_NO_EARLIER_OVERLAP;
        for(unsigned j=0;j<i;++j) {
            const DollyRdbCandidate *earlier=&s->candidates[j];
            const uint64_t delta=c->start_lba-earlier->start_lba;
            if(delta>=earlier->max_blocks)continue;
            DollyRdbCandidateRelation relation=DOLLY_CANDIDATE_POSSIBLE_OVERLAP;
            if(delta<earlier->min_blocks) {
                relation=DOLLY_CANDIDATE_START_INSIDE;
                if(c->max_blocks<=earlier->min_blocks-delta)
                    relation=DOLLY_CANDIDATE_CONTAINED;
            }
            if(relation>c->relation){c->relation=relation;c->enclosing_lba=earlier->start_lba;}
            if(relation==DOLLY_CANDIDATE_CONTAINED)break;
        }
        if(c->relation==DOLLY_CANDIDATE_CONTAINED)++contained;
        else if(c->relation==DOLLY_CANDIDATE_START_INSIDE)++starts_inside;
        else if(c->relation==DOLLY_CANDIDATE_POSSIBLE_OVERLAP)++possible;
        if(c->relation==DOLLY_CANDIDATE_POSSIBLE_OVERLAP ||
           c->relation==DOLLY_CANDIDATE_START_INSIDE) {
            /* Neither side of an unresolved conflict can advance by
             * default. A definitely embedded image does not penalize
             * its enclosing candidate. */
            for(unsigned j=0;j<i;++j) {
                DollyRdbCandidate *earlier=&s->candidates[j];
                if(c->start_lba-earlier->start_lba<earlier->max_blocks)
                    earlier->later_conflict=1;
            }
        }
    }
    for(unsigned i=0;i<s->candidate_count;++i)
        if(dolly_rdb_candidate_shortlisted(&s->candidates[i]))++shortlist;
    s->report.shortlist=shortlist;
    s->report.relationships_checked=1;
    s->report.contained=contained;s->report.starts_inside=starts_inside;
    s->report.possible_overlap=possible;
}

DollyRdbSurveyReport dolly_rdb_survey(DollyBlockSource *source,uint64_t first,
                                     uint64_t count,const DollyRdbSurveyHooks *hooks) {
    const uint64_t total=dolly_block_size(source)/SECTOR;
    DollyRdbSurveyReport r={0};
    if(!source || first>total || !count || count>total-first) {
        r.status=DOLLY_SURVEY_INVALID_RANGE;return r;
    }
    Survey *s=calloc(1,sizeof(*s));
    if(!s){r.status=DOLLY_SURVEY_NO_MEMORY;return r;}
    s->source=source;s->hooks=hooks;
    for(uint64_t pos=0;pos<count;) {
        const unsigned len=count-pos>BATCH?BATCH:(unsigned)(count-pos);
        if(!read_sectors(s,first+pos,s->batch,len))break;
        for(unsigned i=0;i<len;++i) {
            const unsigned char *p=s->batch+i*SECTOR;
            const uint32_t dos=word(p,0);
            ++s->report.sectors_scanned;
            if(dos<UINT32_C(0x444f5300) || dos>UINT32_C(0x444f5307))continue;
            ++s->report.signature_hits;
            DollyRdbCandidate c={0};
            c.start_lba=first+pos+i;c.dos_type=dos;c.root_block=word(p,2);
            if(!c.root_block){++s->report.zero_root_pointers;continue;}
            const uint64_t remaining=total-c.start_lba;
            const uint32_t max=remaining>MAX_BLOCKS?MAX_BLOCKS:(uint32_t)remaining;
            if(verify_candidate(s,&c,max))remember_candidate(s,&c);
            if(s->report.status!=DOLLY_SURVEY_COMPLETE)break;
        }
        if(s->report.status!=DOLLY_SURVEY_COMPLETE)break;
        pos+=len;
    }
    s->report.candidates=s->candidate_count;
    if(s->report.status==DOLLY_SURVEY_COMPLETE && first==0 && count==total &&
       dolly_block_size(source)%SECTOR==0)check_relationships(s);
    if(hooks && hooks->candidate)for(unsigned i=0;i<s->candidate_count;++i) {
        DollyRdbCandidate *c=&s->candidates[i];
        if(!s->report.relationships_checked){c->relation=DOLLY_CANDIDATE_UNASSESSED;c->enclosing_lba=0;c->later_conflict=0;}
        hooks->candidate(hooks->context,c);
    }
    r=s->report;free(s->candidates);free(s);return r;
}
