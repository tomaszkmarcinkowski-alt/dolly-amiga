#include "dolly_unformat_ffs_selective.h"
#include "dolly_rdb.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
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
static DollyUnformatFfsResult run_scope(const DollyUnformatFfsSelectedHeader *want,
    const char *const *paths,unsigned n,const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out,int native) {
    DollyBlockSource *a=NULL,*b=NULL;
    Reader x={&cur[0][0],&c,0},y={&ref[0][0],&r,0};
    assert(dolly_block_open_backend(sizeof(cur),read_fenced,leave,&x,&a)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(sizeof(ref),read_fenced,leave,&y,&b)==DOLLY_BLOCK_OK);
    memcpy(before,cur,sizeof(cur));memcpy(ref_before,ref,sizeof(ref));
    const DollyUnformatFfsResult result=native?
        dolly_unformat_ffs_selective_plan_native(a,&c,b,&r,want,n,hooks,out):paths?
        dolly_unformat_ffs_selective_review(a,&c,b,&r,want,paths,n,hooks,out):
        dolly_unformat_ffs_selective_plan(a,&c,b,&r,want,n,hooks,out);
    assert(!memcmp(before,cur,sizeof(cur)) && !memcmp(ref_before,ref,sizeof(ref)));
    if(result!=DOLLY_UNFORMAT_FFS_READY)assert(!out->count && !out->files && !out->directories);
    dolly_block_close(a);dolly_block_close(b);
    return result;
}
static DollyUnformatFfsResult run_paths(const DollyUnformatFfsSelectedHeader *want,
    const char *const *paths,unsigned n,const DollyVetHooks *hooks,DollyUnformatFfsSelectivePlan *out) {
    return run_scope(want,paths,n,hooks,out,0);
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

static DollyUnformatFfsResult run_local_selection(const DollyUnformatFfsSelectedHeader *want,
    const char *const *paths,unsigned count,const DollyVetHooks *hooks) {
    DollyBlockSource *a=NULL;
    Reader x={&cur[0][0],&c,0};
    assert(dolly_block_open_backend(sizeof(cur),read_fenced,leave,&x,&a)==DOLLY_BLOCK_OK);
    memcpy(before,cur,sizeof(cur));
    const DollyUnformatFfsResult result=dolly_unformat_ofs_local_review(a,&c,want,paths,count,hooks,&plan);
    assert(!memcmp(before,cur,sizeof(cur)));
    if(result!=DOLLY_UNFORMAT_FFS_READY)assert(!plan.count && !plan.files && !plan.directories);
    dolly_block_close(a);
    return result;
}

static DollyUnformatFfsResult run_local(const DollyUnformatFfsSelectedHeader *want,
    const char *path,const DollyVetHooks *hooks) {
    return run_local_selection(want,&path,1u,hooks);
}

static void verify_local(void) {
    ofs_fixture();
    /* The only external bytes are the reviewed header copied from the
     * post-format volume, never from a historical image. */
    unsigned char hdr[BS];
    memcpy(hdr,live(KEEP),BS);
    const DollyUnformatFfsSelectedHeader kept={KEEP,hdr};
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_READY);
    verify_shadow();
    assert(run_local(&kept,"DIR_001/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    memcpy(hdr,live(TOP),BS);
    const DollyUnformatFfsSelectedHeader top={TOP,hdr};
    assert(run_local(&top,"TOP",NULL)==DOLLY_UNFORMAT_FFS_READY);
    assert(plan.files==1u && !plan.directories && plan.count==2u);
    memcpy(hdr,live(KEEP),BS);
    unsigned stopped=0;
    const DollyVetHooks hooks={&stopped,stop,NULL};
    assert(run_local(&kept,"DIR/AN",&hooks)==DOLLY_UNFORMAT_FFS_STOPPED);
    /* A checksum alone cannot let another file claim this OFS block. */
    put(live(KEEP_DATA),1,SKIP);checksum(live(KEEP_DATA),5u);
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    ofs_fixture();
    live(KEEP_DATA)[24]^=1u;
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    ofs_fixture();
    put(live(DIR),hash("AN"),SKIP);checksum(live(DIR),5u);
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    ofs_fixture();
    memcpy(live(DETACHED),live(DIR),BS);
    put(live(DETACHED),1,DETACHED);name(live(DETACHED),"dir");checksum(live(DETACHED),5u);
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    ofs_fixture();
    memcpy(live(ROOT),ref[ROOT],BS);memcpy(live(MAP),ref[MAP],BS);
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    intl_fixture(DOS0+2u,0,0);
    memcpy(hdr,live(KEEP),BS);
    assert(run_local(&kept,"DIR/\xe9N",NULL)==DOLLY_UNFORMAT_FFS_READY);
    intl_fixture(DOS0+2u,0,1);
    assert(run_local(&kept,"DIR/\xe9N",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    fixture(); c.dos_type=DOS1;
    memcpy(hdr,live(KEEP),BS);
    assert(run_local(&kept,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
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
enum { ROOT_CACHE=82, DIR_CACHE=83, DIR_CACHE2=84 };
static void cache_page(unsigned char *p,unsigned block,unsigned owner,unsigned next,
                       unsigned a,unsigned b) {
    memset(p,0,BS);
    put(p,0,33u);put(p,1,block);put(p,2,owner);put(p,4,next);
    const unsigned entries[]={a,b};
    unsigned off=24u;
    for(unsigned i=0;i<2u && entries[i];++i) {
        const unsigned char *h=ref[entries[i]];
        unsigned char *r=p+off;
        const unsigned n=h[432u],m=h[328u];
        put(r,0,entries[i]);put(r,1,word(h,81u));put(r,2,word(h,80u));
        r[17]=h[423u];r[19]=h[427u];r[21]=h[431u];r[22]=(unsigned char)word(h,127u);
        memcpy(r+23u,h+432u,1u+n);memcpy(r+24u+n,h+328u,1u+m);
        off+=(26u+n+m)&~1u;
        put(p,3,i+1u);
    }
    checksum(p,5u);
}
static void cache_fixture(uint32_t type) {
    if(type&1u)fixture();else ofs_fixture();
    c.dos_type=r.dos_type=type;
    put(ref[0],0,type);
    put(ref[KEEP],80,0xacu);put(ref[KEEP],105,21u);
    put(ref[KEEP],106,11u);put(ref[KEEP],107,191u);
    memcpy(ref[KEEP]+328u,"\x03" "abc",4);checksum(ref[KEEP],5u);
    put(ref[ROOT],126,ROOT_CACHE);checksum(ref[ROOT],5u);
    put(ref[DIR],126,DIR_CACHE);checksum(ref[DIR],5u);
    cache_page(ref[ROOT_CACHE],ROOT_CACHE,ROOT,0,DIR,TOP);
    cache_page(ref[DIR_CACHE],DIR_CACHE,DIR,DIR_CACHE2,SKIP,0);
    cache_page(ref[DIR_CACHE2],DIR_CACHE2,DIR,0,KEEP,0);
    for(unsigned k=ROOT_CACHE;k<=DIR_CACHE2;++k)claim(ref[MAP],k);
    checksum(ref[MAP],0);
    memcpy(live(0),ref,sizeof(ref));
    root(live(ROOT),"QUICK");put(live(ROOT),126,ROOT_CACHE);checksum(live(ROOT),5u);
    cache_page(live(ROOT_CACHE),ROOT_CACHE,ROOT,0,0,0);
    for(unsigned w=1;w<=4u;++w)put(live(MAP),w,UINT32_MAX);
    claim(live(MAP),ROOT);claim(live(MAP),MAP);claim(live(MAP),ROOT_CACHE);
    checksum(live(MAP),0);
}
static void verify_cache(uint32_t type) {
    cache_fixture(type);
    const DollyUnformatFfsSelectedHeader want={KEEP,ref[KEEP]};
    const char *path[]={"DIR/AN"};
    assert(run_paths(&want,path,1,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
    assert(plan.files==1 && plan.directories==1 && plan.count==5);
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_READY);
    assert(dolly_unformat_ffs_selective_same(&plan,&again));
    const unsigned sectors[]={KEEP,ROOT_CACHE,DIR_CACHE,MAP,ROOT};
    memcpy(shadow,cur,sizeof(shadow));
    for(unsigned i=0;i<plan.count;++i) {
        const DollyVetRootChecksumPlan *p=plan.patch+i;
        assert(p->offset==(PREFIX+sectors[i])*BS);
        assert(!memcmp(shadow[PREFIX+sectors[i]],p->before,BS));
        memcpy(shadow[PREFIX+sectors[i]],p->after,BS);
    }
    const unsigned char *root_cache=shadow[PREFIX+ROOT_CACHE],*dir_cache=shadow[PREFIX+DIR_CACHE];
    assert(word(root_cache,3)==1u && word(root_cache+24u,0)==DIR);
    assert(!word(dir_cache,3) && word(dir_cache,4)==DIR_CACHE2);
    for(unsigned i=24;i<BS;++i)assert(!dir_cache[i]);
    assert(!memcmp(shadow[PREFIX+DIR_CACHE2],ref[DIR_CACHE2],BS));
    assert(claimed(shadow[PREFIX+MAP],DIR_CACHE) && claimed(shadow[PREFIX+MAP],DIR_CACHE2));
    assert(!claimed(shadow[PREFIX+MAP],SKIP) && !claimed(shadow[PREFIX+MAP],SKIP_DATA) &&
           !claimed(shadow[PREFIX+MAP],TOP) && !claimed(shadow[PREFIX+MAP],TOP_DATA));
    DollyBlockSource *a=NULL;
    Reader x={&shadow[0][0],&c,0};
    assert(dolly_block_open_backend(sizeof(shadow),read_fenced,leave,&x,&a)==DOLLY_BLOCK_OK);
    const DollyVetReport audit=dolly_vet_validate_ffs(a,&c,0,NULL,NULL,NULL,NULL);
    assert(audit.outcome==DOLLY_VET_CHECKED && audit.reached_end && !audit.issues);
    dolly_block_close(a);
    cache_fixture(type);
    put(ref[DIR_CACHE2],2,ROOT);checksum(ref[DIR_CACHE2],5u);
    memcpy(live(DIR_CACHE2),ref[DIR_CACHE2],BS);
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(type);
    live(DIR_CACHE2)[50]^=1u;
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(type);
    claim(live(MAP),DETACHED);checksum(live(MAP),0);
    assert(run_paths(&want,path,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
}
static void verify_local_cache(void) {
    const DollyUnformatFfsSelectedHeader want={KEEP,ref[KEEP]};
    cache_fixture(DOS0+4u);
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_READY);
    again=plan;
    const unsigned sectors[]={KEEP,ROOT_CACHE,DIR_CACHE,MAP,ROOT};
    assert(plan.files==1u && plan.directories==1u && plan.count==5u);
    for(unsigned i=0;i<plan.count;++i)
        assert(plan.patch[i].offset==(PREFIX+sectors[i])*BS);
    assert(plan.patch[1].after[24u+22u]==2u && word(plan.patch[1].after,3u)==1u);
    assert(!word(plan.patch[2].after,3u) && word(plan.patch[2].after,4u)==DIR_CACHE2);
    assert(!claimed(plan.patch[3].after,SKIP) && claimed(plan.patch[3].after,KEEP));
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_READY);
    assert(dolly_unformat_ffs_selective_same(&plan,&again));

    cache_fixture(DOS0+4u);
    live(DIR_CACHE2)[50]^=1u;
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    checksum(live(DIR_CACHE2),5u); /* Still internally valid, but disagrees with comment. */
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(DOS0+4u);
    cache_page(live(DIR_CACHE2),DIR_CACHE2,DIR,0,0,0);
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(DOS0+4u);
    cache_page(live(DIR_CACHE),DIR_CACHE,DIR,DIR_CACHE2,KEEP,0);
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(DOS0+4u);
    put(live(DIR_CACHE2),4,DIR_CACHE);checksum(live(DIR_CACHE2),5u);
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(DOS0+4u);
    live(KEEP_DATA)[24]^=1u;
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    cache_fixture(DOS0+5u);
    assert(run_local(&want,"DIR/AN",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
}

enum { LN_NAME=328, LN_BYTES=112, LN_MAX=107, LN_COMMENT_PTR=110,
       KEEP_COMMENT=74, SKIP_COMMENT=75 };
static char ln_dir[LN_MAX+1],ln_keep[LN_MAX+1],ln_skip[LN_MAX+1];
static unsigned long_bucket(const char *s) {
    unsigned h=(unsigned)strlen(s);
    for(;*s;++s) {
        unsigned b=(unsigned char)*s;
        if((b>='a' && b<='z') || (b>=224u && b<=254u && b!=247u))b-=32u;
        h=(h*13u+b)&2047u;
    }
    return 6u+h%72u;
}
static void ln_name(unsigned char *p,const char *name,const char *comment) {
    const size_t n=strlen(name),m=strlen(comment);
    assert(n<=LN_MAX && m<=79u && n+m+2u<=LN_BYTES);
    memset(p+LN_NAME,0,LN_BYTES);
    p[LN_NAME]=(unsigned char)n;
    memcpy(p+LN_NAME+1u,name,n);
    p[LN_NAME+1u+n]=(unsigned char)m;
    memcpy(p+LN_NAME+2u+n,comment,m);
    checksum(p,5u);
}
static void ln_comment(unsigned block,unsigned owner) {
    unsigned char *p=ref[block];
    put(p,0,64u);put(p,1,block);put(p,2,owner);
    p[24]=79u;memset(p+25u,'C',79u);checksum(p,5u);
    put(ref[owner],LN_COMMENT_PTR,block);checksum(ref[owner],5u);
    claim(ref[MAP],block);
}
static void ln_fixture_lengths(uint32_t type,unsigned dir_len,unsigned file_len) {
    if(type&1u)fixture();else ofs_fixture();
    c.dos_type=r.dos_type=type;put(ref[0],0,type);
    memset(ln_dir,'D',dir_len);ln_dir[1]='\xe9';ln_dir[dir_len]=0;
    memset(ln_keep,'F',file_len);ln_keep[1]='\xe9';ln_keep[file_len]=0;
    memcpy(ln_skip,ln_keep,file_len+1u);
    memcpy(ln_keep+file_len-2u,"AN",2u);memcpy(ln_skip+file_len-2u,"BA",2u);
    assert(long_bucket(ln_keep)==long_bucket(ln_skip));
    ln_name(ref[DIR],ln_dir,"dir");
    ln_name(ref[KEEP],ln_keep,"");
    ln_name(ref[SKIP],ln_skip,"");
    ln_name(ref[TOP],"Short top","inline comment");
    ln_comment(KEEP_COMMENT,KEEP);ln_comment(SKIP_COMMENT,SKIP);
    checksum(ref[MAP],0);
    memset(ref[ROOT]+24u,0,288u);memset(ref[DIR]+24u,0,288u);
    assert(long_bucket(ln_dir)!=long_bucket("Short top"));
    put(ref[ROOT],long_bucket(ln_dir),DIR);put(ref[ROOT],long_bucket("Short top"),TOP);
    put(ref[DIR],long_bucket(ln_keep),KEEP);checksum(ref[ROOT],5u);checksum(ref[DIR],5u);
    for(unsigned b=0;b<NB;++b)
        if(b!=ROOT && b!=MAP)memcpy(live(b),ref[b],BS);
}
static void ln_fixture(uint32_t type) {
    ln_fixture_lengths(type,LN_MAX,LN_MAX);
}
static void verify_long(uint32_t type) {
    for(unsigned d=LN_MAX-1u;d<=LN_MAX;++d)for(unsigned f=LN_MAX-1u;f<=LN_MAX;++f) {
        ln_fixture_lengths(type,d,f);
        const DollyUnformatFfsSelectedHeader chosen={KEEP,ref[KEEP]};
        assert(run(&chosen,1,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
        const DollyUnformatFfsResult native=run_scope(&chosen,NULL,1,NULL,&again,1);
        assert(native==(d==LN_MAX || f==LN_MAX?DOLLY_UNFORMAT_FFS_REFUSED:DOLLY_UNFORMAT_FFS_READY));
        if(native==DOLLY_UNFORMAT_FFS_READY)assert(dolly_unformat_ffs_selective_same(&plan,&again));
    }
    ln_fixture(type);
    char path[2u*LN_MAX+2u];
    assert(snprintf(path,sizeof(path),"%s/%s",ln_dir,ln_keep)==2*LN_MAX+1);
    const char *paths[]={path};
    const DollyUnformatFfsSelectedHeader want={KEEP,ref[KEEP]};
    assert(dolly_unformat_selective_staged_type(type) &&
           dolly_unformat_selective_native_apply_type(type) && !dolly_unformat_selective_type(type));
    assert(run_paths(&want,paths,1,NULL,&plan)==DOLLY_UNFORMAT_FFS_READY);
    assert(plan.files==1u && plan.directories==1u && plan.count==3u);
    const unsigned expect[]={KEEP,MAP,ROOT};
    for(unsigned i=0;i<plan.count;++i)
        assert(plan.patch[i].offset==(PREFIX+expect[i])*BS);
    assert(word(plan.patch[0].after,LN_COMMENT_PTR)==KEEP_COMMENT &&
           !memcmp(plan.patch[0].after+LN_NAME,ref[KEEP]+LN_NAME,LN_BYTES) &&
           !word(plan.patch[0].after,124u));
    const unsigned char *map=plan.patch[1].after;
    assert(claimed(map,KEEP_COMMENT) && !claimed(map,SKIP_COMMENT));
    assert(claimed(map,DIR) && claimed(map,KEEP) && claimed(map,KEEP_DATA));
    assert(!claimed(map,SKIP) && !claimed(map,SKIP_DATA) && !claimed(map,TOP));
    assert(plan.patch[2].after[432]==5u && !memcmp(plan.patch[2].after+433u,"QUICK",5u));
    assert(word(plan.patch[2].after,117u)==(type==DOS0+6u?6u:0u));

    path[1]='\xc9'; /* Same hash, but not the exact reviewed path. */
    assert(run_paths(&want,paths,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    path[1]='\xe9';
    live(KEEP_COMMENT)[25]^=1u;
    assert(run_paths(&want,paths,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    ln_fixture(type);
    put(ref[KEEP_COMMENT],2,SKIP);checksum(ref[KEEP_COMMENT],5u);
    memcpy(live(KEEP_COMMENT),ref[KEEP_COMMENT],BS);
    assert(run_paths(&want,paths,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    ln_fixture(type);
    ref[DIR][LN_NAME+1u+LN_MAX]=4u; /* Packed comment exceeds the tail. */
    checksum(ref[DIR],5u);memcpy(live(DIR),ref[DIR],BS);
    assert(run_paths(&want,paths,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
    ln_fixture(type);
    put(ref[DIR],long_bucket(ln_keep),0u);
    put(ref[DIR],6u+(long_bucket(ln_keep)-6u+1u)%72u,KEEP);
    checksum(ref[DIR],5u);memcpy(live(DIR),ref[DIR],BS);
    assert(run_paths(&want,paths,1,NULL,&again)==DOLLY_UNFORMAT_FFS_REFUSED);
}
static void verify_local_long(void) {
    char path[2u*LN_MAX+2u];
    const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]};
    ln_fixture_lengths(DOS0+6u,LN_MAX-1u,LN_MAX-1u);
    assert(snprintf(path,sizeof(path),"%s/%s",ln_dir,ln_keep)==2*LN_MAX-1);
    assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_READY);
    const unsigned expect[]={KEEP,MAP,ROOT};
    assert(plan.files==1u && plan.directories==1u && plan.count==3u);
    for(unsigned i=0;i<plan.count;++i)
        assert(plan.patch[i].offset==(PREFIX+expect[i])*BS);
    assert(claimed(plan.patch[1].after,KEEP_COMMENT) &&
           !claimed(plan.patch[1].after,SKIP_COMMENT));
    assert(word(plan.patch[0].after,LN_COMMENT_PTR)==KEEP_COMMENT &&
           !memcmp(plan.patch[0].after+LN_NAME,ref[KEEP]+LN_NAME,LN_BYTES));
    assert(word(plan.patch[2].after,117u)==6u);
    path[1]='\xc9';
    assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    path[1]='\xe9';
    live(KEEP_COMMENT)[25]^=1u;
    assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    put(live(KEEP_COMMENT),2,SKIP);checksum(live(KEEP_COMMENT),5u);
    assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);

    for(unsigned d=LN_MAX-1u;d<=LN_MAX;++d)for(unsigned f=LN_MAX-1u;f<=LN_MAX;++f) {
        ln_fixture_lengths(DOS0+6u,d,f);
        assert(snprintf(path,sizeof(path),"%s/%s",ln_dir,ln_keep)==(int)(d+f+1u));
        assert(run_local(&keep,path,NULL)==(d==LN_MAX || f==LN_MAX?
               DOLLY_UNFORMAT_FFS_REFUSED:DOLLY_UNFORMAT_FFS_READY));
    }
    ln_fixture_lengths(DOS0+7u,LN_MAX-1u,LN_MAX-1u);
    assert(snprintf(path,sizeof(path),"%s/%s",ln_dir,ln_keep)==2*LN_MAX-1);
    assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
}
static void root_ofs_fixture(uint32_t type,char path[LN_MAX+1u]) {
    if(type==DOS0+4u)cache_fixture(type);
    else if(type==DOS0+6u) {
        ln_fixture_lengths(type,LN_MAX-1u,LN_MAX-1u);
        memcpy(path,ln_keep,LN_MAX);
        put(live(KEEP),125u,ROOT);
        put(live(KEEP),124u,0u);
        checksum(live(KEEP),5u);
        put(live(DIR),long_bucket(path),SKIP);
        checksum(live(DIR),5u);
        return;
    } else {
        ofs_fixture();
        put(live(0),0,type);
        c.dos_type=r.dos_type=type;
    }
    strcpy(path,"TOP");
}

static void verify_root_ofs(void) {
    for(uint32_t type=DOS0;type<=DOS0+6u;type+=2u) {
        char path[LN_MAX+1u];
        root_ofs_fixture(type,path);
        const unsigned block=type==DOS0+6u?KEEP:TOP,data=type==DOS0+6u?KEEP_DATA:TOP_DATA;
        const DollyUnformatFfsSelectedHeader want={block,live(block)};
        assert(run_local(&want,path,NULL)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==1u && !plan.directories && plan.count==(type==DOS0+4u?3u:2u));
        memcpy(shadow,cur,sizeof(shadow));
        for(unsigned i=0;i<plan.count;++i) {
            const DollyVetRootChecksumPlan *p=plan.patch+i;
            assert(p->offset==(PREFIX+MAP)*BS || p->offset==(PREFIX+ROOT)*BS ||
                   (type==DOS0+4u && p->offset==(PREFIX+ROOT_CACHE)*BS));
            memcpy(&shadow[0][0]+p->offset,p->after,BS);
        }
        const unsigned bucket=type==DOS0+6u?long_bucket(path):hash(path);
        assert(word(shadow[PREFIX+ROOT],bucket)==block);
        assert(claimed(shadow[PREFIX+MAP],block) && claimed(shadow[PREFIX+MAP],data));
        assert(!claimed(shadow[PREFIX+MAP],DIR) && !claimed(shadow[PREFIX+MAP],SKIP));
        assert(!memcmp(shadow[PREFIX+data],live(data),BS));
        if(type==DOS0+4u)assert(word(shadow[PREFIX+ROOT_CACHE],3u)==1u &&
                                 word(shadow[PREFIX+ROOT_CACHE]+24u,0u)==block);
        if(type==DOS0+6u)assert(claimed(shadow[PREFIX+MAP],KEEP_COMMENT) &&
                                 !memcmp(shadow[PREFIX+KEEP_COMMENT],live(KEEP_COMMENT),BS));
        unsigned char original[BS];
        memcpy(original,live(data),BS);
        live(data)[24]^=1u;
        assert(run_local(&want,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        memcpy(live(data),original,BS);
        put(live(data),1u,DIR);checksum(live(data),5u);
        assert(run_local(&want,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        memcpy(live(data),original,BS);
        put(live(data),2u,2u);checksum(live(data),5u);
        assert(run_local(&want,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        memcpy(live(data),original,BS);
        put(live(DIR),bucket,block);checksum(live(DIR),5u);
        assert(run_local(&want,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        root_ofs_fixture(type,path);
        memcpy(live(DETACHED),live(block),BS);
        put(live(DETACHED),1u,DETACHED);checksum(live(DETACHED),5u);
        assert(run_local(&want,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
    ofs_fixture();
    const DollyUnformatFfsSelectedHeader no_payload={DETACHED,live(DETACHED)};
    assert(run_local(&no_payload,"DETACHED",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    fixture();c.dos_type=r.dos_type=DOS1;
    const DollyUnformatFfsSelectedHeader ffs={TOP,live(TOP)};
    assert(run_local(&ffs,"TOP",NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
}

static void verify_root_ofs_empty_tail(void) {
    for(uint32_t type=DOS0;type<=DOS0+6u;type+=2u) {
        char original[LN_MAX+1u];
        root_ofs_fixture(type,original);
        const int lng=type==DOS0+6u;
        const unsigned file=lng?KEEP:TOP,empty=lng?SKIP:DETACHED;
        const unsigned data=lng?KEEP_DATA:TOP_DATA;
        unsigned char *f=live(file),*e=live(empty);
        const char *const paths[]={"AN","BA"};
        if(lng) {
            put(live(DIR),long_bucket(original),0u);checksum(live(DIR),5u);
            ln_name(f,paths[0],"");ln_name(e,paths[1],"");
        } else {name(f,paths[0]);name(e,paths[1]);}
        put(e,2u,0u);put(e,4u,0u);put(e,77u,0u);put(e,81u,0u);
        put(e,124u,0u);put(e,125u,ROOT);checksum(e,5u);
        put(f,124u,empty);checksum(f,5u);
        const DollyUnformatFfsSelectedHeader want[]={{file,f},{empty,e}};
        assert(run_local(want+1u,paths[1],NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==2u && !plan.directories && plan.count==(type==DOS0+4u?3u:2u));
        for(unsigned j=0;j<plan.count;++j) {
            const DollyVetRootChecksumPlan *p=plan.patch+j;
            assert(p->offset==(PREFIX+MAP)*BS || p->offset==(PREFIX+ROOT)*BS ||
                   (type==DOS0+4u && p->offset==(PREFIX+ROOT_CACHE)*BS));
            if(p->offset==(PREFIX+MAP)*BS)
                assert(claimed(p->after,file) && claimed(p->after,empty) &&
                       claimed(p->after,data) && !claimed(p->after,DIR));
            if(p->offset==(PREFIX+ROOT)*BS)assert(word(p->after,hash(paths[0]))==file);
        }
        live(data)[24]^=1u;
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        live(data)[24]^=1u;
        put(f,124u,0u);checksum(f,5u);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(f,124u,empty);checksum(f,5u);
        put(e,124u,file);checksum(e,5u);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(e,124u,0u);checksum(e,5u);
        put(live(DIR),124u,empty);checksum(live(DIR),5u);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(live(DIR),124u,0u);checksum(live(DIR),5u);
        if(lng)ln_name(e,"OTHER","");else {name(e,"OTHER");checksum(e,5u);}
        const char *const different[]={"AN","OTHER"};
        assert(hash("AN")!=hash("OTHER"));
        assert(run_local_selection(want,different,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
}

static void verify_root_ffs_empty_tail(void) {
    for(uint32_t type=DOS0+1u;type<=DOS0+7u;type+=2u) {
        char nested[2u*LN_MAX+2u];
        if(type==DOS0+5u)cache_fixture(type);
        else if(type==DOS0+7u)ln_fixture_lengths(type,106u,106u);
        else {fixture();c.dos_type=r.dos_type=type;}
        put(live(0),0u,type);
        unsigned char *dir=live(DIR),*keep=live(KEEP),*tail=live(DETACHED);
        unsigned inner=hash("AN");
        if(type==DOS0+7u) {
            ln_name(dir,"AN","dir");put(tail,LN_COMMENT_PTR,0u);ln_name(tail,"BA","");
            assert(snprintf(nested,sizeof(nested),"AN/%s",ln_keep)==109);
            inner=long_bucket(ln_keep);
        } else {name(dir,"AN");name(tail,"BA");strcpy(nested,"AN/AN");}
        put(dir,124u,DETACHED);checksum(dir,5u);checksum(tail,5u);
        put(keep,2u,0u);put(keep,4u,0u);put(keep,77u,0u);put(keep,81u,0u);
        checksum(keep,5u);
        if(type==DOS0+5u) {
            put(live(DIR_CACHE2)+24u,1u,0u);checksum(live(DIR_CACHE2),5u);
        }
        const DollyUnformatFfsSelectedHeader want[]={{KEEP,keep},{DETACHED,tail}};
        const char *const paths[]={nested,"BA"};
        assert(run_local(want+1u,paths[1],NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==2u && plan.directories==1u);
        for(unsigned j=0;j<plan.count;++j) {
            const DollyVetRootChecksumPlan *p=plan.patch+j;
            assert(p->offset!=(PREFIX+KEEP_DATA)*BS && p->offset!=(PREFIX+TOP_DATA)*BS &&
                   p->offset!=(PREFIX+KEEP_COMMENT)*BS);
            if(p->offset==(PREFIX+MAP)*BS)
                assert(claimed(p->after,DIR) && claimed(p->after,KEEP) &&
                       claimed(p->after,DETACHED) && !claimed(p->after,KEEP_DATA));
            if(p->offset==(PREFIX+ROOT)*BS)assert(word(p->after,hash("AN"))==DIR);
        }
        put(dir,inner,0u);checksum(dir,5u);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(dir,inner,KEEP);checksum(dir,5u);
        put(keep,124u,DETACHED);checksum(keep,5u);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(keep,124u,0u);checksum(keep,5u);
        if(type==DOS0+7u)ln_name(tail,"OTHER","");
        else {name(tail,"OTHER");checksum(tail,5u);}
        const char *const different[]={nested,"OTHER"};
        assert(run_local_selection(want,different,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
}

static void verify_root_empty_chain(void) {
    enum { SECOND=76 };
    for(uint32_t type=DOS0;type<=DOS1;++type) {
        const int ofs=!(type&1u);
        if(ofs)ofs_fixture();else fixture();
        c.dos_type=r.dos_type=type;
        const unsigned anchor=ofs?TOP:DIR,selected=ofs?TOP:KEEP;
        unsigned char *a=live(anchor),*k=live(selected),*e=live(DETACHED),*last=live(SECOND);
        name(a,"AN");name(e,"BA");
        memcpy(last,e,BS);put(last,1u,SECOND);name(last,"FU");checksum(last,5u);
        put(e,124u,SECOND);checksum(e,5u);
        put(a,124u,DETACHED);checksum(a,5u);
        if(!ofs) {
            put(k,2u,0u);put(k,4u,0u);put(k,77u,0u);put(k,81u,0u);checksum(k,5u);
        }
        assert(hash("AN")==hash("BA") && hash("BA")==hash("FU"));
        const DollyUnformatFfsSelectedHeader want[]={{selected,k},{DETACHED,e},{SECOND,last}};
        const char *const paths[]={ofs?"AN":"AN/AN","BA","FU"};
        assert(run_local_selection(want,paths,3u,NULL)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==3u && plan.directories==(ofs?0u:1u));
        for(unsigned j=0;j<plan.count;++j) {
            const DollyVetRootChecksumPlan *p=plan.patch+j;
            assert(p->offset!=(PREFIX+TOP_DATA)*BS && p->offset!=(PREFIX+KEEP_DATA)*BS);
            if(p->offset==(PREFIX+MAP)*BS)
                assert(claimed(p->after,anchor) && claimed(p->after,selected) &&
                       claimed(p->after,DETACHED) && claimed(p->after,SECOND));
        }
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        const DollyUnformatFfsSelectedHeader gap[]={want[0],want[2]};
        const char *const gap_paths[]={paths[0],paths[2]};
        assert(run_local_selection(gap,gap_paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(last,124u,DETACHED);checksum(last,5u);
        assert(run_local_selection(want,paths,3u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(a,124u,0u);checksum(a,5u); /* Now only a self-confirming loop survives. */
        assert(run_local_selection(want,paths,3u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(a,124u,DETACHED);checksum(a,5u);
        put(last,124u,0u);checksum(last,5u);
        unsigned char *unselected=live(ofs?DIR:TOP);
        put(unselected,124u,SECOND);checksum(unselected,5u);
        assert(run_local_selection(want,paths,3u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
}

static void verify_local_ffs_empty(void) {
    for(uint32_t type=DOS0+1u;type<=DOS0+7u;type+=2u) {
        char long_path[2u*LN_MAX+2u];
        const char *path="DIR/AN";
        if(type==DOS0+7u) {
            ln_fixture_lengths(type,106u,106u);
            assert(snprintf(long_path,sizeof(long_path),"%s/%s",ln_dir,ln_keep)==213);
            path=long_path;
        } else if(type==DOS0+5u)cache_fixture(type);
        else if(type==DOS0+3u) {
            intl_fixture(type,0,0);
            path="DIR/\xe9N";
        } else {fixture();c.dos_type=r.dos_type=type;}
        DollyUnformatFfsSelectedHeader keep={KEEP,live(KEEP)};
        const unsigned char old=live(KEEP_DATA)[24];
        assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        live(KEEP_DATA)[24]^=1u; /* Raw sector bytes do not affect metadata checks. */
        assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        live(KEEP_DATA)[24]=old;
        put(live(KEEP),81u,0u);checksum(live(KEEP),5u);
        assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED); /* Residual pointers. */
        put(live(KEEP),2u,0u);put(live(KEEP),4u,0u);put(live(KEEP),77u,0u);
        checksum(live(KEEP),5u);
        if(type==DOS0+5u) {
            /* The old cache must independently agree about an empty file. */
            assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
            put(live(DIR_CACHE2)+24u,1u,0u);checksum(live(DIR_CACHE2),5u);
        }
        assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==1u && plan.directories==1u);
        for(unsigned j=0;j<plan.count;++j) {
            const uint64_t off=plan.patch[j].offset;
            assert(off!=(PREFIX+KEEP_DATA)*BS && off!=(PREFIX+KEEP_COMMENT)*BS);
            if(off==(PREFIX+MAP)*BS) {
                assert(!claimed(plan.patch[j].after,KEEP_DATA));
                if(type==DOS0+7u)assert(claimed(plan.patch[j].after,KEEP_COMMENT));
            }
        }
        put(live(KEEP),126u,KEEP_DATA);checksum(live(KEEP),5u);
        assert(run_local(&keep,path,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
}
static void verify_local_ofs_mixed(void) {
    for(uint32_t type=DOS0;type<=DOS0+6u;type+=2u) {
        char first[2u*LN_MAX+2u],second[2u*LN_MAX+2u];
        const char *paths[]={"DIR/AN","DIR/BA"};
        if(type==DOS0+6u) {
            ln_fixture_lengths(type,106u,106u);
            assert(snprintf(first,sizeof(first),"%s/%s",ln_dir,ln_keep)==213);
            assert(snprintf(second,sizeof(second),"%s/%s",ln_dir,ln_skip)==213);
            paths[0]=first;paths[1]=second;
        } else if(type==DOS0+4u)cache_fixture(type);
        else if(type==DOS0+2u) {
            intl_fixture(type,0,0);
            paths[0]="DIR/\xe9N";
        } else ofs_fixture();
        unsigned char *h=live(SKIP);
        const DollyUnformatFfsSelectedHeader want[]={{KEEP,live(KEEP)},{SKIP,h}};
        put(h,81u,0u);checksum(h,5u);
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
        put(h,2u,0u);put(h,4u,0u);put(h,77u,0u);checksum(h,5u);
        if(type==DOS0+4u) {
            assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
            put(live(DIR_CACHE)+24u,1u,0u);checksum(live(DIR_CACHE),5u);
        }
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_READY);
        assert(plan.files==2u && plan.directories==1u);
        unsigned bitmap=0;
        for(unsigned i=0;i<plan.count;++i) {
            const DollyVetRootChecksumPlan *p=plan.patch+i;
            assert(p->offset!=(PREFIX+KEEP_DATA)*BS && p->offset!=(PREFIX+SKIP_DATA)*BS);
            if(p->offset==(PREFIX+MAP)*BS) {
                ++bitmap;
                assert(claimed(p->after,KEEP_DATA) && claimed(p->after,SKIP) &&
                       !claimed(p->after,SKIP_DATA));
                if(type==DOS0+6u)assert(claimed(p->after,KEEP_COMMENT) && claimed(p->after,SKIP_COMMENT));
            }
        }
        assert(bitmap==1u);
        live(KEEP_DATA)[24]^=1u;
        assert(run_local_selection(want,paths,2u,NULL)==DOLLY_UNFORMAT_FFS_REFUSED);
    }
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
static void archived_line(void *context,DollyVetLevel level,uint32_t block,const char *line) {
    (void)context;
    if(level!=DOLLY_VET_INFO)fprintf(stderr,"LBA %lu: %s\n",(unsigned long)block,line);
}
/* Read-only check against an independently supplied archived fixture. */
static void variant_stock_fixture(const char *current,const char *reference,
                                 const char *path,uint32_t key) {
    DollyBlockSource *a=NULL,*b=NULL;
    assert(dolly_block_open_file(current,&a)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_file(reference,&b)==DOLLY_BLOCK_OK);
    DollyRdb map;
    assert(dolly_rdb_scan(a,0u,BS,16u,&map)==DOLLY_RDB_OK && map.partition_count>=1u);
    const DollyPartition p=map.partitions[0];
    const DollyVetLayout l={p.start_bytes,p.length_bytes,BS,p.reserved_blocks,p.dos_type};
    const DollyVetLayout flat={0,dolly_block_size(b),BS,p.reserved_blocks,p.dos_type};
    assert(l.dos_type>=DOS0+4u && l.dos_type<=DOS0+7u && l.length==flat.length);
    unsigned char hdr[BS];
    assert(dolly_block_read(b,(uint64_t)key*BS,hdr,sizeof(hdr)).status==DOLLY_BLOCK_OK);
    const DollyUnformatFfsSelectedHeader item={key,hdr};
    const DollyVetHooks hooks={NULL,NULL,archived_line};
    assert(dolly_unformat_ffs_selective_review(a,&l,b,&flat,&item,&path,1,&hooks,&plan)==
           DOLLY_UNFORMAT_FFS_READY);
    assert(plan.files==1u && plan.directories);
    unsigned cache=0;
    for(unsigned i=0;i<plan.count;++i) {
        const DollyVetRootChecksumPlan *p=plan.patch+i;
        assert(p->offset>=l.start && p->offset-l.start<=l.length-BS);
        if(word(p->after,0)==33u && word(p->after,1)==(p->offset-l.start)/BS)++cache;
    }
    assert(dolly_unformat_selective_cached(l.dos_type)?cache>0u:cache==0u);
    printf("DOS/%u %s: %u file, %u ancestors, %u sectors (%u cache). No writes.\n",
           (unsigned)(l.dos_type-DOS0),path,plan.files,plan.directories,plan.count,cache);
    dolly_block_close(a);dolly_block_close(b);
}
/* Host test fixture only: never replace anything, including the input.
 * Validate the exact sector preimages while materializing a new copy. */
static void stage_local_fixture(DollyBlockSource *input,const char *name) {
    const uint64_t size=dolly_block_size(input);
    assert(size==516096u || size==1122304u);
    unsigned char *data=malloc((size_t)size);
    assert(data && dolly_block_read(input,0,data,(size_t)size).status==DOLLY_BLOCK_OK);
    for(unsigned i=0;i<plan.count;++i) {
        const DollyVetRootChecksumPlan *p=plan.patch+i;
        assert(p->offset<=size-BS && !memcmp(data+p->offset,p->before,BS));
        memcpy(data+p->offset,p->after,BS);
    }
    FILE *f=fopen(name,"wbx");
    if(!f) {
        free(data);
        fputs("Cannot create a new QA fixture; existing files are not replaced.\n",stderr);
        exit(1);
    }
    const size_t written=fwrite(data,1,(size_t)size,f);
    const int closed=fclose(f);
    free(data);
    if(written!=size || closed) {
        (void)remove(name);
        fputs("Unable to materialize the disposable QA fixture.\n",stderr);
        exit(1);
    }
}
static void stock_local(const char *file,const char *path,uint32_t key,const char *qa_fixture) {
    DollyBlockSource *a=NULL;
    DollyRdb map;
    assert(dolly_block_open_file(file,&a)==DOLLY_BLOCK_OK);
    assert(dolly_rdb_scan(a,0u,BS,16u,&map)==DOLLY_RDB_OK && map.partition_count>=1u);
    const DollyPartition p=map.partitions[0];
    const DollyVetLayout l={p.start_bytes,p.length_bytes,BS,p.reserved_blocks,p.dos_type};
    assert(l.length>=BS && key<l.length/BS);
    unsigned char header[BS];
    assert(dolly_block_read(a,l.start+(uint64_t)key*BS,header,BS).status==DOLLY_BLOCK_OK);
    const DollyUnformatFfsSelectedHeader item={key,header};
    const DollyVetHooks hooks={NULL,NULL,archived_line};
    assert(dolly_unformat_ofs_local_review(a,&l,&item,&path,1,&hooks,&plan)==DOLLY_UNFORMAT_FFS_READY);
    if(l.dos_type>=DOS0+4u) {
        const unsigned expected_dirs=!strcmp(path,"Flock/Nested/Longish-name")?2u:1u;
        assert(l.dos_type<=DOS0+7u && plan.files==1u && plan.directories==expected_dirs &&
               plan.count>=(l.dos_type==DOS0+4u?6u:2u));
        if(l.dos_type&1u)assert(!word(header,81u));
        for(unsigned i=0;i<plan.count;++i) {
            const DollyVetRootChecksumPlan *p=plan.patch+i;
            assert(p->offset>=l.start+2u*BS && p->offset<l.start+l.length);
            printf("  relative sector %llu\n",(unsigned long long)((p->offset-l.start)/BS));
        }
    } else {
        assert(plan.files==1 && plan.directories==1 && plan.count==3);
        const uint32_t expected[]={66u,65u,64u};
        for(unsigned i=0;i<plan.count;++i)
            assert(plan.patch[i].offset==l.start+(uint64_t)expected[i]*BS);
        assert(word(plan.patch[0].after,hash("KEEP"))==67u &&
               word(plan.patch[0].after,hash("DISCARD"))==0u);
        assert(l.dos_type>=DOS0 && l.dos_type<=DOS0+3u);
        assert(claimed(plan.patch[1].after,67u) && !claimed(plan.patch[1].after,71u));
        for(unsigned b=68u;b<=70u;++b)
            assert(claimed(plan.patch[1].after,b)==(int)(!(l.dos_type&1u)));
        assert(word(plan.patch[2].after,hash("DIR"))==66u);
    }
    if(qa_fixture)stage_local_fixture(a,qa_fixture);
    printf("DOS/%u %s: audited partial projection, %u metadata sectors. %s\n",
           (unsigned)(l.dos_type-DOS0),path,plan.count,
           qa_fixture?"Wrote a new disposable QA fixture; source unchanged.":"No writes.");
    dolly_block_close(a);
}
int main(int argc,char **argv) {
    const int qa=argc==6 && !strcmp(argv[1],"--stage-local-qa");
    if(argc==5 || qa) {
        char *end=NULL;
        const unsigned long key=strtoul(argv[4],&end,10);
        assert(key && key<=UINT32_MAX && end && !*end);
        if(qa || !strcmp(argv[1],"--local"))
            stock_local(argv[2],argv[3],(uint32_t)key,qa?argv[5]:NULL);
        else variant_stock_fixture(argv[1],argv[2],argv[3],(uint32_t)key);
        return 0;
    }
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
    verify_local();
    verify_ofs();
    verify_intl(DOS0+2u);verify_intl(DOS0+3u);
    verify_local_cache();
    verify_cache(DOS0+4u);verify_cache(DOS0+5u);
    verify_long(DOS0+6u);verify_long(DOS0+7u);
    verify_local_long();
    verify_root_ofs();
    verify_root_ofs_empty_tail();
    verify_root_ffs_empty_tail();
    verify_root_empty_chain();
    verify_local_ffs_empty();
    verify_local_ofs_mixed();
    puts("Selective DOS/0-7 Unformat proof: exact subset, directory cache, LNFS, strict refusals");
    return 0;
}
