#include "dolly_rdb_rebuild.h"
#include "dolly_rdb.h"
#include "dolly_checksum.h"
#include <stdlib.h>
#include <string.h>

enum { BS=DOLLY_RDB_REBUILD_SECTOR, PREFIX=DOLLY_RDB_PLACEMENT_MAX_SECTORS };
static uint32_t get(const unsigned char *p,unsigned word) {
    p+=4u*word;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void put(unsigned char *p,unsigned word,uint32_t v) {
    p+=4u*word;
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static uint32_t sum(const unsigned char *p,unsigned words) {
    uint32_t n=0;
    for(unsigned i=0;i<words;++i)n+=get(p,i);
    return n;
}
static void seal(unsigned char *p,unsigned words) {
    put(p,2,0);put(p,2,0u-sum(p,words));
}
static int blank(const unsigned char *p) {
    for(unsigned i=0;i<BS;++i)if(p[i])return 0;
    return 1;
}
static int part_matches(const unsigned char *p,const DollyRdbCandidate *c) {
    const uint32_t words=get(p,1),env=get(p,32);
    const DollyRdbPartEvidence *e=&c->part;
    return !memcmp(p,"PART",4) && env>=16 && env<96 && words>=33u+env &&
        words<=128 && !sum(p,words) && p[36]>0 && p[36]<=31 &&
        get(p,33)==128 && !get(p,34) && get(p,36)==1 && get(p,38)==2 && !get(p,39) &&
        get(p,35)==e->heads && get(p,37)==e->blocks_per_track &&
        get(p,41)==e->low_cylinder && get(p,42)==e->high_cylinder && get(p,48)==c->dos_type;
}

static DollyBlockReadResult read_prefix(void *context,uint64_t off,void *dst,size_t bytes) {
    const DollyRdbRebuild *d=context;
    const size_t span=(size_t)d->sectors*BS;
    if(off>span || bytes>span-off)return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    memcpy(dst,d->replacement+(size_t)off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void keep_prefix(void *context) {(void)context;}
static int validate(const DollyRdbRebuild *draft,const DollyRdbCandidate *rows) {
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

const char *dolly_rdb_rebuild(DollyBlockSource *live,const unsigned char *snapshot,unsigned captured,
    const DollyRdbSurveyReport *report,const DollyRdbCandidate *rows,unsigned n,DollyRdbRebuild *out) {
    const char *why="Recovery requires a complete plan with blank metadata slots.";
    if(!out)return why;
    memset(out,0,sizeof(*out));
    if(!live || !snapshot || !report || !rows || !n || n>DOLLY_RDB_REBUILD_MAX_PARTITIONS ||
       report->status!=DOLLY_SURVEY_COMPLETE || !report->relationships_checked ||
       report->plan.flags || n!=report->plan.exact_entries)return why;
    const DollyRdbSurveyPlan *p=&report->plan;
    const DollyRdbPlacement *m=&p->placement;
    const uint64_t bytes=dolly_block_size(live),cylinder=(uint64_t)p->heads*p->blocks_per_track;
    if(m->flags || m->required!=n+1u || m->count!=n+1u || m->prefix_sectors<16u ||
       m->prefix_sectors>captured || captured>PREFIX || m->sector[0]>=16u ||
       bytes%BS || report->sectors_scanned!=bytes/BS || !cylinder || cylinder>UINT32_MAX ||
       !p->image_cylinders || bytes/BS/cylinder!=p->image_cylinders ||
       bytes/BS%cylinder || m->prefix_sectors>cylinder)return why;
    unsigned char block[BS];
    for(unsigned i=0;i<captured;++i) {
        const DollyBlockReadResult r=dolly_block_read(live,(uint64_t)i*BS,block,BS);
        if(r.status!=DOLLY_BLOCK_OK || r.bytes_read!=BS ||
           memcmp(block,snapshot+i*BS,BS))return "The source metadata changed during review.";
    }
    for(unsigned i=0;i<m->count;++i) {
        if(m->sector[i]>=m->prefix_sectors || !blank(snapshot+m->sector[i]*BS))return why;
        for(unsigned j=0;j<i;++j)if(m->sector[j]==m->sector[i])return why;
    }
    for(unsigned i=0;i<n;++i) {
        const DollyRdbCandidate *c=&rows[i];
        const DollyRdbPartEvidence *e=&c->part;
        if(!dolly_rdb_candidate_plan_member(c) || e->settings_conflict ||
           e->descriptor_lba>=captured || e->descriptor_lba>=c->start_lba ||
           e->heads!=p->heads || e->blocks_per_track!=p->blocks_per_track ||
           e->low_cylinder<1 || e->high_cylinder<e->low_cylinder ||
           e->high_cylinder>=p->image_cylinders ||
           c->start_lba!=(uint64_t)e->low_cylinder*cylinder ||
           c->start_lba<m->prefix_sectors ||
           e->blocks!=((uint64_t)e->high_cylinder-e->low_cylinder+1u)*cylinder ||
           (i && c->start_lba<rows[i-1u].start_lba+rows[i-1u].part.blocks) ||
           !part_matches(snapshot+e->descriptor_lba*BS,c))return why;
        /* Avoid publishing a draft with ambiguous DOS device names. */
        const unsigned char *name=snapshot+e->descriptor_lba*BS+36;
        for(unsigned k=1;k<=name[0];++k)
            if(name[k]<33 || name[k]>126 || name[k]==':' || name[k]=='/')return why;
        for(unsigned j=0;j<i;++j) {
            const unsigned char *old=snapshot+rows[j].part.descriptor_lba*BS+36;
            if(old[0]!=name[0])continue;
            unsigned k;
            for(k=1;k<=name[0];++k) {
                unsigned a=name[k],b=old[k];
                if(a>='A' && a<='Z')a+='a'-'A';
                if(b>='A' && b<='Z')b+='a'-'A';
                if(a!=b)break;
            }
            if(k>name[0])return "Reconstructed PART device names are not unique.";
        }
    }
    const size_t size=(size_t)m->prefix_sectors*BS;
    out->original=malloc(size);out->replacement=malloc(size);
    why="Not enough memory to build the RDB.";
    if(!out->original || !out->replacement)goto fail;
    memcpy(out->original,snapshot,size);memcpy(out->replacement,snapshot,size);
    out->sectors=m->prefix_sectors;out->disk_bytes=bytes;out->count=m->count;
    unsigned high=0;
    for(unsigned i=0;i<out->count;++i) {
        out->slot[i]=m->sector[i];
        if(high<out->slot[i])high=out->slot[i];
    }
    unsigned char *header=out->replacement+out->slot[0]*BS;
    memcpy(header,"RDSK",4);
    put(header,1,64);put(header,3,rows[0].part.settings.host_id);put(header,4,BS);
    for(unsigned i=6;i<16;++i)put(header,i,DOLLY_RDB_END);
    put(header,7,out->slot[1]);
    put(header,16,p->image_cylinders);put(header,17,p->blocks_per_track);
    put(header,18,p->heads);put(header,19,1);put(header,20,p->image_cylinders);
    put(header,24,p->image_cylinders);put(header,25,p->image_cylinders);
    for(unsigned i=21;i<=23;++i)put(header,i,DOLLY_RDB_END);
    for(unsigned i=27;i<32;++i)put(header,i,DOLLY_RDB_END);
    put(header,33,out->sectors-1u);put(header,34,1);put(header,35,p->image_cylinders-1u);
    put(header,36,(uint32_t)cylinder);put(header,38,high);
    seal(header,64);
    for(unsigned i=0;i<n;++i) {
        unsigned char *part=out->replacement+out->slot[i+1u]*BS;
        memcpy(part,snapshot+rows[i].part.descriptor_lba*BS,BS);
        put(part,4,i+1u<n?out->slot[i+2u]:DOLLY_RDB_END);
        /* Never auto-mount or boot a filesystem recovered from evidence. */
        put(part,5,(get(part,5)&~UINT32_C(1))|UINT32_C(2));
        seal(part,get(part,1));
    }
    why="Independent reread rejected the reconstructed RDB.";
    if(validate(out,rows))return NULL;
fail:
    dolly_rdb_rebuild_free(out);
    return why;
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
