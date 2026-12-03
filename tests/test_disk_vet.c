#include "dolly_disk_vet.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BS=512, NB=128, ROOT=64, MAP=65, DIR=66, FILEHDR=67, PAYLOAD=68, START=16, SECOND=NB+START, BOTH=SECOND+NB };
#define DOS0 UINT32_C(0x444f5300)
static unsigned char data[BOTH*BS], original[sizeof(data)];
typedef struct Fixture {
    size_t bytes;
    unsigned reads,lines,issues,limits;
    uint32_t bad_block, last_issue;
    uint64_t cancel_after;
    unsigned forbid_start,forbid_end,picks,choice_count,first_choice_number;
    int selection;
} Fixture;

static DollyBlockReadResult get(void *p,uint64_t off,void *dst,size_t bytes) {
    Fixture *f=p;
    assert(off<=f->bytes && bytes<=f->bytes-off);
    ++f->reads;
    if(f->forbid_end)assert(off+bytes<=(uint64_t)f->forbid_start*BS ||
                            off>=(uint64_t)f->forbid_end*BS);
    if(f->bad_block!=UINT32_MAX && off/BS==f->bad_block)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy(dst,data+(size_t)off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void close_noop(void *p) {(void)p;}
static void line(void *p,DollyVetLevel severity,uint32_t block,const char *s) {
    Fixture *f=p;
    assert(s && *s);
    ++f->lines;
    if(severity==DOLLY_VET_ISSUE){++f->issues;f->last_issue=block;}
    if(severity==DOLLY_VET_LIMIT)++f->limits;
}
static int poll(void *p,DollyVetStage stage,uint64_t bytes) {
    const Fixture *f=p;
    assert(stage<=DOLLY_VET_ENTRIES);
    return !f->cancel_after || bytes<f->cancel_after;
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
static void rdb(unsigned next) {
    unsigned char *h=block(0),*p=block(1);
    memcpy(h,"RDSK",4);put(h,1,64);put(h,4,512);put(h,7,1);
    put(h,16,9);put(h,17,16);put(h,18,1);sum(h,2,64);
    memcpy(p,"PART",4);put(p,1,64);put(p,4,next);
    p[36]=3;memcpy(p+37,"DH0",3);
    put(p,32,16);put(p,33,128);put(p,35,1);put(p,36,1);put(p,37,16);
    put(p,38,2);put(p,41,1);put(p,42,8);put(p,48,DOS0+1u);sum(p,2,64);
}
static void two_parts(void) {
    fixture(START,DOS0+1u);
    memcpy(block(SECOND),block(START),NB*BS);
    block(SECOND+ROOT)[17]^=1; /* The other filesystem has a bad root checksum. */
    rdb(2);
    memcpy(block(2),block(1),BS);
    memcpy(block(2)+37,"DH1",3);
    put(block(2),4,UINT32_MAX);
    put(block(2),41,SECOND/16u);
    put(block(2),42,BOTH/16u-1u);
    sum(block(2),2,64);
    put(block(0),16,BOTH/16u);sum(block(0),2,64);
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
static Fixture init(unsigned blocks) {
    Fixture f={0};f.bytes=blocks*BS;f.bad_block=UINT32_MAX;return f;
}
int main(void) {
    DollyVetReport r;
    Fixture f;
    for(uint32_t type=DOS0;type<DOS0+4u;++type) {
        fixture(0,type);f=init(NB);r=run(&f);
        assert(r.outcome==DOLLY_VET_CHECKED && r.dos_type==type && f.lines>=4u);
        assert(r.bytes_read>=7u*BS && f.reads>=8u);
    }
    fixture(0,DOS0+6u);f=init(NB);r=run(&f);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !r.issues && f.limits==1);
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
    put(block(1),48,UINT32_C(0x53465300));sum(block(1),2,64);
    f=init(BOTH);f.forbid_start=START;f.forbid_end=SECOND;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_FINDINGS && f.choice_count==1 && f.first_choice_number==2);
    f=init(BOTH-1);f.forbid_start=START;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.picks);
    two_parts();put(block(2),41,SECOND/16u-1u);sum(block(2),2,64);
    f=init(BOTH);f.forbid_start=START;f.forbid_end=BOTH;r=run_with(&f,choose);
    assert(r.outcome==DOLLY_VET_INCOMPLETE && !f.picks);
    assert(dolly_vet_image(0,0).outcome==DOLLY_VET_INCOMPLETE);
    puts("Disk Vet read-only metadata fixtures passed");
    return 0;
}
