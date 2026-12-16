#include "dolly_vet_audit_engine.h"
#include "dolly_checksum.h"
#if (!defined(DOLLY_AUDIT_SFS_ONLY) || defined(DOLLY_SFS_RELOCATION_ENGINE)) && !defined(DOLLY_AUDIT_PFS_ONLY)
#include "dolly_sfs_live_census.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef DollyVetAuditState Vet;
#include "dolly_vet_reader.inc"
#if !defined(DOLLY_AUDIT_PFS_ONLY)
#include "dolly_vet_overlay.inc"

static void set_word(unsigned char *p,uint32_t index,uint32_t value) {
    for(unsigned i=0;i<4u;++i)p[4u*index+i]=(unsigned char)(value>>(24u-i*8u));
}

static void set_sector_checksum(unsigned char *p,unsigned field) {
    uint32_t sum=0;
    for(unsigned i=0;i<128u;++i)if(i!=field)sum+=word(p,i);
    set_word(p,field,0u-sum);
}

static void audit_sfs_root(Vet *v,uint32_t block,DollySfsRootStatus status,int last) {
    static const char *const reason[]={
        "Unreadable.", "Wrong block type or self-block number.", "Invalid checksum.",
        "Unsupported root version.", "Does not match the partition geometry.",
        "Valid header, checksum and geometry; candidate only."
    };
    char line[116];
    snprintf(line,sizeof(line),"%s SFS root: %s",last?"End":"Start",reason[status]);
    DollyVetLevel level=status==DOLLY_SFS_ROOT_CANDIDATE?DOLLY_VET_INFO:
        (status==DOLLY_SFS_ROOT_UNREADABLE || status==DOLLY_SFS_ROOT_UNSUPPORTED_VERSION)?
        DOLLY_VET_LIMIT:DOLLY_VET_ISSUE;
    emit(v,level,block,line);
}

typedef struct SfsSurveyType {
    uint32_t magic;
    const char *label;
} SfsSurveyType;

enum { SURVEY_ROOT,SURVEY_ADMC,SURVEY_OBJC,SURVEY_HTAB,SURVEY_BTMP,
       SURVEY_BNDC,SURVEY_NDC,SURVEY_TROK,SURVEY_TRFA,SURVEY_TRST,SFS_SURVEY_TYPES };
static const SfsSurveyType sfs_survey_types[SFS_SURVEY_TYPES]={
    [SURVEY_ROOT]={UINT32_C(0x53465300),"SFS root"},
    [SURVEY_ADMC]={UINT32_C(0x41444d43),"ADMC"},
    [SURVEY_OBJC]={UINT32_C(0x4f424a43),"OBJC"},
    [SURVEY_HTAB]={UINT32_C(0x48544142),"HTAB"},
    [SURVEY_BTMP]={UINT32_C(0x42544d50),"BTMP"},
    [SURVEY_BNDC]={UINT32_C(0x424e4443),"BNDC"},
    [SURVEY_NDC]={UINT32_C(0x4e444320),"NDC"},
    [SURVEY_TROK]={UINT32_C(0x54524f4b),"TROK"},
    [SURVEY_TRFA]={UINT32_C(0x54524641),"TRFA"},
    [SURVEY_TRST]={UINT32_C(0x54525354),"TRST"}
};
enum { SFS_SURVEY_LOG_PER_TYPE=8, SFS_SURVEY_NODE_SLOTS=(512-20)/10,
       SFS_SURVEY_HASH_BUCKETS=(512-16)/4,
       SFS_SURVEY_BRANCHES=(512-20)/4, SFS_SURVEY_LEVELS=6,
       SFS_SURVEY_DIRS=32, SFS_SURVEY_DIR_DEPTH=8, SFS_SURVEY_NODES=64, SFS_SURVEY_ENTRIES=256,
       SFS_SURVEY_BNDC_NODES=64, SFS_SURVEY_JOURNAL_LIMIT=32,
       SFS_SURVEY_ADMIN_PAGES=16, SFS_SURVEY_ADMIN_REGIONS=128, SFS_SURVEY_ADMIN_SLOTS=32,
       SFS_SURVEY_NAME_LIMIT=SFS_SURVEY_DIRS*512,
       SFS_SURVEY_REPORT_LINES=56, SFS_SURVEY_PATH_CHUNK=72,
       SFS_SURVEY_REPORT_ENTRIES=24, SFS_SURVEY_HISTORICAL_ENTRIES=12,
       SFS_SURVEY_OVERLAP_ROWS=24, SFS_SURVEY_OVERLAPS_PER_FILE=12 };
#define SFS_SURVEY_FIRST_EXTENT UINT32_C(0x80000000)

typedef struct SfsRootAnchor {
    uint32_t bitmap,admin,object,extent,index;
} SfsRootAnchor;

typedef struct SfsIndexAnchor { uint32_t block,child; } SfsIndexAnchor;

typedef struct SfsSurvey {
    uint32_t seen[SFS_SURVEY_TYPES];
    uint32_t root_object,root_objects,node_indexes,bitmap_first,bitmap_last;
    SfsIndexAnchor anchors[SFS_SURVEY_LEVELS];
    uint32_t bndc[SFS_SURVEY_BNDC_NODES];
    uint32_t trst[SFS_SURVEY_JOURNAL_LIMIT];
    uint32_t objc[SFS_SURVEY_LOG_PER_TYPE],adm[SFS_SURVEY_ADMIN_PAGES],adm_head,adm_heads;
} SfsSurvey;

#include "dolly_vet_sfs_header.inc"

/* Return the length of one bounded, word-aligned object record. */
static size_t sfs_survey_record(const unsigned char *p,size_t remaining,unsigned name_offset) {
    if(remaining<name_offset+2u)return 0;
    const unsigned char *name=p+name_offset;
    const unsigned char *end=memchr(name,0,remaining-name_offset);
    if(!end || end==name)return 0;
    const unsigned char *comment=memchr(end+1,0,remaining-(size_t)(end+1-p));
    if(!comment)return 0;
    size_t rounded=((size_t)(comment-p)+2u)&~(size_t)1u;
    return rounded<=remaining?rounded:0;
}

static int sfs_survey_root_object(const unsigned char *p,unsigned name_offset) {
    return !word(p,3) && !word(p,4) && !word(p,5) && word(p,7)==1u &&
           (p[24u+name_offset-1u]&128u) && sfs_survey_record(p+24,452u,name_offset);
}

static void sfs_survey_block(Vet *v,const unsigned char *p,uint32_t block,SfsSurvey *scan) {
    const uint32_t type=v->layout.dos_type, magic=word(p,0);
    const int sfs2=type==UINT32_C(0x53465302);
    unsigned kind=0;
    if(magic!=type) {
        for(kind=1;kind<SFS_SURVEY_TYPES && sfs_survey_types[kind].magic!=magic;++kind){}
        if(kind==SFS_SURVEY_TYPES)return;
    }
    if(!sfs_survey_header(p,block,sfs2))return;
    if(kind==0u) {
        const uint64_t start=(uint64_t)word(p,8)<<32|word(p,9);
        const uint64_t end=(uint64_t)word(p,10)<<32|word(p,11);
        if(p[12] || p[13]!=(sfs2?4u:3u) || start!=v->layout.start ||
           end!=start+v->layout.length || word(p,12)!=v->report.blocks ||
           word(p,13)!=512u)return;
    }
    if(kind==SURVEY_OBJC) {
        if(scan->seen[kind]<SFS_SURVEY_LOG_PER_TYPE)scan->objc[scan->seen[kind]]=block;
        if(sfs_survey_root_object(p,sfs2?27u:25u)) {
            scan->root_object=block;
            ++scan->root_objects;
        }
    } else if(kind==SURVEY_ADMC && scan->seen[kind]<SFS_SURVEY_ADMIN_PAGES) {
        scan->adm[scan->seen[kind]]=block;
        if(!word(p,4)) {
            scan->adm_head=block;
            ++scan->adm_heads;
        }
    } else if(kind==SURVEY_NDC && word(p,3)==1u) {
        if(scan->node_indexes<SFS_SURVEY_LEVELS) {
            uint32_t raw=word(p,5);
            uint32_t child=word(p,4)>1u && raw%16u<=1u?raw/16u:0u;
            scan->anchors[scan->node_indexes]=(SfsIndexAnchor){block,child};
        }
        ++scan->node_indexes;
    } else if(kind==SURVEY_BNDC && scan->seen[kind]<SFS_SURVEY_BNDC_NODES) {
        scan->bndc[scan->seen[kind]]=block;
    } else if(kind==SURVEY_TRST && scan->seen[kind]<SFS_SURVEY_JOURNAL_LIMIT) {
        scan->trst[scan->seen[kind]]=block;
    } else if(kind==SURVEY_BTMP) {
        if(!scan->seen[kind])scan->bitmap_first=block;
        scan->bitmap_last=block;
    }
    if(++scan->seen[kind]<=SFS_SURVEY_LOG_PER_TYPE) {
        char line[52];
        snprintf(line,sizeof(line),"%s candidate; ownership unknown.",sfs_survey_types[kind].label);
        emit(v,DOLLY_VET_INFO,block,line);
    }
}

typedef struct SfsSurveyEntry {
    uint32_t id,owner,parent,next,file_key,file_blocks;
    unsigned hash;
    uint16_t name_at,name_len,record_offset;
    unsigned char indexed,hashed,regular,directory,path_ambiguous,conflict;
} SfsSurveyEntry;

typedef struct SfsSurveyAdminRegion { uint32_t base,used; } SfsSurveyAdminRegion;
typedef struct SfsSurveyAdmin {
    unsigned used;
    SfsSurveyAdminRegion region[SFS_SURVEY_ADMIN_REGIONS];
} SfsSurveyAdmin;

typedef struct SfsSurveyDir {
    uint32_t id,head,hash;
    unsigned depth,entries;
} SfsSurveyDir;

/* The live walker grows only reachable metadata. Keep it independent of
 * the historical scan and count both buffers during a grow, so a failed
 * allocation or an exhausted budget can never lead to a clean audit. */
#ifndef DOLLY_SFS_LIVE_BUDGET
#define DOLLY_SFS_LIVE_BUDGET (128u * 1024u)
#endif
typedef struct SfsLiveWorkspace {
    size_t bytes;
    const char *failure;
} SfsLiveWorkspace;

static void *sfs_live_grow(SfsLiveWorkspace *ws,void *old, const void *embedded,
                           unsigned *capacity,unsigned needed,size_t stride) {
    if(needed<=*capacity)return old;
    if(!ws)return NULL;
    unsigned next=*capacity;
    do {next*=2u;} while(next<needed);
    const size_t bytes=(size_t)next*stride;
    if(bytes>DOLLY_SFS_LIVE_BUDGET-ws->bytes) {
        ws->failure="SFS ownership workspace memory budget exhausted";
        return NULL;
    }
    void *p=calloc(next,stride);
    if(!p) {
        ws->failure="Not enough memory to grow the SFS ownership workspace";
        return NULL;
    }
    memcpy(p,old,(size_t)*capacity*stride);
    ws->bytes+=bytes;
    if(old!=embedded) {
        free(old);
        ws->bytes-=(size_t)*capacity*stride;
    }
    *capacity=next;
    return p;
}

typedef struct SfsSurveyGraph {
    uint32_t last,map,pages,declared_free;
    unsigned sfs2,live_audit,used,dir_first,dir_end,nodes,count,dirs,node_scale;
    unsigned ref_capacity,dir_capacity,entry_capacity;
    uint32_t *refs, refs_initial[4+2*SFS_SURVEY_DIRS+SFS_SURVEY_NODES+SFS_SURVEY_BNDC_NODES];
    SfsSurveyDir *directory, dir_initial[SFS_SURVEY_DIRS];
    SfsSurveyEntry *entries, entry_initial[SFS_SURVEY_ENTRIES];
    SfsLiveWorkspace *ws;
    const SfsSurvey *scan;
    unsigned char objc_indexed[SFS_SURVEY_LOG_PER_TYPE];
    uint32_t historical[SFS_SURVEY_LOG_PER_TYPE];
    unsigned historical_count,names_used,names_capacity,names_incomplete;
    char *names;
    SfsSurveyAdmin *admin;
} SfsSurveyGraph;

static void sfs_survey_init(SfsSurveyGraph *g) {
    g->refs=g->refs_initial;
    g->ref_capacity=sizeof(g->refs_initial)/sizeof(*g->refs);
    g->directory=g->dir_initial;
    g->dir_capacity=SFS_SURVEY_DIRS;
    g->entries=g->entry_initial;
    g->entry_capacity=SFS_SURVEY_ENTRIES;
    g->node_scale=16u;
}

static void sfs_survey_free(SfsSurveyGraph *g) {
    if(!g)return;
    if(g->refs!=g->refs_initial)free(g->refs);
    if(g->directory!=g->dir_initial)free(g->directory);
    if(g->entries!=g->entry_initial)free(g->entries);
    free(g->names);
    free(g->admin);
    free(g);
}

static SfsSurveyEntry *sfs_survey_entry(SfsSurveyGraph *g,uint32_t id) {
    for(unsigned i=0;i<g->count;++i)if(g->entries[i].id==id)return &g->entries[i];
    return NULL;
}

static int sfs_survey_claimed(const SfsSurveyGraph *g,uint32_t block) {
    for(unsigned i=0;i<g->used;++i)if(g->refs[i]==block)return 1;
    return 0;
}

static int sfs_survey_claim(SfsSurveyGraph *g,uint32_t block) {
    if(!block || block>=g->last || (block>=g->map && block-g->map<g->pages) ||
       (!g->live_audit && g->used==g->ref_capacity))return 0;
    if(sfs_survey_claimed(g,block))return 0;
    uint32_t *refs=sfs_live_grow(g->ws,g->refs,g->refs_initial,&g->ref_capacity,
                                g->used+1u,sizeof(*refs));
    if(!refs)return 0;
    g->refs=refs;
    g->refs[g->used++]=block;
    return 1;
}

static int sfs_survey_load(Vet *v,SfsSurveyGraph *g,unsigned char *page,
                           uint32_t block,unsigned kind) {
    return read_block(v,block,page) && word(page,0)==sfs_survey_types[kind].magic &&
           sfs_survey_header(page,block,g->sfs2);
}

/* Index pages with first object ID 1 form the leftmost chain. A leaf
 * on that chain is not itself a competing root. Cycles, a fork or a
 * detached candidate leave the root undetermined. */
static uint32_t sfs_survey_index_root(const SfsSurvey *scan) {
    uint32_t root=0;
    unsigned incoming[SFS_SURVEY_LEVELS]={0};
    for(unsigned i=0;i<scan->node_indexes;++i)
        if(scan->anchors[i].child) {
            unsigned j=0;
            while(j<scan->node_indexes && scan->anchors[j].block!=scan->anchors[i].child)++j;
            if(j==scan->node_indexes || ++incoming[j]>1u)return 0;
        }
    for(unsigned i=0;i<scan->node_indexes;++i)if(!incoming[i]) {
        if(root)return 0;
        root=scan->anchors[i].block;
    }
    uint32_t next=root;
    for(unsigned n=0;n<scan->node_indexes;++n) {
        if(!next)return 0;
        for(unsigned i=0;i<scan->node_indexes;++i)if(scan->anchors[i].block==next) {
            next=scan->anchors[i].child;
            break;
        }
    }
    return next?0:root;
}

static const char *sfs_survey_index(Vet *v,SfsSurveyGraph *g,unsigned char *scratch,
        uint32_t block,uint32_t first,uint32_t expected,unsigned level,uint32_t obj) {
    if(level==SFS_SURVEY_LEVELS || (!g->live_audit && g->nodes==SFS_SURVEY_NODES))
        return "SFS links not corroborated: object index exceeds survey limits.";
    unsigned char *page=scratch+512u*level;
    if(!sfs_survey_claim(g,block) || !sfs_survey_load(v,g,page,block,SURVEY_NDC) ||
       word(page,3)!=first)
        return "SFS links not corroborated: invalid or repeated object index block.";
    ++g->nodes;
    const uint32_t span=word(page,4);
    if(!span || (expected && span!=expected))
        return "SFS links not corroborated: invalid object index span.";
    if(span==1u) {
        if((uint64_t)first+SFS_SURVEY_NODE_SLOTS>UINT32_C(0x80000000))
            return "SFS links not corroborated: object IDs outside the index range.";
        for(unsigned i=0;i<SFS_SURVEY_NODE_SLOTS;++i) {
            const unsigned char *slot=page+20u+10u*i;
            const uint32_t id=first+i,owner=word(slot,0);
            if(id==1u) {
                if(owner!=obj)return "SFS links not corroborated: index and root object disagree.";
                continue;
            }
            if(owner)
                for(unsigned j=0;j<g->scan->seen[SURVEY_OBJC] && j<SFS_SURVEY_LOG_PER_TYPE;++j)
                    if(g->scan->objc[j]==owner)g->objc_indexed[j]=1;
            SfsSurveyEntry *entry=sfs_survey_entry(g,id);
            if(entry) {
                if(owner!=entry->owner || entry->indexed)
                    return "SFS links not corroborated: directory and object index disagree.";
                entry->indexed=1;
                entry->next=word(slot,1);
                entry->hash=((unsigned)slot[8]<<8)|slot[9];
            } else if(owner) {
                /* Native quick-format can leave all-ones in an unused
                 * NDC leaf slot. A live directory entry must still have
                 * an exact container backlink, checked above. */
                if(g->live_audit) {
                    if(owner==UINT32_MAX)continue;
                    return "object index refers to an unvisited entry";
                }
                for(unsigned j=g->dir_first;j<g->dir_end;++j)if(g->refs[j]==owner)
                    return "SFS links not corroborated: index references a missing directory entry.";
            }
        }
        return NULL;
    }
    if(span!=SFS_SURVEY_NODE_SLOTS &&
       (span%SFS_SURVEY_BRANCHES || span/SFS_SURVEY_BRANCHES<SFS_SURVEY_NODE_SLOTS))
        return "SFS links not corroborated: invalid object index span.";
    if(first==1u && !word(page,5))
        return "SFS links not corroborated: object index has no root object branch.";
    const uint32_t child_span=span==SFS_SURVEY_NODE_SLOTS?1u:span/SFS_SURVEY_BRANCHES;
    if(!level && g->live_audit) {
        /* Native SmartFilesystem 1.279 also uses a one-bit branch
         * encoding. Resolve this once against the leftmost child's own
         * address, checksum, start ID and span, never per branch. */
        const uint32_t raw=word(page,5);
        unsigned scale=0;
        for(unsigned candidate=2u;candidate<=16u;candidate*=8u) {
            const uint32_t child=raw/candidate;
            unsigned char *probe=scratch+512u;
            if(raw%candidate>1u || !child || child>=g->last ||
               sfs_survey_claimed(g,child) ||
               !sfs_survey_load(v,g,probe,child,SURVEY_NDC) ||
               word(probe,3)!=first || word(probe,4)!=child_span)
                continue;
            if(scale)return "ambiguous SFS object index branch encoding";
            scale=candidate;
        }
        if(!scale)return "invalid SFS object index branch encoding";
        g->node_scale=scale;
    }
    for(unsigned i=0;i<SFS_SURVEY_BRANCHES;++i) {
        const uint32_t raw=word(page,5u+i);
        if(!raw)continue;
        const uint64_t child_first=(uint64_t)first+(uint64_t)i*span;
        if(raw%g->node_scale>1u || child_first>=UINT32_C(0x80000000))
            return "SFS links not corroborated: invalid object index branch.";
        const char *why=sfs_survey_index(v,g,scratch,raw/g->node_scale,(uint32_t)child_first,
                                         child_span,level+1u,obj);
        if(why)return why;
    }
    return NULL;
}

/* ADMC and BTMP describe different things: BTMP reserves the entire
 * area; ADMC marks individual metadata slots used or free within it. */
static int sfs_survey_admin_slot(const SfsSurveyAdmin *admin,uint32_t block) {
    for(unsigned i=0;i<admin->used;++i) {
        const SfsSurveyAdminRegion *r=&admin->region[i];
        if(block>=r->base && block-r->base<SFS_SURVEY_ADMIN_SLOTS)
            return (r->used&(UINT32_C(0x80000000)>>(block-r->base)))?1:0;
    }
    return -1;
}

static const char *sfs_survey_read_admin(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                        unsigned char *page,SfsSurveyAdmin *admin) {
    const unsigned nodes=scan->seen[SURVEY_ADMC];
    uint32_t linked[SFS_SURVEY_ADMIN_PAGES];
    unsigned char visited[SFS_SURVEY_ADMIN_PAGES]={0};
    unsigned walked=0;
    uint32_t prev=0;
    for(uint32_t block=scan->adm_head;block;block=word(page,3)) {
        unsigned i=0;
        while(i<nodes && scan->adm[i]!=block)++i;
        if((g->live_audit ?
            (walked==SFS_SURVEY_ADMIN_PAGES || !sfs_survey_claim(g,block)) :
            (i==nodes || visited[i] || block>=g->last || sfs_survey_claimed(g,block))) ||
           !sfs_survey_load(v,g,page,block,SURVEY_ADMC) || word(page,4)!=prev ||
           /* The stock SFS format uses 2 here; both formats still
            * record 32 metadata slots in each 32-bit region mask. */
           (page[20]!=SFS_SURVEY_ADMIN_SLOTS && page[20]!=2u))
            return "invalid or repeated ADMC block or chain link";
        if(!g->live_audit)visited[i]=1;
        linked[walked++]=block;
        for(unsigned w=6u;w+1u<128u;w+=2u) {
            uint32_t base=word(page,w),used=word(page,w+1u);
            if(!base) {
                if(used)return "invalid empty administrative region";
                continue;
            }
            if(base>=g->last || g->last-base<SFS_SURVEY_ADMIN_SLOTS ||
               base<v->layout.reserved ||
               (base<g->map+g->pages && base+SFS_SURVEY_ADMIN_SLOTS>g->map))
                return "administrative region overlaps the bitmap or volume bounds";
            for(unsigned j=0;j<admin->used;++j) {
                uint32_t other=admin->region[j].base;
                if(base<other+SFS_SURVEY_ADMIN_SLOTS && other<base+SFS_SURVEY_ADMIN_SLOTS)
                    return "overlapping administrative regions";
            }
            if(admin->used==SFS_SURVEY_ADMIN_REGIONS)return "administrative region limit exceeded";
            admin->region[admin->used++]=(SfsSurveyAdminRegion){base,used};
        }
        prev=block;
    }
    if(!g->live_audit && walked!=nodes)return "detached or conflicting ADMC blocks";
    for(unsigned i=0;i<walked;++i)
        if(sfs_survey_admin_slot(admin,linked[i])!=1)
            return "the administrative map does not allocate its own blocks";
    uint32_t cached=UINT32_MAX;
    for(unsigned i=0;i<admin->used;++i) {
        const uint32_t base=admin->region[i].base;
        for(uint32_t b=base;b<base+SFS_SURVEY_ADMIN_SLOTS;++b) {
            const uint32_t index=b/SFS_SURVEY_MAP_BITS,bit=b%SFS_SURVEY_MAP_BITS;
            if(index!=cached) {
                if(!sfs_survey_load(v,g,page,g->map+index,SURVEY_BTMP))return "unreadable allocation bitmap";
                cached=index;
            }
            if(page[12u+bit/8u]&(128u>>(bit%8u)))return "bitmap does not reserve the administrative area";
        }
    }
    return NULL;
}

static const char *sfs_survey_check_admin(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                         unsigned char *page) {
    const unsigned nodes=scan->seen[SURVEY_ADMC];
    const char *why=NULL;
    SfsSurveyAdmin *admin=NULL;
    if(!nodes && !g->live_audit)why="no administrative map candidate";
    else if(nodes>SFS_SURVEY_ADMIN_PAGES)why="too many administrative map candidates";
    else if(scan->adm_heads!=1u || !scan->adm_head)why="no unique administrative map chain";
    else {
        admin=calloc(1,sizeof(*admin));
        if(admin)why=sfs_survey_read_admin(v,g,scan,page,admin);
        else why="not enough memory for the administrative map";
    }
    if(why) {
        free(admin);
        if(g->live_audit)return why;
        if(!v->stopped) {
            char line[116];
            snprintf(line,sizeof(line),"SFS ADMC not corroborated: %s.",why);
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        }
        return NULL; /* Ordinary graph evidence remains separate from ADMC. */
    }
    g->admin=admin;
    /* The two root positions are known from geometry, not ADMC. */
    for(unsigned i=2u;i<g->used;++i) {
        const uint32_t b=g->refs[i];
        const int state=sfs_survey_admin_slot(admin,b);
        if(state!=1) {
            emit(v,DOLLY_VET_INFO,b,state==0?"SFS ADMC conflict: linked metadata is marked free.":
                                          "SFS ADMC conflict: linked metadata is outside the administrative map.");
            return "SFS links not corroborated: administrative allocation contradicts linked metadata.";
        }
    }
    for(unsigned i=0;i<scan->seen[SURVEY_OBJC] && i<SFS_SURVEY_LOG_PER_TYPE;++i) {
        const uint32_t b=scan->objc[i];
        if(g->objc_indexed[i] && sfs_survey_admin_slot(admin,b)==0) {
            emit(v,DOLLY_VET_INFO,b,"SFS ADMC conflict: the object index references a free OBJC slot.");
            return "SFS links not corroborated: administrative allocation contradicts the object index.";
        }
    }
    if(g->live_audit)return NULL;
    emit(v,DOLLY_VET_INFO,scan->adm_head,"SFS ADMC: linked metadata slots are marked in use; freshness unknown.");
    for(unsigned i=0;i<scan->seen[SURVEY_OBJC] && i<SFS_SURVEY_LOG_PER_TYPE;++i) {
        const uint32_t b=scan->objc[i];
        if(sfs_survey_claimed(g,b))continue;
        const int state=sfs_survey_admin_slot(admin,b);
        if(state==0) {
            g->historical[g->historical_count++]=b;
            emit(v,DOLLY_VET_INFO,b,"Unlinked OBJC in a free ADMC slot; possible historical metadata.");
        } else if(state==1)emit(v,DOLLY_VET_INFO,b,g->objc_indexed[i]?
            "Indexed OBJC in an occupied ADMC slot; directory ownership not checked.":
            "Unlinked OBJC in an occupied ADMC slot; ownership unknown.");
    }
    return NULL;
}

/* Keep display paths reversible and unambiguous. Names with path
 * separators, controls or special components are not trusted as paths. */
static int sfs_survey_plain_name(const unsigned char *p,size_t n) {
    if(!n || (p[0]=='.' && (n==1u || (n==2u && p[1]=='.'))))return 0;
    for(size_t i=0;i<n;++i)
        if(p[i]<32u || (p[i]>=127u && p[i]<160u) || p[i]=='/' || p[i]==':' || p[i]=='\\')
            return 0;
    return 1;
}

static unsigned sfs_survey_fold(unsigned c) {
    if((c>='a' && c<='z') || (c>=224u && c<=254u && c!=247u))return c-32u;
    return c;
}

static int sfs_survey_same_name(const unsigned char *a,const unsigned char *b,size_t n) {
    for(size_t i=0;i<n;++i)if(sfs_survey_fold(a[i])!=sfs_survey_fold(b[i]))return 0;
    return 1;
}

static void sfs_survey_keep_name(SfsSurveyGraph *g,SfsSurveyEntry *entry,const unsigned char *name) {
    const size_t n=strlen((const char *)name);
    if(!sfs_survey_plain_name(name,n) || g->names_incomplete)return;
    const unsigned need=g->names_used+(unsigned)n;
    if(need>g->names_capacity) {
        unsigned capacity=g->names_capacity?g->names_capacity:512u;
        while(capacity<need && capacity<SFS_SURVEY_NAME_LIMIT)capacity*=2u;
        char *larger=capacity>=need?realloc(g->names,capacity):NULL;
        if(!larger) {
            /* Without all ordinary names the ambiguity check is incomplete. */
            g->names_incomplete=1;
            return;
        }
        g->names=larger;
        g->names_capacity=capacity;
    }
    for(unsigned i=0;i+1u<g->count;++i) {
        SfsSurveyEntry *other=&g->entries[i];
        if(other->parent==entry->parent && other->name_len==n &&
           sfs_survey_same_name(name,(const unsigned char *)g->names+other->name_at,n))
            other->path_ambiguous=entry->path_ambiguous=1;
    }
    entry->name_at=(uint16_t)g->names_used;
    entry->name_len=(uint16_t)n;
    memcpy(g->names+g->names_used,name,n);
    g->names_used+=(unsigned)n;
}

static uint64_t sfs_survey_file_bytes(const unsigned char *record,int sfs2) {
    const uint64_t bytes=word(record,4);
    return sfs2?(bytes<<16)|((uint32_t)record[20]<<8)|record[21]:bytes;
}

/* Follow only real directory records reached from object 1. Do not
 * follow aliases or the reserved recycle directory, and never graft an
 * OBJC found by the physical scan into this queue. */
static const char *sfs_survey_read_dirs(Vet *v,SfsSurveyGraph *g,unsigned char *page,
                                       uint32_t first,uint32_t hash) {
    const unsigned name=g->sfs2?27u:25u;
    g->directory[0]=(SfsSurveyDir){1u,first,hash,0u,0u};
    g->dirs=1;
    g->dir_first=g->used;
    for(unsigned n=0;n<g->dirs;++n) {
        SfsSurveyDir *d=&g->directory[n];
        uint32_t previous=0;
        for(uint32_t block=d->head;block;block=word(page,4)) {
            if(!g->live_audit && g->used-g->dir_first==SFS_SURVEY_DIRS)
                return "SFS links not corroborated: directory blocks exceed survey limits.";
            if(!sfs_survey_claim(g,block))
                return "SFS links not corroborated: overlapping or out-of-range references.";
            if(!sfs_survey_load(v,g,page,block,SURVEY_OBJC) ||
               word(page,3)!=d->id || word(page,5)!=previous)
                return n?"SFS links not corroborated: conflicting subdirectory chain.":
                         "SFS links not corroborated: conflicting top-level directory chain.";
            for(size_t at=24u;at+8u<=512u;) {
                const unsigned char *record=page+at;
                const uint32_t id=word(record,1);
                if(!id)break;
                const size_t length=sfs_survey_record(record,512u-at,name);
                SfsSurveyEntry *entries=sfs_live_grow(g->ws,g->entries,g->entry_initial,
                                      &g->entry_capacity,g->count+1u,sizeof(*entries));
                if(!entries)
                    return "SFS links not corroborated: directory entries exceed survey limits.";
                g->entries=entries;
                if(!length || id<2u || id>=UINT32_C(0x80000000) || sfs_survey_entry(g,id))
                    return "SFS links not corroborated: invalid or duplicate directory entry.";
                SfsSurveyEntry *entry=&g->entries[g->count++];
                entry->id=id;
                entry->owner=block;
                entry->record_offset=(uint16_t)at;
                entry->parent=d->id;
                if(!g->live_audit)sfs_survey_keep_name(g,entry,record+name);
                ++d->entries;
                const unsigned flags=record[name-1u]&224u;
                if(!flags) {
                    const uint64_t blocks=(sfs_survey_file_bytes(record,g->sfs2)+511u)/512u;
                    entry->regular=1;
                    entry->file_blocks=blocks>UINT32_MAX?UINT32_MAX:(uint32_t)blocks;
                    entry->file_key=word(record,3);
                } else if(flags==128u &&
                          (g->live_audit || !(d->id==1u && id==2u && !strcmp((const char *)record+name,".recycled")))) {
                    if(d->depth==SFS_SURVEY_DIR_DEPTH)
                        return "SFS links not corroborated: directory depth exceeds survey limits.";
                    SfsSurveyDir *dirs=sfs_live_grow(g->ws,g->directory,g->dir_initial,
                                         &g->dir_capacity,g->dirs+1u,sizeof(*dirs));
                    if(!dirs)
                        return "SFS links not corroborated: directory count exceeds survey limits.";
                    g->directory=dirs;
                    d=&dirs[n];
                    /* Directories have the same pointers in both variants;
                     * do not interpret this union member as an SFS/2 file size. */
                    entry->directory=1;
                    g->directory[g->dirs++]=(SfsSurveyDir){
                       id,word(record,4),word(record,3),d->depth+1u,0u};
                } else if(g->live_audit)return "SFS special objects are outside ownership audit coverage.";
                at+=length;
            }
            previous=block;
        }
    }
    g->dir_end=g->used;
    for(unsigned n=0;n<g->dirs;++n) {
        const SfsSurveyDir *d=&g->directory[n];
        if(!d->hash && d->entries)
            return "SFS links not corroborated: nonempty directory has no hash table.";
        if(d->hash && !sfs_survey_claim(g,d->hash))
            return "SFS links not corroborated: overlapping or out-of-range references.";
    }
    return NULL;
}

static const char *sfs_survey_check_hashes(Vet *v,SfsSurveyGraph *g,unsigned char *page) {
    for(unsigned n=0;n<g->dirs;++n) {
        const SfsSurveyDir *d=&g->directory[n];
        if(!d->hash)continue;
        if(!sfs_survey_load(v,g,page,d->hash,SURVEY_HTAB) || word(page,3)!=d->id)
            return n?"SFS links not corroborated: invalid subdirectory hash table.":
                     "SFS links not corroborated: invalid top-level hash table.";
        unsigned hashed=0;
        for(unsigned bucket=0;bucket<SFS_SURVEY_HASH_BUCKETS;++bucket)
            for(uint32_t id=word(page,4u+bucket);id;) {
                SfsSurveyEntry *entry=sfs_survey_entry(g,id);
                if(!entry || entry->hashed || entry->parent!=d->id)
                    return "SFS links not corroborated: duplicate or unrelated hash entry.";
                if(entry->hash%SFS_SURVEY_HASH_BUCKETS!=bucket)
                    return "SFS links not corroborated: object index and hash table disagree.";
                entry->hashed=1;
                ++hashed;
                id=entry->next;
            }
        if(hashed!=d->entries)
            return "SFS links not corroborated: the hash table omits directory entries.";
    }
    return NULL;
}

/* Corroborate the bounded candidate tree and allocation maps, not
 * file payload or generation. Both on-disk roots are unused. */
static const char *sfs_survey_graph(Vet *v,const SfsSurvey *scan,unsigned char *page,SfsSurveyGraph *g) {
    const uint32_t last=v->report.blocks-1u,obj=scan->root_object,map=scan->bitmap_first;
    const uint32_t pages=last/SFS_SURVEY_MAP_BITS+1u;
    g->last=last;g->map=map;g->pages=pages;g->scan=scan;
    g->sfs2=v->layout.dos_type==UINT32_C(0x53465302);
    const uint32_t ndc=g->live_audit?scan->anchors[0].block:sfs_survey_index_root(scan);
    if(!ndc)return "SFS links not corroborated: competing or conflicting object index anchors.";
    g->refs[g->used++]=0;
    g->refs[g->used++]=last;
    if(last<=2u || obj>=last-2u || !sfs_survey_claim(g,obj) ||
       !sfs_survey_load(v,g,page,obj,SURVEY_OBJC) || !sfs_survey_root_object(page,g->sfs2?27u:25u))
        return "SFS links not corroborated: invalid root object container.";
    g->declared_free=word(page,(512u-28u)/4u);
    const uint32_t hash=word(page,9),dir=word(page,10),transaction=obj+2u;
    if(!hash || !dir || !sfs_survey_claim(g,transaction))
        return "SFS links not corroborated: overlapping or out-of-range references.";
    if(!read_block(v,transaction,page) || !sfs_survey_header(page,transaction,g->sfs2))
        return "SFS links not corroborated: no clean transaction marker.";
    const uint32_t tx=word(page,0);
    if(tx==sfs_survey_types[SURVEY_TRFA].magic || tx==sfs_survey_types[SURVEY_TRST].magic)
        return "SFS links not corroborated: pending or stored transaction at the anchored marker.";
    if(tx!=sfs_survey_types[SURVEY_TROK].magic)
        return "SFS links not corroborated: no clean transaction marker.";
    if(scan->seen[SURVEY_TRFA])
        return "SFS links not corroborated: unresolved TRFA found outside the clean marker.";
    if(scan->seen[SURVEY_TRST])
        for(unsigned i=12u;i<512u;++i)if(page[i])
            return "SFS links not corroborated: clean marker has unrecognized journal data.";
    const char *why=sfs_survey_read_dirs(v,g,page,dir,hash);
    if(why)return why;
    why=sfs_survey_index(v,g,page,ndc,1u,0,0,obj);
    if(why)return why;
    for(unsigned i=0;i<g->count;++i)if(!g->entries[i].indexed)
        return "SFS links not corroborated: directory and object index disagree.";
    why=sfs_survey_check_hashes(v,g,page);
    if(why)return why;
    /* The live bitmap pass checks these claims and all other data ranges
     * together; the recovery survey has its own corroboration rules. */
    if(g->live_audit)return sfs_survey_check_admin(v,g,scan,page);
    for(uint32_t i=0;i<pages;++i) {
        if(!sfs_survey_load(v,g,page,map+i,SURVEY_BTMP))
            return "SFS links not corroborated: invalid bitmap page.";
        for(unsigned j=0;j<g->used;++j) {
            uint32_t bit=g->refs[j]%SFS_SURVEY_MAP_BITS;
            if(g->refs[j]/SFS_SURVEY_MAP_BITS==i && (page[12u+bit/8u]&(128u>>(bit%8u))))
                return "SFS links not corroborated: bitmap marks linked metadata as free.";
        }
        /* A checksum-valid TRST by itself does not identify a live
         * journal. Only relax the survey with an anchored TROK and when
         * the candidate bitmap independently marks every fragment free.
         * This supplies read-only evidence, never authority to replay. */
        for(unsigned j=0;j<scan->seen[SURVEY_TRST];++j) {
            uint32_t b=scan->trst[j],bit=b%SFS_SURVEY_MAP_BITS;
            if(b/SFS_SURVEY_MAP_BITS!=i)continue;
            if(b<v->layout.reserved || b>=g->last)
                return "SFS links not corroborated: TRST outside the data area.";
            if(!(page[12u+bit/8u]&(128u>>(bit%8u))))
                return "SFS links not corroborated: TRST outside the clean marker is allocated.";
        }
        /* Bitmap pages must themselves be allocated, even across a map boundary. */
        const uint32_t first=i*SFS_SURVEY_MAP_BITS;
        const uint32_t start=map>first?map:first;
        const uint32_t end=map+pages<first+SFS_SURVEY_MAP_BITS?map+pages:first+SFS_SURVEY_MAP_BITS;
        for(uint32_t b=start;b<end;++b) {
            const uint32_t bit=b-first;
            if(page[12u+bit/8u]&(128u>>(bit%8u)))
                return "SFS links not corroborated: bitmap marks its own pages as free.";
        }
    }
    const char *admin_error=sfs_survey_check_admin(v,g,scan,page);
    if(v->stopped || admin_error)return admin_error;
    char line[116];
    if(scan->seen[SURVEY_TRST]) {
        snprintf(line,sizeof(line),"SFS journal: %lu detached TRST candidates in free blocks; not replayed.",
                 (unsigned long)scan->seen[SURVEY_TRST]);
        emit(v,DOLLY_VET_INFO,transaction,line);
    }
    snprintf(line,sizeof(line),"SFS coherent top-level candidate: %lu entries; freshness unknown.",
             (unsigned long)g->directory[0].entries);
    emit(v,DOLLY_VET_INFO,obj,line);
    snprintf(line,sizeof(line),"Linked SFS blocks: directory %lu, hash %lu, index %lu, bitmap %lu-%lu.",
             (unsigned long)dir,(unsigned long)hash,(unsigned long)ndc,
             (unsigned long)map,(unsigned long)(map+pages-1u));
    emit(v,DOLLY_VET_INFO,obj,line);
    snprintf(line,sizeof(line),"SFS link check: %u directory blocks, %u index blocks.",
             g->dir_end-g->dir_first,g->nodes);
    emit(v,DOLLY_VET_INFO,obj,line);
    if(g->dirs>1u) {
        snprintf(line,sizeof(line),"SFS subtree check: %u reachable subdirectories, %u entries below the top level.",
                 g->dirs-1u,g->count-g->directory[0].entries);
        emit(v,DOLLY_VET_INFO,obj,line);
    }
    return NULL;
}

typedef struct SfsSurveyExtent {
    uint32_t first,blocks,next,previous,owner;
} SfsSurveyExtent;

typedef struct SfsExtentSurvey {
    unsigned used,nodes,leaf_level,conflict;
    unsigned char incoming[SFS_SURVEY_BNDC_NODES],visited[SFS_SURVEY_BNDC_NODES];
    unsigned capacity;
    SfsSurveyExtent *items, initial[SFS_SURVEY_EXTENTS];
} SfsExtentSurvey;

static SfsExtentSurvey *sfs_extent_new(void) {
    SfsExtentSurvey *es=calloc(1,sizeof(*es));
    if(es) {
        es->items=es->initial;
        es->capacity=SFS_SURVEY_EXTENTS;
    }
    return es;
}

static void sfs_extent_free(SfsExtentSurvey *es) {
    if(!es)return;
    if(es->items!=es->initial)free(es->items);
    free(es);
}

static unsigned sfs_survey_bndc_find(const SfsSurvey *scan,uint32_t block) {
    unsigned n=0;
    while(n<scan->seen[SURVEY_BNDC] && scan->bndc[n]!=block)++n;
    return n;
}

static int sfs_survey_extent_page(const unsigned char *page,unsigned sfs2,
                                  unsigned *count,unsigned *stride) {
    *count=(unsigned)page[12]*256u+page[13];
    *stride=page[14]?(sfs2?16u:14u):8u;
    return page[14]<=1u && page[15]==*stride &&
           *count<=(512u-16u)/(*stride) && (*count || page[14]);
}

/* The survey has no trusted BNDC root pointer. Require one connected tree
 * over all checksum-valid BNDC candidates; do not select a convenient leaf
 * out of a second, possibly old, tree. */
static const char *sfs_survey_extent_root(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                        SfsExtentSurvey *es,unsigned char *page,unsigned *root) {
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    for(unsigned n=0;n<nodes;++n) {
        unsigned count,stride;
        if(!sfs_survey_load(v,g,page,scan->bndc[n],SURVEY_BNDC) ||
           !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
            return "invalid extent index page";
        if(!page[14])
            for(unsigned i=0;i<count;++i) {
                unsigned child=sfs_survey_bndc_find(scan,word(page+16u+i*stride,1));
                if(child==nodes || ++es->incoming[child]>1u)
                    return "missing or multiply referenced extent index page";
            }
    }
    *root=nodes;
    for(unsigned n=0;n<nodes;++n)if(!es->incoming[n]) {
        if(*root!=nodes)return "competing extent index roots";
        *root=n;
    }
    return *root==nodes?"no unique extent index root":NULL;
}

static const char *sfs_survey_extent_tree(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                      SfsExtentSurvey *es,unsigned char *scratch,unsigned n,unsigned depth,
                      uint32_t lower,uint32_t upper) {
    if(depth>=SFS_SURVEY_LEVELS)return "extent index exceeds depth limit";
    unsigned char *page=scratch+512u*depth;
    unsigned count,stride;
    const uint32_t block=scan?scan->bndc[n]:n;
    if((scan?es->visited[n]:
        (!sfs_survey_claim(g,block) ||
         sfs_survey_admin_slot(g->admin,block)!=1)) ||
       !sfs_survey_load(v,g,page,block,SURVEY_BNDC) ||
       !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
        return scan?"invalid or repeated extent index page":
                    "invalid, repeated or out-of-scope extent index page";
    if(scan)es->visited[n]=1;
    ++es->nodes;
    const unsigned leaf=page[14];
    if(leaf) {
        if((es->leaf_level && es->leaf_level!=depth+1u) || (!count && depth))
            return "inconsistent extent index leaf depth";
        es->leaf_level=depth+1u;
        SfsSurveyExtent *items=sfs_live_grow(g->ws,es->items,es->initial,&es->capacity,
                                          es->used+count,sizeof(*items));
        if(!items)return "extent record limit exceeded";
        es->items=items;
    }
    for(unsigned i=0;i<count;++i) {
        const unsigned char *record=page+16u+i*stride;
        const uint32_t key=word(record,0);
        if(key<lower || key>=upper || (leaf && !key))return "invalid extent index key order";
        if(leaf) {
            uint32_t blocks=g->sfs2?word(record,3):(uint32_t)record[12]*256u+record[13];
            if(!blocks || blocks>g->last-key)return "file extent outside the volume";
            es->items[es->used++]=(SfsSurveyExtent){key,blocks,word(record,1),word(record,2),0};
            lower=key+1u;
        } else {
            const uint32_t end=i+1u<count?word(record+stride,0):upper;
            unsigned child=scan?sfs_survey_bndc_find(scan,word(record,1)):word(record,1);
            if(end<=key || end>upper || (scan && child==scan->seen[SURVEY_BNDC]))
                return "invalid extent index branch";
            const char *why=sfs_survey_extent_tree(v,g,scan,es,scratch,child,depth+1u,key,end);
            if(why)return why;
            lower=end;
        }
    }
    return NULL;
}

static SfsSurveyExtent *sfs_survey_extent_at(SfsExtentSurvey *es,uint32_t block,int exact) {
    unsigned low=0,high=es->used;
    while(low<high) {
        const unsigned at=low+(high-low)/2u;
        if(es->items[at].first==block)return &es->items[at];
        if(es->items[at].first<block)low=at+1u;
        else high=at;
    }
    if(!exact && low && block-es->items[low-1u].first<es->items[low-1u].blocks)
        return &es->items[low-1u];
    return NULL;
}

static int sfs_survey_data_hits(const SfsSurveyExtent *e,uint32_t block) {
    return block>=e->first && block-e->first<e->blocks;
}

static const char *sfs_survey_extent_owners(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,
                                         unsigned *files) {
    char line[116];
    for(unsigned i=0;i<es->used;++i) {
        SfsSurveyExtent *head=&es->items[i];
        if(!(head->previous&SFS_SURVEY_FIRST_EXTENT))continue;
        const uint32_t id=head->previous&~SFS_SURVEY_FIRST_EXTENT;
        if(id<=1u)return "invalid extent owner ID";
        for(unsigned j=0;j<i;++j)if(es->items[j].previous==head->previous) {
            SfsSurveyEntry *entry=sfs_survey_entry(g,id);
            if(entry)entry->conflict=1;
            return "multiple extent chains for one object ID";
        }
        uint32_t previous=head->previous;
        uint64_t blocks=0;
        for(SfsSurveyExtent *e=head;;) {
            if(e->owner || e->previous!=previous) {
                SfsSurveyEntry *first=sfs_survey_entry(g,id),*other=sfs_survey_entry(g,e->owner);
                if(first)first->conflict=1;
                if(other)other->conflict=1;
                snprintf(line,sizeof(line),"SFS extent conflict: block %lu is claimed by incompatible chains.",
                         (unsigned long)e->first);
                emit(v,DOLLY_VET_INFO,e->first,line);
                return "extent chain ownership conflict";
            }
            e->owner=id;
            blocks+=e->blocks;
            if(!e->next)break;
            previous=e->first;
            e=sfs_survey_extent_at(es,e->next,1);
            if(!e) {
                SfsSurveyEntry *entry=sfs_survey_entry(g,id);
                if(entry)entry->conflict=1;
                return "extent chain refers to a missing block range";
            }
        }
        SfsSurveyEntry *entry=sfs_survey_entry(g,id);
        if(entry && (!entry->regular || entry->file_key!=head->first || blocks!=entry->file_blocks)) {
            entry->conflict=1;
            snprintf(line,sizeof(line),"SFS extent conflict: chain at %lu disagrees with object %lu.",
                     (unsigned long)head->first,(unsigned long)id);
            emit(v,DOLLY_VET_INFO,head->first,line);
            return "object record and extent chain disagree";
        }
    }
    for(unsigned i=0;i<es->used;++i)if(!es->items[i].owner)return "extent range has no linked owner";
    for(unsigned i=0;i<g->count;++i)if(g->entries[i].regular) {
        SfsSurveyEntry *entry=&g->entries[i];
        if(entry->file_key || entry->file_blocks) {
            SfsSurveyExtent *e=sfs_survey_extent_at(es,entry->file_key,0);
            if(e && e->owner!=entry->id) {
                entry->conflict=1; /* the existing owner is not itself contradicted */
                snprintf(line,sizeof(line),"SFS extent conflict: object %lu points to blocks of object %lu.",
                         (unsigned long)entry->id,(unsigned long)e->owner);
                emit(v,DOLLY_VET_INFO,e->first,line);
                return "file points to another object's extent chain";
            }
            if(!e || e->first!=entry->file_key || e->previous!=(entry->id|SFS_SURVEY_FIRST_EXTENT)) {
                entry->conflict=1;
                return "file has no matching extent chain";
            }
        }
        ++*files;
    }
    return NULL;
}

static const char *sfs_survey_extent_bounds(Vet *v,SfsSurveyGraph *g,
                                      SfsExtentSurvey *es,unsigned char *page) {
    uint32_t max_end=0;
    char line[116];
    /* Every checked extent is sorted by start key, including those whose
     * owner is not a top-level object. Compare all of them for overlap. */
    for(unsigned i=0;i<es->used;++i) {
        const SfsSurveyExtent *e=&es->items[i];
        const uint32_t end=e->first+e->blocks;
        if(e->first<max_end) {
            es->conflict=1;
            const uint32_t common_end=end<max_end?end:max_end;
            snprintf(line,sizeof(line),"SFS extent conflict: overlapping data blocks %lu-%lu.",
                     (unsigned long)e->first,(unsigned long)(common_end-1u));
            emit(v,DOLLY_VET_INFO,e->first,line);
            return "indexed data ranges overlap";
        }
        max_end=end;
        if(e->first<g->map+g->pages && end>g->map) {
            es->conflict=1;
            return "file extent overlaps bitmap metadata";
        }
        for(unsigned j=0;j<g->used;++j)
            if(sfs_survey_data_hits(e,g->refs[j])) {
                es->conflict=1;
                return "file extent overlaps linked metadata";
            }
        if(g->admin)
            for(unsigned j=0;j<g->admin->used;++j) {
                const uint32_t base=g->admin->region[j].base;
                if(e->first<base+SFS_SURVEY_ADMIN_SLOTS && end>base) {
                    es->conflict=1;
                    return "file extent overlaps a reserved administrative area";
                }
            }
    }
    if(g->live_audit)return NULL; /* The live audit compares the whole bitmap below. */
    uint32_t cached=UINT32_MAX;
    for(unsigned i=0;i<es->used;++i) {
        const SfsSurveyExtent *e=&es->items[i];
        for(uint32_t pos=e->first,end=pos+e->blocks;pos<end;) {
            const uint32_t index=pos/SFS_SURVEY_MAP_BITS;
            if(index!=cached) {
                if(!sfs_survey_load(v,g,page,g->map+index,SURVEY_BTMP))return "invalid extent bitmap page";
                cached=index;
            }
            const uint32_t base=index*SFS_SURVEY_MAP_BITS;
            const uint32_t limit=end-base<SFS_SURVEY_MAP_BITS?end-base:SFS_SURVEY_MAP_BITS;
            for(uint32_t bit=pos-base;bit<limit;) {
                unsigned char byte=page[12u+bit/8u];
                if(!(bit%8u) && limit-bit>=8u && !byte)bit+=8u;
                else {
                    if(byte&(128u>>(bit%8u))) {
                        es->conflict=1;
                        snprintf(line,sizeof(line),"SFS extent conflict: bitmap marks data block %lu as free.",
                                 (unsigned long)(base+bit));
                        emit(v,DOLLY_VET_INFO,base+bit,line);
                        return "bitmap marks indexed file data as free";
                    }
                    ++bit;
                }
            }
            pos=base+limit;
        }
    }
    return NULL;
}

static const char *sfs_live_extent_owners(SfsSurveyGraph *,SfsExtentSurvey *,unsigned *);

static const char *sfs_survey_data(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                 SfsExtentSurvey *es,unsigned char *page,unsigned *files,uint32_t anchor,int strict) {
    unsigned root;
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    if(anchor) {
        root=sfs_survey_bndc_find(scan,anchor);
        if(root==nodes)return "surviving root points to a missing extent index";
    } else {
        const char *why=sfs_survey_extent_root(v,g,scan,es,page,&root);
        if(why)return why;
    }
    const char *why=sfs_survey_extent_tree(v,g,scan,es,page,root,0,0,g->last);
    if(why)return why;
    if(!anchor && es->nodes!=nodes)return "detached or cyclic extent index pages";
    for(unsigned n=0;n<nodes;++n) {
        if(!es->visited[n]) {
            if(!g->admin || sfs_survey_admin_slot(g->admin,scan->bndc[n])!=0)
                return "detached extent page is not in a verified free administrative slot";
            continue;
        }
        const uint32_t block=scan->bndc[n],index=block/SFS_SURVEY_MAP_BITS;
        const uint32_t bit=block%SFS_SURVEY_MAP_BITS;
        if(block>=g->last || !sfs_survey_claim(g,block))
            return "extent index overlaps known metadata";
        if(g->admin && sfs_survey_admin_slot(g->admin,block)!=1)
            return "administrative allocation contradicts the extent index";
        if(!sfs_survey_load(v,g,page,g->map+index,SURVEY_BTMP) ||
           (page[12u+bit/8u]&(128u>>(bit%8u))))
            return "extent index allocation not corroborated";
    }
    why=sfs_survey_extent_bounds(v,g,es,page);
    if(why)return why;
    return strict?sfs_live_extent_owners(g,es,files):sfs_survey_extent_owners(v,g,es,files);
}

static SfsExtentSurvey *sfs_survey_check_data(Vet *v,SfsSurveyGraph *g,const SfsSurvey *scan,
                                               unsigned char *page,uint32_t anchor,int strict) {
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    if(!nodes || nodes>SFS_SURVEY_BNDC_NODES) {
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,nodes?
             "SFS data ranges not corroborated: too many extent index candidates.":
             "SFS data ranges not corroborated: no extent index candidate.");
        return NULL;
    }
    SfsExtentSurvey *es=sfs_extent_new();
    if(!es) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to check SFS data ranges.");
        return NULL;
    }
    unsigned files=0;
    const unsigned graph_blocks=g->used;
    const char *why=sfs_survey_data(v,g,scan,es,page,&files,anchor,strict);
    char line[116];
    if(!v->stopped) {
        if(why)snprintf(line,sizeof(line),strict?"SFS linked export withheld: %s.":
                        "SFS data ranges not corroborated: %s.",why);
        else snprintf(line,sizeof(line),g->dirs>1u?
            "SFS data ranges: %u files checked across reachable directories; no conflicts found.":
            "SFS data ranges: %u top-level files checked; no conflicts found.",files);
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        if(!strict && why && es->conflict) {
            snprintf(line,sizeof(line),"SFS [Conflict] Allocation: %s; file ownership not assigned.",why);
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        }
    }
    if(!why && !v->stopped) {
        if(anchor)emit(v,DOLLY_VET_INFO,anchor,
            "SFS: surviving root, directory, extent tree and allocation agree.");
        return es;
    }
    g->used=graph_blocks; /* Do not treat uncorroborated index pages as linked metadata. */
    sfs_extent_free(es);
    return NULL;
}

/* Build the entire path from the checked parent graph, not from stale
 * parent IDs. The buffer shares the survey's now-unused batch workspace. */
static const char *sfs_survey_path(SfsSurveyGraph *g,const SfsSurveyEntry *entry,
                                  char *dst,size_t cap) {
    if(g->names_incomplete)return NULL;
    size_t pos=cap-1u;
    dst[pos]=0;
    for(unsigned depth=0;entry && depth<=SFS_SURVEY_DIR_DEPTH;++depth) {
        if(entry->path_ambiguous || !entry->name_len || entry->name_len>=pos)return NULL;
        pos-=entry->name_len;
        memcpy(dst+pos,g->names+entry->name_at,entry->name_len);
        dst[--pos]='/';
        if(entry->parent==1u)return dst+pos;
        entry=sfs_survey_entry(g,entry->parent);
        if(!entry || !entry->directory)return NULL;
    }
    return NULL;
}

static int sfs_survey_report_name(Vet *v,uint32_t block,const char *prefix,
                                  const char *name,size_t n,unsigned *budget) {
    const size_t chunks=(n+SFS_SURVEY_PATH_CHUNK-1u)/SFS_SURVEY_PATH_CHUNK;
    if(chunks>*budget)return 0;
    for(size_t at=0;at<n;at+=SFS_SURVEY_PATH_CHUNK) {
        const size_t count=n-at<SFS_SURVEY_PATH_CHUNK?n-at:SFS_SURVEY_PATH_CHUNK;
        char line[116];
        snprintf(line,sizeof(line),"%s%.*s",at?"SFS [More] ":prefix,(int)count,name+at);
        emit(v,DOLLY_VET_INFO,block,line);
        --*budget;
    }
    return 1;
}

/* A discarded directory record names the first data block, not a
 * contiguous run. Its byte size and object ID cannot recover a lost
 * extent chain. Compare only that one address with the candidate map.
 * Never read content, infer survival from a free bit, or reuse a chain
 * just because the current object ID matches the old one. */
static void sfs_survey_historical_start(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,
             const unsigned char *record,unsigned char *map,uint32_t *cached,uint32_t container) {
    const uint32_t first=word(record,3),id=word(record,1);
    const uint64_t size=sfs_survey_file_bytes(record,g->sfs2);
    char line[96];
    if(!first || !size) {
        emit(v,DOLLY_VET_INFO,container,first || size?
            "SFS [Historical data] Start or size inconsistent; allocation unknown.":
            "SFS [Historical data] Empty file record; no data block indicated.");
        return;
    }
    const char *state=NULL;
    if(first>=g->last)state="outside the usable data range.";
    else if((first>=g->map && first-g->map<g->pages) || sfs_survey_claimed(g,first) ||
           (g->admin && sfs_survey_admin_slot(g->admin,first)>=0))
        state="reserved for metadata.";
    else {
        const uint32_t index=first/SFS_SURVEY_MAP_BITS,bit=first%SFS_SURVEY_MAP_BITS;
        if(index!=*cached) {
            *cached=UINT32_MAX;
            if(sfs_survey_load(v,g,map,g->map+index,SURVEY_BTMP))*cached=index;
        }
        if(v->stopped)return;
        if(index!=*cached)state="allocation unknown.";
        else if(map[12u+bit/8u]&(128u>>(bit%8u)))state="bitmap says free; old contents unknown.";
        else {
            SfsSurveyExtent *extent=es?sfs_survey_extent_at(es,first,0):NULL;
            SfsSurveyEntry *owner=extent?sfs_survey_entry(g,extent->owner):NULL;
            if(owner && owner->regular && owner->id!=id) {
                snprintf(line,sizeof(line),"SFS [Historical data] Start %lu: claimed by linked file ID %lu.",
                         (unsigned long)first,(unsigned long)owner->id);
                emit(v,DOLLY_VET_INFO,container,line);
                return;
            }
            state=extent && extent->owner==id?
                "same object ID; continuity not proven.":
                "bitmap says allocated; owner not corroborated.";
        }
    }
    snprintf(line,sizeof(line),"SFS [Historical data] Start %lu: %s",(unsigned long)first,state);
    emit(v,DOLLY_VET_INFO,container,line);
}

/* Independently collect detached leaves from free administrative slots.
 * The live extent check above still sees all competing BNDC pages. A
 * historical leaf must not be referenced by any surviving BNDC branch. */
static SfsExtentSurvey *sfs_survey_old_leaves(Vet *v,SfsSurveyGraph *g,
                                      const SfsSurvey *scan,unsigned char *page) {
    const unsigned nodes=scan->seen[SURVEY_BNDC];
    if(!g->historical_count || !g->admin || !nodes || nodes>SFS_SURVEY_BNDC_NODES)
        return NULL;
    unsigned char referenced[SFS_SURVEY_BNDC_NODES]={0};
    unsigned char free_leaf[SFS_SURVEY_BNDC_NODES]={0};
    for(unsigned n=0;n<nodes;++n) {
        unsigned count,stride;
        const uint32_t block=scan->bndc[n];
        if(!sfs_survey_load(v,g,page,block,SURVEY_BNDC) ||
           !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
            return NULL;
        if(page[14]) {
            if(count && !sfs_survey_claimed(g,block) &&
               sfs_survey_admin_slot(g->admin,block)==0)free_leaf[n]=1;
        } else {
            for(unsigned i=0;i<count;++i) {
                unsigned child=sfs_survey_bndc_find(scan,word(page+16u+i*stride,1));
                if(child<nodes)referenced[child]=1;
            }
        }
    }
    SfsExtentSurvey *old=NULL;
    for(unsigned n=0;n<nodes;++n) {
        if(!free_leaf[n] || referenced[n])continue;
        unsigned count,stride;
        if(!sfs_survey_load(v,g,page,scan->bndc[n],SURVEY_BNDC) || !page[14] ||
           !sfs_survey_extent_page(page,g->sfs2,&count,&stride))goto unavailable;
        if(!old) {
            old=sfs_extent_new();
            if(!old)goto unavailable;
        }
        if(count>SFS_SURVEY_EXTENTS-old->used)goto unavailable;
        uint32_t end=1u;
        for(unsigned j=0;j<count;++j) {
            const unsigned char *r=page+16u+j*stride;
            const uint32_t key=word(r,0);
            const uint32_t blocks=g->sfs2?word(r,3):(uint32_t)r[12]*256u+r[13];
            if(key<end || key>=g->last || !blocks || blocks>g->last-key)goto unavailable;
            end=key+blocks;
            old->items[old->used++]=(SfsSurveyExtent){key,blocks,word(r,1),word(r,2),0};
        }
    }
    return old;
unavailable:
    sfs_extent_free(old);
    return NULL;
}

static int sfs_survey_old_hits_metadata(const SfsSurveyGraph *g,const SfsSurveyExtent *e) {
    const uint32_t end=e->first+e->blocks;
    if(e->first<g->map+g->pages && end>g->map)return 1;
    for(unsigned i=0;i<g->used;++i)
        if(sfs_survey_data_hits(e,g->refs[i]))return 1;
    for(unsigned i=0;i<g->admin->used;++i) {
        const uint32_t base=g->admin->region[i].base;
        if(e->first<base+SFS_SURVEY_ADMIN_SLOTS && end>base)return 1;
    }
    return 0;
}

typedef struct SfsOverlap {
    uint32_t first,last,owner;
} SfsOverlap;

typedef struct SfsOverlapReport {
    char *path;
    size_t capacity;
    unsigned rows,omitted;
} SfsOverlapReport;

static void sfs_survey_overlap_line(Vet *v,SfsSurveyGraph *g,uint32_t container,
                                    const SfsOverlap *range,SfsOverlapReport *report) {
    if(!report->rows) {report->omitted=1;return;}
    const SfsSurveyEntry *entry=sfs_survey_entry(g,range->owner);
    const char *path=sfs_survey_path(g,entry,report->path,report->capacity);
    char prefix[40];
    snprintf(prefix,sizeof(prefix),"SFS [Overlap] %lu-%lu: ",
             (unsigned long)range->first,(unsigned long)range->last);
    if(path && sfs_survey_report_name(v,container,prefix,path,strlen(path),&report->rows))return;
    if(path)report->omitted=1;
    char fallback[68];
    snprintf(fallback,sizeof(fallback),"object ID %lu; path %s.",
             (unsigned long)range->owner,path?"omitted":"unavailable");
    (void)sfs_survey_report_name(v,container,prefix,fallback,strlen(fallback),&report->rows);
}

/* Up to 128 supplemental bitmap reads for the entire manifest. Any
 * unreadable or budget-limited span is counted as unknown, never free. */
static unsigned sfs_survey_old_allocation(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                     SfsExtentSurvey *live,uint32_t id,
                     const unsigned char *visited,unsigned char *map,uint32_t *cached,
                     unsigned *reads,uint32_t container,SfsOverlapReport *report) {
    SfsOverlap ranges[SFS_SURVEY_OVERLAPS_PER_FILE];
    unsigned ranges_used=0;
    uint32_t available=0,allocated=0,unknown=0,different=0,same=0;
    for(unsigned n=0;n<old->used && !v->stopped;++n) {
        if(!visited[n])continue;
        const SfsSurveyExtent *e=&old->items[n];
        uint32_t owner_end=0,owner_id=0;
        unsigned next_live=0;
        for(uint32_t pos=e->first,end=pos+e->blocks;pos<end && !v->stopped;) {
            const uint32_t index=pos/SFS_SURVEY_MAP_BITS;
            uint32_t bit=pos%SFS_SURVEY_MAP_BITS;
            uint32_t span=SFS_SURVEY_MAP_BITS-bit;
            if(span>end-pos)span=end-pos;
            if(index!=*cached && *reads) {
                --*reads;
                *cached=UINT32_MAX;
                if(sfs_survey_load(v,g,map,g->map+index,SURVEY_BTMP))*cached=index;
            }
            if(index!=*cached)unknown+=span;
            else {
                const uint32_t until=bit+span;
                for(;bit<until;++bit)
                    if(map[12u+bit/8u]&(128u>>(bit%8u)))++available;
                    else {
                        ++allocated;
                        if(live) {
                            const uint32_t block=index*SFS_SURVEY_MAP_BITS+bit;
                            if(block>=owner_end) {
                                owner_id=0;
                                while(next_live<live->used &&
                                      live->items[next_live].first+live->items[next_live].blocks<=block)
                                    ++next_live;
                                if(next_live==live->used)owner_end=g->last;
                                else {
                                    const SfsSurveyExtent *extent=&live->items[next_live];
                                    if(block<extent->first)owner_end=extent->first;
                                    else {
                                        owner_end=extent->first+extent->blocks;
                                        const SfsSurveyEntry *owner=sfs_survey_entry(g,extent->owner);
                                        if(owner && owner->regular && !owner->conflict)owner_id=owner->id;
                                    }
                                }
                            }
                            if(owner_id) {
                                if(owner_id!=id)++different;
                                else ++same;
                                if(ranges_used && ranges[ranges_used-1u].owner==owner_id &&
                                   ranges[ranges_used-1u].last+1u==block)
                                    ranges[ranges_used-1u].last=block;
                                else if(ranges_used<SFS_SURVEY_OVERLAPS_PER_FILE)
                                    ranges[ranges_used++]=(SfsOverlap){block,block,owner_id};
                                else report->omitted=1;
                            }
                        }
                    }
            }
            pos+=span;
        }
    }
    if(!v->stopped) {
        char line[116];
        if(live)
            snprintf(line,sizeof(line),
                "SFS [Historical allocation] free=%lu, allocated=%lu, unknown=%lu; see ownership below.",
                (unsigned long)available,(unsigned long)allocated,(unsigned long)unknown);
        else
            snprintf(line,sizeof(line),
                "SFS [Historical allocation] free=%lu, allocated=%lu, unknown=%lu; owners unverified.",
                (unsigned long)available,(unsigned long)allocated,(unsigned long)unknown);
        emit(v,DOLLY_VET_INFO,container,line);
        if(live) {
            snprintf(line,sizeof(line),"SFS [Historical owners] different ID=%lu, same ID=%lu, unresolved=%lu.",
                     (unsigned long)different,(unsigned long)same,(unsigned long)(allocated-different-same));
            emit(v,DOLLY_VET_INFO,container,line);
            if(same)emit(v,DOLLY_VET_INFO,container,"SFS: same object ID does not prove continuity.");
            for(unsigned i=0;i<ranges_used;++i)sfs_survey_overlap_line(v,g,container,&ranges[i],report);
            return same?3u:2u;
        }
        return 1;
    }
    return 0;
}

typedef enum SfsChainState { CHAIN_ABSENT, CHAIN_COMPLETE, CHAIN_PARTIAL, CHAIN_REJECTED } SfsChainState;
typedef struct SfsChainTrace {
    unsigned runs;
    uint32_t blocks,expected;
    unsigned char visited[SFS_SURVEY_EXTENTS],order[SFS_SURVEY_EXTENTS];
} SfsChainTrace;

/* Never extend a missing run using the file size or borrow from a live tree. */
static SfsChainState sfs_survey_old_trace(SfsSurveyGraph *g,const SfsExtentSurvey *old,
                                     const unsigned char *record,SfsChainTrace *trace) {
    if(!old)return CHAIN_ABSENT;
    uint32_t key=word(record,3);
    const uint32_t id=word(record,1);
    const uint64_t size=sfs_survey_file_bytes(record,g->sfs2);
    const uint64_t expected=(size+511u)/512u;
    trace->expected=(uint32_t)expected;
    if(!key || key>=g->last || !expected || expected>=g->last ||
       id>=SFS_SURVEY_FIRST_EXTENT)return CHAIN_ABSENT;
    const uint32_t tag=id|SFS_SURVEY_FIRST_EXTENT;
    unsigned heads=0;
    for(unsigned i=0;i<old->used;++i) {
        if(old->items[i].previous==tag)++heads;
    }
    uint32_t previous=tag;
    SfsChainState outcome=CHAIN_COMPLETE;
    while(key) {
        unsigned n=old->used,matches=0,matching_heads=0,incoming=0;
        for(unsigned i=0;i<old->used;++i) {
            if(old->items[i].first==key) {
                n=i;
                ++matches;
                if(old->items[i].previous==tag)++matching_heads;
            }
            if(old->items[i].next==key)++incoming;
        }
        if(!trace->runs && !matching_heads)return CHAIN_ABSENT;
        if(incoming!=(trace->runs?1u:0u)) {
            outcome=CHAIN_REJECTED;
            break;
        }
        if(!matches) {
            const SfsSurveyExtent missing={key,1u,0,0,0};
            outcome=trace->blocks<expected && !sfs_survey_old_hits_metadata(g,&missing)?
                CHAIN_PARTIAL:CHAIN_REJECTED;
            break;
        }
        const SfsSurveyExtent *e=&old->items[n];
        if(heads!=1u || matches!=1u || trace->visited[n] || e->previous!=previous ||
           e->blocks>expected-trace->blocks || sfs_survey_old_hits_metadata(g,e) ||
           e->next>=g->last) {
            outcome=CHAIN_REJECTED;
            break;
        }
        /* A competing record anywhere inside this run is also ambiguous. */
        for(unsigned i=0;i<old->used;++i)
            if(i!=n && old->items[i].first<e->first+e->blocks &&
               e->first<old->items[i].first+old->items[i].blocks) {
                outcome=CHAIN_REJECTED;
                break;
            }
        if(outcome==CHAIN_REJECTED)break;
        trace->visited[n]=1;
        trace->order[trace->runs++]=(unsigned char)n;
        trace->blocks+=e->blocks;
        previous=key;
        key=e->next;
    }
    if(outcome==CHAIN_COMPLETE && trace->blocks!=expected)outcome=CHAIN_REJECTED;
    return outcome;
}

static unsigned sfs_survey_old_chain(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                                     SfsExtentSurvey *live,
                                     const unsigned char *record,uint32_t container,
                                     unsigned char *map,uint32_t *cached,unsigned *reads,
                                     unsigned budget,SfsOverlapReport *report) {
    SfsChainTrace trace={0};
    const SfsChainState outcome=sfs_survey_old_trace(g,old,record,&trace);
    if(outcome==CHAIN_ABSENT)return 0;
    char line[116];
    if(outcome==CHAIN_REJECTED)
        snprintf(line,sizeof(line),"SFS [Historical chain] Rejected: conflicting or inconsistent extents.");
    else
        snprintf(line,sizeof(line),"SFS [Historical chain] %s: runs=%u, blocks=%lu/%lu; contents unknown.",
                 outcome==CHAIN_COMPLETE?"complete":"partial (missing link)",trace.runs,
                 (unsigned long)trace.blocks,(unsigned long)trace.expected);
    emit(v,DOLLY_VET_INFO,container,line);
    const unsigned lines=live?4u:2u;
    if(outcome!=CHAIN_REJECTED && budget>=lines) {
        return 1u+sfs_survey_old_allocation(v,g,old,live,word(record,1),trace.visited,map,cached,reads,container,report);
    }
    return 1;
}

static void sfs_survey_manifest(Vet *v,SfsSurveyGraph *g,unsigned char *page,SfsExtentSurvey *es,
                                 const SfsExtentSurvey *old,int anchored) {
    unsigned budget=SFS_SURVEY_REPORT_LINES,reported=0,omitted=0,historical=0,map_reads=128;
    char *path=(char *)page+512u;
    const size_t path_cap=512u*(SFS_SURVEY_BATCH-1u);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "SFS entry report: links and allocation are evidence, not proof of freshness.");
    /* Show attributed conflicts before spending the budget on entries. */
    for(unsigned pass=0;pass<2u;++pass)
        for(unsigned i=0;i<g->count;++i) {
            const SfsSurveyEntry *entry=&g->entries[i];
            if((!entry->regular && !entry->directory && !entry->conflict) ||
               ((pass==0u)!=(entry->conflict!=0)))continue;
            if(reported==SFS_SURVEY_REPORT_ENTRIES || !budget) {
                ++omitted;
                continue;
            }
            const char *prefix=entry->conflict?"SFS [Conflict] ":
                (entry->directory || es)?"SFS [Linked] ":"SFS [Links only] ";
            const char *name=sfs_survey_path(g,entry,path,path_cap);
            char unavailable[72];
            if(!name) {
                snprintf(unavailable,sizeof(unavailable),"object %lu; full path unavailable.",
                         (unsigned long)entry->id);
                name=unavailable;
            }
            if(sfs_survey_report_name(v,entry->owner,prefix,name,strlen(name),&budget))++reported;
            else ++omitted;
        }

    if(anchored && es && old)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "SFS overlap ranges are inclusive and relative to the partition start.");
    /* Read names from a few validated, free containers for evidence only.
     * Their recorded parent IDs are not resolved against the live graph. */
    const unsigned name_offset=g->sfs2?27u:25u;
    unsigned char *map=page+512u;
    /* Keep the old object and bitmap intact while building a live path. */
    SfsOverlapReport overlap={(char *)page+1024u,512u*(SFS_SURVEY_BATCH-2u),
                               SFS_SURVEY_OVERLAP_ROWS,0};
    uint32_t cached=UINT32_MAX;
    for(unsigned i=0;i<g->historical_count && !v->stopped;++i) {
        const uint32_t block=g->historical[i];
        if(historical==SFS_SURVEY_HISTORICAL_ENTRIES || !budget)break;
        if(!sfs_survey_load(v,g,page,block,SURVEY_OBJC))continue;
        for(size_t at=24u;at+8u<=512u && historical<SFS_SURVEY_HISTORICAL_ENTRIES && !v->stopped;) {
            uint32_t id=word(page+at,1);
            if(!id)break;
            const size_t length=sfs_survey_record(page+at,512u-at,name_offset);
            if(!length)break;
            const unsigned char *name=page+at+name_offset;
            size_t n=strlen((const char *)name);
            if(id>1u && sfs_survey_plain_name(name,n)) {
                const int regular=!(page[at+name_offset-1u]&224u);
                /* Keep the name and its evidence together when the report
                 * is close to the line limit. */
                const size_t chunks=(n+SFS_SURVEY_PATH_CHUNK-1u)/SFS_SURVEY_PATH_CHUNK;
                if(chunks+(regular?1u:0u)>budget ||
                   !sfs_survey_report_name(v,block,"SFS [Historical] ",(const char *)name,n,
                                            &budget)) {
                    ++omitted;
                    break;
                }
                ++historical;
                if(regular) {
                    if(budget) {
                        sfs_survey_historical_start(v,g,es,page+at,map,&cached,block);
                        --budget;
                        if(!v->stopped && budget)
                            budget-=sfs_survey_old_chain(v,g,old,anchored?es:NULL,page+at,block,
                                                       map,&cached,&map_reads,budget,&overlap);
                    } else ++omitted;
                }
            }
            at+=length;
        }
    }
    if(v->stopped)return;
    if(overlap.omitted)
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"SFS overlap details limited; totals still include unlisted ranges.");
    if(historical)
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Historical: extent records are clues; old paths and file contents unverified.");
    if(omitted || historical==SFS_SURVEY_HISTORICAL_ENTRIES || !budget)
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"SFS entry report limited; additional names or paths may be omitted.");
}

static void sfs_survey_export_plan(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                                   unsigned char *page,SfsExportPlan *p) {
    const uint32_t container=p->request->container;
    const char *name=p->request->name;
    const size_t name_len=strlen(name);
    unsigned found=0;
    for(unsigned i=0;i<g->historical_count;++i)
        if(g->historical[i]==container)found=1;
    if(!found || !old || !sfs_survey_load(v,g,page,container,SURVEY_OBJC))return;
    const unsigned name_offset=g->sfs2?27u:25u;
    const unsigned char *match=NULL;
    for(size_t at=24u;at+8u<=512u;) {
        const unsigned char *record=page+at;
        if(!word(record,1))break;
        const size_t length=sfs_survey_record(record,512u-at,name_offset);
        if(!length)return;
        const unsigned char *found_name=record+name_offset;
        if(strlen((const char *)found_name)==name_len &&
           sfs_survey_same_name(found_name,(const unsigned char *)name,name_len)) {
            if(match || strcmp((const char *)record+name_offset,name) ||
               word(record,1)<=1u || (record[name_offset-1u]&224u))return;
            match=record;
        }
        at+=length;
    }
    if(!match || !sfs_survey_plain_name((const unsigned char *)name,strlen(name)))return;
    SfsChainTrace trace={0};
    if(sfs_survey_old_trace(g,old,match,&trace)!=CHAIN_COMPLETE)return;
    for(unsigned i=0;i<trace.runs;++i) {
        const SfsSurveyExtent *e=&old->items[trace.order[i]];
        /* Do not export a range crossing detached journal or extent metadata. */
        const SfsSurvey *scan=g->scan;
        for(unsigned j=0;j<scan->seen[SURVEY_BNDC];++j)
            if(sfs_survey_data_hits(e,scan->bndc[j]))return;
        for(unsigned j=0;j<scan->seen[SURVEY_TRST];++j)
            if(sfs_survey_data_hits(e,scan->trst[j]))return;
        p->range[i].first=e->first;
        p->range[i].blocks=e->blocks;
    }
    p->layout=v->layout;
    p->bitmap=g->map;
    p->size=sfs_survey_file_bytes(match,g->sfs2);
    p->evidence=DOLLY_VET_SFS_HISTORICAL;
    p->runs=trace.runs;
}

#include "dolly_vet_sfs_export_check.inc"

/* A linked rootless export needs the independently corroborated tree,
 * ADMC, bitmap and extent index. An allocated bit alone never qualifies.
 * Re-read the exact entry to preserve the byte size, including a partial
 * last sector, and never reconstruct a destination path from disk names. */
static void sfs_linked_export_plan(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,
                                    unsigned char *page,SfsExportPlan *p) {
    const char *name=p->request->name;
    const size_t n=strlen(name);
    if(!es || !n || n>DOLLY_VET_SFS_NAME_MAX)return;
    const SfsSurveyEntry *entry=NULL;
    for(unsigned i=0;i<g->count;++i) {
        const SfsSurveyEntry *e=&g->entries[i];
        if(e->owner==p->request->container && e->name_len==n &&
           !memcmp(g->names+e->name_at,name,n)) {
            if(entry)return;
            entry=e;
        }
    }
    if(!entry || !entry->regular || !entry->file_key || entry->conflict ||
       !sfs_survey_path(g,entry,(char *)page+512u,512u*(SFS_SURVEY_BATCH-1u)) ||
       !sfs_survey_load(v,g,page,entry->owner,SURVEY_OBJC) ||
       word(page,3)!=entry->parent)return;
    const unsigned no=g->sfs2?27u:25u;
    uint64_t size=0;
    for(size_t at=24u;at+8u<=512u;) {
        const unsigned char *record=page+at;
        const uint32_t id=word(record,1);
        if(!id)break;
        const size_t len=sfs_survey_record(record,512u-at,no);
        if(!len)return;
        if(id==entry->id) {
            if((record[no-1u]&224u) || word(record,3)!=entry->file_key ||
               strcmp((const char *)record+no,name))return;
            size=sfs_survey_file_bytes(record,g->sfs2);
            break;
        }
        at+=len;
    }
    if(!size || (size+511u)/512u!=entry->file_blocks)return;
    uint32_t start=entry->file_key;
    uint64_t blocks=0;
    unsigned nr=0;
    while(start) {
        if(nr>=SFS_SURVEY_EXTENTS || !poll(v))return;
        const SfsSurveyExtent *e=sfs_survey_extent_at(es,start,1);
        if(!e || e->owner!=entry->id || !e->blocks)return;
        p->range[nr].first=e->first;
        p->range[nr++].blocks=e->blocks;
        blocks+=e->blocks;
        start=e->next;
    }
    if(blocks!=entry->file_blocks)return;
    p->layout=v->layout;
    p->bitmap=g->map;
    p->size=size;
    p->evidence=DOLLY_VET_SFS_LINKED;
    p->runs=nr;
}

static void sfs_catalog_append(Vet *v,const SfsExportPlan *plan) {
    DollyVetSfsCatalog *list=v->sfs_catalog;
    if(!plan->runs || list->count>=DOLLY_VET_SFS_CATALOG_MAX ||
       !sfs_export_allocation_matches(v,plan))return;
    DollyVetSfsCandidate *row=&list->items[list->count++];
    row->partition=v->partition_number;
    row->container=plan->request->container;
    row->snapshot=v->sfs_snapshot;
    row->size=plan->size;
    row->evidence=plan->evidence;
    memcpy(row->name,plan->request->name,strlen(plan->request->name)+1u);
}

static void sfs_survey_catalog(Vet *v,SfsSurveyGraph *g,const SfsExtentSurvey *old,
                               SfsExtentSurvey *linked,unsigned char *page) {
    DollyVetSfsCatalog *list=v->sfs_catalog;
    if((!old && !linked) || !v->partition_number || v->incomplete)return;
    SfsExportPlan *plan=calloc(1,sizeof(*plan));
    if(!plan)return;
    const unsigned name_offset=g->sfs2?27u:25u;
    /* Bound lookups even when several old containers are mostly stale. */
    unsigned attempts=0;
    for(unsigned i=0;old && i<g->historical_count && !v->stopped && !v->incomplete;++i) {
        const uint32_t block=g->historical[i];
        if(!sfs_survey_load(v,g,page,block,SURVEY_OBJC))break;
        for(size_t at=24u;at+8u<=512u && !v->stopped && !v->incomplete;) {
            const unsigned char *record=page+at;
            if(!word(record,1))break;
            const size_t length=sfs_survey_record(record,512u-at,name_offset);
            if(!length)break;
            const char *name=(const char *)record+name_offset;
            const size_t n=strlen(name);
            if(word(record,1)>1u && !(record[name_offset-1u]&224u) && n<=DOLLY_VET_SFS_NAME_MAX &&
               sfs_survey_plain_name((const unsigned char *)name,n)) {
                if(list->count==DOLLY_VET_SFS_CATALOG_MAX || attempts++==48u)goto done;
                const DollyVetSfsExportRequest request={v->partition_number,block,name};
                plan->runs=0;plan->request=&request;
                sfs_survey_export_plan(v,g,old,page+512u,plan);
                sfs_catalog_append(v,plan);
            }
            at+=length;
        }
    }
    for(unsigned i=0;linked && i<g->count && !v->stopped && !v->incomplete;++i) {
        const SfsSurveyEntry *entry=&g->entries[i];
        if(list->count==DOLLY_VET_SFS_CATALOG_MAX)break;
        if(!entry->regular || !entry->file_key || !entry->name_len ||
           entry->name_len>DOLLY_VET_SFS_NAME_MAX)continue;
        char name[DOLLY_VET_SFS_NAME_MAX+1];
        memcpy(name,g->names+entry->name_at,entry->name_len);
        name[entry->name_len]=0;
        const DollyVetSfsExportRequest request={v->partition_number,entry->owner,name};
        plan->runs=0;plan->request=&request;
        sfs_linked_export_plan(v,g,linked,page,plan);
        sfs_catalog_append(v,plan);
    }
done:
    free(plan);
}

static const char *sfs_survey_links(Vet *v,const SfsSurvey *scan,unsigned char *page,
                                    int complete_read,const SfsRootAnchor *anchor) {
    const uint32_t last=v->report.blocks-1u,map=scan->bitmap_first;
    const uint32_t pages=last/SFS_SURVEY_MAP_BITS+1u;
    if(scan->seen[SURVEY_TRST]>SFS_SURVEY_JOURNAL_LIMIT)
        return "SFS links not corroborated: too many TRST candidates for this survey.";
    if(scan->root_objects>1u || scan->seen[SURVEY_BTMP]>pages)
        return "SFS links not corroborated: competing root object or bitmap candidates.";
    if(scan->node_indexes>SFS_SURVEY_LEVELS)
        return "SFS links not corroborated: too many object index anchors.";
    if(!scan->root_objects || !scan->node_indexes || !map || scan->seen[SURVEY_BTMP]!=pages ||
       map>=last || pages>last-map || scan->bitmap_last-map!=pages-1u)
        return "SFS links not corroborated: missing root object, index or complete bitmap.";
    SfsSurveyGraph *g=calloc(1,sizeof(*g));
    if(!g) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to corroborate SFS links.");
        return NULL;
    }
    const char *why=NULL;
    if(anchor && (!complete_read || scan->root_object!=anchor->object || map!=anchor->bitmap ||
                  scan->adm_head!=anchor->admin || sfs_survey_index_root(scan)!=anchor->index))
        why="SFS ownership withheld: root anchors and independently found metadata disagree.";
    else {
        sfs_survey_init(g);
        why=sfs_survey_graph(v,scan,page,g);
    }
    if(!why && !v->stopped) {
        /* Linked export requires stricter coverage than the historical
         * report: a unique rootless tree, an ADMC chain and a clean
         * journal, and every indexed extent tied to a reached file.
         * Detached TRST blocks can be ignored only after the graph has
         * established a clean marker and checked that every fragment is
         * free; the extent walk requires all exported ranges allocated.
         * No transaction is replayed. A native first extent may use
         * previous=0. On failure retain the older diagnostic/report path. */
        const int try_linked=complete_read && !anchor && g->admin &&
            !scan->seen[SURVEY_ROOT] && (v->sfs_catalog || v->sfs_export);
        SfsExtentSurvey *linked=try_linked?sfs_survey_check_data(v,g,scan,page,0,1):NULL;
        SfsExtentSurvey *checked=linked?linked:
            ((!anchor || g->admin) && !v->stopped)?
            sfs_survey_check_data(v,g,scan,page,anchor?anchor->extent:0,0):NULL;
        SfsExtentSurvey *old=((!checked || linked || anchor) && !v->stopped && complete_read)?
            sfs_survey_old_leaves(v,g,scan,page):NULL;
        if(!v->stopped) {
            if(v->sfs_export) {
                if(!anchor || checked)
                    for(unsigned i=0;i<v->sfs_export_count && !v->stopped && !v->incomplete;++i) {
                        sfs_survey_export_plan(v,g,old,page,&v->sfs_export[i]);
                        if(linked && !v->sfs_export[i].runs)
                            sfs_linked_export_plan(v,g,linked,page,&v->sfs_export[i]);
                    }
            } else {
                if(v->sfs_catalog && complete_read && (!anchor || checked)) {
                    sfs_survey_catalog(v,g,old,linked,page);
                    if(linked)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
                        "SFS: linked files may qualify for unverified export; no roots will be rebuilt.");
                }
                if(!v->stopped)sfs_survey_manifest(v,g,page,checked,old,anchor!=NULL);
            }
        }
        sfs_extent_free(old);
        sfs_extent_free(checked);
    }
    sfs_survey_free(g);
    return why;
}

static void survey_sfs_partition(Vet *v,const SfsRootAnchor *anchor) {
    unsigned char *batch=malloc(512u*SFS_SURVEY_BATCH);
    if(!batch) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to survey SFS metadata.");
        return;
    }
    SfsSurvey scan={0};
    DollyChecksum crc;
    const int fingerprint=v->sfs_export || v->sfs_catalog;
    if(fingerprint)dolly_checksum_init(&crc);
    uint32_t examined=0,unreadable=0;
    v->stage=DOLLY_VET_SFS_SURVEY;
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,anchor?
         "One SFS root candidate; scanning to check its links independently.":
         "No usable SFS roots; scanning the partition.");
    for(uint32_t first=0;first<v->report.blocks && !v->stopped;) {
        uint32_t count=v->report.blocks-first;
        if(count>SFS_SURVEY_BATCH)count=SFS_SURVEY_BATCH;
        uint64_t offset=v->layout.start+(uint64_t)first*512u;
        DollyBlockReadResult r=counted_read(v,offset,batch,512u*count);
        if(v->stopped)break;
        if(r.status==DOLLY_BLOCK_OK && r.bytes_read==512u*count) {
            if(fingerprint)(void)dolly_checksum_update(&crc,batch,512u*count);
            for(uint32_t i=0;i<count;++i)sfs_survey_block(v,batch+512u*i,first+i,&scan);
            examined+=count;
        } else {
            /* Split a failed batch to recover evidence either side of an
             * unreadable sector. Never parse data from a short read. */
            if(v->sfs_export || (r.status!=DOLLY_BLOCK_EIO && r.status!=DOLLY_BLOCK_ESHORT &&
                                 r.status!=DOLLY_BLOCK_OK)) {
                emit(v,DOLLY_VET_LIMIT,first,"Cannot continue the SFS metadata survey.");
                break;
            }
            int fatal=0;
            for(uint32_t i=0;i<count;++i) {
                r=counted_read(v,offset+512u*i,batch,512u);
                if(v->stopped)break;
                if(r.status==DOLLY_BLOCK_OK) {
                    sfs_survey_block(v,batch,first+i,&scan);
                    ++examined;
                } else if(r.status==DOLLY_BLOCK_EIO || r.status==DOLLY_BLOCK_ESHORT)
                    ++unreadable;
                else {
                    emit(v,DOLLY_VET_LIMIT,first+i,"Cannot continue the SFS metadata survey.");
                    fatal=1;
                    break;
                }
            }
            if(fatal)break;
        }
        first+=count;
    }
    if(v->stopped){free(batch);return;}
    char line[70];
    for(unsigned i=0;i<SFS_SURVEY_TYPES;++i)if(scan.seen[i]) {
        snprintf(line,sizeof(line),"%s candidates: %lu%s.",sfs_survey_types[i].label,
                 (unsigned long)scan.seen[i],scan.seen[i]>SFS_SURVEY_LOG_PER_TYPE?" (first 8 listed)":"");
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    snprintf(line,sizeof(line),"SFS survey: %lu of %lu blocks read.",
             (unsigned long)examined,(unsigned long)v->report.blocks);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    if(unreadable) {
        snprintf(line,sizeof(line),"Unreadable blocks skipped: %lu.",(unsigned long)unreadable);
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
    }
    const int complete_read=!unreadable && (!fingerprint || crc.bytes==512u*(uint64_t)examined);
    if(fingerprint && complete_read && examined==v->report.blocks) {
        v->sfs_snapshot=dolly_checksum_final(&crc);
        for(unsigned i=0;i<v->sfs_export_count;++i)v->sfs_export[i].fingerprint=v->sfs_snapshot;
    }
    const char *finding=examined==v->report.blocks?sfs_survey_links(v,&scan,batch,complete_read,anchor):
        "SFS links not corroborated: partition survey incomplete.";
    free(batch);
    if(v->stopped)return;
    if(finding)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,finding);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Candidates may be old; no repair plan was made.");
}

/* A lone checksum-valid root is not the authority by itself. Require
 * a readable peer with identical structure despite its bad checksum.
 * The partition survey must independently corroborate every anchor. */
static int sfs_survey_one_root(Vet *v,uint32_t good,uint32_t other,SfsRootAnchor *anchor) {
    unsigned char roots[1024];
    unsigned char *p=roots,*q=roots+512u;
    const uint32_t type=v->layout.dos_type;
    const int sfs2=type==UINT32_C(0x53465302);
    const uint32_t blocks=v->report.blocks;
    const uint64_t start=v->layout.start,end=start+v->layout.length;
    if(!read_block(v,good,p) || !read_block(v,other,q) ||
       word(p,0)!=type || word(q,0)!=type || word(q,2)!=other ||
       !sfs_survey_header(p,good,sfs2) || sfs_survey_header(q,other,sfs2) ||
       p[12] || p[13]!=(sfs2?4u:3u) ||
       ((uint64_t)word(p,8)<<32|word(p,9))!=start ||
       ((uint64_t)word(p,10)<<32|word(p,11))!=end ||
       word(p,12)!=blocks || word(p,13)!=512u ||
       memcmp(p+12,q+12,2u) || memcmp(p+16,q+16,496u))return 0;
    const uint32_t fields[]={word(p,24),word(p,25),word(p,26),word(p,27),word(p,28)};
    for(unsigned i=0;i<5u;++i) {
        if(!fields[i] || fields[i]>=blocks-1u)return 0;
        for(unsigned j=0;j<i;++j)if(fields[i]==fields[j])return 0;
    }
    *anchor=(SfsRootAnchor){fields[0],fields[1],fields[2],fields[3],fields[4]};
    return 1;
}

/* Each chain is reached from an indexed directory record, not from a sector
 * signature. Native SFS may store zero rather than an owner-ID marker on
 * the first extent. In either form only one live object may claim the chain. */
static const char *sfs_live_extent_owners(SfsSurveyGraph *g,SfsExtentSurvey *es,unsigned *files) {
    for(unsigned i=0;i<g->count;++i) {
        const SfsSurveyEntry *entry=&g->entries[i];
        if(!entry->regular)continue;
        ++*files;
        if(!entry->file_key && !entry->file_blocks)continue;
        SfsSurveyExtent *e=sfs_survey_extent_at(es,entry->file_key,1);
        uint32_t previous=0;
        uint64_t blocks=0;
        while(e) {
            if(e->owner || ((e->previous!=previous) &&
               (blocks || e->previous!=(entry->id|SFS_SURVEY_FIRST_EXTENT)))) {
                es->conflict=1;
                return "duplicate extent claim or conflicting chain owner";
            }
            e->owner=entry->id;
            blocks+=e->blocks;
            if(!e->next)break;
            previous=e->first;
            e=sfs_survey_extent_at(es,e->next,1);
        }
        if(!e || blocks!=entry->file_blocks) {
            es->conflict=1;
            return "indexed extent chain disagrees with the file size or start block";
        }
    }
    for(unsigned i=0;i<es->used;++i)
        if(!es->items[i].owner)return "indexed extent has no corroborated live owner";
    return NULL;
}

static void sfs_live_mark(unsigned char *map,uint32_t base,uint32_t limit,
                          uint32_t first,uint32_t end) {
    if(end<=base || first>=base+limit || first>=end)return;
    uint32_t lo=first>base?first-base:0u,hi=end-base<limit?end-base:limit;
    while(lo<hi && lo%8u) {
        map[lo/8u]|=(unsigned char)(128u>>(lo%8u));
        ++lo;
    }
    if(hi-lo>=8u) {
        const uint32_t bytes=(hi-lo)/8u;
        memset(map+lo/8u,255,bytes);
        lo+=8u*bytes;
    }
    for(;lo<hi;++lo)map[lo/8u]|=(unsigned char)(128u>>(lo%8u));
}

typedef struct SfsBitmapSimulation {
    DollyVetRootChecksumPlan *patches;
    unsigned count;
    int ready;
} SfsBitmapSimulation;

static int verify_sfs_bitmap_simulation(Vet *,const SfsBitmapSimulation *);

static void sfs_seal_simulated_page(unsigned char *p,unsigned sfs2) {
    set_sector_checksum(p,1u);
    set_word(p,1u,word(p,1u)-(sfs2?2u:1u));
}

static DollyVetRootChecksumPlan *sfs_simulation_slot(Vet *v,SfsBitmapSimulation *sim,
                                                   uint32_t block) {
    if(!sim->patches && !sim->count)
        sim->patches=malloc((SFS_SIMULATION_MAP_PAGES+1u)*sizeof(*sim->patches));
    if(!sim->patches || sim->count>=SFS_SIMULATION_MAP_PAGES+1u)return NULL;
    DollyVetRootChecksumPlan *p=&sim->patches[sim->count++];
    p->offset=v->layout.start+512u*(uint64_t)block;
    return p;
}

static int sfs_live_bitmap(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,unsigned char *page,
                            unsigned files,SfsBitmapSimulation *sim) {
    unsigned char known[SFS_SURVEY_MAP_BITS/8u];
    unsigned extent=0;
    uint32_t missing=0,unknown=0,changed_pages=0,observed_free=0;
    static const unsigned char bit_count[16]={0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
    for(uint32_t i=0;i<g->pages;++i) {
        if(!sfs_survey_load(v,g,page,g->map+i,SURVEY_BTMP)) {
            if(!v->stopped)emit(v,DOLLY_VET_LIMIT,g->map+i,"SFS allocation comparison could not read a valid bitmap page.");
            return 0;
        }
        const uint32_t base=i*SFS_SURVEY_MAP_BITS;
        const uint32_t remain=g->last+1u-base;
        const uint32_t limit=remain<SFS_SURVEY_MAP_BITS?remain:SFS_SURVEY_MAP_BITS;
        memset(known,0,sizeof(known));
        sfs_live_mark(known,base,limit,0,v->layout.reserved);
        sfs_live_mark(known,base,limit,g->map,g->map+g->pages);
        for(unsigned j=0;j<g->used;++j)
            sfs_live_mark(known,base,limit,g->refs[j],g->refs[j]+1u);
        for(unsigned j=0;j<g->admin->used;++j) {
            const uint32_t start=g->admin->region[j].base;
            sfs_live_mark(known,base,limit,start,start+SFS_SURVEY_ADMIN_SLOTS);
        }
        while(extent<es->used && es->items[extent].first+es->items[extent].blocks<=base)++extent;
        for(unsigned j=extent;j<es->used && es->items[j].first<base+limit;++j) {
            const SfsSurveyExtent *e=&es->items[j];
            sfs_live_mark(known,base,limit,e->first,e->first+e->blocks);
        }
        const uint32_t missing_before=missing;
        for(uint32_t byte=0;byte<(limit+7u)/8u;++byte) {
            const unsigned free_bits=page[12u+byte],expected=known[byte];
            const uint32_t left=limit-byte*8u;
            const unsigned mask=left<8u?(255u<<(8u-left))&255u:255u;
            const unsigned free_valid=free_bits&mask;
            observed_free+=bit_count[free_valid>>4]+bit_count[free_valid&15u];
            if(((free_bits^expected)&mask)==mask)continue;
            for(unsigned bit=0;bit<8u && byte*8u+bit<limit;++bit) {
                unsigned mask=128u>>bit;
                const uint32_t block=base+byte*8u+bit;
                if((free_bits&expected)&mask) {
                    if(missing++<8u)
                        emit(v,DOLLY_VET_ISSUE,block,"SFS ownership: live block marked free in the bitmap.");
                } else if(!((free_bits|expected)&mask)) {
                    if(unknown++<8u)
                        emit(v,DOLLY_VET_INFO,block,"SFS ownership: allocated block without a confirmed owner.");
                }
            }
        }
        if(missing!=missing_before) {
            if(++changed_pages<=SFS_SIMULATION_MAP_PAGES && sim->count==changed_pages-1u && !v->sfs_verify_only) {
                DollyVetRootChecksumPlan *p=sfs_simulation_slot(v,sim,g->map+i);
                if(p) {
                    memcpy(p->before,page,512u);
                    memcpy(p->after,page,512u);
                    for(unsigned k=0;k<sizeof(known);++k)
                        p->after[12u+k]&=(unsigned char)~known[k];
                    sfs_seal_simulated_page(p->after,g->sfs2);
                }
            }
        }
    }
    char line[116];
    snprintf(line,sizeof(line),"SFS ownership: files %u, extents %u; live marked free %lu, allocated without owner %lu.",
             files,es->used,(unsigned long)missing,(unsigned long)unknown);
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    /* Nothing in this preview is a writable plan. Do not propose even
     * the known fixes if unknown allocations prevent a complete audit. */
    if(unknown) {
        if(missing)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
            "SFS bitmap preview withheld: allocated blocks lack a confirmed owner.");
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
            "SFS allocation ownership is incomplete. Unknown blocks were not assumed free.");
    } else if(missing && !v->incomplete && !v->sfs_verify_only) {
        if(!poll(v))return 0;
        const uint32_t projected=observed_free-missing;
        snprintf(line,sizeof(line),"SFS bitmap preview (no writes): blocks to mark used: %lu; bitmap pages affected: %lu.",
                 (unsigned long)missing,(unsigned long)changed_pages);
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        snprintf(line,sizeof(line),"SFS free blocks: bitmap %lu -> %lu; recorded %lu (%s).",
                 (unsigned long)observed_free,(unsigned long)projected,
                 (unsigned long)g->declared_free,
                 projected==g->declared_free?"keep count":"adjust count");
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        if(sim->count!=changed_pages) {
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
                "SFS simulation unavailable: changes exceed the 16-page limit or memory is unavailable.");
        } else if(projected!=g->declared_free) {
            const uint32_t block=g->scan->root_object;
            DollyVetRootChecksumPlan *p=sfs_simulation_slot(v,sim,block);
            if(p && sfs_survey_load(v,g,p->before,block,SURVEY_OBJC) &&
               word(p->before,(512u-28u)/4u)==g->declared_free) {
                memcpy(p->after,p->before,512u);
                set_word(p->after,(512u-28u)/4u,projected);
                sfs_seal_simulated_page(p->after,g->sfs2);
                sim->ready=1;
            } else if(!v->stopped)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
                "SFS simulation withheld: could not confirm the original free-block counter.");
        } else sim->ready=1;
    }
    return !unknown;
}

static int audit_sfs_live(Vet *v,const DollySfsRootAudit *r) {
    const size_t base=sizeof(SfsSurveyGraph)+sizeof(SfsExtentSurvey)+sizeof(SfsSurveyAdmin)
                       +512u*SFS_SURVEY_LEVELS;
    if(base>DOLLY_SFS_LIVE_BUDGET) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"SFS ownership workspace memory budget exhausted.");
        return 0;
    }
    SfsLiveWorkspace ws={base,NULL};
    SfsSurveyGraph *g=calloc(1,sizeof(*g));
    if(g)sfs_survey_init(g);
    SfsExtentSurvey *es=sfs_extent_new();
    unsigned char *scratch=malloc(512u*SFS_SURVEY_LEVELS);
    int completed=0;
    SfsBitmapSimulation sim={0};
    if(!g || !es || !scratch) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory for SFS ownership audit.");
        goto done;
    }
    SfsSurvey linked={.root_object=r->object,.bitmap_first=r->bitmap,.adm_head=r->admin,.adm_heads=1};
    linked.anchors[0].block=r->index;
    g->live_audit=1;
    g->ws=&ws;
    v->stage=DOLLY_VET_ENTRIES;
    const char *why=sfs_survey_graph(v,&linked,scratch,g);
    if(!why && !v->stopped)why=sfs_survey_extent_tree(v,g,NULL,es,scratch,r->extent,0,0,g->last);
    if(!why && !v->stopped)why=sfs_survey_extent_bounds(v,g,es,scratch);
    unsigned files=0;
    if(!why && !v->stopped)why=sfs_live_extent_owners(g,es,&files);
    if(!v->stopped) {
        if(why) {
            if(ws.failure)why=ws.failure;
            char line[116];
            size_t len=strlen(why);
            if(len && why[len-1u]=='.')--len;
            snprintf(line,sizeof(line),"SFS ownership %s: %.*s.",
                     es->conflict?"conflict":"not fully checked",(int)len,why);
            emit(v,es->conflict?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
        } else {
            v->stage=DOLLY_VET_BITMAP;
            completed=sfs_live_bitmap(v,g,es,scratch,files,&sim);
        }
    }
done:
    sfs_survey_free(g);sfs_extent_free(es);free(scratch);
    if(sim.ready && !v->incomplete && !v->stopped) {
        const int checked=verify_sfs_bitmap_simulation(v,&sim);
        if(checked && poll(v) && v->sfs_bitmap_copy) {
            v->sfs_bitmap_copy->patches=sim.patches;
            v->sfs_bitmap_copy->count=sim.count;
            sim.patches=NULL;
        }
        if(!v->stopped)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,checked?
            "SFS bitmap simulation: re-audit passed in memory; no writes.":
            "SFS bitmap simulation: re-audit not clean or source changed; no writes.");
    }
    free(sim.patches);
    return completed && !v->stopped;
}

#if (!defined(DOLLY_AUDIT_SFS_ONLY) || defined(DOLLY_SFS_RELOCATION_ENGINE)) && !defined(DOLLY_AUDIT_PFS_ONLY)
void dolly_sfs_live_census_free(DollySfsLiveCensus *c) {
    if(c){free(c->fixed);free(c->extents);memset(c,0,sizeof(*c));}
}

static int sfs_fixed_compare(const void *p,const void *q) {
    const DollySfsCensusRange *a=p,*b=q;
    return a->first<b->first?-1:a->first>b->first;
}

/* Freeze the original leaf capacities and order. The shared audited
 * traversal independently corroborates allocation, bounds, unique
 * references and key membership. Do not flatten or release any nodes. */
static const char *sfs_census_tree_shape(Vet *v,SfsSurveyGraph *g,uint32_t block,
        unsigned char *scratch,DollySfsLiveCensus *out,unsigned depth,uint32_t pivot) {
    if(depth>=SFS_SURVEY_LEVELS)return "SFS BNDC exceeds the bounded depth.";
    unsigned char *page=scratch+512u*depth;
    unsigned count,stride;
    if(!sfs_survey_load(v,g,page,block,SURVEY_BNDC) ||
       !sfs_survey_extent_page(page,g->sfs2,&count,&stride))
        return "Invalid SFS BNDC page.";
    if(page[14]) {
        if((!count && depth) || out->leaf_count==DOLLY_SFS_CENSUS_LEAVES)
            return "SFS BNDC exceeds the bounded leaf count or contains an empty child.";
        if(pivot && word(page+16u,0)!=pivot)return "Unsupported SFS BNDC leaf pivot.";
        out->leaves[out->leaf_count++]=(DollySfsCensusLeaf){block,pivot,count};
        return NULL;
    }
    if(!count || count>DOLLY_SFS_CENSUS_LEAVES ||
       out->branched==DOLLY_SFS_CENSUS_BRANCHES ||
       count>DOLLY_SFS_CENSUS_EDGES-out->edge_count)
        return "SFS BNDC exceeds the bounded leaf count or branch budget.";
    const unsigned edge=out->edge_count;
    out->edge_count+=count;
    out->branches[out->branched++]=(DollySfsCensusBranch){block,edge,count};
    uint32_t previous=0;
    for(unsigned i=0;i<count;++i) {
        const unsigned char *record=page+16u+i*stride;
        const uint32_t key=word(record,0),child=word(record,1);
        if((!i && key!=pivot) || (i && key<=previous))
            return "Unsupported SFS BNDC branch pivot.";
        out->edges[edge+i]=(DollySfsCensusEdge){child,key,out->leaf_count};
        const char *why=sfs_census_tree_shape(v,g,child,scratch,out,depth+1u,key);
        if(why)return why;
        previous=key;
    }
    return NULL;
}

static const char *sfs_census_finish(Vet *v,SfsSurveyGraph *g,SfsExtentSurvey *es,
                const DollySfsRootAudit *r,unsigned files,unsigned char *scratch,DollySfsLiveCensus *out) {
    /* Internal allocations of every ADMC region remain fixed, including
     * free admin slots which are not free in the volume bitmap. Do not
     * accept an occupied slot for which the graph did not find metadata. */
    for(unsigned a=0;a<g->admin->used;++a)
        for(unsigned b=0;b<SFS_SURVEY_ADMIN_SLOTS;++b)
            if((g->admin->region[a].used&(UINT32_C(0x80000000)>>b)) &&
               !sfs_survey_claimed(g,g->admin->region[a].base+b))
                return "An allocated SFS administrative slot has no confirmed owner.";
    for(unsigned i=0;i<es->used;++i)
        if(es->items[i].first<v->layout.reserved)
            return "An SFS file extent overlaps the reserved prefix.";
    unsigned total=0;
    for(unsigned i=0;i<out->leaf_count;++i)total+=out->leaves[i].count;
    if(total!=es->used || total>DOLLY_SFS_CENSUS_EXTENTS ||
       es->nodes!=out->leaf_count+out->branched)
        return "SFS BNDC extent count does not match the fixed leaf shape or exceeds the census limit.";
    const unsigned max=g->used+g->admin->used+2u;
    out->fixed=calloc(max,sizeof(*out->fixed));
    out->extents=es->used?calloc(es->used,sizeof(*out->extents)):NULL;
    if(!out->fixed || (es->used && !out->extents))return "No memory to retain the SFS census.";
    DollySfsCensusRange *fixed=out->fixed;
    unsigned n=0;
    fixed[n++]=(DollySfsCensusRange){0,v->layout.reserved};
    fixed[n++]=(DollySfsCensusRange){g->map,g->pages};
    for(unsigned i=0;i<g->used;++i)fixed[n++]=(DollySfsCensusRange){g->refs[i],1u};
    for(unsigned i=0;i<g->admin->used;++i)
        fixed[n++]=(DollySfsCensusRange){g->admin->region[i].base,SFS_SURVEY_ADMIN_SLOTS};
    qsort(fixed,n,sizeof(*fixed),sfs_fixed_compare);
    unsigned used=0;
    for(unsigned i=0;i<n;++i) {
        const uint32_t end=fixed[i].first+fixed[i].blocks;
        if(used && fixed[i].first<=fixed[used-1u].first+fixed[used-1u].blocks) {
            DollySfsCensusRange *prev=&fixed[used-1u];
            if(end>prev->first+prev->blocks)prev->blocks=end-prev->first;
        } else fixed[used++]=fixed[i];
    }
    const unsigned stride=g->sfs2?16u:14u;
    unsigned pos=0;
    for(unsigned i=0;i<out->leaf_count;++i) {
        const DollySfsCensusLeaf *leaf=&out->leaves[i];
        if(!sfs_survey_load(v,g,scratch,leaf->block,SURVEY_BNDC) ||
           !scratch[14] || (unsigned)scratch[12]*256u+scratch[13]!=leaf->count)
            return "SFS BNDC leaf changed during ownership proof.";
        for(unsigned j=0;j<leaf->count;++j,++pos) {
            const SfsSurveyExtent *e=&es->items[pos];
            const unsigned off=16u+j*stride;
            const unsigned char *raw=scratch+off;
            const uint32_t blocks=g->sfs2?word(raw,3):(uint32_t)raw[12]*256u+raw[13];
            const SfsSurveyEntry *owner=sfs_survey_entry(g,e->owner);
            if(!owner || word(raw,0)!=e->first || word(raw,1)!=e->next ||
               word(raw,2)!=e->previous || blocks!=e->blocks)
                return "SFS extent provenance changed during ownership proof.";
            out->extents[pos]=(DollySfsCensusExtent){e->first,e->blocks,e->next,e->previous,
                  e->owner,owner->owner,owner->file_key,leaf->block,owner->record_offset,(uint16_t)off};
        }
    }
    out->blocks=g->last+1u;out->bitmap=g->map;out->bitmap_pages=g->pages;
    out->extent_tree=r->extent;out->root_object=r->object;
    out->extent_count=es->used;out->fixed_count=used;out->files=files;
    return NULL;
}

const char *dolly_sfs_live_census(DollyBlockSource *source,const DollyVetLayout *layout,
                uint64_t volume_start,const DollyVetHooks *hooks,DollySfsLiveCensus *out) {
    if(!source || !layout || !out || out->fixed || out->extents ||
       layout->block_bytes!=512u || !layout->reserved || layout->reserved>=layout->length/512u ||
       (layout->dos_type!=UINT32_C(0x53465300) && layout->dos_type!=UINT32_C(0x53465302)))
        return "Invalid or unsupported SFS live census source.";
    memset(out,0,sizeof(*out));
    Vet v={.source=source,.hooks=hooks,.layout=*layout,.sfs_verify_only=1,.stage=DOLLY_VET_ROOT};
    DollyBlockSource *counted=NULL;
    DollySfsRootAudit r;
    if(dolly_block_open_backend(dolly_block_size(source),counted_read,leave_open,&v,&counted)
          !=DOLLY_BLOCK_OK)return "No memory for the SFS census reader.";
    const char *why=dolly_sfs_audit_roots(counted,layout->start,layout->length,volume_start,
                                         layout->dos_type,512u,&r);
    dolly_block_close(counted);
    if(v.stopped)return "SFS census stopped.";
    if(why)return why;
    if(!r.allocation_checked || !r.anchors_agree || r.first!=DOLLY_SFS_ROOT_CANDIDATE ||
       r.last!=DOLLY_SFS_ROOT_CANDIDATE)
        return r.allocation_problem?r.allocation_problem:"SFS census needs two matching clean roots.";
    v.report.blocks=(uint32_t)(layout->length/512u);
    const size_t base=sizeof(SfsSurveyGraph)+sizeof(SfsExtentSurvey)+sizeof(SfsSurveyAdmin)
                       +512u*SFS_SURVEY_LEVELS;
    SfsLiveWorkspace ws={base,NULL};
    SfsSurveyGraph *g=calloc(1,sizeof(*g));
    SfsExtentSurvey *es=sfs_extent_new();
    unsigned char *scratch=malloc(512u*SFS_SURVEY_LEVELS);
    SfsBitmapSimulation sim={0};
    SfsSurvey linked={.root_object=r.object,.bitmap_first=r.bitmap,.adm_head=r.admin,.adm_heads=1};
    linked.anchors[0].block=r.index;
    why="No memory for the SFS census.";
    if(g)sfs_survey_init(g);
    if(!g || !es || !scratch || base>DOLLY_SFS_LIVE_BUDGET)goto done;
    g->live_audit=1;g->ws=&ws;
    v.stage=DOLLY_VET_ENTRIES;
    why="SFS census requires an empty recycle directory and clean counters.";
    if(!read_block(&v,r.object,scratch) || word(scratch,119u) || word(scratch,120u))goto done;
    why=sfs_survey_graph(&v,&linked,scratch,g);
    if(why)goto done;
    for(unsigned i=1;i<g->dirs;++i)if(g->directory[i].id==2u && g->directory[i].entries) {
        why="The SFS recycle directory is not empty.";goto done;
    }
    why=sfs_census_tree_shape(&v,g,r.extent,scratch,out,0u,0u);
    if(why)goto done;
    why=sfs_survey_extent_tree(&v,g,NULL,es,scratch,r.extent,0,0,g->last);
    if(!why)why=sfs_survey_extent_bounds(&v,g,es,scratch);
    unsigned files=0;
    if(!why)why=sfs_live_extent_owners(g,es,&files);
    if(why)goto done;
    v.stage=DOLLY_VET_BITMAP;
    if(!sfs_live_bitmap(&v,g,es,scratch,files,&sim) || v.incomplete || v.report.issues) {
        why="SFS census could not reconcile all bitmap allocations.";goto done;
    }
    why=sfs_census_finish(&v,g,es,&r,files,scratch,out);
done:
    if(v.stopped || !poll(&v))why="SFS census stopped.";
    if(ws.failure && !v.stopped)why=ws.failure;
    if(why)dolly_sfs_live_census_free(out);
    if(g)sfs_survey_free(g);
    sfs_extent_free(es);free(scratch);free(sim.patches);
    return why;
}
#endif

static void audit_sfs(Vet *v) {
    DollyBlockSource *counted=NULL;
    DollySfsRootAudit checked;
    const DollyVetLayout *l=&v->layout;
    v->report.dos_type=l->dos_type;
    v->report.blocks=(uint32_t)(l->length/l->block_bytes);
    v->stage=DOLLY_VET_ROOT;
    if(dolly_block_open_backend(dolly_block_size(v->source),counted_read,leave_open,v,&counted)
            !=DOLLY_BLOCK_OK) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Cannot open the SFS audit reader.");
        return;
    }
    const char *error=dolly_sfs_audit_roots(counted,l->start,l->length,l->start,l->dos_type,
                                            l->block_bytes,&checked);
    dolly_block_close(counted);
    if(v->stopped)return;
    if(error){emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,error);return;}
    audit_sfs_root(v,0,checked.first,0);
    audit_sfs_root(v,checked.last_block,checked.last,1);
    if(checked.first==DOLLY_SFS_ROOT_CANDIDATE && checked.last==DOLLY_SFS_ROOT_CANDIDATE &&
       !checked.anchors_agree)
        emit(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,"Plausible SFS roots disagree; neither is selected.");
    if(checked.allocation_problem)
        emit(v,(v->last_read_status!=DOLLY_BLOCK_OK ||
                !strncmp(checked.allocation_problem,"Not enough memory",17u))?
             DOLLY_VET_LIMIT:DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,checked.allocation_problem);
    const int live=l->block_bytes==512u; /* audit_sfs is called only for SFS/0 and SFS/2 */
    if(checked.allocation_checked) {
        v->stage=DOLLY_VET_BITMAP;
        v->report.reached_end=!live;
        emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
            "Matching roots, clean transaction marker, root object and allocation bitmap checked.");
    }
    if(live && (checked.allocation_checked || checked.counter_mismatch) &&
       !v->stopped && !v->incomplete) {
        v->report.reached_end=audit_sfs_live(v,&checked);
    }
    if(v->sfs_verify_only || v->sfs_bitmap_copy)return; /* No historical evidence in a copy plan. */
    const int first_survives=checked.first==DOLLY_SFS_ROOT_CANDIDATE &&
        checked.last==DOLLY_SFS_ROOT_BAD_CHECKSUM;
    const int last_survives=checked.last==DOLLY_SFS_ROOT_CANDIDATE &&
        checked.first==DOLLY_SFS_ROOT_BAD_CHECKSUM;
    if(first_survives || last_survives) {
        SfsRootAnchor anchor;
        if(sfs_survey_one_root(v,first_survives?0u:checked.last_block,
                               first_survives?checked.last_block:0u,&anchor))
            survey_sfs_partition(v,&anchor);
    } else if(checked.first!=DOLLY_SFS_ROOT_CANDIDATE && checked.last!=DOLLY_SFS_ROOT_CANDIDATE &&
       checked.first!=DOLLY_SFS_ROOT_UNSUPPORTED_VERSION && checked.last!=DOLLY_SFS_ROOT_UNSUPPORTED_VERSION)
        survey_sfs_partition(v,NULL);
    if(!v->stopped)emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "SFS: bounded metadata evidence only; file contents not checked.");
}

#endif
#if !defined(DOLLY_AUDIT_SFS_ONLY)
static int pfs_audit_message(void *ctx,DollyPfsAuditLevel level,uint32_t block,const char *line) {
    Vet *v=ctx;
    if(v->stopped)return 0;
    if(level==DOLLY_PFS_AUDIT_BITMAP_PHASE)v->stage=DOLLY_VET_BITMAP;
    else if(level==DOLLY_PFS_AUDIT_ENTRIES_PHASE)v->stage=DOLLY_VET_ENTRIES;
    else if(level!=DOLLY_PFS_AUDIT_POLL)emit(v,level==DOLLY_PFS_AUDIT_ISSUE?DOLLY_VET_ISSUE:
                level==DOLLY_PFS_AUDIT_LIMIT?DOLLY_VET_LIMIT:DOLLY_VET_INFO,block,line);
    return poll(v);
}

static void audit_pfs(Vet *v) {
    DollyBlockSource *counted=NULL;
    const DollyVetLayout *l=&v->layout;
    v->report.dos_type=l->dos_type;
    v->report.blocks=(uint32_t)(l->length/512u);
    v->stage=DOLLY_VET_ROOT;
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "PFS/3: allocation, reachable owners and linked deleted entries; file contents not checked.");
    if(dolly_block_open_backend(dolly_block_size(v->source),counted_read,leave_open,v,&counted)
        !=DOLLY_BLOCK_OK) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Cannot open the PFS audit reader.");
        return;
    }
    if(v->version==DOLLY_VET_PFS_INDEX_SEQUENCE_REQUEST_VERSION)
        v->report.reached_end=dolly_pfs3_audit_index_sequence(counted,l->start,l->length,
                                                        pfs_audit_message,v,v->pfs.index_sequence);
    else if(v->version==DOLLY_VET_PFS_BITMAP_REQUEST_VERSION)
        v->report.reached_end=dolly_pfs3_audit_bitmap(counted,l->start,l->length,
                                                       pfs_audit_message,v,v->pfs.pfs_bitmap);
    else if(!v->pfs.pfs_counter && v->hooks && v->hooks->line)
        v->report.reached_end=dolly_pfs3_audit_with_missing_mi_survey(counted,l->start,l->length,
                                                                     pfs_audit_message,v);
    else v->report.reached_end=dolly_pfs3_audit_counter(counted,l->start,l->length,
                                                       pfs_audit_message,v,v->pfs.pfs_counter);
    dolly_block_close(counted);
}

#endif
#if !defined(DOLLY_AUDIT_PFS_ONLY)
static int verify_sfs_bitmap_simulation(Vet *v,const SfsBitmapSimulation *sim) {
    DollyVetRepairOverlay overlay={.source=v->source,.patches=sim->patches,
                                   .count=sim->count,.audit_parent=v};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(dolly_block_size(v->source),repair_overlay_read,leave_open,&overlay,&view)
         !=DOLLY_BLOCK_OK)return 0;
    Vet staged={.source=view,.layout=v->layout,.sfs_verify_only=1};
    audit_sfs(&staged);
    dolly_block_close(view);
    return staged.report.reached_end && !staged.report.issues && !staged.incomplete && !v->stopped;
}

#endif

int dolly_vet_audit_engine(DollyVetAuditState *state) {
    if(!state || state->size!=sizeof(*state) || !state->source ||
       !state->layout.block_bytes)return 0;
    if(state->version==DOLLY_VET_AUDIT_REQUEST_VERSION) {
        /* Version 1 used a different layout for export records. */
        if(state->sfs_export || state->sfs_catalog)return 0;
    } else if(state->version==DOLLY_VET_SFS_EXPORT_REQUEST_VERSION) {
        const uint32_t type=state->layout.dos_type;
        if((type!=UINT32_C(0x53465300) && type!=UINT32_C(0x53465302)) ||
           (!state->sfs_export && !state->sfs_catalog))return 0;
    } else if(state->version==DOLLY_VET_PFS_INDEX_SEQUENCE_REQUEST_VERSION) {
        if(state->layout.dos_type!=UINT32_C(0x50465303) || !state->pfs.index_sequence)return 0;
    } else if(state->version!=DOLLY_VET_PFS_BITMAP_REQUEST_VERSION ||
              state->layout.dos_type!=UINT32_C(0x50465303))return 0;
    switch(state->layout.dos_type) {

#if !defined(DOLLY_AUDIT_PFS_ONLY)
    case UINT32_C(0x53465300):
    case UINT32_C(0x53465302):
        audit_sfs(state);
        return 1;

#endif
#if !defined(DOLLY_AUDIT_SFS_ONLY)
    case UINT32_C(0x50465303):
        audit_pfs(state);
        return 1;
#endif
    default:
        return 0;
    }
}
