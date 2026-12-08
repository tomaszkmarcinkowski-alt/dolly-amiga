#include "dolly_rdb_rebuild.h"
#include <assert.h>
#include <string.h>

enum { BS=512, NS=192, CYL=16 };
static unsigned char image[NS*BS],target[NS*BS],prefix[CYL*BS];

static uint32_t get(const unsigned char *p,unsigned word) {
    p+=4u*word;
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void put(unsigned char *p,unsigned word,uint32_t v) {
    p+=4u*word;p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void part(unsigned lba,unsigned low,unsigned high,char name) {
    unsigned char *p=image+lba*BS;
    memcpy(p,"PART",4);
    put(p,1,55);put(p,3,7);put(p,4,0xffffffffu);put(p,5,1);
    p[36]=3;p[37]='D';p[38]='H';p[39]=(unsigned char)name;
    put(p,32,20);put(p,33,128);put(p,35,4);put(p,36,1);put(p,37,4);
    put(p,38,2);put(p,41,low);put(p,42,high);put(p,48,0x444f5301u);
    put(p,52,0xdeadbeefu); /* unknown checksummed environment word */
    uint32_t sum=0;
    for(unsigned i=0;i<55;++i)sum+=get(p,i);
    put(p,2,0u-sum);
}
static DollyBlockReadResult source_read(void *data,uint64_t offset,void *out,size_t bytes) {
    memcpy(out,(const unsigned char *)data+(size_t)offset,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void keep(void *data){(void)data;}
static DollyRdbCandidate row(unsigned low,unsigned high,unsigned desc) {
    return (DollyRdbCandidate){.start_lba=low*CYL,.dos_type=0x444f5301u,
        .relation=DOLLY_CANDIDATE_NO_EARLIER_OVERLAP,
        .part={.status=DOLLY_PART_CORROBORATES,.descriptor_lba=desc,
               .blocks=(high-low+1)*CYL,.heads=4,.blocks_per_track=4,
               .low_cylinder=low,.high_cylinder=high,.settings={.host_id=7}}};
}
typedef struct Sink {unsigned calls,slots[3],fail;int busy,fail_flush,fake_read;} Sink;
static int idle(void *p){return !((Sink *)p)->busy;}
static int read_target(void *p,uint64_t o,void *data,size_t n) {
    assert(o+n<=sizeof(target));
    if(!((Sink *)p)->fake_read)memcpy(data,target+(size_t)o,n);
    return 1;
}
static int flush_target(void *p){return !((Sink *)p)->fail_flush;}
static int write_target(void *p,uint64_t o,const void *data,size_t n) {
    Sink *s=p;
    assert(n==BS && o%BS==0 && s->calls<3);
    s->slots[s->calls++]=(unsigned)(o/BS);
    memcpy(target+(size_t)o,data,n);
    return s->calls!=s->fail;
}
int main(void) {
    part(1,2,5,'0');part(4,6,9,'1');image[5*BS+49]=7;image[75*BS+9]=20;
    memcpy(prefix,image,sizeof(prefix));
    DollyRdbCandidate rows[]={row(2,5,1),row(6,9,4)};
    DollyRdbSurveyReport r={.relationships_checked=1,.sectors_scanned=NS,
         .plan={.exact_entries=2,.heads=4,.blocks_per_track=4,.image_cylinders=12,
            .placement={.prefix_sectors=CYL,.required=3,.count=3,.sector={0,2,3}}}};
    DollyBlockSource *src=NULL;
    DollyRdbRebuild draft={0};
    assert(dolly_block_open_backend(sizeof(image),source_read,keep,image,&src)==DOLLY_BLOCK_OK);
    r.plan.placement.sector[2]=5;
    assert(dolly_rdb_rebuild(src,prefix,CYL,&r,rows,2,&draft) && !draft.replacement);
    r.plan.placement.sector[2]=2;
    assert(dolly_rdb_rebuild(src,prefix,CYL,&r,rows,2,&draft));
    r.plan.placement.sector[2]=3;
    r.plan.placement.flags=DOLLY_RDB_PLACE_EXISTING_RDSK;
    assert(dolly_rdb_rebuild(src,prefix,CYL,&r,rows,2,&draft));
    r.plan.placement.flags=0;
    image[7*BS]=1;
    assert(dolly_rdb_rebuild(src,prefix,CYL,&r,rows,2,&draft));
    image[7*BS]=0;
    assert(!dolly_rdb_rebuild(src,prefix,CYL,&r,rows,2,&draft));
    assert(!memcmp(image,prefix,sizeof(prefix)));
    assert(get(draft.replacement,7)==2 && get(draft.replacement,33)==CYL-1 &&
           get(draft.replacement+2*BS,4)==3 && get(draft.replacement+3*BS,4)==0xffffffffu);
    assert(get(draft.replacement+2*BS,5)==2 && get(draft.replacement+3*BS,5)==2);
    assert(get(draft.replacement+3*BS,52)==0xdeadbeefu);
    assert(!memcmp(draft.replacement+BS,image+BS,BS) &&
           !memcmp(draft.replacement+4*BS,image+4*BS,BS) &&
           draft.replacement[5*BS+49]==7);
    /* The host verifies the result of the module independently before
     * exposing either export or write. Valid checksums alone are not authorization. */
    assert(dolly_rdb_rebuild_validate(&draft,src,prefix,CYL,&r,rows,2));
    draft.replacement[5*BS+49]^=1; /* outside all approved metadata slots */
    assert(!dolly_rdb_rebuild_validate(&draft,src,prefix,CYL,&r,rows,2));
    draft.replacement[5*BS+49]^=1;
    unsigned char *part1=draft.replacement+2*BS;
    const uint32_t previous_checksum=get(part1,2);
    put(part1,2,previous_checksum-1u);put(part1,45,get(part1,45)+1u);
    assert(!dolly_rdb_rebuild_validate(&draft,src,prefix,CYL,&r,rows,2));
    put(part1,2,previous_checksum);put(part1,45,get(part1,45)-1u);
    draft.original[7*BS]^=1;
    assert(!dolly_rdb_rebuild_validate(&draft,src,prefix,CYL,&r,rows,2));
    draft.original[7*BS]^=1;
    ++draft.disk_bytes;
    assert(!dolly_rdb_rebuild_validate(&draft,src,prefix,CYL,&r,rows,2));
    --draft.disk_bytes;
    assert(dolly_rdb_rebuild_validate(&draft,src,prefix,CYL,&r,rows,2));
    static unsigned char packet[(1+2*CYL)*BS];
    DollyRdbRebuild decoded={0};
    uint32_t fingerprint=0;
    assert(dolly_rdb_undo_size(CYL)==sizeof(packet));
    assert(!dolly_rdb_undo_size(0) && !dolly_rdb_undo_size(257));
    assert(dolly_rdb_undo_encode(&draft,0x44332211u,packet,sizeof(packet)));
    assert(dolly_rdb_undo_decode(packet,sizeof(packet),&decoded,&fingerprint));
    assert(fingerprint==0x44332211u && decoded.disk_bytes==sizeof(image) &&
           decoded.sectors==CYL && decoded.count==3 && decoded.slot[2]==3);
    assert(!memcmp(decoded.original,prefix,sizeof(prefix)) &&
           !memcmp(decoded.replacement,draft.replacement,sizeof(prefix)));
    dolly_rdb_rebuild_free(&decoded);
    assert(!dolly_rdb_undo_decode(packet,sizeof(packet)-1,&decoded,&fingerprint));
    packet[8]^=1;
    assert(!dolly_rdb_undo_decode(packet,sizeof(packet),&decoded,&fingerprint));
    packet[8]^=1;packet[sizeof(packet)-1]^=1;
    assert(!dolly_rdb_undo_decode(packet,sizeof(packet),&decoded,&fingerprint));
    Sink sink={0};
    const DollyRdbRebuildIO io={&sink,idle,read_target,flush_target,write_target};
    memcpy(target,image,sizeof(target));
    target[7*BS]=1;
    assert(dolly_rdb_rebuild_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    target[7*BS]=0;
    sink.fail_flush=1;
    assert(dolly_rdb_rebuild_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    sink=(Sink){.busy=1};
    assert(dolly_rdb_rebuild_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    sink=(Sink){.fake_read=1};
    assert(dolly_rdb_rebuild_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    sink=(Sink){.fail=2};
    assert(dolly_rdb_rebuild_write(&draft,&io)==DOLLY_REBUILD_KEEP_BACKUP && sink.calls==2);
    assert(!memcmp(target,image,BS)); /* RDSK not published */
    memcpy(target,image,sizeof(target));sink=(Sink){0};
    assert(dolly_rdb_rebuild_write(&draft,&io)==DOLLY_REBUILD_WRITTEN);
    assert(sink.calls==3 && sink.slots[0]==2 && sink.slots[1]==3 && sink.slots[2]==0);
    assert(!memcmp(target,draft.replacement,sizeof(prefix)) &&
           !memcmp(target+sizeof(prefix),image+sizeof(prefix),sizeof(image)-sizeof(prefix)));
    assert(dolly_rdb_rollback_match(&draft,0,image,target,sizeof(target)));
    assert(dolly_rdb_rollback_match(&draft,BS,image+BS,target+BS,sizeof(target)-BS));
    assert(!dolly_rdb_rollback_match(&draft,1,image,target,BS));
    assert(!dolly_rdb_rollback_match(&draft,0,image,target,BS-1));
    assert(!dolly_rdb_rollback_match(&draft,sizeof(target),image,target,BS));
    target[75*BS+9]^=1; /* same size, unrelated byte */
    assert(!dolly_rdb_rollback_match(&draft,0,image,target,sizeof(target)));
    target[75*BS+9]^=1;
    target[2*BS+9]^=1; /* torn or unrelated PART */
    sink=(Sink){0};
    assert(!dolly_rdb_rollback_match(&draft,0,image,target,sizeof(target)));
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    target[2*BS+9]^=1;
    target[7*BS]=1;
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    target[7*BS]=0;
    sink.fail_flush=1;
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    sink=(Sink){.fake_read=1};
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_NO_WRITE && !sink.calls);
    sink=(Sink){.fail=1};
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_KEEP_BACKUP && sink.calls==1);
    assert(sink.slots[0]==0 && !memcmp(target,image,BS)); /* RDSK removed first */
    sink=(Sink){0};
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_WRITTEN);
    assert(sink.calls==2 && sink.slots[0]==2 && sink.slots[1]==3);
    assert(!memcmp(target,image,sizeof(target)));
    memcpy(target+2*BS,draft.replacement+2*BS,BS); /* only one PART submitted */
    sink=(Sink){0};
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_WRITTEN);
    assert(sink.calls==1 && sink.slots[0]==2 && !memcmp(target,image,sizeof(target)));
    sink=(Sink){0};
    assert(dolly_rdb_rollback_write(&draft,&io)==DOLLY_REBUILD_WRITTEN && !sink.calls);
    dolly_rdb_rebuild_free(&draft);
    dolly_block_close(src);
    return 0;
}
