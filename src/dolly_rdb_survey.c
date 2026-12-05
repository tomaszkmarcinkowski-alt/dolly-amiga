#include "dolly_rdb_survey.h"
#include <stdlib.h>
#include <string.h>

enum {
    PART_PREFIX=DOLLY_RDB_PLACEMENT_MAX_SECTORS, RDSK_SEARCH=16, SECTOR=512, WORDS=128, RESERVED=2, COVERAGE=127*32, BATCH=32, ROOT_PAGES=25,
    MAX_BLOCKS=8388608, MAX_PAGES=(MAX_BLOCKS-RESERVED+COVERAGE-1)/COVERAGE,
    MAX_METADATA=MAX_PAGES+1+(MAX_PAGES-ROOT_PAGES+126)/127
};

typedef struct PartClue {
    uint64_t start_lba;
    uint32_t dos_type;
    DollyRdbPartEvidence part;
    unsigned char name_bytes[32];
    /* Whole checksummed DosEnvec for byte-exact duplicate comparison,
     * including unknown extensions, not just displayed fields. */
    unsigned char env_bytes[(WORDS-32u)*4u];
} PartClue;

enum { PREFIX_BLANK=1u, PREFIX_RDSK=2u, PREFIX_FOREIGN=4u, PREFIX_AUX=8u };

typedef struct Survey {
    DollyBlockSource *source;
    const DollyRdbSurveyHooks *hooks;
    DollyRdbSurveyReport report;
    DollyRdbCandidate *candidates;
    unsigned candidate_count, candidate_capacity, part_count;
    PartClue part[PART_PREFIX];
    unsigned char prefix_flags[PART_PREFIX];
    unsigned char batch[BATCH*SECTOR], block[SECTOR];
    uint32_t pages[MAX_PAGES], metadata[MAX_METADATA];
    unsigned page_count, metadata_count;
} Survey;

static uint32_t word(const unsigned char *p,unsigned i) {
    p+=4u*i;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static int looks_like_mbr(const unsigned char *p) {
    if(p[510]!=0x55u || p[511]!=0xaau)return 0;
    for(unsigned i=446;i<510;i+=16)
        if((p[i]==0 || p[i]==0x80u) && p[i+4] && word(p+i,3))return 1;
    return 0;
}

static void record_prefix(Survey *s,uint64_t lba,const unsigned char *p) {
    if(lba>=PART_PREFIX)return;
    const uint32_t tag=word(p,0);
    unsigned flags=0;
    unsigned i=0;
    while(i<WORDS && word(p,i)==0)++i;
    if(i==WORDS)flags|=PREFIX_BLANK;
    if(tag==UINT32_C(0x5244534b))flags|=PREFIX_RDSK; /* RDSK */
    if((lba==0 && looks_like_mbr(p)) ||
       (lba==1 && memcmp(p,"EFI PART",8)==0))flags|=PREFIX_FOREIGN;
    if(tag==UINT32_C(0x46534844) || tag==UINT32_C(0x4c534547) ||
       tag==UINT32_C(0x42414442))flags|=PREFIX_AUX; /* FSHD, LSEG, BADB */
    s->prefix_flags[lba]=(unsigned char)flags;
}

static int checksum_words(const unsigned char *p,unsigned words) {
    uint32_t sum=0;
    for(unsigned i=0;i<words;++i)sum+=word(p,i);
    return sum==0;
}

static int32_t signed_word(uint32_t n) {
    return n<=INT32_MAX?(int32_t)n:-1-(int32_t)(UINT32_MAX-n);
}

/* Treat an orphan PART as evidence, never as a partition by itself.
 * Require that the summed area covers the complete declared DosEnvec. */
static void remember_part(Survey *s,const unsigned char *p,uint64_t lba,uint64_t total) {
    const uint32_t words=word(p,1),env=word(p,32);
    if(lba>=PART_PREFIX || s->part_count>=PART_PREFIX ||
       env<16u || env>=WORDS-32u || words<33u+env || words>WORDS ||
       !checksum_words(p,words))return;
    /* A checksummed descriptor with unusable geometry is still a clue
     * that a plan might otherwise omit an unsupported partition. */
    PartClue *c=&s->part[s->part_count++];
    c->part.descriptor_lba=(uint32_t)lba;
    if(word(p,33)!=128u || word(p,34)!=0u || word(p,36)!=1u ||
       word(p,38)!=RESERVED || word(p,39)!=0u)return;
    const uint32_t heads=word(p,35),bpt=word(p,37),low=word(p,41),high=word(p,42);
    const uint64_t cyl=(uint64_t)heads*bpt;
    if(!low || high<low || !cyl || (uint64_t)high+1u>total/cyl)return;
    const uint64_t first=(uint64_t)low*cyl,last=((uint64_t)high+1u)*cyl;
    if(lba>=first || last-first>UINT32_MAX)return;
    c->start_lba=first;c->dos_type=word(p,48);
    c->part=(DollyRdbPartEvidence){.status=DOLLY_PART_CORROBORATES,.descriptor_lba=(uint32_t)lba,
        .blocks=(uint32_t)(last-first),.heads=heads,.blocks_per_track=bpt,
        .low_cylinder=low,.high_cylinder=high};
    c->part.settings=(DollyRdbPartSettings){
        .host_id=word(p,3),.part_flags=word(p,5),.device_flags=word(p,8),.env_last=env,
        .buffers=word(p,43),.buffer_memory=word(p,44),.interleave=word(p,40),
        .max_transfer=word(p,45),.mask=word(p,46),.boot_priority=signed_word(word(p,47)),
        .baud=env>=17u?word(p,49):0,.control=env>=18u?word(p,50):0,
        .boot_blocks=env>=19u?word(p,51):0};
    memcpy(c->env_bytes,p+32u*4u,(env+1u)*4u);
    unsigned len=p[36];
    if(len>31u)len=31u;
    memcpy(c->name_bytes,p+36,1u+len);
    for(unsigned i=0;i<len;++i){
        const unsigned char ch=p[37u+i];
        c->part.device[i]=(ch<32u || (ch>=127u && ch<160u) || ch=='"' || ch=='\\')?'?':(char)ch;
    }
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
       word(b,78)!=UINT32_MAX || word(b,127)!=1u || !checksum_words(b,WORDS))return 0;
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
        if(!read_sectors(s,c->start_lba+s->pages[page],b,1) || !checksum_words(b,WORDS))return 0;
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

static int same_part_settings(const PartClue *a,const PartClue *b) {
    const DollyRdbPartSettings *x=&a->part.settings,*y=&b->part.settings;
    return x->host_id==y->host_id && x->part_flags==y->part_flags &&
           x->device_flags==y->device_flags && x->env_last==y->env_last &&
           memcmp(a->env_bytes,b->env_bytes,(x->env_last+1u)*4u)==0;
}

static void correlate_part(const Survey *s,DollyRdbCandidate *c) {
    const uint64_t first_filesystem=s->candidates[0].start_lba;
    const PartClue *primary=NULL;
    for(unsigned j=0;j<s->part_count;++j) {
        const PartClue *p=&s->part[j];
        const DollyRdbPartEvidence e=p->part;
        if(e.status!=DOLLY_PART_CORROBORATES || e.descriptor_lba>=first_filesystem ||
           p->start_lba!=c->start_lba)continue;
        if(p->dos_type!=c->dos_type || e.blocks<c->min_blocks || e.blocks>c->max_blocks ||
           (c->part.status==DOLLY_PART_CORROBORATES &&
            (e.blocks!=c->part.blocks || e.heads!=c->part.heads ||
             e.blocks_per_track!=c->part.blocks_per_track ||
             e.low_cylinder!=c->part.low_cylinder || e.high_cylinder!=c->part.high_cylinder ||
             (primary && memcmp(p->name_bytes,primary->name_bytes,sizeof(p->name_bytes))!=0)))) {
            c->part=e;c->part.status=DOLLY_PART_CONFLICT;return;
        }
        if(!primary){c->part=e;primary=p;}
        else if(!c->part.settings_conflict && !same_part_settings(primary,p)) {
            c->part.settings_conflict=1;
            c->part.conflicting_settings_lba=e.descriptor_lba;
        }
    }
}

int dolly_rdb_candidate_shortlisted(const DollyRdbCandidate *c) {
    return c && c->relation==DOLLY_CANDIDATE_NO_EARLIER_OVERLAP &&
           !c->later_conflict && c->part.status!=DOLLY_PART_CONFLICT && !c->part.settings_conflict;
}

/* Midpoint estimates are not proven extents. Use only the broader
 * metadata bounds, in half-open sector intervals. For two starts A < B,
 * B must be within A even at their extreme lengths before we say so. */
static void check_relationships(Survey *s) {
    unsigned contained=0,starts_inside=0,possible=0,shortlist=0,matches=0,conflicts=0;
    for(unsigned i=0;i<s->candidate_count;++i) {
        if(!keep_going(s))return;
        DollyRdbCandidate *c=&s->candidates[i];
        correlate_part(s,c);
        if(c->part.status==DOLLY_PART_CORROBORATES)++matches;
        if(c->part.status==DOLLY_PART_CONFLICT)++conflicts;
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
    s->report.shortlist=shortlist;s->report.part_matches=matches;s->report.part_conflicts=conflicts;
    s->report.relationships_checked=1;
    s->report.contained=contained;s->report.starts_inside=starts_inside;
    s->report.possible_overlap=possible;
}

int dolly_rdb_candidate_plan_member(const DollyRdbCandidate *c) {
    return c && c->relation!=DOLLY_CANDIDATE_UNASSESSED &&
           c->relation!=DOLLY_CANDIDATE_CONTAINED && c->part.status==DOLLY_PART_CORROBORATES;
}

/* Midpoint estimates and broad bitmap bounds are not exact extents.
 * Reconcile again with exact, compatible PART extents when every
 * non-embedded candidate has that evidence. Never rehabilitate a
 * conclusively contained candidate. */
/* Limit candidate writes to the first cylinder and the scanned metadata
 * prefix. Keep every nonblank sector, including the original PARTs.
 * Empty bytes are not proof that the original owner did not reserve them;
 * this is a proposal for a disposable reconstruction copy only. */
static void derive_placement(const Survey *s,DollyRdbSurveyPlan *p,uint64_t cyl) {
    DollyRdbPlacement *m=&p->placement;
    m->flags=DOLLY_RDB_PLACE_NOT_CHECKED;
    if(p->flags || !s->candidate_count || !cyl)return;
    m->flags=0;m->required=p->exact_entries+1u;
    const uint64_t first=s->candidates[0].start_lba;
    const unsigned prefix=first<PART_PREFIX?(unsigned)first:PART_PREFIX;
    m->prefix_sectors=cyl<prefix?(unsigned)cyl:prefix;
    unsigned header=PART_PREFIX;
    for(unsigned lba=0;lba<prefix;++lba) {
        const unsigned f=s->prefix_flags[lba];
        if(f&PREFIX_RDSK)m->flags|=DOLLY_RDB_PLACE_EXISTING_RDSK;
        if(f&PREFIX_FOREIGN)m->flags|=DOLLY_RDB_PLACE_FOREIGN_MAP;
        if(f&PREFIX_AUX)m->flags|=DOLLY_RDB_PLACE_AUXILIARY;
        if(lba<m->prefix_sectors && (f&PREFIX_BLANK)) {
            ++m->blank_sectors;
            if(lba<RDSK_SEARCH && header==PART_PREFIX)header=lba;
        }
    }
    if(header==PART_PREFIX)m->flags|=DOLLY_RDB_PLACE_NO_HEADER;
    if(m->blank_sectors<m->required)m->flags|=DOLLY_RDB_PLACE_NO_ROOM;
    if(m->flags)return;
    m->sector[m->count++]=header;
    for(unsigned lba=0;lba<m->prefix_sectors && m->count<m->required;++lba)
        if(lba!=header && (s->prefix_flags[lba]&PREFIX_BLANK))m->sector[m->count++]=lba;
}

static void derive_plan(Survey *s,uint64_t sectors) {
    DollyRdbSurveyPlan p={0};
    uint64_t previous_end=0;
    for(unsigned i=0;i<s->candidate_count;++i) {
        const DollyRdbCandidate *c=&s->candidates[i];
        if(!dolly_rdb_candidate_plan_member(c)) {
            if(c->relation!=DOLLY_CANDIDATE_CONTAINED || c->part.status!=DOLLY_PART_NO_EVIDENCE)
                ++p.undecided;
            continue;
        }
        const DollyRdbPartEvidence e=c->part;
        if(e.settings_conflict)++p.settings_conflicts;
        ++p.exact_entries;
        if(!p.heads){
            p.heads=e.heads;p.blocks_per_track=e.blocks_per_track;
        }else if(p.heads!=e.heads || p.blocks_per_track!=e.blocks_per_track)
            p.flags|=DOLLY_RDB_PLAN_GEOMETRY_CONFLICT;
        if(c->start_lba<previous_end)p.flags|=DOLLY_RDB_PLAN_EXTENT_OVERLAP;
        const uint64_t end=c->start_lba+e.blocks;
        if(end>previous_end)previous_end=end;
    }
    const uint64_t cyl=(uint64_t)p.heads*p.blocks_per_track;
    if(cyl) {
        const uint64_t count=sectors/cyl;
        if(sectors%cyl || count>UINT32_MAX)
            p.flags|=DOLLY_RDB_PLAN_GEOMETRY_CONFLICT;
        else p.image_cylinders=(uint32_t)count;
    }
    for(unsigned j=0;s->candidate_count && j<s->part_count;++j) {
        const PartClue *part=&s->part[j];
        if(part->part.descriptor_lba>=s->candidates[0].start_lba)continue;
        if(part->part.status!=DOLLY_PART_CORROBORATES){++p.unusable_parts;continue;}
        int found=0;
        for(unsigned i=0;i<s->candidate_count;++i) {
            if(part->start_lba==s->candidates[i].start_lba){found=1;break;}
        }
        if(!found)++p.unmatched_parts;
    }
    if(!p.exact_entries)p.flags|=DOLLY_RDB_PLAN_NO_PARTITIONS;
    if(p.undecided)p.flags|=DOLLY_RDB_PLAN_UNSUPPORTED_EXTENT;
    if(p.unmatched_parts)p.flags|=DOLLY_RDB_PLAN_UNMATCHED_PART;
    if(p.unusable_parts)p.flags|=DOLLY_RDB_PLAN_UNUSABLE_PART;
    if(p.settings_conflicts)p.flags|=DOLLY_RDB_PLAN_SETTINGS_CONFLICT;
    derive_placement(s,&p,cyl);
    s->report.plan=p;
}

DollyRdbSurveyReport dolly_rdb_survey_observed(DollyBlockSource *source,uint64_t first,
        uint64_t count,const DollyRdbSurveyHooks *hooks,void (*observe)(void *,const void *,size_t)) {
    const uint64_t total=dolly_block_size(source)/SECTOR;
    DollyRdbSurveyReport r={0};
    r.plan.flags=DOLLY_RDB_PLAN_INCOMPLETE;
    r.plan.placement.flags=DOLLY_RDB_PLACE_NOT_CHECKED;
    if(!source || first>total || !count || count>total-first) {
        r.status=DOLLY_SURVEY_INVALID_RANGE;return r;
    }
    Survey *s=calloc(1,sizeof(*s));
    if(!s){r.status=DOLLY_SURVEY_NO_MEMORY;return r;}
    s->source=source;s->hooks=hooks;
    s->report.plan=r.plan;
    for(uint64_t pos=0;pos<count;) {
        const unsigned len=count-pos>BATCH?BATCH:(unsigned)(count-pos);
        if(!read_sectors(s,first+pos,s->batch,len))break;
        if(observe && hooks)observe(hooks->context,s->batch,(size_t)len*SECTOR);
        for(unsigned i=0;i<len;++i) {
            const unsigned char *p=s->batch+i*SECTOR;
            const uint32_t dos=word(p,0);
            ++s->report.sectors_scanned;
            record_prefix(s,first+pos+i,p);
            if(dos==UINT32_C(0x50415254))remember_part(s,p,first+pos+i,total);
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
    if(s->report.relationships_checked)derive_plan(s,total);
    if(hooks && hooks->candidate)for(unsigned i=0;i<s->candidate_count;++i) {
        DollyRdbCandidate *c=&s->candidates[i];
        if(!s->report.relationships_checked) {
            c->relation=DOLLY_CANDIDATE_UNASSESSED;c->enclosing_lba=0;c->later_conflict=0;
            c->part=(DollyRdbPartEvidence){0};
        }
        hooks->candidate(hooks->context,c);
    }
    r=s->report;free(s->candidates);free(s);return r;
}

DollyRdbSurveyReport dolly_rdb_survey(DollyBlockSource *source,uint64_t first,
    uint64_t count,const DollyRdbSurveyHooks *hooks) {
    return dolly_rdb_survey_observed(source,first,count,hooks,NULL);
}
