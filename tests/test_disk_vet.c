#include "dolly_disk_vet.h"
#include <assert.h>
#include <stdio.h>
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
    unsigned history_polls;
    unsigned selected_start, selected_end, selected_reads, forbidden_reads;
    DollyBlockStatus bad_status;
    unsigned partial_bytes;
    char last_limit[128];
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
    memcpy(dst,data+(size_t)off,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static void close_noop(void *p) {(void)p;}
static void line(void *p,DollyVetLevel severity,uint32_t block,const char *s) {
    Fixture *f=p;
    assert(s && *s);
    ++f->lines;
    if(severity==DOLLY_VET_ISSUE){++f->issues;f->last_issue=block;}
    if(severity==DOLLY_VET_LIMIT) {
        ++f->limits;
        snprintf(f->last_limit,sizeof(f->last_limit),"%s",s);
    }
}
static int poll(void *p,DollyVetStage stage,uint64_t bytes) {
    Fixture *f=p;
    assert(stage<=(f->history?DOLLY_VET_HISTORY:DOLLY_VET_ENTRIES));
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
static Fixture init(unsigned blocks) {
    Fixture f={0};f.bytes=blocks*BS;f.bad_block=UINT32_MAX;return f;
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
           strstr(f.log.last_limit,"candidate exceeds the 2097152-block limit"));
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

static DollyVetHistoryReport run_history(Fixture *f,Evidence *e) {
    f->history=1;
    const DollyVetHooks hooks={f,poll,line};
    DollyBlockSource *s=NULL;
    memcpy(original,data,sizeof(data));
    assert(dolly_block_open_backend(f->bytes,get,close_noop,f,&s)==DOLLY_BLOCK_OK);
    DollyVetHistoryReport r=dolly_vet_history_image_pick(s,&hooks,NULL,NULL,remember_evidence,e);
    dolly_block_close(s);
    assert(memcmp(original,data,sizeof(data))==0);
    return r;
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

int main(int argc,char **argv) {
    if(argc==3) {verify_long_payload(argv[1],argv[2]);return 0;}
    assert(argc==1);
    verify_vet_history();
    verify_undelete_paths();
    verify_undelete_read();
    verify_ffs_undelete_read();
    verify_ffs_extension_chain();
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
    put(block(1),48,UINT32_C(0x53465300));sum(block(1),2,64);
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
    puts("Disk Vet read-only metadata fixtures passed");
    return 0;
}
