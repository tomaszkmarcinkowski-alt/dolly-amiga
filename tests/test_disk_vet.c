#include "dolly_disk_vet.h"
#include "dolly_rdb.h"
#include "dolly_sha256.h"
#include "../src/dolly_sfs_live_census.h"
#include "../src/dolly_sfs_relocation_preview.h"
#include "dolly_allocation_probe.h"
#include "dolly_undelete_engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BS=512, NB=128, ROOT=64, MAP=65, DIR=66, FILEHDR=67, PAYLOAD=68, ROOTCACHE=69, DIRCACHE=70, TAILCACHE=71, START=16, SECOND=NB+START, BOTH=SECOND+NB };
#define DOS0 UINT32_C(0x444f5300)
static unsigned char data[(BOTH+NB)*BS], original[sizeof(data)];
enum { MAX_CANCEL_POLLS=128 };
typedef struct PollSnapshot {
    DollyVetStage stage;
    uint64_t bytes;
    unsigned reads,lines,issues,limits,picks;
} PollSnapshot;

typedef struct Fixture {
    size_t bytes;
    unsigned reads,lines,issues,limits;
    uint32_t bad_block, last_issue;
    uint64_t cancel_after;
    PollSnapshot *trace;
    unsigned poll_count, stop_at_poll;
    unsigned forbid_start,forbid_end,picks,choice_count,first_choice_number;
    int selection, stop_in_cache, read_cache, history, stop_in_history;
    unsigned history_polls,sfs_survey_polls,sfs_candidates,
        sfs_stray_root,sfs_bad_candidate,sfs_unreadable,sfs_read_count,sfs_capped,
        sfs_linked,sfs_link_block,sfs_wide_links,sfs_data_ok,sfs_data_conflict,sfs_detached_journal;
    unsigned sfs_live_summary,sfs_live_missing,sfs_live_unknown,sfs_live_unknown_block,stop_in_sfs_live;
    unsigned sfs_preview_withheld,sfs_simulation_ok,sfs_simulation_failed;
    int sfs_simulation_changed,sfs_simulation_stop;
    char sfs_bitmap_preview[116],sfs_free_preview[116];
    unsigned sfs_adm_ok,sfs_adm_stale,sfs_adm_unknown,sfs_adm_conflict,sfs_adm_stale_block;
    char sfs_adm_problem[120];
    unsigned sfs_subdirs,sfs_subfiles;
    unsigned sfs_historical_free,sfs_historical_reused,sfs_historical_same,sfs_historical_unknown,
        sfs_historical_reserved,sfs_historical_invalid;
    unsigned sfs_chain_complete,sfs_chain_partial,sfs_chain_rejected,sfs_chain_map_mixed,sfs_chain_map_free;
    unsigned sfs_anchored,sfs_owner_different,sfs_owner_same;
    unsigned sfs_overlap_rows,sfs_overlap_first,sfs_overlap_second,sfs_overlap_joined;
    unsigned sfs_full_path,sfs_conflict_path,sfs_historical_name,sfs_long_head,sfs_long_tail,
        sfs_path_unknown,sfs_detached_path,sfs_generic_conflict;
    char sfs_data_problem[120];
    char sfs_link_problem[120];
    unsigned selected_start, selected_end, selected_reads, forbidden_reads;
    DollyBlockStatus bad_status;
    unsigned partial_bytes;
    char last_limit[128];
    char pfs_reserved[116],pfs_data[116],pfs_coverage[116],pfs_detail[116];
    int pfs_super,pfs_scope,pfs_pending,pfs_tree,pfs_free,pfs_overlap,pfs_shared;
    int pfs_history_mixed,pfs_history_all_free,pfs_history_alias,pfs_history_invalid,pfs_history_summary;
    unsigned pfs_history_rows;
    int pfs_hard_ok,pfs_hard_bad,pfs_hard_unchecked;
    char pfs_reserved_owners[116],pfs_reserved_range[116];
    int pfs_reserved_partial;
    char pfs_data_owners[116],pfs_data_partial[116],pfs_data_first[116],pfs_data_last[116];
    unsigned pfs_data_ranges,pfs_data_capped,stop_in_pfs_data;
    char pfs_counter_preview[116];
    unsigned pfs_preview_withheld,pfs_root_reads,changing_pfs_root;
    unsigned mi_corroborated,mi_historical,mi_allocated,mi_corroborated_block,mi_generation_unverified;
    int mi_no_unique,mi_no_repair,mi_uncorroborated,mi_read_failed,stop_missing_mi_survey;
    unsigned change_pfs_index_on_read,changed_pfs_index_offset,pfs_index_reads;
    unsigned sfs_endpoint_reads,change_sfs_endpoint_on_read;
    unsigned validates_bitmap,validate_unknown_owner,validate_free_claim,validate_walk,
        validate_conflict,validate_bad_checksum;
} Fixture;

static DollyBlockReadResult get(void *p,uint64_t off,void *dst,size_t bytes) {
    Fixture *f=p;
    assert(off<=f->bytes && bytes<=f->bytes-off);
    ++f->reads;
    /* In fenced tests, permit only the three known RDB metadata sectors
     * and the exact selected partition, including the end of each read. */
    if(f->selected_end && off+bytes>3u*BS) {
        if(off<(uint64_t)f->selected_start*BS || off+bytes>(uint64_t)f->selected_end*BS) {
            ++f->forbidden_reads;
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        }
        ++f->selected_reads;
    }
    if(off==ROOTCACHE*BS)f->read_cache=1;
    if(f->forbid_end)assert(off+bytes<=(uint64_t)f->forbid_start*BS ||
                            off>=(uint64_t)f->forbid_end*BS);
    if(f->bad_block!=UINT32_MAX && off/BS<=f->bad_block &&
       bytes && (off+bytes-1u)/BS>=f->bad_block) {
        assert(f->partial_bytes<=bytes);
        if(f->partial_bytes)memcpy(dst,data+(size_t)off,f->partial_bytes);
        return (DollyBlockReadResult){f->bad_status?f->bad_status:DOLLY_BLOCK_EIO,f->partial_bytes};
    }
    assert(off<=sizeof(data) && bytes<=sizeof(data)-off);
    memcpy(dst,data+(size_t)off,bytes);
    if(f->sfs_simulation_changed && f->sfs_free_preview[0] && off==(SECOND+34u)*BS && bytes==BS)
        ((unsigned char *)dst)[12]^=1u;
    if(f->change_sfs_endpoint_on_read && off==(BOTH-1u)*BS && bytes==BS &&
       ++f->sfs_endpoint_reads==f->change_sfs_endpoint_on_read)
        ((unsigned char *)dst)[4]^=1u;
    if(f->change_pfs_index_on_read && off==f->changed_pfs_index_offset && bytes>=BS &&
       ++f->pfs_index_reads==f->change_pfs_index_on_read)
        ((unsigned char *)dst)[11]^=1u;
    if(f->changing_pfs_root && off==(START+2u)*BS && bytes==BS &&
       ++f->pfs_root_reads==2u)
        ((unsigned char *)dst)[71]^=1u;
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void close_noop(void *p) {(void)p;}
static void line(void *p,DollyVetLevel severity,uint32_t block,const char *s) {
    Fixture *f=p;
    if(!strncmp(s,"PFS MI",6u) || strstr(s,"PFS allocated MI signature:") ||
       strstr(s,"PFS free-slot MI signature:"))assert(strlen(s)<=55u);
    if(strstr(s,"PFS allocated MI signature:"))++f->mi_allocated;
    if(strstr(s,"PFS free-slot MI signature:"))++f->mi_historical;
    if(strstr(s,"sole candidate fits surviving metadata")) {++f->mi_corroborated;f->mi_corroborated_block=block;}
    if(!strcmp(s,"PFS MI: active generation unverified."))++f->mi_generation_unverified;
    if(strstr(s,"no unique candidate"))f->mi_no_unique=1;
    if(strstr(s,"no repair offered"))f->mi_no_repair=1;
    if(strstr(s,"allocated candidate not corroborated"))f->mi_uncorroborated=1;
    if(strstr(s,"reserved slot unreadable"))f->mi_read_failed=1;
    assert(s && *s);
    ++f->lines;
    if(strstr(s,"Bitmap comparison:"))++f->validates_bitmap;
    if(strstr(s,"Allocated block has no confirmed owner"))++f->validate_unknown_owner;
    if(strstr(s,"Referenced block is marked free"))++f->validate_free_claim;
    if(strstr(s,"Reachable directory and file references checked"))++f->validate_walk;
    if(strstr(s,"conflicting ownership"))++f->validate_conflict;
    if(strstr(s,"Invalid allocation bitmap checksum"))++f->validate_bad_checksum;
    if(strstr(s,"candidate; ownership unknown")) {
        ++f->sfs_candidates;
        if(block==1u)++f->sfs_stray_root;
        if(block==22u || block==23u || block==24u)++f->sfs_bad_candidate;
    }
    if(strstr(s,"Unreadable blocks skipped: 1."))++f->sfs_unreadable;
    if(strstr(s,"SFS survey: 128 of 128 blocks read."))++f->sfs_read_count;
    if(strstr(s,"OBJC candidates: 13 (first 8 listed)."))++f->sfs_capped;
    if(strstr(s,"SFS coherent top-level candidate: 2 entries; freshness unknown.")) {
        ++f->sfs_linked;
        f->sfs_link_block=block;
    }
    if(strstr(s,"SFS link check: 2 directory blocks, 3 index blocks."))++f->sfs_wide_links;
    if(strstr(s,"SFS ADMC: linked metadata slots are marked in use"))++f->sfs_adm_ok;
    if(strstr(s,"Unlinked OBJC in a free ADMC slot")){++f->sfs_adm_stale;f->sfs_adm_stale_block=block;}
    if(strstr(s,"Unlinked OBJC in an occupied ADMC slot"))++f->sfs_adm_unknown;
    if(strstr(s,"SFS ADMC conflict:"))++f->sfs_adm_conflict;
    if(strstr(s,"SFS ADMC not corroborated:"))
        snprintf(f->sfs_adm_problem,sizeof(f->sfs_adm_problem),"%s",s);
    if(strstr(s,"SFS data ranges: 2 top-level files checked; no conflicts found."))++f->sfs_data_ok;
    if(strstr(s,"SFS journal: 2 detached TRST candidates in free blocks; not replayed."))
        ++f->sfs_detached_journal;
    if(strstr(s,"SFS subtree check: 3 reachable subdirectories, 3 entries below the top level."))++f->sfs_subdirs;
    if(strstr(s,"SFS data ranges: 2 files checked across reachable directories; no conflicts found."))++f->sfs_subfiles;
    if(!strcmp(s,"SFS [Linked] /Two/Child/Leaf.bin"))++f->sfs_full_path;
    if(!strcmp(s,"SFS [Conflict] /Two/Child/Leaf.bin"))++f->sfs_conflict_path;
    if(!strcmp(s,"SFS [Historical] One")) {assert(block==10u);++f->sfs_historical_name;}
    if(!strcmp(s,"SFS [Historical chain] complete: runs=2, blocks=2/2; contents unknown."))
        ++f->sfs_chain_complete;
    if(!strcmp(s,"SFS [Historical chain] partial (missing link): runs=1, blocks=1/2; contents unknown."))
        ++f->sfs_chain_partial;
    if(strstr(s,"SFS [Historical chain] Rejected:"))++f->sfs_chain_rejected;
    if(strstr(s,"SFS: surviving root, directory, extent tree and allocation agree."))++f->sfs_anchored;
    if(strstr(s,"SFS ownership: files "))++f->sfs_live_summary;
    if(strstr(s,"SFS bitmap preview (no writes):"))
        snprintf(f->sfs_bitmap_preview,sizeof(f->sfs_bitmap_preview),"%s",s);
    if(strstr(s,"SFS bitmap preview withheld:"))++f->sfs_preview_withheld;
    if(strstr(s,"SFS bitmap simulation: re-audit passed in memory"))++f->sfs_simulation_ok;
    if(strstr(s,"SFS bitmap simulation: re-audit not clean"))++f->sfs_simulation_failed;
    if(strstr(s,"SFS free blocks: bitmap "))
        snprintf(f->sfs_free_preview,sizeof(f->sfs_free_preview),"%s",s);
    if(strstr(s,"SFS ownership: live block marked free"))++f->sfs_live_missing;
    if(strstr(s,"SFS ownership: allocated block without")) {
        ++f->sfs_live_unknown;f->sfs_live_unknown_block=block;
    }
    if(strstr(s,"SFS [Overlap] "))++f->sfs_overlap_rows;
    if(!strcmp(s,"SFS [Overlap] 60-60: /One"))++f->sfs_overlap_first;
    if(!strcmp(s,"SFS [Overlap] 62-62: /One"))++f->sfs_overlap_second;
    if(strstr(s,"SFS [Overlap] 60-62"))++f->sfs_overlap_joined;
    if(strstr(s,"SFS [Historical owners] different ID=1, same ID=0, unresolved=0."))
        ++f->sfs_owner_different;
    if(strstr(s,"SFS [Historical owners] different ID=0, same ID=1, unresolved=0."))
        ++f->sfs_owner_same;
    if(strstr(s,"SFS [Historical allocation] free=1, allocated=1, unknown=0; owners unverified."))
        ++f->sfs_chain_map_mixed;
    if(strstr(s,"SFS [Historical allocation] free=1, allocated=0, unknown=0; owners unverified."))
        ++f->sfs_chain_map_free;
    if(strstr(s,"SFS [Historical data] Start ") && strstr(s,"bitmap says free; old contents unknown."))
        ++f->sfs_historical_free;
    if(strstr(s,"SFS [Historical data] Start ") && strstr(s,"claimed by linked file ID "))
        ++f->sfs_historical_reused;
    if(strstr(s,"SFS [Historical data] Start ") && strstr(s,"same object ID; continuity not proven."))
        ++f->sfs_historical_same;
    if(strstr(s,"SFS [Historical data] Start ") && strstr(s,"bitmap says allocated; owner not corroborated."))
        ++f->sfs_historical_unknown;
    if(strstr(s,"SFS [Historical data] Start ") && strstr(s,"reserved for metadata."))
        ++f->sfs_historical_reserved;
    if(strstr(s,"SFS [Historical data] Start ") && strstr(s,"outside the usable data range."))
        ++f->sfs_historical_invalid;
    if(strstr(s,"SFS [Linked] /Two/Child/xxxxxxxx")) {
        assert(strlen(s)<96u);
        ++f->sfs_long_head;
    }
    if(!strncmp(s,"SFS [More] ",11u)) {
        assert(strlen(s)<96u);
        ++f->sfs_long_tail;
    }
    if(strstr(s,"object 5; full path unavailable"))++f->sfs_path_unknown;
    if(strstr(s,"SFS [Linked] /One/"))++f->sfs_detached_path;
    if(strstr(s,"SFS [Conflict] Allocation:"))++f->sfs_generic_conflict;
    if(strstr(s,"SFS extent conflict:"))++f->sfs_data_conflict;
    if(strstr(s,"SFS data ranges not corroborated:"))
        snprintf(f->sfs_data_problem,sizeof(f->sfs_data_problem),"%s",s);
    if(strstr(s,"SFS links not corroborated:"))
        snprintf(f->sfs_link_problem,sizeof(f->sfs_link_problem),"%s",s);
    if(strstr(s,"PFS reserved free:"))snprintf(f->pfs_reserved,sizeof(f->pfs_reserved),"%s",s);
    if(strstr(s,"PFS data free:"))snprintf(f->pfs_data,sizeof(f->pfs_data),"%s",s);
    if(strstr(s,"PFS data bitmap coverage:"))snprintf(f->pfs_coverage,sizeof(f->pfs_coverage),"%s",s);
    if(strstr(s,"PFS data bitmap index ") || strstr(s,"PFS data bitmap page "))
        snprintf(f->pfs_detail,sizeof(f->pfs_detail),"%s",s);
    if(strstr(s,"PFS/1 root: super index."))f->pfs_super=1;
    if(strstr(s,"PFS/3: allocation, reachable owners"))f->pfs_scope=1;
    if(strstr(s,"PFS deleted #"))++f->pfs_history_rows;
    if(strstr(s,"PFS deleted #0 \"Mix\": live=1, map free=1, owner unknown=1"))f->pfs_history_mixed=1;
    if(strstr(s,"PFS deleted #3 \"Free\": live=0, map free=2, owner unknown=0"))f->pfs_history_all_free=1;
    if(strstr(s,"PFS deleted #1 \"Alias\": anode in current tree; old layout unverified"))f->pfs_history_alias=1;
    if(strstr(s,"PFS deleted #2 \"Broken\": invalid chain; old layout unverified"))f->pfs_history_invalid=1;
    if(strstr(s,"PFS deleted entries: 2 checked, 1 with live overlap, 3 unverified"))f->pfs_history_summary=1;
    if(strstr(s,"PFS live tree: 2 directories, 3 regular files checked."))f->pfs_tree=1;
    if(strstr(s,"PFS live file claims a block marked free"))f->pfs_free=1;
    if(strstr(s,"PFS live file data overlaps"))f->pfs_overlap=1;
    if(strstr(s,"PFS live anode is shared or forms a loop"))f->pfs_shared=1;
    if(strstr(s,"PFS postponed operation ID 1; not replayed."))f->pfs_pending=1;
    if(strstr(s,"PFS hard links verified: 2 file, 1 directory"))f->pfs_hard_ok=1;
    if(strstr(s,"PFS hard link or backlink does not match"))f->pfs_hard_bad=1;
    if(strstr(s,"PFS hard links not corroborated"))f->pfs_hard_unchecked=1;
    if(strstr(s,"PFS reserved ownership:") && strstr(s,"confirmed owner"))
        snprintf(f->pfs_reserved_owners,sizeof(f->pfs_reserved_owners),"%s",s);
    if(strstr(s,"PFS reserved ownership unknown, occupied sectors"))
        snprintf(f->pfs_reserved_range,sizeof(f->pfs_reserved_range),"%s",s);
    if(strstr(s,"PFS reserved ownership coverage is partial"))f->pfs_reserved_partial=1;
    if(strstr(s,"PFS data ownership:") && strstr(s,"confirmed owner"))
        snprintf(f->pfs_data_owners,sizeof(f->pfs_data_owners),"%s",s);
    if(strstr(s,"PFS data ownership coverage is partial"))
        snprintf(f->pfs_data_partial,sizeof(f->pfs_data_partial),"%s",s);
    if(strstr(s,"PFS data ownership unknown, allocated sectors")) {
        if(!f->pfs_data_ranges++)snprintf(f->pfs_data_first,sizeof(f->pfs_data_first),"%s",s);
        snprintf(f->pfs_data_last,sizeof(f->pfs_data_last),"%s",s);
    }
    if(strstr(s,"PFS data ownership: only the first eight"))f->pfs_data_capped=1;
    if(strstr(s,"PFS data free counter preview:"))
        snprintf(f->pfs_counter_preview,sizeof(f->pfs_counter_preview),"%s",s);
    if(strstr(s,"PFS free-block counter preview withheld:"))f->pfs_preview_withheld=1;
    if(severity==DOLLY_VET_ISSUE){++f->issues;f->last_issue=block;}
    if(severity==DOLLY_VET_LIMIT) {
        ++f->limits;
        snprintf(f->last_limit,sizeof(f->last_limit),"%s",s);
    }
}
static int poll(void *p,DollyVetStage stage,uint64_t bytes) {
    Fixture *f=p;
    if(stage==DOLLY_VET_SFS_SURVEY)++f->sfs_survey_polls;
    else assert(stage<=(f->history?DOLLY_VET_HISTORY:DOLLY_VET_ENTRIES));
    if(f->stop_in_sfs_live && stage==DOLLY_VET_ENTRIES)return 0;
    if(f->sfs_simulation_stop && f->sfs_free_preview[0])return 0;
    if(f->stop_missing_mi_survey && f->mi_allocated)return 0;
    if(f->stop_in_pfs_data && f->pfs_tree && !--f->stop_in_pfs_data)return 0;
    if(stage==DOLLY_VET_HISTORY) {
        ++f->history_polls;
        if(f->stop_in_history)return 0;
    }
    if(f->trace) {
        assert(f->poll_count<MAX_CANCEL_POLLS);
        f->trace[f->poll_count++]=(PollSnapshot){stage,bytes,f->reads,f->lines,
                                              f->issues,f->limits,f->picks};
        if(f->poll_count==f->stop_at_poll)return 0;
    }
    return !(f->stop_in_cache && f->read_cache) && (!f->cancel_after || bytes<f->cancel_after);
}
static unsigned char *block(unsigned b){return data+b*BS;}
static unsigned char *fs(unsigned offset,unsigned b){return block(offset+b);}
static void put(unsigned char *p,unsigned w,uint32_t v) {
    p+=4u*w;p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static uint32_t word(const unsigned char *p,unsigned w) {
    p+=4u*w;return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static void sum(unsigned char *p,unsigned loc,unsigned n) {
    uint32_t v=0;
    put(p,loc,0);
    for(unsigned i=0;i<n;++i)v+=word(p,i);
    put(p,loc,0u-v);
}
static void fixture(unsigned off,uint32_t type) {
    memset(data,0,sizeof(data));
    put(fs(off,0),0,type);
    put(fs(off,0),2,ROOT);
    unsigned char *r=fs(off,ROOT);
    put(r,0,2);put(r,3,72);put(r,6,DIR);put(r,78,UINT32_MAX);put(r,79,MAP);
    put(r,127,1);sum(r,5,128);
    unsigned char *map=fs(off,MAP);
    for(unsigned i=1;i<=4;++i)put(map,i,UINT32_MAX);
    for(unsigned i=ROOT;i<=PAYLOAD;++i) {
        const unsigned bit=i-2u, w=1u+bit/32u;
        put(map,w,word(map,w)&~(UINT32_C(1)<<(bit%32u)));
    }
    sum(map,0,128);
    unsigned char *d=fs(off,DIR);
    put(d,0,2);put(d,1,DIR);put(d,6,FILEHDR);put(d,125,ROOT);put(d,127,2);sum(d,5,128);
    unsigned char *f=fs(off,FILEHDR);
    put(f,0,2);put(f,1,FILEHDR);put(f,2,1);put(f,4,PAYLOAD);put(f,77,PAYLOAD);
    put(f,81,1);put(f,125,DIR);put(f,127,UINT32_MAX-2u);sum(f,5,128);
}
static void used(unsigned b,int state) {
    unsigned char *map=block(MAP);
    const unsigned bit=b-2u, w=1u+bit/32u;
    const uint32_t mask=UINT32_C(1)<<(bit%32u);
    put(map,w,state?word(map,w)&~mask:word(map,w)|mask);
    sum(map,0,128);
}
static void cache_header(unsigned b,unsigned dir,unsigned n,unsigned next) {
    unsigned char *c=block(b);
    put(c,0,33);put(c,1,b);put(c,2,dir);put(c,3,n);put(c,4,next);
    used(b,1);
}
static void record(unsigned char *p,unsigned entry,unsigned type,unsigned size,const char *name) {
    const size_t n=strlen(name);
    put(p,0,entry);put(p,1,size);
    p[22]=(unsigned char)type;p[23]=(unsigned char)n;
    memcpy(p+24,name,n);p[24+n]=0;
}
static void fixture_cache(uint32_t type) {
    fixture(0,type);
    put(block(ROOT),126,ROOTCACHE);sum(block(ROOT),5,128);
    memcpy(block(DIR)+432,"\003dir",4);
    put(block(DIR),126,DIRCACHE);sum(block(DIR),5,128);
    memcpy(block(FILEHDR)+432,"\004file",5);sum(block(FILEHDR),5,128);
    cache_header(ROOTCACHE,ROOT,1,TAILCACHE);
    record(block(ROOTCACHE)+24,DIR,2,0,"dir");
    sum(block(ROOTCACHE),5,128);
    cache_header(TAILCACHE,ROOT,0,0);
    sum(block(TAILCACHE),5,128);
    cache_header(DIRCACHE,DIR,1,0);
    record(block(DIRCACHE)+24,FILEHDR,253,1,"file");
    sum(block(DIRCACHE),5,128);
}
static void rdb(unsigned next) {
    unsigned char *h=block(0),*p=block(1);
    memcpy(h,"RDSK",4);put(h,1,64);put(h,4,512);put(h,7,1);
    put(h,16,9);put(h,17,16);put(h,18,1);sum(h,2,64);
    memcpy(p,"PART",4);put(p,1,64);put(p,4,next);
    p[36]=3;memcpy(p+37,"DH0",3);
    put(p,32,16);put(p,33,128);put(p,35,1);put(p,36,1);put(p,37,16);
    put(p,38,2);put(p,41,1);put(p,42,8);put(p,48,DOS0+1u);sum(p,2,64);
}
static void two_part_rdb(uint32_t type) {
    rdb(2);
    put(block(1),48,type);sum(block(1),2,64);
    memcpy(block(2),block(1),BS);
    memcpy(block(2)+37,"DH1",3);
    put(block(2),4,UINT32_MAX);
    put(block(2),41,SECOND/16u);
    put(block(2),42,BOTH/16u-1u);
    sum(block(2),2,64);
    put(block(0),16,BOTH/16u);sum(block(0),2,64);
}
static void two_parts(void) {
    fixture(START,DOS0+1u);
    memcpy(block(SECOND),block(START),NB*BS);
    block(SECOND+ROOT)[17]^=1; /* The other filesystem has a bad root checksum. */
    two_part_rdb(DOS0+1u);
}
static int choose(void *ctx,const DollyVetPartition *choices,unsigned count) {
    Fixture *f=ctx;
    ++f->picks;
    f->choice_count=count;
    f->first_choice_number=choices[0].number;
    assert(choices[0].layout.length==NB*BS);
    assert(strcmp(choices[0].name,choices[0].number==1?"DH0":"DH1")==0);
    if(count==2)assert(strcmp(choices[1].name,"DH1")==0 && choices[1].number==2);
    return f->selection;
}
static DollyVetReport run_with(Fixture *f,DollyVetPick pick) {
    DollyBlockSource *s=NULL;
    const DollyVetHooks h={f,poll,line};
    memcpy(original,data,sizeof(data));
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&s)==DOLLY_BLOCK_OK);
    DollyVetReport r=pick?dolly_vet_image_pick(s,&h,pick,f):dolly_vet_image(s,&h);
    dolly_block_close(s);
    assert(memcmp(data,original,sizeof(data))==0);
    assert(r.issues==f->issues);
    return r;
}
static DollyVetReport run(Fixture *f){return run_with(f,NULL);}
/* A native reader exposes absolute offsets but must never read before
 * the selected extent, including when SFS validates root geometry. */
static DollyVetReport run_device_volume(Fixture *f,const DollyVetLayout *layout,
                                        uint32_t preallocated) {
    DollyBlockSource *s=NULL;
    const DollyVetHooks h={f,poll,line};
    memcpy(original,data,sizeof(data));
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&s)==DOLLY_BLOCK_OK);
    DollyVetReport r=dolly_vet_device_volume(s,layout,preallocated,&h);
    dolly_block_close(s);
    assert(!memcmp(data,original,sizeof(data)) && !f->forbidden_reads);
    return r;
}
static Fixture init(unsigned blocks) {
    Fixture f={0};f.bytes=blocks*BS;f.bad_block=UINT32_MAX;return f;
}
static void sfs_seal(unsigned char *p,uint32_t kind,unsigned self,uint32_t type) {
    put(p,0,kind);put(p,2,self);sum(p,1,128);
    put(p,1,word(p,1)-(type==0x53465302u?2u:1u));
}

static int plan_sfs(Fixture *f,uint32_t type,DollyVetRootChecksumPlan *plan) {
    DollyBlockSource *source=NULL;
    const DollyVetLayout layout={SECOND*BS,NB*BS,512u,2u,type};
    const DollyVetHooks hooks={f,poll,line};
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const int ok=dolly_vet_plan_sfs_root_copy(source,&layout,&hooks,plan);
    assert(memcmp(original,data,sizeof(data))==0);
    dolly_block_close(source);
    return ok;
}

static void sfs_test_alloc(unsigned char *map,unsigned block,int allocated,uint32_t type) {
    unsigned char *p=map+12+block/8u,mask=(unsigned char)(128u>>(block%8u));
    *p=allocated?(unsigned char)(*p&~mask):(unsigned char)(*p|mask);
    sfs_seal(map,0x42544d50u,8,type);
}

static void sfs_test_extent(unsigned char *p,unsigned first,unsigned length,unsigned next,
                            uint32_t previous,int sfs2) {
    put(p,0,first);put(p,1,next);put(p,2,previous);
    if(sfs2)put(p,3,length);
    else {p[12]=(unsigned char)(length>>8);p[13]=(unsigned char)length;}
}

static void verify_sfs_survey_data(uint32_t type,Fixture clean,unsigned char *dir,unsigned second) {
    enum { TREE=17, LEFT=25, RIGHT=26 };
    unsigned char *tree=fs(SECOND,TREE),*left=fs(SECOND,LEFT),*right=fs(SECOND,RIGHT),
        *map=fs(SECOND,8);
    const int sfs2=type==0x53465302u;
    const unsigned stride=sfs2?16u:14u;
    unsigned char *one=dir+24,*two=dir+second;
    put(one,3,40u);put(two,3,50u);
    put(one,4,sfs2?0u:1024u);put(two,4,sfs2?0u:512u);
    if(sfs2){one[20]=4u;two[20]=2u;}
    sfs_seal(dir,0x4f424a43u,9,type);
    tree[13]=3u;tree[14]=1u;tree[15]=(unsigned char)stride;
    sfs_test_extent(tree+16u,40u,1u,46u,0x80000002u,sfs2);
    sfs_test_extent(tree+16u+stride,46u,1u,0,40u,sfs2);
    sfs_test_extent(tree+16u+2u*stride,50u,1u,0,0x80000003u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    sfs_test_alloc(map,40u,1,type);sfs_test_alloc(map,46u,1,type);sfs_test_alloc(map,50u,1,type);
    Fixture f=clean;
    run_with(&f,choose);
    assert(f.sfs_linked==1u && f.sfs_data_ok==1u && !f.sfs_data_problem[0] && !f.forbidden_reads);

    /* A still-indexed stale file starts inside the range now assigned
     * to a different object, even though no extent begins at its key. */
    unsigned char baseline[BS];memcpy(baseline,tree,BS);
    put(two,3,41u);sfs_seal(dir,0x4f424a43u,9,type);
    tree[13]=1u;
    sfs_test_extent(tree+16u,40u,2u,0,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    sfs_test_alloc(map,41u,1,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && !f.sfs_data_ok && f.sfs_data_conflict==1u &&
           strstr(f.sfs_data_problem,"another object's extent chain"));
    put(two,3,50u);sfs_seal(dir,0x4f424a43u,9,type);

    memcpy(tree,baseline,BS);
    sfs_test_extent(tree+16u,40u,7u,0,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && f.sfs_data_conflict==1u && f.sfs_generic_conflict==1u && strstr(f.sfs_data_problem,"ranges overlap"));

    memcpy(tree,baseline,BS);
    sfs_test_extent(tree+16u,9u,1u,46u,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && strstr(f.sfs_data_problem,"overlaps linked metadata"));

    memcpy(tree,baseline,BS);
    sfs_test_alloc(map,46u,0,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && f.sfs_data_conflict==1u && strstr(f.sfs_data_problem,"data as free"));
    sfs_test_alloc(map,46u,1,type);

    put(tree+16u+stride,2,50u);sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && f.sfs_data_conflict==1u && strstr(f.sfs_data_problem,"ownership conflict"));

    /* A fragmented chain crosses two leaves in the same BNDC tree. */
    memcpy(left,baseline,BS);left[13]=1u;sfs_seal(left,0x424e4443u,LEFT,type);
    memcpy(right,baseline,BS);right[13]=2u;
    memcpy(right+16u,baseline+16u+stride,2u*stride);
    sfs_seal(right,0x424e4443u,RIGHT,type);
    sfs_test_alloc(map,LEFT,1,type);sfs_test_alloc(map,RIGHT,1,type);
    memset(tree,0,BS);tree[13]=2u;tree[15]=8u;
    put(tree,4,0u);put(tree,5,LEFT);put(tree,6,46u);put(tree,7,RIGHT);
    sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_data_ok==1u && !f.sfs_data_problem[0] && !f.forbidden_reads);
    put(tree,5,RIGHT);sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && strstr(f.sfs_data_problem,"multiply referenced"));
    put(tree,5,LEFT);sfs_seal(tree,0x424e4443u,TREE,type);
    memcpy(fs(SECOND,27),left,BS);
    sfs_seal(fs(SECOND,27),0x424e4443u,27u,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && strstr(f.sfs_data_problem,"competing extent index roots"));
    memset(fs(SECOND,27),0,BS);

    f=clean;f.cancel_after=(NB+13u)*BS;
    assert(run_with(&f,choose).outcome==DOLLY_VET_STOPPED && !f.sfs_data_ok && !f.forbidden_reads);
    memset(left,0,BS);memset(right,0,BS);memcpy(tree,baseline,BS);
    put(one,3,0);put(one,4,0);put(two,3,0);put(two,4,0);
    if(sfs2){one[20]=0;two[20]=0;}
    sfs_seal(dir,0x4f424a43u,9,type);
}

typedef struct SfsExportTest {
    unsigned used,mutate,fail;
    unsigned char bytes[2u*BS];
} SfsExportTest;

static int sfs_test_stage(void *context,const unsigned char *p,uint32_t bytes) {
    SfsExportTest *out=context;
    if(out->fail)return 0;
    assert(bytes<=sizeof(out->bytes)-out->used);
    memcpy(out->bytes+out->used,p,bytes);
    out->used+=bytes;
    if(out->mutate && out->used==bytes)fs(SECOND,75u)[0]^=1u;
    return 1;
}

static DollyVetSfsExportResult sfs_test_export(Fixture f,const DollyVetSfsExportRequest *request,
                                                SfsExportTest *out) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    DollyVetSfsExportResult status=dolly_vet_sfs_export(source,&hooks,request,sfs_test_stage,out);
    if(out->mutate && out->used)fs(SECOND,75u)[0]^=1u;
    assert(!f.forbidden_reads && !memcmp(original,data,sizeof(data)));
    dolly_block_close(source);
    return status;
}

static void sfs_test_catalog(Fixture f,DollyVetSfsCatalog *list) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    dolly_vet_image_pick_catalog(source,&hooks,choose,&f,NULL,list);
    assert(!f.forbidden_reads && !memcmp(original,data,sizeof(data)));
    dolly_block_close(source);
}

static DollyVetSfsExportResult sfs_test_export_candidate(Fixture f,const DollyVetSfsCandidate *row,
                                                          SfsExportTest *out) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const DollyVetSfsExportResult result=dolly_vet_sfs_export_candidate(source,&hooks,row,sfs_test_stage,out);
    assert(!f.forbidden_reads && !memcmp(original,data,sizeof(data)));
    dolly_block_close(source);
    return result;
}

typedef struct SfsBatchTest {
    Fixture *fixture;
    SfsExportTest files[2];
    unsigned stop, fail, mutate;
} SfsBatchTest;

static int sfs_test_batch_stage(void *context,unsigned index,const unsigned char *p,uint32_t bytes) {
    SfsBatchTest *out=context;
    assert(index<2u);
    if(index==1u && out->fail)return 0;
    if(index==1u && out->stop)out->fixture->cancel_after=1;
    if(index==1u && out->mutate)fs(SECOND,63u)[0]^=1u;
    return sfs_test_stage(&out->files[index],p,bytes);
}

static DollyVetSfsExportResult sfs_test_batch(Fixture f,const DollyVetSfsCandidate *const *items,
                                             SfsBatchTest *out,unsigned *scans) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    out->fixture=&f;
    const DollyVetSfsExportResult result=dolly_vet_sfs_export_batch(source,&hooks,items,2u,
                                                                   sfs_test_batch_stage,out);
    if(out->mutate && out->files[1].used)fs(SECOND,63u)[0]^=1u;
    assert(!f.forbidden_reads && !memcmp(original,data,sizeof(data)));
    dolly_block_close(source);
    out->fixture=NULL;
    *scans=f.sfs_read_count;
    return result;
}

static const char *sfs_export_fixture_prefix;
static void sfs_test_write_export_fixture(const char *state,int sfs2) {
    if(!sfs_export_fixture_prefix)return;
    const size_t cap=strlen(sfs_export_fixture_prefix)+64u;
    char *path=malloc(cap);
    assert(path);
    snprintf(path,cap,"%s-sfs%d-%s.hdf",sfs_export_fixture_prefix,sfs2?2:0,state);
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(data,BS,BOTH,f)==BOTH && !fclose(f));
    free(path);
}

static void verify_sfs_survey_admin(uint32_t type,Fixture clean,unsigned char *dir) {
    enum { ADMIN=2, OLD_MAP=8, TOP=9, DETACHED=10, OCCUPIED=11,
           INDEX=6, TREE=17, NEW_MAP=40, CLONE=41, TAIL=64 };
    uint32_t slots=0xf8010000u|(0x80000000u>>(TOP-ADMIN))|(0x80000000u>>(OCCUPIED-ADMIN));
    unsigned char *admin=fs(SECOND,ADMIN),*map=fs(SECOND,NEW_MAP),
        *tail=fs(SECOND,TAIL),*tree=fs(SECOND,TREE);
    const int sfs2=type==0x53465302u;
    unsigned char original_admin[BS],original_tree[BS],original_history[BS];
    unsigned char *history=fs(SECOND,DETACHED);
    memcpy(original_admin,admin,BS);
    memcpy(original_tree,tree,BS);
    memcpy(original_history,history,BS);

    memcpy(map,fs(SECOND,OLD_MAP),BS);
    memset(fs(SECOND,OLD_MAP),0,BS); /* only one bitmap candidate */
    for(unsigned b=2u;b<34u;++b)map[12u+b/8u]&=(unsigned char)~(128u>>(b%8u));
    for(unsigned b=64u;b<96u;++b)map[12u+b/8u]&=(unsigned char)~(128u>>(b%8u));
    map[12u+NEW_MAP/8u]&=(unsigned char)~(128u>>(NEW_MAP%8u));
    sfs_seal(map,0x42544d50u,NEW_MAP,type);

    put(admin,3,TAIL);admin[20]=32u;
    put(admin,6,2u);put(admin,7,slots);sfs_seal(admin,0x41444d43u,ADMIN,type);
    put(tail,4,ADMIN);tail[20]=32u;
    put(tail,6,TAIL);put(tail,7,0x80000000u);sfs_seal(tail,0x41444d43u,TAIL,type);
    memcpy(fs(SECOND,OCCUPIED),fs(SECOND,DETACHED),BS);
    sfs_seal(fs(SECOND,OCCUPIED),0x4f424a43u,OCCUPIED,type);
    Fixture f=clean;
    run_with(&f,choose);
    assert(f.sfs_linked==1u && f.sfs_adm_ok==1u && f.sfs_adm_stale==1u &&
           f.sfs_adm_stale_block==DETACHED && f.sfs_adm_unknown==1u &&
           f.sfs_historical_name==1u && !f.sfs_detached_path && !f.sfs_adm_problem[0] && !f.forbidden_reads);

    put(admin,7,slots&~(0x80000000u>>(TOP-ADMIN)));sfs_seal(admin,0x41444d43u,ADMIN,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_adm_stale && f.sfs_adm_conflict==1u &&
           strstr(f.sfs_link_problem,"administrative allocation contradicts linked metadata"));
    put(admin,7,slots);sfs_seal(admin,0x41444d43u,ADMIN,type);

    /* A free-looking container is not a historical candidate if a
     * surviving index entry still points at it. */
    unsigned char *node=fs(SECOND,INDEX);
    put(node+50,0,DETACHED);sfs_seal(node,0x4e444320u,INDEX,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_adm_stale && f.sfs_adm_conflict==1u &&
           strstr(f.sfs_link_problem,"administrative allocation contradicts the object index"));
    put(node+50,0,0);sfs_seal(node,0x4e444320u,INDEX,type);

    put(tail,6,3u);sfs_seal(tail,0x41444d43u,TAIL,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && !f.sfs_adm_stale && !f.sfs_adm_ok &&
           strstr(f.sfs_adm_problem,"overlapping administrative regions"));
    put(tail,6,TAIL);put(tail,4,3u);sfs_seal(tail,0x41444d43u,TAIL,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && !f.sfs_adm_stale && strstr(f.sfs_adm_problem,"chain link"));
    put(tail,4,ADMIN);sfs_seal(tail,0x41444d43u,TAIL,type);

    memcpy(fs(SECOND,CLONE),admin,BS);sfs_seal(fs(SECOND,CLONE),0x41444d43u,CLONE,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && !f.sfs_adm_stale && strstr(f.sfs_adm_problem,"no unique"));
    memset(fs(SECOND,CLONE),0,BS);

    map[12u+30u/8u]|=(unsigned char)(128u>>(30u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && !f.sfs_adm_stale &&
           strstr(f.sfs_adm_problem,"bitmap does not reserve the administrative area"));
    map[12u+30u/8u]&=(unsigned char)~(128u>>(30u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);

    unsigned char *one=dir+24;
    put(one,3,30u);put(one,4,sfs2?0u:512u);
    if(sfs2)one[20]=2u;
    sfs_seal(dir,0x4f424a43u,TOP,type);
    tree[13]=1u;tree[14]=1u;tree[15]=sfs2?16u:14u;
    sfs_test_extent(tree+16u,30u,1u,0,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_adm_ok==1u && !f.sfs_data_ok && strstr(f.sfs_data_problem,"reserved administrative area"));

    put(one,3,50u);sfs_seal(dir,0x4f424a43u,TOP,type);
    sfs_test_extent(tree+16u,50u,1u,0,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    map[12u+50u/8u]&=(unsigned char)~(128u>>(50u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_data_ok==1u && f.sfs_adm_ok==1u && !f.forbidden_reads);

    /* Native-format ADMC and a zero previous pointer on the first
     * allocated extent. Nothing here reconstructs either SFS root. */
    unsigned char stray_root[BS];
    memcpy(stray_root,fs(SECOND,1u),BS);memset(fs(SECOND,1u),0,BS);
    admin[20]=2u;sfs_seal(admin,0x41444d43u,ADMIN,type);
    sfs_test_extent(tree+16u,50u,1u,0u,0u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    put(one,4,sfs2?0u:503u);
    if(sfs2){one[20]=1u;one[21]=247u;}
    sfs_seal(dir,0x4f424a43u,TOP,type);
    const DollyVetSfsExportRequest linked_request={2u,TOP,"One"};
    DollyVetSfsCatalog *linked_catalog=calloc(1,sizeof(*linked_catalog));
    assert(linked_catalog);
    memset(fs(SECOND,50u),0x51,BS);
    SfsExportTest linked_out={0};
    sfs_test_catalog(clean,linked_catalog);
    assert(linked_catalog->count==1u && linked_catalog->items[0].container==TOP &&
           linked_catalog->items[0].evidence==DOLLY_VET_SFS_LINKED &&
           linked_catalog->items[0].size==503u && !strcmp(linked_catalog->items[0].name,"One"));
    assert(sfs_test_export_candidate(clean,&linked_catalog->items[0],&linked_out)==
           DOLLY_VET_SFS_EXPORT_UNVERIFIED && linked_out.used==503u &&
           !memcmp(linked_out.bytes,fs(SECOND,50u),503u));
    sfs_test_write_export_fixture("linked",sfs2);
    linked_out=(SfsExportTest){.mutate=1};
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           linked_out.used==503u); /* staged, not publishable */
    linked_out=(SfsExportTest){0};
    linked_catalog->items[0].evidence=DOLLY_VET_SFS_HISTORICAL;
    assert(sfs_test_export_candidate(clean,&linked_catalog->items[0],&linked_out)==
           DOLLY_VET_SFS_EXPORT_REJECTED && !linked_out.used);
    sfs_test_alloc(map,50u,0,type);sfs_seal(map,0x42544d50u,NEW_MAP,type);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED && !linked_out.used);
    sfs_test_alloc(map,50u,1,type);sfs_seal(map,0x42544d50u,NEW_MAP,type);
    admin[20]=3u;sfs_seal(admin,0x41444d43u,ADMIN,type);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED && !linked_out.used);
    admin[20]=32u;sfs_seal(admin,0x41444d43u,ADMIN,type);
    sfs_test_extent(tree+16u,50u,1u,0u,0x80000007u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED && !linked_out.used);
    sfs_test_extent(tree+16u,50u,1u,0u,0u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    /* A detached TRST is not a replayable transaction. A clean marker
     * and a free data-area bit allow the linked export, but not replay. */
    unsigned char *journal=fs(SECOND,61u), *tx=fs(SECOND,5u);
    sfs_seal(journal,0x54525354u,61u,type);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_UNVERIFIED &&
           linked_out.used==503u);
    linked_out=(SfsExportTest){0};
    sfs_test_alloc(map,61u,1,type);sfs_seal(map,0x42544d50u,NEW_MAP,type);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !linked_out.used);
    sfs_test_alloc(map,61u,0,type);sfs_seal(map,0x42544d50u,NEW_MAP,type);
    sfs_seal(tx,0x54524641u,5u,type);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !linked_out.used);
    sfs_seal(tx,0x54524f4bu,5u,type);
    memset(journal,0,BS);
    memcpy(fs(SECOND,1u),stray_root,BS);
    assert(sfs_test_export(clean,&linked_request,&linked_out)==DOLLY_VET_SFS_EXPORT_REJECTED && !linked_out.used);
    free(linked_catalog);
    memset(fs(SECOND,50u),0,BS);
    put(one,4,sfs2?0u:512u);
    if(sfs2){one[20]=2u;one[21]=0u;}
    sfs_seal(dir,0x4f424a43u,TOP,type);
    sfs_test_extent(tree+16u,50u,1u,0u,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);

    unsigned char *older=history+24u;
    const unsigned name=sfs2?27u:25u;
    unsigned char *next=history+24u+((name+6u)&~1u);
    put(older,1,20u);put(older,3,50u);put(older,4,sfs2?0u:512u);
    put(next,1,21u);put(next,3,60u);put(next,4,sfs2?0u:1024u);
    if(sfs2){older[20]=2u;next[20]=4u;}
    sfs_seal(history,0x4f424a43u,DETACHED,type);
    /* 60 is free and 61 is reserved by an unknown owner in a later case.
     * The old file size must not be used to guess a second block. */
    f=clean;run_with(&f,choose);
    assert(f.sfs_historical_reused==1u && f.sfs_historical_free==1u &&
           !f.sfs_historical_same && !f.sfs_historical_unknown && !f.forbidden_reads);

    put(older,1,2u);put(next,3,61u);sfs_seal(history,0x4f424a43u,DETACHED,type);
    map[12u+61u/8u]&=(unsigned char)~(128u>>(61u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_historical_same==1u && f.sfs_historical_unknown==1u &&
           !f.sfs_historical_reused && !f.sfs_historical_free && !f.forbidden_reads);

    put(older,3,30u);put(next,3,NB);sfs_seal(history,0x4f424a43u,DETACHED,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_historical_reserved==1u && f.sfs_historical_invalid==1u && !f.forbidden_reads);

    put(older,1,20u);put(older,3,50u);put(next,3,60u);sfs_seal(history,0x4f424a43u,DETACHED,type);
    /* Two detached leaves in free admin slots; neither current ownership nor
     * historical data should be inferred from their structural agreement. */
    unsigned char *oldleaf=fs(SECOND,18),*otherleaf=fs(SECOND,19);
    oldleaf[13]=otherleaf[13]=1;
    oldleaf[14]=otherleaf[14]=1;
    oldleaf[15]=otherleaf[15]=sfs2?16u:14u;
    sfs_test_extent(oldleaf+16,60u,1u,62u,0x80000015u,sfs2);
    sfs_test_extent(otherleaf+16,62u,1u,0u,60u,sfs2);
    sfs_seal(oldleaf,0x424e4443u,18,type);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    map[12u+62u/8u]&=(unsigned char)~(128u>>(62u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_map_mixed==1u && !f.sfs_chain_map_free);
    assert(f.sfs_chain_complete==1u && !f.sfs_chain_partial && !f.sfs_chain_rejected &&
           !f.sfs_data_ok && !f.sfs_historical_reused && !f.forbidden_reads);

    f=clean;f.bad_block=SECOND+55u;run_with(&f,choose);
    assert(f.sfs_unreadable && !f.sfs_chain_complete && !f.sfs_chain_partial &&
           !f.sfs_chain_rejected && !f.forbidden_reads);

    DollyVetSfsExportRequest request={2u,DETACHED,"Two"};
    SfsExportTest export_out={0};
    assert(sfs_test_export(clean,&request,&export_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !export_out.used);
    DollyVetSfsCatalog *catalog=calloc(1,sizeof(*catalog));
    assert(catalog);
    sfs_test_catalog(clean,catalog);
    assert(!catalog->count);
    sfs_test_write_export_fixture("used",sfs2);
    /* File order is deliberately the opposite of physical block order. */
    unsigned char payload_before[2][BS];
    memcpy(payload_before[0],fs(SECOND,60u),BS);
    memcpy(payload_before[1],fs(SECOND,62u),BS);
    memset(fs(SECOND,60u),0x60,BS);
    memset(fs(SECOND,62u),0x62,BS);
    unsigned char initial_head[BS],initial_tail[BS];
    memcpy(initial_head,oldleaf,BS);memcpy(initial_tail,otherleaf,BS);
    put(next,3,62u);put(next,4,sfs2?0u:777u);
    if(sfs2){next[20]=3u;next[21]=9u;}
    sfs_seal(history,0x4f424a43u,DETACHED,type);
    sfs_test_extent(oldleaf+16,62u,1u,60u,0x80000015u,sfs2);
    sfs_test_extent(otherleaf+16,60u,1u,0u,62u,sfs2);
    sfs_seal(oldleaf,0x424e4443u,18,type);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    map[12u+62u/8u]|=(unsigned char)(128u>>(62u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);
    assert(sfs_test_export(clean,&request,&export_out)==DOLLY_VET_SFS_EXPORT_UNVERIFIED &&
           export_out.used==777u && !memcmp(export_out.bytes,fs(SECOND,62u),BS) &&
           !memcmp(export_out.bytes+BS,fs(SECOND,60u),777u-BS));
    sfs_test_catalog(clean,catalog);
    assert(catalog->count==1u && catalog->items[0].partition==2u &&
           catalog->items[0].container==DETACHED && catalog->items[0].size==777u &&
           !strcmp(catalog->items[0].name,"Two"));
    export_out=(SfsExportTest){0};
    assert(sfs_test_export_candidate(clean,&catalog->items[0],&export_out)==DOLLY_VET_SFS_EXPORT_UNVERIFIED &&
           export_out.used==777u);
    fs(SECOND,75u)[0]^=1u;
    export_out=(SfsExportTest){0};
    assert(sfs_test_export_candidate(clean,&catalog->items[0],&export_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !export_out.used);
    fs(SECOND,75u)[0]^=1u;
    /* Add a distinct historical file with its own data and stale extent. */
    unsigned char *thirdleaf=fs(SECOND,20u),saved63[BS];
    memcpy(saved63,fs(SECOND,63u),BS);
    memset(fs(SECOND,63u),0x63,BS);
    put(older,3,63u);
    sfs_seal(history,0x4f424a43u,DETACHED,type);
    thirdleaf[13]=thirdleaf[14]=1u;
    thirdleaf[15]=sfs2?16u:14u;
    sfs_test_extent(thirdleaf+16,63u,1u,0,0x80000014u,sfs2);
    sfs_seal(thirdleaf,0x424e4443u,20u,type);
    sfs_test_catalog(clean,catalog);
    assert(catalog->count==2u && !strcmp(catalog->items[0].name,"One") &&
           !strcmp(catalog->items[1].name,"Two"));
    const DollyVetSfsCandidate *items[]={&catalog->items[1],&catalog->items[0]};
    SfsBatchTest batch={0};
    unsigned scans=0;
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_UNVERIFIED &&
           scans==2u && batch.files[0].used==777u && batch.files[1].used==BS &&
           !memcmp(batch.files[0].bytes,fs(SECOND,62u),BS) &&
           !memcmp(batch.files[0].bytes+BS,fs(SECOND,60u),777u-BS) &&
           !memcmp(batch.files[1].bytes,fs(SECOND,63u),BS));
    batch=(SfsBatchTest){.mutate=1};
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           scans==2u && batch.files[0].used==777u && batch.files[1].used==BS);
    batch=(SfsBatchTest){.stop=1};
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_INTERRUPTED &&
           batch.files[0].used==777u && batch.files[1].used==BS);
    batch=(SfsBatchTest){.fail=1};
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_TARGET_ERROR &&
           scans==1u && batch.files[0].used==777u && !batch.files[1].used);
    batch=(SfsBatchTest){0};items[1]=items[0];
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !scans && !batch.files[0].used);
    DollyVetSfsCandidate rejected=catalog->items[0];
    items[1]=&rejected;
    ++rejected.size;
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           scans==1u && !batch.files[0].used);
    --rejected.size;strcpy(rejected.name,"NoSuchFile");
    assert(sfs_test_batch(clean,items,&batch,&scans)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           scans==1u && !batch.files[0].used);
    memcpy(fs(SECOND,63u),saved63,BS);
    memset(thirdleaf,0,BS);
    put(older,3,50u);sfs_seal(history,0x4f424a43u,DETACHED,type);
    free(catalog);
    sfs_test_write_export_fixture("free",sfs2);

    export_out=(SfsExportTest){.mutate=1};
    assert(sfs_test_export(clean,&request,&export_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           export_out.used==777u);
    export_out=(SfsExportTest){.fail=1};
    assert(sfs_test_export(clean,&request,&export_out)==DOLLY_VET_SFS_EXPORT_TARGET_ERROR &&
           !export_out.used);
    f=clean;f.cancel_after=(NB+20u)*BS;export_out=(SfsExportTest){0};
    assert(sfs_test_export(f,&request,&export_out)==DOLLY_VET_SFS_EXPORT_INTERRUPTED);
    request.partition=1u;export_out=(SfsExportTest){0};
    assert(sfs_test_export(clean,&request,&export_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !export_out.used);
    request.partition=2u;
    memset(otherleaf,0,BS);export_out=(SfsExportTest){0};
    assert(sfs_test_export(clean,&request,&export_out)==DOLLY_VET_SFS_EXPORT_REJECTED &&
           !export_out.used);

    memcpy(oldleaf,initial_head,BS);memcpy(otherleaf,initial_tail,BS);
    memcpy(fs(SECOND,60u),payload_before[0],BS);memcpy(fs(SECOND,62u),payload_before[1],BS);
    put(next,3,60u);put(next,4,sfs2?0u:1024u);if(sfs2){next[20]=4u;next[21]=0;}
    sfs_seal(history,0x4f424a43u,DETACHED,type);
    map[12u+62u/8u]&=(unsigned char)~(128u>>(62u%8u));sfs_seal(map,0x42544d50u,NEW_MAP,type);

    unsigned char saved_leaf[BS];
    memcpy(saved_leaf,otherleaf,BS);
    memset(otherleaf,0,BS);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_partial==1u && !f.sfs_chain_complete && !f.sfs_chain_rejected &&
           f.sfs_chain_map_free==1u && !f.sfs_chain_map_mixed);
    memcpy(otherleaf,saved_leaf,BS);
    sfs_test_extent(otherleaf+16,62u,2u,0u,60u,sfs2);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_rejected==1u && !f.sfs_chain_complete && !f.sfs_chain_partial &&
           !f.sfs_chain_map_mixed && !f.sfs_chain_map_free);

    /* A reused owner ID or plausible checksum cannot fix a wrong backlink. */
    sfs_test_extent(otherleaf+16,62u,1u,0u,61u,sfs2);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_rejected==1u && !f.sfs_chain_complete && !f.sfs_chain_partial &&
           !f.sfs_chain_map_mixed && !f.sfs_chain_map_free);

    sfs_test_extent(otherleaf+16,62u,1u,60u,60u,sfs2);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_rejected==1u && !f.sfs_chain_complete && !f.sfs_chain_partial &&
           !f.sfs_chain_map_mixed && !f.sfs_chain_map_free);

    sfs_test_extent(otherleaf+16,60u,1u,0u,0x80000015u,sfs2);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_rejected==1u && !f.sfs_chain_complete && !f.sfs_chain_partial &&
           !f.sfs_chain_map_mixed && !f.sfs_chain_map_free);

    /* A second route to the same successor is not a unique chain. */
    memcpy(otherleaf,saved_leaf,BS);
    otherleaf[13]=2u;
    sfs_test_extent(otherleaf+16,61u,1u,62u,0x80000016u,sfs2);
    memcpy(otherleaf+16u+otherleaf[15],saved_leaf+16u,otherleaf[15]);
    sfs_seal(otherleaf,0x424e4443u,19,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_chain_rejected==1u && !f.sfs_chain_complete && !f.sfs_chain_partial &&
           !f.sfs_chain_map_mixed && !f.sfs_chain_map_free);

    memcpy(otherleaf,saved_leaf,BS);
    put(admin,7,slots|(0x80000000u>>(18u-ADMIN)));
    sfs_seal(admin,0x41444d43u,ADMIN,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_chain_complete && !f.sfs_chain_partial && !f.sfs_chain_rejected);
    put(admin,7,slots);sfs_seal(admin,0x41444d43u,ADMIN,type);

    /* A surviving branch reference keeps a free-looking head ineligible. */
    unsigned char *branch=fs(SECOND,20);
    branch[13]=1u;branch[15]=8u;
    put(branch+16,0,60u);put(branch+16,1,18u);
    sfs_seal(branch,0x424e4443u,20,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_chain_complete && !f.sfs_chain_partial && !f.sfs_chain_rejected);

    memset(branch,0,BS);
    /* One verified root plus a structurally matching checksum-bad copy.
     * Move the current file onto the old chain's non-initial block. */
    unsigned char *root=fs(SECOND,0),*peer=fs(SECOND,NB-1u),saved_roots[2][BS];
    memcpy(saved_roots[0],root,BS);memcpy(saved_roots[1],peer,BS);
    root[13]=sfs2?4u:3u;
    put(root,9,SECOND*BS);put(root,11,BOTH*BS);put(root,12,NB);put(root,13,BS);
    put(root,24,NEW_MAP);put(root,25,ADMIN);put(root,26,3u);put(root,27,TREE);put(root,28,INDEX);
    sfs_seal(root,type,0,type);
    memcpy(peer,root,BS);sfs_seal(peer,type,NB-1u,type);peer[4]^=1u;
    put(one,3,62u);sfs_seal(dir,0x4f424a43u,TOP,type);
    sfs_test_extent(tree+16u,62u,1u,0,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_anchored==1u && f.sfs_owner_different==1u && !f.sfs_owner_same &&
           !f.sfs_historical_reused && !f.forbidden_reads &&
           f.sfs_overlap_rows==1u && f.sfs_overlap_second==1u);

    /* Keep a one-block gap unclaimed even though the bitmap marks it in use. */
    const unsigned stride=sfs2?16u:14u;
    tree[13]=2u;
    put(one,3,60u);put(one,4,sfs2?0u:1024u);if(sfs2)one[20]=4u;
    sfs_seal(dir,0x4f424a43u,TOP,type);
    sfs_test_extent(tree+16u,60u,1u,62u,0x80000002u,sfs2);
    sfs_test_extent(tree+16u+stride,62u,1u,0u,60u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    sfs_test_alloc(map,60u,1,type);sfs_seal(map,0x42544d50u,NEW_MAP,type);
    put(next,4,sfs2?0u:1536u);if(sfs2)next[20]=6u;
    sfs_seal(history,0x4f424a43u,DETACHED,type);
    sfs_test_extent(oldleaf+16,60u,3u,0u,0x80000015u,sfs2);
    sfs_seal(oldleaf,0x424e4443u,18,type);
    memset(otherleaf,0,BS);
    f=clean;run_with(&f,choose);
    assert(f.sfs_anchored==1u && f.sfs_overlap_rows==2u && f.sfs_overlap_first==1u &&
           f.sfs_overlap_second==1u && !f.sfs_overlap_joined && !f.forbidden_reads);
    memcpy(otherleaf,saved_leaf,BS);
    tree[13]=1u;
    sfs_test_extent(tree+16u,62u,1u,0u,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    sfs_test_alloc(map,60u,0,type);sfs_seal(map,0x42544d50u,NEW_MAP,type);
    put(one,3,62u);put(one,4,sfs2?0u:512u);if(sfs2)one[20]=2u;
    sfs_seal(dir,0x4f424a43u,TOP,type);
    put(next,4,sfs2?0u:1024u);if(sfs2)next[20]=4u;

    put(next,1,2u);sfs_seal(history,0x4f424a43u,DETACHED,type);
    sfs_test_extent(oldleaf+16,60u,1u,62u,0x80000002u,sfs2);
    sfs_seal(oldleaf,0x424e4443u,18,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_anchored==1u && !f.sfs_owner_different && f.sfs_owner_same==1u &&
           f.sfs_overlap_rows==1u && f.sfs_overlap_second==1u);

    /* A detached allocated extent page makes owner attribution unsafe. */
    put(admin,7,slots|(0x80000000u>>(18u-ADMIN)));
    sfs_seal(admin,0x41444d43u,ADMIN,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_anchored && !f.sfs_owner_different && !f.sfs_owner_same && !f.sfs_overlap_rows);
    put(admin,7,slots);sfs_seal(admin,0x41444d43u,ADMIN,type);

    /* The surviving checksum is valid but it points to the free old leaf. */
    put(root,27,18u);sfs_seal(root,type,0,type);
    memcpy(peer,root,BS);sfs_seal(peer,type,NB-1u,type);peer[4]^=1u;
    f=clean;run_with(&f,choose);
    assert(!f.sfs_anchored && !f.sfs_owner_different && !f.sfs_owner_same && !f.sfs_overlap_rows);
    put(peer,27,TREE); /* Valid surviving root disagrees with damaged peer. */
    f=clean;run_with(&f,choose);
    assert(!f.sfs_anchored && !f.sfs_owner_different && !f.sfs_owner_same && !f.sfs_overlap_rows);

    memcpy(root,saved_roots[0],BS);memcpy(peer,saved_roots[1],BS);
    put(next,1,21u);sfs_seal(history,0x4f424a43u,DETACHED,type);
    put(one,3,50u);sfs_seal(dir,0x4f424a43u,TOP,type);
    sfs_test_extent(tree+16u,50u,1u,0,0x80000002u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    memset(branch,0,BS);memset(oldleaf,0,BS);memset(otherleaf,0,BS);
    put(admin,7,slots&~(0x80000000u>>(TREE-ADMIN)));sfs_seal(admin,0x41444d43u,ADMIN,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_data_ok && f.sfs_adm_ok==1u &&
           strstr(f.sfs_data_problem,"administrative allocation contradicts the extent index") &&
           f.sfs_historical_unknown==1u && f.sfs_historical_free==1u && !f.sfs_historical_reused);

    memcpy(history,original_history,BS);
    put(one,3,0);put(one,4,0);if(sfs2)one[20]=0;
    sfs_seal(dir,0x4f424a43u,TOP,type);
    memcpy(admin,original_admin,BS);memcpy(tree,original_tree,BS);
    memset(tail,0,BS);memset(fs(SECOND,OCCUPIED),0,BS);
    memset(map,0,BS);
}

static unsigned sfs_test_record(unsigned char *p,unsigned id,const char *label,unsigned name,
                           unsigned flags,uint32_t key,uint32_t data) {
    put(p,1,id);put(p,3,key);put(p,4,data);p[name-1u]=(unsigned char)flags;
    memcpy(p+name,label,strlen(label)+1u);
    return ((unsigned)strlen(label)+name+3u)&~1u;
}

static void verify_sfs_survey_subdirs(uint32_t type,Fixture clean,unsigned char *root_dir,
                                     unsigned second) {
    enum { TOP=9, INDEX=6, SUB1=11, HASH1=12, SUB2=13, HASH2=14, TREE=17 };
    unsigned char *map=fs(SECOND,8),*node=fs(SECOND,INDEX),*tree=fs(SECOND,TREE),
        *one=fs(SECOND,SUB1),*one_hash=fs(SECOND,HASH1),*two=fs(SECOND,SUB2),*two_hash=fs(SECOND,HASH2);
    unsigned char saved[4][BS];
    memcpy(saved[0],root_dir,BS);memcpy(saved[1],node,BS);
    memcpy(saved[2],map,BS);memcpy(saved[3],tree,BS);
    const int sfs2=type==0x53465302u;
    const unsigned name=sfs2?27u:25u;
    sfs_test_record(root_dir+second,3u,"Two",name,128u,HASH1,SUB1);
    sfs_seal(root_dir,0x4f424a43u,TOP,type);
    put(one,3,3u);
    unsigned at=24u+sfs_test_record(one+24,4u,"Child",name,128u,HASH2,SUB2);
    sfs_test_record(one+at,6u,"Empty",name,128u,0u,0u);
    sfs_seal(one,0x4f424a43u,SUB1,type);
    put(one_hash,3,3u);put(one_hash,4+11,4u);sfs_seal(one_hash,0x48544142u,HASH1,type);
    put(two,3,4u);
    sfs_test_record(two+24,5u,"Leaf.bin",name,0u,50u,sfs2?0u:512u);
    if(sfs2)two[44]=2u;
    sfs_seal(two,0x4f424a43u,SUB2,type);
    put(two_hash,3,4u);put(two_hash,4+12,5u);sfs_seal(two_hash,0x48544142u,HASH2,type);
    put(node+50,0,SUB1);put(node+50,1,6u);node[59]=11u;
    put(node+60,0,SUB2);node[69]=12u;
    put(node+70,0,SUB1);node[79]=11u;
    sfs_seal(node,0x4e444320u,INDEX,type);
    for(unsigned b=SUB1;b<=HASH2;++b)sfs_test_alloc(map,b,1,type);
    sfs_test_alloc(map,50u,1,type);
    tree[13]=1;tree[14]=1;tree[15]=(unsigned char)(sfs2?16u:14u);
    sfs_test_extent(tree+16u,50u,1u,0u,0x80000005u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);

    Fixture f=clean;
    run_with(&f,choose);
    assert(f.sfs_linked==1u && f.sfs_subdirs==1u && f.sfs_subfiles==1u &&
           f.sfs_full_path==1u && !f.sfs_link_problem[0] && !f.forbidden_reads);
    DollyVetRootChecksumPlan plan;
    f=clean;assert(!plan_sfs(&f,type,&plan));

    put(two,3,3u);sfs_seal(two,0x4f424a43u,SUB2,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_subdirs && strstr(f.sfs_link_problem,"conflicting subdirectory chain"));
    put(two,3,4u);sfs_seal(two,0x4f424a43u,SUB2,type);

    put(one+at,4,SUB1);sfs_seal(one,0x4f424a43u,SUB1,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_subdirs && strstr(f.sfs_link_problem,"overlapping or out-of-range"));
    put(one+at,4,0u);sfs_seal(one,0x4f424a43u,SUB1,type);

    put(one_hash,4+11,5u);sfs_seal(one_hash,0x48544142u,HASH1,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_subdirs && strstr(f.sfs_link_problem,"duplicate or unrelated hash entry"));
    put(one_hash,4+11,4u);sfs_seal(one_hash,0x48544142u,HASH1,type);

    put(node+60,0,TOP);sfs_seal(node,0x4e444320u,INDEX,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_subdirs && strstr(f.sfs_link_problem,"directory and object index disagree"));
    put(node+60,0,SUB2);sfs_seal(node,0x4e444320u,INDEX,type);

    sfs_test_alloc(map,SUB2,0,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_subdirs && strstr(f.sfs_link_problem,"marks linked metadata as free"));
    sfs_test_alloc(map,SUB2,1,type);

    /* A nested file must also agree with the owner in the extent index. */
    sfs_test_extent(tree+16u,50u,1u,0u,0x80000007u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_subdirs==1u && !f.sfs_subfiles && f.sfs_data_conflict==1u &&
           f.sfs_conflict_path==1u && !f.sfs_full_path &&
           strstr(f.sfs_data_problem,"another object's extent chain"));
    sfs_test_extent(tree+16u,50u,1u,0u,0x80000005u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);

    /* A complete long path is emitted as bounded, contiguous chunks;
     * reinserting an unsafe separator must not invent a path. */
    unsigned char *leafname=two+24u+name;
    memset(leafname,'x',95u);leafname[95]=leafname[96]=0;
    sfs_seal(two,0x4f424a43u,SUB2,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_subfiles==1u && f.sfs_long_head==1u && f.sfs_long_tail==1u && !f.sfs_path_unknown);
    leafname[1]='/';sfs_seal(two,0x4f424a43u,SUB2,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_subfiles==1u && f.sfs_path_unknown==1u && !f.sfs_long_head);

    /* Conservative case folding also hides paths through an ambiguous
     * parent instead of granting either directory the ambiguous name. */
    memset(leafname,0,97u);memcpy(leafname,"Leaf.bin",9u);
    sfs_seal(two,0x4f424a43u,SUB2,type);
    memcpy(root_dir+24u+name,"tWO",4u);sfs_seal(root_dir,0x4f424a43u,TOP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_subfiles==1u && f.sfs_path_unknown==1u && !f.sfs_full_path);

    memcpy(root_dir,saved[0],BS);memcpy(node,saved[1],BS);
    memcpy(map,saved[2],BS);memcpy(tree,saved[3],BS);
    memset(one,0,4u*BS);
}

static void verify_sfs_survey_links(uint32_t type,Fixture clean) {
    enum { OBJ=3, HASH=4, TX=5, INDEX=6, BITMAP=8, TOP=9, DETACHED=10, ALT=11 };
    const unsigned name=type==0x53465302u?27u:25u;
    unsigned char *obj=fs(SECOND,OBJ),*dir=fs(SECOND,TOP),*hash=fs(SECOND,HASH),
        *node=fs(SECOND,INDEX),*map=fs(SECOND,BITMAP),*detached=fs(SECOND,DETACHED);
    memset(fs(SECOND,0),0,BS);memset(fs(SECOND,NB-1u),0,BS);
    put(obj,9,HASH);put(obj,10,TOP);sfs_seal(obj,0x4f424a43u,OBJ,type);
    put(dir,3,1u);
    put(dir+24,1,2u);memcpy(dir+24+name,"One",4u);
    const unsigned second=24u+((name+6u)&~1u);
    put(dir+second,1,3u);memcpy(dir+second+name,"Two",4u);
    sfs_seal(dir,0x4f424a43u,TOP,type);
    put(node,3,1u);put(node,4,1u);put(node,5,OBJ);
    put(node+30,0,TOP);put(node+30,1,3u);node[39]=9u;
    put(node+40,0,TOP);node[49]=9u;
    sfs_seal(node,0x4e444320u,INDEX,type);
    put(hash,3,1u);put(hash,13,2u);sfs_seal(hash,0x48544142u,HASH,type);
    map[12]&=(unsigned char)~(128u>>HASH);
    map[13]&=(unsigned char)~(128u>>(TOP%8u));
    sfs_seal(map,0x42544d50u,BITMAP,type);
    /* A detached, checksum-valid directory may be left behind by a quick
     * format. It is not linked by the index and is free in the bitmap. */
    memcpy(detached,dir,BS);sfs_seal(detached,0x4f424a43u,DETACHED,type);

    Fixture f=clean;
    const DollyVetReport r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.sfs_linked==1u &&
           f.sfs_link_block==OBJ && !f.sfs_link_problem[0] && !f.forbidden_reads);
    DollyVetRootChecksumPlan plan;
    f=clean;assert(!plan_sfs(&f,type,&plan));
    unsigned char map_backup[BS];
    memcpy(map_backup,map,BS);
    verify_sfs_survey_admin(type,clean,dir);
    memcpy(map,map_backup,BS);
    verify_sfs_survey_subdirs(type,clean,dir,second);

    /* A pointer to a coherent but freed container must not corroborate. */
    map[13]|=(unsigned char)(128u>>(TOP%8u));sfs_seal(map,0x42544d50u,BITMAP,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"marks linked metadata as free"));
    map[13]&=(unsigned char)~(128u>>(TOP%8u));sfs_seal(map,0x42544d50u,BITMAP,type);

    /* A hash chain cannot loop or silently refer to a recycled ID. */
    put(node+40,1,2u);sfs_seal(node,0x4e444320u,INDEX,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"duplicate or unrelated hash entry"));
    put(node+40,1,0u);
    put(node+40,0,DETACHED);sfs_seal(node,0x4e444320u,INDEX,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"directory and object index disagree"));
    put(node+40,0,TOP);node[49]=10u;sfs_seal(node,0x4e444320u,INDEX,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"object index and hash table disagree"));
    node[49]=9u;sfs_seal(node,0x4e444320u,INDEX,type);

    put(obj,9,TOP);sfs_seal(obj,0x4f424a43u,OBJ,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"overlapping or out-of-range"));
    put(obj,9,HASH);sfs_seal(obj,0x4f424a43u,OBJ,type);

    memcpy(fs(SECOND,ALT),obj,BS);sfs_seal(fs(SECOND,ALT),0x4f424a43u,ALT,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"competing"));
    memset(fs(SECOND,ALT),0,BS);

    enum { JR1=111, JR2=112 };
    sfs_seal(fs(SECOND,JR1),0x54525354u,JR1,type);
    sfs_seal(fs(SECOND,JR2),0x54525354u,JR2,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && f.sfs_detached_journal==1u && !f.sfs_link_problem[0] &&
           !f.forbidden_reads);
    f=clean;assert(!plan_sfs(&f,type,&plan));

    sfs_test_alloc(map,JR2,1,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_detached_journal &&
           strstr(f.sfs_link_problem,"TRST outside the clean marker is allocated"));
    sfs_test_alloc(map,JR2,0,type);
    sfs_seal(fs(SECOND,JR2),0x54524641u,JR2,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_detached_journal && strstr(f.sfs_link_problem,"unresolved TRFA"));
    sfs_seal(fs(SECOND,JR2),0x54525354u,JR2,type);

    for(unsigned dirty=0;dirty<2u;++dirty) {
        sfs_seal(fs(SECOND,TX),dirty?0x54524641u:0x54525354u,TX,type);
        f=clean;run_with(&f,choose);
        assert(!f.sfs_linked && !f.sfs_detached_journal &&
               strstr(f.sfs_link_problem,"pending or stored transaction at the anchored marker"));
    }
    sfs_seal(fs(SECOND,TX),0x54524f4bu,TX,type);
    fs(SECOND,TX)[4]^=1u;
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_detached_journal && strstr(f.sfs_link_problem,"no clean transaction marker"));
    fs(SECOND,TX)[4]^=1u;
    fs(SECOND,TX)[15]=1u;sfs_seal(fs(SECOND,TX),0x54524f4bu,TX,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_detached_journal && strstr(f.sfs_link_problem,"unrecognized journal data"));
    fs(SECOND,TX)[15]=0;sfs_seal(fs(SECOND,TX),0x54524f4bu,TX,type);

    /* Exceed the stored-address budget without overwriting linked metadata. */
    for(unsigned b=65u;b<97u;++b)sfs_seal(fs(SECOND,b),0x54525354u,b,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && !f.sfs_detached_journal && strstr(f.sfs_link_problem,"too many TRST"));
    memset(fs(SECOND,65),0,32u*BS);
    memset(fs(SECOND,JR1),0,2u*BS);

    f=clean;f.bad_block=SECOND+31u;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"survey incomplete") && !f.forbidden_reads);
    f=clean;f.cancel_after=(NB+6u)*BS;
    assert(run_with(&f,choose).outcome==DOLLY_VET_STOPPED && !f.sfs_linked && !f.forbidden_reads);
    verify_sfs_survey_data(type,clean,dir,second);

    /* Move object 3 to ID 50, a second directory block and the first
     * slot of a second NDC leaf. The first-ID leaf remains legitimate. */
    enum { SECOND_DIR=12, INDEX_ROOT=13, SECOND_LEAF=14 };
    unsigned char *tail=fs(SECOND,SECOND_DIR),*parent=fs(SECOND,INDEX_ROOT),
        *leaf=fs(SECOND,SECOND_LEAF);
    memcpy(tail+24,dir+second,BS-second);memset(dir+second,0,BS-second);
    put(dir,4,SECOND_DIR);sfs_seal(dir,0x4f424a43u,TOP,type);
    put(tail,3,1u);put(tail,5,TOP);put(tail+24,1,50u);
    sfs_seal(tail,0x4f424a43u,SECOND_DIR,type);
    put(parent,3,1u);put(parent,4,49u);
    put(parent,5,INDEX*16u+1u);put(parent,6,SECOND_LEAF*16u);
    sfs_seal(parent,0x4e444320u,INDEX_ROOT,type);
    put(leaf,3,50u);put(leaf,4,1u);put(leaf,5,SECOND_DIR);leaf[29]=9u;
    sfs_seal(leaf,0x4e444320u,SECOND_LEAF,type);
    put(node+30,1,50u);memset(node+40,0,10u);sfs_seal(node,0x4e444320u,INDEX,type);
    for(unsigned b=SECOND_DIR;b<=SECOND_LEAF;++b)
        map[12u+b/8u]&=(unsigned char)~(128u>>(b%8u));
    sfs_seal(map,0x42544d50u,BITMAP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && f.sfs_wide_links==1u && !f.sfs_link_problem[0] && !f.forbidden_reads);

    enum { OUTER=15 };
    unsigned char *outer=fs(SECOND,OUTER);
    put(outer,3,1u);put(outer,4,49u*123u);put(outer,5,INDEX_ROOT*16u);
    sfs_seal(outer,0x4e444320u,OUTER,type);
    map[13]&=(unsigned char)~(128u>>(OUTER%8u));sfs_seal(map,0x42544d50u,BITMAP,type);
    f=clean;run_with(&f,choose);
    assert(f.sfs_linked==1u && !f.sfs_link_problem[0] && !f.forbidden_reads);
    map[13]|=(unsigned char)(128u>>(OUTER%8u));sfs_seal(map,0x42544d50u,BITMAP,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"marks linked metadata as free"));
    memset(outer,0,BS);

    put(tail,5,0);sfs_seal(tail,0x4f424a43u,SECOND_DIR,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"conflicting top-level directory chain"));
    put(tail,5,TOP);put(tail,4,TOP);sfs_seal(tail,0x4f424a43u,SECOND_DIR,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"overlapping or out-of-range"));
    put(tail,4,0);sfs_seal(tail,0x4f424a43u,SECOND_DIR,type);

    put(parent,6,0);sfs_seal(parent,0x4e444320u,INDEX_ROOT,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"directory and object index disagree"));
    put(parent,6,INDEX*16u);sfs_seal(parent,0x4e444320u,INDEX_ROOT,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"repeated object index block"));
    put(parent,6,SECOND_LEAF*16u);sfs_seal(parent,0x4e444320u,INDEX_ROOT,type);

    memcpy(fs(SECOND,ALT),node,BS);sfs_seal(fs(SECOND,ALT),0x4e444320u,ALT,type);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"competing or conflicting object index anchors"));
    memset(fs(SECOND,ALT),0,BS);
    put(parent,5,0);sfs_seal(parent,0x4e444320u,INDEX_ROOT,type);
    memset(node,0,BS);
    f=clean;run_with(&f,choose);
    assert(!f.sfs_linked && strstr(f.sfs_link_problem,"no root object branch"));
}


static void sfs_live_fixture(uint32_t type) {
    enum { MAP=34, DIR_BLOCK=9, INDEX=6, OBJ=3, TREE=17 };
    const int sfs2=type==0x53465302u;
    unsigned char *root=fs(SECOND,0),*end=fs(SECOND,NB-1u),*obj=fs(SECOND,OBJ);
    unsigned char *map=fs(SECOND,MAP),*dir=fs(SECOND,DIR_BLOCK),*node=fs(SECOND,INDEX);
    unsigned char *hash=fs(SECOND,4),*admin=fs(SECOND,2),*tree=fs(SECOND,TREE);
    put(root,24,MAP);
    put(end,24,MAP);
    sfs_seal(root,type,0,type);sfs_seal(end,type,NB-1u,type);
    memset(fs(SECOND,8),0,BS);
    put(obj,9,4);put(obj,10,DIR_BLOCK);put(obj,121,NB-38u);
    sfs_seal(obj,0x4f424a43u,OBJ,type);
    admin[20]=2u;put(admin,6,2u);
    const unsigned refs[]={2,3,4,5,6,DIR_BLOCK,TREE};
    uint32_t slots=0;
    for(unsigned i=0;i<sizeof(refs)/sizeof(*refs);++i)slots|=0x80000000u>>(refs[i]-2u);
    put(admin,7,slots);
    sfs_seal(admin,0x41444d43u,2u,type);
    put(hash,3,1u);put(hash,13,2u);
    sfs_seal(hash,0x48544142u,4,type);
    put(dir,3,1);put(dir+24,1,2);put(dir+24,3,40);
    if(sfs2)dir[44]=4u;else put(dir+24,4,1024);
    memcpy(dir+(sfs2?51u:49u),"Live.bin",9);
    sfs_seal(dir,0x4f424a43u,DIR_BLOCK,type);
    put(node,3,1);put(node,4,1);put(node+20,0,OBJ);put(node+30,0,DIR_BLOCK);
    node[39]=9u;sfs_seal(node,0x4e444320u,INDEX,type);
    tree[13]=1;tree[14]=1;tree[15]=sfs2?16u:14u;
    sfs_test_extent(tree+16u,40u,2u,0,0,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    memset(map+12,255,NB/8u);
    for(unsigned n=0;n<NB;++n)
        if(n<=MAP || n==40u || n==41u || n==NB-1u)
            map[12u+n/8u]&=(unsigned char)~(128u>>(n%8u));
    sfs_seal(map,0x42544d50u,MAP,type);
}


static const char *proof_plan_and_stage(DollyBlockSource *source,const DollyVetLayout *l,
    uint64_t from,uint64_t to,uint64_t bytes,const DollyVetHooks *hooks,DollyBlockSource **view,
    DollySfsResizeReport *report,unsigned *moves) {
    DollySfsShrinkStamp stamp;
    *view=NULL;
    const char *why=dolly_sfs_plan_census_shrink(source,l,from,to,bytes,hooks,&stamp,report,moves);
    return why?why:dolly_sfs_stage_census_shrink(source,l,from,to,bytes,hooks,&stamp,view,report,moves);
}

/* Run the stock SFS module entry point on the very same fixtures used for
 * the independent projection tests, including a changed source and readback. */
const DollyPluginHost *dolly_plugin_host;
int dolly_plugin_host_compatible(const DollyPluginHost *services) {
    return services && services->size==sizeof(*services);
}
const char *dolly_sfs_plugin_entry(const DollyPluginHost *,const DollyPluginRequest *,DollyPluginResult *);

typedef struct SfsPluginImage { unsigned char *data; size_t length; } SfsPluginImage;
static DollyBlockReadResult sfs_plugin_read(void *context,uint64_t offset,void *dst,size_t bytes) {
    SfsPluginImage *image=context;
    assert(offset<=image->length && bytes<=image->length-offset);
    memcpy(dst,image->data+(size_t)offset,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static int sfs_plugin_finding(void *context,const char *label,const char *message) {
    unsigned *moves=context;
    assert(*message);
    if(!strcmp(label,"SFS block relocation"))++*moves;
    return 1;
}
static void verify_sfs_relocation_plugin(uint32_t type) {
    const DollyPluginHost host={.size=sizeof(host)};
    const uint64_t target_bytes=121u*BS,from=SECOND*BS,to=4096u;
    SfsPluginImage flat={fs(SECOND,0),NB*BS};
    static unsigned char written[(121u+10u)*BS];
    SfsPluginImage target={written,sizeof(written)};
    DollyBlockSource *input=NULL,*readback=NULL;
    assert(dolly_block_open_backend(flat.length,sfs_plugin_read,close_noop,&flat,&input)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(target.length,sfs_plugin_read,close_noop,&target,&readback)==DOLLY_BLOCK_OK);
    memset(written,0xcd,sizeof(written));
    unsigned seen=0;
    DollyPluginRequest r={.operation=DOLLY_PLUGIN_SHRINK_SLOT,.phase=DOLLY_PLUGIN_PLAN,
        .source=input,.length=flat.length,.target_length=target_bytes,.source_disk_start=from,
        .target_disk_start=to,.source_sector_bytes=BS,.target_sector_bytes=BS,
        .source_rdb={.heads=1u},.target_rdb={.heads=1u},.block_bytes=BS,.reserved=2u,
        .dos_type=type,.finding=sfs_plugin_finding,.context=&seen};
    DollyPluginResult plan,stage;
    assert(!dolly_sfs_plugin_entry(&host,&r,&plan) && plan.plan && !plan.write_ready && !plan.view);
    r.plan=plan.plan;
    r.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_sfs_plugin_entry(&host,&r,NULL));
    r.plan=NULL;
    r.phase=DOLLY_PLUGIN_PLAN;
    r.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    assert(!dolly_sfs_plugin_entry(&host,&r,&plan) && plan.plan && plan.write_ready &&
           plan.write_requirements==(DOLLY_PLUGIN_REQUIRE_READBACK|DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK) &&
           !plan.view && seen==1u);
    r.plan=plan.plan;
    r.phase=DOLLY_PLUGIN_STAGE;
    r.recovery_choice=0;
    assert(dolly_sfs_plugin_entry(&host,&r,&stage) && !stage.view);
    r.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    fs(SECOND,120)[400]^=1u;
    assert(dolly_sfs_plugin_entry(&host,&r,&stage) && !stage.view);
    fs(SECOND,120)[400]^=1u;
    ++r.target_disk_start;
    assert(dolly_sfs_plugin_entry(&host,&r,&stage) && !stage.view);
    --r.target_disk_start;
    assert(!dolly_sfs_plugin_entry(&host,&r,&stage) && stage.view);
    assert(dolly_block_read(stage.view,0,written+to,target_bytes).bytes_read==target_bytes);
    assert(!memcmp(written+to+35u*BS,fs(SECOND,120),BS));
    assert(!memcmp(written+to+40u*BS,fs(SECOND,40),BS));
    assert(written[to-1u]==0xcdu && written[to+target_bytes]==0xcdu);
    r.phase=DOLLY_PLUGIN_VERIFY;
    r.source=readback;
    r.start=to;
    r.length=target_bytes;
    assert(!dolly_sfs_plugin_entry(&host,&r,NULL));
    written[to+35u*BS+400u]^=1u;
    assert(dolly_sfs_plugin_entry(&host,&r,NULL));
    written[to+35u*BS+400u]^=1u;
    dolly_block_close(stage.view);
    r.phase=DOLLY_PLUGIN_RELEASE;
    assert(!dolly_sfs_plugin_entry(&host,&r,NULL));
    dolly_block_close(input);
    dolly_block_close(readback);
}

static void verify_sfs_census(Fixture clean,uint32_t type) {
    enum { MAP=34, DIR_BLOCK=9, TREE=17 };
    DollySfsLiveCensus c={0};
    const DollyVetLayout l={SECOND*BS,NB*BS,BS,2u,type};
    const int sfs2=type==0x53465302u;
    unsigned char *map=fs(SECOND,MAP),*dir=fs(SECOND,DIR_BLOCK);
    unsigned char *tree=fs(SECOND,TREE),*root_obj=fs(SECOND,3),*admin=fs(SECOND,2);
    DollyBlockSource *source=NULL;
    Fixture f=clean;
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    /* Two pieces in a chain: one has room below the hypothetical cutoff;
     * its successor is outside the cutoff and must be represented exactly. */
    tree[13]=2;
    sfs_test_extent(tree+16u,40u,1u,120u,0,sfs2);
    sfs_test_extent(tree+(sfs2?32u:30u),120u,1u,0,40u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    map[12u+41u/8u]|=128u>>(41u%8u);
    map[12u+120u/8u]&=(unsigned char)~(128u>>(120u%8u));
    sfs_seal(map,0x42544d50u,MAP,type);
    memcpy(original,data,sizeof(data));
    assert(!dolly_sfs_live_census(source,&l,l.start,&hooks,&c));
    assert(c.extent_count==2u && c.files==1u && c.fixed_count==2u &&
           c.fixed[0].first==0u && c.fixed[0].blocks==35u &&
           c.fixed[1].first==NB-1u && c.fixed[1].blocks==1u &&
           c.root_object==3u && c.extent_tree==TREE && c.bitmap==MAP && c.bitmap_pages==1u);
    assert(c.extents[0].first==40u && c.extents[0].blocks==1u && c.extents[0].next==120u &&
           c.extents[0].previous==0u);
    assert(c.extents[1].first==120u && c.extents[1].previous==40u &&
           c.extents[1].owner==2u && c.extents[1].object_block==DIR_BLOCK &&
           c.extents[1].object_offset==24u && c.extents[1].head==40u &&
           c.extents[1].extent_offset==(sfs2?32u:30u));
    assert(!memcmp(original,data,sizeof(data)) && !f.forbidden_reads);
    dolly_sfs_live_census_free(&c);
    /* Existing first extent remains; the only fitting target placement
     * is in the known free prefix before it. Recheck payload bytes and
     * both chain directions on a staged view with a different geometry. */
    memset(fs(SECOND,40),0xa4,BS);
    memset(fs(SECOND,120),0xce,BS);
    memcpy(original,data,sizeof(data));
    verify_sfs_relocation_plugin(type);
    assert(!memcmp(original,data,sizeof(data)));
    DollyBlockSource *smaller=NULL;
    DollySfsResizeReport report={0};
    unsigned moved=99;
    const uint64_t target=121u*BS,dest_geometry=4096u;
    const char *why=proof_plan_and_stage(source,&l,l.start,dest_geometry,target,
                                         &hooks,&smaller,&report,&moved);
    if(why)fprintf(stderr,"SFS host proof failed: %s\n",why);
    assert(!why);
    assert(smaller && moved==1u && dolly_block_size(smaller)==target &&
           report.destination_bitmap_block==MAP);
    DollyVetLayout small={0,target,BS,2u,type};
    assert(!dolly_sfs_live_census(smaller,&small,dest_geometry,NULL,&c));
    assert(c.extent_count==2u && c.extents[0].first==35u && c.extents[0].previous==40u &&
           c.extents[1].first==40u && c.extents[1].next==35u && c.extents[1].head==40u);
    unsigned char payload[BS];
    assert(dolly_block_read(smaller,35u*BS,payload,BS).status==DOLLY_BLOCK_OK &&
           !memcmp(payload,fs(SECOND,120),BS));
    assert(dolly_block_read(smaller,40u*BS,payload,BS).status==DOLLY_BLOCK_OK &&
           !memcmp(payload,fs(SECOND,40),BS));
    dolly_sfs_live_census_free(&c);
    dolly_block_close(smaller);smaller=NULL;
    assert(!memcmp(original,data,sizeof(data)));
    DollySfsShrinkStamp plan_id;
    assert(!dolly_sfs_plan_census_shrink(source,&l,l.start,dest_geometry,target,
                                         &hooks,&plan_id,&report,&moved));
    /* Mutate data, not the audited metadata. A graph-only fingerprint
     * would silently accept a changed confirmed source. */
    fs(SECOND,120)[400]^=1u;
    why=dolly_sfs_stage_census_shrink(source,&l,l.start,dest_geometry,target,
                                      &hooks,&plan_id,&smaller,&report,&moved);
    assert(why && strstr(why,"plan changed") && !smaller && !moved);
    fs(SECOND,120)[400]^=1u;
    why=dolly_sfs_stage_census_shrink(source,&l,l.start,dest_geometry+BS,target,
                                      &hooks,&plan_id,&smaller,&report,&moved);
    assert(why && strstr(why,"plan changed") && !smaller && !moved);
    assert(!memcmp(original,data,sizeof(data)));
    assert(strstr(proof_plan_and_stage(source,&l,l.start,dest_geometry,35u*BS,
                            &hooks,&smaller,&report,&moved),"Fixed SFS") && !smaller && !moved);
    assert(strstr(proof_plan_and_stage(source,&l,l.start,dest_geometry,36u*BS,
                            &hooks,&smaller,&report,&moved),"free space") && !smaller && !moved);
    assert(!proof_plan_and_stage(source,&l,l.start,dest_geometry,125u*BS,
                              &hooks,&smaller,&report,&moved) && smaller && !moved);
    dolly_block_close(smaller);smaller=NULL;
    assert(!memcmp(original,data,sizeof(data)));

    /* Now the tail extent heads the file, with an explicit owner marker.
     * The relocated staged view must rewrite the OBJC record itself. */
    put(dir+24u,3,120u);sfs_seal(dir,0x4f424a43u,DIR_BLOCK,type);
    sfs_test_extent(tree+16u,40u,1u,0,120u,sfs2);
    sfs_test_extent(tree+(sfs2?32u:30u),120u,1u,40u,UINT32_C(0x80000002),sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    assert(!proof_plan_and_stage(source,&l,l.start,dest_geometry,target,
                                        &hooks,&smaller,&report,&moved) && moved==1u);
    assert(!dolly_sfs_live_census(smaller,&small,dest_geometry,NULL,&c));
    assert(c.extents[0].first==35u && c.extents[0].head==35u && c.extents[0].next==40u &&
           c.extents[0].previous==UINT32_C(0x80000002) && c.extents[1].previous==35u);
    dolly_sfs_live_census_free(&c);
    dolly_block_close(smaller);
    memcpy(data,original,sizeof(data));
    /* Two separate one-block holes exist, but the moved extent has
     * length two and the conservative adapter never splits it. */
    sfs_test_extent(tree+16u,36u,1u,120u,0,sfs2);
    sfs_test_extent(tree+(sfs2?32u:30u),120u,2u,0,36u,sfs2);
    sfs_seal(tree,0x424e4443u,TREE,type);
    put(dir+24u,3,36u);
    if(sfs2)dir[44]=6u;else put(dir+24u,4,1536u);
    sfs_seal(dir,0x4f424a43u,DIR_BLOCK,type);
    map[12u+40u/8u]|=128u>>(40u%8u);
    map[12u+36u/8u]&=(unsigned char)~(128u>>(36u%8u));
    map[12u+121u/8u]&=(unsigned char)~(128u>>(121u%8u));
    sfs_seal(map,0x42544d50u,MAP,type);
    put(root_obj,121,NB-39u);sfs_seal(root_obj,0x4f424a43u,3u,type);
    smaller=NULL;
    why=proof_plan_and_stage(source,&l,l.start,dest_geometry,39u*BS,
                                     &hooks,&smaller,&report,&moved);
    assert(why && strstr(why,"No contiguous") && !smaller && !moved);
    memcpy(data,original,sizeof(data));
    f=clean;f.stop_in_sfs_live=1;
    assert(dolly_sfs_live_census(source,&l,l.start,&hooks,&c) && !c.fixed && !c.extents);
    f=clean;
    /* Incomplete allocation, with unchanged free counter: one live bit
     * is advertised free while another allocation has no known owner. */
    map[12u+120u/8u]|=128u>>(120u%8u);
    map[12u+80u/8u]&=(unsigned char)~(128u>>(80u%8u));
    sfs_seal(map,0x42544d50u,MAP,type);
    assert(dolly_sfs_live_census(source,&l,l.start,&hooks,&c) && !c.fixed && !c.extents);
    memcpy(data,original,sizeof(data));
    /* Even an allocation inside a legitimately reserved ADMC region
     * cannot invent an owner for an unknown active slot. */
    put(admin,7,word(admin,7)|1u);sfs_seal(admin,0x41444d43u,2u,type);
    assert(strstr(dolly_sfs_live_census(source,&l,l.start,&hooks,&c),"slot"));
    memcpy(data,original,sizeof(data));
    put(root_obj,120,1u);sfs_seal(root_obj,0x4f424a43u,3u,type);
    assert(strstr(dolly_sfs_live_census(source,&l,l.start,&hooks,&c),"recycle"));
    memcpy(data,original,sizeof(data));
    tree[14]=0;tree[15]=8;sfs_seal(tree,0x424e4443u,TREE,type);
    assert(strstr(dolly_sfs_live_census(source,&l,l.start,&hooks,&c),"BNDC"));
    memcpy(data,original,sizeof(data));
    put(dir+24u,3,121u);sfs_seal(dir,0x4f424a43u,DIR_BLOCK,type);
    assert(dolly_sfs_live_census(source,&l,l.start,&hooks,&c) && !c.fixed && !c.extents);
    memcpy(data,original,sizeof(data));
    /* Leave this helper's caller with its original single-extent fixture. */
    tree[13]=1;
    sfs_test_extent(tree+16u,40u,2u,0,0,sfs2);
    memset(tree+(sfs2?32u:30u),0,sfs2?16u:14u);
    sfs_seal(tree,0x424e4443u,TREE,type);
    map[12u+41u/8u]&=(unsigned char)~(128u>>(41u%8u));
    map[12u+120u/8u]|=128u>>(120u%8u);
    sfs_seal(map,0x42544d50u,MAP,type);
    dolly_block_close(source);
}

static int preview_finding(void *context,const char *label,const char *text) {
    unsigned *count=context;
    ++*count;
    assert(strstr(label,"read-only preview") && strstr(text,"1 whole extents to move") &&
           strstr(text,"No write"));
    return 1;
}
static int preview_reject(void *context,const char *label,const char *text) {
    (void)context;(void)label;(void)text;return 0;
}
static void verify_sfs_preview_request(DollyBlockSource *source,const DollyVetLayout *l) {
    unsigned count=0;
    DollyPluginRequest q={.operation=DOLLY_PLUGIN_PREVIEW_SLOT,.phase=DOLLY_PLUGIN_PREVIEW,
        .source=source,.start=l->start,.length=l->length,.target_length=121u*BS,
        .source_disk_start=l->start,.target_disk_start=0u,
        .source_sector_bytes=512,.target_sector_bytes=512,.block_bytes=512,
        .reserved=l->reserved,.dos_type=l->dos_type,.context=&count,.finding=preview_finding};
    DollyPluginResult p={0};
    assert(!dolly_sfs_relocation_preview_request(&q,&p) && count==1u && p.blocks==121u &&
           p.ranges==1u && p.allocated && p.block_bytes==512u && !p.write_ready &&
           !p.write_requirements && !p.fingerprint && !p.view && !p.plan);
    for(unsigned phase=0;phase<=DOLLY_PLUGIN_PLAN_RECOVERY;++phase) {
        if(phase==DOLLY_PLUGIN_PREVIEW)continue;
        q.phase=phase;p.write_ready=1;
        assert(dolly_sfs_relocation_preview_request(&q,&p) && !p.write_ready &&
               !p.view && !p.plan && count==1u);
    }
    q.phase=DOLLY_PLUGIN_PREVIEW;
    q.operation=DOLLY_PLUGIN_SHRINK_SLOT;
    assert(dolly_sfs_relocation_preview_request(&q,&p) && count==1u);
    q.operation=DOLLY_PLUGIN_PREVIEW_SLOT;q.source_rdb.preallocated_blocks=1u;
    assert(dolly_sfs_relocation_preview_request(&q,&p) && count==1u);
    q.source_rdb.preallocated_blocks=0;
    q.finding=preview_reject;
    assert(dolly_sfs_relocation_preview_request(&q,&p) && !p.blocks &&
           !p.write_ready && !p.view && !p.plan);
}

static void verify_sfs_branched_shrink(Fixture clean,uint32_t type,int deeper) {
    enum { MAP=34, DIR_BLOCK=9, TREE=17, LEFT=18, RIGHT=19, LEFT_BRANCH=20, RIGHT_BRANCH=21 };
    const int sfs2=type==0x53465302u;
    unsigned char *map=fs(SECOND,MAP),*dir=fs(SECOND,DIR_BLOCK);
    unsigned char *tree=fs(SECOND,TREE),*left=fs(SECOND,LEFT),*right=fs(SECOND,RIGHT);
    unsigned char *admin=fs(SECOND,2);
    memcpy(original,data,sizeof(data));
    put(admin,7,word(admin,7)|(UINT32_C(0x80000000)>>(LEFT-2u))|
                             (UINT32_C(0x80000000)>>(RIGHT-2u)));
    sfs_seal(admin,0x41444d43u,2u,type);
    memset(tree+12,0,BS-12u);
    tree[13]=2;tree[15]=8;
    put(tree+16u,1,LEFT);put(tree+24u,0,120u);put(tree+24u,1,RIGHT);
    sfs_seal(tree,0x424e4443u,TREE,type);
    left[12]=right[12]=0;left[13]=right[13]=1;
    left[14]=right[14]=1;left[15]=right[15]=sfs2?16u:14u;
    sfs_test_extent(left+16u,40u,1u,0,120u,sfs2);
    sfs_test_extent(right+16u,120u,1u,40u,UINT32_C(0x80000002),sfs2);
    sfs_seal(left,0x424e4443u,LEFT,type);sfs_seal(right,0x424e4443u,RIGHT,type);
    if(deeper) {
        put(admin,7,word(admin,7)|(UINT32_C(0x80000000)>>(LEFT_BRANCH-2u))|
                                (UINT32_C(0x80000000)>>(RIGHT_BRANCH-2u)));
        sfs_seal(admin,0x41444d43u,2u,type);
        for(unsigned j=0;j<2u;++j) {
            const unsigned block=j?RIGHT_BRANCH:LEFT_BRANCH;
            unsigned char *branch=fs(SECOND,block);
            memset(branch,0,BS);
            branch[13]=1;branch[15]=8;
            put(branch+16u,0,j?120u:0u);
            put(branch+16u,1,j?RIGHT:LEFT);
            sfs_seal(branch,0x424e4443u,block,type);
            put(tree+16u+8u*j,1,block);
        }
        sfs_seal(tree,0x424e4443u,TREE,type);
    }
    put(dir+24u,3,120u);sfs_seal(dir,0x4f424a43u,DIR_BLOCK,type);
    map[12u+41u/8u]|=128u>>(41u%8u);
    map[12u+120u/8u]&=(unsigned char)~(128u>>(120u%8u));
    sfs_seal(map,0x42544d50u,MAP,type);
    memset(fs(SECOND,40),0xa4,BS);memset(fs(SECOND,120),0xce,BS);
    unsigned char *snapshot=malloc(sizeof(data));assert(snapshot);
    memcpy(snapshot,data,sizeof(data));
    DollyBlockSource *source=NULL,*smaller=NULL;
    Fixture f=clean;
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    const DollyVetLayout l={SECOND*BS,NB*BS,BS,2u,type},small={0,121u*BS,BS,2u,type};
    DollySfsLiveCensus c={0};
    assert(!dolly_sfs_live_census(source,&l,l.start,&hooks,&c));
    assert(c.branched==(deeper?3u:1u) && c.leaf_count==2u && c.leaves[0].block==LEFT && c.leaves[1].block==RIGHT &&
           c.leaves[1].pivot==120u && c.extent_count==2u && c.extents[0].extent_block==LEFT &&
           c.extents[1].extent_block==RIGHT);
    dolly_sfs_live_census_free(&c);
    DollySfsResizeReport report={0};
    unsigned moved=99;
    const char *why=proof_plan_and_stage(source,&l,l.start,0,small.length,&hooks,&smaller,&report,&moved);
    if(why)fprintf(stderr,"SFS branch proof failed: %s\n",why);
    assert(!why && smaller && moved==1u && !f.forbidden_reads);
    assert(!dolly_sfs_live_census(smaller,&small,0,NULL,&c));
    assert(c.branched==(deeper?3u:1u) && c.leaf_count==2u && c.leaves[0].count==1u && c.leaves[1].count==1u &&
           c.leaves[0].block==LEFT && c.leaves[1].block==RIGHT &&
           c.leaves[0].pivot==0u && c.leaves[1].pivot==40u);
    /* Translation swaps the leaves which hold each logical segment. */
    assert(c.extents[0].first==35u && c.extents[0].extent_block==LEFT && c.extents[0].head==35u &&
           c.extents[0].previous==UINT32_C(0x80000002) && c.extents[0].next==40u &&
           c.extents[1].first==40u && c.extents[1].extent_block==RIGHT &&
           c.extents[1].previous==35u && c.extents[1].head==35u);
    unsigned char sector[BS];
    assert(dolly_block_read(smaller,35u*BS,sector,BS).status==DOLLY_BLOCK_OK &&
           !memcmp(sector,fs(SECOND,120),BS));
    assert(dolly_block_read(smaller,40u*BS,sector,BS).status==DOLLY_BLOCK_OK &&
           !memcmp(sector,fs(SECOND,40),BS));
    dolly_sfs_live_census_free(&c);dolly_block_close(smaller);smaller=NULL;
    assert(!memcmp(data,snapshot,sizeof(data)));
    if(deeper)verify_sfs_relocation_plugin(type);
    verify_sfs_preview_request(source,&l);
    assert(!memcmp(data,snapshot,sizeof(data)));
    /* Checksum-correct but noncanonical pivot. The reviewed shape must
     * not guess whether this denotes stale metadata. */
    put(tree+24u,0,119u);sfs_seal(tree,0x424e4443u,TREE,type);
    why=proof_plan_and_stage(source,&l,l.start,0,small.length,&hooks,&smaller,&report,&moved);
    assert(why && strstr(why,"pivot") && !smaller && !moved);
    memcpy(data,snapshot,sizeof(data));
    if(deeper) {
        /* Self-reference with a valid checksum and otherwise canonical key. */
        unsigned char *branch=fs(SECOND,LEFT_BRANCH);
        put(branch+16u,1,LEFT_BRANCH);
        sfs_seal(branch,0x424e4443u,LEFT_BRANCH,type);
        assert(proof_plan_and_stage(source,&l,l.start,0,small.length,&hooks,&smaller,&report,&moved) &&
               !smaller && !moved);
        memcpy(data,original,sizeof(data));
        free(snapshot);dolly_block_close(source);
        return;
    }
    /* Bounded leaf-count exhaustion refuses before touching children. */
    tree[13]=DOLLY_SFS_CENSUS_LEAVES+1u;
    sfs_seal(tree,0x424e4443u,TREE,type);
    why=proof_plan_and_stage(source,&l,l.start,0,small.length,&hooks,&smaller,&report,&moved);
    assert(why && strstr(why,"bounded leaf count") && !smaller && !moved);
    memcpy(data,snapshot,sizeof(data));
    /* Unverified deeper tree. No compaction or freeing index pages. */
    left[14]=0;left[15]=8;sfs_seal(left,0x424e4443u,LEFT,type);
    why=proof_plan_and_stage(source,&l,l.start,0,small.length,&hooks,&smaller,&report,&moved);
    assert(why && strstr(why,"BNDC") && !smaller && !moved);
    memcpy(data,snapshot,sizeof(data));
    /* Two branches name the same leaf. Left-hand root pivot remains 0,
     * but the duplicate right pointer has no corroborating first key. */
    put(tree+24u,1,LEFT);sfs_seal(tree,0x424e4443u,TREE,type);
    assert(proof_plan_and_stage(source,&l,l.start,0,small.length,&hooks,&smaller,&report,&moved) &&
           !smaller && !moved);
    memcpy(data,original,sizeof(data));
    free(snapshot);dolly_block_close(source);
}

static void verify_sfs_live_branch_encoding(Fixture clean,uint32_t type) {
    enum { INDEX=6, LEAF=12, ALTERNATE=8*LEAF };
    unsigned char *root=fs(SECOND,INDEX),*leaf=fs(SECOND,LEAF),*other=fs(SECOND,ALTERNATE);
    unsigned char *admin=fs(SECOND,2);
    unsigned char saved_root[BS],saved_leaf[BS],saved_other[BS],saved_admin[BS];
    memcpy(saved_root,root,BS);memcpy(saved_leaf,leaf,BS);
    memcpy(saved_other,other,BS);memcpy(saved_admin,admin,BS);
    memcpy(leaf,root,BS);sfs_seal(leaf,0x4e444320u,LEAF,type);
    admin[29]|=32u; /* ADMC slot 10, for leaf block 12. */
    sfs_seal(admin,0x41444d43u,2,type);
    memset(root,0,BS);put(root,3,1u);put(root,4,49u);
    for(unsigned scale=2u;scale<=16u;scale*=8u) {
        put(root,5,LEAF*scale+1u);sfs_seal(root,0x4e444320u,INDEX,type);
        Fixture f=clean;
        assert(run_with(&f,choose).outcome==DOLLY_VET_CHECKED &&
               f.sfs_live_summary==1u && !f.forbidden_reads);
    }
    memcpy(other,leaf,BS);sfs_seal(other,0x4e444320u,ALTERNATE,type);
    Fixture f=clean;
    assert(run_with(&f,choose).outcome==DOLLY_VET_INCOMPLETE &&
           strstr(f.last_limit,"ambiguous SFS object index branch encoding") &&
           !f.sfs_live_summary && !f.forbidden_reads);
    memcpy(root,saved_root,BS);memcpy(leaf,saved_leaf,BS);
    memcpy(other,saved_other,BS);memcpy(admin,saved_admin,BS);
}

static int plan_sfs_bitmap(Fixture *f,const DollyVetLayout *layout,
                           DollyVetSfsBitmapCopyPlan *plan) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={f,poll,line};
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const int ok=dolly_vet_plan_sfs_bitmap_copy(source,layout,&hooks,plan);
    assert(!memcmp(original,data,sizeof(data)));
    dolly_block_close(source);
    if(!ok)assert(!plan->patches && !plan->count);
    return ok;
}

static void verify_sfs_bitmap_patches(Fixture clean,const DollyVetSfsBitmapCopyPlan *plan,
                                     const unsigned char *map,const unsigned char *obj) {
    unsigned char corrupt[2][BS];
    for(unsigned i=0;i<plan->count;++i) {
        const DollyVetRootChecksumPlan *p=&plan->patches[i];
        assert(p->offset==(uint64_t)(SECOND+(i?3u:34u))*BS);
        assert(!memcmp(data+p->offset,p->before,BS));
        assert(!memcmp(p->after,i?obj:map,BS));
        memcpy(corrupt[i],p->before,BS);memcpy(data+p->offset,p->after,BS);
    }
    assert(run_with(&clean,choose).outcome==DOLLY_VET_CHECKED && !clean.forbidden_reads);
    for(unsigned i=0;i<plan->count;++i)memcpy(data+plan->patches[i].offset,corrupt[i],BS);
}

static void verify_sfs_live_ownership(Fixture clean,uint32_t type) {
    const int sfs2=type==0x53465302u;
    unsigned char *map=fs(SECOND,34),*tree=fs(SECOND,17);
    unsigned char healthy_map[BS],healthy_obj[BS];
    memcpy(healthy_map,map,BS);memcpy(healthy_obj,fs(SECOND,3),BS);
    DollyVetLayout layout={SECOND*BS,NB*BS,BS,2u,type};
    DollyVetSfsBitmapCopyPlan plan={0};
    Fixture f=clean;
    assert(!plan_sfs_bitmap(&f,&layout,&plan));
    f=clean;
    assert(run_with(&f,choose).outcome==DOLLY_VET_CHECKED && f.sfs_live_summary==1u);
    assert(!f.sfs_live_missing && !f.sfs_live_unknown && !f.forbidden_reads);
    assert(!f.sfs_bitmap_preview[0] && !f.sfs_preview_withheld);
    unsigned char *node=fs(SECOND,6);
    put(node+40,0,UINT32_MAX); /* native quick-format: no live object 3 */
    sfs_seal(node,0x4e444320u,6,type);
    f=clean;
    assert(run_with(&f,choose).outcome==DOLLY_VET_CHECKED && f.sfs_live_summary==1u);
    put(node+40,0,10u); /* an actual dangling pointer is not ignored */
    sfs_seal(node,0x4e444320u,6,type);
    f=clean;
    assert(run_with(&f,choose).outcome==DOLLY_VET_INCOMPLETE &&
           strstr(f.last_limit,"unvisited entry") && !f.sfs_live_summary);
    put(node+40,0,0u);
    put(node+30,0,UINT32_MAX); /* the slot for live object 2 may not be unused */
    sfs_seal(node,0x4e444320u,6,type);
    f=clean;
    assert(run_with(&f,choose).outcome==DOLLY_VET_INCOMPLETE &&
           strstr(f.last_limit,"directory and object index disagree") && !f.sfs_live_summary);
    put(node+30,0,9u);
    sfs_seal(node,0x4e444320u,6,type);
    f=clean;f.stop_in_sfs_live=1;
    DollyVetReport r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end && !f.sfs_live_summary);
    map[12u+40u/8u]^=128u;
    map[12u+80u/8u]^=128u; /* identical free count, different owners */
    sfs_seal(map,0x42544d50u,34u,type);
    f=clean;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && r.issues==1u &&
           f.last_issue==40u && f.sfs_live_missing==1u && f.sfs_live_unknown==1u &&
           f.sfs_live_unknown_block==80u && f.sfs_live_summary==1u && !f.forbidden_reads);
    assert(f.sfs_preview_withheld==1u && !f.sfs_bitmap_preview[0] && !f.sfs_free_preview[0] &&
           !f.sfs_simulation_ok && !f.sfs_simulation_failed);
    f=clean;assert(!plan_sfs_bitmap(&f,&layout,&plan));
    map[12u+80u/8u]^=128u;sfs_seal(map,0x42544d50u,34u,type);
    f=clean;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==2u &&
           f.sfs_live_missing==1u && !f.sfs_live_unknown);
    assert(strstr(f.sfs_bitmap_preview,"blocks to mark used: 1; bitmap pages affected: 1"));
    assert(!strcmp(f.sfs_free_preview,"SFS free blocks: bitmap 91 -> 90; recorded 90 (keep count)."));
    assert(f.sfs_simulation_ok==1u && !f.sfs_simulation_failed);

    f=clean;f.sfs_simulation_changed=1;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end &&
           !f.sfs_simulation_ok && f.sfs_simulation_failed==1u && !f.forbidden_reads);
    f=clean;f.sfs_simulation_stop=1;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end &&
           !f.sfs_simulation_ok && !f.sfs_simulation_failed);
    f=clean;assert(plan_sfs_bitmap(&f,&layout,&plan) && plan.count==1u && !f.forbidden_reads);
    verify_sfs_bitmap_patches(clean,&plan,healthy_map,healthy_obj);
    dolly_vet_sfs_bitmap_copy_free(&plan);
    f=clean;f.sfs_simulation_changed=1;assert(!plan_sfs_bitmap(&f,&layout,&plan));
    f=clean;f.sfs_simulation_stop=1;assert(!plan_sfs_bitmap(&f,&layout,&plan));
    DollyVetLayout wrong=layout;wrong.start+=BS;
    f=clean;assert(!plan_sfs_bitmap(&f,&wrong,&plan));
    unsigned char *obj=fs(SECOND,3);
    put(obj,121,NB-37u);sfs_seal(obj,0x4f424a43u,3u,type);
    f=clean;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==1u &&
           !strcmp(f.sfs_free_preview,"SFS free blocks: bitmap 91 -> 90; recorded 91 (adjust count).") &&
           f.sfs_simulation_ok==1u && !f.sfs_simulation_failed);
    f=clean;assert(plan_sfs_bitmap(&f,&layout,&plan) && plan.count==2u && !f.forbidden_reads);
    verify_sfs_bitmap_patches(clean,&plan,healthy_map,healthy_obj);
    dolly_vet_sfs_bitmap_copy_free(&plan);
    map[12u+40u/8u]^=128u;sfs_seal(map,0x42544d50u,34u,type);
    f=clean;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==1u &&
           !f.sfs_bitmap_preview[0] && !f.sfs_free_preview[0]);
    put(obj,121,NB-38u);sfs_seal(obj,0x4f424a43u,3u,type);
    unsigned char saved[BS];memcpy(saved,tree,BS);
    tree[13]=2;
    sfs_test_extent(tree+16u,40u,2u,41u,0x80000002u,sfs2);
    sfs_test_extent(tree+(sfs2?32u:30u),41u,1u,0,40u,sfs2);
    sfs_seal(tree,0x424e4443u,17,type);
    f=clean;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end &&
           f.sfs_data_conflict==1u && !f.sfs_live_summary && !f.sfs_bitmap_preview[0]);
    memcpy(tree,saved,BS);
    tree[14]=0;tree[15]=8;put(tree,4,0);put(tree,5,17u);
    sfs_seal(tree,0x424e4443u,17,type);
    f=clean;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !f.sfs_live_summary && !f.forbidden_reads);
    memcpy(tree,saved,BS);
    if(sfs2) {
        /* Long fields are not interchangeable with the older /0 format. */
        put(tree+16u,3,0x10002u);
        sfs_seal(tree,0x424e4443u,17,type);
        f=clean;r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end &&
               strstr(f.last_limit,"outside the volume") && !f.forbidden_reads);
        memcpy(tree,saved,BS);
        unsigned char *dir=fs(SECOND,9);
        put(dir+24,4,0x10000u); /* 4 GiB + 1024, not a 1024-byte file */
        sfs_seal(dir,0x4f424a43u,9,type);
        f=clean;r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && r.issues==1u &&
               !f.sfs_live_summary && !f.forbidden_reads);
        put(dir+24,4,0u);
        sfs_seal(dir,0x4f424a43u,9,type);
    }
}

static int plan_sfs_double(Fixture *f,const DollyVetLayout *layout,
                           DollyVetRootChecksumPlan plan[2]) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={f,poll,NULL};
    memcpy(original,data,sizeof(data));
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    const int ok=dolly_vet_plan_sfs_double_checksum_copy(source,layout,&hooks,plan);
    dolly_block_close(source);
    assert(!memcmp(original,data,sizeof(data)));
    if(!ok) {
        const unsigned char *p=(const unsigned char *)plan;
        for(size_t n=0;n<2u*sizeof(*plan);++n)assert(p[n]==0);
    }
    return ok;
}

static void verify_sfs_double_checksum(Fixture clean,uint32_t type) {
    DollyVetRootChecksumPlan plan[2],single;
    DollyVetLayout layout={SECOND*BS,NB*BS,512u,2u,type};
    unsigned char *first=fs(SECOND,0),*end=fs(SECOND,NB-1u),*obj=fs(SECOND,3);
    unsigned char *map=fs(SECOND,34),*txn=fs(SECOND,5);
    unsigned char reference[5][BS];
    memcpy(reference[2],obj,BS);memcpy(reference[3],map,BS);memcpy(reference[4],txn,BS);
    /* Each root's legitimate sequence can differ. The exact preimage
     * and every byte outside of the two checksum words must survive. */
    memcpy(reference[0],first,BS);memcpy(reference[1],end,BS);
    end[15]^=1u;sfs_seal(end,type,NB-1u,type);
    unsigned char expected_end[BS];memcpy(expected_end,end,BS);
    Fixture f=clean;
    assert(!plan_sfs_double(&f,&layout,plan));
    first[4]^=1u;
    f=clean;assert(!plan_sfs_double(&f,&layout,plan));
    end[6]^=8u;
    f=clean;assert(plan_sfs_double(&f,&layout,plan));
    assert(plan[0].offset==SECOND*BS && plan[1].offset==(BOTH-1u)*BS);
    assert(!memcmp(plan[0].before,first,BS) && !memcmp(plan[0].after,reference[0],BS));
    assert(!memcmp(plan[1].before,end,BS) && !memcmp(plan[1].after,expected_end,BS));
    f=clean;assert(!plan_sfs(&f,type,&single));
    DollyVetBitmapJournal *journal=malloc(sizeof(*journal));
    DollyBlockSource *native=NULL;
    f=clean;
    assert(journal && dolly_block_open_backend(f.bytes,get,close_noop,&f,&native)==DOLLY_BLOCK_OK);
    assert(dolly_vet_special_journal_plan(native,&layout,NULL,"scsi.device / Unit 1",77u,journal));
    assert(journal->kind==DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM && journal->count==1u &&
           journal->root.offset==plan[0].offset && journal->page[0].offset==plan[1].offset);
    assert(!memcmp(journal->root.after,plan[0].after,BS));
    assert(!memcmp(journal->page[0].after,plan[1].after,BS));
    dolly_block_close(native);free(journal);
    memcpy(first,plan[0].after,BS);memcpy(end,plan[1].after,BS);
    f=clean;DollyVetReport r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues);
    first[4]^=1u;end[6]^=8u;

    f=clean;f.bad_block=BOTH-1u;assert(!plan_sfs_double(&f,&layout,plan));
    f=clean;f.change_sfs_endpoint_on_read=2u;
    assert(!plan_sfs_double(&f,&layout,plan)); /* Never mask an on-read change under the overlay. */
    f=clean;f.cancel_after=7u*BS;assert(!plan_sfs_double(&f,&layout,plan));
    ++layout.reserved;
    f=clean;assert(!plan_sfs_double(&f,&layout,plan));
    --layout.reserved;
    end[100]^=1u;
    f=clean;assert(!plan_sfs_double(&f,&layout,plan)); /* Conflicting anchors. */
    end[100]^=1u;
    const unsigned saved=end[13];
    first[13]=end[13]=99u;
    f=clean;assert(!plan_sfs_double(&f,&layout,plan));
    first[13]=end[13]=(unsigned char)saved;
    first[47]^=1u;end[47]^=1u;
    f=clean;assert(!plan_sfs_double(&f,&layout,plan)); /* Consistent but wrong geometry. */
    first[47]^=1u;end[47]^=1u;
    obj[4]^=1u;
    f=clean;assert(!plan_sfs_double(&f,&layout,plan)); /* No valid live root object. */
    obj[4]^=1u;
    sfs_seal(txn,0x54524641u,5u,type);
    f=clean;assert(!plan_sfs_double(&f,&layout,plan)); /* Pending transaction. */
    memcpy(txn,reference[4],BS);
    /* Both roots can agree and still point at an invalid live tree. */
    uint32_t previous=word(first,28u);
    put(first,28u,4u);put(end,28u,4u);
    f=clean;assert(!plan_sfs_double(&f,&layout,plan)); /* Hash table is not an index. */
    put(first,28u,previous);put(end,28u,previous);
    sfs_test_alloc(map,80u,1,type);sfs_seal(map,0x42544d50u,34u,type);
    put(obj,121,word(reference[2],121)-1u);sfs_seal(obj,0x4f424a43u,3u,type);
    f=clean;assert(!plan_sfs_double(&f,&layout,plan)); /* Unknown allocation despite matching count. */
    memcpy(map,reference[3],BS);memcpy(obj,reference[2],BS);
    memset(first,0,BS);memset(end,0,BS);
    f=clean;assert(!plan_sfs_double(&f,&layout,plan));
    memcpy(first,reference[0],BS);memcpy(end,reference[1],BS);
}

static void verify_sfs_rdb_audit(void) {
    for(unsigned variant=0;variant<=2u;variant+=2u) {
        const uint32_t type=UINT32_C(0x53465300)+variant;
        two_parts();
        put(block(2),48,type);sum(block(2),2,64);
        memset(block(SECOND),0,NB*BS);
        unsigned char *root=fs(SECOND,0),*end=fs(SECOND,NB-1u),*object=fs(SECOND,3);
        unsigned char *bitmap=fs(SECOND,8);
        root[13]=variant?4:3;
        put(root,9,SECOND*BS);put(root,11,BOTH*BS);
        put(root,12,NB);put(root,13,BS);
        put(root,24,8);put(root,25,2);put(root,26,3);put(root,27,17);put(root,28,6);
        memcpy(end,root,BS);
        sfs_seal(root,type,0,type);sfs_seal(end,type,NB-1u,type);
        put(object,7,1);object[variant?50:48]=128;
        memcpy(object+(variant?51:49),"Audit SFS",sizeof("Audit SFS"));
        put(object,121,NB-8u);sfs_seal(object,0x4f424a43u,3,type);
        sfs_seal(fs(SECOND,5),0x54524f4bu,5,type);
        sfs_seal(fs(SECOND,2),0x41444d43u,2,type);
        sfs_seal(fs(SECOND,17),0x424e4443u,17,type);
        sfs_seal(fs(SECOND,6),0x4e444320u,6,type);
        const unsigned used[]={0,2,3,5,6,8,17,NB-1u};
        memset(bitmap+12,255,NB/8u);
        for(unsigned j=0;j<sizeof(used)/sizeof(*used);++j)
            bitmap[12u+used[j]/8u]&=(unsigned char)~(128u>>(used[j]%8u));
        sfs_seal(bitmap,0x42544d50u,8,type);

        unsigned char legacy_map[BS];
        memcpy(legacy_map,bitmap,BS);
        sfs_live_fixture(type);
        Fixture clean=init(BOTH);
        clean.selection=1;
        clean.selected_start=SECOND;clean.selected_end=BOTH;
        Fixture f=clean;
        DollyVetReport r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.dos_type==type);
        assert(f.choice_count==2u && f.selected_reads && !f.forbidden_reads);

        const DollyVetLayout direct={SECOND*BS,NB*BS,512u,2u,type};
        Fixture device=clean;
        device.forbid_end=SECOND;
        r=run_device_volume(&device,&direct,1u);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.dos_type==type &&
               device.selected_reads && !device.picks);
        device=clean;device.forbid_end=SECOND;
        r=run_device_volume(&device,&direct,2u);
        assert(r.outcome==DOLLY_VET_INCOMPLETE && !device.reads);
        device=clean;device.forbid_end=SECOND;device.cancel_after=4u*BS;
        assert(run_device_volume(&device,&direct,1u).outcome==DOLLY_VET_STOPPED);

        verify_sfs_double_checksum(clean,type);
        verify_sfs_census(clean,type);
        verify_sfs_branched_shrink(clean,type,0);
        verify_sfs_branched_shrink(clean,type,1);
        verify_sfs_live_ownership(clean,type);
        verify_sfs_live_branch_encoding(clean,type);

        f=clean;f.bad_block=BOTH-1u;
        r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && f.limits==1);
        assert(!f.forbidden_reads);

        f=clean;f.cancel_after=4u*BS;
        assert(run_with(&f,choose).outcome==DOLLY_VET_STOPPED && !f.forbidden_reads);

        memcpy(fs(SECOND,1),root,BS);sfs_seal(fs(SECOND,1),type,1,type);
        root[4]^=1u;
        f=clean;
        r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.last_issue==0u);
        assert(f.selected_reads>=2u && !f.forbidden_reads);
        DollyVetRootChecksumPlan plan;
        f=clean;
        assert(plan_sfs(&f,type,&plan) && plan.offset==SECOND*BS);
        assert(!f.forbidden_reads && !memcmp(plan.before,root,BS));
        root[4]^=1u;
        assert(!memcmp(plan.after,root,BS));

        /* Derivable end-root geometry may be regenerated, preserving its
         * own sequence field. Uncorroborated flags/pointers cannot. */
        end[15]=3u;sfs_seal(end,type,NB-1u,type);
        unsigned char reference[BS];memcpy(reference,end,BS);
        put(end,11,BOTH*BS+BS);f=clean;
        assert(plan_sfs(&f,type,&plan) && plan.offset==(BOTH-1u)*BS);
        assert(!memcmp(plan.after,reference,BS) && !f.forbidden_reads);
        memcpy(end,reference,BS);put(end,25,9);
        f=clean;
        assert(!plan_sfs(&f,type,&plan) && plan.offset==0u);
        sfs_seal(end,type,NB-1u,type);
        f=clean;
        assert(!plan_sfs(&f,type,&plan));
        memcpy(end,reference,BS);

        root[4]^=1u;end[4]^=1u;
        f=clean;assert(!plan_sfs(&f,type,&plan));
        for(unsigned n=9u;n<=21u;++n)if(n!=17u)
            sfs_seal(fs(SECOND,n),0x4f424a43u,n,type);
        /* Signatures alone, including those copied at the wrong offset or
         * from a different geometry, must not appear in the report. */
        sfs_seal(fs(SECOND,22),0x4f424a43u,21u,type);
        sfs_seal(fs(SECOND,23),0x4f424a43u,23u,type);
        fs(SECOND,23)[4]^=1u;
        memcpy(fs(SECOND,24),root,BS);
        put(fs(SECOND,24),11,BOTH*BS+BS);
        sfs_seal(fs(SECOND,24),type,24u,type);
        f=clean;r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end);
        assert(f.sfs_survey_polls && f.sfs_stray_root==1u && f.sfs_capped==1u);
        assert(!f.sfs_bad_candidate && f.sfs_read_count==1u && !f.forbidden_reads);
        f=clean;f.bad_block=SECOND+30u;f.bad_status=DOLLY_BLOCK_ESHORT;f.partial_bytes=24;
        r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end);
        assert(f.sfs_unreadable==1u && f.sfs_capped==1u && !f.sfs_bad_candidate && !f.forbidden_reads);
        f=clean;f.cancel_after=22u*BS;
        r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_STOPPED && f.sfs_survey_polls &&
               !f.sfs_read_count && !f.forbidden_reads);
        end[4]^=1u;
        f=clean;f.bad_block=BOTH-1u;assert(!plan_sfs(&f,type,&plan));
        f=clean;f.cancel_after=2u*BS;assert(!plan_sfs(&f,type,&plan));
        fs(SECOND,17)[4]^=1u;
        f=clean;assert(!plan_sfs(&f,type,&plan));
        fs(SECOND,17)[4]^=1u;
        root[4]^=1u;
        sfs_seal(fs(SECOND,5),0x54524641u,5,type);
        f=clean;
        r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && !f.forbidden_reads);
        root[4]^=1u;
        f=clean;assert(!plan_sfs(&f,type,&plan));
        sfs_seal(fs(SECOND,5),0x54524f4bu,5,type);
        memset(fs(SECOND,9),0,16u*BS);
        /* The recovery fixtures intentionally use a different geometry
         * and older isolated metadata; restore their original layout. */
        memset(fs(SECOND,34),0,BS);
        memset(fs(SECOND,4),0,BS);
        memset(fs(SECOND,6),0,BS);
        memset(fs(SECOND,17),0,BS);
        memset(fs(SECOND,2),0,BS);
        sfs_seal(fs(SECOND,2),0x41444d43u,2,type);
        memcpy(bitmap,legacy_map,BS);
        verify_sfs_survey_links(type,clean);
    }
}

static void verify_cache(void) {
    const uint32_t ffs=DOS0+5u;
    for(uint32_t type=DOS0+4u;type<=ffs;++type) {
        fixture_cache(type);
        Fixture f=init(NB);
        DollyVetReport r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.dos_type==type && f.read_cache);
    }
    fixture_cache(ffs);Fixture f=init(NB);f.stop_in_cache=1;
    assert(run(&f).outcome==DOLLY_VET_STOPPED && f.read_cache);
    fixture_cache(ffs);f=init(NB);f.bad_block=DIRCACHE;
    assert(run(&f).outcome==DOLLY_VET_INCOMPLETE && f.limits==1);
    fixture_cache(ffs);block(DIRCACHE)[511]^=1;f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);put(block(DIRCACHE),2,ROOT);sum(block(DIRCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);used(TAILCACHE,0);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==TAILCACHE);
    fixture_cache(ffs);put(block(TAILCACHE),4,ROOTCACHE);sum(block(TAILCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==ROOTCACHE);
    fixture_cache(ffs);put(block(ROOTCACHE),3,0);sum(block(ROOTCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==ROOT);
    fixture_cache(ffs);put(block(ROOTCACHE),3,2);
    memcpy(block(ROOTCACHE)+52,block(ROOTCACHE)+24,28);sum(block(ROOTCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==ROOTCACHE);
    fixture_cache(ffs);put(block(ROOTCACHE)+24,0,72);sum(block(ROOTCACHE),5,128);
    f=init(NB);f.forbid_start=72;f.forbid_end=73;
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==ROOTCACHE);
    fixture_cache(ffs);block(DIRCACHE)[24+24]='F';sum(block(DIRCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);block(DIRCACHE)[24+22]=2;sum(block(DIRCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);put(block(DIRCACHE)+24,1,32);sum(block(DIRCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);block(DIRCACHE)[24+23]=255;sum(block(DIRCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);put(block(DIRCACHE),3,19);sum(block(DIRCACHE),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIRCACHE);
    fixture_cache(ffs);put(block(ROOT),6,0);put(block(ROOT),126,0);sum(block(ROOT),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_CHECKED); /* No cache is needed for an empty directory. */
}
enum { LN_COMMENT=72, NAC=328, COMMENT_PTR=110 };
static void file_nac(unsigned b,unsigned name_len,unsigned comment_len,unsigned extra) {
    unsigned char *p=block(b);
    memset(p+NAC,0,112);
    p[NAC]=(unsigned char)name_len;
    memset(p+NAC+1,'n',name_len);
    p[NAC+1u+name_len]=(unsigned char)comment_len;
    memset(p+NAC+2u+name_len,'c',comment_len);
    put(p,COMMENT_PTR,extra);
    sum(p,5,128);
}
static void fixture_long(uint32_t type,unsigned owner) {
    fixture(0,type);
    file_nac(DIR,107u,owner==DIR?0u:3u,owner==DIR?LN_COMMENT:0u);
    file_nac(FILEHDR,107u,owner==FILEHDR?0u:3u,owner==FILEHDR?LN_COMMENT:0u);
    unsigned char *c=block(LN_COMMENT);
    put(c,0,64u);put(c,1,LN_COMMENT);put(c,2,owner);
    c[24]=79;memset(c+25,'c',79);
    sum(c,5,128);used(LN_COMMENT,1);
}
static void verify_long(void) {
    const uint32_t ffs=DOS0+7u;
    for(uint32_t type=DOS0+6u;type<=ffs;++type) {
        for(unsigned owner=DIR;owner<=FILEHDR;++owner) {
            fixture_long(type,owner);
            Fixture f=init(NB);
            DollyVetReport r=run(&f);
            assert(r.reached_end && r.outcome==DOLLY_VET_CHECKED && r.dos_type==type);
        }
    }
    Fixture f;
    fixture_long(ffs,FILEHDR);block(DIR)[NAC]=108;sum(block(DIR),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIR);
    fixture_long(ffs,FILEHDR);block(DIR)[NAC]=0;sum(block(DIR),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIR);
    fixture_long(ffs,FILEHDR);block(DIR)[NAC+108]=4;sum(block(DIR),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIR);
    fixture_long(ffs,DIR);file_nac(FILEHDR,30,80,0);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==FILEHDR);
    fixture_long(ffs,FILEHDR);file_nac(FILEHDR,107,1,LN_COMMENT);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==FILEHDR);
    fixture_long(ffs,FILEHDR);put(block(LN_COMMENT),2,DIR);sum(block(LN_COMMENT),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==LN_COMMENT);
    fixture_long(ffs,DIR);block(LN_COMMENT)[24]=80;sum(block(LN_COMMENT),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==LN_COMMENT);
    fixture_long(ffs,DIR);block(LN_COMMENT)[10]^=1;f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==LN_COMMENT);
    fixture_long(ffs,DIR);used(LN_COMMENT,0);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==LN_COMMENT);
    fixture_long(ffs,DIR);used(PAYLOAD,0);f=init(NB); /* bitmap reload after the comment */
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==PAYLOAD);
    fixture_long(ffs,DIR);file_nac(FILEHDR,107,0,LN_COMMENT);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==LN_COMMENT);
    fixture_long(ffs,DIR);file_nac(DIR,107,0,NB);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_FINDINGS && f.last_issue==DIR);
    fixture_long(ffs,DIR);f=init(NB);f.bad_block=LN_COMMENT;
    assert(run(&f).outcome==DOLLY_VET_INCOMPLETE && f.limits==1);
    fixture_long(ffs,DIR);put(block(FILEHDR),127,3);sum(block(FILEHDR),5,128);f=init(NB);
    assert(run(&f).outcome==DOLLY_VET_INCOMPLETE && f.limits==1);
}
enum { AUDIT_LIMIT=2097152, QUEUE_LIMIT_TEST=4096, QUEUE_BLOCKS=5000,
       FIRST_ENTRY=128, FIRST_CACHE=4300, PER_CACHE=16, COVERAGE=127*32,
       FIRST_EXTENSION=80, FIRST_PAGE=100 };
#define LARGE_OFFSET (UINT64_C(1)<<32)

typedef struct SparseFixture {
    Fixture log;
    uint64_t size, highest_offset;
    uint32_t blocks, entries;
    int high_rdb;
} SparseFixture;

static DollyBlockReadResult sparse_get(void *ctx,uint64_t offset,void *dst,size_t bytes) {
    SparseFixture *f=ctx;
    assert(offset<=f->size && bytes<=f->size-offset);
    assert(offset%BS==0 && (bytes==4 || bytes==BS));
    ++f->log.reads;
    if(offset>f->highest_offset)f->highest_offset=offset;
    unsigned char b[BS]={0};
    if(f->high_rdb) {
        if(offset<2u*BS)memcpy(b,block((unsigned)(offset/BS)),BS);
        else {
            assert(offset>=LARGE_OFFSET && offset-LARGE_OFFSET<NB*BS);
            memcpy(b,block(START+(unsigned)((offset-LARGE_OFFSET)/BS)),BS);
        }
    } else {
        const uint32_t n=(uint32_t)(offset/BS);
        const uint32_t pages=(f->blocks-3u)/COVERAGE+1u;
        assert(n<f->blocks);
        if(n==0) {
            put(b,0,DOS0+(f->entries?5u:1u));put(b,2,ROOT);
        } else if(n==ROOT) {
            put(b,0,2);put(b,3,72);put(b,78,UINT32_MAX);put(b,127,1);
            for(unsigned i=0;i<pages && i<25;++i)put(b,79u+i,FIRST_PAGE+i);
            if(pages>25)put(b,104,FIRST_EXTENSION);
            if(f->entries){put(b,6,FIRST_ENTRY);put(b,126,FIRST_CACHE);}
            sum(b,5,128);
        } else if(n>=FIRST_EXTENSION && n<FIRST_PAGE && pages>25) {
            const uint32_t first=25u+(n-FIRST_EXTENSION)*127u;
            assert(first<pages);
            for(unsigned i=0;i<127 && first+i<pages;++i)put(b,i,FIRST_PAGE+first+i);
            if(first+127<pages)put(b,127,n+1);
        } else if(f->entries && n>=FIRST_ENTRY && n-FIRST_ENTRY<f->entries) {
            char name[5];
            const unsigned i=(unsigned)(n-FIRST_ENTRY);
            assert(snprintf(name,sizeof(name),"%04x",i)==4);
            put(b,0,2);put(b,1,n);put(b,125,ROOT);put(b,127,UINT32_MAX-2u);
            if(i+1u<f->entries)put(b,124,n+1);
            b[432]=4;memcpy(b+433,name,4);sum(b,5,128);
        } else if(f->entries && n>=FIRST_CACHE &&
                  (n-FIRST_CACHE)*PER_CACHE<f->entries) {
            const unsigned first=(unsigned)(n-FIRST_CACHE)*PER_CACHE;
            unsigned count=f->entries-first;
            if(count>PER_CACHE)count=PER_CACHE;
            put(b,0,33);put(b,1,n);put(b,2,ROOT);put(b,3,count);
            if(first+count<f->entries)put(b,4,n+1);
            for(unsigned i=0;i<count;++i) {
                char name[5];
                assert(snprintf(name,sizeof(name),"%04x",first+i)==4);
                record(b+24u+i*30u,FIRST_ENTRY+first+i,253,0,name);
            }
            sum(b,5,128);
        } else {
            /* The zero-filled bitmap pages mark every block allocated.
             * Disk Vet validates references, not orphan allocations. */
            assert(n>=FIRST_PAGE && n-FIRST_PAGE<pages);
        }
    }
    memcpy(dst,b,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static DollyVetReport run_sparse(SparseFixture *f) {
    DollyBlockSource *s=NULL;
    const DollyVetHooks h={&f->log,poll,line};
    assert(dolly_block_open_backend(f->size,sparse_get,close_noop,f,&s)==DOLLY_BLOCK_OK);
    DollyVetReport r=dolly_vet_image(s,&h);
    dolly_block_close(s);
    assert(r.issues==f->log.issues);
    return r;
}

static void verify_limits(void) {
    /* Only the RDB and its far-away partition are readable in this fixture;
     * a wrapped/truncated pointer or a read into the hole fails immediately. */
    fixture(START,DOS0+1u);rdb(UINT32_MAX);
    const uint32_t cyl=(uint32_t)(LARGE_OFFSET/(NB*BS));
    put(block(0),16,cyl+1);put(block(0),17,NB);sum(block(0),2,64);
    put(block(1),37,NB);put(block(1),41,cyl);put(block(1),42,cyl);sum(block(1),2,64);
    memcpy(original,data,sizeof(data));
    SparseFixture f={.size=LARGE_OFFSET+NB*BS,.high_rdb=1};
    DollyVetReport r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_CHECKED && r.blocks==NB && f.highest_offset>LARGE_OFFSET);
    f=(SparseFixture){.size=LARGE_OFFSET+NB*BS-1u,.high_rdb=1};r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && f.highest_offset==BS && f.log.limits==1);
    assert(strstr(f.log.last_limit,"truncation or damaged metadata"));
    assert(memcmp(data,original,sizeof(data))==0);
    const uint32_t wide=(uint32_t)(AUDIT_LIMIT/NB)+1u;
    put(block(0),16,cyl+wide);sum(block(0),2,64);
    put(block(1),42,cyl+wide-1u);sum(block(1),2,64);
    f=(SparseFixture){.size=LARGE_OFFSET+(uint64_t)wide*NB*BS,.high_rdb=1};r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && f.highest_offset==BS &&
           strstr(f.log.last_limit,"candidate exceeds its filesystem audit size limit"));
    f=(SparseFixture){.size=(uint64_t)AUDIT_LIMIT*BS,.blocks=AUDIT_LIMIT};r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.blocks==AUDIT_LIMIT);
    assert(f.log.reads>500u && f.log.reads<600u);
    f=(SparseFixture){.log={.cancel_after=16u*BS},.size=(uint64_t)AUDIT_LIMIT*BS,.blocks=AUDIT_LIMIT};
    r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_STOPPED && r.bytes_read<=17u*BS);
    f=(SparseFixture){.size=((uint64_t)AUDIT_LIMIT+1u)*BS,.blocks=AUDIT_LIMIT+1u};r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && f.log.limits==1 && f.log.reads==1u);
    assert(strstr(f.log.last_limit,"2097152-block audit limit"));
    f=(SparseFixture){.size=QUEUE_BLOCKS*BS,.blocks=QUEUE_BLOCKS,.entries=QUEUE_LIMIT_TEST};
    r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.highest_offset>=FIRST_CACHE*BS);
    f=(SparseFixture){.size=QUEUE_BLOCKS*BS,.blocks=QUEUE_BLOCKS,.entries=QUEUE_LIMIT_TEST+1u};
    r=run_sparse(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && f.log.limits==1 &&
           f.highest_offset<FIRST_CACHE*BS);
    assert(strstr(f.log.last_limit,"4096 pending entries"));
}

/* Cancel at each poll the same scan would visit, including non-read polls.
 * A stop must preserve the partial findings without reporting an I/O failure
 * or reaching the backend or partition picker again. */
static unsigned verify_stop_prefix(Fixture initial,DollyVetPick pick,DollyVetOutcome expected) {
    PollSnapshot full[MAX_CANCEL_POLLS], stopped[MAX_CANCEL_POLLS];
    Fixture f=initial;
    f.trace=full;
    const DollyVetReport baseline=run_with(&f,pick);
    const unsigned count=f.poll_count;
    assert(baseline.outcome==expected && count>1u);
    assert(full[0].stage==DOLLY_VET_SOURCE && !full[0].bytes && !full[0].reads);
    assert(full[count-1u].bytes==baseline.bytes_read);
    unsigned stages=0;
    for(unsigned i=0;i<count;++i) {
        const PollSnapshot p=full[i];
        stages|=1u<<p.stage;
        f=initial;
        f.trace=stopped;
        f.stop_at_poll=i+1u;
        const DollyVetReport r=run_with(&f,pick);
        assert(f.poll_count==i+1u);
        for(unsigned j=0;j<=i;++j) {
            const PollSnapshot a=full[j], b=stopped[j];
            assert(a.stage==b.stage && a.bytes==b.bytes && a.reads==b.reads &&
                   a.lines==b.lines && a.issues==b.issues && a.limits==b.limits &&
                   a.picks==b.picks);
        }
        assert(r.outcome==DOLLY_VET_STOPPED && r.bytes_read==p.bytes);
        assert(f.reads==p.reads && f.lines==p.lines && f.issues==p.issues &&
               f.limits==p.limits && f.picks==p.picks);
        assert(r.reached_end==(baseline.reached_end && i+1u==count));
    }
    assert(stages==((1u<<(DOLLY_VET_ENTRIES+1u))-1u));
    return count;
}

static void verify_cancellation(void) {
    unsigned count=0;
    fixture_cache(DOS0+5u);
    count+=verify_stop_prefix(init(NB),NULL,DOLLY_VET_CHECKED);

    fixture_long(DOS0+7u,FILEHDR);
    put(block(LN_COMMENT),2,DIR);sum(block(LN_COMMENT),5,128);
    count+=verify_stop_prefix(init(NB),NULL,DOLLY_VET_FINDINGS);

    Fixture f=init(NB);
    f.bad_block=LN_COMMENT;
    count+=verify_stop_prefix(f,NULL,DOLLY_VET_INCOMPLETE);

    two_parts();
    f=init(BOTH);f.forbid_start=SECOND;f.forbid_end=BOTH;
    count+=verify_stop_prefix(f,choose,DOLLY_VET_CHECKED);
    printf("Disk Vet cancellation checked at %u poll points\n",count);
}

static void verify_partition_read_fence(void) {
    const struct FenceCase {
        unsigned variant,block,field,checksum,owner;
        uint32_t reference;
    } cases[]={
        {5,0,2,0,0,NB},                       /* boot root pointer */
        {5,ROOT,79,5,ROOT,NB+MAP},              /* allocation bitmap */
        {5,ROOT,6,5,ROOT,NB+DIR},               /* directory hash chain */
        {5,ROOT,126,5,ROOT,NB+ROOTCACHE},       /* directory cache */
        {5,ROOTCACHE,6,5,ROOTCACHE,NB+DIR},     /* cache-only entry, not authoritative */
        {5,FILEHDR,77,5,FILEHDR,UINT32_MAX},    /* data pointer, very large index */
        {7,FILEHDR,COMMENT_PTR,5,FILEHDR,NB},   /* external comment */
        {7,FILEHDR,COMMENT_PTR,5,FILEHDR,1}     /* reserved sector */
    };
    unsigned tested=0;
    for(unsigned selection=0;selection<2u;++selection) {
        const unsigned start=selection?SECOND:START;
        for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
            const struct FenceCase c=cases[i];
            const uint32_t type=DOS0+c.variant;
            if(c.variant==5u)fixture_cache(type);
            else fixture_long(type,FILEHDR);
            memmove(block(START),block(0),NB*BS);
            memcpy(block(SECOND),block(START),NB*BS);
            two_part_rdb(type);
            Fixture f=init(BOTH+NB);
            f.selection=(int)selection;
            f.selected_start=start;f.selected_end=start+NB;
            DollyVetReport r=run_with(&f,choose);
            assert(r.outcome==DOLLY_VET_CHECKED && f.selected_reads && !f.forbidden_reads);

            unsigned char *p=fs(start,c.block);
            put(p,c.field,c.reference);
            if(c.block)sum(p,c.checksum,128);
            f=init(BOTH+NB);
            f.selection=(int)selection;
            f.selected_start=start;f.selected_end=start+NB;
            r=run_with(&f,choose);
            assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end);
            assert(f.issues==1u && f.last_issue==c.owner && !f.limits);
            assert(f.picks==1u && f.selected_reads && !f.forbidden_reads);
            ++tested;
        }
    }
    printf("Disk Vet partition read fence checked with %u malformed layouts\n",tested);
}

static void verify_rdb_diagnostics(void) {
    const struct { DollyBlockStatus status; const char *reason; unsigned partial; } cases[]={
        {DOLLY_BLOCK_EIO,"I/O error",0},
        {DOLLY_BLOCK_ESHORT,"Short read",17},
        {DOLLY_BLOCK_ENOMEM,"Out of memory",0},
        {DOLLY_BLOCK_EUNSUPPORTED,"Unsupported operation",0},
        {DOLLY_BLOCK_EDEVICE,"Device or media unavailable",0}
    };
    two_parts();
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
        Fixture f=init(BOTH);
        f.bad_block=2; /* The second PART, after reading the first one. */
        f.bad_status=cases[i].status;
        f.partial_bytes=cases[i].partial;
        f.forbid_start=START;f.forbid_end=BOTH;
        const DollyVetReport r=run_with(&f,choose);
        assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !f.picks);
        assert(!f.issues && f.limits==1u && r.bytes_read==3u*BS+cases[i].partial);
        assert(strstr(f.last_limit,"Could not read RDB metadata") &&
               strstr(f.last_limit,cases[i].reason));
    }

    block(2)[17]^=1; /* Full successful read, corrupted PART checksum. */
    Fixture f=init(BOTH);
    f.forbid_start=START;f.forbid_end=BOTH;
    DollyVetReport r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.picks && f.limits==1u);
    assert(r.bytes_read==4u*BS && strcmp(f.last_limit,"RDB scan failed: Checksum mismatch.")==0);

    two_parts(); /* Extent exceeds the known image size, unlike a short read. */
    f=init(BOTH-1u);
    f.forbid_start=START;f.forbid_end=BOTH;
    r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.picks && f.limits==1u);
    assert(r.bytes_read==4u*BS && strstr(f.last_limit,"RDB points beyond the image"));
}

typedef struct Evidence {
    DollyVetHistoryCandidate found;
    DollyVetHistoryReference refs[NB];
    unsigned count;
    DollyVetUndeleteTree *tree;
} Evidence;

static void remember_evidence(void *ctx,const DollyVetHistoryCandidate *candidate) {
    Evidence *e=ctx;
    e->found=*candidate;
    assert(candidate->data_blocks<=NB);
    if(candidate->data_blocks)memcpy(e->refs,candidate->references,candidate->data_blocks*sizeof(e->refs[0]));
    e->found.references=e->refs;
    ++e->count;
    if(e->tree)assert(dolly_vet_undelete_tree_add(e->tree,candidate));
}

static void orphan(unsigned b,uint32_t bytes,const unsigned *data_blocks,unsigned count) {
    unsigned char *p=block(b);
    memset(p,0,BS);
    put(p,0,2);put(p,1,b);put(p,2,count);
    put(p,4,data_blocks[0]);put(p,81,bytes);put(p,125,ROOT);put(p,127,UINT32_MAX-2u);
    memcpy(p+432,"\007oldfile",8);
    for(unsigned i=0;i<count;++i)put(p,77u-i,data_blocks[i]);
    sum(p,5,128);
}

static DollyVetHistoryReport run_history_mode(Fixture *f,Evidence *e,int historical_dirs_only) {
    f->history=1;
    const DollyVetHooks hooks={f,poll,line};
    DollyBlockSource *s=NULL;
    memcpy(original,data,sizeof(data));
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&s)==DOLLY_BLOCK_OK);
    DollyVetHistoryReport r=dolly_undelete_scan_engine(&dolly_vet_undelete_audit_services,
        s,&hooks,NULL,NULL,remember_evidence,e,historical_dirs_only);
    dolly_block_close(s);
    assert(memcmp(original,data,sizeof(data))==0);
    return r;
}

static DollyVetHistoryReport run_history(Fixture *f,Evidence *e) {
    return run_history_mode(f,e,0);
}

static void verify_undelete_read_boundary(void) {
    fixture(START,DOS0+1u);
    Fixture f=init(BOTH);f.history=1;
    DollyBlockSource *source=NULL;
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    const DollyVetLayout layout={START*BS,NB*BS,BS,2,DOS0+1u};
    const DollyVetHooks hooks={&f,poll,line};
    const DollyUndeleteAuditServices *api=&dolly_vet_undelete_audit_services;
    DollyUndeleteAudit a;
    api->begin(source,&layout,&hooks,NULL,NULL,&a);
    assert(a.state && a.current.outcome==DOLLY_VET_CHECKED && a.current.reached_end);
    assert(a.layout.start==START*BS && a.layout.length==NB*BS && a.metadata && a.claimed && a.scratch);
    const uint64_t end=a.layout.start+a.layout.length;
    unsigned char sector[BS];
    assert(api->read(a.state,end-BS,sector,BS,NB-1u));
    const unsigned reads=f.reads;
    assert(!api->read(a.state,a.layout.start-1u,sector,1u,0));
    assert(!api->read(a.state,end-1u,sector,2u,NB-1u));
    assert(!api->read(a.state,UINT64_MAX,sector,1u,NB));
    int is_free=0;
    assert(!api->block_free(a.state,0,&is_free) && !api->block_free(a.state,NB,&is_free));
    assert(f.reads==reads);
    DollyVetReport result;
    api->finish(a.state,&result);
    assert(result.outcome==DOLLY_VET_INCOMPLETE);
    dolly_block_close(source);
}

static void verify_vet_history(void) {
    const unsigned ffs_data[]={MAP,PAYLOAD,85,84},duplicate[]={86,86};
    Evidence e={0};
    fixture(0,DOS0+1u);
    used(85,1); /* Occupied, but not reachable from the current root. */
    orphan(80,4u*BS,ffs_data,4);
    orphan(81,2u*BS,duplicate,2);
    memcpy(block(82),block(80),BS); /* Checksum valid, self key at wrong LBA. */
    orphan(83,4u*BS,ffs_data,4);
    used(83,1); /* Allocated unlinked header is not a free-block lead. */
    Fixture f=init(NB);
    DollyVetHistoryReport r=run_history(&f,&e);
    assert(r.complete && r.current.outcome==DOLLY_VET_CHECKED && e.count==1 && r.candidates==1);
    assert(f.history_polls>r.free_scanned && r.free_scanned>0);
    assert(e.found.header==80 && e.found.parent==ROOT && !strcmp(e.found.name,"oldfile"));
    assert(e.found.current_metadata==1 && e.found.current_data==1 &&
           e.found.allocated_unattributed==1 && e.found.free_blocks==1 && !e.found.ofs_verified);

    /* OFS: valid structural ownership is stronger than unmarked FFS data,
     * but a valid checksum for another owner is not evidence for this file. */
    const unsigned ofs_data[]={84,85};
    fixture(0,DOS0);orphan(80,500,ofs_data,2);
    unsigned char *p=block(84);
    put(p,0,8);put(p,1,80);put(p,2,1);put(p,3,488);put(p,4,85);sum(p,5,128);
    p=block(85);
    put(p,0,8);put(p,1,79);put(p,2,2);put(p,3,12);sum(p,5,128);
    f=init(NB);e=(Evidence){0};r=run_history(&f,&e);
    assert(r.complete && e.count==1 && e.found.free_blocks==2 && e.found.ofs_verified==1);
    assert(e.found.references[0].block==84 && e.found.references[0].role==DOLLY_VET_HISTORY_OFS_MATCH);
    assert(e.found.references[1].block==85 && e.found.references[1].role==DOLLY_VET_HISTORY_FREE);

    /* An inconsistent current allocation map cannot ground classification. */
    used(FILEHDR,0);
    f=init(NB);e=(Evidence){0};r=run_history(&f,&e);
    assert(!r.complete && !r.free_scanned && !e.count && r.current.outcome==DOLLY_VET_FINDINGS);
    assert(f.history_polls==0);
    used(FILEHDR,1);
    f=init(NB);f.stop_in_history=1;e=(Evidence){0};r=run_history(&f,&e);
    assert(r.stopped && !r.complete && r.current.outcome==DOLLY_VET_CHECKED);
    assert(f.history_polls && !r.free_scanned && !e.count);
    f=init(NB);f.cancel_after=50u*BS;e=(Evidence){0};r=run_history(&f,&e);
    assert(!r.complete && r.stopped && r.free_scanned>0 && !e.count &&
           r.current.outcome==DOLLY_VET_CHECKED);
    f=init(NB);f.bad_block=50;e=(Evidence){0};r=run_history(&f,&e);
    assert(!r.complete && !r.stopped && r.free_scanned>0 && !e.count &&
           r.current.outcome==DOLLY_VET_CHECKED);
}

static void historic_dir(unsigned b,unsigned parent,const char *name) {
    unsigned char *p=block(b);
    memset(p,0,BS);put(p,0,2);put(p,1,b);put(p,125,parent);put(p,127,2);
    p[432]=(unsigned char)strlen(name);
    assert(p[432]<=30u);
    memcpy(p+433,name,p[432]);sum(p,5,128);
}

static void file_in(unsigned header,unsigned parent,const char *name) {
    const unsigned refs[]={120};
    orphan(header,BS,refs,1);
    unsigned char *p=block(header);
    put(p,125,parent);
    p[432]=(unsigned char)strlen(name);
    assert(p[432]<=30u);
    memcpy(p+433,name,p[432]);sum(p,5,128);
}

static void verify_undelete_paths(void) {
    fixture(0,DOS0+1u);
    memcpy(block(DIR)+432,"\003Now",4);sum(block(DIR),5,128);
    historic_dir(70,ROOT,"Archive");historic_dir(71,70,"Letters");
    /* Two deleted files sharing the same nested path; root file; current dir. */
    file_in(80,71,"first");file_in(81,71,"second");file_in(82,ROOT,"root-file");file_in(83,DIR,"live-dir-file");
    /* One unknown ancestor shared by a surviving suffix and a bare lead. */
    historic_dir(72,90,"Photos");
    file_in(84,72,"old-photo");file_in(85,90,"lost-file");file_in(86,91,"other-lost");
    historic_dir(73,74,"Loop-A");historic_dir(74,73,"Loop-B");
    file_in(87,73,"cycle-file");
    historic_dir(75,ROOT,"Reused");used(75,1);
    file_in(88,75,"allocated-parent");
    historic_dir(76,ROOT,"BadChecksum");block(76)[17]^=1;
    file_in(89,76,"bad-dir-file");
    Fixture f=init(NB);
    Evidence e={.tree=dolly_vet_undelete_tree_open()};
    assert(e.tree);
    DollyVetHistoryReport r=run_history(&f,&e);
    assert(r.complete && r.candidates==10 && e.count==10);
    assert(dolly_vet_undelete_tree_rows(e.tree)==0 && dolly_vet_undelete_tree_seal(e.tree));
    struct {const char *name; uint32_t b; unsigned depth; DollyVetUndeleteKind kind;} expected[]={
        {"Archive",70,0,DOLLY_VET_UNDELETE_DIRECTORY},
        {"Letters",71,1,DOLLY_VET_UNDELETE_DIRECTORY},
        {"first",80,2,DOLLY_VET_UNDELETE_FILE},{"second",81,2,DOLLY_VET_UNDELETE_FILE},
        {"root-file",82,0,DOLLY_VET_UNDELETE_FILE},
        {"Now",DIR,0,DOLLY_VET_UNDELETE_DIRECTORY},{"live-dir-file",83,1,DOLLY_VET_UNDELETE_FILE},
        {"unknowndir-0000",90,0,DOLLY_VET_UNDELETE_UNKNOWN},
        {"Photos",72,1,DOLLY_VET_UNDELETE_DIRECTORY},{"old-photo",84,2,DOLLY_VET_UNDELETE_FILE},
        {"lost-file",85,1,DOLLY_VET_UNDELETE_FILE},
        {"unknowndir-0001",91,0,DOLLY_VET_UNDELETE_UNKNOWN},{"other-lost",86,1,DOLLY_VET_UNDELETE_FILE},
        {"unknowndir-0002",73,0,DOLLY_VET_UNDELETE_UNKNOWN},{"cycle-file",87,1,DOLLY_VET_UNDELETE_FILE},
        {"unknowndir-0003",75,0,DOLLY_VET_UNDELETE_UNKNOWN},{"allocated-parent",88,1,DOLLY_VET_UNDELETE_FILE},
        {"unknowndir-0004",76,0,DOLLY_VET_UNDELETE_UNKNOWN},{"bad-dir-file",89,1,DOLLY_VET_UNDELETE_FILE}
    };
    const unsigned n=sizeof(expected)/sizeof(*expected);
    assert(dolly_vet_undelete_tree_rows(e.tree)==n);
    for(unsigned i=0;i<n;++i) {
        const DollyVetUndeleteRow *row=dolly_vet_undelete_tree_row(e.tree,i);
        assert(row && !strcmp(row->name,expected[i].name) &&
               row->block==expected[i].b && row->depth==expected[i].depth && row->kind==expected[i].kind);
    }
    assert(!dolly_vet_undelete_tree_row(e.tree,n) && !dolly_vet_undelete_tree_add(e.tree,&e.found));
    dolly_vet_undelete_tree_close(e.tree);

    /* A currently linked directory might occupy a reused sector. Normal
     * Undelete keeps that clue; Unformat must not call it historical. */
    f=init(NB);
    e=(Evidence){.tree=dolly_vet_undelete_tree_open()};
    assert(run_history_mode(&f,&e,1).complete && dolly_vet_undelete_tree_seal(e.tree));
    unsigned retained=0,unresolved=0;
    for(unsigned i=0;i<dolly_vet_undelete_tree_rows(e.tree);++i) {
        const DollyVetUndeleteRow *row=dolly_vet_undelete_tree_row(e.tree,i);
        assert(row->index==i);
        if(row->block==83 && row->kind==DOLLY_VET_UNDELETE_FILE)
            unresolved=row->parent && row->parent->block==DIR &&
                       row->parent->kind==DOLLY_VET_UNDELETE_UNKNOWN;
        if(row->block==80 && row->kind==DOLLY_VET_UNDELETE_FILE)
            retained=row->parent && row->parent->block==71 &&
                     row->parent->kind==DOLLY_VET_UNDELETE_DIRECTORY;
    }
    assert(retained && unresolved);
    dolly_vet_undelete_tree_close(e.tree);
}

typedef struct Delivered {
    unsigned called, valid, size, staged, chunks, interrupted, target_error;
    unsigned fail_chunk;
    Fixture *stop_after_write;
    unsigned char payload[73u*BS], temp[73u*BS];
} Delivered;

static int stage_recovery(void *ctx,unsigned i,const unsigned char *p,uint32_t n) {
    Delivered *d=ctx;
    assert(i==d->called && n && n<=BS && n<=sizeof(d->temp)-d->staged);
    ++d->chunks;
    if(d->chunks==d->fail_chunk)return 0;
    memcpy(d->temp+d->staged,p,n);
    d->staged+=n;
    if(d->stop_after_write)d->stop_after_write->stop_in_history=1;
    return 1;
}

static void collect_recovery(void *ctx,unsigned i,DollyVetUndeleteResult r) {
    Delivered *d=ctx;
    assert(i==d->called);
    if(r==DOLLY_VET_UNDELETE_INTERRUPTED)++d->interrupted;
    else ++d->called;
    if(r==DOLLY_VET_UNDELETE_VERIFIED) {
        assert(d->staged>0);
        memcpy(d->payload,d->temp,d->staged);
        d->size=d->staged;
        ++d->valid;
    }
    if(r==DOLLY_VET_UNDELETE_TARGET_ERROR)++d->target_error;
    d->staged=0;
}

static DollyVetReport recover_fixture(Fixture *f,const DollyVetLayout *layout,
                                      const DollyVetUndeleteRequest *q,unsigned n,Delivered *d) {
    f->history=1;
    const DollyVetHooks h={f,poll,line};
    DollyBlockSource *source=NULL;
    memcpy(original,data,sizeof(data));
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    const DollyVetUndeleteSink sink={d,stage_recovery,collect_recovery};
    DollyVetReport r=dolly_vet_undelete_read(source,layout,&h,q,n,&sink);
    assert(!d->staged);
    dolly_block_close(source);
    assert(memcmp(original,data,sizeof(data))==0);
    return r;
}

static void verify_undelete_read(void) {
    fixture(0,DOS0);
    historic_dir(74,ROOT,"Archive");
    const unsigned refs[]={84,85};
    orphan(80,500,refs,2);put(block(80),125,74);sum(block(80),5,128);
    unsigned char *p=block(84);
    put(p,0,8);put(p,1,80);put(p,2,1);put(p,3,488);put(p,4,85);
    memset(p+24,'X',488);sum(p,5,128);
    p=block(85);
    put(p,0,8);put(p,1,80);put(p,2,2);put(p,3,12);
    memset(p+24,'Y',12);sum(p,5,128);
    Fixture f=init(NB);Evidence e={0};
    const DollyVetHistoryReport history=run_history(&f,&e);
    assert(history.complete && e.count==1 && e.found.ofs_verified==2);
    const DollyVetUndeleteRequest q[]={{80,e.found.stamp},{80,e.found.stamp^1u}};
    f=init(NB);Delivered d={0};
    DollyVetReport r=recover_fixture(&f,&history.layout,q,2,&d);
    assert(r.outcome==DOLLY_VET_CHECKED && d.called==2 && d.valid==1 && d.size==500);
    for(unsigned i=0;i<500;++i)assert(d.payload[i]==(i<488?'X':'Y'));

    /* Even structurally valid but changed source bytes or directory
     * metadata from after selection must not be copied. */
    block(85)[24]='Z';sum(block(85),5,128);
    f=init(NB);d=(Delivered){0};r=recover_fixture(&f,&history.layout,q,1,&d);
    assert(r.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
    block(85)[24]='Y';sum(block(85),5,128);
    historic_dir(74,ROOT,"Renamed");
    f=init(NB);d=(Delivered){0};r=recover_fixture(&f,&history.layout,q,1,&d);
    assert(r.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
    historic_dir(74,ROOT,"Archive");
    used(85,1);
    f=init(NB);d=(Delivered){0};r=recover_fixture(&f,&history.layout,q,1,&d);
    assert(r.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
    used(85,0);
    f=init(NB);f.stop_in_history=1;d=(Delivered){0};r=recover_fixture(&f,&history.layout,q,1,&d);
    assert(r.outcome==DOLLY_VET_STOPPED && !d.called);
}

static void verify_ffs_undelete_read(void) {
    for(uint32_t dos=DOS0+1u;dos<=DOS0+3u;dos+=2u) {
        fixture(0,dos);
        const unsigned refs[]={84,85}, reused[]={86,PAYLOAD};
        orphan(80,713,refs,2);
        orphan(81,800,reused,2);
        memset(block(84),'A',BS);
        memset(block(85),'B',BS);
        Fixture f=init(NB);
        Evidence e={.tree=dolly_vet_undelete_tree_open()};
        assert(e.tree);
        const DollyVetHistoryReport h=run_history(&f,&e);
        assert(h.complete && e.count==2 && e.found.current_data==1 && e.found.ffs_sampled==1);
        assert(dolly_vet_undelete_tree_seal(e.tree));
        assert(dolly_vet_undelete_tree_rows(e.tree)==2);
        const DollyVetUndeleteRow *good=dolly_vet_undelete_tree_row(e.tree,0);
        const DollyVetUndeleteRow *bad=dolly_vet_undelete_tree_row(e.tree,1);
        assert(good && good->block==80 && good->recoverable);
        assert(bad && bad->block==81 && !bad->recoverable);
        const DollyVetUndeleteRequest q[]={{80,good->stamp},{81,bad->stamp}};
        dolly_vet_undelete_tree_close(e.tree);

        f=init(NB);Delivered d={0};
        DollyVetReport r=recover_fixture(&f,&h.layout,q,2,&d);
        assert(r.outcome==DOLLY_VET_CHECKED && d.called==2 && d.valid==1 && d.size==713);
        for(unsigned i=0;i<d.size;++i)assert(d.payload[i]==(i<512?'A':'B'));

        block(85)[50]='C'; /* Stays free; the raw contents changed. */
        f=init(NB);d=(Delivered){0};r=recover_fixture(&f,&h.layout,q,1,&d);
        assert(r.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
        block(85)[50]='B';
        used(84,1); /* Occupied but now detached from the directory tree. */
        f=init(NB);d=(Delivered){0};r=recover_fixture(&f,&h.layout,q,1,&d);
        assert(r.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
        used(84,0);
        f=init(NB);f.bad_block=85;d=(Delivered){0};r=recover_fixture(&f,&h.layout,q,1,&d);
        assert(r.outcome==DOLLY_VET_INCOMPLETE && !d.called && !d.valid &&
               d.interrupted==1 && d.chunks==1);
        f=init(NB);d=(Delivered){.fail_chunk=2};r=recover_fixture(&f,&h.layout,q,1,&d);
        assert(r.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid &&
               d.target_error==1 && d.chunks==2);
        f=init(NB);d=(Delivered){.stop_after_write=&f};r=recover_fixture(&f,&h.layout,q,1,&d);
        assert(r.outcome==DOLLY_VET_STOPPED && !d.called && !d.valid &&
               d.interrupted==1 && d.chunks==1);
    }
}

static void verify_ffs_extension_chain(void) {
    enum { HEADER=6, EXT=7, FIRST=8, TAIL=111, LENGTH=72*BS+49 };
    unsigned refs[72],n=0;
    for(unsigned b=FIRST;n<72u;++b)
        if(b<ROOT || b>PAYLOAD)refs[n++]=b;
    fixture(0,DOS0+1u);
    orphan(HEADER,LENGTH,refs,72);
    unsigned char *h=block(HEADER),*x=block(EXT);
    put(h,126,EXT);sum(h,5,128);
    put(x,0,16);put(x,1,EXT);put(x,2,1);put(x,77,TAIL);
    put(x,125,HEADER);put(x,127,UINT32_MAX-2u);sum(x,5,128);
    for(unsigned i=0;i<72u;++i)memset(block(refs[i]),(int)i,BS);
    memset(block(TAIL),72,BS);
    Evidence e={0};Fixture f=init(NB);
    const DollyVetHistoryReport r=run_history(&f,&e);
    assert(r.complete && e.count==1 && e.found.data_blocks==73 && e.found.ffs_sampled==73);
    assert(e.found.references[71].block==refs[71] && e.found.references[72].block==TAIL);
    const DollyVetUndeleteRequest q={HEADER,e.found.stamp};
    Delivered d={0};
    f=init(NB);DollyVetReport a=recover_fixture(&f,&r.layout,&q,1,&d);
    assert(a.outcome==DOLLY_VET_CHECKED && d.called==1 && d.valid==1 && d.size==LENGTH);
    for(unsigned i=0;i<d.size;++i)assert(d.payload[i]==i/BS);

    used(EXT,1);
    e=(Evidence){0};f=init(NB);
    assert(run_history(&f,&e).complete && e.count==1 && e.found.data_blocks==0);
    f=init(NB);d=(Delivered){0};a=recover_fixture(&f,&r.layout,&q,1,&d);
    assert(a.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
    used(EXT,0);

    put(x,77,refs[0]);sum(x,5,128); /* Data pointer duplicated across headers. */
    e=(Evidence){0};f=init(NB);
    assert(run_history(&f,&e).complete && e.count==1 && e.found.data_blocks==0);
    put(x,77,TAIL);put(x,126,EXT);sum(x,5,128); /* Self cycle. */
    e=(Evidence){0};f=init(NB);
    assert(run_history(&f,&e).complete && e.count==1 && e.found.data_blocks==0);
    put(x,126,0);put(x,125,ROOT);sum(x,5,128); /* Wrong owner. */
    e=(Evidence){0};f=init(NB);
    assert(run_history(&f,&e).complete && e.count==1 && e.found.data_blocks==0);
    put(x,125,HEADER);sum(x,5,128);block(TAIL)[48]='X';
    f=init(NB);d=(Delivered){0};a=recover_fixture(&f,&r.layout,&q,1,&d);
    assert(a.outcome==DOLLY_VET_CHECKED && d.called==1 && !d.valid);
}


/* Unformat may surface a long OFS file only when the extension
 * metadata and the full linked data sequence corroborate it. */
static void verify_unformat_ofs_extension(void) {
    enum { HEADER=6, EXT=7, FIRST=8, TAIL=111, PAY=488, LENGTH=72*PAY+49 };
    unsigned refs[73],n=0;
    for(unsigned b=FIRST;n<72u;++b)
        if(b<ROOT || b>PAYLOAD)refs[n++]=b;
    refs[72]=TAIL;
    fixture(0,DOS0);
    orphan(HEADER,LENGTH,refs,72u);
    unsigned char *h=block(HEADER),*x=block(EXT);
    put(h,126,EXT);sum(h,5,128);
    put(x,0,16);put(x,1,EXT);put(x,2,1);put(x,77,TAIL);
    put(x,125,HEADER);put(x,127,UINT32_MAX-2u);sum(x,5,128);
    for(unsigned i=0;i<73u;++i) {
        unsigned char *b=block(refs[i]);
        memset(b,0,BS);put(b,0,8u);put(b,1,HEADER);put(b,2,i+1u);
        put(b,3,i==72u?49u:PAY);put(b,4,i==72u?0u:refs[i+1u]);sum(b,5,128);
    }
    Evidence e={0};Fixture f=init(NB);
    assert(run_history(&f,&e).complete && !e.count); /* Ordinary Undelete unchanged. */
    f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1 && e.found.ofs_verified==73u &&
           dolly_vet_history_exportable(&e.found));
    block(TAIL)[24]^=1u;e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1 && e.found.ofs_verified==72u &&
           !dolly_vet_history_exportable(&e.found));
    put(x,125,ROOT);sum(x,5,128);e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && !e.count);
}

static void verify_unformat_empty_file(uint32_t type) {
    enum { HEADER=80, DRAWER=70 };
    fixture(0,type);
    historic_dir(DRAWER,ROOT,"Archive");
    file_in(HEADER,DRAWER,"Empty");
    unsigned char *h=block(HEADER);
    put(h,2,0);put(h,4,0);put(h,77,0);put(h,81,0);sum(h,5,128);
    Evidence e={0};
    Fixture f=init(NB);
    assert(run_history(&f,&e).complete && !e.count); /* Ordinary Undelete unchanged. */
    e.tree=dolly_vet_undelete_tree_open();
    f=init(NB);
    assert(e.tree && run_history_mode(&f,&e,1).complete && e.count==1u &&
           !e.found.size && !e.found.data_blocks && !dolly_vet_history_exportable(&e.found) &&
           e.found.path.depth==1u && !e.found.path.unresolved);
    assert(dolly_vet_undelete_tree_seal(e.tree) && dolly_vet_undelete_tree_rows(e.tree)==2u);
    const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(e.tree,1u);
    assert(r && r->recoverable && !r->size && r->block==HEADER && r->parent &&
           !strcmp(r->name,"Empty") && !strcmp(r->parent->name,"Archive"));
    dolly_vet_undelete_tree_close(e.tree);

    const unsigned words[]={2u,4u,6u,77u,126u};
    for(unsigned i=0;i<sizeof(words)/sizeof(words[0]);++i) {
        put(h,words[i],120u);sum(h,5,128);
        f=init(NB);e=(Evidence){0};
        assert(run_history_mode(&f,&e,1).complete && !e.count);
        put(h,words[i],0u);
    }
    put(h,125,ROOT);sum(h,5,128);
    f=init(NB);e=(Evidence){0};
    assert(run_history_mode(&f,&e,1).complete && !e.count);
    put(h,125,71u);sum(h,5,128);
    f=init(NB);e=(Evidence){0};
    assert(run_history_mode(&f,&e,1).complete && !e.count); /* Missing parent. */
}

static void verify_unformat_root_empty_tail(void) {
    enum { LEAD=80, TAIL=81, DATA=84 };
    const unsigned refs[]={DATA};
    fixture(0,DOS0);
    orphan(LEAD,1u,refs,1u);orphan(TAIL,0u,refs,0u);
    unsigned char *h=block(LEAD),*t=block(TAIL),*d=block(DATA);
    memcpy(h+432,"\002AN",3u);memcpy(t+432,"\002BA",3u);
    put(h,124u,TAIL);sum(h,5u,128u);
    put(t,4u,0u);sum(t,5u,128u);
    put(d,0u,8u);put(d,1u,LEAD);put(d,2u,1u);put(d,3u,1u);sum(d,5u,128u);
    Fixture f=init(NB);
    Evidence e={0};
    assert(run_history(&f,&e).complete && e.count==1u && e.found.header==LEAD);
    e=(Evidence){.tree=dolly_vet_undelete_tree_open()};f=init(NB);
    assert(e.tree && run_history_mode(&f,&e,1).complete && e.count==2u &&
           e.found.header==TAIL && !e.found.size && !e.found.path.depth &&
           !dolly_vet_history_exportable(&e.found));
    assert(dolly_vet_undelete_tree_seal(e.tree) && dolly_vet_undelete_tree_rows(e.tree)==2u);
    const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(e.tree,1u);
    assert(r && r->block==TAIL && r->recoverable && !r->parent && !strcmp(r->name,"BA"));
    dolly_vet_undelete_tree_close(e.tree);

    put(d,1u,TAIL);sum(d,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1u && e.found.header==LEAD);
    put(d,1u,LEAD);sum(d,5u,128u);
    memcpy(t+432,"\005OTHER",6u);sum(t,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1u && e.found.header==LEAD);
    memcpy(t+432,"\002BA",3u);put(t,124u,LEAD);sum(t,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1u && e.found.header==LEAD);
}

static void verify_unformat_ffs_root_drawer_tail(void) {
    enum { DRAWER=70, CHILD=80, TAIL=81 };
    fixture(0,DOS0+1u);
    historic_dir(DRAWER,ROOT,"AN");
    file_in(CHILD,DRAWER,"AN");
    file_in(TAIL,ROOT,"BA");
    unsigned char *dir=block(DRAWER),*child=block(CHILD),*tail=block(TAIL);
    /* Both two-letter names hash to the same bucket. */
    unsigned bucket=((2u*13u+'A')*13u+'N')%72u;
    put(dir,6u+bucket,CHILD);put(dir,124u,TAIL);sum(dir,5u,128u);
    put(child,2u,0u);put(child,4u,0u);put(child,77u,0u);put(child,81u,0u);sum(child,5u,128u);
    put(tail,2u,0u);put(tail,4u,0u);put(tail,77u,0u);put(tail,81u,0u);sum(tail,5u,128u);
    Fixture f=init(NB);
    Evidence e={0};
    assert(run_history(&f,&e).complete && !e.count);
    f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==2u && e.found.header==TAIL &&
           !e.found.size && !e.found.path.depth && !dolly_vet_history_exportable(&e.found));
    enum { SECOND=82 };
    unsigned char *second=block(SECOND);
    memcpy(second,tail,BS);put(second,1u,SECOND);
    memcpy(second+432,"\002FU",3u);sum(second,5u,128u);
    put(tail,124u,SECOND);sum(tail,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==3u && e.found.header==SECOND);
    put(second,124u,TAIL);sum(second,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1u && e.found.header==CHILD);
    put(tail,124u,0u);sum(tail,5u,128u);
    put(dir,6u+bucket,0u);sum(dir,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1u && e.found.header==CHILD);
    put(dir,6u+bucket,CHILD);sum(dir,5u,128u);
    memcpy(tail+432,"\005OTHER",6u);sum(tail,5u,128u);
    e=(Evidence){0};f=init(NB);
    assert(run_history_mode(&f,&e,1).complete && e.count==1u && e.found.header==CHILD);
}

/* Live LNFS comment and directory-cache blocks must be classified as
 * metadata, not mistaken for historical data belonging to a deleted file. */
static void verify_modern_history_metadata(void) {
    unsigned ref=LN_COMMENT;
    fixture_long(DOS0+7u,DIR);
    orphan(80,BS,&ref,1);
    put(block(80),125,DIR);
    file_nac(80,107,0,81); /* The old external comment is not needed for data recovery. */
    Fixture f=init(NB);Evidence e={0};
    DollyVetHistoryReport r=run_history(&f,&e);
    assert(r.complete && e.count==1 && e.found.current_metadata==1 && !e.found.ffs_sampled);
    assert(e.found.references[0].role==DOLLY_VET_HISTORY_METADATA);
    assert(strlen(e.found.name)==107 && e.found.path.depth==1 &&
           !e.found.path.unresolved && strlen(e.found.path.dir[0].name)==107);

    fixture_cache(DOS0+5u);
    ref=DIRCACHE;
    orphan(80,BS,&ref,1);
    put(block(80),125,DIR);sum(block(80),5,128);
    f=init(NB);e=(Evidence){0};r=run_history(&f,&e);
    assert(r.complete && e.count==1 && e.found.current_metadata==1 && !e.found.ffs_sampled);
    assert(e.found.references[0].role==DOLLY_VET_HISTORY_METADATA);
    assert(e.found.path.depth==1 && !e.found.path.unresolved && e.found.path.dir[0].block==DIR);
}

typedef struct LongRecovery {
    DollyVetUndeleteRequest request;
    FILE *expected;
    unsigned candidates,staged,finished;
    int stop;
    DollyVetUndeleteResult result;
} LongRecovery;

static void remember_long_recovery(void *ctx,const DollyVetHistoryCandidate *candidate) {
    LongRecovery *l=ctx;
    assert(candidate->size>2u*1024u*1024u);
    assert(candidate->data_blocks==candidate->ffs_sampled);
    l->request=(DollyVetUndeleteRequest){candidate->header,candidate->stamp};
    ++l->candidates;
}
static int long_progress(void *ctx,DollyVetStage stage,uint64_t bytes) {
    (void)stage;(void)bytes;
    const LongRecovery *l=ctx;
    return !l->stop || l->staged<2049u;
}
static int validate_long_payload(void *ctx,unsigned i,const unsigned char *p,uint32_t n) {
    LongRecovery *l=ctx;
    unsigned char ref[BS];
    assert(i==0 && n<=BS && fread(ref,1,n,l->expected)==n && !memcmp(ref,p,n));
    ++l->staged;
    return 1;
}
static void finish_long_payload(void *ctx,unsigned i,DollyVetUndeleteResult result) {
    LongRecovery *l=ctx;
    assert(i==0 && !l->finished++);
    l->result=result;
}
static void verify_long_payload(const char *image,const char *reference) {
    LongRecovery l={0};
    DollyBlockSource *source=NULL;
    assert(dolly_block_open_file(image,&source)==DOLLY_BLOCK_OK);
    l.expected=fopen(reference,"rb");
    assert(l.expected);
    const DollyVetHistoryReport h=dolly_vet_history_image_pick(
        source,NULL,NULL,NULL,remember_long_recovery,&l);
    assert(h.complete && l.candidates==1);
    const DollyVetHooks hooks={&l,long_progress,NULL};
    const DollyVetUndeleteSink sink={&l,validate_long_payload,finish_long_payload};
    DollyVetReport r=dolly_vet_undelete_read(source,&h.layout,&hooks,&l.request,1,&sink);
    assert(r.outcome==DOLLY_VET_CHECKED && l.finished==1 &&
           l.result==DOLLY_VET_UNDELETE_VERIFIED && fgetc(l.expected)==EOF && !ferror(l.expected));
    l.stop=1;l.finished=l.staged=0;
    rewind(l.expected);
    r=dolly_vet_undelete_read(source,&h.layout,&hooks,&l.request,1,&sink);
    assert(r.outcome==DOLLY_VET_STOPPED && l.finished==1 &&
           l.result==DOLLY_VET_UNDELETE_INTERRUPTED && l.staged==2049u);
    fclose(l.expected);
    dolly_block_close(source);
}

typedef struct SectorCommit {
    unsigned char data[BS];
    uint64_t offset;
    int online,flush_ok,no_read,fail_write,damage_write;
    unsigned writes;
} SectorCommit;
static int sector_idle(void *p) {return ((SectorCommit *)p)->online;}
static int sector_flush(void *p) {return ((SectorCommit *)p)->flush_ok;}
static int sector_read(void *p,uint64_t off,void *buf,size_t n) {
    SectorCommit *d=p;
    assert(off==d->offset && n==BS);
    if(!d->no_read)memcpy(buf,d->data,n);
    return 1;
}
static int sector_write(void *p,uint64_t off,const void *buf,size_t n) {
    SectorCommit *d=p;
    assert(off==d->offset && n==BS);
    ++d->writes;
    memcpy(d->data,buf,n);
    if(d->damage_write)d->data[30]^=1u;
    return !d->fail_write;
}
static void verify_sector_commit(const DollyVetRootChecksumPlan *plan) {
    SectorCommit d={.offset=plan->offset,.online=1,.flush_ok=1};
    const DollyVetSectorIO io={&d,sector_idle,sector_flush,sector_read,sector_write};
    memcpy(d.data,plan->before,BS);
    assert(dolly_vet_root_sector_write(plan,&io,0,0)==DOLLY_VET_SECTOR_REFUSED);
    d.online=0;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_REFUSED);
    d.online=1;d.flush_ok=0;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_REFUSED);
    d.flush_ok=1;d.no_read=1;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_REFUSED);
    d.no_read=0;d.data[30]^=1u;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_REFUSED);
    assert(d.writes==0);
    d.data[30]^=1u;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!memcmp(d.data,plan->after,BS) && d.writes==1);
    d.data[30]^=1u;
    assert(dolly_vet_root_sector_write(plan,&io,1,1)==DOLLY_VET_SECTOR_REFUSED && d.writes==1);
    d.data[30]^=1u;
    assert(dolly_vet_root_sector_write(plan,&io,1,1)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!memcmp(d.data,plan->before,BS) && d.writes==2);
    d.damage_write=1;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_UNCERTAIN);
    assert(dolly_vet_root_sector_write(plan,&io,1,1)==DOLLY_VET_SECTOR_REFUSED && d.writes==3);
    memcpy(d.data,plan->before,BS);d.damage_write=0;d.fail_write=1;
    assert(dolly_vet_root_sector_write(plan,&io,1,0)==DOLLY_VET_SECTOR_UNCERTAIN);
    assert(d.writes==4); /* A failed driver status can still have changed the disk. */
}
static int cancel_vet_hash(void *unused,uint64_t checked) {
    (void)unused;
    return checked==0;
}
static void verify_persistent_journal(DollyBlockSource *source,const DollyVetLayout *layout,
                                      const DollyVetRootChecksumPlan *plan) {
    unsigned char packet[DOLLY_VET_JOURNAL_BYTES];
    DollyVetJournal j={.plan=*plan,.layout=*layout,
                      .disk_bytes=(uint32_t)dolly_block_size(source),
                      .map_crc=UINT32_C(0xc5bcd600),.endpoint="scsi.device / Unit 0"};
    DollyVetJournal read={0};
    uint64_t live_root=UINT64_MAX;
    uint32_t other=0;
    assert(dolly_vet_root_sector_offset(source,layout,&live_root) && live_root==plan->offset);
    assert(dolly_vet_journal_disk_crc(source,plan,0,NULL,NULL,&j.disk_crc));
    assert(!dolly_vet_journal_disk_crc(source,plan,1,NULL,NULL,&other));
    assert(!dolly_vet_journal_disk_crc(source,plan,0,cancel_vet_hash,NULL,&other));
    assert(dolly_vet_journal_encode(&j,packet,sizeof(packet)));
    assert(dolly_vet_journal_decode(packet,sizeof(packet),&read));
    assert(read.disk_crc==j.disk_crc && read.map_crc==j.map_crc && read.disk_bytes==j.disk_bytes);
    assert(read.layout.start==layout->start && read.layout.length==layout->length &&
           read.layout.reserved==layout->reserved && read.layout.dos_type==layout->dos_type);
    assert(!strcmp(read.endpoint,j.endpoint) && read.plan.offset==plan->offset);
    assert(!memcmp(read.plan.before,plan->before,BS) && !memcmp(read.plan.after,plan->after,BS));
    assert(!dolly_vet_journal_decode(packet,sizeof(packet)-1u,&read));
    packet[1500]^=1u;
    assert(!dolly_vet_journal_decode(packet,sizeof(packet),&read));
    packet[1500]^=1u;
    packet[3]='1';
    assert(!dolly_vet_journal_decode(packet,sizeof(packet),&read));
    j.plan.offset=layout->start;
    assert(!dolly_vet_journal_encode(&j,packet,sizeof(packet)));
    memcpy(data+(size_t)plan->offset,plan->after,BS);
    assert(dolly_vet_journal_disk_crc(source,plan,1,NULL,NULL,&other) && other==j.disk_crc);
    data[8]^=1u; /* identically sized peer, exact same repaired root sector */
    assert(dolly_vet_journal_disk_crc(source,plan,1,NULL,NULL,&other) && other!=j.disk_crc);
    data[8]^=1u;
    memcpy(data+(size_t)plan->offset,plan->before,BS);
}

static void verify_root_checksum_plan(void) {
    DollyBlockSource *source=NULL;
    const DollyVetLayout layout={START*BS,NB*BS,BS,2,DOS0+1u};
    DollyVetRootChecksumPlan plan;
    Fixture f=init(NB+START);
    const DollyVetHooks hooks={&f,poll,line};
    fixture(START,DOS0+1u);
    unsigned char *root=fs(START,ROOT);
    unsigned char *map=fs(START,MAP);
    const uint32_t checksum=word(root,5);
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_vet_repair_root_checksum(source,&layout,&hooks,&plan)); /* already valid */
    put(root,5,checksum^UINT32_C(0x00010000));
    memcpy(original,data,sizeof(data));
    assert(dolly_vet_repair_root_checksum(source,&layout,&hooks,&plan));
    assert(plan.offset==(START+ROOT)*BS && word(plan.after,5)==checksum);
    assert(!memcmp(plan.before,root,BS) && !memcmp(original,data,sizeof(data)));
    for(unsigned i=0;i<BS;++i)if(i<20u || i>23u)assert(plan.before[i]==plan.after[i]);
    verify_sector_commit(&plan);
    verify_persistent_journal(source,&layout,&plan);
    f.cancel_after=1;
    assert(!dolly_vet_repair_root_checksum(source,&layout,&hooks,&plan));
    f.cancel_after=0;
    put(map,0,word(map,0)^1u);
    assert(!dolly_vet_repair_root_checksum(source,&layout,&hooks,&plan)); /* second issue */
    sum(map,0,128);
    put(root,3,71); /* malformed structure is not a checksum-only fix */
    assert(!dolly_vet_repair_root_checksum(source,&layout,&hooks,&plan));
    dolly_block_close(source);
}

static void verify_bitmap_rebuild(void) {
    DollyBlockSource *source=NULL;
    DollyVetBitmapPlan p={0};
    DollyVetLayout layout={0,NB*BS,BS,2,DOS0+1u};
    Fixture f=init(NB);
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    for(unsigned flag=0;flag<2u;++flag) {
        fixture(0,DOS0+1u);
        block(PAYLOAD)[87]=0xa5;
        memcpy(original,data,sizeof(data));
        used(PAYLOAD,0);used(PAYLOAD+1u,1);
        if(flag){put(block(ROOT),78,0);sum(block(ROOT),5,128);}
        const DollyVetReport old=dolly_vet_volume(source,&layout,&hooks);
        assert(old.outcome==DOLLY_VET_FINDINGS);
        assert(dolly_vet_bitmap_plan(source,&layout,&hooks,&p));
        assert(p.count==flag+1u && p.newly_used==1u && p.newly_free==1u);
        assert(p.invalid_bitmap==(int)flag && p.patches[0].offset==MAP*BS);
        assert(!memcmp(p.patches[0].before,block(MAP),BS) && block(PAYLOAD)[87]==0xa5);
        for(unsigned i=0;i<p.count;++i)
            memcpy(data+(size_t)p.patches[i].offset,p.patches[i].after,BS);
        assert(!memcmp(data,original,sizeof(data)));
        dolly_vet_bitmap_plan_free(&p);
        assert(dolly_vet_bitmap_plan(source,&layout,&hooks,&p) && p.count==0u);
        dolly_vet_bitmap_plan_free(&p);
    }
    put(block(MAP),0,word(block(MAP),0)^1u);
    assert(dolly_vet_bitmap_plan(source,&layout,&hooks,&p));
    assert(p.invalid_bitmap && p.count==1u && !memcmp(p.patches[0].after,original+MAP*BS,BS));
    dolly_vet_bitmap_plan_free(&p);
    f.cancel_after=1u;
    assert(!dolly_vet_bitmap_plan(source,&layout,&hooks,&p) && !p.patches);
    f.cancel_after=0u;
    put(block(FILEHDR),125,ROOT); /* defective parent even with correct checksum */
    sum(block(FILEHDR),5,128);
    assert(!dolly_vet_bitmap_plan(source,&layout,&hooks,&p) && !p.patches);
    fixture(0,DOS0+1u);
    put(block(ROOT),80,MAP);sum(block(ROOT),5,128); /* extra bitmap pointer */
    assert(!dolly_vet_bitmap_plan(source,&layout,&hooks,&p));
    fixture(0,DOS0+1u);
    put(block(FILEHDR),127,3u);sum(block(FILEHDR),5,128); /* unmodeled hard/soft link */
    assert(!dolly_vet_bitmap_plan(source,&layout,&hooks,&p));
    fixture(0,DOS0);
    layout.dos_type=DOS0;
    put(block(PAYLOAD),0,8u);put(block(PAYLOAD),1,FILEHDR);put(block(PAYLOAD),2,1u);
    put(block(PAYLOAD),3,1u);sum(block(PAYLOAD),5,128);
    used(PAYLOAD,0);
    assert(dolly_vet_bitmap_plan(source,&layout,&hooks,&p) && p.count==1u);
    dolly_vet_bitmap_plan_free(&p);
    put(block(PAYLOAD),1,DIR);sum(block(PAYLOAD),5,128);
    assert(!dolly_vet_bitmap_plan(source,&layout,&hooks,&p)); /* OFS chain owner invalid */
    fixture(0,DOS0+4u);layout.dos_type=DOS0+4u;
    assert(!dolly_vet_bitmap_plan(source,&layout,&hooks,&p));
    dolly_block_close(source);
}

static DollyBlockReadResult get_large_bitmap(void *raw,uint64_t off,void *dst,size_t bytes) {
    memcpy(dst,(unsigned char *)raw+(size_t)off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
typedef struct BitmapTransaction {
    unsigned char *disk;
    uint64_t root;
    unsigned writes,flushed,fail_at;
    int fail_kind,staged,online,session_only,special;
} BitmapTransaction;
static int bitmap_tx_idle(void *p) {return ((BitmapTransaction *)p)->online;}
static int bitmap_tx_read(void *p,uint64_t off,void *dst,size_t n) {
    BitmapTransaction *tx=p;
    assert(n==BS);
    memcpy(dst,tx->disk+(size_t)off,n);
    return 1;
}
static int bitmap_tx_flush(void *p) {
    BitmapTransaction *tx=p;
    if(tx->staged && tx->writes==tx->fail_at && tx->fail_kind==3)return 0;
    tx->flushed=tx->writes;tx->staged=0;
    return 1;
}
static int bitmap_tx_write(void *p,uint64_t off,const void *src,size_t n) {
    BitmapTransaction *tx=p;
    assert(n==BS && !tx->staged && tx->flushed==tx->writes);
    if(!tx->special && off!=tx->root)
        assert(word(tx->disk+tx->root,78u)==(tx->session_only?UINT32_MAX:0u));
    tx->staged=1;
    const int fail=++tx->writes==tx->fail_at;
    if(fail && tx->fail_kind==1)return 0;
    memcpy(tx->disk+(size_t)off,src,n);
    if(fail && tx->fail_kind==4)tx->disk[(size_t)off+493u]^=1u;
    return !(fail && tx->fail_kind==2);
}
static void verify_bitmap_transaction(unsigned char *volume,unsigned blocks,DollyVetLayout layout) {
    const unsigned prefix=64u*BS,bytes=prefix+blocks*BS;
    unsigned char *raw=malloc(bytes),*original_disk=malloc(bytes),*repaired=malloc(bytes);
    DollyVetBitmapJournal *j=malloc(sizeof(*j)),*loaded=malloc(sizeof(*loaded));
    assert(raw && original_disk && repaired && j && loaded);
    memset(raw,0x33,prefix);
    memcpy(raw+prefix,volume,blocks*BS);
    layout.start=prefix;
    DollyBlockSource *s=NULL;
    assert(dolly_block_open_backend(bytes,get_large_bitmap,close_noop,raw,&s)==DOLLY_BLOCK_OK);
    for(unsigned dirty=0;dirty<=1;++dirty) {
        memcpy(raw+prefix,volume,blocks*BS);
        if(dirty) {put(raw+prefix+ROOT*BS,78u,0);sum(raw+prefix+ROOT*BS,5,128);}
        memcpy(original_disk,raw,bytes);
        DollyVetBitmapPlan p={0};
        assert(dolly_vet_bitmap_plan(s,&layout,NULL,&p) && p.count==2u+dirty);
        assert(dolly_vet_bitmap_journal_build(s,&layout,&p,"scsi.device / Unit 1",77u,j));
        dolly_vet_bitmap_plan_free(&p);
        assert(j->count==2 && j->disk_bytes==bytes);
        assert(dolly_vet_bitmap_disk_crc(s,j,0,NULL,NULL,&j->disk_crc));
        const size_t size=dolly_vet_bitmap_journal_size(j);
        unsigned char *packet=malloc(size);
        assert(packet && dolly_vet_bitmap_journal_encode(j,packet,size) &&
               dolly_vet_bitmap_journal_decode(packet,size,loaded));
        assert(loaded->disk_crc==j->disk_crc && loaded->map_crc==77u &&
               loaded->root.offset==prefix+ROOT*BS && loaded->page[1].offset==j->page[1].offset);
        assert(!dolly_vet_bitmap_journal_decode(packet,size-1u,loaded));
        packet[size-1u]^=1u;
        assert(!dolly_vet_bitmap_journal_decode(packet,size,loaded));
        packet[size-1u]^=1u;
        assert(dolly_vet_bitmap_journal_decode(packet,size,loaded));
        free(packet);
        BitmapTransaction tx={.disk=raw,.root=loaded->root.offset,.online=1};
        const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,0,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,0,cancel_vet_hash,NULL)==DOLLY_VET_SECTOR_REFUSED);
        tx.online=0;
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        tx.online=1;
        raw[511]^=1u;
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        raw[511]^=1u;
        assert(tx.writes==0 && !memcmp(raw,original_disk,bytes));
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(tx.writes==4u-dirty && dolly_vet_volume(s,&layout,NULL).outcome==DOLLY_VET_CHECKED);
        memcpy(repaired,raw,bytes);
        for(unsigned undo=0;undo<=1;++undo) {
            for(unsigned kind=1;kind<=3;++kind) {
                for(unsigned at=1;at<=4u-dirty;++at) {
                    memcpy(raw,undo?repaired:original_disk,bytes);
                    tx=(BitmapTransaction){.disk=raw,.root=loaded->root.offset,.online=1,
                                            .fail_at=at,.fail_kind=(int)kind};
                    assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,undo,NULL,NULL)==DOLLY_VET_SECTOR_UNCERTAIN);
                    assert(tx.writes==at);
                    /* Simulate close/reopen with only the decoded journal. */
                    tx=(BitmapTransaction){.disk=raw,.root=loaded->root.offset,.online=1};
                    assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
                    assert(!memcmp(raw,original_disk,bytes));
                }
            }
        }
        memcpy(raw,original_disk,bytes);
        tx=(BitmapTransaction){.disk=raw,.root=loaded->root.offset,.online=1,
                                .fail_at=2u-dirty,.fail_kind=4};
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_UNCERTAIN);
        tx=(BitmapTransaction){.disk=raw,.root=loaded->root.offset,.online=1};
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(tx.writes==0); /* Unknown/torn contents are not overwritten. */
        memcpy(raw,repaired,bytes);
        raw[1023]^=1u;
        assert(dolly_vet_bitmap_disk_write(s,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(tx.writes==0);
    }
    dolly_block_close(s);free(loaded);free(j);free(repaired);free(original_disk);free(raw);
}

static void verify_multipage_bitmap(void) {
    enum { BLOCKS=4128, MAP2=69, LATE_DATA=4100 };
    unsigned char *disk=calloc(BLOCKS,BS);
    assert(disk);
    fixture(0,DOS0+1u);
    memcpy(disk,data,NB*BS);
    unsigned char *root=disk+ROOT*BS,*map1=disk+MAP*BS,*map2=disk+MAP2*BS;
    unsigned char *file=disk+FILEHDR*BS;
    put(root,80,MAP2);sum(root,5,128);
    put(file,2,2u);put(file,76,LATE_DATA);put(file,81,BS+1u);
    sum(file,5,128);
    for(unsigned i=1;i<128u;++i){put(map1,i,UINT32_MAX);put(map2,i,UINT32_MAX);}
    for(unsigned b=ROOT;b<=MAP2;++b)if(b!=PAYLOAD) {
        const unsigned bit=b-2u,w=1u+bit/32u;
        put(map1,w,word(map1,w)&~(UINT32_C(1)<<(bit%32u)));
    }
    sum(map1,0,128);sum(map2,0,128);
    DollyBlockSource *src=NULL;
    DollyVetBitmapPlan p={0};
    const DollyVetLayout l={0,BLOCKS*BS,BS,2,DOS0+1u};
    assert(dolly_block_open_backend(BLOCKS*BS,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    verify_bitmap_transaction(disk,BLOCKS,l);
    assert(dolly_vet_bitmap_plan(src,&l,NULL,&p) && p.count==2u && p.newly_used==2u);
    assert(p.patches[0].offset==MAP*BS && p.patches[1].offset==MAP2*BS);
    for(unsigned i=0;i<p.count;++i)
        memcpy(disk+(size_t)p.patches[i].offset,p.patches[i].after,BS);
    dolly_vet_bitmap_plan_free(&p);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);
    assert(dolly_vet_bitmap_plan(src,&l,NULL,&p) && p.count==0u);
    dolly_vet_bitmap_plan_free(&p);
    dolly_block_close(src);free(disk);
}

static unsigned fixture_hash(const char *s) {
    unsigned h=(unsigned)strlen(s);
    for(;*s;++s)h=(h*13u+(unsigned)(*s-'a'+'A'))&0x7ffu;
    return h%72u;
}

static void fixture_rebuild_cache(void) {
    fixture_cache(DOS0+5u);
    put(block(ROOT),6u,0);
    put(block(ROOT),6u+fixture_hash("dir"),DIR);
    put(block(DIR),6u,0);
    put(block(DIR),6u+fixture_hash("file"),FILEHDR);
    sum(block(ROOT),5u,128u);
    sum(block(DIR),5u,128u);
}

static void verify_cache_rebuild(void) {
    DollyBlockSource *src=NULL;
    DollyVetCachePlan p={0};
    const DollyVetLayout l={0,NB*BS,BS,2,DOS0+5u};
    Fixture f=init(NB);
    const DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&src)==DOLLY_BLOCK_OK);
    fixture_rebuild_cache();
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    memcpy(original,data,sizeof(data));
    /* Broken checksums in two already-owned cache blocks of one chain. */
    block(ROOTCACHE)[31]^=4;block(TAILCACHE)[40]^=1;
    assert(dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p));
    assert(p.directory==ROOT && p.count==2u && p.patches[0].offset==ROOTCACHE*BS &&
           p.patches[1].offset==TAILCACHE*BS);
    for(unsigned i=0;i<p.count;++i) {
        const DollyVetRootChecksumPlan *patch=&p.patches[i];
        assert(!memcmp(data+patch->offset,patch->before,BS));
        memcpy(data+patch->offset,patch->after,BS);
    }
    assert(!memcmp(original,data,sizeof(data)));
    dolly_vet_cache_plan_free(&p);
    assert(dolly_vet_volume(src,&l,&hooks).outcome==DOLLY_VET_CHECKED);

    /* Valid checksum but stale name, plus nonzero canonical metadata. */
    put(block(FILEHDR),80u,0x1234);
    put(block(FILEHDR),105u,4242u);put(block(FILEHDR),106u,132u);put(block(FILEHDR),107u,45u);
    memcpy(block(FILEHDR)+328u,"\003abc",4);sum(block(FILEHDR),5u,128u);
    block(DIRCACHE)[24u+24u]='F';sum(block(DIRCACHE),5u,128u);
    assert(dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && p.directory==DIR && p.count==1u);
    const unsigned char *rec=p.patches[0].after+24u;
    assert(p.patches[0].offset==DIRCACHE*BS && word(rec,0)==FILEHDR &&
           word(rec,1)==1u && word(rec,2)==0x1234u && rec[16]==16u &&
           rec[17]==146u && rec[19]==132u && rec[21]==45u && rec[22]==253u &&
           !memcmp(rec+23u,"\004file\003abc",9));
    dolly_vet_cache_plan_free(&p);

    fixture_rebuild_cache();put(block(ROOTCACHE),2u,DIR);sum(block(ROOTCACHE),5,128);
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    fixture_rebuild_cache();put(block(TAILCACHE),4u,ROOTCACHE);sum(block(TAILCACHE),5,128);
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    fixture_rebuild_cache();put(block(ROOT),126u,0);sum(block(ROOT),5,128);
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    fixture_rebuild_cache();block(ROOTCACHE)[31]^=4;block(DIRCACHE)[31]^=4;
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    fixture_rebuild_cache();put(block(ROOT),6u+fixture_hash("dir"),0);put(block(ROOT),6u,DIR);
    sum(block(ROOT),5,128);block(ROOTCACHE)[31]^=4;
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    fixture_rebuild_cache();block(ROOTCACHE)[31]^=4;used(TAILCACHE,0);
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    fixture_rebuild_cache();f.bad_block=ROOTCACHE;
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    f.bad_block=UINT32_MAX;fixture_rebuild_cache();block(ROOTCACHE)[31]^=4;f.cancel_after=BS;
    assert(!dolly_vet_plan_cache_rebuild(src,&l,&hooks,&p) && !p.patches);
    dolly_block_close(src);
}

static int cancel_first_copy_poll(void *context,DollyVetStage stage,uint64_t bytes) {
    unsigned *calls=context;
    (void)stage;(void)bytes;
    return ++*calls!=1u;
}

static void verify_ffs_copy_eligibility(void) {
    DollyBlockSource *source=NULL;
    Fixture f=init(NB);
    DollyVetLayout l={0,NB*BS,BS,2,DOS0+5u};
    DollyVetRootChecksumPlan single={0};
    DollyVetBitmapPlan bitmap={0};
    DollyVetCachePlan cache={0};
    DollyVetCommentDetach comment={0};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
    fixture_rebuild_cache();
    assert(dolly_vet_plan_ffs_copy(source,&l,NULL,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_NONE);
    block(DIRCACHE)[24u+24u]='F';sum(block(DIRCACHE),5,128);
    memcpy(original,data,sizeof(data));
    assert(dolly_vet_plan_ffs_copy(source,&l,NULL,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_CACHE && cache.count==1u && !bitmap.patches);
    assert(!memcmp(original,data,sizeof(data)));
    dolly_vet_cache_plan_free(&cache);
    unsigned calls=0;
    const DollyVetHooks stop={&calls,cancel_first_copy_poll,NULL};
    assert(dolly_vet_plan_ffs_copy(source,&l,&stop,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_NONE && calls==1u && !cache.patches && !bitmap.patches);
    /* Change the source between qualification and the independent replan. */
    put(block(DIRCACHE),2u,ROOT);sum(block(DIRCACHE),5,128);
    assert(dolly_vet_plan_ffs_copy(source,&l,NULL,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_NONE && !cache.patches && !bitmap.patches);
    l.dos_type=DOS0+1u;fixture(0,l.dos_type);block(ROOT)[20]^=1u;
    assert(dolly_vet_plan_ffs_copy(source,&l,NULL,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_ROOT && single.offset==ROOT*BS);
    fixture(0,l.dos_type);used(PAYLOAD,0);
    assert(dolly_vet_plan_ffs_copy(source,&l,NULL,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_BITMAP && bitmap.newly_used==1u);
    dolly_vet_bitmap_plan_free(&bitmap);
    l.dos_type=DOS0+7u;fixture_long(l.dos_type,FILEHDR);block(LN_COMMENT)[25]^=0x40;
    assert(dolly_vet_plan_ffs_copy(source,&l,NULL,&single,&bitmap,&cache,&comment)==
           DOLLY_VET_FFS_COPY_COMMENT && comment.block==LN_COMMENT);
    dolly_block_close(source);
}

static void verify_comment_detach(void) {
    DollyBlockSource *src=NULL;
    DollyVetRootChecksumPlan p;
    DollyVetCommentDetach comment;
    DollyVetLayout l={0,NB*BS,BS,2,DOS0+7u};
    Fixture f=init(NB);
    DollyVetHooks hooks={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&src)==DOLLY_BLOCK_OK);
    for(unsigned owner=DIR;owner<=FILEHDR;++owner) {
        fixture_long(DOS0+7u,owner);
        assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment) && !comment.block);
        block(LN_COMMENT)[25]^=0x40; /* uncertain text; must not fix its checksum */
        memcpy(original,data,sizeof(data));
        assert(dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
        assert(p.offset==owner*BS && comment.block==LN_COMMENT && strlen(comment.name)==107u);
        assert(!memcmp(original,data,sizeof(data)));
        assert(!memcmp(p.before,block(owner),BS));
        assert(word(p.after,110)==0u && word(p.before,110)==LN_COMMENT);
        for(unsigned i=0;i<128u;++i)
            if(i!=5u && i!=110u)assert(word(p.after,i)==word(p.before,i));
        memcpy(block(owner),p.after,BS);
        assert(!memcmp(block(MAP),original+MAP*BS,BS));
        assert(!memcmp(block(LN_COMMENT),original+LN_COMMENT*BS,BS));
        assert(!memcmp(block(PAYLOAD),original+PAYLOAD*BS,BS));
        DollyVetReport r=dolly_vet_volume(src,&l,&hooks);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.issues==0u);
        assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
    }
    fixture_long(DOS0+7u,FILEHDR);file_nac(FILEHDR,107u,0,NB);
    assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
    fixture_long(DOS0+7u,FILEHDR);file_nac(DIR,107u,0,LN_COMMENT);
    assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment)); /* shared */
    fixture_long(DOS0+7u,FILEHDR);block(LN_COMMENT)[25]^=1;used(LN_COMMENT,0);
    assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
    fixture_long(DOS0+7u,FILEHDR);block(LN_COMMENT)[25]^=1;used(PAYLOAD,0);
    assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
    fixture_long(DOS0+7u,FILEHDR);block(LN_COMMENT)[25]^=1;f.bad_block=LN_COMMENT;
    assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
    f.bad_block=UINT32_MAX;
    fixture_long(DOS0+7u,FILEHDR);block(LN_COMMENT)[25]^=1;f.cancel_after=BS;
    assert(!dolly_vet_plan_comment_detach(src,&l,&hooks,&p,&comment));
    dolly_block_close(src);
}

static void verify_newer_ffs_bitmap_transaction(void) {
    enum { PREFIX=START*BS, BYTES=(NB+START)*BS, UNCLASSIFIED=90u };
    unsigned char *disk=calloc(1,BYTES),*pristine=malloc(BYTES),*damaged=malloc(BYTES);
    DollyVetBitmapJournal *j=malloc(sizeof(*j)),*restored=malloc(sizeof(*restored));
    DollyBlockSource *src=NULL;
    assert(disk && pristine && damaged && j && restored);
    assert(dolly_block_open_backend(BYTES,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    for(unsigned type=3u;type<=7u;type+=2u) {
        const DollyVetLayout l={PREFIX,NB*BS,BS,2,DOS0+type};
        unsigned data_block=PAYLOAD, extra_block=PAYLOAD;
        if(type==3u)fixture(0,DOS0+type);
        else if(type==5u){fixture_cache(DOS0+type);extra_block=TAILCACHE;}
        else {fixture_long(DOS0+type,FILEHDR);extra_block=LN_COMMENT;}
        used(UNCLASSIFIED,1); /* Intentionally allocated but not reachable. */
        block(PAYLOAD)[87]=0xa5;
        memset(disk,0x33,PREFIX);
        memcpy(disk+PREFIX,data,NB*BS);
        memcpy(pristine,disk,BYTES);
        assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);

        used(data_block,0);used(extra_block,0);
        put(block(MAP),0,word(block(MAP),0)^1u); /* bad checksum too */
        put(block(ROOT),78,0);sum(block(ROOT),5,128);
        memcpy(disk+PREFIX,data,NB*BS);
        memcpy(damaged,disk,BYTES);
        DollyVetBitmapPlan plan={0};
        assert(dolly_vet_bitmap_plan(src,&l,NULL,&plan));
        assert(plan.count==2u && plan.invalid_bitmap);
        assert(plan.newly_used==(data_block!=extra_block?2u:1u) && plan.newly_free==0u);
        assert(plan.patches[0].offset==PREFIX+MAP*BS &&
               !memcmp(plan.patches[0].after,pristine+PREFIX+MAP*BS,BS));
        assert(dolly_vet_bitmap_journal_build(src,&l,&plan,"scsi.device / Unit 1",77u,j));
        dolly_vet_bitmap_plan_free(&plan);
        /* Reject a journal that would mark an unclassified block as free. */
        const unsigned bit=UNCLASSIFIED-2u, field=1u+bit/32u;
        uint32_t previous=word(j->page[0].after,field);
        put(j->page[0].after,field,previous|(UINT32_C(1)<<(bit%32u)));sum(j->page[0].after,0,128);
        assert(!dolly_vet_bitmap_journal_size(j));
        put(j->page[0].after,field,previous);sum(j->page[0].after,0,128);
        assert(dolly_vet_bitmap_disk_crc(src,j,0,NULL,NULL,&j->disk_crc));
        const size_t size=dolly_vet_bitmap_journal_size(j);
        unsigned char *packet=malloc(size);
        assert(size && packet && dolly_vet_bitmap_journal_encode(j,packet,size) &&
               dolly_vet_bitmap_journal_decode(packet,size,restored));
        free(packet);

        BitmapTransaction tx={.disk=disk,.root=restored->root.offset,.online=1};
        const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
        assert(dolly_vet_bitmap_disk_write(src,restored,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(pristine,disk,BYTES));
        assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);
        tx=(BitmapTransaction){.disk=disk,.root=restored->root.offset,.online=1};
        assert(dolly_vet_bitmap_disk_write(src,restored,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(damaged,disk,BYTES));

        /* Unverifiable directory, cache or LNFS ownership blocks writes. */
        memcpy(disk,pristine,BYTES);
        unsigned bad=type==3u?FILEHDR:type==5u?TAILCACHE:LN_COMMENT;
        disk[PREFIX+bad*BS+20u]^=1u;
        assert(!dolly_vet_bitmap_plan(src,&l,NULL,&plan) && !plan.patches);
    }
    dolly_block_close(src);free(restored);free(j);free(damaged);free(pristine);free(disk);
}

static void dos2_bitmap_fixture(void) {
    fixture(0,DOS0+2u);
    put(block(ROOT),6,0u);put(block(ROOT),6+9u,DIR);sum(block(ROOT),5,128);
    memcpy(block(DIR)+432u,"\001d",2u);
    put(block(DIR),6,0u);put(block(DIR),6+61u,FILEHDR);sum(block(DIR),5,128);
    memcpy(block(FILEHDR)+432u,"\001\340",2u);sum(block(FILEHDR),5,128);
    put(block(PAYLOAD),0,8u);put(block(PAYLOAD),1,FILEHDR);
    put(block(PAYLOAD),2,1u);put(block(PAYLOAD),3,1u);block(PAYLOAD)[24]=0xa5;
    sum(block(PAYLOAD),5,128);
    used(90u,1); /* Occupied but not proven: the plan must not release it. */
}

static void verify_extended_ofs_transaction(DollyBlockSource *src,const DollyVetLayout *l,
    const DollyVetBitmapPlan *plan,DollyVetBitmapJournal *j,unsigned char *disk,
    const unsigned char *damaged,const unsigned char *pristine,size_t bytes) {
    DollyVetBitmapJournal *decoded=malloc(sizeof(*decoded));
    assert(decoded);
    assert(dolly_vet_bitmap_journal_build(src,l,plan,"scsi.device / Unit 1",77u,j));
    assert(j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP);
    assert(dolly_vet_bitmap_disk_crc(src,j,0,NULL,NULL,&j->disk_crc));
    const size_t size=dolly_vet_bitmap_journal_size(j);
    unsigned char *packet=malloc(size);
    assert(packet && dolly_vet_bitmap_journal_encode(j,packet,size) &&
           !memcmp(packet,"DVM3",4) && dolly_vet_bitmap_journal_decode(packet,size,decoded));
    BitmapTransaction tx={.disk=disk,.root=j->root.offset,.online=1};
    const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!memcmp(disk,pristine,bytes));
    const unsigned writes=tx.writes;
    assert(writes==3u || writes==2u);
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!memcmp(disk,damaged,bytes));
    if(l->dos_type==DOS0+4u) {
        assert(dolly_vet_repair_can_omit_file(decoded));
        tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1,.session_only=1};
        assert(dolly_vet_repair_session_write(src,decoded,&io,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(tx.writes==1u && !memcmp(disk,pristine,bytes));
        assert(dolly_vet_repair_session_write(src,decoded,&io,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(tx.writes==2u && !memcmp(disk,damaged,bytes));
    }
    tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1};
    disk[bytes-1]^=1u; /* An unrelated sector outside the selected volume. */
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
    assert(!tx.writes);
    disk[bytes-1]^=1u;

    for(unsigned fail=1;fail<=writes;++fail)for(int mode=1;mode<=4;++mode) {
        memcpy(disk,damaged,bytes);
        tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1,.fail_at=fail,.fail_kind=mode};
        assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==
               DOLLY_VET_SECTOR_UNCERTAIN);
        tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1};
        const DollyVetSectorResult restored=dolly_vet_bitmap_disk_write(src,decoded,&io,1,1,NULL,NULL);
        if(mode==4)
            assert(restored==DOLLY_VET_SECTOR_REFUSED && !tx.writes); /* Unknown mixed bytes. */
        else assert(restored==DOLLY_VET_SECTOR_VERIFIED && !memcmp(disk,damaged,bytes));
    }
    memcpy(disk,damaged,bytes);
    if(l->dos_type==DOS0+6u) {
        assert(!dolly_vet_repair_can_omit_file(decoded));
        put(decoded->root.after,117u,word(decoded->root.after,117u)+1u);
        sum(decoded->root.after,5u,128u);
    } else {
        /* Forge an allocation of previously unclassified free block 100. */
        assert(decoded->count>0u);
        const uint32_t b=100u-2u, field=1u+b/32u;
        uint32_t flags=word(decoded->page[0].after,field);
        assert(flags&(UINT32_C(1)<<(b%32u)));
        put(decoded->page[0].after,field,flags&~(UINT32_C(1)<<(b%32u)));
        sum(decoded->page[0].after,0u,128u);
    }
    assert(dolly_vet_bitmap_journal_encode(decoded,packet,size));
    tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1};
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
    assert(!tx.writes && !memcmp(disk,damaged,bytes));
    free(packet);free(decoded);
}

static void verify_dos2_bitmap_copy(void) {
    enum { PREFIX=START*BS, BYTES=(NB+START+8u)*BS };
    const DollyVetLayout l={PREFIX,NB*BS,BS,2,DOS0+2u};
    unsigned char *disk=calloc(1,BYTES),*pristine=malloc(BYTES),*damaged=malloc(BYTES);
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    DollyBlockSource *src=NULL;
    assert(disk && pristine && damaged && j);
    assert(dolly_block_open_backend(BYTES,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    DollyVetBitmapPlan plan={0};
    DollyVetRootChecksumPlan root={0};
    DollyVetCachePlan cache={0};
    DollyVetCommentDetach comment={0};
    dos2_bitmap_fixture();
    memset(disk,0x33,PREFIX);memset(disk+PREFIX+NB*BS,0x42,8u*BS);
    memcpy(disk+PREFIX,data,NB*BS);memcpy(pristine,disk,BYTES);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_NONE);

    used(PAYLOAD,0);put(block(MAP),0,word(block(MAP),0)^1u);
    put(block(ROOT),78,0u);sum(block(ROOT),5,128);
    memcpy(disk+PREFIX,data,NB*BS);memcpy(damaged,disk,BYTES);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_BITMAP);
    assert(plan.count==2u && plan.newly_used==1u && !plan.newly_free && plan.invalid_bitmap);
    verify_extended_ofs_transaction(src,&l,&plan,j,disk,damaged,pristine,BYTES);
    assert(!memcmp(disk,damaged,BYTES));
    for(unsigned n=0;n<plan.count;++n)memcpy(disk+plan.patches[n].offset,plan.patches[n].after,BS);
    assert(!memcmp(disk,pristine,BYTES));
    dolly_vet_bitmap_plan_free(&plan);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);

    for(unsigned defect=0;defect<5u;++defect) {
        memcpy(disk,damaged,BYTES);
        unsigned char *payload=disk+PREFIX+PAYLOAD*BS,*dir=disk+PREFIX+DIR*BS;
        if(defect==0u){put(payload,1,DIR);sum(payload,5,128);}
        if(defect==1u){put(payload,4,PAYLOAD);sum(payload,5,128);}
        if(defect==2u){put(payload,2,2u);sum(payload,5,128);}
        if(defect==3u)payload[24]^=1u;
        if(defect==4u) { /* Wrong ASCII hash for an international name. */
            put(dir,6+61u,0u);put(dir,6+21u,FILEHDR);sum(dir,5,128);
        }
        assert(!dolly_vet_bitmap_plan(src,&l,NULL,&plan));
        assert(!plan.patches && !plan.count);
    }
    dolly_block_close(src);free(j);free(damaged);free(pristine);free(disk);
}

static void verify_extended_ofs_metadata_transaction(DollyBlockSource *src,
    const DollyVetLayout *l,DollyVetBitmapJournal *j,unsigned char *disk,
    const unsigned char *damaged,const unsigned char *expected,size_t bytes) {
    DollyVetBitmapJournal *decoded=malloc(sizeof(*decoded));
    DollyVetCommentDetach c={0};
    const int cache=l->dos_type==DOS0+4u;
    assert(decoded);
    assert(dolly_vet_metadata_journal_plan(src,l,NULL,"scsi.device / Unit 1",77u,j,&c));
    assert(j->kind==(cache?DOLLY_VET_JOURNAL_CACHE:DOLLY_VET_JOURNAL_COMMENT));
    assert(j->count==1u && c.block==(cache?0u:LN_COMMENT));
    assert(!memcmp(j->root.before,j->root.after,BS));
    assert(dolly_vet_bitmap_disk_crc(src,j,0,NULL,NULL,&j->disk_crc));
    const size_t size=dolly_vet_bitmap_journal_size(j);
    unsigned char *packet=malloc(size);
    assert(packet && dolly_vet_bitmap_journal_encode(j,packet,size) &&
           !memcmp(packet,"DVM2",4) && dolly_vet_bitmap_journal_decode(packet,size,decoded));
    BitmapTransaction tx={.disk=disk,.root=j->root.offset,.online=1};
    const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,0,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
    assert(!tx.writes && !memcmp(disk,damaged,bytes));
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(tx.writes==3u && !memcmp(disk,expected,bytes));
    assert(dolly_vet_volume(src,l,NULL).outcome==DOLLY_VET_CHECKED);
    assert(dolly_vet_bitmap_journal_decode(packet,size,decoded)); /* New session. */
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!memcmp(disk,damaged,bytes));
    for(unsigned fail=1;fail<=3u;++fail)for(int mode=1;mode<=4;++mode) {
        memcpy(disk,damaged,bytes);
        tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1,.fail_at=fail,.fail_kind=mode};
        assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_UNCERTAIN);
        assert(dolly_vet_bitmap_journal_decode(packet,size,decoded));
        tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1};
        const DollyVetSectorResult restored=dolly_vet_bitmap_disk_write(src,decoded,&io,1,1,NULL,NULL);
        if(mode==4)assert(restored==DOLLY_VET_SECTOR_REFUSED && !tx.writes);
        else assert(restored==DOLLY_VET_SECTOR_VERIFIED && !memcmp(disk,damaged,bytes));
    }
    memcpy(disk,damaged,bytes);
    assert(dolly_vet_repair_can_omit_file(decoded));
    tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1,.session_only=1};
    assert(dolly_vet_repair_session_write(src,decoded,&io,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(tx.writes==1u && !memcmp(disk,expected,bytes));
    assert(dolly_vet_repair_session_write(src,decoded,&io,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(tx.writes==2u && !memcmp(disk,damaged,bytes));
    disk[bytes-1]^=1u;
    tx=(BitmapTransaction){.disk=disk,.root=j->root.offset,.online=1};
    assert(dolly_vet_bitmap_disk_write(src,decoded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
    assert(!tx.writes);
    disk[bytes-1]^=1u;
    free(packet);free(decoded);
}

static void verify_dos4_bitmap_copy(void) {
    enum { PREFIX=START*BS, BYTES=(NB+START+8u)*BS };
    const DollyVetLayout l={PREFIX,NB*BS,BS,2,DOS0+4u};
    unsigned char *disk=calloc(1,BYTES),*pristine=malloc(BYTES),*damaged=malloc(BYTES);
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    DollyBlockSource *src=NULL;
    assert(disk && pristine && damaged && j);
    assert(dolly_block_open_backend(BYTES,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    DollyVetBitmapPlan plan={0};
    DollyVetRootChecksumPlan root={0};
    DollyVetCachePlan cache={0};
    DollyVetCommentDetach comment={0};
    fixture_cache(DOS0+4u);
    put(block(ROOT),6,0u);put(block(ROOT),6+34u,DIR);sum(block(ROOT),5,128);
    put(block(DIR),6,0u);put(block(DIR),6+60u,FILEHDR);sum(block(DIR),5,128);
    put(block(PAYLOAD),0,8u);put(block(PAYLOAD),1,FILEHDR);
    put(block(PAYLOAD),2,1u);put(block(PAYLOAD),3,1u);block(PAYLOAD)[24]=0xb6;
    sum(block(PAYLOAD),5,128);
    used(90u,1);
    memset(disk,0x33,PREFIX);memset(disk+PREFIX+NB*BS,0x42,8u*BS);
    memcpy(disk+PREFIX,data,NB*BS);memcpy(pristine,disk,BYTES);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);

    used(PAYLOAD,0);used(TAILCACHE,0);
    memcpy(disk+PREFIX,data,NB*BS);memcpy(damaged,disk,BYTES);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_BITMAP);
    assert(plan.count==1u && plan.newly_used==2u && !plan.newly_free);
    verify_extended_ofs_transaction(src,&l,&plan,j,disk,damaged,pristine,BYTES);
    assert(!memcmp(disk,damaged,BYTES));
    memcpy(disk+plan.patches[0].offset,plan.patches[0].after,BS);
    assert(!memcmp(disk,pristine,BYTES));
    dolly_vet_bitmap_plan_free(&plan);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);

    for(unsigned defect=0;defect<7u;++defect) {
        memcpy(disk,damaged,BYTES);
        unsigned char *r=disk+PREFIX+ROOTCACHE*BS,*tail=disk+PREFIX+TAILCACHE*BS;
        if(defect==0u){put(tail,2,DIR);sum(tail,5,128);}
        if(defect==1u){put(tail,4,ROOTCACHE);sum(tail,5,128);}
        if(defect==2u){r[24u+17u]^=1u;sum(r,5,128);}
        if(defect==3u){r[24u+11u]^=1u;sum(r,5,128);}
        if(defect==4u){r[24u+27u]=1u;r[24u+28u]='x';sum(r,5,128);}
        if(defect==5u)r[27]^=1u;
        if(defect==6u){put(r,3,0u);sum(r,5,128);}
        assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_NONE);
        assert(!plan.patches && !plan.count);
    }
    memcpy(disk,pristine,BYTES);
    unsigned char *r=disk+PREFIX+ROOTCACHE*BS;
    r[24u+17u]^=1u;sum(r,5,128);
    const DollyVetReport stale=dolly_vet_volume(src,&l,NULL);
    assert(stale.outcome==DOLLY_VET_FINDINGS && stale.issues==1u && !stale.reached_end);
    memcpy(damaged,disk,BYTES);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==
           DOLLY_VET_FFS_COPY_CACHE);
    assert(cache.count==1u && cache.directory==ROOT &&
           cache.patches[0].offset==PREFIX+ROOTCACHE*BS);
    assert(!memcmp(disk,damaged,BYTES));
    verify_extended_ofs_metadata_transaction(src,&l,j,disk,damaged,pristine,BYTES);
    memcpy(r,cache.patches[0].after,BS);
    assert(!memcmp(disk,pristine,BYTES));
    dolly_vet_cache_plan_free(&cache);
    r[24u+17u]^=1u;sum(r,5,128);
    disk[PREFIX+PAYLOAD*BS+24u]^=1u; /* OFS payload checksum is not valid. */
    assert(!dolly_vet_plan_cache_rebuild(src,&l,NULL,&cache) && !cache.patches);
    dolly_block_close(src);free(j);free(damaged);free(pristine);free(disk);
}

static void verify_dos6_bitmap_copy(void) {
    enum { PREFIX=START*BS, BYTES=(NB+START+8u)*BS };
    const DollyVetLayout l={PREFIX,NB*BS,BS,2,DOS0+6u};
    unsigned char *disk=calloc(1,BYTES),*pristine=malloc(BYTES),*damaged=malloc(BYTES);
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    DollyBlockSource *src=NULL;
    assert(disk && pristine && damaged && j);
    assert(dolly_block_open_backend(BYTES,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    DollyVetBitmapPlan plan={0};
    DollyVetRootChecksumPlan root={0};
    DollyVetCachePlan cache={0};
    DollyVetCommentDetach comment={0};
    fixture_long(DOS0+6u,FILEHDR);
    block(FILEHDR)[NAC+1]=0xe0u;sum(block(FILEHDR),5,128);
    /* 107 uppercase N characters hash to 33, with accented À first to 11. */
    put(block(ROOT),6,0u);put(block(ROOT),6+33u,DIR);sum(block(ROOT),5,128);
    put(block(DIR),6,0u);put(block(DIR),6+11u,FILEHDR);sum(block(DIR),5,128);
    put(block(PAYLOAD),0,8u);put(block(PAYLOAD),1,FILEHDR);
    put(block(PAYLOAD),2,1u);put(block(PAYLOAD),3,1u);block(PAYLOAD)[24]=0xb6;
    sum(block(PAYLOAD),5,128);
    used(90u,1); /* Intentionally unclassified, but still allocated. */
    uint32_t allocated=0;
    for(unsigned b=2;b<NB;++b)
        allocated+=!(word(block(MAP),1u+(b-2u)/32u)&(UINT32_C(1)<<((b-2u)%32u)));
    put(block(ROOT),117u,allocated);sum(block(ROOT),5,128);
    memset(disk,0x33,PREFIX);memset(disk+PREFIX+NB*BS,0x42,8u*BS);
    memcpy(disk+PREFIX,data,NB*BS);memcpy(pristine,disk,BYTES);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_NONE);

    used(PAYLOAD,0);used(LN_COMMENT,0);
    put(block(ROOT),117u,allocated-2u);sum(block(ROOT),5,128);
    memcpy(disk+PREFIX,data,NB*BS);memcpy(damaged,disk,BYTES);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_BITMAP);
    assert(plan.count==2u && plan.newly_used==2u && !plan.newly_free);
    assert(plan.patches[0].offset==PREFIX+MAP*BS && plan.patches[1].offset==PREFIX+ROOT*BS);
    verify_extended_ofs_transaction(src,&l,&plan,j,disk,damaged,pristine,BYTES);
    assert(!memcmp(disk,damaged,BYTES));
    for(unsigned n=0;n<plan.count;++n)memcpy(disk+plan.patches[n].offset,plan.patches[n].after,BS);
    assert(!memcmp(disk,pristine,BYTES));
    dolly_vet_bitmap_plan_free(&plan);
    assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);

    for(unsigned defect=0;defect<7u;++defect) {
        memcpy(disk,damaged,BYTES);
        unsigned char *c=disk+PREFIX+LN_COMMENT*BS,*f=disk+PREFIX+FILEHDR*BS;
        unsigned char *dir=disk+PREFIX+DIR*BS,*payload=disk+PREFIX+PAYLOAD*BS;
        if(defect==0u){put(c,2,DIR);sum(c,5,128);}
        if(defect==1u){c[24]=80u;sum(c,5,128);}
        if(defect==2u)c[25]^=1u;
        if(defect==3u){f[NAC+108]=1u;sum(f,5,128);}
        if(defect==4u){put(dir,6+11u,0);put(dir,6+12u,FILEHDR);sum(dir,5,128);}
        if(defect==5u){put(f,COMMENT_PTR,PAYLOAD);sum(f,5,128);}
        if(defect==6u){put(payload,4,PAYLOAD);sum(payload,5,128);}
        assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==DOLLY_VET_FFS_COPY_NONE);
        assert(!plan.patches && !plan.count);
    }
    memcpy(disk,pristine,BYTES);
    unsigned char *c=disk+PREFIX+LN_COMMENT*BS,*f=disk+PREFIX+FILEHDR*BS;
    put(c,2,DIR);sum(c,5,128); /* Correct checksum but contradictory owner. */
    memcpy(damaged,disk,BYTES);
    assert(dolly_vet_plan_ffs_copy(src,&l,NULL,&root,&plan,&cache,&comment)==
           DOLLY_VET_FFS_COPY_COMMENT);
    assert(comment.block==LN_COMMENT && root.offset==PREFIX+FILEHDR*BS);
    assert(!memcmp(disk,damaged,BYTES));
    memcpy(pristine,damaged,BYTES);
    put(pristine+root.offset,COMMENT_PTR,0u);sum(pristine+root.offset,5,128);
    verify_extended_ofs_metadata_transaction(src,&l,j,disk,damaged,pristine,BYTES);
    memcpy(f,root.after,BS);
    assert(!memcmp(disk,pristine,BYTES)); /* Includes retained allocation and old comment. */
    const DollyVetReport clean=dolly_vet_volume(src,&l,NULL);
    assert(clean.outcome==DOLLY_VET_CHECKED && clean.reached_end && !clean.issues);
    memcpy(disk,damaged,BYTES);
    disk[PREFIX+PAYLOAD*BS+24u]^=1u;
    assert(!dolly_vet_plan_comment_detach(src,&l,NULL,&root,&comment) && !comment.block);
    dolly_block_close(src);free(j);free(damaged);free(pristine);free(disk);
}

static void verify_metadata_journal(void) {
    enum { PREFIX=START*BS, BYTES=(NB+START)*BS };
    unsigned char *disk=calloc(1,BYTES),*expected=malloc(BYTES),*damaged=malloc(BYTES);
    DollyVetBitmapJournal *j=malloc(sizeof(*j)),*loaded=malloc(sizeof(*loaded));
    DollyBlockSource *src=NULL;
    assert(disk && expected && damaged && j && loaded);
    assert(dolly_block_open_backend(BYTES,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    for(unsigned dos=5u;dos<=7u;dos+=2u) {
        const DollyVetLayout l={PREFIX,NB*BS,BS,2,DOS0+dos};
        if(dos==5u)fixture_rebuild_cache();else fixture_long(DOS0+7u,FILEHDR);
        memset(disk,0x33,PREFIX);
        memcpy(disk+PREFIX,data,NB*BS);memcpy(expected,disk,BYTES);
        if(dos==5u){block(ROOTCACHE)[31]^=4;block(TAILCACHE)[40]^=1;}
        else {
            block(LN_COMMENT)[25]^=1u;
            memcpy(expected+PREFIX+LN_COMMENT*BS,block(LN_COMMENT),BS);
            put(expected+PREFIX+FILEHDR*BS,110u,0);sum(expected+PREFIX+FILEHDR*BS,5u,128u);
        }
        memcpy(disk+PREFIX,data,NB*BS);memcpy(damaged,disk,BYTES);
        DollyVetCommentDetach c;
        assert(dolly_vet_metadata_journal_plan(src,&l,NULL,"scsi.device / Unit 1",77u,j,&c));
        assert(j->kind==(dos==5u?DOLLY_VET_JOURNAL_CACHE:DOLLY_VET_JOURNAL_COMMENT));
        assert(c.block==(dos==5u?0u:LN_COMMENT) && j->count==(dos==5u?2u:1u));
        assert(dolly_vet_bitmap_disk_crc(src,j,0,NULL,NULL,&j->disk_crc));
        const size_t size=dolly_vet_bitmap_journal_size(j);
        unsigned char *packet=malloc(size);
        assert(packet && dolly_vet_bitmap_journal_encode(j,packet,size) && !memcmp(packet,"DVM2",4));
        assert(dolly_vet_bitmap_journal_decode(packet,size,loaded));
        assert(!strcmp(loaded->endpoint,j->endpoint) && loaded->disk_crc==j->disk_crc);
        packet[size-2u]^=1u;
        assert(!dolly_vet_bitmap_journal_decode(packet,size,loaded));
        packet[size-2u]^=1u;
        assert(dolly_vet_bitmap_journal_decode(packet,size,loaded));
        BitmapTransaction tx={.disk=disk,.root=loaded->root.offset,.online=1};
        const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,0,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(tx.writes==0 && !memcmp(disk,damaged,BYTES));
        if(dos==5u) {
            /* Well-formed journal and correct CRC, but an invented cache
             * value not obtained from the directory must be refused. */
            loaded->page[0].after[35]^=1u;sum(loaded->page[0].after,5u,128u);
            assert(dolly_vet_bitmap_journal_encode(loaded,packet,size));
            assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(tx.writes==0 && !memcmp(disk,damaged,BYTES));
            loaded->page[0].after[35]^=1u;sum(loaded->page[0].after,5u,128u);
        }
        free(packet);
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(disk,expected,BYTES));
        assert(dolly_vet_volume(src,&l,NULL).outcome==DOLLY_VET_CHECKED);
        tx=(BitmapTransaction){.disk=disk,.root=loaded->root.offset,.online=1};
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(disk,damaged,BYTES));
        for(unsigned direction=0;direction<2u;++direction)
            for(unsigned fail=1;fail<=loaded->count+2u;++fail) {
                memcpy(disk,direction?expected:damaged,BYTES);
                tx=(BitmapTransaction){.disk=disk,.root=loaded->root.offset,.online=1,
                                        .fail_at=fail,.fail_kind=2};
                assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,direction,NULL,NULL)==
                       DOLLY_VET_SECTOR_UNCERTAIN);
                tx=(BitmapTransaction){.disk=disk,.root=loaded->root.offset,.online=1};
                assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
                assert(!memcmp(disk,damaged,BYTES));
            }
        memcpy(disk,expected,BYTES);disk[loaded->page[0].offset+500u]^=1u;
        tx=(BitmapTransaction){.disk=disk,.root=loaded->root.offset,.online=1};
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(tx.writes==0);
    }
    dolly_block_close(src);free(loaded);free(j);free(damaged);free(expected);free(disk);
}

static void verify_metadata_session_undo(void) {
    enum { PREFIX=START*BS, BYTES=(NB+START)*BS };
    unsigned char *disk=calloc(1,BYTES),*expected=malloc(BYTES),*damaged=malloc(BYTES);
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    DollyBlockSource *src=NULL;
    assert(disk && expected && damaged && j);
    assert(dolly_block_open_backend(BYTES,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
    for(unsigned dos=3u;dos<=7u;dos+=2u) {
        const DollyVetLayout l={PREFIX,NB*BS,BS,2,DOS0+dos};
        if(dos==3u)fixture(0,DOS0+3u);
        else if(dos==5u)fixture_rebuild_cache();
        else fixture_long(DOS0+7u,FILEHDR);
        memset(disk,0x33,PREFIX);
        memcpy(disk+PREFIX,data,NB*BS);memcpy(expected,disk,BYTES);
        if(dos==3u)used(PAYLOAD,0);
        else if(dos==5u)block(DIRCACHE)[31]^=4u;
        else {
            block(LN_COMMENT)[25]^=1u;
            memcpy(expected+PREFIX+LN_COMMENT*BS,block(LN_COMMENT),BS);
            put(expected+PREFIX+FILEHDR*BS,110u,0);sum(expected+PREFIX+FILEHDR*BS,5u,128u);
        }
        memcpy(disk+PREFIX,data,NB*BS);memcpy(damaged,disk,BYTES);
        if(dos==3u) {
            DollyVetBitmapPlan p={0};
            assert(dolly_vet_bitmap_plan(src,&l,NULL,&p));
            assert(dolly_vet_bitmap_journal_build(src,&l,&p,"scsi.device / Unit 1",77u,j));
            dolly_vet_bitmap_plan_free(&p);
        } else assert(dolly_vet_metadata_journal_plan(src,&l,NULL,"scsi.device / Unit 1",77u,j,NULL));
        assert(j->count==1u && dolly_vet_repair_can_omit_file(j));
        assert(dolly_vet_bitmap_disk_crc(src,j,0,NULL,NULL,&j->disk_crc));
        BitmapTransaction tx={.disk=disk,.root=j->root.offset,.online=1,.session_only=1};
        const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
        assert(dolly_vet_repair_session_write(src,j,&io,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(tx.writes==1 && !memcmp(disk,expected,BYTES));
        assert(dolly_vet_repair_session_write(src,j,&io,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(tx.writes==2 && !memcmp(disk,damaged,BYTES)); /* one physical write per direction */
    }
    const DollyVetLayout cache={PREFIX,NB*BS,BS,2,DOS0+5u};
    fixture_rebuild_cache();block(ROOTCACHE)[31]^=4;block(TAILCACHE)[40]^=1;
    memcpy(disk+PREFIX,data,NB*BS);
    assert(dolly_vet_metadata_journal_plan(src,&cache,NULL,"scsi.device / Unit 1",77u,j,NULL));
    assert(!dolly_vet_repair_can_omit_file(j));
    BitmapTransaction tx={.disk=disk,.root=j->root.offset,.online=1,.session_only=1};
    const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
    assert(dolly_vet_repair_session_write(src,j,&io,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
    assert(tx.writes==0);
    dolly_block_close(src);free(j);free(damaged);free(expected);free(disk);
}

#define PFS3 UINT32_C(0x50465303)
#define PFS1 UINT32_C(0x50465301)

static void pfs_live_entry(unsigned char *dst,unsigned type,unsigned anode,unsigned size) {
    dst[0]=20;dst[1]=(unsigned char)type;
    put(dst+2,0,anode);put(dst+6,0,size);
    dst[17]=1;dst[18]='F';dst[19]=0;
}
static void pfs_live_anode(unsigned char *ab,unsigned nr,unsigned blocks,unsigned start,unsigned next) {
    unsigned char *node=ab+16+12u*nr;
    put(node,0,blocks);put(node,1,start);put(node,2,next);
}

static void pfs_audit_fixture(int super) {
    const unsigned blocks=super?NB:4096u,width=super?1024u:512u;
    const unsigned idx=super?6u:5u,page=super?8u:6u;
    memset(data,0,sizeof(data));rdb(UINT32_MAX);
    put(block(0),16,1u+blocks/16u);sum(block(0),2,64);
    put(block(1),42,blocks/16u);put(block(1),48,PFS3);sum(block(1),2,64);
    put(fs(START,0),0,PFS1);
    unsigned char *root=fs(START,2),*reserve=fs(START,3),*ext=fs(START,4);
    put(root,0,PFS1);put(root,1,1u|16u|32u|(super?128u:0u));
    put(root,13,super?19u:15u);put(root,14,2);put(root,15,super?0u:4u);
    put(root,16,width<<16|2u);put(root,17,super?107u:4077u);put(root,21,blocks);
    put(root,22,4);put(root,24,idx);
    memcpy(reserve,"BM",2);
    reserve[12]=0;reserve[13]=super?0:0x3c;
    memcpy(ext,"EX",2);
    memcpy(fs(START,idx),"MI",2);put(fs(START,idx),3,page);
    memcpy(fs(START,page),"BM",2);
    memset(fs(START,page)+12,0xff,width-12u);
    fs(START,page)[12]=super?0x7f:0x3f;
    if(!super) {
        put(fs(START,idx),4,page+1u);
        memcpy(fs(START,page+1u),"BM",2);put(fs(START,page+1u),2,1);
        memset(fs(START,page+1u)+12,0xff,width-12u);
        fs(START,page+1u)[12]=0x7f;
    }
    const unsigned ib=super?12u:8u,ab=super?14u:9u,db=super?16u:10u,child=super?18u:11u;
    if(super) {
        put(ext,16,10);memcpy(fs(START,10),"SB",2);put(fs(START,10),3,ib);
    } else put(root,29,ib);
    memcpy(fs(START,ib),"IB",2);put(fs(START,ib),3,ab);
    unsigned char *anodes=fs(START,ab);
    memcpy(anodes,"AB",2);
    pfs_live_anode(anodes,5,1,db,0);
    pfs_live_anode(anodes,6,1,super?20u:16u,super?0u:9u);
    pfs_live_anode(anodes,7,super?0u:1u,super?UINT32_MAX:17u,0);
    pfs_live_anode(anodes,8,1,child,0);
    if(!super)pfs_live_anode(anodes,9,1,4016,0);
    pfs_live_anode(anodes,10,0,UINT32_MAX,0);
    unsigned char *dir=fs(START,db),*sub=fs(START,child);
    memcpy(dir,"DB",2);put(dir,3,5);
    pfs_live_entry(dir+20,253,6,super?512u:1024u);
    pfs_live_entry(dir+40,2,8,0);
    memcpy(sub,"DB",2);put(sub,3,8);put(sub,4,5);
    pfs_live_entry(sub+20,253,7,super?0u:512u);
    pfs_live_entry(sub+40,253,10,0);
}

typedef struct PfsUnformatProbe {
    const unsigned char *data;
    size_t cap;
} PfsUnformatProbe;
static DollyBlockReadResult pfs_unformat_read(void *ctx,uint64_t off,void *dst,size_t bytes) {
    const PfsUnformatProbe *image=ctx;
    assert(off>=START*BS && off<=image->cap && bytes<=image->cap-off);
    const size_t have=off>=sizeof(data)?0u:sizeof(data)-(size_t)off;
    const size_t n=have<bytes?have:bytes;
    if(n)memcpy(dst,image->data+(size_t)off,n);
    if(bytes>n)memset((unsigned char *)dst+n,0,bytes-n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static int pfs_unformat_stop(void *ctx,DollyPfsAuditLevel level,uint32_t block,const char *msg) {
    (void)ctx;(void)block;(void)msg;
    return level!=DOLLY_PFS_AUDIT_POLL;
}

static void verify_pfs_unformat_scope(void) {
    for(int super=0;super<=1;++super) {
        const unsigned n=super?NB:4096u;
        const size_t cap=(START+n)*BS;
        const uint64_t start=START*BS,bytes=n*BS;
        pfs_audit_fixture(super);
        memcpy(original,data,sizeof(data));
        PfsUnformatProbe current={data,cap}, before={original,cap};
        DollyBlockSource *live=NULL,*ref=NULL;
        assert(dolly_block_open_backend(cap,pfs_unformat_read,close_noop,&current,&live)==DOLLY_BLOCK_OK);
        assert(dolly_block_open_backend(cap,pfs_unformat_read,close_noop,&before,&ref)==DOLLY_BLOCK_OK);
        DollyPfsUnformatReport report={0};
        assert(!dolly_pfs3_unformat_scope(live,start,ref,start,bytes,NULL,NULL,&report));
        fs(START,super?16u:10u)[20]=0; /* no live root entries */
        unsigned char *reserve=fs(START,3);
        if(super)reserve[13]=0x80;else reserve[13]=0x7c;
        put(fs(START,2),15,super?1u:5u);
        put(fs(START,2),17,super?108u:4080u);
        fs(START,super?8u:6u)[12]=0xff;
        if(!super)fs(START,7)[12]=0xff;
        assert(dolly_pfs3_unformat_scope(live,start,ref,start,bytes,NULL,NULL,&report));
        assert(report.first_metadata==2u && report.past_metadata==(super?20u:16u) &&
               report.changed_metadata==(super?4u:5u) && report.reference_entries==4u);
        assert(!dolly_pfs3_unformat_scope(live,start,ref,start,bytes,pfs_unformat_stop,NULL,&report));
        assert(!report.changed_metadata);
        fs(START,super?20u:16u)[0]^=1; /* payload damaged despite a clean current audit */
        assert(!dolly_pfs3_unformat_scope(live,start,ref,start,bytes,NULL,NULL,&report));
        assert(!report.changed_metadata);
        fs(START,super?20u:16u)[0]^=1;
        fs(START,1)[50]^=1; /* boot code and any unknown data are excluded */
        assert(!dolly_pfs3_unformat_scope(live,start,ref,start,bytes,NULL,NULL,&report));
        assert(!report.changed_metadata);
        dolly_block_close(live);dolly_block_close(ref);
    }
}

static void verify_pfs_allocation_audit(void) {
    Fixture f;
    DollyVetReport r;
    for(int super=0;super<=1;++super) {
        pfs_audit_fixture(super);
        f=init(START+(super?NB:4096u));f.selected_start=START;f.selected_end=(unsigned)f.bytes/BS;
        r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.dos_type==PFS3);
        assert(f.pfs_scope && f.pfs_tree && f.pfs_super==super && f.selected_reads==(super?14u:13u) && !f.forbidden_reads);
        assert(strstr(f.pfs_reserved,super?"observed 0, declared 0":"observed 4, declared 4"));
        assert(strstr(f.pfs_data,super?"observed 107, declared 107":"observed 4077, declared 4077"));
        assert(strstr(f.pfs_coverage,super?"1/1 pages, 108/108":"2/2 pages, 4080/4080"));
    }
    pfs_audit_fixture(0);
    put(fs(START,2),15,9);put(fs(START,2),17,4078);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==2);
    assert(strstr(f.pfs_reserved,"observed 4, declared 9") &&
           strstr(f.pfs_data,"observed 4077, declared 4078"));

    pfs_audit_fixture(0);put(fs(START,5),4,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && r.issues==1);
    assert(strstr(f.pfs_detail,"page 1: missing pointer") && strstr(f.pfs_coverage,"1/2 pages, 4000/4080"));
    assert(strstr(f.pfs_data,"partially observed 3998, declared 4077") &&
           strstr(f.last_limit,"unknown status"));

    pfs_audit_fixture(0);put(fs(START,2),24,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && r.issues==1);
    assert(strstr(f.pfs_detail,"index 0: missing pointer") &&
           strstr(f.pfs_coverage,"0/2 pages, 0/4080"));

    pfs_audit_fixture(0);
    /* Reference to the guard zone past the end is never read. */
    put(fs(START,5),4,4096u);
    f=init(START+4096u);f.selected_start=START;f.selected_end=START+4096u;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.forbidden_reads &&
           strstr(f.pfs_detail,"invalid or free reserved block"));

    pfs_audit_fixture(0);f=init(START+4096u);f.bad_block=START+6u;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues && f.limits==2);
    assert(strstr(f.pfs_detail,"page 0: read error") && strstr(f.pfs_coverage,"1/2 pages, 80/4080"));
    assert(strstr(f.pfs_data,"partially observed 79, declared 4077"));

    pfs_audit_fixture(0);put(fs(START,7),2,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && r.issues==1 &&
           strstr(f.pfs_detail,"page 1: wrong signature or sequence"));

    pfs_audit_fixture(1);f=init(START+NB);f.bad_block=START+3u;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues &&
           strstr(f.last_limit,"Cannot read the PFS reserved bitmap") && !*f.pfs_data);
    pfs_audit_fixture(1);fs(START,3)[12]|=0x80u;
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && r.issues==1 && !*f.pfs_data);

    pfs_audit_fixture(1);put(fs(START,2),22,0);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.issues==1 && !r.reached_end &&
           strstr(f.pfs_coverage,"1/1 pages"));
    pfs_audit_fixture(1);memcpy(fs(START,4),"BM",2);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.last_issue==4u);
    pfs_audit_fixture(1);put(fs(START,4),7,1);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && r.issues==1 && f.pfs_pending && !f.pfs_tree);

    pfs_audit_fixture(1);put(fs(START,2),0,UINT32_C(0x50465302));
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues && strstr(f.last_limit,"PFS/2 on-disk root"));

    pfs_audit_fixture(1);put(fs(START,2),21,NB-1u);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && r.issues==1 && !*f.pfs_data);
    pfs_audit_fixture(1);put(block(1),34,1);sum(block(1),2,64);
    f=init(START+NB);f.selected_start=START;f.selected_end=START+NB;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.selected_reads && !f.pfs_scope);

    pfs_audit_fixture(1);
    memcpy(block(SECOND),block(START),NB*BS);
    two_part_rdb(PFS3);
    put(block(1),48,DOS0+1u);sum(block(1),2,64);
    f=init(BOTH);f.selection=1;f.selected_start=SECOND;f.selected_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_CHECKED && r.dos_type==PFS3 && f.choice_count==2 &&
           f.selected_reads==14 && !f.forbidden_reads);

    pfs_audit_fixture(1);f=init(START+NB);f.selected_start=START;f.selected_end=START+NB;
    f.cancel_after=7u*BS;r=run(&f);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end && f.selected_reads==4);

    pfs_audit_fixture(1);
    f=init(START+NB);f.selected_start=START;f.selected_end=START+NB;
    DollyBlockSource *s=NULL;
    const DollyVetHooks h={&f,poll,line};
    assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&s)==DOLLY_BLOCK_OK);
    r=dolly_vet_disk_pick_layout(s,&h,NULL,NULL,NULL);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.pfs_scope &&
           f.selected_reads && !f.forbidden_reads);
    dolly_block_close(s);

    const DollyVetLayout direct={START*BS,NB*BS,512u,2u,PFS3};
    f=init(START+NB);f.selected_start=START;f.selected_end=START+NB;f.forbid_end=START;
    r=run_device_volume(&f,&direct,0);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.pfs_scope && f.selected_reads);
    f=init(START+NB);f.forbid_end=START;
    r=run_device_volume(&f,&direct,1);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.reads);
    f=init(START+NB-1u);f.forbid_end=START;
    r=run_device_volume(&f,&direct,0);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.reads);
}

static void verify_pfs_live_ownership(void) {
    Fixture f;
    DollyVetReport r;
    /* Keep the free counters consistent: ownership must detect this independently. */
    pfs_audit_fixture(0);fs(START,7)[12]=0xbfu;
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.pfs_free && f.last_issue==4016u);

    pfs_audit_fixture(0);pfs_live_anode(fs(START,9),7,1,16,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.pfs_overlap && f.last_issue==16u);

    pfs_audit_fixture(1);put(fs(START,18)+42,0,7);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_shared && f.last_issue==18u);

    pfs_audit_fixture(0);
    pfs_live_anode(fs(START,9),9,1,4016,6);
    put(fs(START,10)+26,0,1536);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_shared);

    pfs_audit_fixture(0);pfs_live_anode(fs(START,9),7,1,4096,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.last_issue==11u);

    pfs_audit_fixture(1);put(fs(START,18),4,6);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.last_issue==18u);

    pfs_audit_fixture(1);f=init(START+NB);f.bad_block=START+14;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues &&
           strstr(f.last_limit,"Cannot read linked PFS anode metadata"));

    pfs_audit_fixture(1);fs(START,18)[21]=3;
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues &&
           strstr(f.last_limit,"1 special entries not followed"));

    pfs_audit_fixture(1);f=init(START+NB);f.selected_start=START;f.selected_end=START+NB;
    f.cancel_after=24u*BS;r=run(&f);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end && !f.pfs_tree && !f.forbidden_reads);
}

static void pfs_history_entry(unsigned char *dd,unsigned slot,unsigned anode,unsigned size,const char *name) {
    unsigned char *e=dd+32+32u*slot;
    put(e,0,anode);put(e,1,size);
    assert(strlen(name)<=17u);
    e[14]=(unsigned char)strlen(name);
    memcpy(e+15,name,e[14]);
}

static void pfs_history_fixture(void) {
    pfs_audit_fixture(1);
    unsigned char *root=fs(START,2),*reserve=fs(START,3),*ext=fs(START,4);
    unsigned char *ab=fs(START,14),*dd=fs(START,20);
    put(root,1,word(root,1)|8u|256u);
    put(root,13,23);put(root,15,1);put(root,17,102);
    reserve[13]=0x20;
    fs(START,8)[12]=0x3f; /* Block 24 live; 25 allocated, owner unknown; 26+ free. */
    ext[55]=1;put(ext,36,20);
    memcpy(dd,"DD",2);
    pfs_live_anode(ab,6,1,24,0);
    pfs_live_anode(ab,11,3,24,0);
    pfs_live_anode(ab,12,1,NB,0);
    pfs_live_anode(ab,13,2,27,0);
    pfs_live_anode(ab,14,1,29,15);
    pfs_live_anode(ab,15,1,29,0);
    pfs_history_entry(dd,0,11,1536,"Mix");
    pfs_history_entry(dd,1,6,512,"Alias");
    pfs_history_entry(dd,2,12,512,"Broken");
    pfs_history_entry(dd,3,13,1024,"Free");
    pfs_history_entry(dd,4,14,1024,"Overlap");
}

static void verify_pfs_deleted_ownership(void) {
    Fixture f;
    DollyVetReport r;
    pfs_history_fixture();f=init(START+NB);f.selected_start=START;f.selected_end=START+NB;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !r.issues && f.pfs_tree &&
           f.pfs_history_mixed && f.pfs_history_all_free && f.pfs_history_alias &&
           f.pfs_history_invalid && f.pfs_history_summary && !f.forbidden_reads &&
           strstr(f.pfs_data_owners,"2 allocated, 1 confirmed, 1") &&
           f.pfs_data_ranges==1 && strstr(f.pfs_data_first,"25-25"));

    pfs_history_fixture();f=init(START+NB);f.bad_block=START+20u;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && f.pfs_tree && !f.pfs_history_rows &&
           strstr(f.last_limit,"Cannot read a linked PFS deleted-directory block"));

    pfs_history_fixture();put(fs(START,4),36,22); /* Free reserved block cannot establish a history. */
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.pfs_tree && !f.pfs_history_rows);

    pfs_history_fixture();fs(START,18)[21]=3;
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !f.pfs_history_rows);

    pfs_history_fixture();put(fs(START,2),1,word(fs(START,2),1)&~256u);
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.pfs_history_rows &&
           strstr(f.last_limit,"Unsupported PFS deleted-directory layout"));

    pfs_history_fixture();f=init(START+NB);f.cancel_after=30u*BS;r=run(&f);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end && !f.pfs_history_rows);
}

static void pfs_live_link_entry(unsigned char *dst,unsigned type,unsigned anode,unsigned size,unsigned link) {
    pfs_live_entry(dst,type,anode,size);
    dst[0]=24;
    dst[20]=(unsigned char)(link>>8u);dst[21]=(unsigned char)link;
    dst[22]=0;dst[23]=2; /* The link's low word is stored backwards from flags. */
}

static void pfs_links_fixture(void) {
    pfs_audit_fixture(0);
    unsigned char *root=fs(START,2),*ab=fs(START,9),*dir=fs(START,10),*sub=fs(START,11);
    put(root,1,word(root,1)|4u);
    memset(dir+20,0,BS-20u);
    pfs_live_link_entry(dir+20,253,6,1024,11);
    pfs_live_link_entry(dir+44,2,8,0,13);
    pfs_live_link_entry(dir+68,252,12,1024,6);
    pfs_live_link_entry(dir+92,4,13,0,8);
    pfs_live_link_entry(sub+60,252,11,1024,6);
    pfs_live_anode(ab,11,5,8,12); /* Original in root; link in subdirectory. */
    pfs_live_anode(ab,12,5,5,0);
    pfs_live_anode(ab,13,5,5,0);
}

static void verify_pfs_hard_links(void) {
    Fixture f;
    DollyVetReport r;
    pfs_links_fixture();f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.pfs_tree && f.pfs_hard_ok &&
           strstr(f.pfs_data_owners,"3 allocated, 3 confirmed, 0"));

    pfs_links_fixture();pfs_live_anode(fs(START,9),11,5,5,12);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.pfs_hard_bad && f.last_issue==11u);

    pfs_links_fixture();fs(START,10)[69]=4u;
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_hard_bad);

    pfs_links_fixture();fs(START,10)[41]=0;
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_hard_bad);

    pfs_links_fixture();pfs_live_anode(fs(START,9),12,5,5,11);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.pfs_hard_bad);

    pfs_links_fixture();put(fs(START,10)+70,0,11);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_hard_bad);

    pfs_links_fixture();
    fs(START,10)[65]=8;put(fs(START,10)+94,0,8);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_shared && !f.pfs_hard_ok);

    pfs_links_fixture();pfs_live_anode(fs(START,9),7,1,16,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.pfs_overlap && !f.pfs_hard_ok);

    pfs_links_fixture();fs(START,11)[41]=3u; /* Soft link remains outside scope. */
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues && f.pfs_hard_unchecked);

    pfs_history_fixture();
    unsigned char *dir=fs(START,16);
    put(fs(START,2),1,word(fs(START,2),1)|4u);
    memset(dir+20,0,1024u-20u);
    pfs_live_link_entry(dir+20,253,6,512,16);
    pfs_live_entry(dir+44,2,8,0);
    pfs_live_link_entry(dir+64,252,16,512,6);
    pfs_live_anode(fs(START,14),16,5,5,0);
    pfs_history_entry(fs(START,20),1,16,512,"Alias");
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues && f.pfs_history_alias && f.pfs_history_mixed);
}

static void verify_pfs_reserved_ownership(void) {
    Fixture f;
    DollyVetReport r;
    for(int super=0;super<=1;++super) {
        pfs_audit_fixture(super);
        f=init(START+(super?NB:4096u));r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end);
        assert(strstr(f.pfs_reserved_owners,super?"9 confirmed, 0 occupied":"10 confirmed, 0 occupied"));
    }
    pfs_audit_fixture(0);
    /* A signature in an occupied but detached block is not ownership evidence. */
    fs(START,3)[13]&=~0x20u;put(fs(START,2),15,3);
    memcpy(fs(START,12),"AB",2);put(fs(START,12),2,1);
    f=init(START+4096u);f.forbid_start=START+12;f.forbid_end=START+13;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !r.issues);
    assert(strstr(f.pfs_reserved_owners,"10 confirmed, 1 occupied") &&
           strstr(f.pfs_reserved_range,"12-12") && !f.pfs_reserved_partial);

    put(fs(START,8),4,12); /* Same block, now with a validated index pointer. */
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end &&
           strstr(f.pfs_reserved_owners,"11 confirmed, 0 occupied"));

    put(fs(START,12),2,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.last_issue==12u &&
           f.pfs_reserved_partial && !f.pfs_tree);

    pfs_audit_fixture(0);put(fs(START,8),4,12);
    f=init(START+4096u);f.forbid_start=START+12;f.forbid_end=START+13;r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==12u && f.pfs_reserved_partial);

    pfs_audit_fixture(0);put(fs(START,5),4,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && f.pfs_reserved_partial && !f.pfs_tree &&
           strstr(f.pfs_reserved_owners,"5 confirmed, 5 occupied"));
}

static void verify_pfs_data_ownership(void) {
    Fixture f;
    DollyVetReport r;
    for(int super=0;super<=1;++super) {
        pfs_audit_fixture(super);
        if(super)fs(START,8)[25]&=0xf0u; /* Non-data padding bits are not allocations. */
        f=init(START+(super?NB:4096u));r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && !f.pfs_data_ranges &&
               strstr(f.pfs_data_owners,super?"1 allocated, 1 confirmed, 0":"3 allocated, 3 confirmed, 0"));
    }
    pfs_audit_fixture(0);
    fs(START,6)[12]&=~0x30u; /* Detached contiguous range 18–19. */
    fs(START,7)[12]&=~0x55u;fs(START,7)[13]&=~0x55u;
    fs(START,7)[21]&=~1u; /* Last data sector. */
    put(fs(START,2),17,4066);
    f=init(START+4096u);f.forbid_start=START+4017u;f.forbid_end=START+4096u;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !r.issues && !f.forbidden_reads);
    assert(strstr(f.pfs_data_owners,"14 allocated, 3 confirmed, 11") &&
           f.pfs_data_ranges==8 && f.pfs_data_capped &&
           strstr(f.pfs_data_first,"18-19") && strstr(f.pfs_data_last,"4029-4029") &&
           !f.pfs_reserved_partial);
    fs(START,6)[12]|=0x30u;fs(START,7)[12]|=0x55u;fs(START,7)[13]|=0x55u;
    put(fs(START,2),17,4076);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues && f.pfs_data_ranges==1 &&
           strstr(f.pfs_data_owners,"4 allocated, 3 confirmed, 1") &&
           strstr(f.pfs_data_last,"4095-4095"));

    pfs_audit_fixture(0);
    f=init(START+4096u);f.stop_in_pfs_data=2;r=run(&f);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end && f.pfs_tree &&
           !*f.pfs_data_owners && !*f.pfs_data_partial);

    pfs_audit_fixture(0);put(fs(START,5),4,0);
    f=init(START+4096u);r=run(&f);
    assert(!r.reached_end && !*f.pfs_data_owners && !f.pfs_data_ranges &&
           strstr(f.pfs_data_partial,"2 allocated in 4000/4080 mapped blocks"));

    pfs_audit_fixture(0);pfs_live_anode(fs(START,9),9,1,4096,0);
    f=init(START+4096u);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && !*f.pfs_data_owners &&
           strstr(f.pfs_data_partial,"3 allocated in 4080/4080 mapped blocks"));

    pfs_audit_fixture(1);fs(START,18)[21]=3;
    f=init(START+NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !*f.pfs_data_owners &&
           strstr(f.pfs_data_partial,"1 allocated in 108/108 mapped blocks"));
}

static void verify_pfs_counter_preview(void) {
    Fixture f;
    DollyVetReport r;
    for(int super=0;super<=1;++super) {
        pfs_audit_fixture(super);
        const unsigned blocks=super?NB:4096u;
        f=init(START+blocks);r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && !*f.pfs_counter_preview && !f.pfs_preview_withheld);
        put(fs(START,2),17,super?106u:4078u);
        f=init(START+blocks);f.selected_start=START;f.selected_end=START+blocks;r=run(&f);
        assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==1 && !f.forbidden_reads);
        assert(strstr(f.pfs_counter_preview,super?"106 -> 107 blocks":"4078 -> 4077 blocks"));
    }

    pfs_audit_fixture(0);put(fs(START,2),17,4078);put(fs(START,2),15,9);
    f=init(START+4096u);r=run(&f);
    assert(r.issues==2 && !*f.pfs_counter_preview && f.pfs_preview_withheld);

    pfs_audit_fixture(0);put(fs(START,2),15,3);put(fs(START,2),17,4078);
    fs(START,3)[13]&=~0x20u; /* Occupied reserved block with no claimed owner. */
    f=init(START+4096u);r=run(&f);
    assert(!*f.pfs_counter_preview && f.pfs_preview_withheld && !r.reached_end);

    pfs_audit_fixture(0);put(fs(START,2),17,4078);fs(START,6)[12]&=~0x20u;
    f=init(START+4096u);r=run(&f);
    assert(!*f.pfs_counter_preview && f.pfs_preview_withheld && !r.reached_end);

    pfs_audit_fixture(0);put(fs(START,2),17,4078);put(fs(START,5),4,0);
    f=init(START+4096u);r=run(&f);
    assert(!*f.pfs_counter_preview && !r.reached_end);

    pfs_audit_fixture(1);put(fs(START,2),17,106);put(fs(START,4),7,1);
    f=init(START+NB);r=run(&f);
    assert(!*f.pfs_counter_preview && f.pfs_preview_withheld && !r.reached_end);

    pfs_audit_fixture(1);put(fs(START,2),17,106);
    put(fs(START,2),1,word(fs(START,2),1)|4096u); /* Invalid stored geometry. */
    f=init(START+NB);r=run(&f);
    assert(!*f.pfs_counter_preview && f.pfs_preview_withheld);

    pfs_audit_fixture(1);put(fs(START,2),17,106);fs(START,18)[21]=3;
    f=init(START+NB);r=run(&f);
    assert(!*f.pfs_counter_preview && f.pfs_preview_withheld && !r.reached_end);

    pfs_audit_fixture(1);put(fs(START,2),17,106);
    f=init(START+NB);f.stop_in_pfs_data=2;r=run(&f);
    assert(!*f.pfs_counter_preview && r.outcome==DOLLY_VET_STOPPED);

    f=init(START+NB);f.changing_pfs_root=1;r=run(&f);
    assert(f.pfs_root_reads==2 && !*f.pfs_counter_preview && !r.reached_end &&
           strstr(f.last_limit,"Cannot reverify the unchanged PFS root"));
}

static int plan_pfs_counter(Fixture *f,const DollyVetLayout *layout,DollyVetRootChecksumPlan *plan) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={f,poll,line};
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const int ok=dolly_vet_plan_pfs_counter_copy(source,layout,&hooks,plan);
    assert(memcmp(original,data,sizeof(data))==0);
    dolly_block_close(source);
    if(!ok) {
        assert(plan->offset==0u);
        for(unsigned n=0;n<512u;++n)assert(!plan->before[n] && !plan->after[n]);
    }
    return ok;
}

static void verify_pfs_counter_copy(void) {
    DollyVetRootChecksumPlan plan;
    for(int super=0;super<=1;++super) {
        const unsigned blocks=super?NB:4096u;
        const DollyVetLayout layout={START*BS,blocks*BS,512u,2u,UINT32_C(0x50465303)};
        pfs_audit_fixture(super);
        Fixture f=init(START+blocks);
        assert(!plan_pfs_counter(&f,&layout,&plan)); /* clean */
        put(fs(START,2),17,super?106u:4078u);
        f=init(START+blocks);
        assert(plan_pfs_counter(&f,&layout,&plan));
        assert(plan.offset==(START+2u)*BS);
        assert(word(plan.before,17)==(super?106u:4078u));
        assert(word(plan.after,17)==(super?107u:4077u));
        assert(!memcmp(plan.before,plan.after,68u) && !memcmp(plan.before+72u,plan.after+72u,440u));
        memcpy(fs(START,2),plan.after,512u);
        f=init(START+blocks);
        const DollyVetReport r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.issues==0u);

        put(fs(START,2),17,super?106u:4078u);
        DollyVetLayout wrong=layout;
        wrong.start+=BS;
        f=init(START+blocks);
        assert(!plan_pfs_counter(&f,&wrong,&plan)); /* not the selected RDB extent */
        f=init(START+blocks);f.stop_in_pfs_data=2;
        assert(!plan_pfs_counter(&f,&layout,&plan));
        f=init(START+blocks);f.changing_pfs_root=1;
        assert(!plan_pfs_counter(&f,&layout,&plan));
    }
    const DollyVetLayout layout={START*BS,4096u*BS,512u,2u,UINT32_C(0x50465303)};
    pfs_audit_fixture(0);put(fs(START,2),17,4078u);fs(START,6)[12]&=~0x20u;
    Fixture f=init(START+4096u);
    assert(!plan_pfs_counter(&f,&layout,&plan)); /* unknown allocation */
    pfs_audit_fixture(0);put(fs(START,2),17,4078u);put(fs(START,2),15,9u);
    f=init(START+4096u);
    assert(!plan_pfs_counter(&f,&layout,&plan)); /* separate counter mismatch */
}

/* Small synthetic PFS/1 super-index layout, deliberately below the
 * on-device formatter's automatic super-index threshold. */
static void pfs_counter_multi_fixture(void) {
    pfs_audit_fixture(1);
    memcpy(original,block(START),NB*BS);
    fixture(START,DOS0+1u);
    memcpy(block(SECOND),original,NB*BS);
    two_part_rdb(DOS0+1u);
    put(block(2),48,PFS3);sum(block(2),2,64);
    memcpy(fs(START,PAYLOAD),"Keep FFS partition unchanged",28u);
    memcpy(fs(SECOND,20),"Keep PFS file data unchanged",28u);
    put(fs(SECOND,2),17,106u);
}

static void verify_pfs_counter_multi(void) {
    const DollyVetLayout ffs={START*BS,NB*BS,512u,2u,DOS0+1u};
    const DollyVetLayout pfs={SECOND*BS,NB*BS,512u,2u,PFS3};
    DollyVetRootChecksumPlan plan;
    pfs_counter_multi_fixture();
    Fixture f=init(BOTH);f.selection=0;
    DollyVetReport r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.choice_count==2);
    f=init(BOTH);
    assert(!plan_pfs_counter(&f,&ffs,&plan));
    f=init(BOTH);f.selection=1;
    r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==1u && f.pfs_super);
    f=init(BOTH);
    f.forbid_start=START;f.forbid_end=SECOND;
    assert(plan_pfs_counter(&f,&pfs,&plan));
    assert(plan.offset==(SECOND+2u)*BS);
    memcpy(fs(SECOND,2),plan.after,512u);
    const size_t changed=(SECOND+2u)*BS+71u;
    assert(!memcmp(original,data,changed) &&
           !memcmp(original+changed+1u,data+changed+1u,sizeof(data)-changed-1u));
    assert(original[changed]==106u && data[changed]==107u);
    f=init(BOTH);f.selection=1;
    r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.pfs_super);
}

static int plan_pfs_bitmap(Fixture *f,const DollyVetLayout *layout,DollyVetPfsBitmapCopyPlan *plan) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={f,poll,line};
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const int ok=dolly_vet_plan_pfs_bitmap_copy(source,layout,&hooks,plan);
    assert(memcmp(original,data,sizeof(data))==0);
    dolly_block_close(source);
    if(!ok)assert(!plan->patches && !plan->count && !plan->newly_used);
    return ok;
}

static void verify_pfs_bitmap_copy(void) {
    DollyVetPfsBitmapCopyPlan plan={0};
    for(int super=0;super<=1;++super) {
        const unsigned blocks=super?NB:4096u, page=super?8u:6u;
        const DollyVetLayout layout={START*BS,blocks*BS,512u,2u,PFS3};
        pfs_audit_fixture(super);
        Fixture f=init(START+blocks);
        assert(!plan_pfs_bitmap(&f,&layout,&plan)); /* healthy */
        fs(START,page)[12]|=0x80u;
        if(!super)fs(START,page+1u)[12]|=0x80u;
        if(super)put(fs(START,2),17,108u);
        f=init(START+blocks);
        assert(plan_pfs_bitmap(&f,&layout,&plan));
        assert(plan.newly_used==(super?1u:2u) && plan.count==2u);
        assert(plan.patches[0].offset==(START+page)*BS);
        if(super)assert(plan.patches[1].offset==(START+2u)*BS);
        else assert(plan.patches[1].offset==(START+page+1u)*BS);
        for(unsigned i=0;i<plan.count;++i)
            memcpy(data+plan.patches[i].offset,plan.patches[i].after,512u);
        dolly_vet_pfs_bitmap_copy_free(&plan);
        f=init(START+blocks);
        assert(run(&f).outcome==DOLLY_VET_CHECKED);

        fs(START,page)[12]|=0x80u;
        DollyVetLayout shifted=layout;shifted.start+=BS;
        f=init(START+blocks);
        assert(!plan_pfs_bitmap(&f,&shifted,&plan)); /* wrong partition */
        f=init(START+blocks);f.stop_in_pfs_data=2;
        assert(!plan_pfs_bitmap(&f,&layout,&plan)); /* cancelled */
        f=init(START+blocks);f.changing_pfs_root=1;
        assert(!plan_pfs_bitmap(&f,&layout,&plan)); /* unstable root */
        fs(START,page)[12]&=~0x20u;
        f=init(START+blocks);
        assert(!plan_pfs_bitmap(&f,&layout,&plan)); /* unknown allocated owner */
    }
    const DollyVetLayout layout={(uint64_t)SECOND*BS,NB*BS,512u,2u,PFS3};
    pfs_counter_multi_fixture();
    fs(SECOND,8)[12]|=0x80u;
    Fixture f=init(BOTH);
    assert(plan_pfs_bitmap(&f,&layout,&plan) && plan.newly_used==1u && plan.count==2u);
    for(unsigned i=0;i<plan.count;++i) {
        assert(plan.patches[i].offset>=layout.start &&
               plan.patches[i].offset<layout.start+layout.length);
        memcpy(data+plan.patches[i].offset,plan.patches[i].after,512u);
    }
    assert(!memcmp(original,data,SECOND*BS));
    assert(!memcmp(fs(SECOND,20),"Keep PFS file data unchanged",28u));
    dolly_vet_pfs_bitmap_copy_free(&plan);
    f=init(BOTH);f.selection=1;
    DollyVetReport r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.issues==0u);
}

static void verify_pfs_bitmap_with_deleted_directory(void) {
    const DollyVetLayout layout={START*BS,NB*BS,BS,2u,PFS3};
    pfs_audit_fixture(1);
    unsigned char *root=fs(START,2),*ext=fs(START,4),*page=fs(START,8);
    put(root,1u,1u|8u|16u|32u|128u|256u); /* Hard disk + extended DD. */
    put(root,13u,23u);                      /* Two additional 1 KiB reserved slots. */
    put(root,17u,103u);
    pfs_live_anode(fs(START,14),6u,1u,24u,0u); /* Live file after both DDs. */
    ext[55]=2u;
    put(ext,36u,20u);put(ext,37u,22u);
    memcpy(fs(START,20),"DD",2u);memcpy(fs(START,22),"DD",2u);
    put(fs(START,22),2u,1u);
    Fixture f=init(START+NB);
    assert(run(&f).outcome==DOLLY_VET_CHECKED);
    page[12]|=0x80u;
    f=init(START+NB);
    DollyVetReport r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end &&
           f.pfs_reserved_partial && strstr(f.pfs_reserved_range,"-23"));
    DollyVetPfsBitmapCopyPlan plan={0};
    f=init(START+NB);
    assert(plan_pfs_bitmap(&f,&layout,&plan) && plan.count==1u && plan.newly_used==1u);
    assert(plan.patches[0].offset==(START+8u)*BS);
    dolly_vet_pfs_bitmap_copy_free(&plan);
    /* If the DD ownership is truly unverified, the planner cannot waive it. */
    put(ext,37u,0u);
    f=init(START+NB);
    assert(!plan_pfs_bitmap(&f,&layout,&plan));
}

static void verify_pfs_index_damage_fail_closed(void) {
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    assert(j);
    for(unsigned mode=0;mode<3u;++mode) {
        const DollyVetLayout layout={START*BS,4096u*BS,BS,2u,PFS3};
        pfs_audit_fixture(0);
        /* Reserved slot 12 is free. COW or quick-format may leave
         * a plausible historical MI with a greater datestamp here. */
        const unsigned index=5u,stale=12u;
        memcpy(fs(START,stale),fs(START,index),BS);
        put(fs(START,stale),1u,200u);
        if(mode==0u)put(fs(START,2),24u,0u);         /* lost root link */
        if(mode==1u)put(fs(START,2),24u,stale);      /* root points into a free slot */
        if(mode==2u)put(fs(START,index),2u,1u);     /* rooted index has wrong sequence */
        fs(START,6)[12]|=0x80u; /* plausible live ownership issue, downstream */
        Fixture f=init(START+4096u);
        DollyVetReport r=run(&f);
        assert(!r.reached_end && r.issues);
        f=init(START+4096u);
        DollyVetRootChecksumPlan counter;
        assert(!plan_pfs_counter(&f,&layout,&counter));
        DollyVetPfsBitmapCopyPlan plan={0};
        f=init(START+4096u);
        assert(!plan_pfs_bitmap(&f,&layout,&plan));
        f=init(START+4096u);
        DollyBlockSource *src=NULL;
        assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&src)==DOLLY_BLOCK_OK);
        memcpy(original,data,sizeof(data));
        assert(!dolly_vet_special_journal_plan(src,&layout,NULL,"fixture",0,j));
        assert(!dolly_vet_bitmap_journal_size(j) && !memcmp(original,data,sizeof(data)));
        dolly_block_close(src);
    }
    free(j);
}

static int plan_pfs_index_sequence(Fixture *f,const DollyVetLayout *layout,
                                   DollyVetRootChecksumPlan *plan) {
    DollyBlockSource *src=NULL;
    const DollyVetHooks h={f,poll,line};
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&src)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const int ok=dolly_vet_plan_pfs_index_sequence_copy(src,layout,&h,plan);
    assert(!memcmp(original,data,sizeof(data)));
    dolly_block_close(src);
    if(!ok)assert(!plan->offset);
    return ok;
}

static void verify_pfs_index_sequence_repair(void) {
    DollyVetRootChecksumPlan plan;
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    assert(j);
    for(unsigned super=0;super<=1u;++super) {
        const unsigned blocks=super?NB:4096u,index=super?6u:5u,page=super?8u:6u;
        const DollyVetLayout layout={START*BS,blocks*BS,BS,2u,PFS3};
        pfs_audit_fixture((int)super);
        Fixture f=init(START+blocks);
        assert(!plan_pfs_index_sequence(&f,&layout,&plan)); /* valid ordinal */
        put(fs(START,index),2u,42u);
        f=init(START+blocks);
        assert(plan_pfs_index_sequence(&f,&layout,&plan));
        assert(plan.offset==(START+index)*BS);
        assert(plan.before[11]==42u && plan.after[11]==0u);
        assert(!memcmp(plan.before,plan.after,11u) &&
               !memcmp(plan.before+12u,plan.after+12u,500u));
        memcpy(data+plan.offset,plan.after,BS);
        f=init(START+blocks);
        assert(run(&f).outcome==DOLLY_VET_CHECKED);

        for(unsigned defect=0;defect<9u;++defect) {
            pfs_audit_fixture((int)super);
            put(fs(START,index),2u,42u);
            f=init(START+blocks);
            if(defect==0u)put(fs(START,page),2u,42u); /* child disagrees with anchored slot */
            if(defect==1u)put(fs(START,2),24u,0u); /* no attached MI */
            if(defect==2u)fs(START,page)[12]|=0x80u; /* additional live allocation fault */
            if(defect==3u)put(fs(START,index),8u,page); /* out-of-geometry pointer */
            if(defect==4u)f.changing_pfs_root=1; /* root changes while overlay is read */
            if(defect==5u) { /* torn MI second read / final preimage */
                f.change_pfs_index_on_read=2u;
                f.changed_pfs_index_offset=(START+index)*BS;
            }
            if(defect==6u)put(fs(START,page),1u,1u); /* child from future generation */
            if(defect==7u) {
                /* A second plausible MI is genuinely allocated but unattached.
                 * The fully reconciled reserved map must reject it. */
                if(super) {
                    put(fs(START,2),13u,21u);
                    pfs_live_anode(fs(START,14),6u,1u,22u,0u);
                    put(fs(START,2),17u,105u);
                    memcpy(fs(START,20),fs(START,index),BS);
                    put(fs(START,20),2u,0u);
                } else {
                    fs(START,3)[13]&=~0x20u;
                    put(fs(START,2),15u,3u);
                    memcpy(fs(START,12),fs(START,index),BS);
                    put(fs(START,12),2u,0u);
                }
            }
            if(defect==8u)f.stop_in_pfs_data=2u;
            assert(!plan_pfs_index_sequence(&f,&layout,&plan));
            DollyBlockSource *src=NULL;
            assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&src)==DOLLY_BLOCK_OK);
            if(defect==4u || defect==5u || defect==8u) {
                /* The dedicated planner already exercises transient changes/Stop. */
                dolly_block_close(src);
                continue;
            }
            assert(!dolly_vet_special_journal_plan(src,&layout,NULL,"fixture",0,j));
            assert(!dolly_vet_bitmap_journal_size(j));
            dolly_block_close(src);
        }
    }
    free(j);
}

static void verify_pfs_missing_mi_survey(void) {
    const DollyVetLayout layout={START*BS,4096u*BS,BS,2u,PFS3};
    DollyVetBitmapJournal *j=malloc(sizeof(*j));
    assert(j);
    for(unsigned defect=0;defect<7u;++defect) {
        pfs_audit_fixture(0);
        const unsigned linked=5u,historical=12u;
        memcpy(fs(START,historical),fs(START,linked),BS);
        put(fs(START,2),24u,0u);
        Fixture f=init(START+4096u);
        if(defect==1u) { /* two allocated, equivalent MI signatures */
            fs(START,3)[13]&=~0x20u;
            put(fs(START,2),15u,3u);
        }
        if(defect==2u)put(fs(START,6),2u,7u); /* bad child sequence */
        if(defect==3u) { /* both MI signatures free */
            fs(START,3)[12]|=0x10u;
            put(fs(START,2),15u,5u);
        }
        if(defect==4u)f.bad_block=START+12u; /* incomplete reserved survey */
        if(defect==5u)f.changing_pfs_root=1;
        if(defect==6u)f.stop_missing_mi_survey=1;
        memcpy(original,data,sizeof(data));
        DollyVetReport r=run(&f);
        assert(!memcmp(original,data,sizeof(data)));
        assert(!r.reached_end && r.issues==1u);
        assert(r.outcome==(defect==6u?DOLLY_VET_STOPPED:DOLLY_VET_INCOMPLETE));
        assert(f.mi_corroborated==(defect==0u) && f.mi_generation_unverified==(defect==0u));
        if(defect==0u) {
            assert(f.mi_historical==1u && f.mi_allocated==1u &&
                   f.mi_corroborated_block==linked && f.mi_no_repair);
        }
        if(defect==1u)assert(f.mi_allocated==2u && f.mi_no_unique && f.mi_no_repair);
        if(defect==2u || defect==5u)assert(f.mi_uncorroborated && f.mi_no_repair);
        if(defect==3u)assert(f.mi_historical==2u && !f.mi_allocated && f.mi_no_unique);
        if(defect==4u)assert(f.mi_read_failed);
        f=init(START+4096u);
        DollyBlockSource *src=NULL;
        assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&src)==DOLLY_BLOCK_OK);
        DollyVetRootChecksumPlan seq;
        DollyVetPfsBitmapCopyPlan plan;
        assert(!dolly_vet_plan_pfs_index_sequence_copy(src,&layout,NULL,&seq));
        assert(!dolly_vet_plan_pfs_bitmap_copy(src,&layout,NULL,&plan));
        assert(!dolly_vet_special_journal_plan(src,&layout,NULL,"fixture",0,j));
        dolly_block_close(src);
        assert(!memcmp(original,data,sizeof(data)));
    }
    free(j);
}

typedef struct SparsePfsLimits {
    uint64_t size,start;
    unsigned volume_reads;
} SparsePfsLimits;

/* Map the existing small fixture to an arbitrary byte offset without
 * allocating gigabytes or assuming a host filesystem supports holes. */
static DollyBlockReadResult sparse_pfs_read(void *context,uint64_t offset,void *buf,size_t bytes) {
    SparsePfsLimits *f=context;
    assert(offset<=f->size && bytes<=f->size-offset);
    if(offset<f->start && bytes<=START*BS && offset<=START*BS-bytes)
        memcpy(buf,data+(size_t)offset,bytes);
    else if(offset>=f->start && bytes<=NB*BS && offset-f->start<=NB*BS-bytes) {
        ++f->volume_reads;
        memcpy(buf,block(START)+(size_t)(offset-f->start),bytes);
    } else {
        assert(0 && "unexpected read outside the header or fixture");
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0u};
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void verify_pfs_large_image_limits(void) {
    DollyBlockSource *source=NULL;
    DollyVetRootChecksumPlan plan;
    DollyVetLayout layout={0};
    SparsePfsLimits map={0};
    pfs_audit_fixture(1);
    put(fs(START,2),17,106u);

    /* A small, auditable partition starts past 4 GiB. Constructing a
     * plan must preserve its 64-bit absolute byte offset. */
    const uint32_t first_cyl=524289u;
    map.start=(uint64_t)first_cyl*16u*BS;
    map.size=map.start+NB*BS;
    put(block(1),41,first_cyl);put(block(1),42,first_cyl+NB/16u-1u);sum(block(1),2,64);
    put(block(0),16,first_cyl+NB/16u);sum(block(0),2,64);
    assert(dolly_block_open_backend(map.size,sparse_pfs_read,close_noop,&map,&source)==DOLLY_BLOCK_OK);
    DollyVetReport r=dolly_vet_image_pick_layout(source,NULL,NULL,NULL,&layout);
    assert(map.start>UINT32_MAX && r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==1u);
    assert(layout.start==map.start && layout.length==NB*BS && map.volume_reads>0u);
    assert(dolly_vet_plan_pfs_counter_copy(source,&layout,NULL,&plan));
    assert(plan.offset==map.start+2u*BS && word(plan.before,17)==106u && word(plan.after,17)==107u);
    dolly_block_close(source);source=NULL;
    map.size=DOLLY_VET_PFS_COPY_MAX_BYTES+BS;
    assert(dolly_block_open_backend(map.size,sparse_pfs_read,close_noop,&map,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_vet_plan_pfs_counter_copy(source,&layout,NULL,&plan) && !plan.offset);
    dolly_block_close(source);source=NULL;

    /* The former 1 GiB limit now admits PFS only. Its deliberately
     * incorrect root size must be diagnosed, not silently allowed. */
    const uint32_t blocks=UINT32_C(2097152)+16u;
    map=(SparsePfsLimits){.size=(uint64_t)(START+blocks)*BS,.start=START*BS};
    put(block(1),41,1u);put(block(1),42,blocks/16u);sum(block(1),2,64);
    put(block(0),16,1u+blocks/16u);sum(block(0),2,64);
    assert(dolly_block_open_backend(map.size,sparse_pfs_read,close_noop,&map,&source)==DOLLY_BLOCK_OK);
    r=dolly_vet_image_pick_layout(source,NULL,NULL,NULL,&layout);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && r.issues==1u && map.volume_reads==2u);
    assert(layout.length==(uint64_t)blocks*BS);

    /* OFS/FFS retains its old 1 GiB guard. */
    map.volume_reads=0;
    put(block(1),48,DOS0+1u);sum(block(1),2,64);
    r=dolly_vet_image_pick_layout(source,NULL,NULL,NULL,&layout);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !map.volume_reads && !layout.length);
    dolly_block_close(source);source=NULL;

    const uint32_t too_large=UINT32_C(16777216)+16u;
    map.size=(uint64_t)(START+too_large)*BS;
    put(block(1),42,too_large/16u);put(block(1),48,PFS3);sum(block(1),2,64);
    put(block(0),16,1u+too_large/16u);sum(block(0),2,64);
    assert(dolly_block_open_backend(map.size,sparse_pfs_read,close_noop,&map,&source)==DOLLY_BLOCK_OK);
    r=dolly_vet_image_pick_layout(source,NULL,NULL,NULL,&layout);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !map.volume_reads && !layout.length);
    dolly_block_close(source);
}

static void verify_special_journal(void) {
    DollyVetBitmapJournal *j=malloc(sizeof(*j)),*loaded=malloc(sizeof(*loaded));
    unsigned char *packet=malloc(DOLLY_VET_BITMAP_JOURNAL_MAX);
    assert(j && loaded && packet);
    for(unsigned mode=0;mode<12u;++mode) {
#ifdef DOLLY_VET_NATIVE_QA
        if(mode==5u || mode==10u)continue; /* compact fixture needs three 2 MiB images */
#endif
        const int pfs_bitmap=mode>=5u && mode<8u;
        const int sfs_pair=mode==8u || mode==9u;
        const int pfs_index=mode>=10u;
        const unsigned mi=mode==10u?5u:6u;
        const uint32_t type=mode>=4u && !sfs_pair?PFS3:UINT32_C(0x53465300)+2u*(mode%2u);
        const unsigned start=mode<4u || sfs_pair || mode==6u || mode==11u?SECOND:START;
        const unsigned blocks=mode==5u || mode==10u?4096u:NB;
        const DollyVetLayout l={start*BS,blocks*BS,BS,2u,type};
        const size_t size=(start+blocks)*BS;
        unsigned char *disk=calloc(1,size),*healthy=calloc(1,size),*damaged=calloc(1,size);
        assert(disk && healthy && damaged);
        if(mode==6u || mode==11u) {
            pfs_counter_multi_fixture();
            put(fs(SECOND,2),17u,107u);
        } else if(mode>=4u && !sfs_pair)pfs_audit_fixture(mode!=5u && mode!=10u);
        else {
            const unsigned sfs2=mode%2u;
            two_parts();
            put(block(2),48,type);sum(block(2),2,64);
            memset(block(SECOND),0,NB*BS);
            unsigned char *root=fs(SECOND,0),*obj=fs(SECOND,3);
            root[13]=sfs2?4u:3u;
            put(root,9,SECOND*BS);put(root,11,BOTH*BS);
            put(root,12,NB);put(root,13,BS);
            put(root,25,2);put(root,26,3);put(root,27,17);put(root,28,6);
            memcpy(fs(SECOND,NB-1u),root,BS);
            put(obj,7,1u);obj[sfs2?50:48]=128;
            memcpy(obj+(sfs2?51:49),"Audit SFS",sizeof("Audit SFS"));
            sfs_seal(fs(SECOND,5),0x54524f4bu,5,type);
            sfs_live_fixture(type);
        }
        if(pfs_bitmap)fs(start,mode==5u?16u:20u)[0]='K';
        const size_t stored=size<sizeof(data)?size:sizeof(data);
        memcpy(healthy,data,stored);
        if(pfs_index)put(fs(start,mi),2u,42u);
        else if(mode==4u)put(fs(START,2),17u,106u);
        else if(pfs_bitmap) {
            const unsigned page=mode==5u?6u:8u;
            fs(start,page)[12]|=0x80u;
            if(mode==5u)fs(start,page+1u)[12]|=0x80u; /* bitmap pages only */
            if(mode==6u)put(fs(start,2),17u,108u); /* bitmap and root count */
            /* Mode 7: one bitmap sector; recorded count is already right. */
        } else if(sfs_pair) {
            fs(SECOND,0)[4]^=1u;fs(SECOND,NB-1u)[6]^=8u;
        } else if(mode<2u)fs(SECOND,NB-1u)[4]^=1u;
        else {
            unsigned char *bt=fs(SECOND,34),*obj=fs(SECOND,3);
            bt[12u+40u/8u]^=128u;
            sfs_seal(bt,0x42544d50u,34u,type);
            put(obj,121u,NB-37u);sfs_seal(obj,0x4f424a43u,3u,type);
        }
        memcpy(disk,data,stored);memcpy(damaged,disk,size);
        DollyBlockSource *src=NULL;
        assert(dolly_block_open_backend(size,get_large_bitmap,close_noop,disk,&src)==DOLLY_BLOCK_OK);
        DollyVetLayout wrong=l;wrong.start+=BS;
        assert(!dolly_vet_special_journal_plan(src,&wrong,NULL,"scsi.device / Unit 1",77u,j));
        assert(dolly_vet_special_journal_plan(src,&l,NULL,"scsi.device / Unit 1",77u,j));
        assert(j->kind==(pfs_bitmap?DOLLY_VET_JOURNAL_PFS_BITMAP:
            mode==4u?DOLLY_VET_JOURNAL_PFS_COUNTER:
            pfs_index?DOLLY_VET_JOURNAL_PFS_INDEX_SEQUENCE:
            sfs_pair?DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM:
            mode<2u?DOLLY_VET_JOURNAL_SFS_ROOT:DOLLY_VET_JOURNAL_SFS_BITMAP));
        assert(j->count==(mode==2u || mode==3u || mode==5u || mode==6u || sfs_pair?1u:0u));
        if(pfs_bitmap) {
            const unsigned first=mode==5u?6u:8u;
            if(j->count)assert(j->page[0].offset==(start+first)*BS);
            assert(j->root.offset==(start+(mode==5u?7u:mode==6u?2u:8u))*BS);
        }
        if(pfs_index) {
            assert(j->root.offset==(start+mi)*BS &&
                   j->root.before[11]==42u && j->root.after[11]==0u);
        }
        if(sfs_pair) {
            assert(j->page[0].offset==(BOTH-1u)*BS && j->root.offset==SECOND*BS);
            disk[(BOTH-1u)*BS+100u]^=1u;
            assert(!dolly_vet_special_journal_plan(src,&l,NULL,"scsi.device / Unit 1",77u,loaded));
            disk[(BOTH-1u)*BS+100u]^=1u;
        }
        assert(dolly_vet_bitmap_disk_crc(src,j,0,NULL,NULL,&j->disk_crc));
        const size_t encoded=dolly_vet_bitmap_journal_size(j);
        assert(encoded && dolly_vet_bitmap_journal_encode(j,packet,encoded) &&
               !memcmp(packet,"DVM3",4u));
        assert(dolly_vet_bitmap_journal_decode(packet,encoded,loaded));
        packet[encoded-1u]^=1u;
        assert(!dolly_vet_bitmap_journal_decode(packet,encoded,loaded));
        packet[encoded-1u]^=1u;
        assert(dolly_vet_bitmap_journal_decode(packet,encoded,loaded));
        BitmapTransaction tx={.disk=disk,.root=j->root.offset,.online=1,.special=1};
        const DollyVetSectorIO io={&tx,bitmap_tx_idle,bitmap_tx_flush,bitmap_tx_read,bitmap_tx_write};
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,0,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(!tx.writes && !memcmp(disk,damaged,size));
        loaded->root.after[493u]^=1u;
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(!tx.writes);
        assert(dolly_vet_bitmap_journal_decode(packet,encoded,loaded));
        if(pfs_bitmap) {
            /* A structurally plausible journal cannot patch an unrelated
             * sector or clear an extra bit, even with a valid disk CRC. */
            DollyVetRootChecksumPlan *p=loaded->count?&loaded->page[0]:&loaded->root;
            p->after[12u]&=~0x20u;
            assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(!tx.writes && !memcmp(disk,damaged,size));
            p->offset=l.start+(mode==5u?16u:20u)*BS;
            memcpy(p->before,disk+p->offset,BS);
            memcpy(p->after,p->before,BS);
            p->after[0]=0;
            assert(dolly_vet_bitmap_journal_size(loaded));
            assert(dolly_vet_bitmap_disk_crc(src,loaded,0,NULL,NULL,&loaded->disk_crc));
            assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(!tx.writes && !memcmp(disk,damaged,size));
            assert(dolly_vet_bitmap_journal_decode(packet,encoded,loaded));
        }
        if(pfs_index) {
            loaded->root.after[11]=1u; /* plausible ordinal, but not the anchored slot */
            assert(dolly_vet_bitmap_journal_size(loaded)==encoded);
            assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(!tx.writes && !memcmp(disk,damaged,size));
            assert(dolly_vet_bitmap_journal_decode(packet,encoded,loaded));
        }
        disk[size-BS+123u]^=1u;
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(!tx.writes);
        memcpy(disk,damaged,size);
        tx.online=0;
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(!tx.writes);
        tx.online=1;
        if(!j->count) {
            assert(dolly_vet_repair_can_omit_file(loaded));
            assert(dolly_vet_repair_session_write(src,loaded,&io,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
            assert(tx.writes==1 && !memcmp(disk,healthy,size));
            assert(dolly_vet_repair_session_write(src,loaded,&io,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
            assert(tx.writes==2 && !memcmp(disk,damaged,size));
        } else {
            assert(!dolly_vet_repair_can_omit_file(loaded));
            assert(dolly_vet_repair_session_write(src,loaded,&io,0,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(!tx.writes);
        }
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,0,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(disk,healthy,size));
        assert(dolly_vet_device_volume(src,&l,0u,NULL).outcome==DOLLY_VET_CHECKED);
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(disk,damaged,size));
        for(unsigned direction=0;direction<2u;++direction)
            for(unsigned fail=1;fail<=j->count+1u;++fail) {
                memcpy(disk,direction?healthy:damaged,size);
                tx=(BitmapTransaction){.disk=disk,.online=1,.special=1,.fail_at=fail,.fail_kind=2};
                assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,direction,NULL,NULL)==
                       DOLLY_VET_SECTOR_UNCERTAIN);
                tx=(BitmapTransaction){.disk=disk,.online=1,.special=1};
                assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_VERIFIED);
                assert(!memcmp(disk,damaged,size));
            }
        memcpy(disk,healthy,size);disk[j->root.offset+499u]^=1u;
        tx=(BitmapTransaction){.disk=disk,.online=1,.special=1};
        assert(dolly_vet_bitmap_disk_write(src,loaded,&io,1,1,NULL,NULL)==DOLLY_VET_SECTOR_REFUSED);
        assert(!tx.writes);
        dolly_block_close(src);
        free(disk);free(healthy);free(damaged);
    }
    free(j);free(loaded);free(packet);
}

static DollyVetReport independently_validate(Fixture *f,const DollyVetLayout *direct,
    DollyVetPick pick,DollyVetLayout *selected) {
    DollyBlockSource *source=NULL;
    const DollyVetHooks hooks={f,poll,line};
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&source)==DOLLY_BLOCK_OK);
    memcpy(original,data,sizeof(data));
    const DollyVetReport r=dolly_vet_validate_ffs(source,direct,0u,&hooks,pick,f,selected);
    dolly_block_close(source);
    assert(!memcmp(original,data,sizeof(data)));
    return r;
}

static void verify_independent_ffs_validate(void) {
    fixture(0,DOS0+1u);
    Fixture f=init(NB);
    DollyVetLayout selected={0};
    const DollyVetLayout direct={0,NB*BS,BS,2,DOS0+1u};
    DollyVetReport r=independently_validate(&f,&direct,NULL,&selected);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && f.validates_bitmap==1);
    assert(selected.dos_type==DOS0+1u && f.validate_walk==1);
    used(PAYLOAD,0);used(PAYLOAD+5u,1);
    f=init(NB);
    r=independently_validate(&f,NULL,NULL,NULL);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==2u);
    assert(f.validate_free_claim==1 && f.validate_unknown_owner==1);
    put(block(ROOT),78,0);sum(block(ROOT),5,128);
    f=init(NB);
    r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end);
    f=init(NB);
    r=independently_validate(&f,NULL,NULL,NULL);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && r.issues==1u);
    assert(f.validate_walk==1 && !f.validates_bitmap && !f.validate_unknown_owner &&
           !f.validate_free_claim);
    /* Invalid header flag does not hide a second, independent ownership conflict. */
    put(block(DIR),7,FILEHDR);sum(block(DIR),5,128);
    f=init(NB);
    r=independently_validate(&f,NULL,NULL,NULL);
    assert(r.outcome==DOLLY_VET_FINDINGS && !r.reached_end && f.validate_conflict==1);
    assert(!f.validate_walk && !f.validates_bitmap && !f.validate_unknown_owner);
    fixture(0,DOS0+1u);
    block(MAP)[0]^=1u;
    f=init(NB);
    r=independently_validate(&f,NULL,NULL,NULL);
    assert(r.outcome==DOLLY_VET_FINDINGS && r.reached_end && f.validate_bad_checksum==1);
    assert(f.validate_walk==1 && !f.validate_unknown_owner);
    f=init(NB);
    f.cancel_after=512u;
    r=independently_validate(&f,NULL,NULL,NULL);
    assert(r.outcome==DOLLY_VET_STOPPED && !r.reached_end);
    fixture(START,DOS0+1u);
    two_part_rdb(DOS0+1u);
    put(block(2),48,UINT32_C(0x50465303));sum(block(2),2,64);
    f=init(BOTH);
    f.selection=0;
    f.forbid_start=SECOND;f.forbid_end=BOTH;
    r=independently_validate(&f,NULL,choose,&selected);
    assert(r.outcome==DOLLY_VET_CHECKED && r.reached_end && selected.start==START*BS);
    assert(f.choice_count==1u && f.first_choice_number==1u);
    put(block(1),48,UINT32_C(0x53465300));sum(block(1),2,64);
    f=init(BOTH);
    r=independently_validate(&f,NULL,choose,&selected);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.reached_end && !f.picks &&
           !selected.length && strstr(f.last_limit,"No supported OFS/FFS"));
}

#ifdef DOLLY_PFS_RELOCATION_HOST_PROOF
extern int dolly_pfs_relocation_open_host_preview(DollyBlockSource *,uint64_t,uint32_t,uint32_t,DollyBlockSource **);
typedef struct PfsRelocationFixture { unsigned char *image; unsigned payload_reads; } PfsRelocationFixture;
static DollyBlockReadResult pfs_relocation_fixture_read(void *ctx,uint64_t off,void *dst,size_t bytes) {
    PfsRelocationFixture *f=ctx;
    /* Model native device I/O; no sub-sector or outside-partition reads. */
    assert(off>=START*BS && !(off%BS) && !(bytes%BS));
    if(off+bytes>(START+16u)*BS)++f->payload_reads;
    memcpy(dst,f->image+(size_t)off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void verify_pfs_relocation_host_proof(void) {
    for(unsigned mode=0;mode<6u;++mode) {
        const int positive=mode<2u || mode==5u;
        const uint32_t target=mode==1?4032u:mode==2?18u:mode==5?4017u:4000u;
        uint32_t tail=4016u;
        pfs_audit_fixture(0);
        if(mode==1) {
            tail=4050;
            pfs_live_anode(fs(START,9),9,1,tail,0);
            fs(START,7)[12]|=0x80u;
            fs(START,7)[12+(tail-4016u)/8u]&=(unsigned char)~(128u>>((tail-4016u)%8u));
        }
        if(mode==3) {fs(START,6)[12]&=~0x20u;put(fs(START,2),17,4076);}
        if(mode==4) put(fs(START,5),4,0);
        if(mode==5) {
            pfs_live_anode(fs(START,9),9,2,4016,0);
            fs(START,7)[12]&=~0x40u;
            put(fs(START,2),17,4076);
            put(fs(START,10)+26,0,1536u);
        }
        memset(fs(START,16),0x6d,BS);
        memset(fs(START,17),0x5c,BS);
        const size_t size=(START+4096u)*BS;
        unsigned char *image=calloc(1,size),*original=malloc(size),*output=NULL;
        assert(image && original);
        memcpy(image,data,sizeof(data));
        memset(image+(START+tail)*BS,0xa7,BS);
        if(mode==5)memset(image+(START+tail+1u)*BS,0xb8,BS);
        memcpy(original,image,size);
        PfsRelocationFixture fixture={image,0};
        DollyBlockSource *input=NULL,*preview=NULL;
        assert(dolly_block_open_backend(size,pfs_relocation_fixture_read,close_noop,&fixture,&input)==DOLLY_BLOCK_OK);
        assert(dolly_pfs_relocation_open_host_preview(input,START*BS,4096u,target,&preview)==positive);
        assert(!fixture.payload_reads); /* Audits/plan never read payload. */
        if(positive) {
            assert(preview && dolly_block_size(preview)==target*BS);
            output=malloc(target*BS);
            assert(output);
            const size_t split=17u*BS+211u; /* Cross sector and relocation boundary. */
            assert(dolly_block_read(preview,split,output+split,target*BS-split).status==DOLLY_BLOCK_OK);
            assert(dolly_block_read(preview,0,output,split).status==DOLLY_BLOCK_OK);
            assert(fixture.payload_reads && word(output+2u*BS,21)==target);
            assert(word(output+9u*BS+16u+12u*9u,1)==18u);
            assert(word(output+9u*BS+16u+12u*6u,2)==9u);
            assert(!memcmp(output+18u*BS,image+(START+tail)*BS,BS));
            assert(!memcmp(output+16u*BS,fs(START,16),BS));
            assert(!memcmp(output+17u*BS,fs(START,17),BS));
            assert(!memcmp(output+10u*BS,fs(START,10),2u*BS));
            if(mode==5) {
                unsigned char zero[BS]={0};
                assert(!memcmp(output+19u*BS,image+(START+tail+1u)*BS,BS));
                assert(!memcmp(output+4016u*BS,zero,BS));
                assert(word(output+9u*BS+16u+12u*9u,0)==2u);
            }
        } else assert(!preview);
        dolly_block_close(preview);
        unsigned char boot[4];
        unsigned char sector[BS];
        assert(dolly_block_read(input,START*BS,sector,sizeof(sector)).status==DOLLY_BLOCK_OK);
        memcpy(boot,sector,sizeof(boot));
        assert(word(boot,0)==PFS1);
        assert(!memcmp(original,image,size));
        free(output);free(original);dolly_block_close(input);free(image);
    }
}

static void verify_pfs_super_relocation_host_proof(void) {
    for(unsigned mode=0;mode<3u;++mode) {
        pfs_audit_fixture(1);
        pfs_live_anode(fs(START,14),6,1,126u,0);
        fs(START,8)[12]|=0x80u; /* Old block 20 is free. */
        fs(START,8)[12u+(126u-20u)/8u]&=(unsigned char)~(128u>>((126u-20u)%8u));
        memset(fs(START,126),0x6a,BS);
        if(mode==1)put(fs(START,10),3,0); /* Missing super-index IB pointer. */
        if(mode==2) { /* Valid super index cannot license inconsistent stored geometry. */
            put(fs(START,2),1,word(fs(START,2),1)|4096u);
        }
        const size_t size=(START+NB)*BS;
        unsigned char *original=malloc(size);
        assert(original);
        memcpy(original,data,size);
        DollyBlockSource *input=NULL,*preview=NULL;
        PfsRelocationFixture f={data,0};
        assert(dolly_block_open_backend(size,pfs_relocation_fixture_read,close_noop,&f,&input)==DOLLY_BLOCK_OK);
        assert(dolly_pfs_relocation_open_host_preview(input,START*BS,NB,96u,&preview)==(mode==0));
        if(!mode) {
            unsigned char payload[BS],metadata[1024];
            assert(dolly_block_size(preview)==96u*BS);
            assert(dolly_block_read(preview,20u*BS,payload,sizeof(payload)).status==DOLLY_BLOCK_OK);
            assert(!memcmp(payload,fs(START,126),sizeof(payload)));
            assert(dolly_block_read(preview,14u*BS,metadata,sizeof(metadata)).status==DOLLY_BLOCK_OK);
            assert(word(metadata+16u+12u*6u,1)==20u);
            assert(!memcmp(metadata+BS,fs(START,15),BS));
        } else assert(!preview);
        assert(!memcmp(original,data,size));
        free(original);dolly_block_close(preview);dolly_block_close(input);
    }
}

#ifdef DOLLY_PFS_RELOCATION_HOST_BINDING
#include "dolly_pfs_relocation_host_binding.h"
#include <fcntl.h>
#include <unistd.h>

static void verify_pfs_relocation_host_binding(void) {
    char input[]="/tmp/dolly-pfs-bind-source-XXXXXX";
    char output[]="/tmp/dolly-pfs-bind-target-XXXXXX";
    char other[]="/tmp/dolly-pfs-bind-other-XXXXXX";
    int src=mkstemp(input),dst=mkstemp(output),replacement=mkstemp(other);
    assert(src>=0 && dst>=0 && replacement>=0);
    const uint32_t target=4000u;
    pfs_audit_fixture(0);
    assert(write(src,data,sizeof(data))==(ssize_t)sizeof(data));
    assert(ftruncate(src,(START+4096u)*BS)==0);
    assert(ftruncate(dst,target*BS)==0 && ftruncate(replacement,target*BS)==0);
    unsigned char mark=0xa7;
    assert(pwrite(src,&mark,1,(START+4016u)*BS)==1);
    DollyPfsRelocationBinding approved={0},replay={0};
    DollyBlockSource *view=NULL;
    char alias[sizeof(input)+sizeof("-alias")];
    snprintf(alias,sizeof(alias),"%s-alias",input);
    assert(link(input,alias)==0);
    assert(!dolly_pfs_relocation_host_plan(input,alias,START*BS,4096u,target,&approved));
    assert(!approved.valid && unlink(alias)==0);
    assert(symlink(output,alias)==0);
    assert(!dolly_pfs_relocation_host_plan(input,alias,START*BS,4096u,target,&approved));
    assert(!approved.valid && unlink(alias)==0);
    assert(dolly_pfs_relocation_host_plan(input,output,START*BS,4096u,target,&approved));
    assert(!dolly_pfs_relocation_host_restage(input,other,&approved,&view) && !view);
    replay=approved;replay.projection[0]^=1u;
    assert(!dolly_pfs_relocation_host_restage(input,output,&replay,&view) && !view);
    assert(dolly_pfs_relocation_host_restage(input,output,&approved,&view));
    unsigned char seen=0;
    assert(dolly_block_read(view,18u*BS,&seen,1).status==DOLLY_BLOCK_OK && seen==mark);
    assert(pwrite(dst,&mark,1,69)==1);
    assert(dolly_block_read(view,18u*BS,&seen,1).status==DOLLY_BLOCK_EIO);
    dolly_block_close(view);view=NULL;
    assert(!dolly_pfs_relocation_host_restage(input,output,&approved,&view));
    assert(dolly_pfs_relocation_host_plan(input,output,START*BS,4096u,target,&approved));
    assert(pwrite(src,&mark,1,(START+16u)*BS)==1);
    assert(!dolly_pfs_relocation_host_restage(input,output,&approved,&view));
    assert(pread(dst,&seen,1,69)==1 && seen==mark);
    assert(close(src)==0 && close(dst)==0 && close(replacement)==0);
    assert(unlink(input)==0 && unlink(output)==0 && unlink(other)==0);
}
#endif

static int pfs_relocation_parse_u32(const char *text,uint32_t *value) {
    uint32_t v=0;
    if(!*text)return 0;
    for(;*text;++text) {
        if(*text<'0' || *text>'9')return 0;
        const uint32_t digit=(uint32_t)(*text-'0');
        if(v>(UINT32_MAX-digit)/10u)return 0;
        v=v*10u+digit;
    }
    *value=v;
    return 1;
}

static int preview_pfs_relocation(int argc,char **argv) {
    uint32_t start,source_blocks,target;
    if(argc!=6 || !pfs_relocation_parse_u32(argv[3],&start) ||
       !pfs_relocation_parse_u32(argv[4],&source_blocks) ||
       !pfs_relocation_parse_u32(argv[5],&target)) {
        fprintf(stderr,"Usage: %s --preview-pfs-relocation IMAGE START_LBA SOURCE_BLOCKS TARGET_BLOCKS\n",argv[0]);
        return 2;
    }
    DollyBlockSource *input=NULL,*preview=NULL;
    const int ok=dolly_block_open_file(argv[2],&input)==DOLLY_BLOCK_OK &&
        dolly_pfs_relocation_open_host_preview(input,(uint64_t)start*BS,source_blocks,target,&preview);
    if(ok)printf("Verified PFS/3 relocation preview: %lu -> %lu sectors; no writes.\n",
                  (unsigned long)source_blocks,(unsigned long)(dolly_block_size(preview)/BS));
    else fputs("PFS/3 relocation preview unavailable; no writes.\n",stderr);
    dolly_block_close(preview);dolly_block_close(input);
    return ok?0:1;
}

#endif

static const DollySfsCensusExtent *proof_find(const DollySfsLiveCensus *c,uint32_t key) {
    for(unsigned i=0;i<c->extent_count;++i)if(c->extents[i].first==key)return &c->extents[i];
    return NULL;
}
static int proof_compare_payload(DollyBlockSource *input,uint64_t start,const DollySfsLiveCensus *before,
                          DollyBlockSource *view,const DollySfsLiveCensus *after) {
    unsigned char src[BS],dest[BS];
    unsigned compared=0;
    for(unsigned i=0;i<before->extent_count;++i) {
        const DollySfsCensusExtent *a=&before->extents[i];
        if(a->first!=a->head)continue;
        const DollySfsCensusExtent *b=NULL;
        for(unsigned j=0;j<after->extent_count;++j) {
            if(after->extents[j].first==after->extents[j].head && after->extents[j].owner==a->owner) {
                if(b)return 0;
                b=&after->extents[j];
            }
        }
        while(a && b) {
            if(a->owner!=b->owner || a->blocks!=b->blocks || ++compared>before->extent_count)return 0;
            for(uint32_t n=0;n<a->blocks;++n)
                if(dolly_block_read(input,start+(uint64_t)(a->first+n)*BS,src,BS).status!=DOLLY_BLOCK_OK ||
                   dolly_block_read(view,(uint64_t)(b->first+n)*BS,dest,BS).status!=DOLLY_BLOCK_OK ||
                   memcmp(src,dest,BS))return 0;
            if(a->first!=b->first)printf("Object %lu: payload at %lu -> %lu (%lu blocks) matches.\n",
                  (unsigned long)a->owner,(unsigned long)a->first,(unsigned long)b->first,
                  (unsigned long)a->blocks);
            a=a->next?proof_find(before,a->next):NULL;
            b=b->next?proof_find(after,b->next):NULL;
        }
        if(a || b)return 0;
    }
    return compared==before->extent_count && compared==after->extent_count;
}

/* Private runner for rechecking offline native fixtures. Never writes
 * and leaves unrelated partitions out of the selected extent. */
static int sfs_shrink_proof_cli(const char *file,const char *target) {
    DollyBlockSource *source=NULL,*projected=NULL;
    DollyRdb *rdb=calloc(1,sizeof(*rdb));
    DollySfsLiveCensus c={0},after={0};
    const char *why="Could not open a single SFS partition.";
    int rc=1;
    if(!rdb || dolly_block_open_file(file,&source)!=DOLLY_BLOCK_OK ||
       dolly_rdb_scan(source,0,512,16,rdb)!=DOLLY_RDB_OK)goto done;
    DollyVetLayout l={0};
    for(unsigned i=0;i<rdb->partition_count;++i) {
        const DollyPartition *p=&rdb->partitions[i];
        if(p->dos_type!=UINT32_C(0x53465300) && p->dos_type!=UINT32_C(0x53465302))continue;
        if(l.length || p->block_size_longwords!=128u || p->sectors_per_block!=1u ||
           p->preallocated_blocks)goto done;
        l=(DollyVetLayout){p->start_bytes,p->length_bytes,512u,p->reserved_blocks,p->dos_type};
    }
    if(!l.length)goto done;
    why=dolly_sfs_live_census(source,&l,l.start,NULL,&c);
    if(why)goto done;
    printf("SFS/%u live census: blocks=%lu, files=%u, extents=%u, fixed ranges=%u, leaves=%u.\n",
           (unsigned)(l.dos_type&255u),(unsigned long)c.blocks,c.files,c.extent_count,c.fixed_count,c.leaf_count);
    if(strcmp(target,"census")) {
        char *end=NULL;
        uint64_t blocks=strtoul(target,&end,10);
        why="Specify a smaller target block count or census.";
        if(!end || *end || !blocks || blocks>=l.length/512u)goto done;
        DollySfsResizeReport report;
        unsigned moved;
        why=proof_plan_and_stage(source,&l,l.start,l.start,blocks*512u,NULL,
                                          &projected,&report,&moved);
        if(why)goto done;
        const DollyVetLayout staged={0,blocks*BS,BS,l.reserved,l.dos_type};
        why=dolly_sfs_live_census(projected,&staged,l.start,NULL,&after);
        if(why)goto done;
        if(!proof_compare_payload(source,l.start,&c,projected,&after)) {
            why="Not all logical file payloads matched the source.";goto done;
        }
        DollySha256 sha;
        unsigned char digest[DOLLY_SHA256_BYTES],buffer[4096];
        dolly_sha256_init(&sha);
        for(uint64_t at=0;at<staged.length;) {
            const size_t count=staged.length-at<sizeof(buffer)?(size_t)(staged.length-at):sizeof(buffer);
            if(dolly_block_read(projected,at,buffer,count).status!=DOLLY_BLOCK_OK) {
                why="Cannot read the complete projected SFS volume.";goto done;
            }
            dolly_sha256_update(&sha,buffer,count);
            at+=count;
        }
        dolly_sha256_final(&sha,digest);
        printf("Projected partition SHA-256: ");
        for(unsigned i=0;i<sizeof(digest);++i)printf("%02x",(unsigned)digest[i]);
        printf("\nFinal staged audit and payload comparison passed: %u moved extents, %lu blocks. Nothing written.\n",
               moved,(unsigned long)(dolly_block_size(projected)/512u));
    }
    rc=0;
done:
    if(why)fprintf(stderr,"%s\n",why);
    dolly_sfs_live_census_free(&c);dolly_sfs_live_census_free(&after);
    dolly_block_close(projected);dolly_block_close(source);free(rdb);
    return rc;
}

int main(int argc,char **argv) {
#ifdef DOLLY_PFS_RELOCATION_HOST_PROOF
    if(argc>1 && !strcmp(argv[1],"--preview-pfs-relocation"))return preview_pfs_relocation(argc,argv);
    if(argc==3 && !strcmp(argv[1],"--write-pfs-relocation-fixture")) {
        pfs_audit_fixture(0);
        memset(fs(START,16),0x6d,BS);
        memset(fs(START,17),0x5c,BS);
        /* Host plugin sees a dense slice after a synthetic disk prefix. */
        const unsigned char zero[BS]={0};
        unsigned char tail[BS];
        memset(tail,0xa7,sizeof(tail));
        FILE *out=fopen(argv[2],"wb");
        assert(out);
        for(unsigned i=0;i<32u;++i)assert(fwrite(zero,1,BS,out)==BS);
        for(unsigned i=0;i<4096u;++i) {
            const unsigned char *p=i==4016u?tail:
                i<BOTH-START?fs(START,i):zero;
            assert(fwrite(p,1,BS,out)==BS);
        }
        assert(fclose(out)==0);
        return 0;
    }
#endif
    if(argc==4 && !strcmp(argv[1],"--sfs-shrink-proof"))return sfs_shrink_proof_cli(argv[2],argv[3]);
#ifdef DOLLY_VET_NATIVE_QA
    const int no_auditors=argc==2 && !strcmp(argv[1],"missing");
    const int no_sfs_pfs=argc==2 && !strcmp(argv[1],"no-sfs-pfs");
    const int no_ffs=argc==2 && !strcmp(argv[1],"no-ffs");
    const int no_sfs=argc==2 && !strcmp(argv[1],"no-sfs");
    const int no_pfs=argc==2 && !strcmp(argv[1],"no-pfs");
    if(no_auditors || no_sfs_pfs || no_pfs) {
        pfs_audit_fixture(1);Fixture absent=init(NB+START);
        const DollyVetReport result=run(&absent);
        assert(result.outcome==DOLLY_VET_INCOMPLETE && !result.reached_end);
        assert(strstr(absent.last_limit,"PFS audit plugin") ||
               strstr(absent.last_limit,"pfs.plugin"));
        put(fs(START,2),17,106u);
        DollyVetRootChecksumPlan plan;
        const DollyVetLayout layout={START*BS,NB*BS,512u,2u,PFS3};
        absent=init(NB+START);
        assert(!plan_pfs_counter(&absent,&layout,&plan));
    }
    if(no_auditors || no_ffs) {
        fixture(0,DOS0+1u);Fixture ffs=init(NB);
        DollyVetReport ffs_result=run(&ffs);
        assert(ffs_result.outcome==DOLLY_VET_INCOMPLETE && !ffs_result.reached_end);
        assert(strstr(ffs.last_limit,"OFS/FFS audit plugin") ||
               strstr(ffs.last_limit,"ffs.plugin"));
        Evidence evidence={0};
        ffs=init(NB);
        DollyVetHistoryReport history=run_history(&ffs,&evidence);
        assert(!history.complete && !evidence.count && history.current.outcome==DOLLY_VET_INCOMPLETE);
        DollyBlockSource *source=NULL;
        const DollyVetLayout ffs_layout={0,NB*BS,BS,2,DOS0+1u};
        assert(dolly_block_open_backend(ffs.bytes,get,close_noop,&ffs,&source)==DOLLY_BLOCK_OK);
        DollyVetBitmapPlan bitmap={0};
        assert(!dolly_vet_bitmap_plan(source,&ffs_layout,NULL,&bitmap) && !bitmap.patches);
        dolly_block_close(source);
    }
    if(no_sfs || no_pfs) {
        if(no_sfs) {
            /* The SFS-specific fixture needs no bytes written to a device. */
            DollyVetLayout l={0,NB*BS,BS,2,UINT32_C(0x53465300)};
            Fixture f=init(NB);
            DollyBlockSource *source=NULL;
            assert(dolly_block_open_backend(f.bytes,get,close_noop,&f,&source)==DOLLY_BLOCK_OK);
            assert(dolly_vet_device_volume(source,&l,0u,NULL).outcome==DOLLY_VET_INCOMPLETE);
            dolly_block_close(source);
            verify_pfs_allocation_audit();
    verify_pfs_unformat_scope();
        } else verify_sfs_rdb_audit();
        verify_ffs_undelete_read();
        puts("Missing filesystem isolated; other filesystem checks passed");
        return 0;
    }
    if(no_ffs) {
        verify_pfs_allocation_audit();
    verify_pfs_unformat_scope();
        verify_sfs_rdb_audit();
        puts("OFS/FFS and Undelete safely unavailable; SFS/PFS checks passed");
        return 0;
    }
    if(no_sfs_pfs) {
        verify_ffs_undelete_read();
        verify_bitmap_rebuild();
        puts("SFS/PFS safely unavailable; OFS/FFS and Undelete checks passed");
        return 0;
    }
    if(no_auditors) {
        puts("Both audit plugins unavailable; OFS/FFS and PFS repairs refused");
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"module")) {
        verify_independent_ffs_validate();
        verify_pfs_allocation_audit();
    verify_pfs_unformat_scope();
        verify_pfs_live_ownership();
        verify_pfs_counter_copy();
        verify_pfs_counter_multi();
        verify_pfs_bitmap_with_deleted_directory();
        verify_pfs_index_damage_fail_closed();
        verify_pfs_index_sequence_repair();
        verify_pfs_missing_mi_survey();
        verify_sfs_rdb_audit();
        verify_special_journal();
        verify_undelete_read_boundary();
        verify_ffs_undelete_read();
        verify_root_checksum_plan();
        verify_bitmap_rebuild();
        verify_cache_rebuild();
        verify_comment_detach();
        puts("Disk Vet OFS/FFS/SFS/PFS operation modules passed");
        return 0;
    }
#endif

    if(argc==3 && !strcmp(argv[1],"--write-pfs-counter-multi-fixture")) {
        pfs_counter_multi_fixture();
        FILE *out=fopen(argv[2],"wb");
        assert(out && fwrite(data,BS,BOTH,out)==BOTH && fclose(out)==0);
        return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--write-sfs-export-fixtures")) {
        sfs_export_fixture_prefix=argv[2];
        verify_sfs_rdb_audit();
        return 0;
    }
    if(argc==3) {verify_long_payload(argv[1],argv[2]);return 0;}
    assert(argc==1);
    verify_independent_ffs_validate();
    verify_pfs_allocation_audit();
    verify_pfs_unformat_scope();
    verify_pfs_live_ownership();
    verify_pfs_deleted_ownership();
    verify_pfs_hard_links();
    verify_pfs_reserved_ownership();
    verify_pfs_data_ownership();
#ifdef DOLLY_PFS_RELOCATION_HOST_PROOF
    verify_pfs_relocation_host_proof();
    verify_pfs_super_relocation_host_proof();
#ifdef DOLLY_PFS_RELOCATION_HOST_BINDING
    verify_pfs_relocation_host_binding();
#endif
#endif
    verify_pfs_counter_preview();
    verify_pfs_counter_copy();
    verify_pfs_counter_multi();
    verify_pfs_bitmap_copy();
    verify_pfs_bitmap_with_deleted_directory();
    verify_pfs_index_damage_fail_closed();
    verify_pfs_index_sequence_repair();
    verify_pfs_missing_mi_survey();
    verify_pfs_large_image_limits();
    verify_root_checksum_plan();
    verify_bitmap_rebuild();
    verify_multipage_bitmap();
    verify_newer_ffs_bitmap_transaction();
    verify_dos2_bitmap_copy();
    verify_dos4_bitmap_copy();
    verify_dos6_bitmap_copy();
    verify_comment_detach();
    verify_cache_rebuild();
    verify_ffs_copy_eligibility();
    verify_metadata_journal();
    verify_metadata_session_undo();
    verify_special_journal();
    verify_undelete_read_boundary();
    verify_vet_history();
    verify_undelete_paths();
    verify_undelete_read();
    verify_ffs_undelete_read();
    verify_ffs_extension_chain();
    verify_unformat_ofs_extension();
    verify_unformat_empty_file(DOS0);
    verify_unformat_root_empty_tail();
    verify_unformat_ffs_root_drawer_tail();
    verify_unformat_empty_file(DOS0+1u);
    verify_modern_history_metadata();
    DollyVetReport r;
    Fixture f;
    for(uint32_t type=DOS0;type<DOS0+4u;++type) {
        fixture(0,type);f=init(NB);r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.dos_type==type && f.lines>=4u);
        assert(r.bytes_read>=7u*BS && f.reads>=8u);
    }
    fixture(0,DOS0+1u);block(ROOT)[17]^=1;f=init(NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==ROOT);
    fixture(0,DOS0+1u);block(MAP)[17]^=1;f=init(NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==MAP);
    fixture(0,DOS0+1u);put(block(FILEHDR),77,NB+1u);sum(block(FILEHDR),5,128);
    f=init(NB);r=run(&f);assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==FILEHDR);
    fixture(0,DOS0+1u);put(block(DIR),6,DIR);sum(block(DIR),5,128);
    f=init(NB);r=run(&f);assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==DIR);
    fixture(0,DOS0+1u);const unsigned bit=PAYLOAD-2u, w=1u+bit/32u;
    put(block(MAP),w,word(block(MAP),w)|(UINT32_C(1)<<(bit%32u)));sum(block(MAP),0,128);
    f=init(NB);r=run(&f);assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==PAYLOAD);
    fixture(0,DOS0+1u);f=init(NB);f.bad_block=FILEHDR;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && f.limits==1);
    assert(strstr(f.last_limit,"I/O error"));
    fixture(0,DOS0+1u);f=init(NB);f.bad_block=FILEHDR;f.bad_status=DOLLY_BLOCK_ESHORT;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && strstr(f.last_limit,"truncated"));
    fixture(0,DOS0+1u);f=init(NB);f.bad_block=FILEHDR;f.bad_status=DOLLY_BLOCK_ENOMEM;r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && strstr(f.last_limit,"Not enough memory"));
    fixture(0,DOS0+1u);f=init(NB);f.cancel_after=BS;r=run(&f);
    assert(r.outcome==DOLLY_VET_STOPPED && r.bytes_read<=2u*BS);
    fixture(START,DOS0+1u);rdb(UINT32_MAX);f=init(NB+START);r=run(&f);
    assert(r.outcome==DOLLY_VET_CHECKED && r.blocks==NB);
    fixture(START,DOS0+1u);rdb(2);memcpy(block(2),block(1),BS);
    put(block(2),4,UINT32_MAX);sum(block(2),2,64);
    f=init(NB+START);r=run(&f);assert(r.outcome==DOLLY_VET_INCOMPLETE);
    fixture(START,DOS0+1u);rdb(UINT32_MAX);f=init(NB+START-1);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE);
    two_parts();
    f=init(BOTH);f.forbid_start=SECOND;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_CHECKED && f.picks==1 && f.choice_count==2);
    f=init(BOTH);f.selection=1;f.forbid_start=START;f.forbid_end=SECOND;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.last_issue==ROOT && f.picks==1);
    f=init(BOTH);f.selection=-1;f.forbid_start=START;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_STOPPED && f.picks==1);
    f=init(BOTH);f.selection=2;f.forbid_start=START;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && f.picks==1);
    f=init(BOTH);f.cancel_after=2*BS;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_STOPPED && !f.picks);
    put(block(1),48,UINT32_C(0x53465301));sum(block(1),2,64);
    f=init(BOTH);f.forbid_start=START;f.forbid_end=SECOND;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.choice_count==1 && f.first_choice_number==2);
    f=init(BOTH-1);f.forbid_start=START;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.picks);
    two_parts();put(block(2),41,SECOND/16u-1u);sum(block(2),2,64);
    f=init(BOTH);f.forbid_start=START;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.picks);
    assert(dolly_vet_image(0,0).outcome==DOLLY_VET_INCOMPLETE);
    verify_cache();
    verify_long();
    verify_limits();
    verify_cancellation();
    verify_partition_read_fence();
    verify_rdb_diagnostics();
    verify_sfs_rdb_audit();
    puts("Disk Vet read-only metadata fixtures passed");
    return 0;
}
