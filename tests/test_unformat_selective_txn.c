#ifdef DOLLY_TEST_MAINTENANCE_POSIX
#define _POSIX_C_SOURCE 200809L
#endif
#include "dolly_unformat_selective_txn.h"
#include "dolly_unformat_resume_iff.h"
#include "dolly_unformat_restart_view.h"
#include "dolly_undelete_engine.h"
#include "dolly_unformat_persistence.h"
#include "dolly_rdb.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BS=512, NB=128, BASE=16, NEIGHBOR=BASE+NB, DISK=NEIGHBOR+NB,
       ROOT=64, MAP=65, DIR=66, KEEP=67, KEEP_DATA=68, OTHER=69, OTHER_DATA=70,
       ROOT_CACHE=82, DIR_CACHE=83, KEEP_COMMENT=84,
       W_KEEP=(BASE+KEEP)*BS, W_MAP=(BASE+MAP)*BS, W_ROOT=(BASE+ROOT)*BS, W_BOOT=BASE*BS };
#define DOS0 UINT32_C(0x444f5300)
#define DOS1 (DOS0 + 1u)
static unsigned char media[32]={0x9b,0x24,0x67,0x31};
static unsigned char ref[NB][BS],disk[DISK][BS],original[DISK][BS],recovered[DISK][BS],snap[DISK][BS];
static DollyUnformatSelectiveJournal j,loaded;
static DollyVetLayout flat={0,NB*BS,BS,2,DOS1};

static uint32_t word(const unsigned char *p,unsigned n) {
    p+=4u*n;return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void put(unsigned char *p,unsigned n,uint32_t v) {
    p+=4u*n;p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void check(unsigned char *p,unsigned at,unsigned words) {
    uint32_t sum=0;put(p,at,0);
    for(unsigned i=0;i<words;++i)sum+=word(p,i);
    put(p,at,0u-sum);
}
static unsigned hash(const char *p) {
    unsigned h=(unsigned)strlen(p);
    for(;*p;++p)h=(h*13u+(unsigned)*p)&2047u;
    return 6u+h%72u;
}
static void name(unsigned char *p,const char *s) {
    p[432]=(unsigned char)strlen(s);memcpy(p+433,s,p[432]);
}
static void entry(unsigned block,unsigned parent,unsigned data,const char *label) {
    unsigned char *p=ref[block];
    put(p,0,2);put(p,1,block);put(p,125,parent);put(p,127,data?UINT32_MAX-2u:2u);
    name(p,label);
    if(data){put(p,2,1);put(p,4,data);put(p,77,data);put(p,81,1);ref[data][0]=(unsigned char)data;}
    check(p,5,128);
}
static void claim(unsigned char *map,unsigned block) {
    const unsigned i=block-2u,w=1u+i/32u;
    put(map,w,word(map,w)&~(UINT32_C(1)<<(i%32u)));check(map,0,128);
}
static void root(unsigned char *p,const char *label) {
    memset(p,0,BS);put(p,0,2);put(p,3,72);put(p,78,UINT32_MAX);
    put(p,79,MAP);put(p,127,1);name(p,label);check(p,5,128);
}
static void part(unsigned sector,unsigned low,unsigned high,unsigned next) {
    unsigned char *p=disk[sector];
    memcpy(p,"PART",4);put(p,1,64);put(p,4,next);
    p[36]=1;p[37]=(unsigned char)('0'+sector);
    put(p,32,16);put(p,33,128);put(p,35,1);put(p,36,1);put(p,37,16);
    put(p,38,2);put(p,41,low);put(p,42,high);put(p,48,DOS1);
    check(p,2,64);
}
static void fixture(void) {
    memset(ref,0,sizeof(ref));memset(disk,0,sizeof(disk));
    put(ref[0],0,DOS1);put(ref[0],2,ROOT);root(ref[ROOT],"OLD");
    entry(DIR,ROOT,0,"DIR");entry(KEEP,DIR,KEEP_DATA,"AN");entry(OTHER,DIR,OTHER_DATA,"BA");
    assert(hash("AN")==hash("BA"));
    put(ref[ROOT],hash("DIR"),DIR);check(ref[ROOT],5,128);
    put(ref[DIR],hash("AN"),KEEP);check(ref[DIR],5,128);
    put(ref[KEEP],124,OTHER);check(ref[KEEP],5,128);
    for(unsigned w=1;w<=4;++w)put(ref[MAP],w,UINT32_MAX);
    for(unsigned b=ROOT;b<=OTHER_DATA;++b)claim(ref[MAP],b);
    memcpy(disk[BASE],ref,sizeof(ref));
    root(disk[BASE+ROOT],"CURRENT");
    for(unsigned w=1;w<=4;++w)put(disk[BASE+MAP],w,UINT32_MAX);
    claim(disk[BASE+MAP],ROOT);claim(disk[BASE+MAP],MAP);
    memset(disk[NEIGHBOR],0x57,NB*BS);
    unsigned char *h=disk[0];
    memcpy(h,"RDSK",4);put(h,1,64);put(h,4,BS);
    put(h,6,UINT32_MAX);put(h,7,1);put(h,8,UINT32_MAX);put(h,9,UINT32_MAX);
    put(h,16,DISK/16);put(h,17,16);put(h,18,1);put(h,33,BASE-1);
    check(h,2,64);
    part(1,1,8,2);part(2,9,16,UINT32_MAX);
    memcpy(original,disk,sizeof(original));
}
static void ofs_fixture(void) {
    fixture();
    flat.dos_type=DOS0;
    put(ref[0],0,DOS0);
    memcpy(disk[BASE],ref[0],BS);
    put(disk[1],48,DOS0);check(disk[1],2,64);
    const unsigned owner[]={KEEP,OTHER}, data[]={KEEP_DATA,OTHER_DATA};
    for(unsigned i=0;i<sizeof(data)/sizeof(data[0]);++i) {
        unsigned char *p=ref[data[i]];
        put(p,0,8u);put(p,1,owner[i]);put(p,2,1u);put(p,3,1u);
        p[24]=(unsigned char)data[i];
        check(p,5,128);
        memcpy(disk[BASE+data[i]],p,BS);
    }
    memcpy(original,disk,sizeof(original));
}


typedef struct Tx {
    unsigned attempts,writes,flushes,persist_count,auth_count;
    unsigned stop_at,unmarked_at;
    int guarded;
    unsigned fail_at,fail_mode; /* 1: before; 2: after; 3: torn; 4: failed flush */
    int fail_flush,online,allow_store,allow_auth,corrupt_after_store,mutate_packet,stray_write;
    unsigned char *store;size_t store_size;
    uint64_t offsets[64];
} Tx;
static int offline(void *context) {return !((Tx *)context)->online;}
static int read_io(void *context,uint64_t off,void *dst,size_t n) {
    (void)context;
    assert(off<sizeof(disk) && !(off%BS) && n==BS);
    memcpy(dst,&disk[0][0]+off,n);return 1;
}
static int flush(void *context) {
    Tx *t=context;++t->flushes;
    if(t->fail_flush){t->fail_flush=0;return 0;}
    return 1;
}
static int write_io(void *context,uint64_t off,const void *src,size_t n) {
    Tx *t=context;
    assert(n==BS && (off==W_KEEP || off==W_MAP || off==W_ROOT ||
           (t->guarded && off==W_BOOT) ||
           (t->guarded && word(original[BASE],0)==DOS0+5u &&
            (off==(BASE+ROOT_CACHE)*BS || off==(BASE+DIR_CACHE)*BS))));
    if(t->guarded) {
        if(off!=W_BOOT)assert(!memcmp(disk[BASE],"ABRT",4u));
        else if(memcmp(src,"ABRT",4u))t->unmarked_at=t->attempts+1u;
    }
    assert(t->store && t->store_size && t->attempts<64u);
    if(off!=W_ROOT && off!=W_BOOT)assert(word(disk[BASE+ROOT],78u)==0u);
    t->offsets[t->attempts++]=off;
    if(t->attempts==t->fail_at) {
        if(t->fail_mode==1u)return 0;
        if(t->fail_mode==3u) {
            disk[off/BS][123]^=1u;++t->writes;return 0;
        }
    }
    memcpy(disk[off/BS],src,n);++t->writes;
    if(t->stray_write && off==W_KEEP)disk[NEIGHBOR][7]^=1u;
    if(t->attempts==t->fail_at) {
        if(t->fail_mode==2u)return 0;
        if(t->fail_mode==4u)t->fail_flush=1;
    }
    return 1;
}
static int store(void *context,DollyUnformatSelectiveDurability action,const void *p,size_t n) {
    Tx *t=context;
    assert(!t->attempts);
    if(action==DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED) {
        ++t->auth_count;
        return t->allow_auth && t->store_size==n && !memcmp(t->store,p,n);
    }
    assert(action==DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED);
    ++t->persist_count;
    if(!t->allow_store)return 0;
    free(t->store);t->store=malloc(n);assert(t->store);
    memcpy(t->store,p,n);t->store_size=n;
    if(t->corrupt_after_store)disk[NEIGHBOR][7]^=1u;
    if(t->mutate_packet) {
        /* Directly simulate a faulty store that changes its borrowed packet. */
        ((unsigned char *)p)[275]^=1u;
        return 1;
    }
    return !memcmp(t->store,p,n);
}
static int approve_native(void *context,DollyUnformatSelectiveDurability action,const void *p,size_t n) {
    Tx *t=context;
    assert(!t->attempts);
    assert(action==DOLLY_UNFORMAT_SELECTIVE_AUTHORIZE_VOLATILE);
    ++t->auth_count;
    return t->allow_auth && t->store_size==n && !memcmp(t->store,p,n);
}
static void reset(Tx *t,unsigned fail_at,unsigned fail_mode) {
    t->attempts=t->writes=t->flushes=t->persist_count=t->auth_count=0;
    t->fail_at=fail_at;t->fail_mode=fail_mode;t->fail_flush=0;
    t->guarded=0;t->unmarked_at=0;t->stop_at=0;
    t->online=0;t->allow_store=t->allow_auth=1;t->corrupt_after_store=t->mutate_packet=t->stray_write=0;
}
static DollyBlockReadResult read_ref(void *ctx,uint64_t off,void *dst,size_t n) {
    (void)ctx;
    assert(off<=sizeof(ref) && n<=sizeof(ref)-off);
    memcpy(dst,&ref[0][0]+off,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static DollyBlockReadResult read_image(void *ctx,uint64_t off,void *dst,size_t n) {
    (void)ctx;
    assert(off<=sizeof(disk) && n<=sizeof(disk)-off);
    memcpy(dst,&disk[0][0]+off,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static void leave(void *ctx) {(void)ctx;}
static int restart_pick(void *ctx,const DollyVetPartition *choices,unsigned count) {
    (void)ctx;
    for(unsigned i=0;i<count;++i)
        if(choices[i].layout.start==W_BOOT && choices[i].layout.length==sizeof(ref) &&
           choices[i].layout.dos_type==flat.dos_type)return (int)i;
    return -2;
}
static void restart_preview_case(void) {
    memcpy(disk,original,sizeof(disk));
    DollyBlockSource *raw=NULL,*preview=NULL;
    unsigned char bytes[8];
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&raw)==DOLLY_BLOCK_OK);
    DollyUnformatRestartView view={.raw=raw,.start=W_BOOT,.dos_type=flat.dos_type};
    assert(dolly_unformat_restart_open(&view,leave,&preview)==DOLLY_BLOCK_EINVAL && !preview);
    memcpy(disk[BASE],"ABRT",4);
    memcpy(disk[NEIGHBOR],"ABRT",4);
    memcpy(snap,disk,sizeof(disk));
    assert(dolly_unformat_restart_open(&view,leave,&preview)==DOLLY_BLOCK_OK);
    assert(dolly_block_read(preview,W_BOOT-2,bytes,sizeof(bytes)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(bytes+2,original[BASE],4) && !memcmp(bytes+6,disk[BASE]+4,2));
    assert(dolly_block_read(preview,W_BOOT+1,bytes,2).status==DOLLY_BLOCK_OK &&
           !memcmp(bytes,"OS",2));
    assert(dolly_block_read(preview,NEIGHBOR*BS,bytes,4).status==DOLLY_BLOCK_OK &&
           !memcmp(bytes,"ABRT",4));
    /* Actual Unformat scan on the selected PART, without an IFF or reference. */
    const DollyVetHistoryReport result=dolly_undelete_scan_engine(
        &dolly_vet_undelete_audit_services,preview,NULL,restart_pick,NULL,NULL,NULL,1);
    assert(result.complete && result.candidates==2u && result.layout.start==W_BOOT);
    assert(!memcmp(disk,snap,sizeof(disk)));
    /* A broken current root does not authorize rebuilding it. */
    disk[BASE+ROOT][0]^=1u;
    const DollyVetHistoryReport damaged=dolly_undelete_scan_engine(
        &dolly_vet_undelete_audit_services,preview,NULL,restart_pick,NULL,NULL,NULL,1);
    assert(!damaged.complete && !damaged.candidates && !memcmp(disk[BASE],"ABRT",4));
    disk[BASE][0]='X';
    assert(dolly_block_read(preview,W_BOOT,bytes,4).status==DOLLY_BLOCK_EIO);
    dolly_block_close(preview);dolly_block_close(raw);
    memcpy(disk,original,sizeof(disk));
}
static int stop(void *ctx,DollyVetStage stage,uint64_t n) {
    (void)ctx;(void)stage;(void)n;return 0;
}
static DollyVetSectorResult run_id(Tx *tx,DollyBlockSource *r,const unsigned char id[32],
    const unsigned char *p,size_t n,int undo,const DollyVetHooks *hooks) {
    const DollyVetSectorIO io={tx,offline,flush,read_io,write_io};
    return dolly_unformat_selective_execute(&io,sizeof(disk),id,r,&flat,p,n,undo,store,tx,hooks);
}
static DollyVetSectorResult run(Tx *tx,DollyBlockSource *r,const unsigned char *p,size_t n,int undo) {
    return run_id(tx,r,media,p,n,undo,NULL);
}
static void expected_recovered(void) {
    memcpy(recovered,original,sizeof(recovered));
    assert(j.plan.count==3u && j.plan.files==1u && j.plan.directories==1u);
    const uint64_t expected[]={W_KEEP,W_MAP,W_ROOT};
    for(unsigned i=0;i<j.plan.count;++i) {
        const DollyVetRootChecksumPlan *p=j.plan.patch+i;
        assert(p->offset==expected[i] && !memcmp(p->before,recovered[p->offset/BS],BS));
        memcpy(recovered[p->offset/BS],p->after,BS);
    }
}
static int stop_after(void *ctx,DollyVetStage stage,uint64_t n) {
    (void)stage;(void)n;
    const Tx *t=ctx;return t->attempts<t->stop_at;
}
/* Readback and the transport ACK both see volatile bytes. Only the
 * explicit media barrier copies them to the independent cold image. */
static unsigned char media_bytes[DISK][BS];
static unsigned sync_at,sync_calls;
static DollyUnformatSyncResult media_sync(void *context) {
    (void)context;
    if(++sync_calls==sync_at)return DOLLY_UNFORMAT_SYNC_ACK_ONLY;
    memcpy(media_bytes,disk,sizeof(disk));
    return DOLLY_UNFORMAT_SYNC_MEDIA_SYNCED;
}

static void persistence_cases(Tx *tx,DollyBlockSource *r,const unsigned char *packet,size_t n) {
    const DollyUnformatResumeIff view={j.target.start,j.target.length,DOS1,DOLLY_UNFORMAT_RESUME_DUF1,
        original[BASE],original[BASE],packet,n};
    const size_t len=dolly_unformat_resume_iff_size(&view);
    unsigned char *iff=malloc(len);
    assert(len && iff && dolly_unformat_resume_iff_encode(&view,iff,len));
    const DollyVetSectorIO transport={tx,offline,flush,read_io,write_io};
    const unsigned writes=j.plan.count+3u;
    /* Every explicit barrier, including the admission barrier, must stop
     * an ACK-only backend. Run cold Resume after each admissible prefix. */
    for(unsigned fail=0;fail<=writes+1u;++fail) {
        memcpy(disk,original,sizeof(disk));
        memcpy(media_bytes,original,sizeof(disk));
        reset(tx,0u,0u);tx->guarded=1;
        sync_calls=0;sync_at=fail;
        DollyUnformatPersistence state;
        DollyVetSectorIO io;
        assert(!dolly_unformat_persistence_bind(&state,&transport,NULL,&io) && !io.write);
        const int admitted=dolly_unformat_persistence_bind(&state,&transport,media_sync,&io);
        int offer=0;
        if(fail==1u) {
            assert(!admitted && !io.write && !tx->attempts);
            continue;
        }
        assert(admitted);
        const DollyVetSectorResult applied=dolly_unformat_selective_execute_guarded(&io,sizeof(disk),
            media,r,&flat,iff,len,DOLLY_UNFORMAT_SELECTIVE_APPLY,store,tx,NULL,&offer);
        assert(!offer);
        if(!fail) {
            assert(applied==DOLLY_VET_SECTOR_VERIFIED && tx->attempts==writes &&
                   !memcmp(disk,recovered,sizeof(disk)) && sync_calls==writes+1u);
            /* Only the final DosType may still be cached. */
            assert(!memcmp(media_bytes[BASE],"ABRT",4u));
            memcpy(media_bytes[BASE],recovered[BASE],4u);
            assert(!memcmp(media_bytes,recovered,sizeof(disk)));
            continue;
        }
        if(fail==2u) {
            assert(applied==DOLLY_VET_SECTOR_REFUSED && !tx->attempts && !io.idle(io.context));
            continue;
        }
        assert(applied==DOLLY_VET_SECTOR_UNCERTAIN && tx->attempts==fail-2u &&
               !io.idle(io.context) && !io.flush(io.context));
        assert(!memcmp(media_bytes,original,BASE*BS) &&
               !memcmp(media_bytes[NEIGHBOR],original[NEIGHBOR],NB*BS));
        /* Drop the volatile cache. Until the ABRT write itself is durable
         * a cold boot can only see the entire unchanged original. */
        memcpy(disk,media_bytes,sizeof(disk));
        if(fail==3u) {
            assert(!memcmp(disk,original,sizeof(disk)));
            continue;
        }
        assert(!memcmp(disk[BASE],"ABRT",4u));
        reset(tx,0u,0u);tx->guarded=1;sync_at=0;sync_calls=0;
        assert(dolly_unformat_persistence_bind(&state,&transport,media_sync,&io));
        assert(dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,iff,len,
                   DOLLY_UNFORMAT_SELECTIVE_RESUME,store,tx,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!offer && !memcmp(disk,recovered,sizeof(disk)) &&
               !memcmp(media_bytes[BASE],"ABRT",4u));
        memcpy(media_bytes[BASE],recovered[BASE],4u);
        assert(!memcmp(media_bytes,recovered,sizeof(disk)));
    }
    free(iff);
}

static void guarded_cases(Tx *tx,DollyBlockSource *r,const unsigned char *packet,size_t n) {
    const DollyVetSectorIO io={tx,offline,flush,read_io,write_io};
    const DollyVetHooks h={tx,stop_after,NULL};
    const DollyUnformatResumeIff v={j.target.start,j.target.length,j.target.dos_type,DOLLY_UNFORMAT_RESUME_DUF1,
        original[BASE],original[BASE],packet,n};
    const size_t len=dolly_unformat_resume_iff_size(&v);
    unsigned char *iff=malloc(len),*other=malloc(len);
    assert(len && iff && other && dolly_unformat_resume_iff_encode(&v,iff,len));
    DollyBlockSource *image=NULL;
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&image)==DOLLY_BLOCK_OK);
    int offer=-1;
    #define APPLY DOLLY_UNFORMAT_SELECTIVE_APPLY
    #define RESUME DOLLY_UNFORMAT_SELECTIVE_RESUME
    #define UNDO DOLLY_UNFORMAT_SELECTIVE_UNDO
    #define RUN(mode,hooks,b) dolly_unformat_selective_execute_guarded(&io,sizeof(disk),media,r,&flat,b,len,mode,store,tx,hooks,&offer)
    #define INSPECT(hooks,b) dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,b,len,store,tx,hooks)
    const unsigned last=j.plan.count+2u;  /* After valid root; before ABRT is removed. */
    memcpy(disk,original,sizeof(disk));
    reset(tx,0u,0u);tx->guarded=1;
    assert(RUN(APPLY,&h,iff)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx->attempts);
    assert(!memcmp(disk,original,sizeof(disk)));
    assert(INSPECT(NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);

    /* A valid IFF can still claim the wrong boot type for its inner plan. */
    unsigned char wrong_boot[BS];
    memcpy(wrong_boot,original[BASE],BS);
    const uint32_t wrong_type=flat.dos_type==DOS0?DOS1:DOS0;
    put(wrong_boot,0,wrong_type);
    const DollyUnformatResumeIff wrong={j.target.start,j.target.length,wrong_type,
        DOLLY_UNFORMAT_RESUME_DUF1,wrong_boot,wrong_boot,packet,n};
    assert(dolly_unformat_resume_iff_encode(&wrong,other,len));
    reset(tx,0u,0u);tx->guarded=1;
    assert(RUN(APPLY,NULL,other)==DOLLY_VET_SECTOR_REFUSED &&
           !offer && !tx->attempts && !tx->persist_count && !memcmp(disk,original,sizeof(disk)));
    assert(!dolly_unformat_selective_receipt_matches_partition(other,len,1u,j.target.start,j.target.length));
    /* The reviewed IFF is kept in memory, never persisted before writing.
     * Stop after actual metadata writes, keep ABRT, then resume exactly. */
    free(tx->store);tx->store=malloc(len);assert(tx->store);
    memcpy(tx->store,iff,len);tx->store_size=len;
    reset(tx,0u,0u);tx->guarded=1;tx->allow_auth=0;
    assert(dolly_unformat_selective_apply_native(&io,sizeof(disk),media,r,&flat,iff,len,
               approve_native,tx,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED &&
           !offer && !tx->attempts && !tx->persist_count && tx->auth_count==1u);
    assert(!memcmp(disk,original,sizeof(disk)));
    reset(tx,0u,0u);tx->guarded=1;tx->allow_store=0;tx->stop_at=3;
    assert(dolly_unformat_selective_apply_native(&io,sizeof(disk),media,r,&flat,iff,len,
               approve_native,tx,&h,&offer)==DOLLY_VET_SECTOR_UNCERTAIN &&
           offer && tx->attempts==3 && !tx->persist_count && tx->auth_count==1u);
    assert(tx->offsets[0]==W_BOOT && !memcmp(disk[BASE],"ABRT",4u) &&
           !memcmp(disk[NEIGHBOR],original[NEIGHBOR],NB*BS));
    reset(tx,0u,0u);tx->guarded=1;
    assert(RUN(RESUME,NULL,iff)==DOLLY_VET_SECTOR_VERIFIED && !offer &&
           tx->unmarked_at==tx->attempts && !memcmp(disk,recovered,sizeof(disk)));
    if(flat.dos_type!=DOS1) {
        reset(tx,0u,0u);
        assert(run(tx,r,packet,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);
    }
    for(unsigned t=1;t<=last;++t) {
        for(unsigned direction=0;direction<2u;++direction) {
            memcpy(disk,original,sizeof(disk));
            reset(tx,0u,0u);tx->guarded=1;tx->stop_at=t;
            assert(RUN(APPLY,&h,iff)==DOLLY_VET_SECTOR_UNCERTAIN && offer && tx->attempts==t);
            assert(!memcmp(disk[BASE],"ABRT",4u) && !memcmp(disk[BASE]+4,original[BASE]+4,BS-4));
            assert(!memcmp(disk,original,BASE*BS) && !memcmp(disk[NEIGHBOR],original[NEIGHBOR],NB*BS));
            memcpy(snap,disk,sizeof(disk));
            reset(tx,0u,0u);tx->guarded=1;
            assert(INSPECT(NULL,iff)==DOLLY_VET_SECTOR_VERIFIED && !tx->attempts);
            assert(!tx->persist_count && !tx->flushes && !memcmp(disk,snap,sizeof(disk)));
            disk[NEIGHBOR][7]^=1u;
            assert(INSPECT(NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);
            memcpy(disk,snap,sizeof(disk));
            assert(INSPECT(&h,iff)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);
            memcpy(other,iff,len);
            const uint64_t start=(uint64_t)BASE*BS,extent=j.target.length;
            assert(dolly_unformat_selective_receipt_matches_partition(iff,len,1u,start,extent));
            assert(!dolly_unformat_selective_receipt_matches_partition(iff,len,2u,start,extent));
            assert(!dolly_unformat_selective_receipt_matches_partition(iff,len,1u,start+BS,extent));
            assert(!dolly_unformat_selective_receipt_matches_partition(iff,len,1u,start,extent-BS));
            assert(!dolly_unformat_selective_receipt_matches_partition(iff,len-1u,1u,start,extent));
            assert(dolly_unformat_selective_inspect_image(image,r,iff,len,other,len,NULL)==DOLLY_VET_SECTOR_VERIFIED);
            assert(dolly_unformat_selective_inspect_image(image,r,iff,len,iff,len,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(dolly_unformat_selective_inspect_image(image,r,iff,len,other,len-1u,NULL)==DOLLY_VET_SECTOR_REFUSED);
            ref[KEEP_DATA][0]^=1u;
            assert(dolly_unformat_selective_inspect_image(image,r,iff,len,other,len,NULL)==DOLLY_VET_SECTOR_REFUSED);
            ref[KEEP_DATA][0]^=1u;
            other[len-1u]^=1u;
            assert(dolly_unformat_selective_inspect_image(image,r,iff,len,other,len,NULL)==DOLLY_VET_SECTOR_REFUSED);
            assert(!memcmp(disk,snap,sizeof(disk)));
            assert(INSPECT(NULL,other)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);
            assert(RUN(RESUME,NULL,other)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx->attempts);
            disk[BASE][17]^=1u;
            assert(INSPECT(NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);
            assert(RUN(RESUME,NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx->attempts);
            memcpy(disk,snap,sizeof(disk));
            tx->allow_auth=0;
            assert(INSPECT(NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !tx->attempts);
            assert(!memcmp(disk,snap,sizeof(disk)));
            assert(RUN(RESUME,NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx->attempts);
            tx->allow_auth=1;
            memcpy(other,iff,len);
            const DollyUnformatSelectiveMode copy_mode=direction?UNDO:RESUME;
            other[len-1u]^=1u;
            assert(dolly_unformat_selective_restore_staged_image(&io,sizeof(disk),r,iff,len,other,len,copy_mode,NULL)
                   ==DOLLY_VET_SECTOR_REFUSED && !tx->attempts && !memcmp(disk,snap,sizeof(disk)));
            other[len-1u]^=1u;
            assert(dolly_unformat_selective_restore_staged_image(&io,sizeof(disk),r,iff,len,other,len,APPLY,NULL)
                   ==DOLLY_VET_SECTOR_REFUSED && !tx->attempts && !memcmp(disk,snap,sizeof(disk)));
            assert(dolly_unformat_selective_restore_staged_image(&io,sizeof(disk),r,iff,len,other,len,copy_mode,NULL)
                   ==DOLLY_VET_SECTOR_VERIFIED && tx->attempts && !memcmp(disk,direction?original:recovered,sizeof(disk)));
            memcpy(disk,snap,sizeof(disk));
            reset(tx,0u,0u);tx->guarded=1;
            assert(RUN(direction?UNDO:RESUME,NULL,iff)==DOLLY_VET_SECTOR_VERIFIED && !offer);
            assert(tx->unmarked_at==tx->attempts && tx->attempts);
            assert(!memcmp(disk,direction?original:recovered,sizeof(disk)));
        }
    }
    for(unsigned mode=1;mode<=4u;++mode)for(unsigned t=1;t<=last+1u;++t) {
        memcpy(disk,original,sizeof(disk));
        reset(tx,t,mode);tx->guarded=1;
        assert(RUN(APPLY,NULL,iff)==(t==last+1u && mode==4u?
                   DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN) &&
               !offer && tx->attempts==t);
        if(t==1u && mode==1u)assert(!memcmp(disk,original,sizeof(disk)));
        else if(t==last+1u && (mode==2u || mode==4u))
            assert(!memcmp(disk,recovered,sizeof(disk)));
        else if(mode!=3u)assert(!memcmp(disk[BASE],"ABRT",4u));
        reset(tx,0u,0u);tx->guarded=1;
        const int still_guarded=!(t==1u && mode==1u) &&
                                  !(t==last+1u && (mode==2u || mode==4u));
        if(still_guarded && mode!=3u) {
            assert(RUN(UNDO,NULL,iff)==DOLLY_VET_SECTOR_VERIFIED && !offer);
            assert(!memcmp(disk,original,sizeof(disk)));
        } else {
            assert(RUN(UNDO,NULL,iff)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx->attempts);
        }
    }
    dolly_block_close(image);free(other);free(iff);
}

/* Exercise the staged Apply entry point from the same exact paths the UI
 * reviews, not from a fixture-only encoder. */
static void staged_apply_cases(DollyBlockSource *r) {
    memcpy(disk,original,sizeof(disk));
    DollyBlockSource *image=NULL;
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&image)==DOLLY_BLOCK_OK);
    Tx tx={0};reset(&tx,0,0); tx.guarded=1;
    const DollyVetSectorIO io={&tx,offline,flush,read_io,write_io};
    const DollyVetHooks h={&tx,stop_after,NULL};
    const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]};
    const char *path[]={"DIR/AN"},*wrong_path[]={"DIR/BA"};
    DollyVetLayout wrong=j.target;wrong.start+=BS;
    void *packet=NULL;
    size_t n=0;
    assert(dolly_unformat_selective_review_image(image,media,1,&j.target,r,&keep,wrong_path,1,
           NULL,&packet,&n)==DOLLY_UNFORMAT_FFS_REFUSED && !packet && !n);
    assert(dolly_unformat_selective_review_image(image,media,1,&wrong,r,&keep,path,1,
           NULL,&packet,&n)==DOLLY_UNFORMAT_FFS_REFUSED && !packet && !n);
    assert(dolly_unformat_selective_review_image(image,media,1,&j.target,r,&keep,path,1,
           &h,&packet,&n)==DOLLY_UNFORMAT_FFS_STOPPED && !packet && !n);
    assert(dolly_unformat_selective_review_image(image,media,1,&j.target,r,&keep,path,1,
           NULL,&packet,&n)==DOLLY_UNFORMAT_FFS_READY && packet && n);
    assert(!memcmp(disk,original,sizeof(disk)));
    #define STAGE(id,layout,hooks) dolly_unformat_selective_apply_staged_image( \
        &io,sizeof(disk),id,r,layout,packet,n,store,&tx,hooks,&offer)
    int offer=-1;
    unsigned char bad_id[32]={1};
    assert(STAGE(bad_id,&j.target,NULL)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx.attempts);
    assert(STAGE(media,&wrong,NULL)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx.attempts);
    tx.allow_store=0;
    assert(STAGE(media,&j.target,NULL)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx.attempts);
    tx.allow_store=1;
    disk[NEIGHBOR][7]^=1u;
    assert(STAGE(media,&j.target,NULL)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx.attempts);
    disk[NEIGHBOR][7]^=1u;
    assert(!memcmp(disk,original,sizeof(disk)));
    tx.stop_at=1;
    assert(STAGE(media,&j.target,&h)==DOLLY_VET_SECTOR_UNCERTAIN && offer && tx.attempts==1u);
    assert(!memcmp(disk[BASE],"ABRT",4u) && !memcmp(disk[BASE]+4,original[BASE]+4,BS-4));
    assert(!memcmp(disk,original,BASE*BS));
    assert(!memcmp(disk[BASE+1],original[BASE+1],(DISK-BASE-1)*BS));
    reset(&tx,0,0);tx.guarded=1;
    assert(dolly_unformat_selective_restore_staged_image(&io,sizeof(disk),r,packet,n,tx.store,
           tx.store_size,DOLLY_UNFORMAT_SELECTIVE_RESUME,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!memcmp(disk,recovered,sizeof(disk)));
    memcpy(disk,original,sizeof(disk));
    reset(&tx,0,0);tx.guarded=1;
    assert(STAGE(media,&j.target,NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer);
    assert(!memcmp(disk,recovered,sizeof(disk)));
    #undef STAGE
    dolly_block_close(image);free(tx.store);free(packet);
}

static void restart_native_case(DollyBlockSource *r) {
    memcpy(disk,original,sizeof(disk));
    DollyBlockSource *raw=NULL,*preview=NULL;
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&raw)==DOLLY_BLOCK_OK);
    memcpy(disk[BASE],"ABRT",4);
    DollyUnformatRestartView view={.raw=raw,.start=W_BOOT,.dos_type=flat.dos_type};
    assert(dolly_unformat_restart_open(&view,leave,&preview)==DOLLY_BLOCK_OK);
    const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]};
    const char *path[]={"DIR/AN"};
    void *packet=NULL;
    size_t n=0;
    assert(dolly_unformat_selective_review_image(preview,media,1,&j.target,r,&keep,path,1,
           NULL,&packet,&n)==DOLLY_UNFORMAT_FFS_READY && packet && n);
    dolly_block_close(preview);dolly_block_close(raw);
    assert(!memcmp(disk[BASE],"ABRT",4));
    assert(!memcmp(disk,original,W_BOOT));
    assert(!memcmp(disk[BASE]+4,original[BASE]+4,sizeof(disk)-W_BOOT-4u));

    Tx tx={.store=malloc(n),.store_size=n};assert(tx.store);
    memcpy(tx.store,packet,n);
    const DollyVetSectorIO io={&tx,offline,flush,read_io,write_io};
    const DollyVetHooks h={&tx,stop_after,NULL};
    int offer=-1;
    #define RESTART(hooks) dolly_unformat_selective_restart_native( \
        &io,sizeof(disk),media,r,&flat,packet,n,approve_native,&tx,hooks,&offer,0)
    reset(&tx,0,0);tx.guarded=1;tx.allow_auth=0;
    assert(RESTART(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
    reset(&tx,0,0);tx.guarded=1;disk[BASE+KEEP_DATA][4]^=1u;
    assert(RESTART(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
    disk[BASE+KEEP_DATA][4]^=1u;
    memcpy(disk[BASE],original[BASE],4);
    assert(RESTART(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
    memcpy(disk[BASE],"ABRT",4);

    for(unsigned cut=1u;cut<=j.plan.count;++cut) {
        memcpy(disk,original,sizeof(disk));memcpy(disk[BASE],"ABRT",4);
        reset(&tx,0,0);tx.guarded=1;tx.stop_at=cut;
        assert(RESTART(&h)==DOLLY_VET_SECTOR_UNCERTAIN && offer && tx.attempts==cut &&
               tx.offsets[0]==W_ROOT && !memcmp(disk[BASE],"ABRT",4));
        memcpy(snap,disk,sizeof(snap));
        const DollyUnformatFfsSelectedHeader other={OTHER,ref[OTHER]};
        const char *other_path[]={"DIR/BA"};
        assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&raw)==DOLLY_BLOCK_OK);
        void *fresh=NULL;size_t len=0;
        if(cut>1u)
            assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&other,other_path,1,
                NULL,&fresh,&len,0)==DOLLY_UNFORMAT_FFS_REFUSED && !fresh && !len);
        /* Even a checksum-valid header or bitmap with unexplained changes
         * must fail the raw prefix proof; the hypothetical view is not evidence. */
        disk[BASE+KEEP][400]^=1u;check(disk[BASE+KEEP],5u,128u);
        assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&keep,path,1,
            NULL,&fresh,&len,0)==DOLLY_UNFORMAT_FFS_REFUSED && !fresh && !len);
        memcpy(disk[BASE+KEEP],snap[BASE+KEEP],BS);
        claim(disk[BASE+MAP],100u);
        assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&keep,path,1,
            NULL,&fresh,&len,0)==DOLLY_UNFORMAT_FFS_REFUSED && !fresh && !len);
        memcpy(disk[BASE+MAP],snap[BASE+MAP],BS);
        disk[BASE+KEEP_DATA][4]^=1u;
        assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&keep,path,1,
            NULL,&fresh,&len,0)==DOLLY_UNFORMAT_FFS_REFUSED && !fresh && !len);
        disk[BASE+KEEP_DATA][4]^=1u;
        assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&keep,path,1,
            NULL,&fresh,&len,0)==DOLLY_UNFORMAT_FFS_READY && len==n && !memcmp(fresh,packet,n));
        assert(!memcmp(disk,snap,sizeof(disk)));
        dolly_block_close(raw);
        reset(&tx,0,0);tx.guarded=1;
        assert(dolly_unformat_selective_restart_native(&io,sizeof(disk),media,r,&flat,fresh,len,
             approve_native,&tx,NULL,&offer,0)==DOLLY_VET_SECTOR_VERIFIED && !offer &&
             tx.attempts==j.plan.count+2u-cut && tx.unmarked_at==tx.attempts);
        assert(!memcmp(disk,recovered,sizeof(disk)));
        free(fresh);
    }
    memcpy(disk,original,sizeof(disk));memcpy(disk[BASE],"ABRT",4);
    reset(&tx,0,0);tx.guarded=1;
    assert(RESTART(NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer && !tx.persist_count &&
           tx.auth_count==1u && tx.offsets[0]==W_ROOT && tx.unmarked_at==tx.attempts &&
           !memcmp(disk,recovered,sizeof(disk)));
    /* The completed root with ABRT is a separate, one-sector admission. */
    memcpy(disk[BASE],"ABRT",4);
    memcpy(snap,disk,sizeof(snap));
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&raw)==DOLLY_BLOCK_OK);
    void *terminal=NULL;size_t len=0;
    const DollyUnformatFfsSelectedHeader other={OTHER,ref[OTHER]};
    const char *other_path[]={"DIR/BA"};
    assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&other,other_path,1,
        NULL,&terminal,&len,1)==DOLLY_UNFORMAT_FFS_REFUSED && !terminal && !len);
    claim(disk[BASE+MAP],100u);
    assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&keep,path,1,
        NULL,&terminal,&len,1)==DOLLY_UNFORMAT_FFS_REFUSED && !terminal && !len);
    memcpy(disk[BASE+MAP],snap[BASE+MAP],BS);
    assert(dolly_unformat_selective_review_restart(raw,media,1,&j.target,r,&keep,path,1,
        NULL,&terminal,&len,1)==DOLLY_UNFORMAT_FFS_READY && len==n && !memcmp(terminal,packet,n));
    assert(!memcmp(disk,snap,sizeof(disk)));
    #define FINISH(hooks) dolly_unformat_selective_restart_native( \
        &io,sizeof(disk),media,r,&flat,terminal,len,approve_native,&tx,hooks,&offer,1)
    reset(&tx,0,0);tx.guarded=1;
    assert(RESTART(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    memcpy(disk[BASE+ROOT],original[BASE+ROOT],BS);
    put(disk[BASE+ROOT],78u,0);check(disk[BASE+ROOT],5u,128u);
    assert(FINISH(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    memcpy(disk[BASE+ROOT],snap[BASE+ROOT],BS);
    const DollyVetHooks cancel={NULL,stop,NULL};
    assert(FINISH(&cancel)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !memcmp(disk,snap,sizeof(disk)));
    reset(&tx,0,0);tx.guarded=1;
    assert(FINISH(NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer && !tx.persist_count &&
        tx.auth_count==1u && tx.attempts==1u && tx.offsets[0]==W_BOOT && tx.unmarked_at==1u &&
        !memcmp(disk,recovered,sizeof(disk)));
    #undef FINISH
    dolly_block_close(raw);free(terminal);
    #undef RESTART
    free(tx.store);free(packet);
}

/* An ABRT-only disk state cannot tell which file selection was approved
 * before the stop. Two legitimately generated, distinct IFFs both pass
 * the structural, reference and on-disk checks for that exact state. */
static void single_iff_provenance_case(DollyBlockSource *r) {
    memcpy(disk,original,sizeof(disk));
    DollyBlockSource *image=NULL;
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&image)==DOLLY_BLOCK_OK);
    Tx tx={0};reset(&tx,0,0);tx.guarded=1;tx.stop_at=1;
    const DollyVetSectorIO io={&tx,offline,flush,read_io,write_io};
    const DollyVetHooks h={&tx,stop_after,NULL};
    const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]},other={OTHER,ref[OTHER]};
    const char *path_a[]={"DIR/AN"},*path_b[]={"DIR/BA"};
    void *a=NULL,*b=NULL;
    size_t an=0,bn=0;
    assert(dolly_unformat_selective_review_image(image,media,1,&j.target,r,&keep,path_a,1,
           NULL,&a,&an)==DOLLY_UNFORMAT_FFS_READY);
    assert(dolly_unformat_selective_review_image(image,media,1,&j.target,r,&other,path_b,1,
           NULL,&b,&bn)==DOLLY_UNFORMAT_FFS_READY);
    assert(an!=bn || memcmp(a,b,an));
    char proof[DOLLY_UNFORMAT_APPROVAL_BYTES];
    assert(dolly_unformat_resume_approval_encode(a,an,proof));
    assert(dolly_unformat_resume_approval_matches(a,an,proof,sizeof(proof)));
    assert(!dolly_unformat_resume_approval_matches(b,bn,proof,sizeof(proof)));
    int offer=-1;
    assert(dolly_unformat_selective_apply_staged_image(&io,sizeof(disk),media,r,&j.target,a,an,
           store,&tx,&h,&offer)==DOLLY_VET_SECTOR_UNCERTAIN && offer && tx.attempts==1u);
    memcpy(snap,original,sizeof(snap));
    memcpy(snap[BASE],"ABRT",4);
    assert(!memcmp(snap,disk,sizeof(disk)));
    reset(&tx,0,0);tx.guarded=1;
    assert(dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,a,an,
           store,&tx,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,b,bn,
           store,&tx,NULL)==DOLLY_VET_SECTOR_REFUSED);
    assert(!tx.attempts && !memcmp(snap,disk,sizeof(disk)));
    free(tx.store);tx.store=malloc(bn);assert(tx.store);
    memcpy(tx.store,b,bn);tx.store_size=bn;
    /* Model accepting the displayed IFF as its own proof. Read-only proof of
     * the alternative succeeds even though only A was actually started. */
    assert(dolly_unformat_selective_verify_restore(&io,sizeof(disk),media,r,&flat,b,bn,
           store,&tx,NULL)==DOLLY_VET_SECTOR_VERIFIED);
    assert(!tx.attempts && !memcmp(snap,disk,sizeof(disk)));
    free(tx.store);free(a);free(b);dolly_block_close(image);
}

#ifdef DOLLY_TEST_MAINTENANCE_POSIX
#include "maintenance_selective_adapter.inc"
#include "unformat_fsync_checkpoint.inc"
#endif

static void guarded_variant_cases(DollyBlockSource *r,uint32_t type) {
    if(type&1u)fixture();else ofs_fixture();
    flat.dos_type=type;
    put(ref[0],0,type);put(disk[BASE],0,type);
    put(disk[1],48,type);check(disk[1],2,64);
    memcpy(original,disk,sizeof(original));
    Tx tx={0};reset(&tx,0,0);
    const DollyVetSectorIO io={&tx,offline,flush,read_io,write_io};
    const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]};
    assert(dolly_unformat_selective_prepare(&io,sizeof(disk),media,1,r,&flat,&keep,1,NULL,&j)
           ==DOLLY_UNFORMAT_FFS_READY);
    expected_recovered();
    const size_t n=dolly_unformat_selective_journal_size(&j);
    unsigned char *packet=malloc(n);
    assert(packet && n && dolly_unformat_selective_journal_encode(&j,packet,n));
    guarded_cases(&tx,r,packet,n);
    assert(!memcmp(disk[BASE]+4,original[BASE]+4,BS-4));
    assert(!memcmp(disk,original,BASE*BS));
    assert(!memcmp(disk[NEIGHBOR],original[NEIGHBOR],NB*BS));
    assert(recovered[BASE+KEEP_DATA][type&1u?0u:24u]==KEEP_DATA);
    staged_apply_cases(r);
    restart_preview_case();
    restart_native_case(r);
    free(tx.store);free(packet);
}

/* A stock-layout empty scaffold with retained directory records. The
 * selected header is made empty below; the cache already describes that
 * version, while the other record still belongs to the omitted file. */
static void local_cache_page(unsigned char *p,unsigned block,unsigned owner) {
    put(p,0u,33u);put(p,1u,block);put(p,2u,owner);
    check(p,5u,128u);
}
static void local_cached_fixture(void) {
    unsigned char *r=disk[BASE+ROOT],*d=disk[BASE+DIR];
    put(r,126u,ROOT_CACHE);check(r,5u,128u);
    put(d,126u,DIR_CACHE);check(d,5u,128u);
    local_cache_page(disk[BASE+ROOT_CACHE],ROOT_CACHE,ROOT);
    unsigned char *page=disk[BASE+DIR_CACHE];
    local_cache_page(page,DIR_CACHE,DIR);
    put(page,3u,2u);
    for(unsigned i=0;i<2u;++i) {
        unsigned char *record=page+24u+28u*i;
        const unsigned block=i?OTHER:KEEP;
        put(record,0u,block);put(record,1u,i?1u:0u);
        record[22u]=253u;
        memcpy(record+23u,disk[BASE+block]+432u,3u);
    }
    check(page,5u,128u);
    claim(disk[BASE+MAP],ROOT_CACHE);
}
static void local_long_fixture(void) {
    const unsigned blocks[]={DIR,KEEP,OTHER};
    for(unsigned i=0;i<3u;++i) {
        unsigned char *p=disk[BASE+blocks[i]];
        const unsigned n=p[432u];
        memcpy(p+328u,p+432u,1u+n);
        p[329u+n]=0u;
        memset(p+432u,0,8u);
        check(p,5u,128u);
    }
    unsigned char *p=disk[BASE+KEEP_COMMENT];
    put(p,0u,64u);put(p,1u,KEEP_COMMENT);put(p,2u,KEEP);
    p[24u]=79u;memset(p+25u,'C',79u);check(p,5u,128u);
    put(disk[BASE+KEEP],110u,KEEP_COMMENT);check(disk[BASE+KEEP],5u,128u);
}

static void local_selective_cases(uint32_t type,int mixed,int root_file,unsigned drawer_tails) {
    enum { CHAIN_EXTRA=71 };
    const int ffs=(type&1u)!=0;
    assert(!mixed || type==DOS0 || (root_file && type==DOS0+2u) || drawer_tails);
    assert(drawer_tails<=2u && (!drawer_tails || (ffs && mixed && !root_file && type<=DOS0+3u)));
    if(ffs)fixture();else ofs_fixture();
    if(mixed) {
        unsigned char *h=disk[BASE+OTHER];
        put(h,2u,0u);put(h,4u,0u);put(h,77u,0u);put(h,81u,0u);check(h,5u,128u);
    }
    put(disk[BASE],0,type);
    put(disk[1],48,type);check(disk[1],2,64);
    if(type==DOS0+5u)local_cached_fixture();
    if(type==DOS0+7u)local_long_fixture();
    if(root_file) {
        assert(!ffs && (type==DOS0 || type==DOS0+2u));
        unsigned char *h=disk[BASE+KEEP],*drawer=disk[BASE+DIR];
        put(h,125u,ROOT);put(h,124u,mixed?OTHER:0u);check(h,5u,128u);
        put(drawer,hash("AN"),mixed?0u:OTHER);check(drawer,5u,128u);
        if(mixed) {
            unsigned char *empty=disk[BASE+OTHER];
            put(empty,125u,ROOT);check(empty,5u,128u);
        }
    }
    if(drawer_tails) {
        unsigned char *dir=disk[BASE+DIR],*keep=disk[BASE+KEEP],*tail=disk[BASE+OTHER];
        memcpy(dir+432u,"\002AN",3u);
        put(dir,124u,OTHER);check(dir,5u,128u);
        put(keep,124u,0u);check(keep,5u,128u);
        put(tail,125u,ROOT);check(tail,5u,128u);
        if(drawer_tails==2u) {
            unsigned char *extra=disk[BASE+CHAIN_EXTRA];
            memcpy(extra,tail,BS);put(extra,1u,CHAIN_EXTRA);
            memcpy(extra+432u,"\002FU",3u);check(extra,5u,128u);
            put(tail,124u,CHAIN_EXTRA);check(tail,5u,128u);
        }
    }
    memcpy(original,disk,sizeof(original));
    Tx tx={0};reset(&tx,0,0);tx.guarded=1;
    const DollyVetSectorIO io={&tx,offline,flush,read_io,write_io};
    const DollyVetLayout target={BASE*BS,NB*BS,BS,2,type};
    DollyBlockSource *image=NULL;
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&image)==DOLLY_BLOCK_OK);
    unsigned char hdr[BS];
    memcpy(hdr,disk[BASE+KEEP],BS);
    const DollyUnformatFfsSelectedHeader keep[]={{KEEP,hdr},{OTHER,disk[BASE+OTHER]},
                                                {CHAIN_EXTRA,disk[BASE+CHAIN_EXTRA]}};
    const char *path[]={root_file?"AN":drawer_tails?"AN/AN":"DIR/AN",
                        root_file || drawer_tails?"BA":"DIR/BA","FU"};
    const unsigned selected=drawer_tails==2u?3u:mixed?2u:1u;
    void *iff=NULL;
    size_t bytes=0;
    if(ffs) {
        assert(dolly_unformat_ofs_local_review_image(image,media,1,&target,keep,path,selected,
               NULL,&iff,&bytes)==DOLLY_UNFORMAT_FFS_REFUSED && !iff && !bytes);
        put(hdr,2u,0u);put(hdr,4u,0u);put(hdr,77u,0u);put(hdr,81u,0u);check(hdr,5u,128u);
        memcpy(disk[BASE+KEEP],hdr,BS);
        memcpy(original,disk,sizeof(original));
    }
    assert(dolly_unformat_ofs_local_review_image(image,media,1,&target,keep,path,selected,
           NULL,&iff,&bytes)==DOLLY_UNFORMAT_FFS_READY && !memcmp(disk,original,sizeof(disk)));
    dolly_block_close(image);
    DollyUnformatResumeIff parsed;
    assert(dolly_unformat_resume_iff_decode(iff,bytes,&parsed) &&
           parsed.engine==DOLLY_UNFORMAT_RESUME_OFS_LOCAL &&
           dolly_unformat_selective_journal_decode(parsed.payload,parsed.payload_size,&j));
    assert(dolly_unformat_selective_receipt_matches_partition(iff,bytes,1u,target.start,target.length));
    assert(!dolly_unformat_selective_receipt_matches_partition(iff,bytes,2u,target.start,target.length));
    assert(!dolly_unformat_selective_receipt_matches_partition(iff,bytes,1u,target.start+BS,target.length));
    const unsigned writes=(mixed || root_file)?5u:type==DOS0+5u?8u:6u;
    if(root_file) {
        assert(j.plan.count==2u && j.plan.files==selected && !j.plan.directories);
        assert(j.plan.patch[0].offset==W_MAP && j.plan.patch[1].offset==W_ROOT);
        memcpy(recovered,original,sizeof(recovered));
        unsigned char *map=recovered[BASE+MAP],*root=recovered[BASE+ROOT];
        claim(map,KEEP);claim(map,KEEP_DATA);
        if(mixed)claim(map,OTHER);
        check(map,0u,128u);
        put(root,hash("AN"),KEEP);check(root,5u,128u);
        assert(!memcmp(map,j.plan.patch[0].after,BS) && !memcmp(root,j.plan.patch[1].after,BS));
    } else if(mixed) {
        assert(j.plan.count==2u && j.plan.files==selected && j.plan.directories==1u);
        assert(j.plan.patch[0].offset==W_MAP && j.plan.patch[1].offset==W_ROOT);
        memcpy(recovered,original,sizeof(recovered));
        unsigned char *map=recovered[BASE+MAP],*root=recovered[BASE+ROOT];
        claim(map,DIR);claim(map,KEEP);claim(map,OTHER);
        if(drawer_tails==2u)claim(map,CHAIN_EXTRA);
        if(!drawer_tails)claim(map,KEEP_DATA);
        check(map,0u,128u);
        put(root,hash(drawer_tails?"AN":"DIR"),DIR);check(root,5u,128u);
        assert(!memcmp(map,j.plan.patch[0].after,BS) && !memcmp(root,j.plan.patch[1].after,BS));
    } else if(type==DOS0+5u) {
        const unsigned blocks[]={KEEP,ROOT_CACHE,DIR_CACHE,MAP,ROOT};
        assert(j.plan.count==5u && j.plan.files==1u && j.plan.directories==1u);
        memcpy(recovered,original,sizeof(recovered));
        for(unsigned i=0;i<j.plan.count;++i) {
            const DollyVetRootChecksumPlan *p=j.plan.patch+i;
            const unsigned at=BASE+blocks[i];
            assert(p->offset==at*BS && !memcmp(recovered[at],p->before,BS));
            memcpy(recovered[at],p->after,BS);
        }
        assert(word(recovered[BASE+ROOT_CACHE],3u)==1u &&
               word(recovered[BASE+ROOT_CACHE]+24u,0u)==DIR);
        const unsigned char *page=recovered[BASE+DIR_CACHE];
        assert(word(page,3u)==1u && word(page+24u,0u)==KEEP && !word(page+24u,1u));
        for(unsigned i=52u;i<BS;++i)assert(!page[i]);
    } else expected_recovered();
    if(type==DOS0+7u) {
        assert(word(recovered[BASE+KEEP],110u)==KEEP_COMMENT);
        assert(!memcmp(recovered[BASE+KEEP_COMMENT],original[BASE+KEEP_COMMENT],BS));
    }
    if(ffs) {
        unsigned char map[BS];
        memcpy(map,original[BASE+MAP],BS);
        claim(map,DIR);claim(map,KEEP);
        if(drawer_tails)claim(map,OTHER);
        if(drawer_tails==2u)claim(map,CHAIN_EXTRA);
        if(type==DOS0+5u)claim(map,DIR_CACHE);
        if(type==DOS0+7u)claim(map,KEEP_COMMENT);
        check(map,0u,128u);
        assert(!memcmp(map,recovered[BASE+MAP],BS));
    }
    tx.store=malloc(bytes);assert(tx.store);
    tx.store_size=bytes;
    memcpy(tx.store,iff,bytes);
    int offer=-1;
    const DollyVetHooks stop_hooks={&tx,stop_after,NULL};
    #define LOCAL(mode,approve,hooks) dolly_unformat_ofs_local_execute(&io,sizeof(disk), \
        media,iff,bytes,DOLLY_UNFORMAT_SELECTIVE_##mode,approve,&tx,hooks,&offer)
    tx.allow_auth=0;
    assert(LOCAL(APPLY,approve_native,NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
    tx.allow_auth=1;
    /* Even an authenticated, structurally correct receipt must describe
     * the same selection when rebuilt from the guarded original view. */
    unsigned char *payload=malloc(parsed.payload_size),*altered=malloc(bytes);
    assert(payload && altered);
    j.selected[0]=mixed?KEEP_DATA:OTHER;
    assert(dolly_unformat_selective_journal_encode(&j,payload,parsed.payload_size));
    j.selected[0]=KEEP;
    DollyUnformatResumeIff false_view=parsed;
    false_view.payload=payload;
    assert(dolly_unformat_resume_iff_encode(&false_view,altered,bytes));
    memcpy(tx.store,altered,bytes);
    assert(dolly_unformat_ofs_local_execute(&io,sizeof(disk),media,altered,bytes,
           DOLLY_UNFORMAT_SELECTIVE_APPLY,approve_native,&tx,NULL,&offer)
           ==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
    free(altered);free(payload);
    memcpy(tx.store,iff,bytes);
    assert(LOCAL(APPLY,approve_native,NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer &&
           tx.attempts==writes && tx.unmarked_at==writes && !memcmp(disk,recovered,sizeof(disk)));
    /* Start over reads only the marked disk, then binds a new receipt.
     * Its approval is volatile and cannot attach to a dirty prefix. */
    memcpy(disk,original,sizeof(disk));
    const unsigned char restart_id[32]={0x93,0x82,0x71};
    void *restart_iff=NULL;
    size_t restart_len=0;
    assert(dolly_block_open_backend(sizeof(disk),read_image,leave,NULL,&image)==DOLLY_BLOCK_OK);
    assert(dolly_unformat_ofs_local_review_restart(image,restart_id,1,&target,keep,path,selected,
           NULL,&restart_iff,&restart_len)==DOLLY_UNFORMAT_FFS_REFUSED && !restart_iff && !restart_len);
    memcpy(disk[BASE],"ABRT",4u);memcpy(snap,disk,sizeof(snap));
    assert(dolly_unformat_ofs_local_review_restart(image,restart_id,1,&target,keep,path,selected,
           NULL,&restart_iff,&restart_len)==DOLLY_UNFORMAT_FFS_READY && restart_iff &&
           restart_len==bytes && memcmp(restart_iff,iff,bytes) && !memcmp(snap,disk,sizeof(disk)));
    #define START(hooks) dolly_unformat_ofs_local_restart_native(&io,sizeof(disk),restart_id, \
        restart_iff,restart_len,approve_native,&tx,hooks,&offer)
    memcpy(tx.store,restart_iff,restart_len);
    reset(&tx,0,0);tx.guarded=1;tx.allow_auth=0;
    assert(START(NULL)==DOLLY_VET_SECTOR_REFUSED && !offer && !tx.attempts && !memcmp(disk,snap,sizeof(disk)));
    reset(&tx,0,0);tx.guarded=1;
    disk[BASE][17]^=1u;
    assert(START(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    disk[BASE][17]^=1u;
    disk[NEIGHBOR][7]^=1u;
    assert(START(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    memcpy(disk,snap,sizeof(disk));
    reset(&tx,0,0);tx.guarded=1;tx.stop_at=1;
    assert(START(&stop_hooks)==DOLLY_VET_SECTOR_UNCERTAIN && offer && tx.attempts==1u &&
           tx.offsets[0]==W_ROOT && !memcmp(disk[BASE],"ABRT",4u));
    void *rejected=NULL;size_t nrej=0;
    assert(dolly_unformat_ofs_local_review_restart(image,restart_id,1,&target,keep,path,selected,
           NULL,&rejected,&nrej)==DOLLY_UNFORMAT_FFS_REFUSED && !rejected && !nrej);
    reset(&tx,0,0);tx.guarded=1;
    assert(START(NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    assert(dolly_unformat_ofs_local_execute(&io,sizeof(disk),restart_id,restart_iff,restart_len,
           DOLLY_UNFORMAT_SELECTIVE_RESUME,store,&tx,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED &&
           !memcmp(disk,recovered,sizeof(disk)));
    memcpy(disk,snap,sizeof(disk));
    reset(&tx,0,0);tx.guarded=1;
    assert(START(NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer && tx.attempts==writes-1u &&
           tx.offsets[0]==W_ROOT && tx.unmarked_at==tx.attempts && !memcmp(disk,recovered,sizeof(disk)));
    free(restart_iff);dolly_block_close(image);
    memcpy(tx.store,iff,bytes);
    #undef START
    for(unsigned cut=1;cut<writes;++cut) {
        memcpy(disk,original,sizeof(disk));
        reset(&tx,0,0);tx.guarded=1;tx.stop_at=cut;
        assert(LOCAL(APPLY,approve_native,&stop_hooks)==DOLLY_VET_SECTOR_UNCERTAIN &&
               offer && tx.attempts==cut && !tx.unmarked_at && !memcmp(disk[BASE],"ABRT",4u));
        memcpy(snap,disk,sizeof(disk));
        reset(&tx,0,0);tx.guarded=1;tx.allow_auth=0;
        assert(LOCAL(RESUME,store,NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
        tx.allow_auth=1;
        disk[NEIGHBOR][7]^=1u;
        assert(LOCAL(RESUME,store,NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !offer);
        memcpy(disk,snap,sizeof(disk));
        assert(LOCAL(RESUME,store,NULL)==DOLLY_VET_SECTOR_VERIFIED && !memcmp(disk,recovered,sizeof(disk)));
        memcpy(disk,snap,sizeof(disk));
        reset(&tx,0,0);tx.guarded=1;
        assert(LOCAL(UNDO,store,NULL)==DOLLY_VET_SECTOR_VERIFIED && !memcmp(disk,original,sizeof(disk)));
    }
    #undef LOCAL
    printf("DOS/%u local IFF%s: Apply, %u simulated interruption/Resume/Undo cases passed.\n",
           (unsigned)(type-DOS0),drawer_tails==2u?" (two empty FFS root entries)":drawer_tails?" (empty FFS root tail)":root_file?" (root-level file)":mixed?" (mixed selection)":"",writes-1u);
    free(tx.store);free(iff);
}

#include "unformat_native_ofs_fixture.inc"

/* The projected fixture is an oracle read only after the transaction
 * has already run. The engine receives neither it nor a pre-format HDF. */
static int native_local_ofs_fixture(const char *quick,const char *expected,int root_file) {
    DollyBlockSource *input=NULL,*oracle=NULL,*memory=NULL;
    assert(dolly_block_open_file(quick,&input)==DOLLY_BLOCK_OK);
    DollyRdb map;
    assert(dolly_rdb_scan(input,0u,BS,16u,&map)==DOLLY_RDB_OK && map.partition_count>=1u);
    const DollyPartition *part=map.partitions;
    const DollyVetLayout target={part->start_bytes,part->length_bytes,BS,part->reserved_blocks,part->dos_type};
    OfsNativeImage q={.size=(size_t)dolly_block_size(input),.first=(size_t)target.start,
                      .end=(size_t)(target.start+target.length)};
    const int cached=target.dos_type==DOS0+4u, long_names=target.dos_type==DOS0+6u;
    assert((cached || long_names)?(q.size==1122304u && q.first==264u*BS && q.end<q.size):
                  (q.size==516096u && q.first==262144u && q.end-q.first==65536u && q.end<q.size));
    unsigned char *before=malloc(q.size),*after=malloc(q.size),*prefix=malloc(q.size);
    q.disk=malloc(q.size);
    assert(before && after && prefix && q.disk);
    assert(dolly_block_read(input,0,before,q.size).status==DOLLY_BLOCK_OK);
    memcpy(q.disk,before,q.size);
    assert(dolly_block_open_backend(q.size,ofs_native_block,leave,&q,&memory)==DOLLY_BLOCK_OK);
    const unsigned key=cached?952u:long_names?867u:67u;
    if(root_file)assert(!cached && !long_names && !(target.dos_type&1u));
    const unsigned expected_writes=root_file?5u:cached?12u:6u;
    const DollyUnformatFfsSelectedHeader keep={key,q.disk+q.first+key*BS};
    char ln_path[214u];
    if(long_names) {
        const unsigned char *parent=q.disk+q.first+866u*BS,*leaf=keep.exact_header;
        assert(parent[328u] && parent[328u]<=106u && leaf[328u] && leaf[328u]<=106u);
        memcpy(ln_path,parent+329u,parent[328u]);
        ln_path[parent[328u]]='/';
        memcpy(ln_path+parent[328u]+1u,leaf+329u,leaf[328u]);
        ln_path[parent[328u]+1u+leaf[328u]]=0;
    }
    const char *path[]={cached?"Flock/Nested/Longish-name":long_names?ln_path:root_file?"KEEP":"DIR/KEEP"};
    void *iff=NULL;size_t bytes=0;
    assert(dolly_unformat_ofs_local_review_image(memory,media,1,&target,&keep,path,1,
           NULL,&iff,&bytes)==DOLLY_UNFORMAT_FFS_READY && !memcmp(q.disk,before,q.size));
    q.approval=malloc(bytes);assert(q.approval);q.approval_size=bytes;
    memcpy(q.approval,iff,bytes);
    const DollyVetSectorIO io={&q,ofs_native_idle,ofs_native_idle,ofs_native_read,ofs_native_write};
    const DollyVetHooks stop={&q,ofs_native_poll,NULL};
    int offer=-1;
    #define LOCAL(mode,approve,hooks) dolly_unformat_ofs_local_execute(&io,q.size, \
        media,iff,bytes,DOLLY_UNFORMAT_SELECTIVE_##mode,approve,&q,hooks,&offer)
    assert(LOCAL(APPLY,ofs_native_confirm,NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer && q.writes==expected_writes);
    assert(dolly_block_open_file(expected,&oracle)==DOLLY_BLOCK_OK && dolly_block_size(oracle)==q.size &&
           dolly_block_read(oracle,0,after,q.size).status==DOLLY_BLOCK_OK &&
           !memcmp(q.disk,after,q.size));
    for(unsigned cut=1u;cut<expected_writes;++cut) {
        memcpy(q.disk,before,q.size);q.writes=0;q.stop_at=cut;
        assert(LOCAL(APPLY,ofs_native_confirm,&stop)==DOLLY_VET_SECTOR_UNCERTAIN &&
               offer && q.writes==cut && !memcmp(q.disk+q.first,"ABRT",4u));
        memcpy(prefix,q.disk,q.size);q.writes=0;
        assert(LOCAL(RESUME,ofs_native_authenticate,NULL)==DOLLY_VET_SECTOR_VERIFIED &&
               !memcmp(q.disk,after,q.size));
        memcpy(q.disk,prefix,q.size);q.writes=0;
        assert(LOCAL(UNDO,ofs_native_authenticate,NULL)==DOLLY_VET_SECTOR_VERIFIED &&
               !memcmp(q.disk,before,q.size));
    }
    #undef LOCAL
    printf("Native DOS/%u capture on host: exact Apply and %u cold Resume/Undo boundaries.\n",
           (unsigned)(target.dos_type-DOS0),expected_writes-1u);
    dolly_block_close(memory);dolly_block_close(oracle);dolly_block_close(input);
    free(q.approval);free(q.disk);free(prefix);free(after);free(before);
    return 0;
}

int main(int argc,char **argv) {
    if(argc==4 && !strcmp(argv[1],"--local-ofs-qa"))return native_local_ofs_fixture(argv[2],argv[3],0);
    if(argc==4 && !strcmp(argv[1],"--local-ofs-root-qa"))return native_local_ofs_fixture(argv[2],argv[3],1);
    if((argc==5 || argc==6) && !strcmp(argv[1],"--native-ofs"))
        return native_ofs_fixture(argv[2],argv[3],argv[4],argc==6?argv[5]:"KEEP");
    fixture();
    restart_preview_case();
    DollyBlockSource *r=NULL;
    assert(dolly_block_open_backend(sizeof(ref),read_ref,leave,NULL,&r)==DOLLY_BLOCK_OK);
    Tx tx={0};reset(&tx,0,0);
    const DollyVetSectorIO io={&tx,offline,flush,read_io,write_io};
    const DollyUnformatFfsSelectedHeader keep={KEEP,ref[KEEP]};
    assert(dolly_unformat_selective_prepare(&io,sizeof(disk),media,1,r,&flat,&keep,1,NULL,&j)
           ==DOLLY_UNFORMAT_FFS_READY);
    expected_recovered();
    const size_t n=dolly_unformat_selective_journal_size(&j);
    unsigned char *packet=malloc(n),*other=malloc(n);
    assert(packet && other && n==256u+3u*1032u+32u);
    assert(dolly_unformat_selective_journal_encode(&j,packet,n));
    assert(dolly_unformat_selective_journal_decode(packet,n,&loaded) &&
           dolly_unformat_ffs_selective_same(&j.plan,&loaded.plan));
    if(argc==2) {
        FILE *f=fopen(argv[1],"wb");assert(f && fwrite(packet,1,n,f)==n && !fclose(f));
        f=fopen("unformat-selective-fixture-disk.bin","wb");
        assert(f && fwrite(original,1,sizeof(original),f)==sizeof(original) && !fclose(f));
        f=fopen("unformat-selective-fixture-restored.bin","wb");
        assert(f && fwrite(recovered,1,sizeof(recovered),f)==sizeof(recovered) && !fclose(f));
        f=fopen("unformat-selective-fixture-ref.bin","wb");
        assert(f && fwrite(ref,1,sizeof(ref),f)==sizeof(ref) && !fclose(f));
    }
    assert(!dolly_unformat_selective_journal_decode(packet,n-1u,&loaded));
    memcpy(other,packet,n);other[300]^=1;
    assert(!dolly_unformat_selective_journal_decode(other,n,&loaded));
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && tx.auth_count==1u);
    reset(&tx,0,0);tx.allow_store=0;
    assert(run(&tx,r,packet,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    reset(&tx,0,0);tx.online=1;
    assert(run(&tx,r,packet,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !tx.persist_count);
    reset(&tx,0,0);unsigned char mismatched[32]={2};
    assert(run_id(&tx,r,mismatched,packet,n,0,NULL)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    const DollyVetHooks cancel={NULL,stop,NULL};
    assert(run_id(&tx,r,media,packet,n,0,&cancel)==DOLLY_VET_SECTOR_REFUSED &&
           !tx.attempts && !tx.persist_count);
    reset(&tx,0,0);tx.corrupt_after_store=1;
    assert(run(&tx,r,packet,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && tx.persist_count==1u);
    memcpy(disk,original,sizeof(disk));
    reset(&tx,0,0);tx.mutate_packet=1;
    assert(run(&tx,r,packet,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && tx.persist_count==1u);
    /* Validly re-encoded but semantically fabricated patch or selection. */
    loaded=j;loaded.plan.patch[0].after[13]^=1u;
    assert(dolly_unformat_selective_journal_encode(&loaded,other,n));
    reset(&tx,0,0);
    assert(run(&tx,r,other,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !tx.persist_count);
    loaded=j;loaded.selected[0]=OTHER;
    assert(dolly_unformat_selective_journal_encode(&loaded,other,n));
    assert(run(&tx,r,other,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts && !tx.persist_count);
    ref[KEEP_DATA][4]^=1u;
    assert(run(&tx,r,packet,n,0)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    ref[KEEP_DATA][4]^=1u;

    reset(&tx,0,0);tx.stray_write=1;
    assert(run(&tx,r,packet,n,0)==DOLLY_VET_SECTOR_UNCERTAIN &&
           tx.attempts==j.plan.count && word(disk[BASE+ROOT],78u)==0u);
    reset(&tx,0,0);
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);

    const unsigned transitions=j.plan.count+1u;
    for(unsigned mode=0;mode<=4u;++mode) {
        for(unsigned k=1u;k<=transitions;++k) {
            if(!mode && k!=1u)continue;
            memcpy(disk,original,sizeof(disk));
            reset(&tx,mode?k:0u,mode);
            const DollyVetSectorResult forward=run(&tx,r,packet,n,0);
            assert(forward==(mode?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_VERIFIED));
            assert(tx.persist_count==1u && tx.offsets[0]==W_ROOT);
            assert(!memcmp(disk[NEIGHBOR],original[NEIGHBOR],NB*BS));
            if(!mode)assert(!memcmp(disk,recovered,sizeof(disk)));
            memcpy(snap,disk,sizeof(snap));
            reset(&tx,0,0);
            const DollyVetSectorResult undo=run(&tx,r,packet,n,1);
            if(mode==3u)assert(undo==DOLLY_VET_SECTOR_REFUSED && !tx.attempts &&
                                !memcmp(disk,snap,sizeof(disk)));
            else assert(undo==DOLLY_VET_SECTOR_VERIFIED && !memcmp(disk,original,sizeof(disk)));
        }
    }
    for(unsigned mode=1u;mode<=4u;++mode)for(unsigned k=1u;k<=transitions;++k) {
        memcpy(disk,recovered,sizeof(disk));
        reset(&tx,k,mode);
        assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_UNCERTAIN && tx.offsets[0]==W_ROOT);
        memcpy(snap,disk,sizeof(snap));
        reset(&tx,0,0);
        const DollyVetSectorResult undo=run(&tx,r,packet,n,1);
        if(mode==3u)assert(undo==DOLLY_VET_SECTOR_REFUSED && !tx.attempts &&
                            !memcmp(disk,snap,sizeof(disk)));
        else assert(undo==DOLLY_VET_SECTOR_VERIFIED && !memcmp(disk,original,sizeof(disk)));
    }
    memcpy(disk,recovered,sizeof(disk));
    reset(&tx,0,0);tx.allow_auth=0;
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    reset(&tx,0,0);disk[NEIGHBOR][7]^=1u;
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    disk[NEIGHBOR][7]^=1u;disk[0][100]^=1u;
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    disk[0][100]^=1u;
    memcpy(disk[BASE+KEEP],original[BASE+KEEP],BS); /* Valid final root with illegal partial body. */
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    /* Individually recognized sectors in impossible non-prefix order are also refused. */
    memcpy(disk[BASE+ROOT],original[BASE+ROOT],BS);
    put(disk[BASE+ROOT],78u,0u);check(disk[BASE+ROOT],5u,128u);
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_REFUSED && !tx.attempts);
    memcpy(disk,original,sizeof(disk));
    assert(run(&tx,r,packet,n,1)==DOLLY_VET_SECTOR_VERIFIED && !tx.attempts);
    assert(!dolly_unformat_selective_prepare(&io,sizeof(disk),media,2u,r,&flat,&keep,1,NULL,&loaded));
    part(2u,8u,16u,UINT32_MAX); /* Both RDB PART checksums still pass but extents overlap. */
    assert(!dolly_unformat_selective_prepare(&io,sizeof(disk),media,1u,r,&flat,&keep,1,NULL,&loaded));
    memcpy(disk,original,sizeof(disk));
    memcpy(disk[3],"RDSK",4u); /* No secondary RDB signature is accepted. */
    assert(!dolly_unformat_selective_prepare(&io,sizeof(disk),media,1u,r,&flat,&keep,1,NULL,&loaded));
    guarded_cases(&tx,r,packet,n);
    persistence_cases(&tx,r,packet,n);
    staged_apply_cases(r);
    restart_native_case(r);
    single_iff_provenance_case(r);
#ifdef DOLLY_TEST_MAINTENANCE_POSIX
    file_backed_guarded(r);
    test_fsync_checkpoints(r);
#endif
    free(tx.store);free(packet);free(other);
    guarded_variant_cases(r,DOS0);
    guarded_variant_cases(r,DOS0+2u);
    guarded_variant_cases(r,DOS0+3u);
    dolly_block_close(r);
    for(uint32_t type=DOS0;type<=DOS0+3u;++type)local_selective_cases(type,0,0,0);
    local_selective_cases(DOS0+5u,0,0,0);
    local_selective_cases(DOS0+7u,0,0,0);
    local_selective_cases(DOS0,0,1,0);
    local_selective_cases(DOS0+2u,0,1,0);
    local_selective_cases(DOS0,1,0,0);
    local_selective_cases(DOS0,1,1,0);
    local_selective_cases(DOS0+2u,1,1,0);
    local_selective_cases(DOS0+1u,1,0,1);
    local_selective_cases(DOS0+3u,1,0,1);
    local_selective_cases(DOS0+1u,1,0,2);
    puts("Selective Unformat DUF1: cold apply/undo, 32 interrupted transitions, torn/refusal gates PASS.");
    return 0;
}
