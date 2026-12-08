#include "dolly_rdb_rebuild_words.h"
#include "dolly_rdb.h"
#include "dolly_checksum.h"
#include <stdlib.h>
#include <string.h>

static DollyBlockReadResult read_prefix(void *context,uint64_t off,void *dst,size_t bytes) {
    const DollyRdbRebuild *d=context;
    const size_t span=(size_t)d->sectors*BS;
    if(off>span || bytes>span-off)return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    memcpy(dst,d->replacement+(size_t)off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void keep_prefix(void *context) {(void)context;}
static int parse_matches(const DollyRdbRebuild *draft,const DollyRdbCandidate *rows) {
    DollyBlockSource *view=NULL;
    DollyRdb *map=malloc(sizeof(*map));
    int ok=0;
    if(map && dolly_block_open_backend(draft->disk_bytes,read_prefix,keep_prefix,
                                     (void *)draft,&view)==DOLLY_BLOCK_OK &&
       dolly_rdb_scan(view,0,BS,16,map)==DOLLY_RDB_OK &&
       map->header_block==draft->slot[0] && map->partition_count+1u==draft->count) {
        ok=1;
        for(unsigned i=0;i<map->partition_count;++i) {
            const DollyPartition *p=&map->partitions[i];
            if(p->descriptor_block!=draft->slot[i+1u] ||
               p->start_bytes!=rows[i].start_lba*BS ||
               p->length_bytes!=(uint64_t)rows[i].part.blocks*BS ||
               p->dos_type!=rows[i].dos_type)ok=0;
        }
    }
    dolly_block_close(view);free(map);
    return ok;
}
void dolly_rdb_rebuild_free(DollyRdbRebuild *d) {
    if(d){free(d->original);free(d->replacement);memset(d,0,sizeof(*d));}
}

static int matches(const DollyRdbRebuildIO *io,unsigned sector,const unsigned char *expected) {
    unsigned char data[BS];
    for(unsigned i=0;i<BS;++i)data[i]=expected[i]^0xffu;
    return io->idle(io->context) && io->read(io->context,(uint64_t)sector*BS,data,BS) &&
           !memcmp(data,expected,BS);
}
static int valid_slots(const DollyRdbRebuild *d) {
    if(!d || !d->original || !d->replacement || d->sectors<16 || d->sectors>PREFIX ||
       d->count<2 || d->count>DOLLY_RDB_REBUILD_MAX_PARTITIONS+1u ||
       d->slot[0]>=16 || d->disk_bytes%BS || d->disk_bytes<(uint64_t)d->sectors*BS)
        return 0;
    for(unsigned i=0;i<d->count;++i) {
        if(d->slot[i]>=d->sectors || !blank(d->original+d->slot[i]*BS) ||
           memcmp(d->replacement+d->slot[i]*BS,i?"PART":"RDSK",4))
            return 0;
        for(unsigned j=0;j<i;++j)if(d->slot[j]==d->slot[i])return 0;
    }
    return 1;
}
/* Defense in depth: no opaque planner state or callbacks survive unload.
 * The application recognizes the proposed bytes using its own RDB parser
 * and binds all bytes to the snapshot and the explicitly reviewed rows. */
int dolly_rdb_rebuild_validate(const DollyRdbRebuild *d,DollyBlockSource *live,
    const unsigned char *snapshot,unsigned captured,const DollyRdbSurveyReport *report,
    const DollyRdbCandidate *rows,unsigned n) {
    if(!live || !snapshot || !report || !rows || !valid_slots(d) ||
       !n || n>DOLLY_RDB_REBUILD_MAX_PARTITIONS || n+1u!=d->count ||
       report->status!=DOLLY_SURVEY_COMPLETE || !report->relationships_checked ||
       report->plan.flags || report->plan.exact_entries!=n ||
       report->plan.placement.flags || report->plan.placement.required!=d->count ||
       report->plan.placement.count!=d->count ||
       report->plan.placement.prefix_sectors!=d->sectors || d->sectors>captured ||
       captured>PREFIX || dolly_block_size(live)!=d->disk_bytes ||
       memcmp(d->original,snapshot,(size_t)d->sectors*BS))return 0;
    for(unsigned i=0;i<d->count;++i)
        if(d->slot[i]!=report->plan.placement.sector[i])return 0;
    for(unsigned i=0;i<d->sectors;++i) {
        unsigned j=0;
        while(j<d->count && d->slot[j]!=i)++j;
        if(j==d->count && memcmp(d->original+(size_t)i*BS,d->replacement+(size_t)i*BS,BS))
            return 0;
    }
    const unsigned char *header=d->replacement+(size_t)d->slot[0]*BS;
    if(get(header,16)!=report->plan.image_cylinders ||
       get(header,17)!=report->plan.blocks_per_track ||
       get(header,18)!=report->plan.heads ||
       get(header,33)!=d->sectors-1u)return 0;
    for(unsigned i=0;i<n;++i) {
        const DollyRdbCandidate *c=&rows[i];
        if(!dolly_rdb_candidate_plan_member(c) || c->part.settings_conflict ||
           c->part.descriptor_lba>=captured || c->start_lba<d->sectors ||
           c->start_lba>d->disk_bytes/BS ||
           c->part.blocks>d->disk_bytes/BS-c->start_lba)return 0;
        const unsigned char *old=snapshot+(size_t)c->part.descriptor_lba*BS;
        const unsigned char *part=d->replacement+(size_t)d->slot[i+1u]*BS;
        if(get(part,4)!=(i+1u<n?d->slot[i+2u]:DOLLY_RDB_END) ||
           get(part,5)!=((get(old,5)&~UINT32_C(1))|UINT32_C(2)))return 0;
        for(unsigned j=0;j<BS/4u;++j)
            if(j!=2u && j!=4u && j!=5u && get(old,j)!=get(part,j))return 0;
    }
    return parse_matches(d,rows);
}

static int valid_io(const DollyRdbRebuildIO *io) {
    return io && io->idle && io->read && io->flush && io->write_verified;
}
DollyRdbRebuildWrite dolly_rdb_rebuild_write(const DollyRdbRebuild *d,const DollyRdbRebuildIO *io) {
    if(!valid_slots(d) || !valid_io(io))return DOLLY_REBUILD_NO_WRITE;
    for(unsigned i=0;i<d->sectors;++i)
        if(!matches(io,i,d->original+i*BS))return DOLLY_REBUILD_NO_WRITE;
    if(!io->idle(io->context) || !io->flush(io->context))return DOLLY_REBUILD_NO_WRITE;
    unsigned submitted=0;
    /* Publish the RDSK only after all PARTs have been flushed and read back.
     * A failed submission may have reached disk: never report no-write then. */
    for(unsigned i=1;i<=d->count;++i) {
        const unsigned slot=d->slot[i%d->count];
        if(!matches(io,slot,d->original+slot*BS))
            return submitted?DOLLY_REBUILD_KEEP_BACKUP:DOLLY_REBUILD_NO_WRITE;
        ++submitted;
        if(!io->write_verified(io->context,(uint64_t)slot*BS,d->replacement+slot*BS,BS))
            return DOLLY_REBUILD_KEEP_BACKUP;
    }
    for(unsigned i=0;i<d->sectors;++i)
        if(!matches(io,i,d->replacement+i*BS))return DOLLY_REBUILD_KEEP_BACKUP;
    return DOLLY_REBUILD_WRITTEN;
}


int dolly_rdb_rollback_match(const DollyRdbRebuild *d,uint64_t offset,
        const void *original_image,const void *live,size_t bytes) {
    if(!d || !d->original || !d->replacement || d->sectors<16 || d->sectors>PREFIX ||
       d->count<2 || d->count>DOLLY_RDB_REBUILD_MAX_PARTITIONS+1u ||
       !original_image || !live || offset%BS || bytes%BS ||
       offset>d->disk_bytes || bytes>d->disk_bytes-offset)return 0;
    const unsigned char *image=original_image,*target=live;
    while(bytes && offset<(uint64_t)d->sectors*BS) {
        if(memcmp(image,d->original+(size_t)offset,BS))return 0;
        if(memcmp(image,target,BS)) {
            unsigned i=0;
            while(i<d->count && d->slot[i]!=offset/BS)++i;
            if(i==d->count || memcmp(target,d->replacement+(size_t)offset,BS))return 0;
        }
        offset+=BS;image+=BS;target+=BS;bytes-=BS;
    }
    return !memcmp(image,target,bytes);
}

DollyRdbRebuildWrite dolly_rdb_rollback_write(const DollyRdbRebuild *d,const DollyRdbRebuildIO *io) {
    if(!valid_slots(d) || !valid_io(io))return DOLLY_REBUILD_NO_WRITE;
    uint32_t changed=0;
    unsigned submitted=0;
    for(unsigned i=0;i<d->sectors;++i) {
        unsigned char live[BS];
        const unsigned char *original=d->original+i*BS;
        for(unsigned j=0;j<BS;++j)live[j]=original[j]^0xffu;
        if(!io->idle(io->context) || !io->read(io->context,(uint64_t)i*BS,live,BS) ||
           !dolly_rdb_rollback_match(d,(uint64_t)i*BS,original,live,BS))
            return DOLLY_REBUILD_NO_WRITE;
        if(memcmp(original,live,BS)) {
            unsigned j=0;
            while(j<d->count && d->slot[j]!=i)++j;
            if(j==d->count)return DOLLY_REBUILD_NO_WRITE;
            changed|=UINT32_C(1)<<j;
        }
    }
    if(!changed)return DOLLY_REBUILD_WRITTEN; /* Already original; no I/O writes. */
    if(!io->idle(io->context) || !io->flush(io->context))return DOLLY_REBUILD_NO_WRITE;
    /* Remove RDSK before clearing PARTs so the old interrupted layout is
     * never published as a partly missing, supposedly usable partition map. */
    for(unsigned i=0;i<d->count;++i) {
        if(!(changed&(UINT32_C(1)<<i)))continue;
        const unsigned slot=d->slot[i];
        if(!matches(io,slot,d->replacement+slot*BS))
            return submitted?DOLLY_REBUILD_KEEP_BACKUP:DOLLY_REBUILD_NO_WRITE;
        ++submitted;
        if(!io->write_verified(io->context,(uint64_t)slot*BS,d->original+slot*BS,BS))
            return DOLLY_REBUILD_KEEP_BACKUP;
    }
    for(unsigned i=0;i<d->sectors;++i)
        if(!matches(io,i,d->original+i*BS))return DOLLY_REBUILD_KEEP_BACKUP;
    return DOLLY_REBUILD_WRITTEN;
}


size_t dolly_rdb_undo_size(unsigned sectors) {
    return sectors>=16 && sectors<=PREFIX?(1u+2u*sectors)*BS:0;
}
static uint32_t undo_crc(const unsigned char *p,size_t n) {
    DollyChecksum s;
    dolly_checksum_init(&s);
    if(dolly_checksum_update(&s,p,BS-4) ||
       dolly_checksum_update(&s,p+BS,n-BS))return 0;
    return dolly_checksum_final(&s);
}
int dolly_rdb_undo_encode(const DollyRdbRebuild *d,uint32_t image_crc,void *out,size_t bytes) {
    if(!valid_slots(d) || !out || bytes!=dolly_rdb_undo_size(d->sectors))return 0;
    unsigned char *p=out;
    memset(p,0,BS);memcpy(p,"RDU1",4);
    put(p,1,d->sectors);put(p,2,d->count);put(p,3,(uint32_t)(d->disk_bytes>>32));
    put(p,4,(uint32_t)d->disk_bytes);put(p,5,image_crc);
    for(unsigned i=0;i<d->count;++i)put(p,6+i,d->slot[i]);
    memcpy(p+BS,d->original,d->sectors*BS);
    memcpy(p+BS+d->sectors*BS,d->replacement,d->sectors*BS);
    put(p,BS/4-1,undo_crc(p,bytes));
    return 1;
}
int dolly_rdb_undo_decode(const void *in,size_t bytes,DollyRdbRebuild *d,uint32_t *image_crc) {
    if(!in || !d || !image_crc || bytes<BS)return 0;
    const unsigned char *p=in;
    const unsigned sectors=get(p,1),count=get(p,2);
    if(memcmp(p,"RDU1",4) || dolly_rdb_undo_size(sectors)!=bytes ||
       count<2 || count>DOLLY_RDB_REBUILD_MAX_PARTITIONS+1u ||
       get(p,BS/4-1)!=undo_crc(p,bytes))return 0;
    DollyRdbRebuild t={.sectors=sectors,.count=count,
        .disk_bytes=(uint64_t)get(p,3)<<32|get(p,4)};
    t.original=malloc(sectors*BS);t.replacement=malloc(sectors*BS);
    if(!t.original || !t.replacement)goto fail;
    memcpy(t.original,p+BS,sectors*BS);
    memcpy(t.replacement,p+BS+sectors*BS,sectors*BS);
    for(unsigned i=0;i<count;++i)t.slot[i]=get(p,6+i);
    if(!valid_slots(&t))goto fail;
    for(unsigned i=0;i<sectors;++i) {
        const unsigned char *o=t.original+i*BS,*r=t.replacement+i*BS;
        unsigned j=0;
        while(j<count && t.slot[j]!=i)++j;
        if(j==count) {
            if(memcmp(o,r,BS) || !memcmp(o,"RDSK",4))goto fail;
        } else {
            const unsigned words=get(r,1);
            if(words<(j?33u:40u) || words>BS/4 || sum(r,words))goto fail;
            if(j) {
                if(get(r,4)!=(j+1u<count?t.slot[j+1u]:DOLLY_RDB_END))goto fail;
            } else if(get(r,4)!=BS || get(r,7)!=t.slot[1])goto fail;
        }
    }
    *image_crc=get(p,5); *d=t;return 1;
fail:
    dolly_rdb_rebuild_free(&t);return 0;
}
