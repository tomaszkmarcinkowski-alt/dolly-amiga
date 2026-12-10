#include "dolly_unformat_ffs_selective.h"
#include "dolly_rdb.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BS=512, NB=128, PREFIX=16, TAIL=16, ROOT=64, MAP=65, DIR=66,
       KEEP=67, KEEP_DATA=68, SKIP=69, SKIP_DATA=70, TOP=71,
       TOP_DATA=72, DETACHED=73 };
#define DOS0 UINT32_C(0x444f5300)
#define DOS1 (DOS0 + 1u)
static unsigned char ref[NB][BS], cur[PREFIX+NB+TAIL][BS],
    before[PREFIX+NB+TAIL][BS], ref_before[NB][BS], shadow[PREFIX+NB+TAIL][BS];
static DollyUnformatFfsSelectivePlan plan,again;
static DollyVetLayout c={PREFIX*BS,NB*BS,BS,2,DOS1},r={0,NB*BS,BS,2,DOS1};
typedef struct Reader {
    unsigned char *p;
    const DollyVetLayout *layout;
    unsigned reads;
} Reader;

static DollyBlockReadResult read_fenced(void *ctx,uint64_t off,void *buf,size_t n) {
    Reader *f=ctx;
    assert(off>=f->layout->start && off-f->layout->start<=f->layout->length &&
           n<=f->layout->length-(off-f->layout->start));
    ++f->reads;
    memcpy(buf,f->p+(size_t)off,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static void leave(void *ctx) {(void)ctx;}
static unsigned char *live(unsigned sector) {return cur[PREFIX+sector];}
static uint32_t word(const unsigned char *p,unsigned n) {
    p+=4u*n;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void put(unsigned char *p,unsigned n,uint32_t v) {
    p+=4u*n;
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void checksum(unsigned char *p,unsigned at) {
    uint32_t sum=0;
    put(p,at,0);
    for(unsigned i=0;i<BS/4u;++i)sum+=word(p,i);
    put(p,at,0u-sum);
}
static unsigned hash(const char *p) {
    unsigned h=(unsigned)strlen(p);
    for(;*p;++p)h=(h*13u+(unsigned)*p)&2047u; /* Fixture names uppercase. */
    return 6u+h%72u;
}
static void name(unsigned char *p,const char *s) {
    p[432]=(unsigned char)strlen(s);
    memcpy(p+433,s,p[432]);
}
static void claim(unsigned char *map,unsigned block) {
    const unsigned i=block-2u,at=1u+i/32u;
    put(map,at,word(map,at)&~(UINT32_C(1)<<(i%32u)));
}
static int claimed(const unsigned char *map,unsigned block) {
    const unsigned i=block-2u;
    return !(word(map,1u+i/32u)&(UINT32_C(1)<<(i%32u)));
}
static void root(unsigned char *p,const char *label) {
    memset(p,0,BS);put(p,0,2u);put(p,3,72u);put(p,78,UINT32_MAX);
    put(p,79,MAP);put(p,127,1u);name(p,label);checksum(p,5u);
}
static void header(unsigned i,unsigned parent,unsigned data,const char *s) {
    unsigned char *h=ref[i];
    put(h,0,2u);put(h,1,i);put(h,125,parent);name(h,s);
    put(h,127,data?UINT32_MAX-2u:2u);
    if(data) {
        put(h,2,1u);put(h,4,data);put(h,77,data);put(h,81,1u);
        ref[data][0]=(unsigned char)data;
    }
    checksum(h,5u);
}
static void fixture(void) {
    memset(ref,0,sizeof(ref));
    memset(cur,0xa5,sizeof(cur));
    put(ref[0],0,DOS1);put(ref[0],2,ROOT);
    root(ref[ROOT],"OLD");
    const char *keep="AN",*skip="BA"; /* length-two hash collision */
    assert(hash(keep)==hash(skip));
    header(DIR,ROOT,0,"DIR");header(KEEP,DIR,KEEP_DATA,keep);
    header(SKIP,DIR,SKIP_DATA,skip);header(TOP,ROOT,TOP_DATA,"TOP");
    header(DETACHED,ROOT,0,"DETACHED");
    put(ref[DETACHED],127,UINT32_MAX-2u);checksum(ref[DETACHED],5u);
    put(ref[ROOT],hash("DIR"),DIR);put(ref[ROOT],hash("TOP"),TOP);checksum(ref[ROOT],5u);
    put(ref[DIR],hash(keep),KEEP);checksum(ref[DIR],5u);
    put(ref[KEEP],124,SKIP);checksum(ref[KEEP],5u);
    for(unsigned w=1;w<=4u;++w)put(ref[MAP],w,UINT32_MAX);
    for(unsigned i=ROOT;i<=TOP_DATA;++i)claim(ref[MAP],i);
    checksum(ref[MAP],0);
    memcpy(live(0),ref,sizeof(ref));
    root(live(ROOT),"QUICK");
    for(unsigned w=1;w<=4u;++w)put(live(MAP),w,UINT32_MAX);
    claim(live(MAP),ROOT);claim(live(MAP),MAP);checksum(live(MAP),0);
}
static DollyUnformatFfsResult run_paths(const DollyUnformatFfsSelectedHeader *want,
    const char *const *paths,unsigned n,const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out) {
    DollyBlockSource *a=NULL,*b=NULL;
    Reader x={&cur[0][0],&c,0},y={&ref[0][0],&r,0};
    assert(dolly_block_open_backend(sizeof(cur),read_fenced,leave,&x,&a)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(sizeof(ref),read_fenced,leave,&y,&b)==DOLLY_BLOCK_OK);
    memcpy(before,cur,sizeof(cur));memcpy(ref_before,ref,sizeof(ref));
    const DollyUnformatFfsResult result=paths?
        dolly_unformat_ffs_selective_review(a,&c,b,&r,want,paths,n,hooks,out):
        dolly_unformat_ffs_selective_plan(a,&c,b,&r,want,n,hooks,out);
    assert(!memcmp(before,cur,sizeof(cur)) && !memcmp(ref_before,ref,sizeof(ref)));
    if(result!=DOLLY_UNFORMAT_FFS_READY)assert(!out->count && !out->files && !out->directories);
    dolly_block_close(a);dolly_block_close(b);
    return result;
}
static DollyUnformatFfsResult run(const DollyUnformatFfsSelectedHeader *want,unsigned n,
    const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out) {
    return run_paths(want,NULL,n,hooks,out);
}
static int stop(void *ctx,DollyVetStage stage,uint64_t read) {
    unsigned *count=ctx;
    (void)read;
    return stage!=DOLLY_VET_HISTORY || (*count)++<4u;
}
static void verify_shadow(void) {
    memcpy(shadow,cur,sizeof(shadow));
    assert(plan.count==3u && plan.files==1u && plan.directories==1u);
    const unsigned expected[]={KEEP,MAP,ROOT};
    for(unsigned i=0;i<plan.count;++i) {
        DollyVetRootChecksumPlan *p=plan.patch+i;
        assert(p->offset==(PREFIX+expected[i])*BS);
        assert(!memcmp(&shadow[0][0]+p->offset,p->before,BS));
        memcpy(&shadow[0][0]+p->offset,p->after,BS);
    }
    assert(word(shadow[PREFIX+ROOT],hash("DIR"))==DIR);
    assert(!word(shadow[PREFIX+ROOT],hash("TOP")));
    assert(shadow[PREFIX+ROOT][432]==5u && !memcmp(shadow[PREFIX+ROOT]+433,"QUICK",5u));
    assert(word(shadow[PREFIX+DIR],hash("AN"))==KEEP);
    assert(!word(shadow[PREFIX+KEEP],124u));
    assert(claimed(shadow[PREFIX+MAP],DIR) && claimed(shadow[PREFIX+MAP],KEEP) &&
           claimed(shadow[PREFIX+MAP],KEEP_DATA));
    assert(!claimed(shadow[PREFIX+MAP],SKIP) && !claimed(shadow[PREFIX+MAP],SKIP_DATA) &&
           !claimed(shadow[PREFIX+MAP],TOP) && !claimed(shadow[PREFIX+MAP],TOP_DATA));
    DollyBlockSource *s=NULL;
    Reader x={&shadow[0][0],&c,0};
    assert(dolly_block_open_backend(sizeof(shadow),read_fenced,leave,&x,&s)==DOLLY_BLOCK_OK);
    const DollyVetReport audit=dolly_vet_validate_ffs(s,&c,0,NULL,NULL,NULL,NULL);
    assert(audit.outcome==DOLLY_VET_CHECKED && audit.reached_end && !audit.issues);
    dolly_block_close(s);
    for(unsigned i=0;i<PREFIX+NB+TAIL;++i)
        if(i!=PREFIX+ROOT && i!=PREFIX+MAP && i!=PREFIX+KEEP)
            assert(!memcmp(shadow[i],cur[i],BS));
    /* Fixture-only inverse exercise, not a native journal contract. */
    for(unsigned i=plan.count;i>0;--i) {
        const DollyVetRootChecksumPlan *p=plan.patch+i-1u;
        assert(!memcmp(&shadow[0][0]+p->offset,p->after,BS));
        memcpy(&shadow[0][0]+p->offset,p->before,BS);
    }
    assert(!memcmp(shadow,cur,sizeof(cur)));
}
static void ofs_fixture(void) {
    fixture();
    c.dos_type=r.dos_type=DOS0;
    put(ref[0],0,DOS0);
    const unsigned headers[]={KEEP,SKIP,TOP};
    const unsigned data[]={KEEP_DATA,SKIP_DATA,TOP_DATA};
    for(unsigned i=0;i<sizeof(data)/sizeof(data[0]);++i) {
        unsigned char *p=ref[data[i]];
        put(p,0,8u);put(p,1,headers[i]);put(p,2,1u);put(p,3,1u);
        p[24]=(unsigned char)data[i];
        checksum(p,5u);
        memcpy(live(data[i]),p,BS);
    }
    memcpy(live(0),ref[0],BS);
}
static void verify_ofs(void) {
    ofs_fixture();
    const DollyUnformatFfsSelectedHeader want={KEEP,ref[KEEP]};
    const char *path[]={"DIR/AN"};
    assert(run_paths(&want,path,1,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
    verify_shadow();
    assert(shadow[PREFIX+KEEP_DATA][24]==KEEP_DATA);

    /* A byte differs from the reference, even though no metadata changed. */
    live(KEEP_DATA)[24]^=1u;
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    ofs_fixture();
    /* Identical bytes are not enough: ownership and chain must also pass. */
    put(ref[KEEP_DATA],1,SKIP);
    checksum(ref[KEEP_DATA],5u);
    memcpy(live(KEEP_DATA),ref[KEEP_DATA],BS);
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    ofs_fixture();
    r.dos_type=DOS1;
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
}
static void intl_fixture(uint32_t type,int wrong_bucket,int duplicate) {
    if(type&1u)fixture();else ofs_fixture();
    c.dos_type=r.dos_type=type;
    put(ref[0],0,type);put(live(0),0,type);
    const char lower[]="\xe9N",upper[]="\xc9N";
    const unsigned right=6u+(((2u*13u+0xc9u)*13u+'N')&2047u)%72u;
    const unsigned wrong=6u+(((2u*13u+0xe9u)*13u+'N')&2047u)%72u;
    assert(right!=wrong && right!=hash("BA") && wrong!=hash("BA"));
    name(ref[KEEP],lower);
    put(ref[KEEP],124,duplicate?SKIP:0u);
    checksum(ref[KEEP],5u);
    put(ref[DIR],hash("AN"),duplicate?0u:SKIP);
    put(ref[DIR],wrong_bucket?wrong:right,KEEP);
    checksum(ref[DIR],5u);
    if(duplicate){name(ref[SKIP],upper);checksum(ref[SKIP],5u);}
    memcpy(live(DIR),ref[DIR],BS);
    memcpy(live(KEEP),ref[KEEP],BS);
    memcpy(live(SKIP),ref[SKIP],BS);
}

static void verify_intl(uint32_t type) {
    intl_fixture(type,0,0);
    const DollyUnformatFfsSelectedHeader want[]={{KEEP,ref[KEEP]},{SKIP,ref[SKIP]}};
    const char *path[]={"DIR/\xe9N","DIR/BA"};
    assert(run_paths(want,path,1,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
    const char *different_case[]={"DIR/\xc9N"};
    assert(run_paths(want,different_case,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    intl_fixture(type,1,0);
    assert(run_paths(want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    intl_fixture(type,0,1);
    const char *aliases[]={"DIR/\xe9N","DIR/\xc9N"};
    assert(run_paths(want,aliases,2,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    intl_fixture(type,0,0);
    claim(live(MAP),DETACHED);checksum(live(MAP),0);
    assert(run_paths(want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
}
static void stock_fixture(const char *current,const char *reference) {
    DollyBlockSource *a=NULL,*b=NULL;
    assert(dolly_block_open_file(current,&a)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_file(reference,&b)==DOLLY_BLOCK_OK);
    DollyRdb map;
    assert(dolly_rdb_scan(a,0u,BS,16u,&map)==DOLLY_RDB_OK && map.partition_count==2u);
    const DollyPartition p=map.partitions[0];
    const DollyVetLayout l={p.start_bytes,p.length_bytes,BS,p.reserved_blocks,p.dos_type};
    const DollyVetLayout flat={0,dolly_block_size(b),BS,p.reserved_blocks,p.dos_type};
    assert(l.dos_type==DOS1 && l.length==flat.length);
    /* Native QA reference: Sub/Large.bin and Small.txt, restored separately. */
    const uint32_t files[]={867u,1036u};
    unsigned char hdr[BS];
    for(unsigned i=0;i<sizeof(files)/sizeof(files[0]);++i) {
        const DollyUnformatFfsSelectedHeader want={files[i],hdr};
        assert(dolly_block_read(b,(uint64_t)files[i]*BS,hdr,sizeof(hdr)).status==DOLLY_BLOCK_OK);
        assert(dolly_unformat_ffs_selective_plan(a,&l,b,&flat,&want,1u,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==1u && plan.directories==(i?0u:1u));
        printf("Native DOS/1 reference fixture header %lu: %u file, %u ancestors, %u verified sectors\n",
               (unsigned long)files[i],plan.files,plan.directories,plan.count);
    }
    dolly_block_close(a);dolly_block_close(b);
}
int main(int argc,char **argv) {
    if(argc==3) { stock_fixture(argv[1],argv[2]);return 0; }
    assert(argc==1);
    fixture();
    DollyUnformatFfsSelectedHeader want[]={ {KEEP,ref[KEEP]}, {TOP,ref[TOP]} };
    assert(run(want,1,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
    verify_shadow();
    assert(run(want,1,NULL,&again)==DOLLY_UNFORMAT_FFS_READY);
    assert(dolly_unformat_ffs_selective_same(&plan,&again));
    const char *paths[]={"DIR/AN","TOP"};
    assert(run_paths(want,paths,1,NULL,&again)==DOLLY_UNFORMAT_FFS_READY);
    assert(dolly_unformat_ffs_selective_same(&plan,&again));
    const char *bad_paths[]={"AN","OLD/AN","DIR_001/AN","unknown-dir-0001/AN",
                             "DIR//AN","/DIR/AN","DIR/AN/","DIR/an",NULL};
    for(size_t i=0;i<sizeof(bad_paths)/sizeof(bad_paths[0]);++i) {
        const char *one[]={bad_paths[i]};
        assert(run_paths(want,one,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
    assert(run_paths(want,paths,2,NULL,&again)==DOLLY_UNFORMAT_FFS_READY);
    paths[1]="DIR/AN";
    assert(run_paths(want,paths,2,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    assert(run(want,1,NULL,&again)==DOLLY_UNFORMAT_FFS_READY);
    again.patch[0].before[4]^=1;
    assert(!dolly_unformat_ffs_selective_same(&plan,&again));
    assert(run(want,2,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
    const DollyUnformatFfsSelectedHeader reverse[]={want[1],want[0]};
    assert(run(reverse,2,NULL,&again)==DOLLY_UNFORMAT_FFS_READY);
    assert(dolly_unformat_ffs_selective_same(&plan,&again));
    const DollyUnformatFfsSelectedHeader duplicate[]={want[0],want[0]};
    assert(run(duplicate,2,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    DollyUnformatFfsSelectedHeader detached={DETACHED,ref[DETACHED]};
    assert(run(&detached,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    DollyUnformatFfsSelectedHeader crossed={KEEP,ref[TOP]};
    assert(run(&crossed,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    assert(run(want,0,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    unsigned stopped=0;
    const DollyVetHooks hooks={&stopped,stop,NULL};
    assert(run(want,1,&hooks,&again)==DOLLY_UNFORMAT_FFS_STOPPED);
    assert(stopped==5u);
    live(KEEP_DATA)[12]^=1u;
    assert(run(want,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    live(KEEP_DATA)[12]^=1u;
    live(SKIP_DATA)[12]^=1u; /* Even unselected byte changes disprove the quick-format premise. */
    assert(run(want,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    live(SKIP_DATA)[12]^=1u;
    claim(live(MAP),DETACHED);checksum(live(MAP),0);
    assert(run(want,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    fixture();
    memcpy(live(ROOT),ref[ROOT],BS);memcpy(live(MAP),ref[MAP],BS);
    assert(run(want,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    verify_ofs();
    verify_intl(DOS0+2u);verify_intl(DOS0+3u);
    puts("Selective DOS/0 and DOS/1 Unformat proof: nested/colliding subset, exact masked shadow, strict refusals");
    return 0;
}
