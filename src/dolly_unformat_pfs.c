#include "dolly_unformat_pfs.h"
#include "dolly_checksum.h"
#include "dolly_rdb.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512u, RDB_SCAN=16u, BATCH=16384u };
#define PFS3 UINT32_C(0x50465303)

typedef struct Proof {
    DollyUnformatPfsPoll poll;
    void *ctx;
    DollyUnformatPfsStage stage;
    uint64_t total;
    int stopped,issue;
} Proof;

static int step(Proof *p,uint64_t at) {
    if(p->poll && !p->poll(p->ctx,p->stage,at,p->total))p->stopped=1;
    return !p->stopped;
}

static int audit_poll(void *raw,DollyPfsAuditLevel level,uint32_t sector,const char *msg) {
    Proof *p=raw;
    (void)msg;
    if(level==DOLLY_PFS_AUDIT_ISSUE || level==DOLLY_PFS_AUDIT_LIMIT)p->issue=1;
    return step(p,sector==UINT32_MAX?0u:(uint64_t)sector*SECTOR);
}

static int pick(DollyBlockSource *source,unsigned requested, DollyUnformatPfsPlan *p) {
    DollyRdb *rdb=malloc(sizeof(*rdb));
    if(!rdb)return 0;
    int ok=0;
    if(dolly_rdb_scan(source,0,SECTOR,RDB_SCAN,rdb)!=DOLLY_RDB_OK ||
       !rdb->partition_count || (!requested && rdb->partition_count!=1u) ||
       requested>rdb->partition_count)goto done;
    uint64_t earliest=UINT64_MAX,meta_end=((uint64_t)rdb->header_block+1u)*SECTOR;
    for(unsigned i=0;i<rdb->partition_count;++i) {
        const DollyPartition *part=&rdb->partitions[i];
        if(!part->low_cylinder || part->start_bytes<RDB_SCAN*SECTOR ||
           part->start_bytes%SECTOR || !part->length_bytes || part->length_bytes%SECTOR ||
           part->start_bytes>p->disk_bytes || part->length_bytes>p->disk_bytes-part->start_bytes)
            goto done;
        const uint64_t descriptor_end=((uint64_t)part->descriptor_block+1u)*SECTOR;
        if(descriptor_end>meta_end)meta_end=descriptor_end;
        if(part->start_bytes<earliest)earliest=part->start_bytes;
        for(unsigned j=0;j<i;++j) {
            const DollyPartition *q=&rdb->partitions[j];
            if(part->start_bytes<q->start_bytes+q->length_bytes &&
               q->start_bytes<part->start_bytes+part->length_bytes)goto done;
        }
    }
    p->partition=requested?requested:1u;
    const DollyPartition *selected=&rdb->partitions[p->partition-1u];
    if(meta_end>earliest || !selected->dos_type_present || selected->dos_type!=PFS3 ||
       selected->block_size_longwords!=128u || selected->sectors_per_block!=1u ||
       selected->reserved_blocks!=2u || selected->preallocated_blocks || selected->sector_origin ||
       selected->length_bytes/SECTOR>DOLLY_PFS_AUDIT_MAX_BLOCKS)goto done;
    p->start=selected->start_bytes;p->length=selected->length_bytes;
    ok=1;
done:
    free(rdb);
    return ok;
}

DollyUnformatPfsStatus dolly_unformat_pfs_survey(DollyBlockSource *current,
    unsigned partition,DollyUnformatPfsPoll poll,void *ctx,unsigned *selected,
    DollyPfsUnformatSurvey *out) {
    if(!current || !selected || !out)return DOLLY_UNFORMAT_PFS_REFUSED;
    *selected=0;
    memset(out,0,sizeof(*out));
    DollyUnformatPfsPlan live={.disk_bytes=dolly_block_size(current)};
    Proof p={.poll=poll,.ctx=ctx,.stage=DOLLY_UNFORMAT_PFS_PROVE,.total=live.disk_bytes};
    if(!step(&p,0u) || !pick(current,partition,&live) ||
       !dolly_pfs3_unformat_survey(current,live.start,live.length,audit_poll,&p,out) || p.issue)
        return p.stopped?DOLLY_UNFORMAT_PFS_STOPPED:DOLLY_UNFORMAT_PFS_REFUSED;
    *selected=live.partition;
    return DOLLY_UNFORMAT_PFS_READY;
}

DollyUnformatPfsStatus dolly_unformat_pfs_open_candidate(DollyBlockSource *current,
    unsigned partition,DollyUnformatPfsPoll poll,void *ctx,unsigned *selected,
    DollyBlockSource **view) {
    if(!view || !selected)return DOLLY_UNFORMAT_PFS_REFUSED;
    *selected=0;*view=NULL;
    if(!current)return DOLLY_UNFORMAT_PFS_REFUSED;
    DollyUnformatPfsPlan live={.disk_bytes=dolly_block_size(current)};
    Proof p={.poll=poll,.ctx=ctx,.stage=DOLLY_UNFORMAT_PFS_VERIFY,.total=live.disk_bytes};
    if(!step(&p,0u) || !pick(current,partition,&live) ||
       !dolly_pfs3_unformat_open_candidate(current,live.start,live.length,audit_poll,&p,view) || p.issue) {
        dolly_block_close(*view);*view=NULL;
        return p.stopped?DOLLY_UNFORMAT_PFS_STOPPED:DOLLY_UNFORMAT_PFS_REFUSED;
    }
    *selected=live.partition;
    return DOLLY_UNFORMAT_PFS_READY;
}

static int read_at(DollyBlockSource *s,uint64_t at,void *buf,size_t n) {
    const DollyBlockReadResult r=dolly_block_read(s,at,buf,n);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==n;
}

static int compare_input(DollyBlockSource *current,DollyBlockSource *reference,
    DollyUnformatPfsPlan *plan,Proof *p) {
    const uint64_t lo=plan->start+(uint64_t)plan->scope.first_metadata*SECTOR,
                   hi=plan->start+(uint64_t)plan->scope.past_metadata*SECTOR;
    unsigned char *a=malloc(BATCH),*b=malloc(BATCH);
    DollyChecksum ca,cb;
    dolly_checksum_init(&ca);dolly_checksum_init(&cb);
    uint32_t changed=0;
    int ok=a && b;
    for(uint64_t at=0;ok && at<plan->disk_bytes;at+=BATCH) {
        const size_t n=plan->disk_bytes-at<BATCH?(size_t)(plan->disk_bytes-at):BATCH;
        if(!step(p,at) || !read_at(current,at,a,n) || !read_at(reference,at,b,n) ||
           dolly_checksum_update(&ca,a,n) || dolly_checksum_update(&cb,b,n)) {ok=0;break;}
        if(!memcmp(a,b,n))continue;
        for(size_t k=0;k<n;k+=SECTOR)if(memcmp(a+k,b+k,SECTOR)) {
            if(at+k<lo || at+k>=hi) {ok=0;break;}
            ++changed;
        }
    }
    free(a);free(b);
    if(!ok || changed!=plan->scope.changed_metadata || !step(p,plan->disk_bytes))return 0;
    plan->current_crc=dolly_checksum_final(&ca);
    plan->reference_crc=dolly_checksum_final(&cb);
    return 1;
}

static DollyUnformatPfsStatus probe(DollyBlockSource *current,DollyBlockSource *reference,
    unsigned partition,Proof *p,DollyUnformatPfsPlan *out) {
    memset(out,0,sizeof(*out));
    DollyUnformatPfsPlan live={.disk_bytes=dolly_block_size(current)},old={0};
    old.disk_bytes=dolly_block_size(reference);
    p->total=live.disk_bytes;
    if(!current || !reference || current==reference || live.disk_bytes!=old.disk_bytes ||
       !live.disk_bytes || live.disk_bytes%SECTOR ||
       live.disk_bytes/SECTOR>DOLLY_PFS_AUDIT_MAX_BLOCKS || !step(p,0u) ||
       !pick(current,partition,&live) || !pick(reference,partition,&old) ||
       old.partition!=live.partition || old.start!=live.start || old.length!=live.length ||
       !dolly_pfs3_unformat_scope(current,live.start,reference,old.start,live.length,
                                  audit_poll,p,&live.scope) ||
       p->issue || !compare_input(current,reference,&live,p))
        return p->stopped?DOLLY_UNFORMAT_PFS_STOPPED:DOLLY_UNFORMAT_PFS_REFUSED;
    *out=live;
    return DOLLY_UNFORMAT_PFS_READY;
}

DollyUnformatPfsStatus dolly_unformat_pfs_probe(DollyBlockSource *current,
    DollyBlockSource *reference,unsigned partition,DollyUnformatPfsPoll poll,void *ctx,
    DollyUnformatPfsPlan *out) {
    Proof p={.poll=poll,.ctx=ctx,.stage=DOLLY_UNFORMAT_PFS_PROVE};
    if(!out)return DOLLY_UNFORMAT_PFS_REFUSED;
    return probe(current,reference,partition,&p,out);
}

static int same(const DollyUnformatPfsPlan *a,const DollyUnformatPfsPlan *b) {
    return a->disk_bytes==b->disk_bytes && a->start==b->start && a->length==b->length &&
           a->partition==b->partition && a->scope.first_metadata==b->scope.first_metadata &&
           a->scope.past_metadata==b->scope.past_metadata &&
           a->scope.changed_metadata==b->scope.changed_metadata &&
           a->scope.reference_entries==b->scope.reference_entries &&
           a->current_crc==b->current_crc && a->reference_crc==b->reference_crc;
}

static void leave_open(void *context) {(void)context;}

DollyUnformatPfsStatus dolly_unformat_pfs_stage(DollyBlockSource *current,
    DollyBlockSource *reference,const DollyUnformatPfsPlan *expected,
    const DollyUnformatPfsScratch *scratch,DollyUnformatPfsPoll poll,void *ctx) {
    if(!expected || !scratch || !scratch->write || !scratch->flush || !scratch->readback)
        return DOLLY_UNFORMAT_PFS_REFUSED;
    Proof p={.poll=poll,.ctx=ctx,.stage=DOLLY_UNFORMAT_PFS_PROVE};
    DollyUnformatPfsPlan fresh;
    const DollyUnformatPfsStatus proof=probe(current,reference,expected->partition,&p,&fresh);
    if(proof!=DOLLY_UNFORMAT_PFS_READY)return proof;
    if(!same(expected,&fresh))return DOLLY_UNFORMAT_PFS_REFUSED;
    unsigned char *a=malloc(BATCH),*b=malloc(BATCH);
    DollyBlockSource *view=NULL;
    DollyUnformatPfsStatus outcome=DOLLY_UNFORMAT_PFS_STAGE_ERROR;
    if(!a || !b)goto done;
    p.stage=DOLLY_UNFORMAT_PFS_COPY;
    for(uint64_t at=0;at<fresh.disk_bytes;at+=BATCH) {
        const size_t n=fresh.disk_bytes-at<BATCH?(size_t)(fresh.disk_bytes-at):BATCH;
        if(!step(&p,at) || !read_at(reference,at,a,n) || !scratch->write(scratch->context,at,a,n))
            goto done;
    }
    if(!step(&p,fresh.disk_bytes) || !scratch->flush(scratch->context) ||
       dolly_block_open_backend(fresh.disk_bytes,scratch->readback,leave_open,scratch->context,&view)!=DOLLY_BLOCK_OK)
        goto done;
    p.stage=DOLLY_UNFORMAT_PFS_VERIFY;
    DollyUnformatPfsPlan verified;
    if(probe(current,reference,expected->partition,&p,&verified)!=DOLLY_UNFORMAT_PFS_READY ||
       !same(expected,&verified) ||
       !dolly_pfs3_audit(view,fresh.start,fresh.length,audit_poll,&p) || p.issue)goto done;
    for(uint64_t at=0;at<fresh.disk_bytes;at+=BATCH) {
        const size_t n=fresh.disk_bytes-at<BATCH?(size_t)(fresh.disk_bytes-at):BATCH;
        if(!step(&p,at) || !read_at(view,at,a,n) || !read_at(reference,at,b,n) || memcmp(a,b,n))
            goto done;
    }
    if(step(&p,fresh.disk_bytes))outcome=DOLLY_UNFORMAT_PFS_READY;
done:
    if(view)dolly_block_close(view);
    free(a);free(b);
    return p.stopped?DOLLY_UNFORMAT_PFS_STOPPED:outcome;
}
