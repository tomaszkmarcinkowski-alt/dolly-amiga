#include "dolly_rdb_history.h"
#include "dolly_rdb_audit.h"
#include "dolly_capacity_audit.h"
#include <string.h>

enum { SECTOR=512, LIMIT=16 };

static uint32_t word(const unsigned char *p,unsigned n) {
    p+=4u*n;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static int header_checksum(const unsigned char *p) {
    const uint32_t n=word(p,1);
    if(n<19u || n>SECTOR/4u)return 0;
    uint32_t sum=0;
    for(unsigned i=0;i<n;++i)sum+=word(p,i);
    return sum==0;
}

DollyRdbBaseline dolly_rdb_baseline(DollyBlockSource *src,DollyRdb *map) {
    DollyRdbBaseline r={.status=DOLLY_RDB_BASELINE_UNVERIFIED,.parser_status=DOLLY_RDB_BAD_ARGUMENT};
    if(!src || !map)return r;
    memset(map,0,sizeof(*map));
    const uint64_t bytes=dolly_block_size(src),sectors=bytes/SECTOR;
    if(!sectors)return r;
    unsigned char b[SECTOR];
    for(unsigned i=0;i<LIMIT && i<sectors;++i) {
        const DollyBlockReadResult io=dolly_block_read(src,(uint64_t)i*SECTOR,b,sizeof(b));
        if(io.status!=DOLLY_BLOCK_OK || io.bytes_read!=sizeof(b)){
            r.parser_status=DOLLY_RDB_READ_ERROR;return r;
        }
        if(memcmp(b,"RDSK",4)!=0)continue;
        if(!header_checksum(b)){++r.bad_headers;continue;}
        if(word(b,4)!=SECTOR){++r.unsupported_headers;continue;}
        ++r.valid_headers;
        if(word(b,6)!=DOLLY_RDB_END || word(b,8)!=DOLLY_RDB_END || word(b,9)!=DOLLY_RDB_END)
            r.ancillary_unverified=1;
    }
    if(!r.valid_headers) {
        if(r.unsupported_headers){r.parser_status=DOLLY_RDB_BAD_BLOCK;return r;}
        if(r.bad_headers){r.status=DOLLY_RDB_BASELINE_DAMAGED;r.parser_status=DOLLY_RDB_BAD_CHECKSUM;}
        else{r.status=DOLLY_RDB_BASELINE_ABSENT;r.parser_status=DOLLY_RDB_NOT_FOUND;}
        return r;
    }
    if(r.valid_headers>1 || r.unsupported_headers){
        r.status=DOLLY_RDB_BASELINE_AMBIGUOUS;return r;
    }
    r.parser_status=dolly_rdb_scan(src,0,SECTOR,LIMIT,map);
    if(r.parser_status!=DOLLY_RDB_OK) {
        if(r.parser_status!=DOLLY_RDB_READ_ERROR && r.parser_status!=DOLLY_RDB_TOO_MANY &&
           r.parser_status!=DOLLY_RDB_BAD_ARGUMENT)
            r.status=DOLLY_RDB_BASELINE_DAMAGED;
        return r;
    }
    r.collision_flags=dolly_rdb_audit(map,0,bytes).flags;
    r.capacity_flags=dolly_capacity_audit(map,0,bytes).flags;
    const unsigned inconsistent=DOLLY_CAPACITY_GEOMETRY_LARGER|DOLLY_CAPACITY_PART_OUTSIDE|
        DOLLY_CAPACITY_META_OUTSIDE|DOLLY_CAPACITY_PART_PAST_GEOM;
    if(r.collision_flags || (r.capacity_flags&inconsistent))
        r.status=DOLLY_RDB_BASELINE_DAMAGED;
    else if(!r.bad_headers && bytes%SECTOR==0 &&
            !(r.capacity_flags&~DOLLY_CAPACITY_GEOMETRY_SMALLER))
        r.status=DOLLY_RDB_BASELINE_CONSISTENT;
    return r;
}

DollyRdbHistoryMatch dolly_rdb_history_match(const DollyRdbBaseline *r,const DollyRdb *map,
                                            const DollyRdbCandidate *c) {
    DollyRdbHistoryMatch m={0};
    if(!r || r->status!=DOLLY_RDB_BASELINE_CONSISTENT || !map || !c ||
       c->relation==DOLLY_CANDIDATE_UNASSESSED || !c->min_blocks ||
       c->max_blocks<c->min_blocks || c->start_lba>UINT64_MAX-c->max_blocks ||
       map->partition_count>DOLLY_RDB_MAX_PARTITIONS)return m;
    const uint64_t lo_end=c->start_lba+c->min_blocks,hi_end=c->start_lba+c->max_blocks;
    m.kind=DOLLY_HISTORY_UNLISTED;
    for(unsigned i=0;i<map->partition_count;++i) {
        const DollyPartition *p=&map->partitions[i];
        if(p->start_bytes%SECTOR || p->length_bytes%SECTOR)continue;
        const uint64_t start=p->start_bytes/SECTOR,len=p->length_bytes/SECTOR;
        if(c->start_lba==start) {
            m.kind=p->dos_type_present && c->dos_type==p->dos_type &&
                   len>=c->min_blocks && len<=c->max_blocks?
                   DOLLY_HISTORY_CURRENT_START:DOLLY_HISTORY_SHARED_START;
            m.current_index=i+1u;
            m.certain_overlap=1;
            return m;
        }
        if(len && c->start_lba<start+len && start<hi_end) {
            m.kind=DOLLY_HISTORY_UNLISTED_OVERLAP;
            if(start<lo_end)m.certain_overlap=1;
        }
    }
    return m;
}
