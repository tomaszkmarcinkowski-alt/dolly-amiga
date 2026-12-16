#include "dolly_allocation_probe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PFS = 0x504653, PDS = 0x504453, SFS = 0x534653, BITMAP_HEADER = 12 };

static uint32_t word(const unsigned char *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static uint64_t wide(const unsigned char *p) {
    return (uint64_t)word(p)<<32 | word(p+4);
}

DollyAllocationFamily dolly_allocation_family(uint32_t dos_type) {
    uint32_t family=dos_type>>8;
    if(family==PFS || family==PDS)return DOLLY_ALLOCATION_PFS;
    if(family==SFS)return DOLLY_ALLOCATION_SFS;
    return DOLLY_ALLOCATION_UNKNOWN;
}

static DollyBlockStatus read_pfs_root(DollyBlockSource *source,uint64_t start,
    uint64_t length,uint32_t block_bytes,uint32_t reserved,unsigned char root[512]) {
    if(!source || start%512u || block_bytes<512u || block_bytes>4096u ||
       (block_bytes&(block_bytes-1u)) || !reserved || length%block_bytes)
        return DOLLY_BLOCK_EINVAL;
    const uint64_t offset=(uint64_t)reserved*block_bytes,media=dolly_block_size(source);
    if(start>media || length>media-start || offset>=length)return DOLLY_BLOCK_ERANGE;
    return dolly_block_read(source,start+offset,root,512u).status;
}

DollyBlockStatus dolly_pfs_read_root_type(DollyBlockSource *source,uint64_t start,
    uint64_t length,uint32_t block_bytes,uint32_t reserved,uint32_t *type) {
    unsigned char root[512];
    if(!type)return DOLLY_BLOCK_EINVAL;
    const DollyBlockStatus status=read_pfs_root(source,start,length,block_bytes,reserved,root);
    *type=status==DOLLY_BLOCK_OK?word(root):0;
    return status;
}

typedef struct AllocationProbe {
    DollyBlockSource *source;
    uint64_t start,length,destination,volume_start;
    DollyAllocationReport result;
    void (*progress)(unsigned);
    DollyAllocationVisit visit;
    void *context;
    int range_error;
    uint32_t *metadata_fingerprint;
    DollyBlockStatus *read_status;
} AllocationProbe;

static int read_subextent(const AllocationProbe *probe,uint32_t block,uint32_t within,
                          void *out,uint32_t bytes) {
    uint64_t offset=(uint64_t)block*probe->result.block_bytes+within;
    if(offset>probe->length || bytes>probe->length-offset)return 0;
    DollyBlockReadResult result=dolly_block_read(probe->source,probe->start+offset,out,bytes);
    if(probe->read_status)
        *probe->read_status=result.status==DOLLY_BLOCK_OK && result.bytes_read!=bytes?
            DOLLY_BLOCK_ESHORT:result.status;
    if(result.status!=DOLLY_BLOCK_OK || result.bytes_read!=bytes)return 0;
    if(probe->metadata_fingerprint) {
        const unsigned char *data=out;
        uint32_t hash=(*probe->metadata_fingerprint^block)*UINT32_C(16777619);
        for(uint32_t i=0;i<bytes;++i)hash=(hash^data[i])*UINT32_C(16777619);
        *probe->metadata_fingerprint=hash;
    }
    return 1;
}

static int read_extent(const AllocationProbe *probe,uint32_t block,void *out,uint32_t bytes) {
    return read_subextent(probe,block,0,out,bytes);
}

static void emit_range(AllocationProbe *probe) {
    const DollyAllocationRange *last=&probe->result.last_range;
    uint32_t width=probe->result.block_bytes;
    if(probe->visit && !probe->range_error && last->blocks &&
       !probe->visit(probe->context,(uint64_t)last->first*width,(uint64_t)last->blocks*width))
        probe->range_error=1;
}

static void mark_used(AllocationProbe *probe,uint32_t first,uint32_t count) {
    if(!count)return;
    DollyAllocationReport *report=&probe->result;
    DollyAllocationRange *last=&report->last_range;
    if(report->copy_ranges && last->first+last->blocks==first)last->blocks+=count;
    else {
        emit_range(probe);
        ++report->copy_ranges;
        *last=(DollyAllocationRange){first,count};
    }
    if(report->copy_ranges==1u)report->first_range=*last;
    report->occupied+=count;
    report->highest_occupied=first+count-1u;
    if(probe->destination<=first)report->outside_destination+=count;
    else if(probe->destination-first<count)
        report->outside_destination+=count-(uint32_t)(probe->destination-first);
}

/* Both supported bitmap layouts encode free space as an MSB-first set bit. */
static void count_page(AllocationProbe *probe,const unsigned char *bits,uint32_t first,uint32_t coverage) {
    uint32_t count=probe->result.blocks-first;
    if(count>coverage)count=coverage;
    for(uint32_t pos=0;pos<count;pos+=8u) {
        unsigned byte=bits[pos/8u];
        if(byte==255u)continue;
        unsigned width=count-pos<8u?count-pos:8u;
        if(!byte)mark_used(probe,first+pos,width);
        else for(unsigned bit=0;bit<width;++bit)
            if(!(byte & (128u>>bit)))mark_used(probe,first+pos+bit,1u);
    }
}

static int pfs_metadata_address(uint32_t block,uint32_t first,uint32_t end,uint32_t stride) {
    return block>=first && block<end && stride<=end-block && (block-first)%stride==0;
}

static uint32_t pages_for(uint32_t blocks,uint32_t coverage) {
    return blocks?(blocks-1u)/coverage+1u:0u;
}

typedef struct PfsReservedMap {
    uint32_t first,end,width,cluster,bitmap_bytes,stride;
    unsigned char *bitmap,*claimed;
} PfsReservedMap;

enum {
    PFS_HARDDISK=1, PFS_SPLIT_ANODES=2, PFS_DIR_EXTENSION=4, PFS_DELDIR=8,
    PFS_ROOT_EXTENSION=32, PFS_EXTENDED_DELDIR=256,
    PFS_STORED_GEOMETRY=4096,
    PFS_SIZE_FIELD=16, PFS_SUPER_INDEX=128, PFS_LARGE_FILE=2048,
    PFS_BITMAP_INDEX_OFFSET=96, PFS_SMALL_BITMAP_INDEXES=5, PFS_SUPER_BITMAP_INDEXES=104,
    PFS_ANODE_INDEX_OFFSET=116, PFS_DELDIR_ENTRY_BYTES=32, PFS_DELDIR_ENTRIES=31,
    PFS_SUPER_ANODE_INDEX_OFFSET=64, PFS_SUPER_ANODE_INDEXES=16,
    PFS_STORED_DOSENV_OFFSET=272, PFS_STORED_DOSENV_MAX=16,
    PFS_ROOT_ANODE=5, PFS_FIRST_USER_ANODE=6, PFS_ENTRY_DIRECTORY=2, PFS_ENTRY_FILE=253,
    PFS_ENTRY_ROLLOVER=240, PFS_ENTRY_LINK_DIRECTORY=4, PFS_ENTRY_LINK_FILE=252
};

static int pfs_reserved_free(const PfsReservedMap *map,uint32_t slot) {
    return (map->bitmap[BITMAP_HEADER+slot/8u] & (128u>>(slot%8u)))!=0;
}

static const char *pfs_read_reserved_map(const AllocationProbe *probe,PfsReservedMap *map,
                                         uint32_t *free_count) {
    *free_count=0;
    uint32_t stride=map->stride,slots=(map->end-map->first)/stride;
    uint32_t sectors=pages_for(BITMAP_HEADER+pages_for(slots,8u),512u);
    uint32_t root_slots=pages_for(map->cluster,stride);
    if(map->cluster%stride || (uint64_t)(sectors+1u)*512u>
                              (uint64_t)map->cluster*probe->result.block_bytes)
        return "The reserved bitmap does not fit an aligned PFS root cluster.";
    map->bitmap_bytes=sectors*512u;
    map->bitmap=malloc(map->bitmap_bytes);
    if(!map->bitmap)return "Not enough memory for the PFS reserved bitmap.";
    /* The bitmap follows the fixed 512-byte root structure, which may
     * end inside the first logical block. Keep the read sector-aligned. */
    const uint32_t root=map->first+512u/probe->result.block_bytes;
    if(!read_subextent(probe,root,512u%probe->result.block_bytes,map->bitmap,map->bitmap_bytes))
        return "Cannot read the PFS reserved bitmap.";
    if(memcmp(map->bitmap,"BM",2) || word(map->bitmap+8))
        return "PFS reserved bitmap has the wrong signature or sequence.";
    for(uint32_t slot=0;slot<slots;++slot) {
        if(!pfs_reserved_free(map,slot))continue;
        if(slot<root_slots)
            return "The PFS reserved bitmap marks its root cluster as free.";
        ++*free_count;
    }
    return NULL;
}

static int pfs_reserved_used(const PfsReservedMap *map,uint32_t block) {
    uint32_t stride=map->stride;
    return pfs_metadata_address(block,map->first,map->end,stride) &&
           block-map->first>=map->cluster && !pfs_reserved_free(map,(block-map->first)/stride);
}

static int pfs_read_metadata(const AllocationProbe *probe,const PfsReservedMap *map,
    uint32_t block,unsigned char *data,const char id[2]) {
    return pfs_reserved_used(map,block) && read_extent(probe,block,data,map->width) && !memcmp(data,id,2);
}

/* The caller must first verify the block's bounds and allocated bit.
 * Return false for a repeated claim in the current Disk Vet pass. */
static int pfs_claim_reserved(const PfsReservedMap *map,uint32_t block) {
    const uint32_t slot=(block-map->first)/map->stride;
    const unsigned char mask=(unsigned char)(128u>>(slot%8u));
    unsigned char *bits=&map->claimed[slot/8u];
    if(*bits&mask)return 0;
    *bits|=mask;
    return 1;
}

typedef enum PfsAuditRef {
    PFS_REF_OK, PFS_REF_MISSING, PFS_REF_OUTSIDE_OR_FREE, PFS_REF_BAD_HEADER, PFS_REF_IO
} PfsAuditRef;

static PfsAuditRef pfs_check_ref(const AllocationProbe *probe,const PfsReservedMap *map,
    uint32_t block,unsigned char *data,const char id[2],uint32_t seq) {
    if(!block)return PFS_REF_MISSING;
    if(!pfs_reserved_used(map,block))return PFS_REF_OUTSIDE_OR_FREE;
    if(!read_extent(probe,block,data,map->width))return PFS_REF_IO;
    if(memcmp(data,id,2) || word(data+8)!=seq)return PFS_REF_BAD_HEADER;
    return PFS_REF_OK;
}

static int pfs_reserved_note(DollyPfsAuditNotify notify,void *context,DollyPfsAuditLevel level,
                             uint32_t block,const char *line) {
    return !notify || notify(context,level,block,line);
}

typedef struct PfsIndexWalk {
    const AllocationProbe *probe;
    const PfsReservedMap *map;
    DollyPfsAuditNotify notify;
    void *context;
    uint32_t remaining;
} PfsIndexWalk;

static int pfs_index_confirm(PfsIndexWalk *w,uint32_t b,unsigned char *buf,const char *id,uint32_t seq) {
    if(!w->remaining) {
        (void)pfs_reserved_note(w->notify,w->context,DOLLY_PFS_AUDIT_LIMIT,b,
            "PFS reserved anode-index scan limit reached.");
        return 0;
    }
    --w->remaining;
    const PfsAuditRef ref=seq<=UINT16_MAX?pfs_check_ref(w->probe,w->map,b,buf,id,seq):PFS_REF_BAD_HEADER;
    if(ref!=PFS_REF_OK) {
        (void)pfs_reserved_note(w->notify,w->context,
            ref==PFS_REF_IO?DOLLY_PFS_AUDIT_LIMIT:DOLLY_PFS_AUDIT_ISSUE,b,
            ref==PFS_REF_IO?"Cannot read linked PFS anode metadata (reserved-index scan).":
            ref==PFS_REF_OUTSIDE_OR_FREE?"PFS anode index references a free or out-of-range reserved block.":
                                        "PFS linked anode metadata has a wrong type or sequence.");
        return 0;
    }
    if(!pfs_claim_reserved(w->map,b)) {
        (void)pfs_reserved_note(w->notify,w->context,DOLLY_PFS_AUDIT_ISSUE,b,
            "PFS anode index references an already claimed metadata block.");
        return 0;
    }
    return 1;
}

static int pfs_walk_ib(PfsIndexWalk *w,uint32_t at,uint32_t group,
                       unsigned char *index,unsigned char *leaf) {
    if(!pfs_index_confirm(w,at,index,"IB",group))return 0;
    const uint32_t per_index=(w->map->width-BITMAP_HEADER)/4u;
    for(uint32_t j=0;j<per_index;++j) {
        const uint32_t b=word(index+BITMAP_HEADER+4u*j);
        if(b && !pfs_index_confirm(w,b,leaf,"AB",group*per_index+j))return 0;
    }
    return 1;
}

/* Index-linked but currently unused ABs still belong to active metadata.
 * Do not infer ownership by searching the reserved area for signatures. */
static int pfs_walk_reserved_indexes(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,unsigned char *index,unsigned char *leaf,
    DollyPfsAuditNotify notify,void *context) {
    PfsIndexWalk w={probe,map,notify,context,4096u};
    if(!super_indexes) {
        for(uint32_t i=0;i<99u;++i) {
            const uint32_t at=word(root+PFS_ANODE_INDEX_OFFSET+4u*i);
            if(at && !pfs_walk_ib(&w,at,i,index,leaf))return 0;
        }
        return 1;
    }
    unsigned char *sb=malloc(map->width);
    int ok=0;
    if(!sb) {
        (void)pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_LIMIT,UINT32_MAX,
            "Not enough memory to verify the PFS reserved super index.");
        return 0;
    }
    const uint32_t per_index=(map->width-BITMAP_HEADER)/4u;
    for(uint32_t s=0;s<PFS_SUPER_ANODE_INDEXES;++s) {
        if(!super_indexes[s])continue;
        if(!pfs_index_confirm(&w,super_indexes[s],sb,"SB",s))goto done;
        for(uint32_t j=0;j<per_index;++j) {
            const uint32_t at=word(sb+BITMAP_HEADER+4u*j);
            if(at && !pfs_walk_ib(&w,at,s*per_index+j,index,leaf))goto done;
        }
    }
    ok=1;
done:
    free(sb);
    return ok;
}

static int pfs_report_reserved(const PfsReservedMap *map,uint32_t free_slots,int full,
                               DollyPfsAuditNotify notify,void *context) {
    const uint32_t slots=(map->end-map->first)/map->stride;
    uint32_t owned=0,first=UINT32_MAX,ranges=0;
    char line[116];
    for(uint32_t i=0;i<=slots;++i) {
        const int in_range=i<slots;
        const int claimed=in_range && (map->claimed[i/8u]&(128u>>(i%8u)));
        const int unknown=in_range && !claimed && !pfs_reserved_free(map,i);
        if(claimed)++owned;
        if(unknown) {
            if(first==UINT32_MAX)first=i;
        } else if(first!=UINT32_MAX) {
            if(ranges++<8u) {
                const uint32_t a=map->first+first*map->stride,b=map->first+i*map->stride-1u;
                snprintf(line,sizeof(line),"PFS reserved ownership unknown, occupied sectors %lu-%lu.",
                         (unsigned long)a,(unsigned long)b);
                if(!pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_INFO,a,line))return 0;
            }
            first=UINT32_MAX;
        }
        if(!(i&4095u) && !pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return 0;
    }
    const uint32_t unknown=slots-free_slots-owned;
    snprintf(line,sizeof(line),"PFS reserved ownership: %lu confirmed, %lu occupied without confirmed owner.",
             (unsigned long)owned,(unsigned long)unknown);
    if(!pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,line))return 0;
    if(ranges>8u && !pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,
        "PFS reserved ownership: only the first eight unconfirmed ranges are listed."))return 0;
    if(!full) {
        (void)pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,
            "PFS reserved ownership coverage is partial; unknown blocks are not assumed free.");
        return 0;
    }
    if(unknown) {
        (void)pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_LIMIT,UINT32_MAX,
            "PFS unconfirmed reserved owners: no blocks assumed free or released.");
        return 0;
    }
    return 1;
}

typedef struct PfsAuditHistory {
    uint32_t count,blocks[DOLLY_PFS3_DELDIR_BLOCK_LIMIT];
    int unsupported;
} PfsAuditHistory;

typedef struct PfsRelocationExtent { uint32_t first,count,sector,offset; } PfsRelocationExtent;
typedef struct PfsRelocationCensus { PfsRelocationExtent *extents; size_t count,capacity; } PfsRelocationCensus;

static int pfs_audit_tree(const AllocationProbe *,const PfsReservedMap *,
    const unsigned char *root,const uint32_t *super_indexes,const unsigned char *free_data,
    const PfsAuditHistory *,unsigned char *directory,unsigned char *work,int *,unsigned char **,
    uint32_t *,DollyPfsAuditNotify,void *,DollyPfsUnformatReview *,PfsRelocationCensus *);
static void pfs_audit_stored_geometry(const unsigned char *,const unsigned char *,
                                      uint32_t,DollyPfs3ResizeReport *);

/* Don't derive free space from total minus occupied unless the whole
 * corresponding range was read. Sparse maps are not zero-filled here. */
typedef struct PfsUnformatWitness {
    uint32_t first,end,width,cluster,entries,data_used,options;
    DollyPfsUnformatReview *review;
    PfsRelocationCensus *census;
} PfsUnformatWitness;
static int pfs_audit_run(DollyBlockSource *,uint64_t,uint64_t,DollyPfsAuditNotify,void *,
    DollyPfsCounterEvidence *,DollyPfsBitmapEvidence *,DollyPfsIndexSequenceEvidence *,int,
    PfsUnformatWitness *);

typedef struct PfsMiOverlay {
    DollyBlockSource *source;
    uint64_t root_word;
    unsigned char pointer[4];
    DollyPfsAuditNotify notify;
    void *context;
    int issue,stopped;
} PfsMiOverlay;

static void pfs_put_word(unsigned char *buf,uint32_t value) {
    buf[0]=(unsigned char)(value>>24);buf[1]=(unsigned char)(value>>16);
    buf[2]=(unsigned char)(value>>8);buf[3]=(unsigned char)value;
}

static DollyBlockReadResult pfs_mi_overlay_read(void *raw,uint64_t off,void *buf,size_t n) {
    PfsMiOverlay *o=raw;
    const DollyBlockReadResult result=dolly_block_read(o->source,off,buf,n);
    if(result.status==DOLLY_BLOCK_OK) {
        for(unsigned b=0;b<sizeof(o->pointer);++b) {
            const uint64_t at=o->root_word+b;
            if(at>=off && at-off<n) {
                unsigned char *dst=(unsigned char *)buf+(size_t)(at-off);
                if(*dst)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
                *dst=o->pointer[b];
            }
        }
    }
    return result;
}

static int pfs_mi_hypothetical(void *raw,DollyPfsAuditLevel level,uint32_t block,const char *line) {
    PfsMiOverlay *o=raw;
    (void)block;(void)line;
    if(level==DOLLY_PFS_AUDIT_ISSUE || level==DOLLY_PFS_AUDIT_LIMIT)o->issue=1;
    if(!pfs_reserved_note(o->notify,o->context,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))
        o->stopped=1;
    return !o->stopped;
}

static void pfs_mi_leave_open(void *raw) {(void)raw;}

/* A consistent hypothesis supplies no previously missing link to the
 * actual audit or the repair planner. The surviving reserved map is
 * evidence of allocation, not proof of which generation committed it. */
static void pfs_survey_missing_mi(AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,uint32_t seq,uint32_t pages,unsigned char *index,
    unsigned char *scratch,DollyPfsAuditNotify notify,void *context) {
    const uint32_t per_index=(map->width-BITMAP_HEADER)/4u,base=seq*per_index;
    const uint32_t children=pages-base<per_index?pages-base:per_index;
    const uint32_t slots=(map->end-map->first-map->cluster)/map->stride;
    uint32_t candidate=0,used=0,historical=0;
    char line[116];
#define SURVEY(level,block,message) \
    do {if(!pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_##level,block,message))return;}while(0)
    if(slots>32768u) {
        SURVEY(INFO,2u,"PFS MI survey skipped: reserved area too large.");
        return;
    }
    for(uint32_t b=map->first+map->cluster;b<map->end;b+=map->stride) {
        SURVEY(POLL,UINT32_MAX,NULL);
        if(!read_extent(probe,b,scratch,512u)) {
            SURVEY(INFO,b,"PFS MI survey: reserved slot unreadable.");
            return;
        }
        if(memcmp(scratch,"MI",2u) || word(scratch+8)!=seq)continue;
        if(pfs_reserved_free(map,(b-map->first)/map->stride)) {
            if(historical++<4u)
                SURVEY(INFO,b,"PFS free-slot MI signature: not a candidate.");
        } else {
            candidate=b;++used;
            if(used<=4u)
                SURVEY(INFO,b,"PFS allocated MI signature: not corroborated.");
        }
    }
    if(used!=1u) {
        snprintf(line,sizeof(line),"PFS MI slot %lu: %lu allocated, %lu free.",
                 (unsigned long)seq,(unsigned long)used,(unsigned long)historical);
        SURVEY(INFO,2u,line);
        SURVEY(INFO,2u,"PFS MI: no unique candidate; no repair offered.");
        return;
    }
    const uint32_t active=pages_for(pages,per_index);
    const uint32_t indexes=(word(root+4)&PFS_SUPER_INDEX)?PFS_SUPER_BITMAP_INDEXES:PFS_SMALL_BITMAP_INDEXES;
    for(uint32_t n=active;n<indexes;++n)
        if(word(root+PFS_BITMAP_INDEX_OFFSET+4u*n))goto uncorroborated;
    if(!read_extent(probe,candidate,index,map->width) || memcmp(index,"MI",2u) ||
       word(index+8)!=seq || word(index+4)>word(root+8))goto uncorroborated;
    for(uint32_t n=0;n<per_index;++n) {
        const uint32_t ptr=word(index+BITMAP_HEADER+4u*n);
        SURVEY(POLL,UINT32_MAX,NULL);
        if(n<children) {
            if(pfs_check_ref(probe,map,ptr,scratch,"BM",base+n)!=PFS_REF_OK ||
               word(scratch+4)>word(index+4))goto uncorroborated;
        } else if(ptr)goto uncorroborated;
    }

    PfsMiOverlay overlay={.source=probe->source,
        .root_word=probe->start+1024u+PFS_BITMAP_INDEX_OFFSET+4u*seq,
        .notify=notify,.context=context};
    pfs_put_word(overlay.pointer,candidate);
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(dolly_block_size(probe->source),pfs_mi_overlay_read,
         pfs_mi_leave_open,&overlay,&view)!=DOLLY_BLOCK_OK)goto uncorroborated;
    const int complete=pfs_audit_run(view,probe->start,probe->length,pfs_mi_hypothetical,
                                    &overlay,NULL,NULL,NULL,0,NULL);
    dolly_block_close(view);
    if(overlay.stopped)return;
    if(!complete || overlay.issue ||
       !read_extent(probe,candidate,scratch,map->width) || memcmp(index,scratch,map->width) ||
       !read_extent(probe,2u,scratch,512u) || memcmp(root,scratch,512u))goto uncorroborated;
    for(uint32_t off=0;off<map->bitmap_bytes;off+=512u) {
        SURVEY(POLL,UINT32_MAX,NULL);
        if(!read_extent(probe,3u+off/512u,scratch,512u) ||
           memcmp(map->bitmap+off,scratch,512u))goto uncorroborated;
    }
    SURVEY(INFO,candidate,"PFS MI: sole candidate fits surviving metadata.");
    SURVEY(INFO,candidate,"PFS MI: active generation unverified.");
    SURVEY(INFO,candidate,"PFS MI: read-only survey; no repair offered.");
    return;
uncorroborated:
    SURVEY(INFO,candidate,"PFS MI: allocated candidate not corroborated.");
    SURVEY(INFO,candidate,"PFS MI: read-only survey; no repair offered.");
#undef SURVEY
}

static int pfs_audit_run(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsCounterEvidence *evidence,
    DollyPfsBitmapEvidence *repair,DollyPfsIndexSequenceEvidence *seq_fix,int survey,
    PfsUnformatWitness *witness) {
    if(evidence)memset(evidence,0,sizeof(*evidence));
    if(seq_fix)memset(seq_fix,0,sizeof(*seq_fix));
    DollyPfs3ResizeReport stored={0};
    unsigned char root[512],*index=NULL,*bitmap=NULL,*free_data_bits=NULL,*live_data_bits=NULL;
    uint32_t super_indexes[PFS_SUPER_ANODE_INDEXES];
    PfsAuditHistory history={0};
    char line[116];
    PfsReservedMap map={0};
    DollyBlockStatus status=DOLLY_BLOCK_OK;
    uint32_t entry_count=0;
    int seq_complete=0;
    int complete=0,data_complete=0; /* 0 unverified, 1 reconciled, -1 unresolved */
    uint32_t missing_mi=0,missing_seq=0;
    uint32_t present=0,covered=0,reported=0,problems[PFS_REF_IO+1]={0};
    static const char *const reason[]={
        NULL,"missing pointer","invalid or free reserved block","wrong signature or sequence","read error"
    };
#define NOTE(level,block,message) \
    do { if(notify && !notify(context,DOLLY_PFS_AUDIT_##level,block,message))goto done; } while(0)
    if(!source || start%512u || length%512u || length/512u<4u || length/512u>DOLLY_PFS_AUDIT_MAX_BLOCKS ||
       start>dolly_block_size(source) || length>dolly_block_size(source)-start) {
        NOTE(LIMIT,UINT32_MAX,"Unsupported PFS partition geometry.");
        goto done;
    }
    const uint32_t blocks=(uint32_t)(length/512u);
    AllocationProbe probe={.source=source,.start=start,.length=length,.read_status=&status,
                           .result={.blocks=blocks,.block_bytes=512u}};
    if(!read_extent(&probe,0,root,sizeof(root))) {
        NOTE(LIMIT,0u,"Cannot read the PFS boot block.");
        goto done;
    }
    if(word(root)!=0x50465301u) {
        NOTE(ISSUE,0u,"PFS boot block has no PFS/1 signature.");
        goto done;
    }
    if(!read_extent(&probe,2u,root,sizeof(root))) {
        NOTE(LIMIT,2u,"Cannot read the PFS main root.");
        goto done;
    }
    if(word(root)==DOLLY_PFS2_ROOT_TYPE) {
        NOTE(LIMIT,2u,"PFS/2 on-disk root: this audit supports PFS/1 only.");
        goto done;
    }
    if(word(root)!=0x50465301u) {
        NOTE(ISSUE,2u,"PFS main root has no PFS/1 signature.");
        goto done;
    }
    const uint32_t options=word(root+4),last=word(root+52);
    const int super=(options&PFS_SUPER_INDEX)!=0;
    map.first=word(root+56);
    map.width=word(root+64)>>16;
    map.cluster=word(root+64)&65535u;
    if(!(options&PFS_SIZE_FIELD) || (options&PFS_LARGE_FILE) ||
       (map.width!=512u && map.width!=1024u)) {
        NOTE(LIMIT,2u,"Unsupported PFS/1 root options or reserved block width.");
        goto done;
    }
    map.stride=map.width/512u;
    if(word(root+84)!=blocks || map.first!=2u || last<map.first || last>=blocks-1u ||
       !map.cluster || map.cluster>last+1u-map.first ||
       (last+1u-map.first)%map.stride) {
        NOTE(ISSUE,2u,"PFS main root size or reserved area disagrees with the partition.");
        goto done;
    }
    map.end=last+1u;
    const uint32_t coverage=(map.width-BITMAP_HEADER)*8u;
    const uint32_t per_index=(map.width-BITMAP_HEADER)/4u;
    const uint32_t pages=pages_for(blocks-map.end,coverage);
    const uint32_t active_indexes=pages_for(pages,per_index);
    const uint32_t root_indexes=super?PFS_SUPER_BITMAP_INDEXES:PFS_SMALL_BITMAP_INDEXES;
    if(active_indexes>root_indexes) {
        NOTE(LIMIT,2u,"PFS data bitmap exceeds the supported index layout.");
        goto done;
    }
    if(seq_fix) {
        /* No nonzero pointers outside known geometry. The active root
         * must give an unambiguous owner for each legitimate group. */
        for(uint32_t n=active_indexes;n<root_indexes;++n)
            if(word(root+PFS_BITMAP_INDEX_OFFSET+4u*n))goto done;
    }
    NOTE(INFO,2u,super?"PFS/1 root: super index.":"PFS/1 root: compact index.");
    uint32_t reserved_free;
    const char *why=pfs_read_reserved_map(&probe,&map,&reserved_free);
    if(why) {
        if(status!=DOLLY_BLOCK_OK) {
            NOTE(LIMIT,3u,"Cannot read the PFS reserved bitmap.");
        } else if(!map.bitmap && !strncmp(why,"Not enough memory",17u)) {
            NOTE(LIMIT,3u,why);
        } else {
            NOTE(ISSUE,3u,why);
        }
        goto done;
    }
    map.claimed=calloc(pages_for((map.end-map.first)/map.stride,8u),1u);
    if(!map.claimed) {
        NOTE(LIMIT,UINT32_MAX,"Not enough memory to account for PFS reserved metadata.");
        goto done;
    }
    for(uint32_t b=map.first;b<map.first+map.cluster;b+=map.stride)
        (void)pfs_claim_reserved(&map,b);
    snprintf(line,sizeof(line),"PFS reserved free: observed %lu, declared %lu metadata blocks.",
             (unsigned long)reserved_free,(unsigned long)word(root+60));
    if(reserved_free!=word(root+60)){NOTE(ISSUE,3u,line);}
    else {NOTE(INFO,3u,line);}
    index=malloc(map.width);
    bitmap=malloc(map.width);
    if(!index || !bitmap) {
        NOTE(LIMIT,UINT32_MAX,"Not enough memory for the PFS allocation audit.");
        goto done;
    }
    int extension_ok=1,pending=0,stored_geometry_ok=!(options&PFS_STORED_GEOMETRY);
    history.unsupported=(options&PFS_DELDIR) && !(options&PFS_EXTENDED_DELDIR);
    const uint32_t extension=word(root+88);
    if(options&PFS_ROOT_EXTENSION) {
        status=DOLLY_BLOCK_OK;
        if(!pfs_reserved_used(&map,extension)) {
            NOTE(ISSUE,2u,"PFS root extension is missing or not marked reserved and in use.");
            extension_ok=0;
        } else if(!read_extent(&probe,extension,index,map.width)) {
            NOTE(LIMIT,extension,"Cannot read the PFS root extension.");
            extension_ok=0;
        } else if(memcmp(index,"EX",2)) {
            NOTE(ISSUE,extension,"PFS root extension has an invalid signature.");
            extension_ok=0;
        } else {
            (void)pfs_claim_reserved(&map,extension);
            if(options&PFS_STORED_GEOMETRY) {
                pfs_audit_stored_geometry(index,root,512u,&stored);
                stored_geometry_ok=stored.stored_geometry_valid;
            }
            if(super)
                for(unsigned n=0;n<PFS_SUPER_ANODE_INDEXES;++n)
                    super_indexes[n]=word(index+PFS_SUPER_ANODE_INDEX_OFFSET+n*4u);
            if((options&PFS_DELDIR) && (options&PFS_EXTENDED_DELDIR)) {
                history.count=(uint32_t)index[54]<<8 | index[55];
                if(history.count>DOLLY_PFS3_DELDIR_BLOCK_LIMIT || (history.count && map.width<1024u))
                    history.unsupported=1;
                else
                    for(uint32_t n=0;n<history.count;++n)history.blocks[n]=word(index+144u+4u*n);
            }
            pending=word(index+28)!=0;
            if(pending) {
                snprintf(line,sizeof(line),"PFS postponed operation ID %lu; not replayed.",
                         (unsigned long)word(index+28));
                NOTE(ISSUE,extension,line);
            } else {
                NOTE(INFO,extension,"PFS root extension readable; no postponed operation recorded.");
            }
        }
    } else if(extension || super || (options&(PFS_STORED_GEOMETRY|PFS_EXTENDED_DELDIR))) {
        NOTE(ISSUE,2u,"PFS root options and extension pointer disagree.");
        extension_ok=0;
    } else {
        NOTE(INFO,2u,"PFS root has no extension.");
    }
    if(extension_ok && !pending && (options&PFS_HARDDISK))
        free_data_bits=malloc(pages_for(blocks-map.end,8u));
    NOTE(BITMAP_PHASE,UINT32_MAX,NULL);
    for(uint32_t base=0;base<pages;base+=per_index) {
        const uint32_t seq=base/per_index;
        const uint32_t idx=word(root+PFS_BITMAP_INDEX_OFFSET+4u*seq);
        const uint32_t count=pages-base<per_index?pages-base:per_index;
        const PfsAuditRef mi=pfs_check_ref(&probe,&map,idx,index,"MI",seq);
        int check_group=0;
        if(seq_fix && mi==PFS_REF_BAD_HEADER && !memcmp(index,"MI",2) &&
           !seq_fix->sector && word(index+8)>=active_indexes &&
           word(index+4)<=word(root+8)) {
            /* The index is already linked and allocated, and its old
             * ordinal cannot describe a different live index slot. */
            check_group=1;
            seq_fix->sector=idx;seq_fix->width=map.width;seq_fix->expected=seq;
            memcpy(seq_fix->index,index,map.width);
            for(uint32_t j=count;j<per_index;++j)
                if(word(index+BITMAP_HEADER+4u*j))goto done;
            NOTE(ISSUE,idx,"PFS rooted data bitmap index has an invalid sequence.");
        } else if(mi!=PFS_REF_OK) {
            if(mi==PFS_REF_MISSING) {++missing_mi;missing_seq=seq;}
            ++problems[mi];
            if(reported++<8u) {
                snprintf(line,sizeof(line),"PFS data bitmap index %lu: %s.",
                         (unsigned long)seq,reason[mi]);
                if(mi==PFS_REF_IO){NOTE(LIMIT,idx,line);}
                else {NOTE(ISSUE,idx?idx:2u,line);}
            }
            continue;
        }
        if(!pfs_claim_reserved(&map,idx) && seq_fix)goto done;
        for(uint32_t j=0;j<count;++j) {
            const uint32_t page=word(index+BITMAP_HEADER+4u*j);
            const PfsAuditRef bm=pfs_check_ref(&probe,&map,page,bitmap,"BM",base+j);
            if(bm!=PFS_REF_OK) {
                ++problems[bm];
                if(reported++<8u) {
                    snprintf(line,sizeof(line),"PFS data bitmap page %lu: %s.",
                             (unsigned long)(base+j),reason[bm]);
                    if(bm==PFS_REF_IO){NOTE(LIMIT,page,line);}
                    else {NOTE(ISSUE,page?page:idx,line);}
                }
                continue;
            }
            if(!pfs_claim_reserved(&map,page) && seq_fix)goto done;
            if(check_group && word(bitmap+4)>word(index+4))goto done;
            const uint32_t first=map.end+(base+j)*coverage;
            const uint32_t span=blocks-first<coverage?blocks-first:coverage;
            count_page(&probe,bitmap+BITMAP_HEADER,first,coverage);
            if(free_data_bits)
                memcpy(free_data_bits+(first-map.end)/8u,bitmap+BITMAP_HEADER,pages_for(span,8u));
            covered+=span;
            ++present;
        }
    }
    if(reported>8u) {
        snprintf(line,sizeof(line),"PFS index/page problems: %lu missing, %lu invalid, %lu unreadable (8 shown).",
                 (unsigned long)problems[PFS_REF_MISSING],
                 (unsigned long)(problems[PFS_REF_OUTSIDE_OR_FREE]+problems[PFS_REF_BAD_HEADER]),
                 (unsigned long)problems[PFS_REF_IO]);
        NOTE(INFO,UINT32_MAX,line);
    }
    snprintf(line,sizeof(line),"PFS data bitmap coverage: %lu/%lu pages, %lu/%lu blocks.",
             (unsigned long)present,(unsigned long)pages,(unsigned long)covered,
             (unsigned long)(blocks-map.end));
    NOTE(INFO,UINT32_MAX,line);
    const uint32_t free_data=covered-probe.result.occupied;
    const uint32_t recorded_data_free=word(root+68);
    const int data_counter_differs=present==pages && free_data!=recorded_data_free;
    snprintf(line,sizeof(line),"PFS data free: %s %lu, declared %lu blocks.",
             present==pages?"observed":"partially observed",(unsigned long)free_data,
             (unsigned long)recorded_data_free);
    if(data_counter_differs) {
        NOTE(ISSUE,2u,line);
    } else {
        NOTE(INFO,2u,line);
    }
    if(present!=pages) {
        NOTE(LIMIT,UINT32_MAX,"PFS data allocation incomplete; uncovered blocks have unknown status.");
    }
    if(!extension_ok || pending || present!=pages) {
        NOTE(INFO,UINT32_MAX,"PFS live tree not checked: allocation metadata is incomplete or pending.");
    } else if(!(options&PFS_HARDDISK)) {
        NOTE(LIMIT,2u,"PFS live tree not checked: unsupported non-harddisk layout.");
    } else if(!free_data_bits) {
        NOTE(LIMIT,UINT32_MAX,"Not enough memory to retain the PFS data bitmap for ownership checks.");
    } else {
        NOTE(ENTRIES_PHASE,UINT32_MAX,NULL);
        if(pfs_walk_reserved_indexes(&probe,&map,root,super?super_indexes:NULL,
                                     index,bitmap,notify,context))
            complete=pfs_audit_tree(&probe,&map,root,super?super_indexes:NULL,free_data_bits,
                                    &history,bitmap,index,&data_complete,repair?&live_data_bits:NULL,
                                    witness?&entry_count:NULL,notify,context,witness?witness->review:NULL,
                                    witness?witness->census:NULL);
    }
    if(survey && missing_mi==1u && reported==1u && extension_ok && !pending &&
       stored_geometry_ok && reserved_free==word(root+60) && (options&PFS_HARDDISK)) {
        const uint64_t cylinder=(uint64_t)stored.stored_heads*stored.stored_blocks_per_track;
        if(!(options&PFS_STORED_GEOMETRY) || (cylinder && !(start/512u%cylinder) &&
             start/512u/cylinder==stored.stored_low_cyl)) {
            free(free_data_bits);free_data_bits=NULL;
            pfs_survey_missing_mi(&probe,&map,root,missing_seq,pages,index,bitmap,notify,context);
        }
    }
    if(!data_complete) {
        snprintf(line,sizeof(line),"PFS data ownership coverage is partial: %lu allocated in %lu/%lu mapped blocks.",
                 (unsigned long)probe.result.occupied,(unsigned long)covered,(unsigned long)(blocks-map.end));
        NOTE(INFO,UINT32_MAX,line);
    }
    complete=pfs_report_reserved(&map,reserved_free,complete,notify,context);
    if(complete && data_complete<0) {
        complete=0;
        NOTE(LIMIT,UINT32_MAX,"PFS data ownership reconciliation is incomplete.");
    }
    complete=complete && data_complete==1;
    if(seq_fix) {
        const uint64_t cylinder=(uint64_t)stored.stored_heads*stored.stored_blocks_per_track;
        if(!complete || !seq_fix->sector || data_counter_differs ||
           reserved_free!=word(root+60) || !stored_geometry_ok ||
           ((options&PFS_STORED_GEOMETRY) && (!cylinder || start/512u%cylinder ||
                   start/512u/cylinder!=stored.stored_low_cyl))) {
            seq_fix->width=0;
        } else {
            memcpy(seq_fix->root,root,sizeof(root));
            seq_complete=1;
        }
    }
    if(repair && complete && live_data_bits && reserved_free==word(root+60) && stored_geometry_ok) {
        if(options&PFS_STORED_GEOMETRY) {
            const uint64_t cylinder=(uint64_t)stored.stored_heads*stored.stored_blocks_per_track;
            if(!cylinder || start/512u%cylinder ||
               start/512u/cylinder!=stored.stored_low_cyl)goto done;
        }
        uint32_t used=0;
        for(uint32_t base=0;base<pages;base+=per_index) {
            NOTE(POLL,UINT32_MAX,NULL);
            const uint32_t seq=base/per_index;
            const uint32_t idx=word(root+PFS_BITMAP_INDEX_OFFSET+4u*seq);
            if(pfs_check_ref(&probe,&map,idx,index,"MI",seq)!=PFS_REF_OK)goto done;
            const uint32_t n=pages-base<per_index?pages-base:per_index;
            for(uint32_t j=0;j<n;++j) {
                NOTE(POLL,UINT32_MAX,NULL);
                const uint32_t bit=(base+j)*coverage;
                const uint32_t first=map.end+bit;
                const uint32_t span=blocks-first<coverage?blocks-first:coverage;
                const unsigned char *live=live_data_bits+bit/8u,*free_map=free_data_bits+bit/8u;
                const uint32_t bytes=pages_for(span,8u);
                unsigned diff=0;
                for(uint32_t k=0;k<bytes;++k)diff|=live[k]&free_map[k];
                if(!diff)continue;
                const uint32_t page=word(index+BITMAP_HEADER+4u*j);
                if(pfs_check_ref(&probe,&map,page,bitmap,"BM",base+j)!=PFS_REF_OK ||
                   memcmp(bitmap+BITMAP_HEADER,free_map,bytes))goto done;
                unsigned char before[512];
                for(uint32_t sector=0;sector<map.stride;++sector) {
                    const uint32_t lo=sector?sector*512u-BITMAP_HEADER:0u;
                    const uint32_t hi=(sector+1u)*512u-BITMAP_HEADER;
                    unsigned char *part=bitmap+sector*512u;
                    memcpy(before,part,512u);
                    for(uint32_t k=lo;k<bytes && k<hi;++k) {
                        unsigned bits=live[k]&free_map[k];
                        bitmap[BITMAP_HEADER+k]&=(unsigned char)~bits;
                        for(;bits;bits&=bits-1u)++used;
                    }
                    if(memcmp(before,part,512u) &&
                       !repair->patch(repair->context,page+sector,before,part))goto done;
                }
            }
        }
        if(!used || used>free_data || free_data-used<word(root+72) ||
           !read_extent(&probe,2u,index,sizeof(root)) || memcmp(root,index,sizeof(root)))goto done;
        NOTE(ISSUE,2u,"PFS live file data blocks are incorrectly marked free.");
        const uint32_t corrected=free_data-used;
        if(corrected!=recorded_data_free) {
            root[68]=(unsigned char)(corrected>>24);root[69]=(unsigned char)(corrected>>16);
            root[70]=(unsigned char)(corrected>>8);root[71]=(unsigned char)corrected;
            if(!repair->patch(repair->context,2u,index,root))goto done;
        }
        if(!pfs_reserved_note(notify,context,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))goto done;
        repair->newly_used=used;
        goto done;
    }
    if(witness && complete && !data_counter_differs && reserved_free==word(root+60) &&
       !pending && stored_geometry_ok &&
       read_extent(&probe,2u,index,sizeof(root)) && !memcmp(root,index,sizeof(root))) {
        const uint64_t cylinder=(uint64_t)stored.stored_heads*stored.stored_blocks_per_track;
        if(!(options&PFS_STORED_GEOMETRY) ||
           (cylinder && start/512u%cylinder==0 && start/512u/cylinder==stored.stored_low_cyl))
            *witness=(PfsUnformatWitness){map.first,map.end,map.width,map.cluster,
                                         entry_count,probe.result.occupied,options,witness->review,witness->census};
    }
    /* Report evidence only; Disk Vet separately binds it to the image
     * partition and checks a clean overlay before creating a copy plan. */
    if(data_counter_differs) {
        NOTE(POLL,UINT32_MAX,NULL);
        if(!complete || reserved_free!=word(root+60) || !stored_geometry_ok || free_data<word(root+72)) {
            NOTE(INFO,2u,"PFS free-block counter preview withheld: not an isolated, verified mismatch.");
        } else if(!read_extent(&probe,2u,index,sizeof(root)) || memcmp(root,index,sizeof(root))) {
            complete=0;
            NOTE(LIMIT,2u,"Cannot reverify the unchanged PFS root; no counter preview.");
        } else {
            NOTE(POLL,UINT32_MAX,NULL);
            snprintf(line,sizeof(line),"PFS data free counter preview: %lu -> %lu blocks (no write).",
                     (unsigned long)recorded_data_free,(unsigned long)free_data);
            NOTE(INFO,2u,line);
            if(evidence) {
                memcpy(evidence->root,root,sizeof(root));
                evidence->observed=free_data;
                evidence->has_stored_geometry=(options&PFS_STORED_GEOMETRY)!=0;
                evidence->stored_heads=stored.stored_heads;
                evidence->stored_track=stored.stored_blocks_per_track;
                evidence->stored_low_cyl=stored.stored_low_cyl;
            }
        }
    }
done:
    free(map.claimed);
    free(free_data_bits);
    free(live_data_bits);
    free(map.bitmap);
    free(index);
    free(bitmap);
#undef NOTE
    if(seq_fix) {
        if(!seq_complete)memset(seq_fix,0,sizeof(*seq_fix));
        return seq_complete;
    }
    return repair?repair->newly_used!=0:complete;
}

int dolly_pfs3_audit_counter(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsCounterEvidence *evidence) {
    return pfs_audit_run(source,start,length,notify,context,evidence,NULL,NULL,0,NULL);
}

int dolly_pfs3_audit_bitmap(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsBitmapEvidence *repair) {
    if(!repair || !repair->patch)return 0;
    repair->newly_used=0;
    return pfs_audit_run(source,start,length,notify,context,NULL,repair,NULL,0,NULL);
}

int dolly_pfs3_audit_index_sequence(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsIndexSequenceEvidence *seq_fix) {
    return seq_fix && pfs_audit_run(source,start,length,notify,context,NULL,NULL,seq_fix,0,NULL);
}

int dolly_pfs3_audit_with_missing_mi_survey(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context) {
    return pfs_audit_run(source,start,length,notify,context,NULL,NULL,NULL,1,NULL);
}

int dolly_pfs3_audit(DollyBlockSource *source,uint64_t start,uint64_t length,
                     DollyPfsAuditNotify notify,void *context) {
    return dolly_pfs3_audit_counter(source,start,length,notify,context,NULL);
}

typedef struct PfsDeletedBitmap {
    unsigned char *bits;
    uint32_t page;
} PfsDeletedBitmap;

/* Deleted data can be allocated to another file while its anodes still exist. */
static int pfs_deleted_extent(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,PfsDeletedBitmap *cache,uint32_t first,uint32_t count,int *reused) {
    const uint32_t coverage=(map->width-BITMAP_HEADER)*8u;
    const uint32_t per_index=(map->width-BITMAP_HEADER)/4u;
    uint32_t offset=first-map->end;
    while(count) {
        uint32_t page=offset/coverage,bit=offset%coverage;
        uint32_t span=coverage-bit;
        if(span>count)span=count;
        if(cache->page!=page) {
            uint32_t group=page/per_index;
            uint32_t index=word(root+PFS_BITMAP_INDEX_OFFSET+4u*group);
            if(!pfs_read_metadata(probe,map,index,cache->bits,"MI") || word(cache->bits+8)!=group)
                return 0;
            uint32_t address=word(cache->bits+BITMAP_HEADER+4u*(page%per_index));
            if(!pfs_read_metadata(probe,map,address,cache->bits,"BM") || word(cache->bits+8)!=page)
                return 0;
            cache->page=page;
        }
        const unsigned char *bits=cache->bits+BITMAP_HEADER;
        uint32_t end=bit+span;
        /* Skip whole free bytes and mask the partial bytes at either end. */
        for(uint32_t pos=bit;pos<end;) {
            uint32_t byte_start=pos&~7u,byte_end=byte_start+8u;
            if(byte_end>end)byte_end=end;
            unsigned mask=(255u>>(pos-byte_start)) & (255u<<(byte_start+8u-byte_end));
            if((bits[pos/8u] & mask)!=mask) {
                *reused=1;
                return 1;
            }
            pos=byte_end;
        }
        offset+=span;
        count-=span;
    }
    return 1;
}

/* Return the selected on-disk anode in the caller's cached AB block. */
static const unsigned char *pfs_get_anode(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,unsigned char *work,
    uint32_t *loaded_seq,uint32_t nr,uint32_t *physical) {
    const uint32_t nodes=(map->width-16u)/12u,per_index=(map->width-BITMAP_HEADER)/4u;
    const uint32_t options=word(root+4);
    const int split=(options&PFS_SPLIT_ANODES)!=0;
    uint32_t seq=split?nr>>16:nr/nodes,slot=split?nr&65535u:nr%nodes;
    if(seq>UINT16_MAX || slot>=nodes)return NULL;
    if(seq!=*loaded_seq) {
        uint32_t idx=seq/per_index,address;
        if(super_indexes) {
            uint32_t super=idx/per_index;
            if(super>=PFS_SUPER_ANODE_INDEXES ||
               !pfs_read_metadata(probe,map,super_indexes[super],work,"SB") || word(work+8)!=super)
                return NULL;
            address=word(work+BITMAP_HEADER+4u*(idx%per_index));
        } else {
            if(idx>=99u)return NULL;
            address=word(root+PFS_ANODE_INDEX_OFFSET+4u*idx);
        }
        if(!pfs_read_metadata(probe,map,address,work,"IB") || word(work+8)!=idx)return NULL;
        uint32_t block=word(work+BITMAP_HEADER+4u*(seq%per_index));
        if(!pfs_read_metadata(probe,map,block,work,"AB") || word(work+8)!=seq)return NULL;
        *loaded_seq=seq;
        if(physical)*physical=block;
    }
    return work+16u+12u*slot;
}

static int pfs_file_chain(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,const unsigned char *entry,
    unsigned char *work,PfsDeletedBitmap *cache,int *outside,int *reused,uint32_t *tail) {
    uint32_t nr=word(entry),remaining=pages_for(word(entry+4),512u);
    uint32_t anchor=nr,span=1,steps=0,loaded_seq=UINT32_MAX;
    if(!(word(root+4)&PFS_HARDDISK))return 0;
    while(nr) {
        if(nr<PFS_FIRST_USER_ANODE)return 0;
        const unsigned char *anode=pfs_get_anode(probe,map,root,super_indexes,work,&loaded_seq,nr,NULL);
        if(!anode)return 0;
        uint32_t count=word(anode),first=word(anode+4),next=word(anode+8);
        if(!count) {
            if(remaining || next || nr!=word(entry))return 0;
            *tail=nr;
            return 1;
        }
        if(count>remaining || first<map->end || first>=probe->result.blocks ||
           count>probe->result.blocks-first)return 0;
        if(cache && !*reused && !pfs_deleted_extent(probe,map,root,cache,first,count,reused))return 0;
        if(first+count>probe->destination)*outside=1;
        remaining-=count;
        if(!next) {
            if(remaining)return 0;
            *tail=nr;
            return 1;
        }
        /* Detect cycles without rereads or retaining an anode table. */
        if(next==anchor || (next && !remaining))return 0;
        if(++steps==span) {
            anchor=next;
            span*=2u;
            steps=0;
        }
        nr=next;
    }
    return 0;
}

/* Inspect allocated directory blocks conservatively, including blocks whose
 * reachability has not yet been established. */
/* PFS3AIO packs the high and low words of the target anode backwards
 * from the trailing extension flags (bits 0 and 1). */
static int pfs_link_fields(const unsigned char *entry,uint32_t *target) {
    const uint32_t length=entry[0],comment=18u+entry[17];
    *target=0;
    if(comment>=length)return 0;
    const uint32_t start=(20u+entry[17]+entry[comment])&~1u;
    if(start==length)return 1;
    if(start+2u>length)return 0;
    uint32_t pos=length-2u,flags=(uint32_t)entry[pos]<<8|entry[pos+1],link=0;
    for(unsigned i=0;i<11u;++i) {
        if(!(flags&(1u<<i)))continue;
        if(pos<start+2u)return 0;
        pos-=2u;
        uint32_t value=(uint32_t)entry[pos]<<8|entry[pos+1];
        if(i==0)link=value<<16;
        if(i==1)link|=value;
    }
    *target=link;
    return 1;
}

static uint32_t pfs_link_target(const unsigned char *entry) {
    uint32_t target;
    return pfs_link_fields(entry,&target)?target:0;
}

static uint32_t pfs_find_link_backref(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,unsigned char *work,
    uint32_t owner,uint32_t target,unsigned type) {
    unsigned char *directory=malloc(map->width);
    if(!directory)return 0;
    uint32_t result=0,loaded=UINT32_MAX,nr=owner;
    uint32_t budget=(map->end-map->first)/(map->width/512u);
    while(nr && budget--) {
        const unsigned char *anode=pfs_get_anode(probe,map,root,super_indexes,work,&loaded,nr,NULL);
        if(!anode || word(anode)!=1u)break;
        uint32_t next=word(anode+8);
        if(!pfs_read_metadata(probe,map,word(anode+4),directory,"DB") ||
           word(directory+12)!=owner)break;
        for(uint32_t at=20u;directory[at];at+=directory[at]) {
            const unsigned char *entry=directory+at;
            uint32_t length=entry[0];
            if(length<20u || (length&1u) || length>=map->width-at ||
               !entry[17] || entry[17]>length-19u)goto done;
            if(word(entry+2)==target) {
                if(type==PFS_ENTRY_LINK_DIRECTORY?entry[1]==PFS_ENTRY_DIRECTORY:
                   (entry[1]==PFS_ENTRY_FILE || entry[1]==PFS_ENTRY_ROLLOVER || entry[1]==3u))
                    result=pfs_link_target(entry);
                goto done;
            }
        }
        if(next && next<PFS_FIRST_USER_ANODE)break;
        nr=next;
    }
done:
    free(directory);
    return result;
}

static uint32_t pfs_audit_hard_link(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,const unsigned char *entry,
    unsigned char *work,uint32_t owner,const uint32_t *tails,uint32_t tail_count) {
    uint32_t target=pfs_link_target(entry),nr=word(entry+2),loaded=UINT32_MAX;
    if(!(word(root+4)&PFS_DIR_EXTENSION) || target<PFS_FIRST_USER_ANODE || nr<PFS_FIRST_USER_ANODE)
        return DOLLY_PFS3_RESIZE_DELETED_MAP;
    const unsigned char *node=pfs_get_anode(probe,map,root,super_indexes,work,&loaded,nr,NULL);
    if(!node || word(node)<PFS_ROOT_ANODE || word(node+4)!=owner)
        return DOLLY_PFS3_RESIZE_DELETED_MAP;
    uint32_t target_dir=word(node);
    uint32_t link=nr;
    nr=pfs_find_link_backref(probe,map,root,super_indexes,work,target_dir,target,entry[1]);
    if(nr<PFS_FIRST_USER_ANODE)return DOLLY_PFS3_RESIZE_DELETED_MAP;
    loaded=UINT32_MAX; /* The target lookup reused the AB buffer. */
    int found=0;
    uint32_t anchor=nr,span=1,steps=0;
    while(nr) {
        for(uint32_t i=0;i<tail_count;++i)
            if(tails[i]==nr || tails[i]==target)return DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE;
        node=pfs_get_anode(probe,map,root,super_indexes,work,&loaded,nr,NULL);
        if(!node || word(node)!=target_dir || word(node+4)<PFS_ROOT_ANODE)
            return DOLLY_PFS3_RESIZE_DELETED_MAP;
        if(nr==link)found=1;
        uint32_t next=word(node+8);
        if(next && (next<PFS_FIRST_USER_ANODE || next==anchor))return DOLLY_PFS3_RESIZE_DELETED_MAP;
        if(++steps==span) { anchor=next; span*=2u; steps=0; }
        nr=next;
    }
    return found?0:DOLLY_PFS3_RESIZE_DELETED_MAP;
}

static uint32_t pfs_audit_live_files(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,unsigned char *directory,
    unsigned char *work,const uint32_t *tails,uint32_t tail_count,DollyPfs3ResizeReport *resize) {
    const uint32_t stride=map->width/512u;
    for(uint32_t block=map->first+map->cluster;block<map->end;block+=stride) {
        if(pfs_reserved_free(map,(block-map->first)/stride))continue;
        if(!read_extent(probe,block,directory,map->width))return DOLLY_PFS3_RESIZE_DELETED_MAP;
        if(memcmp(directory,"DB",2))continue;
        for(uint32_t at=20u;at<map->width;) {
            const unsigned char *entry=directory+at;
            uint32_t length=entry[0];
            if(!length)break;
            if(length<20u || (length&1u) || length>=map->width-at ||
               !entry[17] || entry[17]>length-19u)
                return DOLLY_PFS3_RESIZE_DELETED_MAP;
            /* Rollover entries store the physical size in fsize. Their
             * virtual size is in the extended directory fields. */
            if(entry[1]==PFS_ENTRY_FILE || entry[1]==PFS_ENTRY_ROLLOVER) {
                uint32_t tail;
                int outside=0,reused=0;
                if(!pfs_file_chain(probe,map,root,super_indexes,entry+2,work,NULL,&outside,&reused,&tail))
                    return DOLLY_PFS3_RESIZE_DELETED_MAP;
                for(uint32_t i=0;i<tail_count;++i)
                    if(tails[i]==tail)return DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE;
            } else if(entry[1]!=PFS_ENTRY_DIRECTORY) {
                if(entry[1]==PFS_ENTRY_LINK_FILE || entry[1]==PFS_ENTRY_LINK_DIRECTORY) {
                    uint32_t issue=pfs_audit_hard_link(probe,map,root,super_indexes,entry,work,
                        word(directory+12),tails,tail_count);
                    if(issue)return issue;
                } else if(resize->special_entries_unchecked<UINT32_MAX)
                    ++resize->special_entries_unchecked;
            }
            at+=length;
        }
    }
    return 0;
}

typedef struct PfsDirectoryRef {
    uint32_t head,parent;
} PfsDirectoryRef;

enum { PFS_AUDIT_ANODES=4096, PFS_AUDIT_DIRS=4096 };

typedef struct PfsTreeAudit {
    const AllocationProbe *probe;
    const PfsReservedMap *map;
    const unsigned char *root,*free_data;
    const uint32_t *super_indexes;
    unsigned char *work,*seen_data;
    uint32_t loaded_seq,loaded_physical,*anodes,anodes_used;
    PfsRelocationCensus *census;
    DollyPfsAuditNotify notify;
    void *context;
    int allow_bad_free_bits;
} PfsTreeAudit;

static int pfs_tree_note(const PfsTreeAudit *t,DollyPfsAuditLevel l,uint32_t b,const char *s) {
    return !t->notify || t->notify(t->context,l,b,s);
}

static uint32_t pfs_tree_anode_slot(const PfsTreeAudit *t,uint32_t nr) {
    const uint32_t hash=nr*UINT32_C(2654435761);
    uint32_t slot=(hash^(hash>>16u))&(2u*PFS_AUDIT_ANODES-1u);
    while(t->anodes[slot] && t->anodes[slot]!=nr)slot=(slot+1u)&(2u*PFS_AUDIT_ANODES-1u);
    return slot;
}

/* Check identity before following a link. Shared nodes (even empty file
 * heads) and loops are not accepted as separate live owners. */
static const unsigned char *pfs_tree_anode(PfsTreeAudit *t,uint32_t nr,uint32_t where) {
    const unsigned char *anode;
    if(nr<PFS_ROOT_ANODE)goto invalid;
    const uint32_t slot=pfs_tree_anode_slot(t,nr);
    if(t->anodes[slot]) {
        (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_ISSUE,where,"PFS live anode is shared or forms a loop.");
        return NULL;
    }
    if(t->anodes_used==PFS_AUDIT_ANODES) {
        (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,where,"PFS live anode audit limit reached.");
        return NULL;
    }
    *t->probe->read_status=DOLLY_BLOCK_OK;
    anode=pfs_get_anode(t->probe,t->map,t->root,t->super_indexes,t->work,&t->loaded_seq,nr,&t->loaded_physical);
    if(!anode) {
        if(*t->probe->read_status!=DOLLY_BLOCK_OK) {
            (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,where,"Cannot read linked PFS anode metadata.");
            return NULL;
        }
        goto invalid;
    }
    t->anodes[slot]=nr;
    ++t->anodes_used;
    return anode;
invalid:
    (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_ISSUE,where,"Invalid PFS live anode or index reference.");
    return NULL;
}

static int pfs_tree_claim(PfsTreeAudit *t,uint32_t first,uint32_t count) {
    uint32_t bit=first-t->map->end,end=bit+count;
    while(bit<end) {
        const uint32_t byte=bit/8u,next=(bit&~7u)+8u;
        const uint32_t stop=next<end?next:end;
        const unsigned mask=(255u>>(bit%8u)) & (255u<<(next-stop));
        const unsigned free=t->allow_bad_free_bits?0u:t->free_data[byte]&mask;
        const unsigned overlap=t->seen_data[byte]&mask;
        if(free || overlap) {
            for(;bit<stop;++bit) {
                const unsigned test=128u>>(bit%8u);
                if((free|overlap)&test) {
                    (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_ISSUE,t->map->end+bit,
                        overlap&test?"PFS live file data overlaps an already claimed block.":
                                     "PFS live file claims a block marked free in the data bitmap.");
                    return 0;
                }
            }
        }
        t->seen_data[byte]|=(unsigned char)mask;
        bit=stop;
        if(!(bit&4095u) && !pfs_tree_note(t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return 0;
    }
    return 1;
}

static int pfs_tree_file(PfsTreeAudit *t,const unsigned char *entry,uint32_t where) {
    const uint32_t head=word(entry+2),blocks=t->probe->result.blocks;
    uint32_t nr=head,remaining=pages_for(word(entry+6),512u);
    if(nr<PFS_FIRST_USER_ANODE)goto invalid;
    while(nr) {
        if(nr<PFS_FIRST_USER_ANODE)goto invalid;
        if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return 0;
        const unsigned char *anode=pfs_tree_anode(t,nr,where);
        if(!anode)return 0;
        const uint32_t count=word(anode),first=word(anode+4),next=word(anode+8);
        if(!count) {
            if(!remaining && nr==head && !next)return 1;
            goto invalid;
        }
        if(count>remaining || first<t->map->end || first>=blocks || count>blocks-first)
            goto invalid;
        if(!pfs_tree_claim(t,first,count))return 0;
        if(t->census) {
            if(t->census->count==t->census->capacity)return 0;
            t->census->extents[t->census->count++]=(PfsRelocationExtent){
                first,count,t->loaded_physical,(uint32_t)(anode-t->work)+4u};
        }
        remaining-=count;
        if(!next && !remaining)return 1;
        nr=next;
    }
invalid:
    (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_ISSUE,where,"PFS file anode extent or chain length is invalid.");
    return 0;
}

enum { PFS_HISTORY_RUNS=256, PFS_HISTORY_STEPS=16384, PFS_HISTORY_EXAMPLES=8 };
typedef struct PfsHistoryRun {uint32_t first,count;} PfsHistoryRun;
typedef struct PfsHistoryCounts {uint32_t live,free,unknown;} PfsHistoryCounts;
typedef enum PfsHistoryResult {
    PFS_HISTORY_OK,PFS_HISTORY_UNVERIFIED,PFS_HISTORY_LIVE_ANODE,
    PFS_HISTORY_IO,PFS_HISTORY_LIMIT,PFS_HISTORY_STOP
} PfsHistoryResult;

static int pfs_history_order(const void *a,const void *b) {
    const uint32_t first=((const PfsHistoryRun *)a)->first;
    const uint32_t second=((const PfsHistoryRun *)b)->first;
    return first<second?-1:first>second;
}

static unsigned pfs_pop_byte(unsigned bits) {
    bits-=((bits>>1u)&0x55u);
    bits=(bits&0x33u)+((bits>>2u)&0x33u);
    return (bits+(bits>>4u))&15u;
}

/* Validate the entire detached chain before reporting it. A reference
 * through a currently owned anode is not evidence of its former layout.
 * The bitmap and ownership bits were collected by the current audit. */
static PfsHistoryResult pfs_history_chain(PfsTreeAudit *t,const unsigned char *entry,
    PfsHistoryRun *runs,uint32_t *steps,uint32_t *budget,PfsHistoryCounts *counted) {
    const uint32_t head=word(entry),blocks=t->probe->result.blocks;
    const uint32_t total=pages_for(word(entry+4),512u);
    uint32_t nr=head,remaining=total,n=0;
    while(nr) {
        if(nr<PFS_FIRST_USER_ANODE)return PFS_HISTORY_UNVERIFIED;
        if(t->anodes[pfs_tree_anode_slot(t,nr)])return PFS_HISTORY_LIVE_ANODE;
        if(!*steps || n==PFS_HISTORY_RUNS)return PFS_HISTORY_LIMIT;
        --*steps;
        if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return PFS_HISTORY_STOP;
        *t->probe->read_status=DOLLY_BLOCK_OK;
        const unsigned char *anode=pfs_get_anode(t->probe,t->map,t->root,t->super_indexes,
                                                  t->work,&t->loaded_seq,nr,NULL);
        if(!anode)return *t->probe->read_status==DOLLY_BLOCK_OK?PFS_HISTORY_UNVERIFIED:PFS_HISTORY_IO;
        const uint32_t count=word(anode),first=word(anode+4),next=word(anode+8);
        if(!count) {
            if(!total && nr==head && !next)return PFS_HISTORY_OK;
            return PFS_HISTORY_UNVERIFIED;
        }
        if(count>remaining || first<t->map->end || first>=blocks || count>blocks-first)
            return PFS_HISTORY_UNVERIFIED;
        runs[n++]=(PfsHistoryRun){first,count};
        remaining-=count;
        if((!remaining)!=(next==0u))return PFS_HISTORY_UNVERIFIED;
        nr=next;
    }
    if(!n || remaining)return PFS_HISTORY_UNVERIFIED;
    qsort(runs,n,sizeof(*runs),pfs_history_order);
    for(uint32_t i=1;i<n;++i)
        if(runs[i].first-runs[i-1u].first<runs[i-1u].count)return PFS_HISTORY_UNVERIFIED;
    if(total>*budget)return PFS_HISTORY_LIMIT;
    *budget-=total;
    for(uint32_t i=0;i<n;++i) {
        uint32_t bit=runs[i].first-t->map->end,end=bit+runs[i].count;
        while(bit<end) {
            const uint32_t byte=bit/8u,next=(bit&~7u)+8u,stop=next<end?next:end;
            const unsigned mask=(255u>>(bit%8u)) & (255u<<(next-stop));
            counted->live+=pfs_pop_byte(t->seen_data[byte]&mask);
            counted->free+=pfs_pop_byte(t->free_data[byte]&mask);
            bit=stop;
            if(!(bit&4095u) && !pfs_tree_note(t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return PFS_HISTORY_STOP;
        }
    }
    counted->unknown=total-counted->live-counted->free;
    return PFS_HISTORY_OK;
}

/* Offer qualified evidence only from the deletion list linked by the
 * checked volume root. Never look for detached DD blocks or read payload. */
static int pfs_audit_deleted(PfsTreeAudit *t,const PfsAuditHistory *history,unsigned char *dd) {
    unsigned seen=0,checked=0,reused=0,unverified=0;
    char line[116];
    if(history->unsupported) {
        (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,2u,"Unsupported PFS deleted-directory layout.");
        return 0;
    }
    if(!history->count)return 1;
    PfsHistoryRun *runs=malloc(PFS_HISTORY_RUNS*sizeof(*runs));
    if(!runs) {
        (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,2u,"Not enough memory to check PFS deleted entries.");
        return 0;
    }
    uint32_t steps=PFS_HISTORY_STEPS,budget=t->probe->result.blocks*4u;
    int complete=0;
    for(uint32_t i=0;i<history->count;++i) {
        const uint32_t b=history->blocks[i];
        const PfsAuditRef ref=pfs_check_ref(t->probe,t->map,b,dd,"DD",i);
        if(ref!=PFS_REF_OK) {
            (void)pfs_tree_note(t,ref==PFS_REF_IO?DOLLY_PFS_AUDIT_LIMIT:DOLLY_PFS_AUDIT_ISSUE,b,
                ref==PFS_REF_IO?"Cannot read a linked PFS deleted-directory block.":
                    "Invalid PFS deleted-directory block pointer or sequence.");
            goto done;
        }
        (void)pfs_claim_reserved(t->map,b);
        for(unsigned slot=0;slot<PFS_DELDIR_ENTRIES;++slot) {
            const unsigned char *entry=dd+32u+PFS_DELDIR_ENTRY_BYTES*slot;
            if(!word(entry))continue;
            PfsHistoryCounts blocks={0};
            const PfsHistoryResult result=pfs_history_chain(t,entry,runs,&steps,&budget,&blocks);
            if(result==PFS_HISTORY_STOP)goto done;
            if(result==PFS_HISTORY_IO || result==PFS_HISTORY_LIMIT) {
                (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,b,result==PFS_HISTORY_IO?
                    "Cannot read anode metadata for a PFS deleted entry.":"PFS deleted-entry audit limit reached.");
                goto done;
            }
            if(result==PFS_HISTORY_OK) {
                ++checked;
                if(blocks.live)++reused;
            } else ++unverified;
            if(seen++>=PFS_HISTORY_EXAMPLES)continue;
            char name[18];
            const unsigned length=entry[14]<=17u?entry[14]:0u;
            for(unsigned c=0;c<length;++c) {
                const unsigned ch=entry[15u+c];
                name[c]=ch<32u || ch>=127u || ch=='"'?'?':(char)ch;
            }
            name[length]=0;
            if(result==PFS_HISTORY_OK)
                snprintf(line,sizeof(line),"PFS deleted #%lu \"%s\": live=%lu, map free=%lu, owner unknown=%lu.",
                    (unsigned long)(i*PFS_DELDIR_ENTRIES+slot),length?name:"(unnamed)",
                    (unsigned long)blocks.live,(unsigned long)blocks.free,(unsigned long)blocks.unknown);
            else
                snprintf(line,sizeof(line),"PFS deleted #%lu \"%s\": %s; old layout unverified.",
                    (unsigned long)(i*PFS_DELDIR_ENTRIES+slot),length?name:"(unnamed)",
                    result==PFS_HISTORY_LIVE_ANODE?"anode in current tree":"invalid chain");
            if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,b,line))goto done;
        }
    }
    snprintf(line,sizeof(line),"PFS deleted entries: %u checked, %u with live overlap, %u unverified.",
             checked,reused,unverified);
    if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,line))goto done;
    if(seen && !pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,
        "PFS history: live means claimed now; free does not verify old contents. Up to 8 entries shown."))
        goto done;
    if(unverified) {
        (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,UINT32_MAX,
            "PFS deleted-entry coverage is incomplete; current file checks are separate.");
    } else complete=1;
done:
    free(runs);
    return complete;
}

enum { PFS_AUDIT_HARD_LINKS=1024 };
typedef struct PfsAuditLink {
    uint32_t anode,dir,reference,block;
    unsigned kind,seen;
} PfsAuditLink;
typedef struct PfsAuditLinks {
    PfsAuditLink *items;
    unsigned count,capacity;
} PfsAuditLinks;

static int pfs_keep_link(PfsTreeAudit *t,PfsAuditLinks *list,uint32_t anode,uint32_t dir,
                        uint32_t reference,uint32_t block,unsigned kind) {
    if(list->count==list->capacity) {
        if(list->count==PFS_AUDIT_HARD_LINKS) {
            (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,block,"PFS hard-link audit limit reached.");
            return 0;
        }
        const unsigned cap=list->capacity?list->capacity*2u:8u;
        PfsAuditLink *p=realloc(list->items,cap*sizeof(*p));
        if(!p) {
            (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_LIMIT,block,"Not enough memory to verify PFS hard links.");
            return 0;
        }
        list->items=p;
        list->capacity=cap;
    }
    list->items[list->count++]=(PfsAuditLink){anode,dir,reference,block,kind,0};
    return 1;
}

static int pfs_alias_cmp(const void *a,const void *b) {
    const uint32_t nr=((const PfsAuditLink *)a)->anode,other=((const PfsAuditLink *)b)->anode;
    return nr<other?-1:nr>other;
}

/* Only canonical objects found in the ordinary directory walk can own
 * storage. Each valid alias must appear in exactly one such object's
 * backlink chain and agree in its target, type and both directories. */
static int pfs_check_hard_links(PfsTreeAudit *t,const PfsAuditLinks *targets,PfsAuditLinks *aliases) {
    const unsigned count=aliases->count;
    uint32_t where=UINT32_MAX;
    unsigned file_links=0,dir_links=0;
    if(count)qsort(aliases->items,count,sizeof(*aliases->items),pfs_alias_cmp);
    for(unsigned i=1;i<count;++i)
        if(aliases->items[i-1u].anode==aliases->items[i].anode) {
            where=aliases->items[i].block;goto invalid;
        }
    for(unsigned i=0;i<targets->count;++i) {
        const PfsAuditLink *target=&targets->items[i];
        const unsigned kind=target->kind==PFS_ENTRY_FILE?PFS_ENTRY_LINK_FILE:PFS_ENTRY_LINK_DIRECTORY;
        for(uint32_t nr=target->reference;nr;) {
            where=target->block;
            if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return 0;
            const PfsAuditLink key={.anode=nr};
            PfsAuditLink *alias=count?bsearch(&key,aliases->items,count,sizeof(key),pfs_alias_cmp):NULL;
            if(!alias)goto invalid;
            where=alias->block;
            if(alias->seen || alias->reference!=target->anode || alias->kind!=kind)goto invalid;
            const unsigned char *node=pfs_tree_anode(t,nr,where);
            if(!node)return 0;
            if(word(node)!=target->dir || word(node+4)!=alias->dir)goto invalid;
            alias->seen=1;
            if(kind==PFS_ENTRY_LINK_FILE)++file_links;else ++dir_links;
            nr=word(node+8);
        }
    }
    if(file_links+dir_links!=count) {
        for(unsigned i=0;i<count;++i)
            if(!aliases->items[i].seen){where=aliases->items[i].block;break;}
        goto invalid;
    }
    if(count) {
        char line[116];
        snprintf(line,sizeof(line),"PFS hard links verified: %u file, %u directory; data counted only at owner.",
                 file_links,dir_links);
        return pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,line);
    }
    return 1;
invalid:
    (void)pfs_tree_note(t,DOLLY_PFS_AUDIT_ISSUE,where,
        "PFS hard link or backlink does not match a reachable owner (dangling, repeated or inconsistent).");
    return 0;
}

/* Compare only a fully validated allocation map and live graph. A set
 * seen_data bit in an interrupted/failed walk is not a verified claim. */
static int pfs_report_data_owners(PfsTreeAudit *t,int *result) {
    const uint32_t count=t->probe->result.blocks-t->map->end;
    const uint32_t allocated=t->probe->result.occupied;
    uint32_t unknown=0,first=UINT32_MAX,ranges=0;
    char line[116];
    for(uint32_t i=0;i<=count;++i) {
        const unsigned mask=128u>>(i%8u);
        if(!(i&4095u) && !pfs_tree_note(t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return 0;
        /* Most bytes are all free or already owned. Skip them in one step
         * without skipping the poll boundary or tail padding. */
        if(first==UINT32_MAX && !(i%8u) && count-i>=8u &&
           (t->free_data[i/8u]|t->seen_data[i/8u])==255u) {
            i+=7u;
            continue;
        }
        if(i<count && !((t->free_data[i/8u]|t->seen_data[i/8u])&mask)) {
            ++unknown;
            if(first==UINT32_MAX)first=i;
        } else if(first!=UINT32_MAX) {
            if(ranges++<8u) {
                const uint32_t a=t->map->end+first,b=t->map->end+i-1u;
                snprintf(line,sizeof(line),"PFS data ownership unknown, allocated sectors %lu-%lu.",
                         (unsigned long)a,(unsigned long)b);
                if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,a,line))return 0;
            }
            first=UINT32_MAX;
        }
    }
    snprintf(line,sizeof(line),"PFS data ownership: %lu allocated, %lu confirmed, %lu without confirmed owner.",
             (unsigned long)allocated,(unsigned long)(allocated-unknown),(unsigned long)unknown);
    if(!pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,line))return 0;
    if(ranges>8u && !pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,
        "PFS data ownership: only the first eight unconfirmed ranges are listed."))return 0;
    if(unknown && !pfs_tree_note(t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,
        "PFS unknown data owners: no blocks assumed free or released."))return 0;
    *result=unknown?-1:1;
    return 1;
}

/* Work only with validated entry bounds. Escape separators and controls
 * rather than letting an on-disk name masquerade as another path or row. */
static void pfs_unformat_record(DollyPfsUnformatReview *r,uint32_t parent,
                                const unsigned char *p,unsigned kind,uint32_t sector,uint32_t offset) {
    if(!r)return;
    const unsigned i=r->count;
    if(i>=DOLLY_PFS_UNFORMAT_PREVIEW_MAX)goto omitted;
    char *path=r->rows[i].path;
    size_t at=0;
    if(parent!=PFS_ROOT_ANODE) {
        unsigned j=0;
        while(j<i && (r->rows[j].node!=parent ||
              r->rows[j].kind!=DOLLY_PFS_UNFORMAT_DRAWER))++j;
        if(j==i)goto omitted;
        at=strlen(r->rows[j].path);
        if(at>=sizeof(r->rows[i].path)-1u)goto omitted;
        memcpy(path,r->rows[j].path,at);
        path[at++]='/';
    }
    static const char hex[]="0123456789ABCDEF";
    for(unsigned j=0;j<p[17];++j) {
        const unsigned c=p[18u+j];
        if(c<32u || c==127u || (c>=128u && c<160u) || c=='/' || c==':' || c==92u) {
            if(at+4u>=sizeof(r->rows[i].path))goto omitted;
            path[at++]=92;path[at++]='x';path[at++]=hex[c>>4];path[at++]=hex[c&15u];
        } else {
            if(at+1u>=sizeof(r->rows[i].path))goto omitted;
            path[at++]=(char)c;
        }
    }
    path[at]=0;
    r->rows[i].node=word(p+2u);
    r->rows[i].sector=sector;r->rows[i].entry_offset=offset;
    r->rows[i].bytes=word(p+6u);
    r->rows[i].kind=kind==PFS_ENTRY_FILE?DOLLY_PFS_UNFORMAT_FILE:
                    kind==PFS_ENTRY_DIRECTORY?DOLLY_PFS_UNFORMAT_DRAWER:
                    kind==PFS_ENTRY_LINK_FILE?DOLLY_PFS_UNFORMAT_FILE_LINK:DOLLY_PFS_UNFORMAT_DRAWER_LINK;
    ++r->count;
    return;
omitted:
    ++r->omitted;
}

static int pfs_audit_tree(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,const unsigned char *free_data,
    const PfsAuditHistory *history,unsigned char *directory,unsigned char *work,
    int *data_complete,unsigned char **take_live,uint32_t *entries,
    DollyPfsAuditNotify notify,void *context,DollyPfsUnformatReview *review,
    PfsRelocationCensus *census) {
    const uint32_t slots=(map->end-map->first)/map->stride;
    const uint32_t limit=slots<PFS_AUDIT_DIRS?slots:PFS_AUDIT_DIRS;
    PfsTreeAudit t={.probe=probe,.map=map,.root=root,.super_indexes=super_indexes,
                    .free_data=free_data,.work=work,.loaded_seq=UINT32_MAX,
                    .notify=notify,.context=context,.allow_bad_free_bits=take_live!=NULL,.census=census};
    PfsDirectoryRef *queue=malloc(limit*sizeof(*queue));
    t.anodes=calloc(2u*PFS_AUDIT_ANODES,sizeof(*t.anodes));
    t.seen_data=calloc(pages_for(probe->result.blocks-map->end,8u),1u);
    PfsAuditLinks targets={0},aliases={0};
    const int extended=(word(root+4)&PFS_DIR_EXTENSION)!=0;
    uint32_t queued=1,dirs=0,files=0,special=0,where=2u;
    int complete=0;
    if(!queue || !t.anodes || !t.seen_data) {
        (void)pfs_tree_note(&t,DOLLY_PFS_AUDIT_LIMIT,where,"Not enough memory to cross-check PFS live ownership.");
        goto done;
    }
    queue[0]=(PfsDirectoryRef){PFS_ROOT_ANODE,0};
    for(uint32_t i=0;i<queued;++i) {
        const PfsDirectoryRef ref=queue[i];
        for(uint32_t nr=ref.head;nr;) {
            if(!pfs_tree_note(&t,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))goto done;
            const unsigned char *anode=pfs_tree_anode(&t,nr,where);
            if(!anode)goto done;
            if(word(anode)!=1u)goto invalid_dir;
            const uint32_t block=word(anode+4),next=word(anode+8);
            where=block;
            if(!pfs_reserved_used(map,block))goto invalid_dir;
            if(!read_extent(probe,block,directory,map->width)) {
                (void)pfs_tree_note(&t,DOLLY_PFS_AUDIT_LIMIT,where,"Cannot read a linked PFS directory block.");
                goto done;
            }
            if(memcmp(directory,"DB",2) || word(directory+12)!=ref.head || word(directory+16)!=ref.parent)
                goto invalid_dir;
            if(!pfs_claim_reserved(map,block))goto invalid_dir;
            for(uint32_t at=20u;directory[at];at+=directory[at]) {
                const unsigned char *entry=directory+at;
                const uint32_t length=entry[0];
                if(length<20u || (length&1u) || length>=map->width-at ||
                   !entry[17] || entry[17]>length-19u || entry[18u+entry[17]]>length-19u-entry[17])
                    goto invalid_dir;
                if(entries)++*entries;
                const unsigned kind=entry[1];
                const uint32_t node=word(entry+2);
                const int canonical=kind==PFS_ENTRY_DIRECTORY || kind==PFS_ENTRY_FILE;
                const int alias=kind==PFS_ENTRY_LINK_DIRECTORY || kind==PFS_ENTRY_LINK_FILE;
                uint32_t link=0;
                if((canonical || alias) && extended && !pfs_link_fields(entry,&link))
                    goto invalid_dir;
                if(canonical || alias)pfs_unformat_record(review,ref.head,entry,kind,block,at);
                if(alias) {
                    if(!extended || node<PFS_FIRST_USER_ANODE || link<PFS_FIRST_USER_ANODE)
                        goto invalid_link;
                    if(!pfs_keep_link(&t,&aliases,node,ref.head,link,where,kind))goto done;
                    /* Alias anodes do not describe file data or directory children. */
                    continue;
                }
                if(canonical && link &&
                   !pfs_keep_link(&t,&targets,node,ref.head,link,where,kind))goto done;
                if(kind==PFS_ENTRY_DIRECTORY) {
                    if(node<PFS_FIRST_USER_ANODE)goto invalid_dir;
                    if(queued==limit) {
                        (void)pfs_tree_note(&t,DOLLY_PFS_AUDIT_LIMIT,where,"PFS reachable directory limit reached.");
                        goto done;
                    }
                    queue[queued++]=(PfsDirectoryRef){node,ref.head};
                } else if(kind==PFS_ENTRY_FILE) {
                    if(!pfs_tree_file(&t,entry,where))goto done;
                    ++files;
                } else ++special;
            }
            if(next && next<PFS_FIRST_USER_ANODE)goto invalid_dir;
            nr=next;
        }
        ++dirs;
    }
    {
        char line[116];
        snprintf(line,sizeof(line),"PFS live tree: %lu directories, %lu regular files checked.",
                 (unsigned long)dirs,(unsigned long)files);
        if(!pfs_tree_note(&t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,line))goto done;
        if(special) {
            snprintf(line,sizeof(line),"PFS live tree: %lu special entries not followed (soft links, rollover or unknown types).",
                     (unsigned long)special);
            if(!pfs_tree_note(&t,DOLLY_PFS_AUDIT_LIMIT,UINT32_MAX,line))goto done;
            if(aliases.count || targets.count)
                (void)pfs_tree_note(&t,DOLLY_PFS_AUDIT_INFO,UINT32_MAX,
                    "PFS hard links not corroborated while special entries remain unchecked.");
        } else {
            if(!pfs_check_hard_links(&t,&targets,&aliases) ||
               !pfs_report_data_owners(&t,data_complete))goto done;
            complete=pfs_audit_deleted(&t,history,directory);
        }
    }
    goto done;
invalid_link:
    (void)pfs_tree_note(&t,DOLLY_PFS_AUDIT_ISSUE,where,"Invalid PFS hard link entry or missing target reference.");
    goto done;
invalid_dir:
    (void)pfs_tree_note(&t,DOLLY_PFS_AUDIT_ISSUE,where,
        "PFS linked directory block, entry bounds, parent or chain is invalid.");
done:
    free(targets.items);
    free(aliases.items);
    free(t.anodes);
    if(complete && take_live)*take_live=t.seen_data;
    else free(t.seen_data);
    free(queue);
    return complete;
}

/* Bound memory on native systems. A tree beyond the limit is unverified. */
static int pfs_verify_directory_tree(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,const uint32_t *super_indexes,unsigned char *directory,unsigned char *work) {
    const uint32_t stride=map->width/512u,slots=(map->end-map->first)/stride;
    const uint32_t limit=slots<4096u?slots:4096u;
    PfsDirectoryRef *queue=malloc(limit*sizeof(*queue));
    unsigned char *seen=calloc(pages_for(slots,8u),1u);
    uint32_t loaded_seq=UINT32_MAX,queued=1;
    int verified=0;
    if(!queue || !seen)goto done;
    queue[0]=(PfsDirectoryRef){PFS_ROOT_ANODE,0};
    for(uint32_t i=0;i<queued;++i) {
        const PfsDirectoryRef ref=queue[i];
        for(uint32_t nr=ref.head;nr;) {
            const unsigned char *anode=pfs_get_anode(probe,map,root,super_indexes,work,&loaded_seq,nr,NULL);
            if(!anode || word(anode)!=1u)goto done;
            uint32_t block=word(anode+4),next=word(anode+8);
            if(!pfs_read_metadata(probe,map,block,directory,"DB") ||
               word(directory+12)!=ref.head || word(directory+16)!=ref.parent)goto done;
            uint32_t slot=(block-map->first)/stride;
            unsigned char mask=(unsigned char)(1u<<(slot%8u));
            if(seen[slot/8u]&mask)goto done;
            seen[slot/8u]|=mask;
            for(uint32_t at=20u;directory[at];at+=directory[at]) {
                const unsigned char *entry=directory+at;
                uint32_t length=entry[0];
                if(length<20u || (length&1u) || length>=map->width-at ||
                   !entry[17] || entry[17]>length-19u)goto done;
                if(entry[1]==PFS_ENTRY_DIRECTORY) {
                    uint32_t child=word(entry+2);
                    if(child<PFS_FIRST_USER_ANODE || queued==limit)goto done;
                    queue[queued++]=(PfsDirectoryRef){child,ref.head};
                }
            }
            if(next && next<PFS_FIRST_USER_ANODE)goto done;
            nr=next;
        }
    }
    verified=1;
done:
    free(seen);
    free(queue);
    return verified;
}

/* PFS3AIO can import these fields through HighCyl on zero-LowCyl mounts.
 * Check the stored span independently of the source reader's byte origin. */
static void pfs_audit_stored_geometry(const unsigned char *extension,const unsigned char *root,
                                      uint32_t logical_bytes,DollyPfs3ResizeReport *resize) {
    const unsigned char *env=extension+PFS_STORED_DOSENV_OFFSET;
    const uint32_t count=word(env),blocks=word(root+84);
    if(count<10u || count>PFS_STORED_DOSENV_MAX || word(env+4)!=128u ||
       word(env+8) || word(env+16)!=logical_bytes/512u || word(env+24)!=word(root+56))return;
    const uint32_t heads=word(env+12),track=word(env+20),low=word(env+36),high=word(env+40);
    if(!heads || !track || high<low)return;
    const uint64_t cylinder=(uint64_t)heads*track;
    const uint64_t sectors=(uint64_t)blocks*(logical_bytes/512u);
    if(sectors%cylinder || (uint64_t)high-low+1u!=sectors/cylinder)return;
    resize->stored_heads=heads;
    resize->stored_blocks_per_track=track;
    resize->stored_low_cyl=low;
    resize->stored_high_cyl=high;
    resize->stored_geometry_valid=1;
}

static void pfs_audit_resize_references(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *root,unsigned char *directory,unsigned char *work,DollyPfs3ResizeReport *resize) {
    uint32_t options=word(root+4),blocks[DOLLY_PFS3_DELDIR_BLOCK_LIMIT],count=0;
    uint32_t cleanup_slots[DOLLY_PFS3_DELDIR_BLOCK_LIMIT]={0};
    uint32_t indexes[PFS_SUPER_ANODE_INDEXES];
    PfsDeletedBitmap cache={.page=UINT32_MAX};
    uint32_t *tails=NULL,tail_count=0,affected=0;
    const int super=(options&PFS_SUPER_INDEX)!=0;
    if(options&PFS_ROOT_EXTENSION) {
        if(!pfs_read_metadata(probe,map,word(root+88),work,"EX"))goto invalid;
        if(options&PFS_STORED_GEOMETRY)pfs_audit_stored_geometry(work,root,512u,resize);
        if(word(work+28))resize->issues|=DOLLY_PFS3_RESIZE_PENDING;
        if(super)
            for(uint32_t n=0;n<PFS_SUPER_ANODE_INDEXES;++n)
                indexes[n]=word(work+PFS_SUPER_ANODE_INDEX_OFFSET+4u*n);
        if((options&PFS_DELDIR) && (options&PFS_EXTENDED_DELDIR)) {
            count=(uint32_t)work[54]<<8 | work[55];
            if(count>DOLLY_PFS3_DELDIR_BLOCK_LIMIT)goto invalid;
            for(uint32_t n=0;n<count;++n)blocks[n]=word(work+144u+4u*n);
        }
    } else if(super || (options&PFS_EXTENDED_DELDIR) || word(root+88))goto invalid;
    if((options&PFS_DELDIR) && !(options&PFS_EXTENDED_DELDIR)) {
        blocks[0]=word(root+80);
        count=1;
    }
    for(uint32_t n=0;n<count;++n) {
        if(map->width<1024u || !pfs_read_metadata(probe,map,blocks[n],directory,"DD") ||
           word(directory+8)!=n)goto invalid;
        for(uint32_t slot=0;slot<PFS_DELDIR_ENTRIES;++slot) {
            const unsigned char *entry=directory+32u+PFS_DELDIR_ENTRY_BYTES*slot;
            if(!word(entry))continue;
            int outside=0,reused=0;
            uint32_t tail;
            ++resize->deleted_entries;
            if(!cache.bits) {
                cache.bits=malloc(map->width);
                tails=malloc(count*PFS_DELDIR_ENTRIES*sizeof(*tails));
                if(!cache.bits || !tails)goto invalid;
            }
            if(!pfs_file_chain(probe,map,root,super?indexes:NULL,entry,work,&cache,&outside,&reused,&tail)) {
                resize->issues|=DOLLY_PFS3_RESIZE_DELETED_MAP;
            } else {
                /* Valid singly linked chains share an anode exactly when they share a tail. */
                for(uint32_t i=0;i<tail_count;++i)
                    if(tails[i]==tail) {
                        resize->issues|=DOLLY_PFS3_RESIZE_SHARED_DELETED_ANODE;
                        break;
                    }
                tails[tail_count++]=tail;
                if(reused || outside) {
                    cleanup_slots[n]|=UINT32_C(1)<<slot;
                    ++affected;
                }
                if(reused)++resize->deleted_reused;
                if(outside) {
                    ++resize->deleted_outside;
                    resize->issues|=DOLLY_PFS3_RESIZE_DELETED_TAIL;
                }
            }
        }
    }
    if(affected) {
        resize->directory_tree_verified=pfs_verify_directory_tree(probe,map,root,super?indexes:NULL,directory,work);
        resize->issues|=pfs_audit_live_files(probe,map,root,super?indexes:NULL,directory,work,tails,tail_count,resize);
        /* Tail references are the only resize blocker this prospective
         * cleanup could address. Keep the existing write gate intact. */
        const uint32_t independent=resize->issues&
            ~(uint32_t)(DOLLY_PFS3_RESIZE_DELETED_TAIL|DOLLY_PFS3_RESIZE_STORED_GEOMETRY);
        if(!independent && resize->directory_tree_verified && !resize->special_entries_unchecked &&
           (!(resize->issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY) || resize->stored_geometry_valid)) {
            resize->deleted_cleanup_candidates=affected;
            memcpy(resize->deleted_cleanup_slots,cleanup_slots,sizeof(cleanup_slots));
        }
    }
    goto done;
invalid:
    resize->issues|=DOLLY_PFS3_RESIZE_DELETED_MAP;
done:
    free(tails);
    free(cache.bits);
}

static void pfs_resize_limits(const AllocationProbe *probe,const unsigned char *root,
    uint32_t data_start,uint32_t reserved_bytes,uint32_t source_pages,uint32_t present_pages,
    DollyPfs3ResizeReport *resize) {
    uint32_t target=(uint32_t)probe->destination;
    uint32_t coverage=(reserved_bytes-BITMAP_HEADER)*8u;
    uint32_t per_index=(reserved_bytes-BITMAP_HEADER)/4u;
    uint32_t target_pages=pages_for(target>data_start?target-data_start:0u,coverage);
    uint32_t target_indexes=pages_for(target_pages,per_index);
    uint32_t source_indexes=pages_for(source_pages,per_index);
    resize->destination_blocks=target;
    resize->source_bitmap_pages=source_pages;
    resize->destination_bitmap_pages=target_pages;
    resize->destination_index_blocks=target_indexes;
    resize->reserved_block_bytes=reserved_bytes;
    resize->declared_reserved_free=word(root+60);
    if(target_pages>source_pages)resize->additional_reserved_blocks=
        target_pages-source_pages+target_indexes-source_indexes;
    if(target_pages<source_pages)resize->released_reserved_blocks=
        source_pages-target_pages+source_indexes-target_indexes;
    if(target<=data_start+1u)resize->issues|=DOLLY_PFS3_RESIZE_RESERVED_AREA;
    if(probe->result.outside_destination)resize->issues|=DOLLY_PFS3_RESIZE_OCCUPIED_TAIL;
    else {
        resize->destination_free=target-probe->result.occupied;
        if(resize->destination_free<word(root+72))resize->issues|=DOLLY_PFS3_RESIZE_FREE_MARGIN;
    }
    const uint32_t options=word(root+4);
    resize->index_limit=(options&PFS_SUPER_INDEX)?PFS_SUPER_BITMAP_INDEXES:PFS_SMALL_BITMAP_INDEXES;
    if(target_indexes>resize->index_limit)resize->issues|=DOLLY_PFS3_RESIZE_INDEX_LIMIT;
    if(options&PFS_STORED_GEOMETRY)resize->issues|=DOLLY_PFS3_RESIZE_STORED_GEOMETRY;
    if(resize->declared_reserved_free!=resize->bitmap_reserved_free)
        resize->issues|=DOLLY_PFS3_RESIZE_RESERVE_COUNT;
    if(resize->additional_reserved_blocks>resize->bitmap_reserved_free)
        resize->issues|=DOLLY_PFS3_RESIZE_RESERVE_SHORT;
    if(present_pages!=source_pages)resize->issues|=DOLLY_PFS3_RESIZE_SPARSE_BITMAP;
}

static const char *probe_pfs(AllocationProbe *probe,unsigned char *root,uint32_t reserved,int strict,
                             DollyPfs3ResizeReport *resize) {
    uint32_t present_pages=0;
    if(strict && (!read_extent(probe,0,root,512u) || word(root)!=0x50465301u))
        return "The standard PFS/3 layout requires a readable PFS/1 boot block.";
    if(!reserved || reserved>=probe->result.blocks || !read_extent(probe,reserved,root,512u))
        return "Cannot read the PFS root at the RDB reserved-block position.";
    uint32_t id=word(root),options=word(root+4),end=word(root+52),first=word(root+56);
    uint32_t width=word(root+64)>>16,cluster=word(root+64)&65535u;
    uint32_t block_bytes=probe->result.block_bytes;
    const int super=(options&PFS_SUPER_INDEX)!=0;
    const int pfs2=id==DOLLY_PFS2_ROOT_TYPE;
    const int check_reserved=resize || strict || pfs2;
    if(id!=0x50465301u && !pfs2)return "Unrecognized PFS root signature.";
    if(strict && pfs2)return "The PFS/2 on-disk format supports allocation analysis only.";
    if(strict && (!(options&PFS_SIZE_FIELD) || (options&PFS_LARGE_FILE)))
        return "This PFS/3 operation requires a sized PFS/1 root and the standard file format.";
    if(pfs2) {
        unsigned char boot[512];
        if(reserved!=2u || probe->volume_start%block_bytes || !(options&PFS_SIZE_FIELD) ||
           !super || !(options&PFS_STORED_GEOMETRY))
            return "Unsupported PFS/2 geometry or allocation format.";
        if(!read_extent(probe,0,boot,sizeof(boot)) || word(boot)!=0x50465301u)
            return "Cannot read the PFS/2 volume boot block.";
    }
    if(strict && width>1024u)
        return "PFS/1 reserved metadata blocks larger than 1024 bytes cannot be mounted by PFS3AIO.";
    if(word(root+84)!=probe->result.blocks || end>=probe->result.blocks-1u || first!=reserved ||
       end<first || width<block_bytes || width>4096u || width%block_bytes ||
       (width&(width-1u)) || !cluster || cluster>end-first+1u)
        return "PFS root size or reserved layout disagrees with the source extent.";
    ++end;
    uint32_t stride=width/block_bytes,per_index=(width-BITMAP_HEADER)/4u;
    uint32_t coverage=(width-BITMAP_HEADER)*8u,free_blocks=word(root+68);
    uint32_t pages=(probe->result.blocks-end-1u)/coverage+1u;
    if((end-first)%stride || free_blocks>probe->result.blocks-end ||
       word(root+60)>(end-first)/stride)
        return "PFS root free or reserved block count is invalid.";
    if((pages-1u)/per_index >= (super?PFS_SUPER_BITMAP_INDEXES:PFS_SMALL_BITMAP_INDEXES))
        return "PFS bitmap needs an unsupported index layout.";
    unsigned char *index=malloc(width),*bitmap=malloc(width);
    PfsReservedMap reserved_map={.first=first,.end=end,.width=width,.cluster=cluster,.stride=stride};
    const char *problem="Not enough memory for PFS allocation analysis.";
    if(!index || !bitmap)goto done;
    if(check_reserved) {
        uint32_t free_reserved;
        problem=pfs_read_reserved_map(probe,&reserved_map,&free_reserved);
        if(problem)goto done;
        if(resize)resize->bitmap_reserved_free=free_reserved;
        else {
            problem="PFS reserved free count disagrees with the root.";
            if(free_reserved!=word(root+60))goto done;
            const uint32_t extension=word(root+88);
            problem="Invalid or unreadable PFS root extension.";
            if(options&PFS_ROOT_EXTENSION) {
                if(!pfs_read_metadata(probe,&reserved_map,extension,index,"EX"))goto done;
                problem="The PFS volume has a pending operation.";
                if(word(index+28))goto done;
                if(pfs2) {
                    DollyPfs3ResizeReport stored={0};
                    pfs_audit_stored_geometry(index,root,block_bytes,&stored);
                    problem="PFS/2 stored geometry disagrees with the volume size or block size.";
                    if(!stored.stored_geometry_valid)goto done;
                }
            } else if(extension || super || (options&(PFS_STORED_GEOMETRY|PFS_EXTENDED_DELDIR))) {
                goto done;
            }
        }
    }
    mark_used(probe,0,end);
    for(uint32_t base=0;base<pages;base+=per_index) {
        uint32_t seq=base/per_index;
        uint32_t idx=word(root+PFS_BITMAP_INDEX_OFFSET+4u*seq);
        /* Keep legacy sparse-map handling. Require the full bitmap in super-index write plans. */
        if(!idx && !(super && (strict || pfs2)))continue;
        if(!pfs_metadata_address(idx,first,end,stride) || idx-first<cluster ||
           (check_reserved && !pfs_reserved_used(&reserved_map,idx)) ||
           !read_extent(probe,idx,index,width) || index[0]!='M' || index[1]!='I' || word(index+8)!=seq) {
            problem="Invalid or unreadable PFS bitmap index.";
            goto done;
        }
        uint32_t count=pages-base<per_index?pages-base:per_index;
        for(uint32_t j=0;j<count;++j) {
            uint32_t page=word(index+BITMAP_HEADER+4u*j);
            if(!page && !(super && (strict || pfs2)))continue;
            if(!pfs_metadata_address(page,first,end,stride) || page-first<cluster ||
               (check_reserved && !pfs_reserved_used(&reserved_map,page)) ||
               !read_extent(probe,page,bitmap,width) || bitmap[0]!='B' || bitmap[1]!='M' || word(bitmap+8)!=base+j) {
                problem="Invalid or unreadable PFS bitmap page.";
                goto done;
            }
            ++present_pages;
            count_page(probe,bitmap+BITMAP_HEADER,end+(base+j)*coverage,coverage);
            if(probe->range_error) {
                problem="Could not collect the PFS3 Smart Copy ranges.";
                goto done;
            }
        }
        if(probe->progress)probe->progress((unsigned)((uint64_t)(base+count)*100u/pages));
    }
    problem=probe->result.blocks-probe->result.occupied==free_blocks?NULL:
        "PFS bitmap free count disagrees with the root.";
    if(!problem) {
        probe->result.pfs_disk_type=id;
        probe->result.pfs_reserved_block_bytes=width;
    }
    if(!problem && resize) {
        pfs_resize_limits(probe,root,end,width,pages,present_pages,resize);
        pfs_audit_resize_references(probe,&reserved_map,root,index,bitmap,resize);
    }
done:
    free(reserved_map.bitmap);
    free(index);
    free(bitmap);
    return problem;
}

static uint32_t sfs_sum(const unsigned char *block,uint32_t size) {
    uint32_t sum=1u;
    for(uint32_t at=0;at<size;at+=4u)sum+=word(block+at);
    return sum;
}

static int sfs_header_variant(const unsigned char *block,uint32_t size,uint32_t type,uint32_t number,int sfs2) {
    /* sfs_sum includes a bias of one for the SFS/0 checksum. */
    return word(block)==type && word(block+8)==number && sfs_sum(block,size)==(sfs2?UINT32_MAX:0u);
}

static int sfs_root_matches_extent(const unsigned char *root,uint32_t width,
    uint32_t blocks,uint64_t from,uint64_t length) {
    return wide(root+32)==from && wide(root+40)==from+length &&
           word(root+48)==blocks && word(root+52)==width;
}

static const char *validate_sfs_roots(const unsigned char *root,const unsigned char *end,
    uint32_t width,uint32_t blocks,uint64_t from,uint64_t length,uint32_t dos_type) {
    int sfs2=dos_type==UINT32_C(0x53465302);
    if(!sfs_header_variant(root,width,dos_type,0,sfs2))return "Invalid SFS start root.";
    if(root[12] || root[13]!=(sfs2?4u:3u))return "Unsupported SFS root version.";
    if(!sfs_root_matches_extent(root,width,blocks,from,length))
        return "SFS root geometry or absolute positions disagree with the RDB extent.";
    if(!sfs_header_variant(end,width,dos_type,blocks-1u,sfs2) || memcmp(root+12,end+12,2) ||
       memcmp(root+32,end+32,24) || memcmp(root+96,end+96,20))
        return "SFS end root is invalid or disagrees with the start root.";
    return NULL;
}

typedef struct PfsUnformatNotify {
    DollyPfsAuditNotify notify;
    void *context;
    int findings,stopped;
} PfsUnformatNotify;

static int pfs_unformat_notice(void *ctx,DollyPfsAuditLevel level,uint32_t block,const char *line) {
    PfsUnformatNotify *v=ctx;
    if(level==DOLLY_PFS_AUDIT_ISSUE || level==DOLLY_PFS_AUDIT_LIMIT)v->findings=1;
    if(v->notify && !v->notify(v->context,level,block,line))v->stopped=1;
    return !v->stopped;
}

int dolly_pfs3_unformat_scope(DollyBlockSource *current,uint64_t cstart,
    DollyBlockSource *reference,uint64_t rstart,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsUnformatReport *out) {
    PfsUnformatWitness live={0},old={0};
    PfsUnformatNotify guard={.notify=notify,.context=context};
    if(!out)return 0;
    memset(out,0,sizeof(*out));
    if(!current || !reference || current==reference ||
       !pfs_audit_run(current,cstart,length,pfs_unformat_notice,&guard,NULL,NULL,NULL,0,&live) ||
       guard.findings || !live.end || live.entries || live.data_used ||
       !pfs_audit_run(reference,rstart,length,pfs_unformat_notice,&guard,NULL,NULL,NULL,0,&old) ||
       guard.findings || !old.end || !old.entries ||
       live.first!=old.first || live.end!=old.end || live.width!=old.width ||
       live.cluster!=old.cluster || live.options!=old.options)return 0;
    const size_t chunk=16384u;
    unsigned char *a=malloc(chunk),*b=malloc(chunk);
    uint32_t changed=0;
    int ok=a && b;
    for(uint64_t o=0;ok && o<length;o+=chunk) {
        const size_t n=length-o<chunk?(size_t)(length-o):chunk;
        if(!pfs_unformat_notice(&guard,DOLLY_PFS_AUDIT_POLL,(uint32_t)(o/512u),NULL) ||
           dolly_block_read(current,cstart+o,a,n).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(reference,rstart+o,b,n).status!=DOLLY_BLOCK_OK) {
            ok=0;break;
        }
        if(!memcmp(a,b,n))continue;
        for(size_t p=0;p<n;p+=512u)if(memcmp(a+p,b+p,512u)) {
            const uint32_t lba=(uint32_t)((o+p)/512u);
            if(lba<old.first || lba>=old.end) {ok=0;break;}
            ++changed;
        }
    }
    free(a);free(b);
    if(!ok || !changed || !pfs_unformat_notice(&guard,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL))return 0;
    *out=(DollyPfsUnformatReport){old.first,old.end,changed,old.entries};
    return 1;
}

/* Inspect only detached blocks. Free in the current bitmap says nothing
 * about freshness, so even a coherent chain remains evidence, not ownership. */
static int pfs_survey_detached(const PfsReservedMap *map,uint32_t block) {
    return block>=map->first+map->cluster && block<map->end &&
           !((block-map->first)%map->stride) &&
           pfs_reserved_free(map,(block-map->first)/map->stride);
}

static int pfs_survey_root_db(const unsigned char *db,uint32_t width) {
    if(memcmp(db,"DB",2) || word(db+12)!=PFS_ROOT_ANODE || word(db+16))return 0;
    for(uint32_t pos=20u;pos<width;) {
        const unsigned n=db[pos];
        if(!n)return pos>20u;
        if(n<20u || (n&1u) || n>=width-pos || !db[pos+17u] ||
           db[pos+17u]>n-19u || word(db+pos+2u)<PFS_FIRST_USER_ANODE)return 0;
        pos+=n;
    }
    return 0;
}

/* A rejected historical candidate is not an error in the live volume. */
static int pfs_survey_candidate_poll(void *raw,DollyPfsAuditLevel level,uint32_t sector,const char *msg) {
    (void)level;(void)msg;
    return pfs_unformat_notice(raw,DOLLY_PFS_AUDIT_POLL,sector,NULL);
}

typedef struct PfsUnformatView {
    DollyBlockSource *source;
    uint64_t offset;
    size_t bytes;
    unsigned char metadata[];
} PfsUnformatView;

static DollyBlockReadResult pfs_unformat_read_candidate(void *raw,uint64_t offset,void *buf,size_t n) {
    PfsUnformatView *v=raw;
    const DollyBlockReadResult r=dolly_block_read(v->source,offset,buf,n);
    if(r.status==DOLLY_BLOCK_OK && offset<v->offset+v->bytes && offset+n>v->offset) {
        const uint64_t first=offset>v->offset?offset:v->offset;
        const uint64_t past=offset+n<v->offset+v->bytes?offset+n:v->offset+v->bytes;
        memcpy((unsigned char *)buf+(size_t)(first-offset),v->metadata+(size_t)(first-v->offset),
               (size_t)(past-first));
    }
    return r;
}

static void pfs_unformat_close_candidate(void *raw) {free(raw);}

static int pfs_unformat_stage_candidate(const AllocationProbe *probe,const PfsReservedMap *map,
    const PfsReservedMap *candidate,unsigned char *root,const unsigned char *free_data,
    uint32_t mi_sector,uint32_t entries,unsigned char *buf,PfsUnformatNotify *guard,
    DollyBlockSource **view,DollyPfsUnformatReview *review) {
    const uint32_t slots=(map->end-map->first)/map->stride;
    const uint32_t reserved_clusters=map->cluster/map->stride;
    const uint32_t options=word(root+4),extension=word(root+88);
    /* Preserve the formatter's root extension and its empty delete history.
     * The old deleted entries are not considered recoverable live files. */
    if(options&PFS_ROOT_EXTENSION) {
        if(!pfs_read_metadata(probe,map,extension,buf,"EX") ||
           !pfs_claim_reserved(candidate,extension))return 0;
        if(options&PFS_DELDIR) {
            if(!(options&PFS_EXTENDED_DELDIR))return 0;
            uint32_t history[DOLLY_PFS3_DELDIR_BLOCK_LIMIT];
            const unsigned n=(unsigned)buf[54]<<8|buf[55];
            if(n>DOLLY_PFS3_DELDIR_BLOCK_LIMIT)return 0;
            for(unsigned k=0;k<n;++k)history[k]=word(buf+144u+4u*k);
            for(unsigned k=0;k<n;++k)
                if(pfs_check_ref(probe,map,history[k],buf,"DD",k)!=PFS_REF_OK ||
                   !pfs_claim_reserved(candidate,history[k]))return 0;
        }
    } else if(options&PFS_DELDIR)return 0;
    uint32_t stamp=word(root+8),reserved_free=0,data_free=0;
    const uint32_t count=probe->result.blocks-map->end;
    for(uint32_t k=0;k<count;++k) {
        if(!(k&65535u) && !pfs_unformat_notice(guard,DOLLY_PFS_AUDIT_POLL,k+map->end,NULL))return 0;
        if(free_data[k/8u]&(128u>>(k%8u)))++data_free;
    }
    if(data_free<word(root+72))return 0;
    const size_t meta_bytes=512u+map->bitmap_bytes;
    PfsUnformatView *staged=malloc(sizeof(*staged)+meta_bytes);
    if(!staged)return 0;
    staged->source=probe->source;staged->offset=probe->start+1024u;staged->bytes=meta_bytes;
    unsigned char *reserved=staged->metadata+512u;
    memcpy(reserved,map->bitmap,map->bitmap_bytes);
    for(uint32_t k=0;k<slots;++k) {
        const unsigned mask=128u>>(k%8u);
        if(k<reserved_clusters || (candidate->claimed[k/8u]&mask)) {
            reserved[BITMAP_HEADER+k/8u]&=(unsigned char)~mask;
            if(k>=reserved_clusters) {
                const uint32_t at=map->first+k*map->stride;
                if(!pfs_unformat_notice(guard,DOLLY_PFS_AUDIT_POLL,at,NULL) ||
                   !read_extent(probe,at,buf,map->width)) {free(staged);return 0;}
                if(word(buf+4)>stamp)stamp=word(buf+4);
            }
        } else {
            reserved[BITMAP_HEADER+k/8u]|=(unsigned char)mask;
            ++reserved_free;
        }
    }
    if(stamp>=UINT32_MAX-1u) {free(staged);return 0;}
    pfs_put_word(root+8,stamp+1u);
    pfs_put_word(root+60,reserved_free);
    pfs_put_word(root+68,data_free);
    pfs_put_word(root+76,0u);
    pfs_put_word(root+PFS_BITMAP_INDEX_OFFSET,mi_sector);
    memcpy(staged->metadata,root,512u);
    if(dolly_block_open_backend(dolly_block_size(probe->source),pfs_unformat_read_candidate,
                              pfs_unformat_close_candidate,staged,view)!=DOLLY_BLOCK_OK) {
        free(staged);return 0;
    }
    PfsUnformatWitness witness={.review=review};
    PfsUnformatNotify audit={.notify=pfs_survey_candidate_poll,.context=guard};
    if(pfs_audit_run(*view,probe->start,probe->length,pfs_unformat_notice,&audit,
                     NULL,NULL,NULL,0,&witness) && !audit.findings && !audit.stopped &&
       witness.entries==entries && witness.end==map->end && witness.data_used==count-data_free &&
       (!review || review->count+review->omitted==entries))
        return 1;
    dolly_block_close(*view);*view=NULL;
    return 0;
}

/* Test whether surviving bitmap pages reconcile with a detached tree.
 * No disk edits: the temporary map lets the ordinary tree auditor look
 * only at detached metadata, plus bitmap pages shared with the live MI. */
static int pfs_survey_bitmap_matches(const AllocationProbe *probe,const PfsReservedMap *map,
    const unsigned char *live_root,const unsigned char *mi,uint32_t mi_sector,uint32_t ib_sector,
    PfsUnformatNotify *guard,uint32_t *entries,DollyBlockSource **view,DollyPfsUnformatReview *review) {
    const uint32_t count=probe->result.blocks-map->end;
    const uint32_t coverage=(map->width-BITMAP_HEADER)*8u,pages=pages_for(count,coverage);
    const uint32_t per_index=(map->width-BITMAP_HEADER)/4u;
    if(!pages || pages>per_index || !ib_sector)return 0;
    for(uint32_t k=pages;k<per_index;++k)
        if(word(mi+BITMAP_HEADER+4u*k))return 0;
    const uint32_t claimed_bytes=pages_for((map->end-map->first)/map->stride,8u);
    PfsReservedMap candidate=*map;
    candidate.bitmap=malloc(map->bitmap_bytes);
    candidate.claimed=calloc(claimed_bytes,1u);
    unsigned char *free_data=malloc(pages_for(count,8u));
    unsigned char *io=malloc(3u*map->width);
    unsigned char old_root[512];
    int ok=0,ownership=0;
    *entries=0;
    if(!candidate.bitmap || !candidate.claimed || !free_data || !io)goto done;
    memcpy(old_root,live_root,sizeof(old_root));
    memset(old_root+PFS_ANODE_INDEX_OFFSET,0,sizeof(old_root)-PFS_ANODE_INDEX_OFFSET);
    pfs_put_word(old_root+PFS_ANODE_INDEX_OFFSET,ib_sector);
    for(uint32_t k=0;k<map->bitmap_bytes;++k)candidate.bitmap[k]=(unsigned char)~map->bitmap[k];
    if(pfs_check_ref(probe,map,word(live_root+PFS_BITMAP_INDEX_OFFSET),io,"MI",0)!=PFS_REF_OK)
        goto done;
    (void)pfs_claim_reserved(&candidate,mi_sector);
    unsigned char *page=io+map->width;
    for(uint32_t k=0;k<pages;++k) {
        if(!pfs_unformat_notice(guard,DOLLY_PFS_AUDIT_POLL,mi_sector,NULL))goto done;
        const uint32_t addr=word(mi+BITMAP_HEADER+4u*k);
        const uint32_t shared=word(io+BITMAP_HEADER+4u*k);
        if(!pfs_survey_detached(map,addr) && addr!=shared)goto done;
        const PfsReservedMap *owner=addr==shared?map:&candidate;
        if(pfs_check_ref(probe,owner,addr,page,"BM",k)!=PFS_REF_OK ||
           !pfs_claim_reserved(&candidate,addr))goto done;
        const uint32_t bits=count-k*coverage<coverage?count-k*coverage:coverage;
        memcpy(free_data+k*(coverage/8u),page+BITMAP_HEADER,pages_for(bits,8u));
    }
    const PfsAuditHistory history={0}; /* Current or historical deleted files are not restored. */
    PfsUnformatNotify test={.notify=pfs_survey_candidate_poll,.context=guard};
    ok=pfs_walk_reserved_indexes(probe,&candidate,old_root,NULL,io,page,
                                  pfs_unformat_notice,&test) &&
       pfs_audit_tree(probe,&candidate,old_root,NULL,free_data,&history,page,io+2u*map->width,
                      &ownership,NULL,entries,pfs_unformat_notice,&test,NULL,NULL) &&
       ownership==1 && *entries && !test.findings && !test.stopped;
    if(test.stopped)guard->stopped=1;
    if(ok && view)ok=pfs_unformat_stage_candidate(probe,map,&candidate,old_root,free_data,
                                                  mi_sector,*entries,io,guard,view,review);
done:
    free(candidate.bitmap);free(candidate.claimed);free(free_data);free(io);
    return ok;
}

static int pfs_unformat_survey(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsUnformatSurvey *out,DollyBlockSource **view,
    DollyPfsUnformatReview *review) {
    if(!out)return 0;
    memset(out,0,sizeof(*out));
    PfsUnformatNotify guard={.notify=notify,.context=context};
    PfsUnformatWitness live={0};
    if(!pfs_audit_run(source,start,length,pfs_unformat_notice,&guard,NULL,NULL,NULL,0,&live) ||
       guard.findings || !live.end || live.entries || live.data_used)return 0;

    /* Only inspect reserved metadata belonging to this verified extent. */
    DollyBlockStatus status=DOLLY_BLOCK_OK;
    AllocationProbe probe={.source=source,.start=start,.length=length,.read_status=&status};
    probe.result.block_bytes=512u;
    probe.result.blocks=(uint32_t)(length/512u);
    PfsReservedMap map={.first=live.first,.end=live.end,.width=live.width,
                        .cluster=live.cluster,.stride=live.width/512u};
    unsigned char *buf=malloc(2u*map.width);
    unsigned char initial_root[512];
    uint32_t available;
    DollyPfsUnformatSurvey s={.first_metadata=map.first,.past_metadata=map.end};
    int ok=0;
    if(!buf || !read_extent(&probe,2u,initial_root,sizeof(initial_root)) ||
       word(initial_root+4)!=live.options || word(initial_root+52)!=map.end-1u ||
       word(initial_root+56)!=map.first || word(initial_root+64)!=(map.width<<16|map.cluster) ||
       pfs_read_reserved_map(&probe,&map,&available) || available!=word(initial_root+60))goto done;
    unsigned char *target=buf+map.width;
    for(uint32_t b=map.first+map.cluster;b<map.end;b+=map.stride) {
        if(!pfs_unformat_notice(&guard,DOLLY_PFS_AUDIT_POLL,b,NULL))goto done;
        if(!pfs_survey_detached(&map,b))continue;
        if(!read_extent(&probe,b,buf,map.width))goto done;
        ++s.scanned_slots;
        if(pfs_survey_root_db(buf,map.width))++s.detached_roots;
        if(memcmp(buf,"IB",2) || word(buf+8))continue;
        /* IB group zero can only vouch for AB sequence zero and anode 5.
         * Do not substitute an unlinked AB or compare dates to pick a winner. */
        const uint32_t anode=word(buf+BITMAP_HEADER);
        if(!anode)continue;
        if(!pfs_survey_detached(&map,anode)) {++s.broken_root_indexes;continue;}
        if(!read_extent(&probe,anode,target,map.width))goto done;
        if(memcmp(target,"AB",2) || word(target+8)) {++s.broken_root_indexes;continue;}
        const unsigned char *head=target+16u+12u*PFS_ROOT_ANODE;
        const uint32_t db=word(head+4);
        if(word(head)!=1u || !pfs_survey_detached(&map,db)) {
            ++s.broken_root_indexes;continue;
        }
        if(!read_extent(&probe,db,target,map.width))goto done;
        if(!pfs_survey_root_db(target,map.width))continue;
        /* Count evidence paths, not distinct blocks: two index witnesses
         * are not a unique path even if they point at the same directory. */
        ++s.indexed_roots;
        s.root_sector=db;s.index_sector=b;s.anode_sector=anode;
        s.root_datestamp=word(target+4);
    }
    if(s.indexed_roots==1u && s.detached_roots==1u && !s.broken_root_indexes &&
       !(live.options&PFS_SUPER_INDEX)) {
        const uint32_t coverage=(map.width-BITMAP_HEADER)*8u;
        uint32_t candidates[32];
        for(uint32_t b=map.first+map.cluster;b<map.end;b+=map.stride) {
            if(!pfs_unformat_notice(&guard,DOLLY_PFS_AUDIT_POLL,b,NULL))goto done;
            if(!pfs_survey_detached(&map,b))continue;
            if(!read_extent(&probe,b,buf,map.width))goto done;
            if(memcmp(buf,"MI",2) || word(buf+8))continue;
            if(s.candidate_bitmaps<sizeof(candidates)/sizeof(candidates[0]))
                candidates[s.candidate_bitmaps]=b;
            ++s.candidate_bitmaps;
        }
        if(pages_for(probe.result.blocks-map.end,coverage)<=(map.width-BITMAP_HEADER)/4u &&
           s.candidate_bitmaps<=sizeof(candidates)/sizeof(candidates[0]))
            for(uint32_t k=0;k<s.candidate_bitmaps;++k) {
                uint32_t entries;
                if(!read_extent(&probe,candidates[k],buf,map.width))goto done;
                if(pfs_survey_bitmap_matches(&probe,&map,initial_root,buf,candidates[k],
                                             s.index_sector,&guard,&entries,NULL,NULL)) {
                    ++s.matching_bitmaps;
                    s.bitmap_sector=candidates[k];s.corroborated_entries=entries;
                }
                if(guard.stopped)goto done;
            }
        if(s.matching_bitmaps!=1u)s.bitmap_sector=s.corroborated_entries=0;
    }
    if(!pfs_unformat_notice(&guard,DOLLY_PFS_AUDIT_POLL,UINT32_MAX,NULL) ||
       !read_extent(&probe,2u,buf,sizeof(initial_root)) || memcmp(buf,initial_root,sizeof(initial_root)))
        goto done;
    for(uint32_t off=0;off<map.bitmap_bytes;off+=512u)
        if(!read_extent(&probe,3u+off/512u,buf,512u) || memcmp(buf,map.bitmap+off,512u))goto done;
    if(s.indexed_roots!=1u)s.root_sector=s.index_sector=s.anode_sector=s.root_datestamp=0;
    if(view) {
        uint32_t entries=0;
        if(!s.bitmap_sector || !read_extent(&probe,s.bitmap_sector,buf,map.width) ||
           !pfs_survey_bitmap_matches(&probe,&map,initial_root,buf,s.bitmap_sector,s.index_sector,
                                     &guard,&entries,view,review) || entries!=s.corroborated_entries)goto done;
    }
    *out=s;
    ok=1;
done:
    if(!ok && view && *view) {dolly_block_close(*view);*view=NULL;}
    free(buf);
    free(map.bitmap);
    return ok;
}

int dolly_pfs3_unformat_survey(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyPfsUnformatSurvey *out) {
    return pfs_unformat_survey(source,start,length,notify,context,out,NULL,NULL);
}

int dolly_pfs3_unformat_open_candidate(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyBlockSource **view) {
    return dolly_pfs3_unformat_open_candidate_review(source,start,length,notify,context,view,NULL);
}

int dolly_pfs3_unformat_open_candidate_review(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyPfsAuditNotify notify,void *context,DollyBlockSource **view,DollyPfsUnformatReview *review) {
    if(review)memset(review,0,sizeof(*review));
    if(!view)return 0;
    *view=NULL;
    DollyPfsUnformatSurvey found;
    if(pfs_unformat_survey(source,start,length,notify,context,&found,view,review))return 1;
    if(review)memset(review,0,sizeof(*review));
    return 0;
}

typedef struct PfsSelectiveView {
    DollyBlockSource *full;
    uint64_t start;
    unsigned count,sector_count;
    struct {
        uint32_t sector;
        size_t bytes;
        unsigned char *data;
    } changed[24]; /* Reserve room in the 26-sector transaction for the base projection. */
} PfsSelectiveView;

static void pfs_selective_close(void *raw) {
    PfsSelectiveView *s=raw;
    if(!s)return;
    for(unsigned i=0;i<s->count;++i)free(s->changed[i].data);
    dolly_block_close(s->full);
    free(s);
}

static DollyBlockReadResult pfs_selective_read(void *raw,uint64_t at,void *buf,size_t n) {
    PfsSelectiveView *s=raw;
    DollyBlockReadResult r=dolly_block_read(s->full,at,buf,n);
    if(r.status!=DOLLY_BLOCK_OK || r.bytes_read!=n)return r;
    for(unsigned i=0;i<s->count;++i) {
        const uint64_t lo=s->start+512u*(uint64_t)s->changed[i].sector;
        const uint64_t hi=lo+s->changed[i].bytes;
        const uint64_t first=at>lo?at:lo,past=at+n<hi?at+n:hi;
        if(first<past)
            memcpy((unsigned char *)buf+(size_t)(first-at),s->changed[i].data+(size_t)(first-lo),
                   (size_t)(past-first));
    }
    return r;
}

static unsigned char *pfs_selective_metadata(PfsSelectiveView *s,const AllocationProbe *p,
                                             uint32_t sector,size_t n) {
    for(unsigned i=0;i<s->count;++i) {
        const uint32_t first=s->changed[i].sector;
        if(first==sector)return s->changed[i].bytes==n?s->changed[i].data:NULL;
        if(first<sector+n/512u && sector<first+s->changed[i].bytes/512u)return NULL;
    }
    if(!n || n%512u || n/512u>24u-s->sector_count ||
       s->count>=sizeof(s->changed)/sizeof(s->changed[0]))return NULL;
    unsigned char *data=malloc(n);
    if(!data || !read_extent(p,sector,data,n)) {free(data);return NULL;}
    const unsigned i=s->count++;
    s->sector_count+=(unsigned)(n/512u);
    s->changed[i].sector=sector;s->changed[i].bytes=n;s->changed[i].data=data;
    return data;
}

static int pfs_selective_omit_row(PfsSelectiveView *s,AllocationProbe *probe,
    const PfsReservedMap *map,unsigned char *root,const unsigned char *mi,
    unsigned char *work,const DollyPfsUnformatReview *before,unsigned i,PfsUnformatNotify *guard) {
    const uint32_t node=before->rows[i].node;
    const uint32_t where=before->rows[i].sector,pos=before->rows[i].entry_offset;
    if(!pfs_reserved_used(map,where))return 0;
    unsigned char *db=pfs_selective_metadata(s,probe,where,map->width);
    if(!db || memcmp(db,"DB",2) || pos<20u || pos>map->width-20u ||
       db[pos]<20u || db[pos]>=map->width-pos || db[pos+1u]!=PFS_ENTRY_FILE ||
       word(db+pos+2u)!=node || word(db+pos+6u)!=before->rows[i].bytes)return 0;

    const uint32_t total=pages_for(before->rows[i].bytes,512u);
    const uint32_t coverage=(map->width-BITMAP_HEADER)*8u,max_pages=(map->width-BITMAP_HEADER)/4u;
    uint32_t remaining=total,anode_sector=0,page=UINT32_MAX,nr=node;
    for(unsigned steps=0;nr;++steps) {
        uint32_t seq=UINT32_MAX,physical=0;
        if(steps>=PFS_AUDIT_ANODES || !pfs_unformat_notice(guard,DOLLY_PFS_AUDIT_POLL,where,NULL))return 0;
        const unsigned char *anode=pfs_get_anode(probe,map,root,NULL,work,&seq,nr,&physical);
        if(!anode || (anode_sector && physical!=anode_sector))return 0;
        anode_sector=physical;
        unsigned char *ab=pfs_selective_metadata(s,probe,physical,map->width);
        if(!ab)return 0;
        const size_t offset=(size_t)(anode-work);
        const uint32_t blocks=word(anode),first=word(anode+4u),next=word(anode+8u);
        if(memcmp(ab+offset,anode,12u))return 0;
        if(!blocks) {
            if(total || nr!=node || next || (first && first!=UINT32_MAX))return 0;
        } else {
            if(blocks>remaining || first<map->end || first>=probe->result.blocks ||
               blocks>probe->result.blocks-first)return 0;
            const uint32_t shift=first-map->end,which=shift/coverage,bit=shift%coverage;
            if(which>=max_pages || blocks>coverage-bit || (page!=UINT32_MAX && page!=which))return 0;
            page=which;
            const uint32_t addr=word(mi+BITMAP_HEADER+4u*which);
            if(!pfs_reserved_used(map,addr))return 0;
            unsigned char *bm=pfs_selective_metadata(s,probe,addr,map->width);
            if(!bm || memcmp(bm,"BM",2) || word(bm+8u)!=page)return 0;
            for(uint32_t b=bit;b<bit+blocks;++b) {
                unsigned char *p=bm+BITMAP_HEADER+b/8u;
                const unsigned mask=128u>>(b%8u);
                if(*p&mask)return 0;
                *p|=(unsigned char)mask;
            }
        }
        remaining-=blocks;
        memset(ab+offset,0,12u);
        if((!remaining)!=(next==0u))return 0;
        nr=next;
    }
    if(remaining || total>probe->result.blocks-map->end ||
       word(root+68)>probe->result.blocks-map->end-total)return 0;
    pfs_put_word(root+68,word(root+68)+total);
    const unsigned entry=db[pos];
    memmove(db+pos,db+pos+entry,map->width-pos-entry);
    memset(db+map->width-entry,0,entry);

    return 1;
}

int dolly_pfs3_unformat_preview_omit_many(DollyBlockSource *source,uint64_t start,uint64_t length,
    const DollyPfsUnformatOmission *omit,unsigned count,DollyPfsAuditNotify notify,void *context,
    DollyBlockSource **view,DollyPfsUnformatReview *review) {
    if(review)memset(review,0,sizeof(*review));
    if(!view)return 0;
    *view=NULL;
    if(!omit || !count || count>=DOLLY_PFS_UNFORMAT_PREVIEW_MAX)return 0;
    PfsSelectiveView *s=calloc(1,sizeof(*s));
    DollyPfsUnformatReview *before=malloc(sizeof(*before));
    PfsReservedMap map={0};
    unsigned char *work=NULL,*mi=NULL;
    int passed=0;
    if(!s || !before ||
       !dolly_pfs3_unformat_open_candidate_review(source,start,length,notify,context,&s->full,before) ||
       before->omitted)goto done;
    s->start=start;
    unsigned order[DOLLY_PFS_UNFORMAT_PREVIEW_MAX],files=0;
    for(unsigned i=0;i<before->count;++i) {
        if(before->rows[i].kind==DOLLY_PFS_UNFORMAT_FILE_LINK ||
           before->rows[i].kind==DOLLY_PFS_UNFORMAT_DRAWER_LINK)goto done;
        if(before->rows[i].kind==DOLLY_PFS_UNFORMAT_FILE)++files;
    }
    if(count>=files)goto done;
    for(unsigned k=0;k<count;++k) {
        const uint32_t node=omit[k].node;
        if(!omit[k].path || !omit[k].path[0] || node<PFS_FIRST_USER_ANODE)goto done;
        unsigned row=before->count;
        for(unsigned i=0;i<before->count;++i)
            if(before->rows[i].node==node && before->rows[i].kind==DOLLY_PFS_UNFORMAT_FILE &&
               !strcmp(before->rows[i].path,omit[k].path)) {
                if(row!=before->count)goto done;
                row=i;
            }
        if(row==before->count)goto done;
        for(unsigned i=0;i<k;++i)if(order[i]==row)goto done;
        /* Remove higher entry offsets first so shared DB entries keep
         * their reviewed offsets until their own turn. */
        unsigned i=k;
        while(i) {
            const unsigned previous=order[i-1u];
            if(before->rows[previous].sector>before->rows[row].sector ||
               (before->rows[previous].sector==before->rows[row].sector &&
                before->rows[previous].entry_offset>=before->rows[row].entry_offset))break;
            order[i]=previous;
            --i;
        }
        order[i]=row;
    }

    DollyBlockStatus status=DOLLY_BLOCK_OK;
    AllocationProbe probe={.source=s->full,.start=start,.length=length,.read_status=&status};
    probe.result.block_bytes=512u;probe.result.blocks=(uint32_t)(length/512u);
    unsigned char *root=pfs_selective_metadata(s,&probe,2u,512u);
    if(!root || (word(root+4)&PFS_SUPER_INDEX))goto done;
    const uint32_t geom=word(root+64);
    map.first=word(root+56);map.end=word(root+52)+1u;
    map.width=geom>>16;map.cluster=geom&65535u;map.stride=map.width/512u;
    uint32_t available;
    if(map.width!=512u && map.width!=1024u)goto done;
    if(pfs_read_reserved_map(&probe,&map,&available) || available!=word(root+60))goto done;
    work=malloc(map.width);mi=malloc(map.width);
    if(!work || !mi ||
       pfs_check_ref(&probe,&map,word(root+PFS_BITMAP_INDEX_OFFSET),mi,"MI",0)!=PFS_REF_OK)goto done;
    PfsUnformatNotify guard={.notify=notify,.context=context};
    for(unsigned i=0;i<count;++i)
        if(!pfs_selective_omit_row(s,&probe,&map,root,mi,work,before,order[i],&guard))goto done;

    DollyBlockSource *overlay=NULL;
    if(dolly_block_open_backend(dolly_block_size(source),pfs_selective_read,pfs_selective_close,s,&overlay)
       !=DOLLY_BLOCK_OK)goto done;
    s=NULL; /* Overlay owns the inner audited candidate. */
    PfsUnformatWitness witness={.review=review};
    passed=pfs_audit_run(overlay,start,length,pfs_unformat_notice,&guard,NULL,NULL,NULL,0,&witness) &&
           !guard.findings && !guard.stopped && witness.entries+count==before->count &&
           (!review || (review->count==witness.entries && !review->omitted));
    if(passed)*view=overlay;
    else dolly_block_close(overlay);
done:
    if(!passed && review)memset(review,0,sizeof(*review));
    pfs_selective_close(s);free(before);free(map.bitmap);free(work);free(mi);
    return passed;
}

int dolly_pfs3_unformat_preview_omit(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t node,const char *reviewed_path,DollyPfsAuditNotify notify,void *context,
    DollyBlockSource **view,DollyPfsUnformatReview *review) {
    const DollyPfsUnformatOmission omit={node,reviewed_path};
    return dolly_pfs3_unformat_preview_omit_many(source,start,length,&omit,1u,notify,context,view,review);
}

static int sfs_marked_free(const unsigned char *block,uint32_t first,uint32_t count,uint32_t number) {
    if(number<first || number-first>=count)return 0;
    uint32_t bit=number-first;
    return (block[BITMAP_HEADER+bit/8u] & (128u>>(bit%8u)))!=0;
}

enum { SFS_LABEL_OFFSET=49, SFS_INFO_BYTES=36, SFS_MAX_NEW_LABEL=30, SFS_ROOT_RECYCLED=64 };

static int valid_volume_label(const unsigned char *name,size_t length) {
    for(size_t i=0;i<length;++i)
        if(name[i]<32u || name[i]==127u || name[i]==':' || name[i]=='/')return 0;
    return length!=0;
}

static int sfs_volume_label(const unsigned char *block,uint32_t width,int sfs2,char label[32]) {
    /* SFS/2 adds two bytes to the object record before its date field. */
    uint32_t offset=SFS_LABEL_OFFSET+(sfs2?2u:0u);
    const unsigned char *name=block+offset;
    const unsigned char *end=memchr(name,0,width-SFS_INFO_BYTES-offset);
    if(word(block+28)!=1u || !(name[-1]&128u) || !end || end-name>=32 ||
       !valid_volume_label(name,(size_t)(end-name)))
        return 0;
    memcpy(label,name,(size_t)(end-name)+1u);
    return 1;
}

static const char sfs_free_count_mismatch[]="SFS bitmap free count disagrees with the root object container.";

static const char *probe_sfs(AllocationProbe *probe,unsigned char *root,uint32_t dos_type,
                             int require_clean,DollySfsVolume *mount) {
    const int sfs2=dos_type==UINT32_C(0x53465302);
    if(dos_type!=UINT32_C(0x53465300) && !sfs2)
        return "This SFS variant needs separate root and bitmap validation.";
    if(sfs2)require_clean=1;
    uint32_t width=probe->result.block_bytes,last=probe->result.blocks-1u;
    if(!read_extent(probe,0,root,width))return "Unreadable SFS start root.";
    unsigned char *block=malloc(width);
    if(!block)return "Not enough memory for SFS allocation analysis.";
    const char *problem="Unreadable SFS end root.";
    if(!read_extent(probe,last,block,width))goto done;
    problem=validate_sfs_roots(root,block,width,probe->result.blocks,probe->volume_start,probe->length,dos_type);
    if(problem)goto done;
    uint32_t base=word(root+96),object=word(root+104),coverage=(width-BITMAP_HEADER)*8u;
    uint32_t pages=last/coverage+1u;
    problem="SFS bitmap or metadata location is outside the volume.";
    if(!base || base>=last || pages>last-base)goto done;
    uint32_t metadata[]={0,last,word(root+100),object,word(root+108),word(root+112)};
    for(unsigned i=2;i<sizeof(metadata)/sizeof(*metadata);++i) {
        uint32_t meta=metadata[i];
        if(!meta || meta>=last || (meta>=base && meta-base<pages))goto done;
        for(unsigned j=2;j<i;++j)
            if(meta==metadata[j])goto done;
    }
    uint32_t transaction=0;
    if(require_clean) {
        /* The supported layouts place the transaction marker after
         * the root object container and its hash table. Journal payload
         * blocks can still be marked free while replay is pending. */
        problem="Unrecognized SFS transaction block layout.";
        if(last-object<=2u)goto done;
        transaction=object+2u;
        if(transaction>=base && transaction-base<pages)goto done;
        for(unsigned i=2;i<sizeof(metadata)/sizeof(*metadata);++i)
            if(transaction==metadata[i])goto done;
        problem="Invalid or unreadable SFS transaction marker.";
        if(!read_extent(probe,transaction,block,width))goto done;
        if(sfs_header_variant(block,width,0x54524641u,transaction,sfs2)) {
            problem="SFS has a pending transaction. Mount it with SmartFilesystem and shut it down cleanly before retrying.";
            goto done;
        }
        if(sfs_header_variant(block,width,0x54525354u,transaction,sfs2)) {
            problem="SFS still has a stored transaction (TRST). Dolly requires a clean transaction marker (TROK).";
            goto done;
        }
        if(!sfs_header_variant(block,width,0x54524f4bu,transaction,sfs2))goto done;
    }
    problem="Invalid or unreadable SFS root object container.";
    if(!read_extent(probe,object,block,width) || !sfs_header_variant(block,width,0x4f424a43u,object,sfs2))goto done;
    uint32_t free_blocks=word(block+width-28u);
    if(mount || sfs2) {
        char label[32];
        problem="Invalid SFS volume label.";
        if(!sfs_volume_label(block,width,sfs2,mount?mount->label:label))goto done;
        if(mount)mount->object_block=object;
    }
    for(uint32_t page=0;page<pages;++page) {
        problem="Invalid or unreadable SFS bitmap page.";
        if(!read_extent(probe,base+page,block,width) || !sfs_header_variant(block,width,0x42544d50u,base+page,sfs2))goto done;
        uint32_t first=page*coverage;
        uint32_t limit=probe->result.blocks-first<coverage?probe->result.blocks-first:coverage;
        problem="SFS bitmap marks required metadata as free.";
        for(unsigned i=0;i<sizeof(metadata)/sizeof(*metadata);++i)
            if(sfs_marked_free(block,first,limit,metadata[i]))goto done;
        if(require_clean && sfs_marked_free(block,first,limit,transaction))goto done;
        for(uint32_t n=base>first?base:first;n<base+pages && n-first<limit;++n)
            if(sfs_marked_free(block,first,limit,n))goto done;
        count_page(probe,block+BITMAP_HEADER,first,coverage);
        if(probe->range_error) {
            problem="Could not collect the SFS Smart Copy ranges.";
            goto done;
        }
        if(probe->progress)probe->progress((unsigned)((uint64_t)(page+1u)*100u/pages));
    }
    probe->result.end_root_outside=probe->destination<=last;
    problem=probe->result.blocks-probe->result.occupied==free_blocks?NULL:
        sfs_free_count_mismatch;
done:
    free(block);
    return problem;
}

static const char *begin_allocation(AllocationProbe *probe,DollyBlockSource *source,
    uint64_t start,uint64_t length,uint32_t block_bytes,uint64_t destination_bytes,
    uint64_t volume_start,DollyAllocationReport *report,void (*progress)(unsigned),
    DollyAllocationVisit visit,void *context,uint32_t *fingerprint) {
    memset(report,0,sizeof(*report));
    uint64_t media=dolly_block_size(source);
    if(block_bytes<512u || block_bytes>4096u || (block_bytes&(block_bytes-1u)) ||
       start%512u || length%block_bytes || length/block_bytes<2u || length/block_bytes>UINT32_MAX ||
       start>media || length>media-start || volume_start%512u || length>UINT64_MAX-volume_start)
        return "Unsupported source extent or filesystem block size.";
    *probe=(AllocationProbe){.source=source,.start=start,.length=length,
        .destination=destination_bytes/block_bytes,.progress=progress,
        .visit=visit,.context=context,.volume_start=volume_start,.metadata_fingerprint=fingerprint,
        .result={.block_bytes=block_bytes,.blocks=(uint32_t)(length/block_bytes)}};
    if(fingerprint)*fingerprint=UINT32_C(2166136261);
    return NULL;
}

static const char *finish_allocation(AllocationProbe *probe,DollyAllocationReport *report) {
    emit_range(probe);
    if(probe->range_error)return "Could not collect the Smart Copy ranges.";
    *report=probe->result;
    if(probe->progress)probe->progress(100);
    return NULL;
}

static const char *probe_allocation(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,uint32_t reserved,uint64_t destination_bytes,
    uint64_t volume_start,DollyAllocationReport *report,void (*progress)(unsigned),
    DollyAllocationVisit visit,void *context,int strict,DollySfsVolume *mount,
    DollyPfs3ResizeReport *resize,uint32_t *fingerprint) {
    DollyAllocationFamily family=dolly_allocation_family(dos_type);
    if(family==DOLLY_ALLOCATION_UNKNOWN) {
        memset(report,0,sizeof(*report));
        return "Unsupported allocation bitmap family.";
    }
    AllocationProbe probe;
    const char *error=begin_allocation(&probe,source,start,length,block_bytes,destination_bytes,
                                        volume_start,report,progress,visit,context,fingerprint);
    if(error)return error;
    unsigned char *root=malloc(block_bytes);
    if(!root)return "Not enough memory for allocation analysis.";
    if(progress)progress(0);
    error=family==DOLLY_ALLOCATION_PFS?
        probe_pfs(&probe,root,reserved,strict,resize):probe_sfs(&probe,root,dos_type,strict,mount);
    free(root);
    return error?error:finish_allocation(&probe,report);
}

const char *dolly_allocation_probe(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,uint32_t reserved,uint64_t destination_bytes,
    DollyAllocationReport *report,void (*progress)(unsigned)) {
    return probe_allocation(source,start,length,dos_type,block_bytes,reserved,destination_bytes,
                            start,report,progress,NULL,NULL,0,NULL,NULL,NULL);
}

const char *dolly_pfs3_copy_plan(DollyBlockSource *source,uint64_t start,uint64_t length,
    DollyAllocationReport *report,void (*progress)(unsigned),DollyAllocationVisit visit,void *context,
    uint32_t *fingerprint) {
    if(!visit) {
        memset(report,0,sizeof(*report));
        return "Missing callback for the PFS3 Smart Copy ranges.";
    }
    AllocationProbe probe;
    const char *error=begin_allocation(&probe,source,start,length,512u,length,start,
                                       report,progress,visit,context,fingerprint);
    if(error)return error;
    unsigned char *root=malloc(512u);
    if(!root)return "Not enough memory for allocation analysis.";
    if(progress)progress(0);
    error=probe_pfs(&probe,root,2u,1,NULL);
    free(root);
    return error?error:finish_allocation(&probe,report);
}

const char *dolly_pfs3_resize_preview(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,DollyPfs3ResizeReport *report,void (*progress)(unsigned)) {
    memset(report,0,sizeof(*report));
    if(!destination_bytes || destination_bytes%512u || destination_bytes/512u>UINT32_MAX)
        return "The PFS/3 destination size must fit in a 32-bit sector count.";
    const char *error=probe_allocation(source,start,length,0x50465303u,512u,2u,
                                      destination_bytes,start,&report->allocation,
                                      progress,NULL,NULL,1,NULL,report,&report->metadata_fingerprint);
    if(error)memset(report,0,sizeof(*report));
    return error;
}

enum { PFS_LABEL_OFFSET=20, PFS_LABEL_MAX=31, PFS_MAX_NEW_LABEL=30 };

static int pfs_volume_label(const unsigned char *root,char label[32]) {
    size_t length=root[PFS_LABEL_OFFSET];
    const unsigned char *name=root+PFS_LABEL_OFFSET+1u;
    if(length>PFS_LABEL_MAX || !valid_volume_label(name,length))
        return 0;
    memcpy(label,name,length);
    label[length]=0;
    return 1;
}

uint32_t dolly_pfs_overwrite_info(DollyBlockSource *source,uint64_t start,
    uint64_t length,uint32_t block_bytes,uint32_t reserved,char label[32]) {
    unsigned char sector[512];
    label[0]=0;
    if(read_pfs_root(source,start,length,block_bytes,reserved,sector)!=DOLLY_BLOCK_OK)return 0;
    const uint32_t type=word(sector),metadata_bytes=word(sector+64)>>16;
    if((type!=0x50465301u && type!=DOLLY_PFS2_ROOT_TYPE) ||
       !word(sector+4) || word(sector+56)!=reserved || word(sector+52)<reserved ||
       metadata_bytes<block_bytes || metadata_bytes>4096u ||
       (metadata_bytes&(metadata_bytes-1u)))return 0;
    (void)pfs_volume_label(sector,label);
    if(dolly_block_read(source,start,sector,sizeof(sector)).status==DOLLY_BLOCK_OK &&
       (word(sector)==0x50465301u || word(sector)==DOLLY_PFS2_ROOT_TYPE))return type;
    label[0]=0;
    return 0;
}

const char *dolly_pfs3_mount_info(DollyBlockSource *source,uint64_t start,uint64_t length,
    char label[32]) {
    DollyAllocationReport report;
    unsigned char root[512];
    label[0]=0;
    const char *error=probe_allocation(source,start,length,0x50465303u,512u,2u,length,
                                       start,&report,NULL,NULL,NULL,1,NULL,NULL,NULL);
    if(error)return error;
    if(dolly_block_read(source,start+1024u,root,sizeof(root)).status!=DOLLY_BLOCK_OK ||
       word(root)!=0x50465301u || !pfs_volume_label(root,label))
        return "Invalid or unreadable PFS/3 volume label.";
    return NULL;
}

int dolly_pfs3_rename_volume(void *block,size_t bytes,const char *old_label,const char *new_label) {
    unsigned char *root=block;
    char current[32];
    if(!root || bytes!=512u || !old_label || !new_label || word(root)!=0x50465301u ||
       !pfs_volume_label(root,current) ||
       strcmp(current,old_label))return 0;
    size_t length=strlen(new_label);
    if(length>PFS_MAX_NEW_LABEL || !valid_volume_label((const unsigned char *)new_label,length))return 0;
    root[PFS_LABEL_OFFSET]=(unsigned char)length;
    memset(root+PFS_LABEL_OFFSET+1,0,PFS_LABEL_MAX);
    memcpy(root+PFS_LABEL_OFFSET+1,new_label,length);
    return 1;
}

enum { SFS_MAX_WRITABLE_BLOCK_BYTES=4096 };

int dolly_sfs_supported_block_size(uint32_t dos_type,uint64_t block_bytes) {
    return (dos_type==UINT32_C(0x53465300) || dos_type==UINT32_C(0x53465302)) &&
           block_bytes>=512u && block_bytes<=SFS_MAX_WRITABLE_BLOCK_BYTES &&
           !(block_bytes&(block_bytes-1u));
}

int dolly_sfs_overwrite_info(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,char label[32]) {
    label[0]=0;
    if(!dolly_sfs_supported_block_size(dos_type,block_bytes))return 0;
    AllocationProbe probe;
    DollyAllocationReport report;
    if(begin_allocation(&probe,source,start,length,block_bytes,length,start,
                        &report,NULL,NULL,NULL,NULL))return 0;
    unsigned char *block=malloc(block_bytes);
    if(!block)return 0;
    const uint32_t last=probe.result.blocks-1u,roots[]={0,last};
    const int sfs2=dos_type==UINT32_C(0x53465302);
    int found=0;
    for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);++i) {
        if(!read_extent(&probe,roots[i],block,block_bytes) ||
           !sfs_header_variant(block,block_bytes,dos_type,roots[i],sfs2) ||
           block[12] || block[13]!=(sfs2?4u:3u) ||
           !sfs_root_matches_extent(block,block_bytes,probe.result.blocks,start,length))
            continue;
        found=1;
        const uint32_t object=word(block+104);
        if(object && object<last && read_extent(&probe,object,block,block_bytes) &&
           sfs_header_variant(block,block_bytes,0x4f424a43u,object,sfs2) &&
           sfs_volume_label(block,block_bytes,sfs2,label))break;
    }
    free(block);
    return found;
}

static DollySfsRootStatus sfs_root_evidence(AllocationProbe *probe,unsigned char *block,
    uint32_t at,uint32_t dos_type) {
    const uint32_t width=probe->result.block_bytes;
    const int sfs2=dos_type==UINT32_C(0x53465302);
    if(!read_extent(probe,at,block,width))return DOLLY_SFS_ROOT_UNREADABLE;
    if(word(block)!=dos_type || word(block+8)!=at)return DOLLY_SFS_ROOT_BAD_IDENTITY;
    if(!sfs_header_variant(block,width,dos_type,at,sfs2))return DOLLY_SFS_ROOT_BAD_CHECKSUM;
    if(block[12] || block[13]!=(sfs2?4u:3u))return DOLLY_SFS_ROOT_UNSUPPORTED_VERSION;
    if(!sfs_root_matches_extent(block,width,probe->result.blocks,probe->volume_start,probe->length))
        return DOLLY_SFS_ROOT_WRONG_GEOMETRY;
    return DOLLY_SFS_ROOT_CANDIDATE;
}

const char *dolly_sfs_audit_roots(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t volume_start,uint32_t dos_type,uint32_t block_bytes,DollySfsRootAudit *audit) {
    if(!audit)return "Missing SFS root audit result.";
    *audit=(DollySfsRootAudit){0};
    if(!source || !dolly_sfs_supported_block_size(dos_type,block_bytes))
        return "Unsupported SFS audit geometry.";
    AllocationProbe probe;
    DollyAllocationReport report;
    const char *error=begin_allocation(&probe,source,start,length,block_bytes,length,
        volume_start,&report,NULL,NULL,NULL,NULL);
    if(error)return error;
    unsigned char *roots=malloc(2u*block_bytes);
    if(!roots)return "Not enough memory for SFS root audit.";
    unsigned char *end=roots+block_bytes;
    audit->last_block=probe.result.blocks-1u;
    audit->first=sfs_root_evidence(&probe,roots,0,dos_type);
    audit->last=sfs_root_evidence(&probe,end,audit->last_block,dos_type);
    if(audit->first==DOLLY_SFS_ROOT_CANDIDATE && audit->last==DOLLY_SFS_ROOT_CANDIDATE) {
        audit->anchors_agree=!validate_sfs_roots(roots,end,block_bytes,probe.result.blocks,
            volume_start,length,dos_type);
        if(audit->anchors_agree) {
            /* Only validate metadata reached from the agreed anchors, never
             * a detached signature. Re-read both roots in the strict probe. */
            audit->bitmap=word(roots+96);audit->admin=word(roots+100);
            audit->object=word(roots+104);audit->extent=word(roots+108);
            audit->index=word(roots+112);
            DollySfsVolume volume={0};
            /* SFS DosType was validated above; use the existing strict
             * SFS probe directly so no PFS copy/resize path is linked here. */
            unsigned char *scratch=malloc(block_bytes);
            if(!scratch) audit->allocation_problem="Not enough memory for allocation analysis.";
            else {
                audit->allocation_problem=probe_sfs(&probe,scratch,dos_type,1,&volume);
                free(scratch);
                if(!audit->allocation_problem)
                    audit->allocation_problem=finish_allocation(&probe,&report);
            }
            audit->allocation_checked=!audit->allocation_problem;
            audit->counter_mismatch=audit->allocation_problem==sfs_free_count_mismatch;
        }
    }
    free(roots);
    return NULL;
}

const char *dolly_sfs_copy_plan(DollyBlockSource *source,uint64_t volume_start,uint32_t dos_type,
    uint32_t block_bytes,DollyAllocationReport *report,void (*progress)(unsigned),
    DollyAllocationVisit visit,void *context,uint32_t *fingerprint) {
    if(dolly_allocation_family(dos_type)!=DOLLY_ALLOCATION_SFS)
        return "Unsupported SFS Smart Copy type.";
    uint64_t length=dolly_block_size(source);
    return probe_allocation(source,0,length,dos_type,block_bytes,0,length,volume_start,
                            report,progress,visit,context,1,NULL,NULL,fingerprint);
}

const char *dolly_allocation_verify_copy(DollyBlockSource *target,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,uint32_t expected_fingerprint) {
    const int pfs=dos_type==0x50465303u;
    if(pfs ? block_bytes!=512u : !dolly_sfs_supported_block_size(dos_type,block_bytes))
        return "Unsupported Smart Copy verification geometry.";
    DollyAllocationReport report;
    uint32_t fingerprint;
    const char *error=probe_allocation(target,start,length,dos_type,block_bytes,pfs?2u:0u,length,start,
                                      &report,NULL,NULL,NULL,1,NULL,NULL,&fingerprint);
    if(error)return error;
    return fingerprint==expected_fingerprint?NULL:"Allocation metadata differs from the Smart Copy plan.";
}

const char *dolly_sfs_volume_info(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint32_t dos_type,uint32_t block_bytes,DollySfsVolume *volume) {
    *volume=(DollySfsVolume){0};
    if(!dolly_sfs_supported_block_size(dos_type,block_bytes))
        return "Unsupported SFS volume geometry.";
    DollyAllocationReport report;
    DollySfsVolume verified={0};
    const char *error=probe_allocation(source,start,length,dos_type,block_bytes,0,length,
                                       start,&report,NULL,NULL,NULL,1,&verified,NULL,NULL);
    if(!error)*volume=verified;
    return error;
}

typedef struct SfsView {
    DollyBlockSource *source;
    uint64_t source_offset,source_length,end_root_offset;
    uint64_t object_offset,clear_offset;
    uint32_t block_bytes,source_bitmap,destination_bitmap,source_pages,destination_pages;
    int sfs2;
    /* Start root, end root, then optional bitmap workspace, root object and zero block. */
    unsigned char blocks[];
} SfsView;

static void put_word(unsigned char *p,uint32_t value) {
    p[0]=(unsigned char)(value>>24); p[1]=(unsigned char)(value>>16);
    p[2]=(unsigned char)(value>>8); p[3]=(unsigned char)value;
}

typedef struct PfsResizePatch {
    uint64_t offset;
    uint32_t bytes;
    unsigned char *data;
} PfsResizePatch;

typedef struct PfsResizeView {
    DollyBlockSource *source;
    uint64_t start,length,extension_offset;
    PfsResizePatch *patches;
    uint32_t patch_count,patch_capacity;
    unsigned char root[512],extension[512];
} PfsResizeView;

static void overlay_bytes(void *out,uint64_t offset,size_t bytes,const unsigned char *patch,
                          uint64_t patch_offset,size_t patch_bytes) {
    uint64_t first=offset>patch_offset?offset:patch_offset;
    uint64_t end=offset+bytes,patch_end=patch_offset+patch_bytes;
    if(end>patch_end)end=patch_end;
    if(first<end)
        memcpy((unsigned char *)out+(size_t)(first-offset),patch+(size_t)(first-patch_offset),
               (size_t)(end-first));
}

static DollyBlockReadResult read_pfs_resize(void *context,uint64_t offset,void *out,size_t bytes) {
    PfsResizeView *view=context;
    size_t from_source=0;
    if(offset<view->length) {
        uint64_t available=view->length-offset;
        from_source=available<bytes?(size_t)available:bytes;
        DollyBlockReadResult result=dolly_block_read(view->source,view->start+offset,out,from_source);
        if(result.status!=DOLLY_BLOCK_OK)return result;
    }
    if(from_source<bytes)memset((unsigned char *)out+from_source,0,bytes-from_source);
    overlay_bytes(out,offset,bytes,view->root,1024u,sizeof(view->root));
    if(view->extension_offset)
        overlay_bytes(out,offset,bytes,view->extension,view->extension_offset,sizeof(view->extension));
    uint32_t low=0,high=view->patch_count;
    while(low<high) {
        uint32_t middle=low+(high-low)/2u;
        const PfsResizePatch *patch=&view->patches[middle];
        if(patch->offset+patch->bytes<=offset)low=middle+1u;
        else high=middle;
    }
    for(uint32_t i=low;i<view->patch_count && view->patches[i].offset<offset+bytes;++i) {
        const PfsResizePatch *patch=&view->patches[i];
        overlay_bytes(out,offset,bytes,patch->data,patch->offset,patch->bytes);
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void close_pfs_resize(void *context) {
    PfsResizeView *view=context;
    for(uint32_t i=0;i<view->patch_count;++i)free(view->patches[i].data);
    free(view->patches);
    free(view);
}

static int pfs_patch_order(const void *left,const void *right) {
    const PfsResizePatch *a=left,*b=right;
    return (a->offset>b->offset)-(a->offset<b->offset);
}

static unsigned char *pfs_patch(PfsResizeView *view,uint32_t block,uint32_t bytes) {
    if(view->patch_count==view->patch_capacity) {
        uint32_t capacity=view->patch_capacity?view->patch_capacity*2u:8u;
        PfsResizePatch *patches=realloc(view->patches,capacity*sizeof(*patches));
        if(!patches)return NULL;
        view->patches=patches;
        view->patch_capacity=capacity;
    }
    unsigned char *data=malloc(bytes);
    if(data)view->patches[view->patch_count++]=(PfsResizePatch){(uint64_t)block*512u,bytes,data};
    return data;
}

static unsigned char *pfs_cleanup_patch(PfsResizeView *view,uint32_t block,uint32_t bytes,
                                        const unsigned char *original) {
    uint64_t offset=(uint64_t)block*512u;
    for(uint32_t i=0;i<view->patch_count;++i)
        if(view->patches[i].offset==offset)
            return view->patches[i].bytes==bytes?view->patches[i].data:NULL;
    unsigned char *patch=pfs_patch(view,block,bytes);
    if(patch)memcpy(patch,original,bytes);
    return patch;
}

static int stage_pfs_cleanup(PfsResizeView *view,const DollyPfs3ResizeReport *report,
                             uint32_t data_start) {
    uint32_t width=report->reserved_block_bytes,options=word(view->root+4);
    const AllocationProbe probe={.source=view->source,.start=view->start,.length=view->length,
        .result=report->allocation};
    PfsReservedMap map={.first=2u,.end=data_start,.width=width,.cluster=word(view->root+64)&65535u,
                        .stride=width/512u};
    unsigned char *work=malloc(width);
    uint32_t blocks[DOLLY_PFS3_DELDIR_BLOCK_LIMIT]={0},indexes[PFS_SUPER_ANODE_INDEXES],free_count;
    uint32_t count=1,removed=0;
    int ok=0;
    if(!work || pfs_read_reserved_map(&probe,&map,&free_count))goto done;
    if(!(options&PFS_DELDIR))goto done;
    blocks[0]=word(view->root+80);
    if(options&(PFS_SUPER_INDEX|PFS_EXTENDED_DELDIR)) {
        if(!pfs_read_metadata(&probe,&map,word(view->root+88),work,"EX"))goto done;
        if(options&PFS_SUPER_INDEX)
            for(uint32_t i=0;i<PFS_SUPER_ANODE_INDEXES;++i)
                indexes[i]=word(work+PFS_SUPER_ANODE_INDEX_OFFSET+4u*i);
        if(options&PFS_EXTENDED_DELDIR) {
            count=(uint32_t)work[54]<<8|work[55];
            if(count>DOLLY_PFS3_DELDIR_BLOCK_LIMIT)goto done;
            for(uint32_t i=0;i<count;++i)blocks[i]=word(work+144u+4u*i);
        }
    }
    uint32_t loaded=UINT32_MAX,physical=0;
    for(uint32_t i=0;i<count;++i) {
        uint32_t mask=report->deleted_cleanup_slots[i];
        if(!mask)continue;
        if(!pfs_read_metadata(&probe,&map,blocks[i],work,"DD") || word(work+8)!=i)goto done;
        unsigned char *directory=pfs_cleanup_patch(view,blocks[i],width,work);
        if(!directory)goto done;
        loaded=UINT32_MAX;
        for(uint32_t slot=0;slot<PFS_DELDIR_ENTRIES;++slot) {
            if(!(mask&(UINT32_C(1)<<slot)))continue;
            unsigned char *entry=directory+32u+PFS_DELDIR_ENTRY_BYTES*slot;
            uint32_t nr=word(entry),budget=pages_for(word(entry+4),512u)+1u;
            if(!nr)goto done;
            while(nr) {
                if(nr<PFS_FIRST_USER_ANODE || !budget--)goto done;
                const unsigned char *node=pfs_get_anode(&probe,&map,view->root,
                    options&PFS_SUPER_INDEX?indexes:NULL,work,&loaded,nr,&physical);
                if(!node)goto done;
                unsigned char *patch=pfs_cleanup_patch(view,physical,width,work);
                if(!patch)goto done;
                memset(patch+(node-work),0,12u);
                nr=word(node+8);
            }
            put_word(entry,0);
            ++removed;
        }
    }
    ok=removed==report->deleted_cleanup_candidates;
done:
    free(map.bitmap);
    free(work);
    return ok;
}

static void pfs_set_reserved(PfsReservedMap *map,uint32_t block,int available) {
    uint32_t slot=(block-map->first)/(map->width/512u);
    unsigned char *byte=map->bitmap+BITMAP_HEADER+slot/8u;
    unsigned char mask=(unsigned char)(128u>>(slot%8u));
    if(available)*byte|=mask;
    else *byte&=(unsigned char)~mask;
}

static uint32_t pfs_take_reserved(PfsReservedMap *map,uint32_t *slot) {
    uint32_t stride=map->width/512u,limit=(map->end-map->first)/stride;
    while(*slot<limit) {
        uint32_t current=(*slot)++;
        if(!pfs_reserved_free(map,current))continue;
        uint32_t block=map->first+current*stride;
        pfs_set_reserved(map,block,0);
        return block;
    }
    return 0;
}

static void pfs_init_bitmap_block(unsigned char *block,uint32_t bytes,
    const char id[2],uint32_t stamp,uint32_t sequence) {
    memset(block,0,bytes);
    memcpy(block,id,2);
    put_word(block+4,stamp);
    put_word(block+8,sequence);
}

static int stage_pfs_old_tail(PfsResizeView *view,const AllocationProbe *probe,
    const PfsReservedMap *map,const DollyPfs3ResizeReport *plan,unsigned char *index) {
    uint32_t width=map->width,capacity=(width-BITMAP_HEADER)*8u,per_index=capacity/32u;
    uint32_t last=plan->source_bitmap_pages-1u;
    uint64_t first=(uint64_t)map->end+(uint64_t)last*capacity;
    if(plan->allocation.blocks<=first || plan->allocation.blocks-first>capacity)return 0;
    uint32_t first_bit=plan->allocation.blocks-(uint32_t)first;
    uint64_t target_bits=plan->destination_blocks-first;
    uint32_t end_bit=target_bits<capacity?(uint32_t)target_bits:capacity;
    if(first_bit==end_bit)return 1;
    uint32_t idx=word(view->root+PFS_BITMAP_INDEX_OFFSET+4u*(last/per_index));
    if(!pfs_read_metadata(probe,map,idx,index,"MI") || word(index+8)!=last/per_index)return 0;
    uint32_t page=word(index+BITMAP_HEADER+4u*(last%per_index));
    unsigned char *bitmap=pfs_patch(view,page,width);
    if(!bitmap || !pfs_read_metadata(probe,map,page,bitmap,"BM") || word(bitmap+8)!=last)return 0;
    for(uint32_t bit=first_bit;bit<end_bit;++bit)
        bitmap[BITMAP_HEADER+bit/8u]|=(unsigned char)(128u>>(bit%8u));
    return 1;
}

static uint32_t pfs_group_pages(uint32_t pages,uint32_t base,uint32_t per_index) {
    if(pages<=base)return 0;
    return pages-base<per_index?pages-base:per_index;
}

static int stage_pfs_index(PfsResizeView *view,const AllocationProbe *probe,PfsReservedMap *map,
    const DollyPfs3ResizeReport *plan,uint32_t group,unsigned char *index,uint32_t *slot) {
    uint32_t width=map->width,per_index=(width-BITMAP_HEADER)/4u,base=group*per_index;
    uint32_t old=pfs_group_pages(plan->source_bitmap_pages,base,per_index);
    uint32_t target=pfs_group_pages(plan->destination_bitmap_pages,base,per_index);
    unsigned char *pointer=view->root+PFS_BITMAP_INDEX_OFFSET+4u*group;
    uint32_t address=word(pointer),stamp=word(view->root+8);
    if(old) {
        if(!pfs_read_metadata(probe,map,address,index,"MI") || word(index+8)!=group)return 0;
        /* Inactive entries must not hide pointers to reserved blocks. */
        for(uint32_t i=old;i<per_index;++i)
            if(word(index+BITMAP_HEADER+4u*i))return 0;
    } else {
        if(address || !(address=pfs_take_reserved(map,slot)))return 0;
        pfs_init_bitmap_block(index,width,"MI",stamp,group);
        put_word(pointer,address);
    }
    for(uint32_t i=old;i<target;++i) {
        uint32_t page=pfs_take_reserved(map,slot);
        unsigned char *bitmap=page?pfs_patch(view,page,width):NULL;
        if(!bitmap)return 0;
        pfs_init_bitmap_block(bitmap,width,"BM",stamp,base+i);
        memset(bitmap+BITMAP_HEADER,0xff,width-BITMAP_HEADER);
        put_word(index+BITMAP_HEADER+4u*i,page);
    }
    for(uint32_t i=target;i<old;++i) {
        unsigned char *entry=index+BITMAP_HEADER+4u*i;
        uint32_t page=word(entry);
        if(!pfs_reserved_used(map,page))return 0;
        pfs_set_reserved(map,page,1);
        put_word(entry,0);
    }
    if(!target) {
        pfs_set_reserved(map,address,1);
        put_word(pointer,0);
        return 1;
    }
    unsigned char *patch=pfs_patch(view,address,width);
    if(!patch)return 0;
    memcpy(patch,index,width);
    return 1;
}

static int stage_pfs_bitmaps(PfsResizeView *view,const DollyPfs3ResizeReport *plan,uint32_t data_start) {
    uint32_t width=plan->reserved_block_bytes,per_index=(width-BITMAP_HEADER)/4u;
    uint32_t old=plan->source_bitmap_pages,target=plan->destination_bitmap_pages;
    uint32_t lower=old<target?old:target,upper=old<target?target:old;
    uint32_t slot=0;
    PfsReservedMap map={.first=2,.end=data_start,.width=width,.cluster=word(view->root+64)&65535u,
                        .stride=width/512u};
    AllocationProbe probe={.source=view->source,.start=view->start,.length=view->length,
                            .result={.block_bytes=512}};
    uint32_t free_reserved;
    unsigned char *index=malloc(width);
    int ok=0;
    if(!index || pfs_read_reserved_map(&probe,&map,&free_reserved) ||
       free_reserved!=plan->bitmap_reserved_free)goto done;
    if(plan->destination_blocks>plan->allocation.blocks && !stage_pfs_old_tail(view,&probe,&map,plan,index))
        goto done;
    if(lower!=upper) {
        for(uint32_t group=lower/per_index;group<pages_for(upper,per_index);++group)
            if(!stage_pfs_index(view,&probe,&map,plan,group,index,&slot))goto done;
        unsigned char *patch=pfs_patch(view,map.first+1u,map.bitmap_bytes);
        if(!patch)goto done;
        memcpy(patch,map.bitmap,map.bitmap_bytes);
    }
    ok=1;
done:
    free(index);
    free(map.bitmap);
    return ok;
}

static int pfs_geometry_matches(const DollyPfs3RdbGeometry *geometry,const DollyPfs3ResizeReport *report) {
    return report->stored_geometry_valid && geometry->heads==report->stored_heads &&
           geometry->blocks_per_track==report->stored_blocks_per_track &&
           geometry->low_cyl==report->stored_low_cyl && geometry->high_cyl==report->stored_high_cyl;
}

static int pfs_geometry_extent(const DollyPfs3RdbGeometry *geometry,uint64_t bytes) {
    const uint64_t cylinder=(uint64_t)geometry->heads*geometry->blocks_per_track;
    if(!cylinder || geometry->high_cyl<geometry->low_cyl || geometry->start_bytes%512u || bytes%512u)
        return 0;
    const uint64_t start=geometry->start_bytes/512u,blocks=bytes/512u;
    return start%cylinder==0 && blocks%cylinder==0 && start/cylinder==geometry->low_cyl &&
           blocks/cylinder==(uint64_t)geometry->high_cyl-geometry->low_cyl+1u;
}

static void pfs_store_geometry(unsigned char *extension,const DollyPfs3RdbGeometry *to) {
    unsigned char *env=extension+PFS_STORED_DOSENV_OFFSET;
    put_word(env+12,to->heads);
    put_word(env+20,to->blocks_per_track);
    put_word(env+36,to->low_cyl);
    put_word(env+40,to->high_cyl);
}

const char *dolly_pfs3_copy_geometry(DollyBlockSource *source,
    const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    DollyBlockSource **view,uint32_t *fingerprint) {
    unsigned char root[512],extension[512];
    if(view)*view=NULL;
    const uint64_t length=dolly_block_size(source);
    if(dolly_block_read(source,1024u,root,sizeof(root)).status!=DOLLY_BLOCK_OK ||
       word(root)!=0x50465301u || word(root+84)!=length/512u)
        return "Cannot read the PFS/3 root for Smart Copy geometry.";
    const uint32_t flags=word(root+4);
    if(!(flags&PFS_STORED_GEOMETRY))return NULL;
    const uint32_t block=word(root+88),width=word(root+64)>>16;
    const uint32_t end=word(root+52);
    if(!(flags&PFS_ROOT_EXTENSION) || (width!=512u && width!=1024u) ||
       end>=length/512u || !pfs_metadata_address(block,2u,end+1u,width/512u) ||
       block-2u<(word(root+64)&65535u) ||
       dolly_block_read(source,(uint64_t)block*512u,extension,sizeof(extension)).status!=DOLLY_BLOCK_OK ||
       memcmp(extension,"EX",2) || word(extension+28))
        return "Invalid PFS/3 root extension for Smart Copy geometry.";
    DollyPfs3ResizeReport stored={0};
    pfs_audit_stored_geometry(extension,root,512u,&stored);
    if(!pfs_geometry_extent(from,length) || !pfs_geometry_matches(from,&stored))
        return "Stored PFS/3 geometry disagrees with the selected source RDB.";
    if(!pfs_geometry_extent(to,length))
        return "PFS/3 destination RDB geometry disagrees with the selected extent.";
    if(!view || pfs_geometry_matches(to,&stored))return NULL;
    PfsResizeView *staged=calloc(1,sizeof(*staged));
    if(!staged)return "Not enough memory to stage PFS/3 Smart Copy geometry.";
    staged->source=source;
    staged->length=length;
    staged->extension_offset=(uint64_t)block*512u;
    memcpy(staged->root,root,sizeof(root));
    memcpy(staged->extension,extension,sizeof(extension));
    pfs_store_geometry(staged->extension,to);
    if(dolly_block_open_backend(length,read_pfs_resize,close_pfs_resize,staged,view)!=DOLLY_BLOCK_OK) {
        close_pfs_resize(staged);
        return "Cannot open the staged PFS/3 Smart Copy geometry.";
    }
    DollyAllocationReport report;
    const char *error=probe_allocation(*view,0,length,0x50465303u,512u,2u,length,0,
                                      &report,NULL,NULL,NULL,1,NULL,NULL,fingerprint);
    if(error) {
        dolly_block_close(*view);
        *view=NULL;
    }
    return error;
}

static const char *open_pfs3_resized_source(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    DollyPfs3ResizeReport *report,DollyBlockSource **view,const DollyPfs3ResizeReport *reviewed,
    void (*progress)(unsigned)) {
    *view=NULL;
    const char *error=dolly_pfs3_resize_preview(source,start,length,destination_bytes,report,progress);
    if(error)return error;
    const int cleanup=reviewed!=NULL;
    if(cleanup && (reviewed->metadata_fingerprint!=report->metadata_fingerprint ||
       reviewed->allocation.blocks!=report->allocation.blocks ||
       reviewed->destination_blocks!=report->destination_blocks ||
       reviewed->issues!=report->issues ||
       reviewed->deleted_cleanup_candidates!=report->deleted_cleanup_candidates ||
       memcmp(reviewed->deleted_cleanup_slots,report->deleted_cleanup_slots,sizeof(report->deleted_cleanup_slots))))
        return "PFS/3 cleanup plan changed. Review the current plan before staging.";
    const uint32_t geometry_issue=report->issues&DOLLY_PFS3_RESIZE_STORED_GEOMETRY;
    if(geometry_issue) {
        if(!from || !to)return "Staging a resize with stored PFS/3 geometry needs separate validation.";
        /* A partition-only reader starts at zero while the RDB retains
         * the physical position used by stored PFS geometry. */
        const int partition_view=!start && dolly_block_size(source)==length;
        if((!partition_view && from->start_bytes!=start) ||
           !pfs_geometry_extent(from,length) || !pfs_geometry_matches(from,report))
            return "Stored PFS/3 geometry disagrees with the selected source RDB.";
        if(!pfs_geometry_extent(to,destination_bytes))
            return "PFS/3 destination RDB geometry disagrees with the selected extent.";
    }
    if(cleanup && !report->deleted_cleanup_candidates)return "PFS/3 cleanup found no qualified entries.";
    uint32_t allowed=geometry_issue|(cleanup?DOLLY_PFS3_RESIZE_DELETED_TAIL:0u);
    if(report->issues&~allowed)return "The PFS/3 resize preflight found blockers.";
    if(destination_bytes==length)return "Staging requires a different PFS/3 size.";
    PfsResizeView *staged=calloc(1,sizeof(*staged));
    if(!staged)return "Not enough memory to stage the PFS/3 resize.";
    staged->source=source;
    staged->start=start;
    staged->length=length;
    error="Cannot re-read the PFS/3 metadata for staging.";
    if(dolly_block_read(source,start+1024u,staged->root,sizeof(staged->root)).status!=DOLLY_BLOCK_OK)
        goto fail;
    uint32_t flags=word(staged->root+4),data_start=word(staged->root+52)+1u;
    if(word(staged->root)!=0x50465301u || word(staged->root+84)!=report->allocation.blocks ||
       (word(staged->root+64)>>16)!=report->reserved_block_bytes ||
       data_start<=2u || data_start>=report->allocation.blocks)goto fail;
    if(((flags&PFS_STORED_GEOMETRY)!=0u) != (geometry_issue!=0u)) {
        error="Stored PFS/3 geometry flags changed during staging.";
        goto fail;
    }
    if((flags&512u) || geometry_issue) {
        uint32_t block=word(staged->root+88);
        uint64_t offset=(uint64_t)block*512u;
        if(!(flags&PFS_ROOT_EXTENSION) ||
           !pfs_metadata_address(block,2u,data_start,report->reserved_block_bytes/512u) ||
           dolly_block_read(source,start+offset,staged->extension,sizeof(staged->extension)).status!=DOLLY_BLOCK_OK ||
           memcmp(staged->extension,"EX",2))goto fail;
        if(flags&512u)staged->extension[48]=staged->extension[49]=0;
        if(geometry_issue) {
            DollyPfs3ResizeReport fresh={0};
            pfs_audit_stored_geometry(staged->extension,staged->root,512u,&fresh);
            if(!pfs_geometry_matches(from,&fresh)) {
                error="Stored PFS/3 geometry changed during staging.";
                goto fail;
            }
            pfs_store_geometry(staged->extension,to);
        }
        staged->extension_offset=offset;
    }
    if((destination_bytes>length || report->source_bitmap_pages!=report->destination_bitmap_pages) &&
       !stage_pfs_bitmaps(staged,report,data_start)) {
        error="Cannot stage the PFS/3 bitmap, indexes or reserved allocation.";
        goto fail;
    }
    if(cleanup && !stage_pfs_cleanup(staged,report,data_start)) {
        error="Cannot stage the PFS/3 deleted-file cleanup.";
        goto fail;
    }
    uint32_t free_reserved=report->bitmap_reserved_free-report->additional_reserved_blocks+
                           report->released_reserved_blocks;
    put_word(staged->root+60,free_reserved);
    put_word(staged->root+68,report->destination_free);
    put_word(staged->root+76,0);
    put_word(staged->root+84,report->destination_blocks);
    error="Cannot open the staged PFS/3 resize.";
    if(staged->patch_count>1u)
        qsort(staged->patches,staged->patch_count,sizeof(*staged->patches),pfs_patch_order);
    for(uint32_t i=1;i<staged->patch_count;++i) {
        const PfsResizePatch *previous=&staged->patches[i-1u];
        if(previous->offset+previous->bytes>staged->patches[i].offset)goto fail;
    }
    if(dolly_block_open_backend(destination_bytes,read_pfs_resize,close_pfs_resize,staged,view)!=DOLLY_BLOCK_OK)
        goto fail;

    DollyPfs3ResizeReport checked;
    error=dolly_pfs3_resize_preview(*view,0,destination_bytes,destination_bytes,&checked,NULL);
    if(!error && (checked.issues!=geometry_issue || (geometry_issue && !pfs_geometry_matches(to,&checked)) ||
                  checked.allocation.occupied!=report->allocation.occupied ||
                  checked.destination_free!=report->destination_free ||
                  checked.bitmap_reserved_free!=free_reserved ||
                  checked.deleted_entries!=report->deleted_entries-(cleanup?report->deleted_cleanup_candidates:0u) ||
                  checked.deleted_reused!=(cleanup?0u:report->deleted_reused)))
        error="The staged PFS/3 metadata disagrees with the resize preflight.";
    if(error) {
        dolly_block_close(*view);
        *view=NULL;
    } else report->staged_metadata_fingerprint=checked.metadata_fingerprint;
    return error;
fail:
    close_pfs_resize(staged);
    return error;
}

const char *dolly_pfs3_open_resized_source(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,DollyPfs3ResizeReport *report,DollyBlockSource **view,void (*progress)(unsigned)) {
    return open_pfs3_resized_source(source,start,length,destination_bytes,NULL,NULL,report,view,NULL,progress);
}

const char *dolly_pfs3_stage_cleanup_resize(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    const DollyPfs3ResizeReport *reviewed,DollyPfs3ResizeReport *report,DollyBlockSource **view) {
    *view=NULL;
    if(!reviewed || reviewed==report)return "PFS/3 cleanup requires a separate reviewed preview.";
    return open_pfs3_resized_source(source,start,length,destination_bytes,from,to,report,view,reviewed,NULL);
}

const char *dolly_pfs3_preview_rdb_resize(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t destination_bytes,const DollyPfs3RdbGeometry *from,const DollyPfs3RdbGeometry *to,
    DollyPfs3ResizeReport *report,DollyBlockSource **view,void (*progress)(unsigned)) {
    return open_pfs3_resized_source(source,start,length,destination_bytes,from,to,report,view,NULL,progress);
}

static void seal_sfs_block(unsigned char *block,uint32_t width,int sfs2) {
    put_word(block+4,0);
    put_word(block+4,0u-sfs_sum(block,width)-(sfs2?1u:0u));
}

int dolly_sfs_rename_volume(void *data,uint32_t dos_type,uint32_t width,uint32_t object_block,
    const char *old_label,const char *new_label) {
    unsigned char *block=data;
    char current[32];
    const int sfs2=dos_type==0x53465302u;
    if(!block || !object_block || !old_label || !new_label ||
       !dolly_sfs_supported_block_size(dos_type,width) ||
       !sfs_header_variant(block,width,0x4f424a43u,object_block,sfs2) ||
       word(block+12) || word(block+16) || word(block+20) ||
       !sfs_volume_label(block,width,sfs2,current) || strcmp(current,old_label))return 0;
    size_t length=strlen(new_label);
    if(length>SFS_MAX_NEW_LABEL || !valid_volume_label((const unsigned char *)new_label,length))return 0;
    unsigned char *name=block+SFS_LABEL_OFFSET+(sfs2?2u:0u),*limit=block+width-SFS_INFO_BYTES;
    unsigned char *comment=name+strlen(current)+1u;
    unsigned char *comment_end=memchr(comment,0,(size_t)(limit-comment));
    if(!comment_end)return 0;
    size_t comment_bytes=(size_t)(comment_end-comment)+1u;
    if(length+1u+comment_bytes>(size_t)(limit-name))return 0;
    unsigned char *new_end=name+length+1u+comment_bytes;
    unsigned char *old_end=comment_end+1u;
    /* A growing label may consume padding, never another record. */
    for(const unsigned char *p=old_end;p<new_end;++p)
        if(*p)return 0;
    memmove(name+length+1u,comment,comment_bytes);
    memcpy(name,new_label,length+1u);
    if(new_end<old_end)memset(new_end,0,(size_t)(old_end-new_end));
    seal_sfs_block(block,width,sfs2);
    return 1;
}

static void patch_sfs_root(unsigned char *root,uint32_t width,uint64_t begin,uint64_t end,int sfs2) {
    put_word(root+32,(uint32_t)(begin>>32));
    put_word(root+36,(uint32_t)begin);
    put_word(root+40,(uint32_t)(end>>32));
    put_word(root+44,(uint32_t)end);
    seal_sfs_block(root,width,sfs2);
}

/* Trim the requested bit range to this page. A set bit means free space. */
static void set_sfs_bits(unsigned char *map,uint32_t first,uint32_t coverage,
                         uint32_t begin,uint64_t end,int free_bits) {
    if(begin>=end)return;
    uint32_t bit=begin>first?begin-first:0;
    uint32_t limit=end<=first?0:end-first<coverage?(uint32_t)(end-first):coverage;
    for(;bit<limit;++bit) {
        unsigned char mask=(unsigned char)(128u>>(bit%8u));
        unsigned char *byte=&map[BITMAP_HEADER+bit/8u];
        if(free_bits)*byte|=mask;
        else *byte&=(unsigned char)~mask;
    }
}

static DollyBlockReadResult read_sfs_source_bitmap(const SfsView *view,uint32_t page,unsigned char *map) {
    uint32_t width=view->block_bytes,number=view->source_bitmap+page;
    if(page>=view->source_pages)return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    DollyBlockReadResult read=dolly_block_read(view->source,view->source_offset+(uint64_t)number*width,map,width);
    if(read.status==DOLLY_BLOCK_OK && !sfs_header_variant(map,width,0x42544d50u,number,view->sfs2))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return read;
}

static DollyBlockReadResult read_sfs_bitmap(const SfsView *view,uint32_t page,unsigned char *map) {
    const uint32_t width=view->block_bytes,coverage=(width-BITMAP_HEADER)*8u;
    const uint32_t first=page*coverage;
    const uint32_t old_last=(uint32_t)(view->source_length/width)-1u;
    const uint32_t new_last=(uint32_t)(view->end_root_offset/width);
    if(page<view->source_pages) {
        DollyBlockReadResult read=read_sfs_source_bitmap(view,page,map);
        if(read.status!=DOLLY_BLOCK_OK)return read;
    } else {
        memset(map,0,width);
        put_word(map,0x42544d50u);
    }
    put_word(map+8,view->destination_bitmap+page);
    set_sfs_bits(map,first,coverage,old_last,new_last,1);
    set_sfs_bits(map,first,coverage,view->source_bitmap,
                 (uint64_t)view->source_bitmap+view->source_pages,1);
    set_sfs_bits(map,first,coverage,view->destination_bitmap,
                 (uint64_t)view->destination_bitmap+view->destination_pages,0);
    set_sfs_bits(map,first,coverage,new_last,(uint64_t)first+coverage,0);
    seal_sfs_block(map,width,view->sfs2);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,width};
}

static DollyBlockReadResult read_sfs_view(void *context,uint64_t offset,void *out,size_t bytes) {
    SfsView *view=context;
    size_t copied=0;
    if(offset<view->source_length) {
        uint64_t available=view->source_length-offset;
        copied=available<bytes?(size_t)available:bytes;
        DollyBlockReadResult read=dolly_block_read(view->source,view->source_offset+offset,out,copied);
        if(read.status!=DOLLY_BLOCK_OK)return read;
    }
    if(copied<bytes)memset((unsigned char *)out+copied,0,bytes-copied);
    uint32_t width=view->block_bytes;
    overlay_bytes(out,offset,bytes,view->blocks,0,width);
    overlay_bytes(out,offset,bytes,view->blocks+width,view->end_root_offset,width);
    if(view->object_offset)
        overlay_bytes(out,offset,bytes,view->blocks+3u*width,view->object_offset,width);
    if(view->clear_offset)
        overlay_bytes(out,offset,bytes,view->blocks+4u*width,view->clear_offset,width);
    uint32_t first=(uint32_t)(offset/width),end=(uint32_t)((offset+bytes-1u)/width)+1u;
    if(first<view->destination_bitmap)first=view->destination_bitmap;
    if(end>view->destination_bitmap+view->destination_pages)end=view->destination_bitmap+view->destination_pages;
    for(uint32_t number=first;number<end;++number) {
        unsigned char *map=view->blocks+2u*width;
        DollyBlockReadResult read=read_sfs_bitmap(view,number-view->destination_bitmap,map);
        if(read.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){read.status,0};
        overlay_bytes(out,offset,bytes,map,(uint64_t)number*width,width);
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void close_sfs_view(void *context) { free(context); }

const char *dolly_sfs_open_relocated_source(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t from,uint64_t to,uint32_t dos_type,uint32_t width,DollyBlockSource **view) {
    *view=NULL;
    uint64_t media=dolly_block_size(source);
    const int sfs2=dos_type==UINT32_C(0x53465302);
    if((dos_type!=UINT32_C(0x53465300) && !sfs2) || width<512u || width>4096u || (width&(width-1u)) || length%width ||
       length/width<2u || length/width>UINT32_MAX || from%512u || to%512u ||
       offset%512u || offset>media || length>media-offset ||
       length>UINT64_MAX-from || length>UINT64_MAX-to)
        return "Unsupported SFS relocation extent.";
    SfsView *relocation=malloc(sizeof(*relocation)+2u*width);
    if(!relocation)return "Not enough memory to stage both SFS roots.";
    *relocation=(SfsView){.source=source,.source_offset=offset,.source_length=length,
                               .end_root_offset=length-width,.block_bytes=width};
    unsigned char *root=relocation->blocks,*end=root+width;
    const char *problem="Cannot read both SFS roots for relocation.";
    if(dolly_block_read(source,offset,root,width).status==DOLLY_BLOCK_OK &&
       dolly_block_read(source,offset+length-width,end,width).status==DOLLY_BLOCK_OK) {
        uint32_t blocks=(uint32_t)(length/width);
        problem=validate_sfs_roots(root,end,width,blocks,from,length,dos_type);
        if(!problem) {
            patch_sfs_root(root,width,to,to+length,sfs2);
            patch_sfs_root(end,width,to,to+length,sfs2);
            problem=validate_sfs_roots(root,end,width,blocks,to,length,dos_type);
            if(!problem && dolly_block_open_backend(length,read_sfs_view,close_sfs_view,
                                                     relocation,view)!=DOLLY_BLOCK_OK)
                problem="Cannot open the staged SFS copy source.";
        }
    }
    if(problem)free(relocation);
    return problem;
}

typedef enum SfsRangeStatus {
    SFS_RANGE_FREE, SFS_RANGE_OCCUPIED, SFS_RANGE_UNREADABLE
} SfsRangeStatus;

/* Check [begin,end) in the source, skipping bitmap pages released by a shrink. */
static SfsRangeStatus check_sfs_free_range(const SfsView *view,unsigned char *map,uint32_t begin,uint32_t end,
                                      uint32_t skip_begin,uint32_t skip_end,uint32_t *occupied) {
    uint32_t width=view->block_bytes,coverage=(width-BITMAP_HEADER)*8u;
    uint32_t used=0;
    while(begin<end) {
        if(begin>=skip_begin && begin<skip_end) {
            begin=skip_end;
            continue;
        }
        uint32_t page=begin/coverage,first=page*coverage;
        if(read_sfs_source_bitmap(view,page,map).status!=DOLLY_BLOCK_OK)
            return SFS_RANGE_UNREADABLE;
        uint32_t limit=end-first<coverage?end-first:coverage;
        if(begin<skip_begin && skip_begin-first<limit)limit=skip_begin-first;
        for(uint32_t bit=begin-first;bit<limit;) {
            unsigned char byte=map[BITMAP_HEADER+bit/8u];
            if(!(bit%8u) && limit-bit>=8u && (byte==0 || byte==255u)) {
                if(!byte) {
                    if(!occupied)return SFS_RANGE_OCCUPIED;
                    used+=8u;
                }
                bit+=8u;
            } else {
                if(!(byte & (128u>>(bit%8u)))) {
                    if(!occupied)return SFS_RANGE_OCCUPIED;
                    ++used;
                }
                ++bit;
            }
        }
        begin=first+limit;
    }
    if(occupied)*occupied=used;
    return used?SFS_RANGE_OCCUPIED:SFS_RANGE_FREE;
}

/* Find a run of genuinely free source blocks before the new end root.
 * The run can span two bitmap pages. Keep memory use independent of volume size. */
static SfsRangeStatus find_sfs_bitmap_space(SfsView *view,unsigned char *map,uint32_t end) {
    uint32_t coverage=(view->block_bytes-BITMAP_HEADER)*8u,run=0;
    for(uint32_t page=0;page<pages_for(end,coverage);++page) {
        if(read_sfs_source_bitmap(view,page,map).status!=DOLLY_BLOCK_OK)return SFS_RANGE_UNREADABLE;
        uint32_t first=page*coverage,limit=end-first<coverage?end-first:coverage;
        for(uint32_t bit=page?0u:1u;bit<limit;) {
            unsigned char byte=map[BITMAP_HEADER+bit/8u];
            if(!(bit%8u) && limit-bit>=8u && (byte==0 || byte==255u)) {
                run=byte?run+8u:0u;
                bit+=8u;
            } else {
                run=(byte & (128u>>(bit%8u)))?run+1u:0u;
                ++bit;
            }
            if(run>=view->destination_pages) {
                view->destination_bitmap=first+bit-run;
                return SFS_RANGE_FREE;
            }
        }
    }
    return SFS_RANGE_OCCUPIED;
}

/* Object records end with the name, comment and word padding. */
static const unsigned char *sfs_next_object(const unsigned char *object,const unsigned char *end,uint32_t name) {
    if((size_t)(end-object)<name+2u)return NULL;
    const unsigned char *name_end=memchr(object+name,0,(size_t)(end-object)-name);
    if(!name_end || name_end==object+name)return NULL;
    const unsigned char *comment_end=memchr(name_end+1,0,(size_t)(end-name_end)-1u);
    if(!comment_end)return NULL;
    size_t length=(size_t)(comment_end-object)+1u;
    length=(length+1u)&~(size_t)1u;
    return length<=(size_t)(end-object)?object+length:NULL;
}

static int read_sfs_metadata(const SfsView *view,unsigned char *buffer,uint32_t type,uint32_t block) {
    uint32_t width=view->block_bytes;
    return block && block<view->source_length/width-1u &&
           dolly_block_read(view->source,view->source_offset+(uint64_t)block*width,buffer,width).status==DOLLY_BLOCK_OK &&
           sfs_header_variant(buffer,width,type,block,view->sfs2);
}

/* Confirm the file blocks are allocated and avoid the known metadata. */
static int sfs_extent_allocated(const SfsView *view,unsigned char *map,uint32_t first,
    uint32_t count,const uint32_t *metadata,size_t metadata_count) {
    const uint32_t coverage=(view->block_bytes-BITMAP_HEADER)*8u,end=first+count;
    if(first<view->source_bitmap+view->source_pages && end>view->source_bitmap)return 0;
    for(size_t i=0;i<metadata_count;++i)
        if(metadata[i]>=first && metadata[i]<end)return 0;
    while(first<end) {
        uint32_t page=first/coverage,base=page*coverage;
        if(read_sfs_source_bitmap(view,page,map).status!=DOLLY_BLOCK_OK)return 0;
        uint32_t stop=end-base<coverage?end-base:coverage;
        for(uint32_t bit=first-base;bit<stop;) {
            unsigned char byte=map[BITMAP_HEADER+bit/8u];
            if(!(bit%8u) && stop-bit>=8u && !byte)bit+=8u;
            else {
                if(byte&(128u>>(bit%8u)))return 0;
                ++bit;
            }
        }
        first=base+stop;
    }
    return 1;
}

enum { SFS_RECYCLE_FIXED_BLOCKS=4, SFS_RECYCLE_MAX_DIR_BLOCKS=64,
       SFS_EXTENT_MAX_NODES=64, SFS_EXTENT_MAX_LEVELS=6,
       SFS_EXTENT_MAX_RECORDS=256, SFS_EXTENT_HEADER=16, SFS0_EXTENT_BYTES=14, SFS2_EXTENT_BYTES=16,
       SFS_EXTENT_BRANCH_BYTES=8, SFS_OBJECT_MAX_NODES=64, SFS_OBJECT_MAX_LEVELS=6,
       SFS_OBJECT_HEADER=20, SFS_OBJECT_RECORD_BYTES=10, SFS_OBJECT_BRANCH_BYTES=4,
       SFS_OBJECT_MAX_SLOTS=(SFS_MAX_WRITABLE_BLOCK_BYTES-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES };

typedef struct SfsExtent {
    uint32_t first,next,previous,blocks;
    int recycled;
} SfsExtent;

typedef struct SfsObjectLeaf {
    uint32_t block,first;
    unsigned char seen[(SFS_OBJECT_MAX_SLOTS+7)/8];
} SfsObjectLeaf;

typedef struct SfsRecycleIndex {
    SfsExtent extents[SFS_EXTENT_MAX_RECORDS];
    SfsObjectLeaf object_leaves[SFS_OBJECT_MAX_NODES];
    uint32_t metadata[SFS_RECYCLE_FIXED_BLOCKS+SFS_RECYCLE_MAX_DIR_BLOCKS+
                      SFS_EXTENT_MAX_NODES+SFS_OBJECT_MAX_NODES];
    size_t used;
    unsigned nodes,entries,leaf_level,object_nodes,object_leaves_used;
    uint32_t cached_object_leaf;
    uint32_t bin_record,bin_offset;
    size_t bin_first;
    unsigned char pages[];
} SfsRecycleIndex;

static int read_sfs_directory(const SfsView *view,unsigned char *dir,unsigned char *map,
    uint32_t block,uint32_t parent,uint32_t previous,SfsRecycleIndex *index) {
    if(index->used==SFS_RECYCLE_FIXED_BLOCKS+index->nodes+index->object_nodes+SFS_RECYCLE_MAX_DIR_BLOCKS ||
       !read_sfs_metadata(view,dir,0x4f424a43u,block) ||
       word(dir+12)!=parent || word(dir+20)!=previous ||
       !sfs_extent_allocated(view,map,block,1u,index->metadata,index->used))return 0;
    index->metadata[index->used++]=block;
    return 1;
}

/* Return the number of blocks through the last allocated block on a page. */
static uint32_t sfs_used_prefix(const unsigned char *map,uint32_t limit) {
    while(limit) {
        uint32_t bit=limit-1u;
        unsigned char byte=map[BITMAP_HEADER+bit/8u];
        if(!(byte&(128u>>(bit%8u))))return limit;
        limit=byte==255u?bit&~7u:bit;
    }
    return 0;
}

/* Visit the complete tree in key order. Each level keeps its own scratch
 * page so the parent remains available while its children are read. */
static int read_sfs_extent_index(const SfsView *view,SfsRecycleIndex *index,unsigned char *map,
    uint32_t block,uint32_t lower,uint32_t upper,unsigned level) {
    if(level>=SFS_EXTENT_MAX_LEVELS || index->nodes>=SFS_EXTENT_MAX_NODES)return 0;
    uint32_t width=view->block_bytes;
    unsigned char *page=index->pages+(3u+level)*width;
    if(!read_sfs_metadata(view,page,0x424e4443u,block) || page[14]>1u ||
       !sfs_extent_allocated(view,map,block,1u,index->metadata,index->used))return 0;
    index->metadata[index->used++]=block;
    ++index->nodes;
    const int leaf=page[14]!=0;
    const uint32_t stride=leaf?(view->sfs2?SFS2_EXTENT_BYTES:SFS0_EXTENT_BYTES):SFS_EXTENT_BRANCH_BYTES;
    const uint32_t count=(uint32_t)page[12]*256u+page[13];
    if(page[15]!=stride || count>(width-SFS_EXTENT_HEADER)/stride || (!count && (!leaf || level)))return 0;
    if(leaf) {
        if(index->leaf_level && index->leaf_level!=level+1u)return 0;
        index->leaf_level=level+1u;
        if(count>SFS_EXTENT_MAX_RECORDS-index->entries)return 0;
        if(!lower)lower=1u;
    }
    const unsigned char *entry=page+SFS_EXTENT_HEADER;
    for(uint32_t i=0;i<count;++i,entry+=stride) {
        uint32_t key=word(entry);
        if(key<lower || key>=upper)return 0;
        if(leaf) {
            uint32_t blocks=view->sfs2?word(entry+12):(uint32_t)entry[12]*256u+entry[13];
            if(!blocks || blocks>upper-key)return 0;
            index->extents[index->entries++]=(SfsExtent){key,word(entry+4),word(entry+8),blocks,0};
            lower=key+blocks;
        } else {
            uint32_t next=i+1u<count?word(entry+stride):upper;
            if(next<=key || next>upper || !read_sfs_extent_index(view,index,map,word(entry+4),key,next,level+1u))
                return 0;
            lower=next;
        }
    }
    return 1;
}

/* Internal NDC entries store the child position in 32-byte units and
 * the full flag in bit zero. Each slot covers a fixed range of object IDs. */
static int read_sfs_object_index(const SfsView *view,SfsRecycleIndex *index,unsigned char *map,
    uint32_t block,uint32_t first,uint32_t expected_span,unsigned level) {
    if(level>=SFS_OBJECT_MAX_LEVELS || index->object_nodes>=SFS_OBJECT_MAX_NODES)return 0;
    const uint32_t width=view->block_bytes;
    unsigned char *page=index->pages+(3u+level)*width;
    if(!read_sfs_metadata(view,page,0x4e444320u,block) || word(page+12)!=first ||
       !sfs_extent_allocated(view,map,block,1u,index->metadata,index->used))return 0;
    uint32_t span=word(page+16);
    if(!span || (expected_span && span!=expected_span))return 0;
    index->metadata[index->used++]=block;
    ++index->object_nodes;
    const uint32_t slots=(width-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES;
    if(span==1u) {
        if((uint64_t)first+slots>UINT32_C(0x80000000))return 0;
        index->object_leaves[index->object_leaves_used++]=(SfsObjectLeaf){.block=block,.first=first};
        return 1;
    }
    const uint32_t branches=(width-SFS_OBJECT_HEADER)/SFS_OBJECT_BRANCH_BYTES;
    if(span!=slots && (span%branches || span/branches<slots))return 0;
    const uint32_t child_span=span==slots?1u:span/branches;
    const uint32_t units_per_block=width/32u;
    for(uint32_t i=0;i<branches;++i) {
        uint32_t raw=word(page+SFS_OBJECT_HEADER+i*SFS_OBJECT_BRANCH_BYTES);
        if(!raw)continue;
        uint64_t child_first=(uint64_t)first+(uint64_t)i*span;
        if(raw%units_per_block>1u || child_first>=UINT32_C(0x80000000) ||
           !read_sfs_object_index(view,index,map,raw/units_per_block,(uint32_t)child_first,
                                  child_span,level+1u))return 0;
    }
    return 1;
}

static int match_sfs_object(const SfsView *view,SfsRecycleIndex *index,unsigned char *page,
                            uint32_t id,uint32_t block) {
    const uint32_t slots=(view->block_bytes-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES;
    for(unsigned i=0;i<index->object_leaves_used;++i) {
        SfsObjectLeaf *leaf=&index->object_leaves[i];
        if(id<leaf->first)break;
        uint32_t slot=id-leaf->first;
        if(slot>=slots)continue;
        unsigned char mask=(unsigned char)(1u<<(slot%8u));
        if(leaf->seen[slot/8u]&mask)return 0;
        if(index->cached_object_leaf!=leaf->block) {
            if(!read_sfs_metadata(view,page,0x4e444320u,leaf->block) ||
               word(page+12)!=leaf->first || word(page+16)!=1u)return 0;
            index->cached_object_leaf=leaf->block;
        }
        if(word(page+SFS_OBJECT_HEADER+SFS_OBJECT_RECORD_BYTES*slot)!=block)return 0;
        leaf->seen[slot/8u]|=mask;
        return 1;
    }
    return 0;
}

/* Compute a placement floor, leaving other allocations fixed and treating
 * the bitmap and end root as relocatable. Modify only the scratch page. */
static void sfs_recycled_placement(const SfsView *view,unsigned char *map,
    const SfsRecycleIndex *index,uint32_t old_last,
    DollySfsResizeReport *report) {
    const uint32_t coverage=(view->block_bytes-BITMAP_HEADER)*8u;
    const uint32_t bitmap_end=view->source_bitmap+view->source_pages;
    uint32_t current=0,limit=old_last;
    while(limit) {
        uint32_t page=(limit-1u)/coverage,first=page*coverage;
        if(read_sfs_source_bitmap(view,page,map).status!=DOLLY_BLOCK_OK)return;
        if(bitmap_end>first)set_sfs_bits(map,first,coverage,view->source_bitmap,bitmap_end,1);
        if(!current) {
            uint32_t prefix=sfs_used_prefix(map,limit-first);
            if(prefix)current=first+prefix+1u;
        }
        for(unsigned i=0;i<index->entries;++i) {
            const SfsExtent *extent=&index->extents[i];
            if(!extent->recycled)continue;
            uint32_t begin=extent->first,end=begin+extent->blocks;
            if(begin<limit && end>first)set_sfs_bits(map,first,coverage,begin,end,1);
        }
        uint32_t prefix=sfs_used_prefix(map,limit-first);
        if(prefix) {
            uint32_t projected=first+prefix+1u;
            report->placement_minimum=current<8u?8u:current;
            report->placement_minimum_without_recycled=projected<8u?8u:projected;
            return;
        }
        limit=first;
    }
}

typedef struct SfsRecycleListing {
    DollySfsRecycleFile *files;
    uint32_t end_root;
} SfsRecycleListing;

static int sfs_purge_filename(DollySfsRecycleFile *file,const char *name) {
    size_t bytes=strlen(name);
    if(!bytes || bytes>=sizeof(file->name) || !strcmp(name,".") || !strcmp(name,".."))return 0;
    for(size_t i=0;i<bytes;++i) {
        unsigned char ch=(unsigned char)name[i];
        if(ch<32u || ch==127u || ch=='/' || ch==':')return 0;
    }
    memcpy(file->name,name,bytes+1u);
    return 1;
}

static SfsRecycleIndex *read_sfs_recycle_index(const SfsView *view,const unsigned char *root,
    const unsigned char *object,uint32_t old_last,uint32_t recycled_files,uint32_t recycled_blocks,
    SfsRecycleListing *listing) {
    const uint32_t width=view->block_bytes;
    const uint32_t directory=word(object+40),tree=word(root+108),nodes=word(root+112);
    const uint32_t root_object=word(root+104);
    const uint32_t name=view->sfs2?27u:25u;
    const unsigned levels=SFS_EXTENT_MAX_LEVELS>SFS_OBJECT_MAX_LEVELS?SFS_EXTENT_MAX_LEVELS:SFS_OBJECT_MAX_LEVELS;
    SfsRecycleIndex *extents=malloc(sizeof(*extents)+(3u+levels)*width);
    if(!extents)return NULL;
    const uint32_t metadata[]={
        root_object,root_object+2u,word(root+100),word(object+36)
    };
    extents->used=sizeof(metadata)/sizeof(*metadata);
    memcpy(extents->metadata,metadata,sizeof(metadata));
    extents->nodes=extents->entries=extents->leaf_level=0;
    extents->object_nodes=extents->object_leaves_used=extents->cached_object_leaf=0;
    unsigned char *dir=extents->pages,*index=dir+width,*map=index+width;
    if(!read_sfs_extent_index(view,extents,map,tree,0,old_last,0) ||
       !read_sfs_object_index(view,extents,map,nodes,1u,0,0))goto done;
    uint32_t bin=0,bin_record=0,previous=0;
    const unsigned char *end=dir+width;
    for(uint32_t block=directory;block;block=word(dir+16)) {
        if(!read_sfs_directory(view,dir,map,block,1u,previous,extents))goto done;
        for(const unsigned char *entry=dir+24;end-entry>=8 && word(entry+4);) {
            const unsigned char *next=sfs_next_object(entry,end,name);
            if(!next)goto done;
            if(word(entry+4)==2u) {
                if(bin_record || !(entry[name-1u]&128u) ||
                   strcmp((const char *)entry+name,".recycled"))goto done;
                bin=word(entry+16);
                bin_record=block;
                extents->bin_offset=(uint32_t)(entry-dir);
            }
            entry=next;
        }
        previous=block;
    }
    if(!bin_record || (recycled_files && !bin) || !match_sfs_object(view,extents,index,1u,root_object) ||
       !match_sfs_object(view,extents,index,2u,bin_record))goto done;
    extents->bin_record=bin_record;
    extents->bin_first=extents->used;
    uint32_t blocks=0,files=0;
    previous=0;
    for(uint32_t block=bin;block;block=word(dir+16)) {
        if(!read_sfs_directory(view,dir,map,block,2u,previous,extents))goto done;
        for(const unsigned char *entry=dir+24;end-entry>=8 && word(entry+4);) {
            const unsigned char *next=sfs_next_object(entry,end,name);
            uint32_t id=word(entry+4);
            if(!next || (entry[name-1u]&224u) || id<=2u || id>=UINT32_C(0x80000000) ||
               !match_sfs_object(view,extents,index,id,block) || ++files>recycled_files)goto done;
            uint32_t key=word(entry+12),previous_extent=id|UINT32_C(0x80000000);
            uint64_t bytes=word(entry+16);
            if(view->sfs2)bytes=bytes*65536u+(uint32_t)entry[20]*256u+entry[21];
            uint64_t required=(bytes+width-1u)/width;
            uint32_t first_blocks=blocks,tail_blocks=0;
            while(key) {
                unsigned i=0;
                while(i<extents->entries && extents->extents[i].first<key)++i;
                if(i==extents->entries)goto done;
                SfsExtent *extent=&extents->extents[i];
                if(extent->recycled || extent->first!=key || extent->previous!=previous_extent ||
                   extent->blocks>required || extent->blocks>recycled_blocks-blocks)goto done;
                extent->recycled=1;
                required-=extent->blocks;
                blocks+=extent->blocks;
                if(listing && key+extent->blocks>listing->end_root)
                    tail_blocks+=key+extent->blocks-(key>listing->end_root?key:listing->end_root);
                previous_extent=key;
                key=extent->next;
            }
            if(required)goto done;
            if(listing) {
                DollySfsRecycleFile *file=&listing->files[files-1u];
                if(!sfs_purge_filename(file,(const char *)entry+name))goto done;
                file->object_id=id;
                file->bytes=bytes;
                file->allocated_blocks=blocks-first_blocks;
                file->tail_blocks=tail_blocks;
            }
            entry=next;
        }
        previous=block;
    }
    if(files!=recycled_files || blocks!=recycled_blocks)goto done;
    for(unsigned i=0;i<extents->entries;++i) {
        const SfsExtent *extent=&extents->extents[i];
        if(extent->recycled && !sfs_extent_allocated(view,map,extent->first,extent->blocks,
                                                     extents->metadata,extents->used))goto done;
    }
    return extents;
done:
    free(extents);
    return NULL;
}

/* The estimate never authorizes a write or changes the shrink decision. */
static void audit_sfs_recycled_tail(const SfsView *view,const unsigned char *root,const unsigned char *object,
    uint32_t old_last,uint32_t new_last,DollySfsResizeReport *report,SfsRecycleListing *listing) {
    if(listing) {
        /* Each record needs its fixed fields, a nonempty name and two terminators. */
        uint32_t min_record=view->sfs2?30u:28u;
        uint32_t max_files=SFS_RECYCLE_MAX_DIR_BLOCKS*((view->block_bytes-24u)/min_record);
        if(report->recycled_files>max_files)return;
        listing->files=malloc(report->recycled_files*sizeof(*listing->files));
        if(!listing->files)return;
        listing->end_root=new_last;
    }
    SfsRecycleIndex *extents=read_sfs_recycle_index(view,root,object,old_last,
                                                  report->recycled_files,report->recycled_blocks,listing);
    if(!extents)return;
    uint32_t tail=0;
    for(unsigned i=0;i<extents->entries;++i) {
        const SfsExtent *extent=&extents->extents[i];
        if(!extent->recycled)continue;
        uint32_t key=extent->first,count=extent->blocks;
        if(key+count>new_last)tail+=key+count-(key>new_last?key:new_last);
    }
    if(tail<=report->shrink_tail_occupied) {
        report->recycled_tail_blocks=tail;
        report->recycled_tail_verified=1;
        sfs_recycled_placement(view,extents->pages+2u*view->block_bytes,extents,old_last,report);
    }
    free(extents);
}

static const char *stage_sfs_resize(SfsView *staged,uint32_t old_blocks,uint32_t new_blocks,
                                   uint64_t from,uint64_t to,uint64_t destination_bytes,uint32_t dos_type,
                                   uint32_t occupied,DollySfsResizeReport *report,SfsRecycleListing *listing) {
    uint32_t width=staged->block_bytes,coverage=(width-BITMAP_HEADER)*8u;
    uint32_t old_last=old_blocks-1u,new_last=new_blocks-1u;
    unsigned char *root=staged->blocks,*end=root+width,*map=end+width,*object=map+width;
    if(dolly_block_read(staged->source,staged->source_offset,root,width).status!=DOLLY_BLOCK_OK ||
       dolly_block_read(staged->source,staged->source_offset+staged->source_length-width,
                        end,width).status!=DOLLY_BLOCK_OK)
        return "Cannot reread both SFS roots.";
    const char *error=validate_sfs_roots(root,end,width,old_blocks,from,staged->source_length,dos_type);
    if(error)return error;
    uint32_t base=word(root+96),object_block=word(root+104);
    uint32_t old_pages=pages_for(old_blocks,coverage),new_pages=pages_for(new_blocks,coverage);
    if(!base || base>=old_last || old_pages>old_last-base ||
       !object_block || object_block>=old_last || (object_block>=base && object_block-base<old_pages))
        return "SFS bitmap or root object container moved during staging.";
    const int bitmap_fits=base<new_last && new_pages<=new_last-base;
    staged->source_bitmap=base;
    staged->destination_bitmap=base;
    staged->source_pages=old_pages;
    staged->destination_pages=new_pages;
    staged->object_offset=(uint64_t)object_block*width;
    if(dolly_block_read(staged->source,staged->source_offset+staged->object_offset,object,width).status!=DOLLY_BLOCK_OK ||
       !sfs_header_variant(object,width,0x4f424a43u,object_block,staged->sfs2) || word(object+width-28u)!=old_blocks-occupied)
        return "Cannot reread the SFS root object container.";

    if(new_last<old_last || staged->sfs2) {
        uint32_t recycled_blocks=word(object+width-36u),recycled_files=word(object+width-32u);
        if((recycled_blocks || recycled_files) &&
           (!(root[20]&end[20]&SFS_ROOT_RECYCLED) || !recycled_files ||
            recycled_blocks>occupied-old_pages-2u))
            return "SFS recycle bin counters disagree with the root or allocation bitmap.";
        report->recycled_files=recycled_files;
        report->recycled_blocks=recycled_blocks;
    }
    SfsRangeStatus range;
    if(new_last<old_last) {
        /* Recycled extents are allocated and protected by the same tail check. */
        uint32_t release_start=bitmap_fits?base+new_pages:base;
        range=check_sfs_free_range(staged,map,new_last,old_last,release_start,base+old_pages,
                                   &report->shrink_tail_occupied);
        report->shrink_tail_checked=range!=SFS_RANGE_UNREADABLE;
        if(range==SFS_RANGE_OCCUPIED) {
            if(report->recycled_files)
                audit_sfs_recycled_tail(staged,root,object,old_last,new_last,report,listing);
            return "SFS shrink would overwrite or cut off occupied blocks.";
        }
        if(range==SFS_RANGE_FREE && !bitmap_fits) {
            range=find_sfs_bitmap_space(staged,map,new_last);
            if(range==SFS_RANGE_OCCUPIED)
                return "SFS shrink has no run of free blocks for the relocated bitmap.";
        }
    } else {
        if(!bitmap_fits)return "The SFS bitmap does not fit at its current location.";
        uint32_t limit=base+new_pages<old_last?base+new_pages:old_last;
        range=check_sfs_free_range(staged,map,base+old_pages,limit,0,0,NULL);
        if(range==SFS_RANGE_OCCUPIED) {
            /* File data stays in place. Reserve the relocated bitmap entirely
             * in the added area, before the new end root. */
            if(new_pages>new_last-old_blocks)
                return "SFS bitmap relocation needs more space in the added area.";
            staged->destination_bitmap=old_blocks;
        }
        staged->clear_offset=(uint64_t)old_last*width;
    }
    if(range==SFS_RANGE_UNREADABLE)return "Cannot read the SFS bitmap during resize staging.";
    uint64_t new_occupied=(uint64_t)occupied-old_pages+new_pages;
    if(new_occupied>new_blocks)return "SFS has too little free space to resize.";
    report->source_bitmap_pages=old_pages;
    report->destination_bitmap_pages=new_pages;
    report->source_bitmap_block=base;
    report->destination_bitmap_block=staged->destination_bitmap;
    put_word(object+width-28u,new_blocks-(uint32_t)new_occupied);
    if(word(object+width-20u)>=new_last)put_word(object+width-20u,0);
    if(word(object+width-4u)>=new_last)put_word(object+width-4u,0);
    seal_sfs_block(object,width,staged->sfs2);
    put_word(root+96,staged->destination_bitmap);
    put_word(root+48,new_blocks);
    patch_sfs_root(root,width,to,to+destination_bytes,staged->sfs2);
    put_word(end+8,new_last);
    put_word(end+96,staged->destination_bitmap);
    put_word(end+48,new_blocks);
    patch_sfs_root(end,width,to,to+destination_bytes,staged->sfs2);
    return NULL;
}

/* Audit only the metadata used by the resize. File data is checked by
 * the transfer's optional per-batch verification. */
static const char *audit_sfs_resize(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t volume_start,uint32_t dos_type,uint32_t width,DollyAllocationReport *allocation,uint32_t *fingerprint,
    void (*progress)(unsigned)) {
    DollySfsVolume volume;
    return probe_allocation(source,offset,length,dos_type,width,0,length,volume_start,
                            allocation,progress,NULL,NULL,1,&volume,NULL,fingerprint);
}

static const char *open_sfs_resized_source(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t from,uint64_t to,uint64_t destination_bytes,uint32_t dos_type,uint32_t width,
    DollyBlockSource **view,
    DollySfsResizeReport *report,void (*progress)(unsigned),SfsRecycleListing *listing) {
    *view=NULL;
    *report=(DollySfsResizeReport){0};
    const int sfs2=dos_type==0x53465302u;
    if(!dolly_sfs_supported_block_size(dos_type,width) ||
       length%width || destination_bytes%width ||
       length/width<8u || length/width>UINT32_MAX ||
       destination_bytes/width<8u || destination_bytes/width>UINT32_MAX ||
       length==destination_bytes || to%512u || destination_bytes>UINT64_MAX-to)
        return "Unsupported SFS resize extent.";
    uint32_t old_blocks=(uint32_t)(length/width),new_blocks=(uint32_t)(destination_bytes/width);
    DollyAllocationReport original;
    uint32_t source_fingerprint,staged_fingerprint;
    const char *error=audit_sfs_resize(source,offset,length,from,dos_type,width,&original,&source_fingerprint,progress);
    if(error)return error;
    SfsView *staged=calloc(1,sizeof(*staged)+5u*width);
    if(!staged)return "Not enough memory to stage SFS metadata.";
    *staged=(SfsView){.source=source,.source_offset=offset,.source_length=length,
                    .end_root_offset=destination_bytes-width,.block_bytes=width,.sfs2=sfs2};
    error=stage_sfs_resize(staged,old_blocks,new_blocks,from,to,destination_bytes,dos_type,original.occupied,
                           report,listing);
    if(!error && dolly_block_open_backend(destination_bytes,read_sfs_view,close_sfs_view,staged,view)!=DOLLY_BLOCK_OK)
        error="Cannot open the staged SFS resize.";
    if(error) {
        close_sfs_view(staged);
        return error;
    }
    DollyAllocationReport checked;
    error=audit_sfs_resize(*view,0,destination_bytes,to,dos_type,width,&checked,&staged_fingerprint,NULL);
    if(!error && checked.occupied!=(uint64_t)original.occupied-report->source_bitmap_pages+report->destination_bitmap_pages)
        error="The staged SFS allocation differs from the plan.";
    if(error) {
        dolly_block_close(*view);
        *view=NULL;
    } else {
        report->allocation=checked;
        report->source_fingerprint=source_fingerprint;
        report->staged_fingerprint=staged_fingerprint;
    }
    return error;
}

const char *dolly_sfs_open_resized_source(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t from,uint64_t to,uint64_t destination_bytes,uint32_t dos_type,uint32_t width,
    DollyBlockSource **view,DollySfsResizeReport *report,void (*progress)(unsigned)) {
    return open_sfs_resized_source(source,offset,length,from,to,destination_bytes,dos_type,width,
                                   view,report,progress,NULL);
}

int dolly_sfs_resize_can_try_recycle(const DollySfsResizeReport *report,uint64_t target_bytes,
                                    uint32_t block_bytes) {
    return block_bytes && report->recycled_tail_verified && report->recycled_tail_blocks &&
           report->recycled_tail_blocks==report->shrink_tail_occupied &&
           report->placement_minimum_without_recycled &&
           target_bytes/block_bytes>=report->placement_minimum_without_recycled;
}

const char *dolly_sfs_plan_purge(DollyBlockSource *source,uint64_t start,uint64_t length,
    uint64_t target_bytes,uint32_t dos_type,uint32_t width,DollySfsResizeReport *report,
    void (*visit)(const DollySfsRecycleFile *,void *),void *context) {
    if(target_bytes>=length) {
        *report=(DollySfsResizeReport){0};
        return "The purge plan requires a smaller target.";
    }
    DollyBlockSource *view=NULL;
    SfsRecycleListing listing={0};
    const char *error=open_sfs_resized_source(source,start,length,start,start,target_bytes,dos_type,width,
                                              &view,report,NULL,&listing);
    dolly_block_close(view);
    if(!error) {
        error="The target already fits with the recycle bin intact.";
    } else if(report->recycled_tail_verified) {
        if(!dolly_sfs_resize_can_try_recycle(report,target_bytes,width)) {
            error="The selected size still has blockers after accounting for the recycled file data.";
        } else {
            error=NULL;
            if(visit)for(uint32_t i=0;i<report->recycled_files;++i)visit(&listing.files[i],context);
        }
    } else if(report->shrink_tail_occupied && report->recycled_files) {
        error="Cannot verify every recycle-bin file for this plan.";
    }
    free(listing.files);
    return error;
}

const char *dolly_sfs_verify_resize(DollyBlockSource *target,uint64_t start,uint64_t length,uint32_t dos_type,
    const DollySfsResizeReport *report) {
    DollyAllocationReport actual;
    uint32_t fingerprint;
    const char *error=audit_sfs_resize(target,start,length,start,dos_type,report->allocation.block_bytes,
                                      &actual,&fingerprint,NULL);
    if(error)return error;
    if(actual.blocks!=report->allocation.blocks || fingerprint!=report->staged_fingerprint)
        return "The SFS metadata differs from the staged resize.";
    return NULL;
}

static int sfs_known_metadata(const SfsRecycleIndex *index,uint32_t block) {
    for(size_t i=0;i<index->used;++i)
        if(index->metadata[i]==block)return 1;
    return 0;
}

static int sfs_purge_admin_unchanged(const unsigned char *before,const unsigned char *after,
    uint32_t width,const SfsRecycleIndex *original,const SfsRecycleIndex *purged) {
    /* The supported ADMC records have an address and a 32-block usage bitmap. */
    if(before[20]!=32u || memcmp(before+12,after+12,12u))return 0;
    for(uint32_t offset=24u;offset+8u<=width;offset+=8u) {
        uint32_t first=word(before+offset);
        uint32_t old_bits=word(before+offset+4u),new_bits=word(after+offset+4u);
        if(first!=word(after+offset) || (new_bits&~old_bits))return 0;
        if(old_bits==new_bits)continue;
        if(!first || first>UINT32_MAX-31u)return 0;
        for(uint32_t slot=0;slot<32u;++slot) {
            uint32_t mask=UINT32_C(0x80000000)>>slot;
            if(((old_bits^new_bits)&mask) &&
               (!sfs_known_metadata(original,first+slot) || sfs_known_metadata(purged,first+slot)))
                return 0;
        }
    }
    return 1;
}

static int sfs_purge_directory_unchanged(const unsigned char *before,const unsigned char *after,
                                         uint32_t width,int sfs2) {
    /* Root directory links and every entry other than .recycled stay valid. */
    if(memcmp(before+12,after+12,12u))return 0;
    const uint32_t name=sfs2?27u:25u;
    const unsigned char *a=before+24,*b=after+24;
    const unsigned char *a_end=before+width,*b_end=after+width;
    while(a_end-a>=8 && word(a+4)) {
        if(b_end-b<8 || word(a+4)!=word(b+4))return 0;
        const unsigned char *next_a=sfs_next_object(a,a_end,name);
        const unsigned char *next_b=sfs_next_object(b,b_end,name);
        if(!next_a || !next_b)return 0;
        if(next_a-a!=next_b-b)return 0;
        if(word(a+4)==2u) {
            /* Only the recycle directory's first block and modification time may change. */
            uint32_t date=name-5u;
            if(memcmp(a,b,16u) || memcmp(a+20u,b+20u,date-20u) ||
               memcmp(a+date+4u,b+date+4u,(size_t)(next_a-(a+date+4u))))return 0;
        } else if(memcmp(a,b,(size_t)(next_a-a)))return 0;
        a=next_a;
        b=next_b;
    }
    return b_end-b<8 || !word(b+4);
}

static int sfs_purge_object_index_unchanged(const SfsView *before,const SfsRecycleIndex *original,
    const SfsView *after,const SfsRecycleIndex *purged,unsigned char *old_node,unsigned char *new_node) {
    const uint32_t slots=(before->block_bytes-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES;
    if(original->object_leaves_used!=purged->object_leaves_used)return 0;
    for(unsigned i=0;i<original->object_leaves_used;++i) {
        const SfsObjectLeaf *leaf=&original->object_leaves[i],*copy=&purged->object_leaves[i];
        if(leaf->first!=copy->first ||
           !read_sfs_metadata(before,old_node,0x4e444320u,leaf->block) ||
           !read_sfs_metadata(after,new_node,0x4e444320u,copy->block))return 0;
        for(uint32_t j=0;j<slots;++j) {
            const size_t offset=SFS_OBJECT_HEADER+SFS_OBJECT_RECORD_BYTES*j;
            if(leaf->first+j>2u && (leaf->seen[j/8u]&(1u<<(j%8u)))) {
                if(word(new_node+offset))return 0;
            } else if(memcmp(old_node+offset,new_node+offset,SFS_OBJECT_RECORD_BYTES))return 0;
        }
    }
    return 1;
}

static const char *check_sfs_purge_blocks(const SfsView *before,const SfsRecycleIndex *original,
    const SfsView *after,const SfsRecycleIndex *purged,unsigned char *buffers,uint32_t blocks,
    uint64_t source_start,uint64_t working_start,const uint32_t *patched,size_t patch_count) {
    const uint32_t width=before->block_bytes,coverage=(width-BITMAP_HEADER)*8u;
    unsigned char *old_map=buffers,*new_map=old_map+width,*old_data=new_map+width,*new_data=old_data+width;
    unsigned extent=0;
    for(uint32_t page=0;page<before->source_pages;++page) {
        if(read_sfs_source_bitmap(before,page,old_map).status!=DOLLY_BLOCK_OK ||
           read_sfs_source_bitmap(after,page,new_map).status!=DOLLY_BLOCK_OK)
            return "Cannot compare the SFS allocation bitmaps.";
        uint32_t base=page*coverage,limit=blocks-base<coverage?blocks-base:coverage;
        for(uint32_t i=0;i<limit;++i) {
            uint32_t block=base+i;
            while(extent<original->entries &&
                  block>=original->extents[extent].first+original->extents[extent].blocks)++extent;
            const int recycled=extent<original->entries && original->extents[extent].recycled &&
                               block>=original->extents[extent].first;
            int was_free=sfs_marked_free(old_map,base,limit,block);
            int is_free=sfs_marked_free(new_map,base,limit,block);
            if(is_free!=(was_free || recycled))
                return "Working-copy allocation changes differ from the verified recycle-bin extents.";
            if(is_free || (block>=before->source_bitmap && block-before->source_bitmap<before->source_pages))
                continue;
            /* A generated overlay can change only its declared metadata blocks,
             * bitmap pages audited above, and the freed extents. External files
             * still require byte comparison of all retained allocations. */
            if(patched) {
                size_t i=0;
                while(i<patch_count && patched[i]!=block)++i;
                if(i==patch_count)continue;
            }
            uint64_t offset=(uint64_t)block*width;
            if(dolly_block_read(before->source,before->source_offset+offset,old_data,width).status!=DOLLY_BLOCK_OK ||
               dolly_block_read(after->source,after->source_offset+offset,new_data,width).status!=DOLLY_BLOCK_OK)
                return "Cannot compare retained SFS blocks.";
            const int root=!block || block==blocks-1u;
            if(root && working_start!=source_start)
                patch_sfs_root(old_data,width,working_start,working_start+before->source_length,before->sfs2);
            if(!memcmp(old_data,new_data,width))continue;
            if(root)return "The SFS working copy changed a volume root.";
            uint32_t type=word(old_data);
            /* The generated overlay audits the complete ADMC chain before
             * declaring its pages as patches. External images do not. */
            const int recycle_hash=patched && type==0x48544142u && word(old_data+12)==2u;
            if((!(patched && type==0x41444d43u) && !recycle_hash &&
                (!sfs_known_metadata(original,block) || !sfs_known_metadata(purged,block))) ||
               !sfs_header_variant(old_data,width,type,block,before->sfs2) ||
               !sfs_header_variant(new_data,width,type,block,after->sfs2))
                return "A retained block outside the audited SFS metadata changed.";
            if(type==0x4f424a43u && word(old_data+12)==1u &&
               !sfs_purge_directory_unchanged(old_data,new_data,width,before->sfs2))
                return "The working copy changed an unrelated root directory field.";
            if(type==0x48544142u) {
                if(!recycle_hash || word(new_data+12)!=2u)
                    return "The working copy changed the live root hash table.";
                for(uint32_t at=16;at<width;at+=4u)
                    if(word(new_data+at))return "The SFS recycle hash table is not empty.";
            }
            if(type==0x41444d43u && !sfs_purge_admin_unchanged(old_data,new_data,width,original,purged))
                return "The working copy changed unrelated SFS administrative allocations.";
        }
    }
    return NULL;
}

static const char *open_sfs_purged_source(DollyBlockSource *source,DollyBlockSource *working,
    uint64_t source_offset,uint64_t start,uint64_t length,uint64_t destination_start,uint64_t target_bytes,
    uint32_t dos_type,uint32_t width,DollySfsResizeReport *report,uint32_t *released_blocks,
    DollyBlockSource **view,const uint32_t *patched,size_t patch_count) {
    *report=(DollySfsResizeReport){0};
    *released_blocks=0;
    *view=NULL;
    const int sfs2=dos_type==0x53465302u;
    if(!dolly_sfs_supported_block_size(dos_type,width) ||
       !target_bytes || target_bytes>=length || target_bytes%width)
        return "Unsupported SFS working-copy shrink extent.";
    DollyAllocationReport allocation,working_allocation;
    uint32_t fingerprint;
    const uint64_t working_start=dolly_block_size(working)==length?0:start;
    const char *error=audit_sfs_resize(source,source_offset,length,start,dos_type,width,&allocation,&fingerprint,NULL);
    if(error)return error;
    error=audit_sfs_resize(working,working_start,length,working_start,dos_type,width,&working_allocation,&fingerprint,NULL);
    if(error)return error;
    unsigned char *buffers=malloc(4u*width);
    if(!buffers)return "Not enough memory to check the SFS working copy.";
    unsigned char *root=buffers,*working_root=root+width,*object=working_root+width,*working_object=object+width;
    SfsRecycleIndex *original=NULL,*purged=NULL;
    error="The source and working-copy SFS start roots differ or cannot be read.";
    if(dolly_block_read(source,source_offset,root,width).status!=DOLLY_BLOCK_OK ||
       dolly_block_read(working,working_start,working_root,width).status!=DOLLY_BLOCK_OK)goto done;
    if(working_start!=start)patch_sfs_root(root,width,working_start,working_start+length,sfs2);
    if(memcmp(root,working_root,width))goto done;
    SfsView before={.source=source,.source_offset=source_offset,.source_length=length,.block_bytes=width,.sfs2=sfs2,
        .source_bitmap=word(root+96),.source_pages=pages_for(allocation.blocks,(width-BITMAP_HEADER)*8u)};
    SfsView after=before;
    after.source=working;
    after.source_offset=working_start;
    const uint32_t object_block=word(root+104);
    error="The SFS working copy has an invalid root object or changed volume label.";
    char original_label[32],working_label[32];
    if(!read_sfs_metadata(&before,object,0x4f424a43u,object_block) ||
       !read_sfs_metadata(&after,working_object,0x4f424a43u,object_block) ||
       !sfs_volume_label(object,width,sfs2,original_label) ||
       !sfs_volume_label(working_object,width,sfs2,working_label) ||
       strcmp(original_label,working_label) ||
       memcmp(object+12,working_object+12,width-SFS_INFO_BYTES-12u))goto done;
    uint32_t freed=word(object+width-36u),files=word(object+width-32u);
    error="SFS working-copy recycle counters or allocation totals differ from the expected purge.";
    if(!files || !(root[20]&SFS_ROOT_RECYCLED) || freed>allocation.occupied ||
       word(working_object+width-36u) || word(working_object+width-32u) ||
       working_allocation.occupied!=allocation.occupied-freed)goto done;
    error="Cannot verify the source or working-copy SFS recycle and extent indexes.";
    original=read_sfs_recycle_index(&before,root,object,allocation.blocks-1u,files,freed,NULL);
    purged=read_sfs_recycle_index(&after,working_root,working_object,allocation.blocks-1u,0,0,NULL);
    if(!original || !purged)goto done;
    error="The SFS working copy changed or lost a live file extent.";
    unsigned live=0;
    for(unsigned i=0;i<original->entries;++i) {
        const SfsExtent *extent=&original->extents[i];
        if(extent->recycled)continue;
        if(live>=purged->entries)goto done;
        const SfsExtent *other=&purged->extents[live++];
        if(extent->first!=other->first || extent->next!=other->next ||
           extent->previous!=other->previous || extent->blocks!=other->blocks)goto done;
    }
    if(live!=purged->entries)goto done;
    error="The SFS working copy changed an unrelated object-index record.";
    if(!sfs_purge_object_index_unchanged(&before,original,&after,purged,buffers,buffers+width))goto done;
    error=check_sfs_purge_blocks(&before,original,&after,purged,buffers,allocation.blocks,
                                 start,working_start,patched,patch_count);
    if(error)goto done;
    error=dolly_sfs_open_resized_source(working,working_start,length,working_start,destination_start,target_bytes,
                                       dos_type,width,view,report,NULL);
    if(!error)*released_blocks=freed;
done:
    free(original);
    free(purged);
    free(buffers);
    return error;
}

const char *dolly_sfs_open_purged_source(DollyBlockSource *source,DollyBlockSource *working,
    uint64_t source_offset,uint64_t start,uint64_t length,uint64_t destination_start,uint64_t target_bytes,
    uint32_t dos_type,uint32_t width,DollySfsResizeReport *report,uint32_t *released_blocks,
    DollyBlockSource **view) {
    return open_sfs_purged_source(source,working,source_offset,start,length,destination_start,target_bytes,
                                 dos_type,width,report,released_blocks,view,NULL,0);
}

const char *dolly_sfs_check_purged_copy(DollyBlockSource *source,DollyBlockSource *working,
    uint64_t start,uint64_t length,uint64_t target_bytes,uint32_t dos_type,uint32_t width,
    DollySfsResizeReport *report,uint32_t *released_blocks) {
    DollyBlockSource *view=NULL;
    const char *error=dolly_sfs_open_purged_source(source,working,start,start,length,start,target_bytes,
                                                 dos_type,width,report,released_blocks,&view);
    dolly_block_close(view);
    return error;
}

enum { SFS_PURGE_FIXED_PATCHES=6, SFS_PURGE_FIRST_ADMIN=SFS_PURGE_FIXED_PATCHES-1,
       SFS_ADMIN_MAX_NODES=16, SFS_ADMIN_HEADER=24, SFS_ADMIN_RECORD=8, SFS_ADMIN_AREA=32,
       SFS_PURGE_MAX_PATCHES=SFS_PURGE_FIRST_ADMIN+SFS_ADMIN_MAX_NODES+
                            SFS_OBJECT_MAX_NODES+SFS_EXTENT_MAX_NODES };

typedef struct SfsPurgeView {
    SfsRecycleIndex *index;
    DollyBlockSource *source;
    uint64_t offset;
    uint32_t width,bitmap,pages;
    uint32_t blocks[SFS_PURGE_MAX_PATCHES];
    unsigned char *patches[SFS_PURGE_MAX_PATCHES];
    size_t patch_count,admin_count;
    int sfs2;
    unsigned char data[];
} SfsPurgeView;

static unsigned char *sfs_admin_word(const SfsPurgeView *patch,uint32_t block,uint32_t *mask) {
    *mask=0;
    unsigned char *found=NULL;
    for(size_t i=0;i<patch->admin_count;++i) {
        unsigned char *admin=patch->patches[SFS_PURGE_FIRST_ADMIN+i];
        for(uint32_t at=SFS_ADMIN_HEADER;at+SFS_ADMIN_RECORD<=patch->width;at+=SFS_ADMIN_RECORD) {
            uint32_t first=word(admin+at);
            if(!first || block<first || block-first>=SFS_ADMIN_AREA)continue;
            if(found)return NULL;
            found=admin+at+4u;
            *mask=UINT32_C(0x80000000)>>(block-first);
        }
    }
    return found;
}

static int sfs_release_admin_block(const SfsPurgeView *patch,uint32_t block) {
    uint32_t mask;
    unsigned char *usage=sfs_admin_word(patch,block,&mask);
    if(!usage || !(word(usage)&mask))return 0;
    put_word(usage,word(usage)&~mask);
    return 1;
}

static unsigned char *new_sfs_purge_patch(SfsPurgeView *patch,uint32_t block) {
    if(patch->patch_count>=SFS_PURGE_MAX_PATCHES)return NULL;
    unsigned char *page=malloc(patch->width);
    if(page) {
        size_t next=patch->patch_count++;
        patch->blocks[next]=block;
        patch->patches[next]=page;
    }
    return page;
}

static int compare_sfs_admin_areas(const void *a,const void *b) {
    uint32_t first=*(const uint32_t *)a,second=*(const uint32_t *)b;
    return first<second?-1:first>second;
}

static const char *check_sfs_admin_areas(const SfsPurgeView *patch,const SfsView *source) {
    const uint32_t width=patch->width,last=(uint32_t)(source->source_length/width)-1u;
    size_t capacity=patch->admin_count*((width-SFS_ADMIN_HEADER)/SFS_ADMIN_RECORD);
    uint32_t *areas=malloc(capacity*sizeof(*areas));
    if(!areas)return "Not enough memory to audit the SFS administrative areas.";
    size_t used=0;
    const char *error="Invalid or overlapping reserved areas in the SFS administrative map.";
    for(size_t i=0;i<patch->admin_count;++i) {
        size_t page=SFS_PURGE_FIRST_ADMIN+i;
        uint32_t mask;
        const unsigned char *usage=sfs_admin_word(patch,patch->blocks[page],&mask);
        if(!usage || !(word(usage)&mask))goto done;
        const unsigned char *admin=patch->patches[page];
        for(uint32_t at=SFS_ADMIN_HEADER;at+SFS_ADMIN_RECORD<=width;at+=SFS_ADMIN_RECORD) {
            uint32_t first=word(admin+at);
            if(!first) {
                if(word(admin+at+4u))goto done;
                continue;
            }
            if(first>=last || last-first<SFS_ADMIN_AREA)goto done;
            areas[used++]=first;
        }
    }
    qsort(areas,used,sizeof(*areas),compare_sfs_admin_areas);
    unsigned extent=0;
    for(size_t i=0;i<used;) {
        uint32_t first=areas[i++],end=first+SFS_ADMIN_AREA;
        while(i<used && areas[i]==end) {
            ++i;
            end+=SFS_ADMIN_AREA;
        }
        if((i<used && areas[i]<end) ||
           !sfs_extent_allocated(source,patch->index->pages,first,end-first,NULL,0))goto done;
        while(extent<patch->index->entries &&
              patch->index->extents[extent].first+patch->index->extents[extent].blocks<=first)
            ++extent;
        if(extent<patch->index->entries && patch->index->extents[extent].first<end) {
            error="An SFS file extent overlaps a reserved administrative area.";
            goto done;
        }
    }
    error=NULL;
done:
    free(areas);
    return error;
}

static const char *read_sfs_purge_admin(SfsPurgeView *patch,const SfsView *source,uint32_t first) {
    uint32_t previous=0;
    for(uint32_t block=first;block;) {
        if(patch->admin_count>=SFS_ADMIN_MAX_NODES)
            return "The SFS administrative map chain exceeds the audit limit.";
        if(previous && sfs_known_metadata(patch->index,block))
            return "An SFS administrative map link overlaps other metadata.";
        unsigned char *page=previous?new_sfs_purge_patch(patch,block):patch->patches[SFS_PURGE_FIRST_ADMIN];
        if(!page)return "Not enough memory to audit the SFS administrative map chain.";
        if(!read_sfs_metadata(source,page,0x41444d43u,block) || word(page+16)!=previous ||
           page[20]!=SFS_ADMIN_AREA ||
           !sfs_extent_allocated(source,patch->index->pages,block,1u,NULL,0))
            return "Invalid SFS administrative map block or chain link.";
        ++patch->admin_count;
        previous=block;
        block=word(page+12);
    }
    if(!patch->admin_count)return "Missing SFS administrative map.";
    return patch->admin_count>1u?check_sfs_admin_areas(patch,source):NULL;
}

static DollyBlockReadResult read_sfs_purge_view(void *context,uint64_t offset,void *out,size_t bytes) {
    SfsPurgeView *view=context;
    const uint32_t width=view->width,coverage=(width-BITMAP_HEADER)*8u;
    uint64_t cursor=offset,limit=offset+bytes;
    for(unsigned i=0;i<view->index->entries;++i) {
        const SfsExtent *entry=&view->index->extents[i];
        uint64_t first=(uint64_t)entry->first*width,last=first+(uint64_t)entry->blocks*width;
        if(first>=limit)break;
        if(!entry->recycled || last<=cursor)continue;
        if(cursor<first) {
            DollyBlockReadResult read=dolly_block_read(view->source,view->offset+cursor,
                (unsigned char *)out+(size_t)(cursor-offset),(size_t)(first-cursor));
            if(read.status!=DOLLY_BLOCK_OK)return read;
            cursor=first;
        }
        uint64_t end=last<limit?last:limit;
        memset((unsigned char *)out+(size_t)(cursor-offset),0,(size_t)(end-cursor));
        cursor=end;
    }
    if(cursor<limit) {
        DollyBlockReadResult read=dolly_block_read(view->source,view->offset+cursor,
            (unsigned char *)out+(size_t)(cursor-offset),(size_t)(limit-cursor));
        if(read.status!=DOLLY_BLOCK_OK)return read;
    }
    for(size_t i=0;i<view->patch_count;++i)
        overlay_bytes(out,offset,bytes,view->patches[i],(uint64_t)view->blocks[i]*width,width);
    unsigned char *map=view->data+SFS_PURGE_FIXED_PATCHES*width;
    uint32_t first_block=(uint32_t)(offset/width);
    uint32_t first_page=first_block>view->bitmap?first_block-view->bitmap:0;
    for(uint32_t page=first_page;page<view->pages;++page) {
        uint64_t at=(uint64_t)(view->bitmap+page)*width;
        if(at>=offset+bytes)break;
        if(at+width<=offset)continue;
        DollyBlockReadResult read=dolly_block_read(view->source,view->offset+at,map,width);
        if(read.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){read.status,0};
        if(!sfs_header_variant(map,width,0x42544d50u,view->bitmap+page,view->sfs2))
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        for(unsigned i=0;i<view->index->entries;++i) {
            const SfsExtent *entry=&view->index->extents[i];
            if(entry->recycled)
                set_sfs_bits(map,page*coverage,coverage,entry->first,(uint64_t)entry->first+entry->blocks,1);
        }
        seal_sfs_block(map,width,view->sfs2);
        overlay_bytes(out,offset,bytes,map,at,width);
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void close_sfs_purge_view(void *context) {
    SfsPurgeView *view=context;
    for(size_t i=SFS_PURGE_FIXED_PATCHES;i<view->patch_count;++i)free(view->patches[i]);
    free(view->index);
    free(view);
}

static int sfs_recycled_object(const SfsRecycleIndex *index,uint32_t id,uint32_t slots) {
    if(id<=2u)return 0;
    for(unsigned i=0;i<index->object_leaves_used;++i) {
        const SfsObjectLeaf *leaf=&index->object_leaves[i];
        if(id<leaf->first)break;
        uint32_t slot=id-leaf->first;
        if(slot<slots)return (leaf->seen[slot/8u]&(1u<<(slot%8u)))!=0;
    }
    return 0;
}

static const char *stage_sfs_recycle_hash(SfsPurgeView *patch,const SfsView *source,uint32_t block) {
    SfsRecycleIndex *index=patch->index;
    const uint32_t width=patch->width,slots=(width-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES;
    uint32_t mask;
    const unsigned char *usage=sfs_admin_word(patch,block,&mask);
    if(!usage)return "Cannot determine ownership of the SFS recycle hash table.";
    if(!(word(usage)&mask))return NULL;
    if(sfs_known_metadata(index,block) ||
       !sfs_extent_allocated(source,index->pages,block,1u,NULL,0))
        return "The SFS recycle hash table overlaps other metadata or is not allocated.";
    for(unsigned i=0;i<index->entries;++i) {
        const SfsExtent *extent=&index->extents[i];
        if(block>=extent->first && block-extent->first<extent->blocks)
            return "The SFS recycle hash table overlaps file data.";
    }
    unsigned char *table=new_sfs_purge_patch(patch,block);
    if(!table)return "Not enough memory to stage the SFS recycle hash table.";
    if(!read_sfs_metadata(source,table,0x48544142u,block) || word(table+12)!=2u)
        return "Invalid SFS recycle hash table or directory owner.";
    unsigned char visited[SFS_OBJECT_MAX_NODES][(SFS_OBJECT_MAX_SLOTS+7)/8]={{0}};
    unsigned char *node=index->pages+width;
    uint32_t cached=0;
    for(uint32_t at=16;at<width;at+=4u) {
        uint32_t id=word(table+at);
        while(id) {
            unsigned i=0;
            while(i<index->object_leaves_used && id>=index->object_leaves[i].first+slots)++i;
            if(id<=2u || i==index->object_leaves_used || id<index->object_leaves[i].first)
                return "The SFS recycle hash table references an unrelated object.";
            const SfsObjectLeaf *leaf=&index->object_leaves[i];
            uint32_t slot=id-leaf->first;
            unsigned char bit=(unsigned char)(1u<<(slot%8u));
            if(!(leaf->seen[slot/8u]&bit) || (visited[i][slot/8u]&bit))
                return "The SFS recycle hash chain references an unrelated or duplicate object.";
            visited[i][slot/8u]|=bit;
            if(cached!=leaf->block) {
                if(!read_sfs_metadata(source,node,0x4e444320u,leaf->block))
                    return "Cannot read an SFS recycle hash chain object.";
                cached=leaf->block;
            }
            id=word(node+SFS_OBJECT_HEADER+slot*SFS_OBJECT_RECORD_BYTES+4u);
        }
    }
    memset(table+16,0,width-16u);
    return NULL;
}

/* Preserve the audited tree topology. An empty leaf is still available to
 * the handler once its ancestors no longer advertise it as full. */
static const char *stage_sfs_purge_nodes(SfsPurgeView *patch,const SfsView *source,
    uint32_t block,unsigned level,unsigned *visited,unsigned *leaves,int *has_free_slot) {
    SfsRecycleIndex *index=patch->index;
    const uint32_t width=patch->width,slots=(width-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES;
    if(level>=SFS_OBJECT_MAX_LEVELS || (*visited)++>=index->object_nodes)
        return "The SFS object index changed during recycle-bin omission.";
    unsigned char *page=index->pages+(3u+level)*width;
    if(!read_sfs_metadata(source,page,0x4e444320u,block))
        return "Cannot read an SFS object-index block for recycle-bin omission.";
    int changed=0;
    *has_free_slot=0;
    if(word(page+16)==1u) {
        if(*leaves>=index->object_leaves_used || index->object_leaves[*leaves].block!=block ||
           index->object_leaves[*leaves].first!=word(page+12))
            return "The SFS object-index leaves changed during recycle-bin omission.";
        const SfsObjectLeaf *leaf=&index->object_leaves[(*leaves)++];
        for(uint32_t slot=0;slot<slots;++slot) {
            unsigned char *entry=page+SFS_OBJECT_HEADER+slot*SFS_OBJECT_RECORD_BYTES;
            if(leaf->first+slot>2u && (leaf->seen[slot/8u]&(1u<<(slot%8u)))) {
                memset(entry,0,SFS_OBJECT_RECORD_BYTES);
                changed=1;
            } else if(word(entry)) {
                for(size_t i=index->bin_first;i<index->used;++i)
                    if(word(entry)==index->metadata[i])
                        return "An SFS live object points to a recycle directory block.";
                if(sfs_recycled_object(index,word(entry+4),slots))
                    return "An SFS live object links to a recycled entry.";
            }
        }
        *has_free_slot=changed;
    } else {
        const uint32_t units=width/32u;
        for(uint32_t at=SFS_OBJECT_HEADER;at+SFS_OBJECT_BRANCH_BYTES<=width;at+=SFS_OBJECT_BRANCH_BYTES) {
            uint32_t child=word(page+at);
            if(!child)continue;
            int child_freed;
            const char *error=stage_sfs_purge_nodes(patch,source,child/units,level+1u,visited,leaves,&child_freed);
            if(error)return error;
            *has_free_slot|=child_freed;
            if(child_freed && (child&1u)) {
                put_word(page+at,child&~UINT32_C(1));
                changed=1;
            }
        }
    }
    if(changed) {
        unsigned char *copy=new_sfs_purge_patch(patch,block);
        if(!copy)return "Not enough memory to stage an SFS object-index block.";
        memcpy(copy,page,width);
    }
    return NULL;
}

static void sfs_extent_page_header(unsigned char *page,uint32_t width,uint32_t block,
    unsigned count,unsigned stride,int leaf) {
    memset(page,0,width);
    put_word(page,0x424e4443u);
    put_word(page+8,block);
    page[12]=(unsigned char)(count>>8);
    page[13]=(unsigned char)count;
    page[14]=(unsigned char)leaf;
    page[15]=(unsigned char)stride;
}

static void write_sfs_extent_leaf(unsigned char *page,uint32_t width,uint32_t block,
    const SfsRecycleIndex *index,unsigned *position,unsigned count,int sfs2) {
    const unsigned stride=sfs2?SFS2_EXTENT_BYTES:SFS0_EXTENT_BYTES;
    sfs_extent_page_header(page,width,block,count,stride,1);
    unsigned char *record=page+SFS_EXTENT_HEADER;
    for(unsigned i=0;i<count;++i,record+=stride) {
        while(index->extents[*position].recycled)++*position;
        const SfsExtent *extent=&index->extents[(*position)++];
        put_word(record,extent->first);
        put_word(record+4,extent->next);
        put_word(record+8,extent->previous);
        if(sfs2)put_word(record+12,extent->blocks);
        else {
            record[12]=(unsigned char)(extent->blocks>>8);
            record[13]=(unsigned char)extent->blocks;
        }
    }
}

static const char *stage_sfs_purge_extents(SfsPurgeView *patch,unsigned char *root,uint32_t root_block) {
    const SfsRecycleIndex *index=patch->index;
    const uint32_t width=patch->width,slots=(width-SFS_OBJECT_HEADER)/SFS_OBJECT_RECORD_BYTES;
    unsigned kept=0;
    for(unsigned i=0;i<index->entries;++i) {
        const SfsExtent *live=&index->extents[i];
        if(live->recycled)continue;
        if((live->previous&UINT32_C(0x80000000)) &&
           sfs_recycled_object(index,live->previous&UINT32_C(0x7fffffff),slots))
            return "An SFS live extent belongs to a recycled entry.";
        for(unsigned j=0;j<index->entries;++j) {
            const SfsExtent *removed=&index->extents[j];
            if(removed->recycled && (live->next==removed->first || live->previous==removed->first))
                return "An SFS live extent links to recycled data.";
        }
        for(size_t j=0;j<index->used;++j) {
            uint32_t block=index->metadata[j];
            if(block>=live->first && block-live->first<live->blocks)
                return "An SFS live extent overlaps audited metadata.";
        }
        ++kept;
    }

    /* The bounded audit admits fewer records than a root can address
     * through a single level of leaves, even with 512-byte SFS/2 blocks. */
    const unsigned stride=patch->sfs2?SFS2_EXTENT_BYTES:SFS0_EXTENT_BYTES;
    const unsigned capacity=(width-SFS_EXTENT_HEADER)/stride;
    const unsigned leaves=kept<=capacity?0u:(kept+capacity-1u)/capacity;
    if(leaves>=index->nodes || leaves>(width-SFS_EXTENT_HEADER)/SFS_EXTENT_BRANCH_BYTES)
        return "Cannot fit the rebuilt SFS extent index in the audited blocks.";
    unsigned position=0;
    if(!leaves)write_sfs_extent_leaf(root,width,root_block,index,&position,kept,patch->sfs2);
    else sfs_extent_page_header(root,width,root_block,leaves,SFS_EXTENT_BRANCH_BYTES,0);

    /* The audit records extent pages in preorder immediately after the fixed
     * metadata. Keep the root address and reuse the lowest child addresses. */
    uint32_t children[SFS_EXTENT_MAX_NODES-1];
    for(unsigned i=1;i<index->nodes;++i) {
        uint32_t block=index->metadata[SFS_RECYCLE_FIXED_BLOCKS+i],mask;
        unsigned char *usage=sfs_admin_word(patch,block,&mask);
        if(!usage || !(word(usage)&mask))
            return "The SFS administrative map does not account for an extent-index child.";
        unsigned at=i-1u;
        while(at && children[at-1u]>block) {
            children[at]=children[at-1u];
            --at;
        }
        children[at]=block;
    }
    for(unsigned i=0;i<leaves;++i) {
        unsigned char *page=new_sfs_purge_patch(patch,children[i]);
        if(!page)return "Not enough memory to stage an SFS extent-index block.";
        const unsigned count=kept/leaves+(i<kept%leaves);
        write_sfs_extent_leaf(page,width,children[i],index,&position,count,patch->sfs2);
        unsigned char *entry=root+SFS_EXTENT_HEADER+i*SFS_EXTENT_BRANCH_BYTES;
        put_word(entry,i?word(page+SFS_EXTENT_HEADER):0);
        put_word(entry+4,children[i]);
    }
    for(unsigned i=leaves;i+1u<index->nodes;++i)
        if(!sfs_release_admin_block(patch,children[i]))
            return "Cannot release a discarded SFS extent-index block.";
    return NULL;
}

static const char *prepare_sfs_purge_overlay(SfsPurgeView *patch,const SfsView *original,
                                             uint32_t blocks,uint32_t *released) {
    const uint32_t width=patch->width;
    unsigned char *root=patch->data,*end=root+width,*object=end+width,*dir=object+width;
    unsigned char *extents=dir+width;
    if(dolly_block_read(original->source,original->source_offset,root,width).status!=DOLLY_BLOCK_OK ||
       dolly_block_read(original->source,original->source_offset+(uint64_t)(blocks-1u)*width,end,width).status!=DOLLY_BLOCK_OK ||
       !read_sfs_metadata(original,object,0x4f424a43u,word(root+104)))
        return "Cannot read the SFS roots and root object for recycle-bin omission.";
    uint32_t files=word(object+width-32u),freed=word(object+width-36u);
    if(!files || !(root[20]&end[20]&SFS_ROOT_RECYCLED))
        return "No verified SFS recycle-bin files to omit.";
    SfsView layout=*original;
    layout.source_bitmap=word(root+96);
    layout.source_pages=pages_for(blocks,(width-BITMAP_HEADER)*8u);
    patch->bitmap=layout.source_bitmap;
    patch->pages=layout.source_pages;
    patch->index=read_sfs_recycle_index(&layout,root,object,blocks-1u,files,freed,NULL);
    if(!patch->index)return "Cannot verify SFS recycle-bin ownership.";
    const SfsRecycleIndex *index=patch->index;
    uint32_t addresses[]={0,blocks-1u,word(root+104),index->bin_record,word(root+108),word(root+100)};
    memcpy(patch->blocks,addresses,sizeof(addresses));
    patch->patch_count=SFS_PURGE_FIXED_PATCHES;
    for(size_t i=0;i<patch->patch_count;++i)patch->patches[i]=patch->data+i*width;
    if(!read_sfs_metadata(original,dir,0x4f424a43u,addresses[3]))
        return "Cannot read the SFS recycle directory entry.";
    const char *error=read_sfs_purge_admin(patch,&layout,addresses[5]);
    if(error)return error;
    unsigned char *bin=dir+index->bin_offset;
    uint32_t hash=word(bin+12);
    if(hash) {
        error=stage_sfs_recycle_hash(patch,&layout,hash);
        if(error)return error;
    }
    for(size_t i=index->bin_first;i<index->used;++i)
        if(!sfs_release_admin_block(patch,index->metadata[i]))
            return "The SFS administrative map does not account for a recycle directory block.";
    put_word(bin+16,0);
    unsigned visited=0,leaves=0;
    int freed_slots;
    error=stage_sfs_purge_nodes(patch,original,word(root+112),0,&visited,&leaves,&freed_slots);
    if(error)return error;
    if(visited!=index->object_nodes || leaves!=index->object_leaves_used || !freed_slots)
        return "The SFS object index no longer accounts for the recycled entries.";
    error=stage_sfs_purge_extents(patch,extents,addresses[4]);
    if(error)return error;
    uint32_t free_blocks=word(object+width-28u);
    if(free_blocks>blocks || freed>blocks-free_blocks)return "Invalid SFS free-block count.";
    put_word(object+width-36u,0);
    put_word(object+width-32u,0);
    put_word(object+width-28u,free_blocks+freed);
    patch_sfs_root(root,width,0,(uint64_t)blocks*width,patch->sfs2);
    patch_sfs_root(end,width,0,(uint64_t)blocks*width,patch->sfs2);
    for(size_t i=2;i<patch->patch_count;++i)seal_sfs_block(patch->patches[i],width,patch->sfs2);
    *released=freed;
    return NULL;
}

typedef struct SfsPurgeResize {
    DollyBlockSource *overlay,*resized;
} SfsPurgeResize;

static DollyBlockReadResult read_sfs_purge_resize(void *context,uint64_t offset,void *out,size_t bytes) {
    SfsPurgeResize *view=context;
    return dolly_block_read(view->resized,offset,out,bytes);
}

static void close_sfs_purge_resize(void *context) {
    SfsPurgeResize *view=context;
    dolly_block_close(view->resized);
    dolly_block_close(view->overlay);
    free(view);
}

const char *dolly_sfs_open_without_recycled(DollyBlockSource *source,uint64_t offset,uint64_t length,
    uint64_t start,uint64_t destination_start,uint64_t target_bytes,uint32_t dos_type,uint32_t width,
    DollySfsResizeReport *report,uint32_t *released_blocks,DollyBlockSource **out) {
    *out=NULL;
    *released_blocks=0;
    *report=(DollySfsResizeReport){0};
    const int sfs2=dos_type==0x53465302u;
    if(!dolly_sfs_supported_block_size(dos_type,width) ||
       !target_bytes || target_bytes>=length || length%width || target_bytes%width)
        return "Unsupported SFS extent for direct recycle-bin omission.";
    DollyAllocationReport allocation;
    uint32_t fingerprint;
    const char *error=audit_sfs_resize(source,offset,length,start,dos_type,width,&allocation,&fingerprint,NULL);
    if(error)return error;
    SfsPurgeResize *result=calloc(1,sizeof(*result));
    SfsPurgeView *patch=calloc(1,sizeof(*patch)+(SFS_PURGE_FIXED_PATCHES+1u)*width);
    error="Not enough memory to prepare SFS recycle-bin omission.";
    if(!patch || !result)goto fail;
    patch->source=source;
    patch->offset=offset;
    patch->width=width;
    patch->sfs2=sfs2;
    const SfsView original={.source=source,.source_offset=offset,.source_length=length,.block_bytes=width,.sfs2=sfs2};
    uint32_t planned;
    error=prepare_sfs_purge_overlay(patch,&original,allocation.blocks,&planned);
    if(error)goto fail;
    error="Cannot open the SFS metadata overlay.";
    if(dolly_block_open_backend(length,read_sfs_purge_view,close_sfs_purge_view,patch,&result->overlay)!=DOLLY_BLOCK_OK)
        goto fail;
    const uint32_t *patched_blocks=patch->blocks;
    size_t patch_count=patch->patch_count;
    patch=NULL;
    uint32_t released;
    error=open_sfs_purged_source(source,result->overlay,offset,start,length,destination_start,
        target_bytes,dos_type,width,report,&released,&result->resized,patched_blocks,patch_count);
    if(error)goto fail;
    error="Cannot verify or open the resized SFS view.";
    if(released!=planned ||
       dolly_block_open_backend(target_bytes,read_sfs_purge_resize,close_sfs_purge_resize,result,out)!=DOLLY_BLOCK_OK)
        goto fail;
    *released_blocks=released;
    return NULL;
fail:
    if(patch)close_sfs_purge_view(patch);
    if(result)close_sfs_purge_resize(result);
    return error;
}

#if defined(DOLLY_PFS_RELOCATION_HOST_PROOF) || defined(DOLLY_QA_PFS_RELOCATION_PREVIEW) || defined(DOLLY_PFS_RELOCATION_WRITER)
#include "dolly_relocation_view.h"

/* Private opt-in preview. The input must remain isolated and open. */
enum { PFS_PROOF_EXTENTS=256, PFS_PROOF_PATCHES=128 };
typedef struct PfsRelocationProjection {
    DollyBlockSource *input,*slice,*payload,*overlay,*shrunk;
    uint64_t start;
    PfsResizeView metadata;
    DollyRelocationMove *moves;
    size_t moved;
} PfsRelocationProjection;

static DollyBlockReadResult pfs_relocation_slice(void *ctx,uint64_t off,void *out,size_t bytes) {
    PfsRelocationProjection *p=ctx;
    unsigned char *dst=out,sector[512];
    DollyBlockReadResult total={DOLLY_BLOCK_OK,0};
    /* Core metadata probes can request only four bytes. Device readers
     * need sector-aligned reads entirely within the selected partition. */
    while(total.bytes_read<bytes) {
        const size_t remain=bytes-total.bytes_read;
        const size_t within=(size_t)(off&511u);
        if(!within && remain>=512u) {
            const size_t n=remain&~(size_t)511u;
            DollyBlockReadResult r=dolly_block_read(p->input,p->start+off,dst+total.bytes_read,n);
            total.bytes_read+=r.bytes_read;
            if(r.status!=DOLLY_BLOCK_OK){total.status=r.status;return total;}
            off+=n;
        } else {
            DollyBlockReadResult r=dolly_block_read(p->input,p->start+off-within,sector,sizeof(sector));
            if(r.status!=DOLLY_BLOCK_OK){total.status=r.status;return total;}
            size_t n=512u-within;
            if(n>remain)n=remain;
            memcpy(dst+total.bytes_read,sector+within,n);
            total.bytes_read+=n;
            off+=n;
        }
    }
    return total;
}
static void pfs_relocation_borrow(void *ctx) {(void)ctx;}
#ifdef DOLLY_PFS_RELOCATION_WRITER
int dolly_pfs_relocation_audit_target(DollyBlockSource *target,uint64_t start,uint64_t length,
                                     DollyPfsAuditNotify notify,void *context) {
    DollyBlockSource *slice=NULL;
    PfsRelocationProjection p={.input=target,.start=start};
    if(start%512u || length%512u || start>dolly_block_size(target) ||
       length>dolly_block_size(target)-start ||
       dolly_block_open_backend(length,pfs_relocation_slice,pfs_relocation_borrow,&p,&slice)!=DOLLY_BLOCK_OK)
        return 0;
    int passed=dolly_pfs3_audit(slice,0,length,notify,context);
    dolly_block_close(slice);
    return passed;
}
#endif
static DollyBlockReadResult pfs_relocation_overlay(void *ctx,uint64_t off,void *out,size_t bytes) {
    PfsRelocationProjection *p=ctx;
    DollyBlockReadResult status=dolly_block_read(p->payload,off,out,bytes);
    if(status.status!=DOLLY_BLOCK_OK)return status;
    const uint64_t end=off+bytes;
    for(size_t i=0;i<p->moved;++i) {
        const uint64_t at=p->moves[i].source*512u;
        if(at>=end)break;
        const uint64_t stop=at+p->moves[i].count*512u;
        const uint64_t lo=at>off?at:off,hi=stop<end?stop:end;
        if(lo<hi)memset((unsigned char *)out+(size_t)(lo-off),0,(size_t)(hi-lo));
    }
    for(uint32_t i=0;i<p->metadata.patch_count;++i) {
        const PfsResizePatch *q=&p->metadata.patches[i];
        if(q->offset>=end)break;
        overlay_bytes(out,off,bytes,q->data,q->offset,q->bytes);
    }
    return status;
}
static DollyBlockReadResult pfs_relocation_preview(void *ctx,uint64_t off,void *out,size_t bytes) {
    PfsRelocationProjection *p=ctx;
    return dolly_block_read(p->shrunk,off,out,bytes);
}
static void pfs_relocation_close(void *ctx) {
    PfsRelocationProjection *p=ctx;
    dolly_block_close(p->shrunk);
    dolly_block_close(p->overlay);
    dolly_block_close(p->payload);
    dolly_block_close(p->slice);
    for(uint32_t i=0;i<p->metadata.patch_count;++i)free(p->metadata.patches[i].data);
    free(p->metadata.patches);
    free(p->moves);
    free(p);
}
static unsigned char *pfs_relocation_patch(PfsRelocationProjection *p,uint32_t sector,uint32_t width) {
    for(uint32_t i=0;i<p->metadata.patch_count;++i)
        if(p->metadata.patches[i].offset==(uint64_t)sector*512u)
            return p->metadata.patches[i].bytes==width?p->metadata.patches[i].data:NULL;
    if(p->metadata.patch_count==PFS_PROOF_PATCHES)return NULL;
    unsigned char *patch=pfs_patch(&p->metadata,sector,width);
    return patch && dolly_block_read(p->slice,(uint64_t)sector*512u,patch,width).status==DOLLY_BLOCK_OK?patch:NULL;
}
static int pfs_relocation_order(const void *p,const void *q) {
    const PfsRelocationExtent *a=p,*b=q;
    return a->first<b->first?-1:a->first!=b->first;
}
typedef struct PfsRelocationBitmapCursor { uint32_t page; unsigned char *bytes; } PfsRelocationBitmapCursor;

static unsigned char *pfs_relocation_bit(PfsRelocationProjection *p,const unsigned char *root,
                                         uint32_t start,uint32_t width,uint32_t block,unsigned *mask,
                                         PfsRelocationBitmapCursor *cursor) {
    const uint32_t coverage=(width-BITMAP_HEADER)*8u,per=coverage/32u;
    const uint32_t page=(block-start)/coverage,bit=(block-start)%coverage;
    if(!cursor->bytes || cursor->page!=page) {
        const uint32_t index=word(root+PFS_BITMAP_INDEX_OFFSET+4u*(page/per));
        unsigned char ptr[4];
        if(!index || dolly_block_read(p->slice,(uint64_t)index*512u+BITMAP_HEADER+4u*(page%per),
                                     ptr,sizeof(ptr)).status!=DOLLY_BLOCK_OK)return NULL;
        const uint32_t bmap=word(ptr);
        cursor->bytes=bmap?pfs_relocation_patch(p,bmap,width):NULL;
        cursor->page=page;
    }
    *mask=128u>>(bit%8u);
    return cursor->bytes?cursor->bytes+BITMAP_HEADER+bit/8u:NULL;
}

/* Compact and super-index PFS/1; no deleted history or stored geometry.
 * Both layouts share the rooted MI -> BM lookup; the live ownership walk
 * independently resolves the super-index anode provenance. */
int dolly_pfs_relocation_open_preview(DollyBlockSource *input,uint64_t start,uint32_t blocks,
                                         uint32_t target,DollyBlockSource **result,
                                         uint32_t *extents_moved,uint32_t *blocks_moved) {
    DollyRelocationRange *holes=NULL;
    DollyRelocationRun *runs=NULL;
    PfsRelocationExtent *extents=NULL;
    unsigned char root[512];
    const uint64_t size=(uint64_t)blocks*512u;
    size_t needed=0;
    int passed=0;
    uint32_t moved_blocks=0;
    if(!result || !input || blocks>DOLLY_PFS_RELOCATION_MAX_BLOCKS || !target || target>=blocks || start%512u ||
       start>dolly_block_size(input) || size>dolly_block_size(input)-start)return 0;
    PfsRelocationProjection *p=calloc(1,sizeof(*p));
    if(!p)return 0;
    p->input=input;p->start=start;
    extents=calloc(PFS_PROOF_EXTENTS,sizeof(*extents));
    if(!extents ||
       dolly_block_open_backend(size,pfs_relocation_slice,pfs_relocation_borrow,p,&p->slice)!=DOLLY_BLOCK_OK ||
       dolly_block_read(p->slice,1024u,root,sizeof(root)).status!=DOLLY_BLOCK_OK)goto done;
    PfsRelocationCensus census={extents,0,PFS_PROOF_EXTENTS};
    PfsUnformatWitness witness={.census=&census};
    PfsUnformatNotify guard={0};
    if(!pfs_audit_run(p->slice,0,size,pfs_unformat_notice,&guard,
                      NULL,NULL,NULL,0,&witness) || guard.findings ||
       !witness.end || witness.end>=target ||
       (witness.options&(PFS_DELDIR|PFS_EXTENDED_DELDIR|PFS_STORED_GEOMETRY)))goto done;
    qsort(extents,census.count,sizeof(*extents),pfs_relocation_order);
    runs=calloc(census.count+1u,sizeof(*runs));
    holes=calloc(census.count+1u,sizeof(*holes));
    p->moves=calloc(census.count+1u,sizeof(*p->moves));
    if(!runs || !holes || !p->moves)goto done;
    runs[0]=(DollyRelocationRun){{0,witness.end},DOLLY_RELOCATION_FIXED,0,0};
    uint32_t pos=witness.end;
    size_t h=0;
    for(size_t i=0;i<census.count;++i) {
        const PfsRelocationExtent *e=&extents[i];
        if(pos<=target && pos<e->first) {
            uint32_t end=e->first<target?e->first:target;
            if(end>pos)holes[h++]=(DollyRelocationRange){pos,end-pos};
        }
        pos=e->first+e->count;
        runs[i+1u]=(DollyRelocationRun){{e->first,e->count},DOLLY_RELOCATION_EVACUATE,0,i};
    }
    if(pos<target)holes[h++]=(DollyRelocationRange){pos,target-pos};
    /* Complete audit proves that the complement of live extents in the
     * data area is free, but independently check all chosen bitmap bits. */
    if(dolly_relocation_plan(blocks,target,runs,census.count+1u,holes,h,p->moves,
                             census.count+1u,&needed)!=DOLLY_RELOCATION_OK)goto done;
    PfsRelocationBitmapCursor source_map={0},destination_map={0};
    for(size_t i=0;i<needed;++i) {
        const DollyRelocationMove *m=&p->moves[i];
        const PfsRelocationExtent *e=&extents[m->owner];
        if(e->first!=m->source || e->count!=m->count)goto done;
        moved_blocks+=e->count; /* Disjoint source runs within the bounded source. */
        unsigned char *anode=pfs_relocation_patch(p,e->sector,witness.width);
        if(!anode || word(anode+e->offset)!=m->source)goto done;
        pfs_put_word(anode+e->offset,(uint32_t)m->destination);
        /* Process an entire bitmap byte at a time; last-page padding is not touched. */
        for(uint32_t j=0;j<e->count;) {
            unsigned sm,dm;
            unsigned char *src=pfs_relocation_bit(p,root,witness.end,witness.width,e->first+j,&sm,&source_map);
            unsigned char *dst=pfs_relocation_bit(p,root,witness.end,witness.width,(uint32_t)m->destination+j,&dm,&destination_map);
            if(!src || !dst)goto done;
            do {
                if((*src&sm) || !(*dst&dm))goto done;
                *src|=(unsigned char)sm;
                *dst&=(unsigned char)~dm;
                sm>>=1;dm>>=1;++j;
            } while(j<e->count && sm && dm);
        }
    }
    p->moved=needed;
    if(p->metadata.patch_count>1u)
        qsort(p->metadata.patches,p->metadata.patch_count,sizeof(*p->metadata.patches),pfs_patch_order);
    guard=(PfsUnformatNotify){0};
    DollyPfs3ResizeReport report={0};
    if(dolly_relocation_view_open(p->slice,512u,blocks,p->moves,needed,&p->payload)!=DOLLY_BLOCK_OK ||
       dolly_block_open_backend(size,pfs_relocation_overlay,pfs_relocation_borrow,p,&p->overlay)!=DOLLY_BLOCK_OK ||
       !dolly_pfs3_audit(p->overlay,0,size,pfs_unformat_notice,&guard) || guard.findings ||
       dolly_pfs3_open_resized_source(p->overlay,0,size,(uint64_t)target*512u,
                                     &report,&p->shrunk,NULL))goto done;
    guard=(PfsUnformatNotify){0};
    if(!dolly_pfs3_audit(p->shrunk,0,(uint64_t)target*512u,pfs_unformat_notice,&guard) || guard.findings ||
       dolly_block_open_backend((uint64_t)target*512u,pfs_relocation_preview,pfs_relocation_close,p,result)
           !=DOLLY_BLOCK_OK)goto done;
    if(extents_moved)*extents_moved=(uint32_t)needed;
    if(blocks_moved)*blocks_moved=moved_blocks;
    passed=1;
done:
    if(!passed)pfs_relocation_close(p);
    free(holes);free(runs);free(extents);
    return passed;
}

#ifdef DOLLY_PFS_RELOCATION_HOST_PROOF
int dolly_pfs_relocation_open_host_preview(DollyBlockSource *input,uint64_t start,uint32_t blocks,
                                         uint32_t target,DollyBlockSource **result) {
    return dolly_pfs_relocation_open_preview(input,start,blocks,target,result,NULL,NULL);
}
#endif
#endif
