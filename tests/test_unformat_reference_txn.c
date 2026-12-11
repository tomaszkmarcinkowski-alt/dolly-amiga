#include "dolly_unformat_reference_txn.h"
#include "dolly_unformat_resume_iff.h"
#include "dolly_unformat_persistence.h"
#include "dolly_rdb.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const unsigned char identity[32]={9,17,45};
typedef struct File { unsigned char *data;size_t bytes; } File;
typedef enum Fault { NONE,BEFORE,AFTER,TORN,FLUSH } Fault;
typedef struct Mock {
    unsigned char *live,*saved_packet;
    size_t size,packet_bytes;
    const unsigned char *old,*ref;
    unsigned writes,persisted,authenticated,authorized,fail_at;
    int online,allow_store,break_lock,mutate_at_receipt,packet_mutate;
    Fault fault;
    uint64_t torn_byte,guard_at,guard_end;
    unsigned stop_at, unmarked_at;
    unsigned char *durable;
    unsigned cutoff, sync_calls;
} Mock;

static File load(const char *path) {
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END));
    const long n=ftell(f);
    assert(n>0 && !fseek(f,0,SEEK_SET));
    unsigned char *b=malloc((size_t)n);
    assert(b && fread(b,1,(size_t)n,f)==(size_t)n && fclose(f)==0);
    return (File){b,(size_t)n};
}
static int exclusive(void *opaque,const unsigned char id[32],uint64_t bytes) {
    const Mock *m=opaque;
    return !m->online && bytes==m->size && !memcmp(id,identity,sizeof(identity));
}
static int idle(void *opaque) {return !((const Mock *)opaque)->online;}
static int flush(void *opaque) {
    Mock *m=opaque;
    if(m->fault==FLUSH && m->writes==m->fail_at) {m->fault=NONE;return 0;}
    return !m->online;
}
static int read_sector(void *opaque,uint64_t at,void *buf,size_t n) {
    const Mock *m=opaque;
    assert(!m->online && n==512u && at%512u==0 && at+n<=m->size);
    memcpy(buf,m->live+at,n);
    return 1;
}
static int read_aligned(void *opaque,uint64_t at,void *buf,size_t n) {
    const Mock *m=opaque;
    assert(!m->online && n%512u==0 && n<=16384u && at%512u==0 && at+n<=m->size);
    memcpy(buf,m->live+at,n);
    return 1;
}
static int write_sector(void *opaque,uint64_t at,const void *buf,size_t n) {
    Mock *m=opaque;
    assert(!m->online && n==512u && at%512u==0 && at+n<=m->size);
    assert(m->persisted || m->authenticated || m->authorized);
    ++m->writes;
    if(m->guard_at) {
        assert(at>=m->guard_at && at+n<=m->guard_end);
        if(at!=m->guard_at)assert(!memcmp(m->live+m->guard_at,"ABRT",4u));
        else if(memcmp(buf,"ABRT",4u))m->unmarked_at=m->writes;
    }
    if(m->writes==m->fail_at) {
        if(m->fault==BEFORE)return 0;
        if(m->fault==AFTER){memcpy(m->live+at,buf,n);return 0;}
        if(m->fault==TORN) {
            assert(m->torn_byte>=at && m->torn_byte<at+n);
            m->live[m->torn_byte]^=0x40;return 0;
        }
    }
    memcpy(m->live+at,buf,n);
    return 1;
}
static DollyBlockReadResult read_file(void *opaque,uint64_t at,void *buf,size_t n) {
    const File *f=opaque;
    memcpy(buf,f->data+at,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static void leave_open(void *opaque) {(void)opaque;}
static int store(void *opaque,DollyUnformatReferenceDurability request,const void *packet,size_t n) {
    Mock *m=opaque;
    if(!m->allow_store || m->online || n!=m->packet_bytes)return 0;
    if(request==DOLLY_UNFORMAT_REFERENCE_PERSIST_APPROVED) {
        memcpy(m->saved_packet,packet,n);
        ++m->persisted;
    } else {
        if(memcmp(m->saved_packet,packet,n))return 0;
        ++m->authenticated;
    }
    if(m->mutate_at_receipt)m->live[m->size-1u]^=1u;
    if(m->break_lock)m->online=1;
    if(m->packet_mutate)((unsigned char *)packet)[n-1u]^=1u;
    return 1;
}
static int volatile_approve(void *opaque,DollyUnformatReferenceDurability request,
                            const void *packet,size_t n) {
    Mock *m=opaque;
    if(request!=DOLLY_UNFORMAT_REFERENCE_AUTHORIZE_VOLATILE || !m->allow_store ||
       m->online || m->writes || n!=m->packet_bytes || memcmp(m->saved_packet,packet,n))return 0;
    ++m->authorized;
    return 1;
}
static void set_prefix(Mock *m,const DollyUnformatReferenceJournal *j,unsigned n) {
    memcpy(m->live,m->old,m->size);
    m->writes=m->fail_at=m->persisted=m->authenticated=m->authorized=0;
    m->online=m->break_lock=m->mutate_at_receipt=m->packet_mutate=0;
    m->fault=NONE;m->allow_store=1;m->unmarked_at=0;
    for(unsigned i=0;i<n;++i)
        memcpy(m->live+j->patches[i].offset,j->patches[i].after,512u);
}
static int stop_now(void *unused,DollyVetStage stage,uint64_t at) {
    (void)unused;(void)stage;(void)at;return 0;
}
static int stop_after_write(void *opaque,DollyVetStage stage,uint64_t at) {
    const Mock *m=opaque;
    (void)stage;(void)at;return m->writes==0;
}

static int guarded_stop(void *opaque,DollyVetStage stage,uint64_t at) {
    const Mock *m=opaque;
    (void)stage;(void)at;return m->writes<m->stop_at;
}


static DollyUnformatSyncResult sync_mock(void *opaque) {
    Mock *m=opaque;
    if(++m->sync_calls==m->cutoff)return DOLLY_UNFORMAT_SYNC_ACK_ONLY;
    memcpy(m->durable,m->live,m->size);
    return DOLLY_UNFORMAT_SYNC_MEDIA_SYNCED;
}

static int bound_exclusive(void *opaque,const unsigned char id[32],uint64_t bytes) {
    const DollyUnformatPersistence *p=opaque;
    return exclusive(p->transport.context,id,bytes);
}

static void check_persistence(Mock *m,const DollyUnformatReferenceJournal *j,DollyBlockSource *ref,
                              const void *iff,size_t len) {
    DollyUnformatPersistence state;
    DollyUnformatReferenceOffline off={.exclusive=bound_exclusive};
    const DollyVetSectorIO transport={m,idle,flush,read_sector,write_sector};
    const unsigned last=j->count+2u;
    m->durable=malloc(m->size);
    unsigned char *checkpoint=malloc(m->size);
    assert(m->durable && checkpoint);
    /* Bind and transaction preflight each check the barrier before
     * submission. After that, every write has its own barrier. */
    for(unsigned cut=0;cut<=last+1u;++cut) {
        set_prefix(m,j,0);
        memcpy(m->durable,m->live,m->size);
        m->cutoff=cut;m->sync_calls=0;
        int offer=-1;
        const int admitted=dolly_unformat_persistence_bind(&state,&transport,sync_mock,&off.sector);
        if(cut==1u) {
            assert(!admitted && !off.sector.write && !m->writes);
            continue;
        }
        assert(admitted);
        const DollyVetSectorResult result=dolly_unformat_reference_execute_guarded(&off,m->size,
            identity,ref,iff,len,DOLLY_UNFORMAT_REFERENCE_APPLY,store,m,NULL,&offer);
        assert(!offer);
        if(!cut) {
            assert(result==DOLLY_VET_SECTOR_VERIFIED && m->writes==last &&
                   !memcmp(m->live,m->ref,m->size) && m->sync_calls==last+1u);
            assert(!memcmp(m->durable+j->layout.start,"ABRT",4u));
            memcpy(m->durable+j->layout.start,m->ref+j->layout.start,512u);
            assert(!memcmp(m->durable,m->ref,m->size));
            continue;
        }
        if(cut==2u)assert(result==DOLLY_VET_SECTOR_REFUSED && !m->writes);
        else assert(result==DOLLY_VET_SECTOR_UNCERTAIN && m->writes==cut-2u);
        assert(!off.sector.idle(off.sector.context) && !off.sector.flush(off.sector.context));
        memcpy(m->live,m->durable,m->size); /* Discard cache, including the last pending write. */
        const uint64_t end=j->layout.start+j->layout.length;
        assert(!memcmp(m->live,m->old,(size_t)j->layout.start) &&
               !memcmp(m->live+end,m->old+end,m->size-(size_t)end));
        if(cut<=3u) {
            assert(!memcmp(m->live,m->old,m->size));
            continue;
        }
        assert(!memcmp(m->live+j->layout.start,"ABRT",4));
        memcpy(checkpoint,m->durable,m->size);
        for(unsigned direction=0;direction<2u;++direction) {
            memcpy(m->live,checkpoint,m->size);
            m->writes=m->persisted=m->authenticated=0;
            m->cutoff=m->sync_calls=0;
            assert(dolly_unformat_persistence_bind(&state,&transport,sync_mock,&off.sector));
            const DollyUnformatReferenceMode mode=direction?
                DOLLY_UNFORMAT_REFERENCE_UNDO:DOLLY_UNFORMAT_REFERENCE_RESUME;
            assert(dolly_unformat_reference_execute_guarded(&off,m->size,identity,ref,
                        iff,len,mode,store,m,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED &&
                   !offer && m->authenticated && m->unmarked_at==m->writes);
            const unsigned char *want=direction?m->old:m->ref;
            assert(!memcmp(m->live,want,m->size) && !memcmp(m->durable+j->layout.start,"ABRT",4u));
            memcpy(m->durable+j->layout.start,want+j->layout.start,512u);
            assert(!memcmp(m->durable,want,m->size));
        }
    }
    printf("DUR1 persistence %08lx: %u ACK-only cutoffs; cold Resume and Undo exact.\n",
           (unsigned long)j->layout.dos_type,last+1u);
    free(checkpoint);free(m->durable);m->durable=NULL;
}


static void save_fixture(const char *name,const void *bytes,size_t size) {
    FILE *f=fopen(name,"wbx");
    assert(f && fwrite(bytes,1,size,f)==size && fclose(f)==0);
}

static void check_local_restart(Mock *m,const DollyUnformatReferenceOffline *off,
    const DollyUnformatReferenceJournal *prior,const void *prior_iff,size_t prior_bytes,
    DollyUnformatResumeEngine engine,const DollyUnformatLocalRestartChoice *choice) {
    const int sfs=engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL || engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT;
    DollyUnformatReferenceJournal *proposal=malloc(sizeof(*proposal));
    DollyUnformatSfsReview *sr=sfs?malloc(sizeof(*sr)):NULL;
    DollyPfsUnformatReview *pr=sfs?NULL:malloc(sizeof(*pr));
    assert(proposal && (sfs?sr!=NULL:pr!=NULL));
    void *receipt=NULL;
    size_t n=0;
    int offer=-1;
    const DollyVetHooks stop={m,guarded_stop,NULL};
    #define REVIEW() dolly_unformat_local_restart_prepare(off,m->size,identity,prior->partition,NULL, \
        proposal,&receipt,&n,sr,pr,choice)
    #define EXEC(mode,approve,hooks) (engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT?dolly_unformat_sfs_select_execute: \
         sfs?dolly_unformat_sfs_local_execute:engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT?dolly_unformat_pfs_omit_execute: \
         dolly_unformat_pfs_local_execute)(off,m->size,identity,receipt,n,DOLLY_UNFORMAT_REFERENCE_##mode, \
         approve,m,hooks,&offer)
    set_prefix(m,prior,0u);
    assert(REVIEW()==DOLLY_UNFORMAT_REFERENCE_REFUSED && !receipt && !n && !m->writes);
    memcpy(m->live+m->guard_at,"ABRT",4u);
    m->live[m->guard_at+(sfs?12u:512u)]^=1u;
    assert(REVIEW()==DOLLY_UNFORMAT_REFERENCE_REFUSED && !receipt && !n && !m->writes);
    m->live[m->guard_at+(sfs?12u:512u)]^=1u;
    assert(REVIEW()==DOLLY_UNFORMAT_REFERENCE_READY && !m->writes && n==prior_bytes &&
           !memcmp(receipt,prior_iff,n) && !memcmp(m->live,m->old,m->guard_at) &&
           !memcmp(m->live+m->guard_at,"ABRT",4u) &&
           !memcmp(m->live+m->guard_at+4u,m->old+m->guard_at+4u,m->size-m->guard_at-4u));
    m->allow_store=0;
    assert(EXEC(START_OVER,volatile_approve,NULL)==DOLLY_VET_SECTOR_REFUSED &&
           !m->writes && !offer);
    m->allow_store=1;
    m->live[m->size-1u]^=1u;
    assert(EXEC(START_OVER,volatile_approve,NULL)==DOLLY_VET_SECTOR_REFUSED && !m->writes);
    m->live[m->size-1u]^=1u;
    m->stop_at=1u;
    assert(EXEC(START_OVER,volatile_approve,&stop)==DOLLY_VET_SECTOR_UNCERTAIN &&
           offer && m->writes==1u && !m->unmarked_at &&
           !memcmp(m->live+prior->patches[0].offset,prior->patches[0].after,512u));
    void *saved=receipt;
    const size_t saved_n=n;
    assert(REVIEW()==DOLLY_UNFORMAT_REFERENCE_REFUSED && !receipt && !n &&
           !memcmp(m->live+m->guard_at,"ABRT",4u));
    receipt=saved;n=saved_n;
    m->writes=m->authorized=0u;
    assert(EXEC(START_OVER,volatile_approve,NULL)==DOLLY_VET_SECTOR_REFUSED &&
           !m->writes && !offer);
    assert(EXEC(RESUME,store,NULL)==DOLLY_VET_SECTOR_VERIFIED && !memcmp(m->live,m->ref,m->size));
    set_prefix(m,prior,0u);
    memcpy(m->live+m->guard_at,"ABRT",4u);
    assert(EXEC(START_OVER,volatile_approve,NULL)==DOLLY_VET_SECTOR_VERIFIED &&
           m->writes==prior->count+1u && m->unmarked_at==m->writes &&
           !memcmp(m->live,m->ref,m->size));
    #undef REVIEW
    #undef EXEC
    free(receipt);free(sr);free(pr);free(proposal);
    printf("%s Start over: boot evidence, fresh approval, zero prefix, Stop and cold Resume verified.\n",
           sfs?"SFS":"PFS");
}

static int local_test(const char *current_path,const char *expected_path,int save_native_fixture,
                      int sfs,int expect_empty,unsigned omit) {
    File current=load(current_path),expected=load(expected_path);
    assert(current.bytes==expected.bytes);
    /* expected is an oracle only. It is never passed to the engine. */
    Mock m={.old=current.data,.ref=expected.data,.size=current.bytes,.allow_store=1};
    m.live=malloc(m.size);assert(m.live);
    memcpy(m.live,m.old,m.size);
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j));assert(j);
    const DollyUnformatReferenceOffline off={{&m,idle,flush,read_sector,write_sector},exclusive,read_aligned};
    const DollyVetHooks pre_stop={NULL,stop_now,NULL},post_stop={&m,guarded_stop,NULL};
    void *iff=NULL;size_t bytes=0;
    const unsigned patches=sfs?7u:omit==1u?4u:omit?5u:2u;
    const unsigned expected_engine=sfs?DOLLY_UNFORMAT_RESUME_SFS_LOCAL:omit?DOLLY_UNFORMAT_RESUME_PFS_OMIT:DOLLY_UNFORMAT_RESUME_PFS_LOCAL;
    DollyUnformatSfsReview review;
    DollyPfsUnformatReview *pfs_review=sfs?NULL:malloc(sizeof(*pfs_review));
    assert(sfs || pfs_review);
    if(pfs_review)memset(pfs_review,0xff,sizeof(*pfs_review));
    memset(&review,0xff,sizeof(review));
    const DollyPfsUnformatOmission pair[]={{9u,"Ref/ZeroBin"},{7u,"Ref/Ref.bin"}};
    #define LOCAL_PREPARE(hooks) (sfs? \
        dolly_unformat_sfs_local_prepare(&off,m.size,identity,1u,hooks,j,&iff,&bytes,&review): \
        omit==3u?dolly_unformat_pfs_omit_many_prepare(&off,m.size,identity,1u,pair,2u, \
            hooks,j,&iff,&bytes,pfs_review): \
        omit?dolly_unformat_pfs_omit_prepare(&off,m.size,identity,1u,omit==1u?9u:7u, \
            omit==1u?"Ref/ZeroBin":"Ref/Ref.bin",hooks,j,&iff,&bytes,pfs_review): \
        dolly_unformat_pfs_local_prepare_review(&off,m.size,identity,1u,hooks,j,&iff,&bytes,pfs_review))
    assert(LOCAL_PREPARE(&pre_stop)==
           DOLLY_UNFORMAT_REFERENCE_STOPPED && !iff && !bytes && !m.writes);
    if(sfs)assert(!review.count && !review.directory[0] && !review.names[0]);
    else assert(!pfs_review->count && !pfs_review->omitted && !pfs_review->rows[0].path[0]);
    assert(LOCAL_PREPARE(NULL)==
           DOLLY_UNFORMAT_REFERENCE_READY && iff && bytes && j->count==patches && !m.writes);
    #undef LOCAL_PREPARE
    if(sfs) {
        assert(review.count==(expect_empty?9u:8u) && !strcmp(review.directory,"OldTree"));
        unsigned seen=0,empty=0;
        for(unsigned i=0;i<review.count;++i) {
            const unsigned at=review.files[i].name_offset;
            assert(at<=sizeof(review.names)-sizeof("Empty.bin"));
            const char *name=review.names+at;
            if(!review.files[i].logical_bytes) {
                assert(expect_empty && !memcmp(name,"Empty.bin",sizeof("Empty.bin")));
                ++empty;
                continue;
            }
            assert(review.files[i].logical_bytes==32768u);
            assert(!memcmp(name,"Ref0",4u) && name[4]>='0' && name[4]<='7' &&
                   !memcmp(name+5,".bin",5u));
            seen|=1u<<(unsigned)(name[4]-'0');
        }
        assert(seen==255u && empty==(unsigned)expect_empty);
    }
    if(!sfs) {
        assert(pfs_review->count && !pfs_review->omitted);
        if(omit) {
            assert(pfs_review->count==2u && pfs_review->rows[0].kind==DOLLY_PFS_UNFORMAT_DRAWER &&
                   pfs_review->rows[1].kind==DOLLY_PFS_UNFORMAT_FILE &&
                   !strcmp(pfs_review->rows[1].path,omit==3u?"Ref/KeepBin":omit==1u?"Ref/Ref.bin":"Ref/ZeroBin"));
        } else if(expect_empty) {
            assert(pfs_review->count==3u);
            assert(pfs_review->rows[0].kind==DOLLY_PFS_UNFORMAT_DRAWER &&
                   !strcmp(pfs_review->rows[0].path,"Ref"));
            assert(pfs_review->rows[1].kind==DOLLY_PFS_UNFORMAT_FILE &&
                   !strcmp(pfs_review->rows[1].path,"Ref/Ref.bin") &&
                   pfs_review->rows[1].bytes==24576u);
            assert(pfs_review->rows[2].kind==DOLLY_PFS_UNFORMAT_FILE &&
                   !strcmp(pfs_review->rows[2].path,"Ref/ZeroBin") &&
                   !pfs_review->rows[2].bytes);
        }
    }
    DollyUnformatResumeIff parsed;
    assert(dolly_unformat_resume_iff_decode(iff,bytes,&parsed) &&
           parsed.engine==expected_engine);
    DollyUnformatReferenceJournal *decoded=malloc(sizeof(*decoded));assert(decoded);
    assert(dolly_unformat_reference_iff_journal(iff,bytes,decoded) &&
           decoded->partition==j->partition && decoded->count==j->count &&
           !memcmp(decoded->reference_sha256,j->reference_sha256,32u));
    free(decoded);
    m.guard_at=j->layout.start;m.guard_end=m.guard_at+j->layout.length;
    m.saved_packet=malloc(bytes);assert(m.saved_packet);m.packet_bytes=bytes;
    memcpy(m.saved_packet,iff,bytes);
    int offer=-1;
    #define LOCAL(mode,approve,hooks) (sfs?dolly_unformat_sfs_local_execute:omit?dolly_unformat_pfs_omit_execute:dolly_unformat_pfs_local_execute)(&off,m.size,identity,iff,bytes,        DOLLY_UNFORMAT_REFERENCE_##mode,approve,&m,hooks,&offer)
    m.allow_store=0;
    assert(LOCAL(APPLY,volatile_approve,NULL)==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
    m.allow_store=1;
    assert((sfs?dolly_unformat_pfs_local_execute:dolly_unformat_sfs_local_execute)
           (&off,m.size,identity,iff,bytes,DOLLY_UNFORMAT_REFERENCE_APPLY,volatile_approve,&m,NULL,&offer)
           ==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
    if(sfs) {
        /* Re-seal and independently approve a false postimage. Both
         * container checksums pass; rederivation must still refuse it. */
        const size_t payload_size=dolly_unformat_reference_journal_size(j);
        unsigned char *payload=malloc(payload_size),*altered=malloc(bytes);
        assert(payload && altered);
        j->patches[0].after[30]^=1u;
        assert(dolly_unformat_reference_journal_encode(j,payload,payload_size));
        j->patches[0].after[30]^=1u;
        const DollyUnformatResumeIff false_view={parsed.start,parsed.length,parsed.original_dos_type,
            parsed.engine,parsed.original_sector,parsed.final_sector,payload,payload_size};
        assert(dolly_unformat_resume_iff_encode(&false_view,altered,bytes));
        memcpy(m.saved_packet,altered,bytes);
        assert(dolly_unformat_sfs_local_execute(&off,m.size,identity,altered,bytes,
                    DOLLY_UNFORMAT_REFERENCE_APPLY,volatile_approve,&m,NULL,&offer)
               ==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
        memcpy(m.saved_packet,iff,bytes);
        free(altered);free(payload);
    }
    unsigned char *altered=NULL;
    if(omit) {
        /* Same width, valid alternative selection and valid container hash,
         * but the recorded postimages implement the other selection. */
        unsigned char *payload=malloc(parsed.payload_size);
        altered=malloc(bytes);
        assert(payload && altered);
        memcpy(payload,parsed.payload,parsed.payload_size);
        if(omit==3u) {
            /* The input was out of order. DUP2 must sort by node. */
            assert(!memcmp(payload,"DUP2",4u) && payload[11]==2u &&
                   payload[15]==7u && payload[35]==9u);
            payload[35]=10u;
            memcpy(payload+40,"Ref/KeepBin",11u);
        } else {
            payload[11]=omit==1u?7u:9u;
            memcpy(payload+16,omit==1u?"Ref/Ref.bin":"Ref/ZeroBin",11u);
        }
        DollyUnformatResumeIff false_view=parsed;
        false_view.payload=payload;
        assert(dolly_unformat_resume_iff_encode(&false_view,altered,bytes));
        memcpy(m.saved_packet,altered,bytes);
        assert(dolly_unformat_pfs_omit_execute(&off,m.size,identity,altered,bytes,
                    DOLLY_UNFORMAT_REFERENCE_APPLY,volatile_approve,&m,NULL,&offer)
               ==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
        memcpy(m.saved_packet,iff,bytes);
        free(payload);
    }
    assert(LOCAL(APPLY,volatile_approve,NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer &&
           m.writes==j->count+2u && m.unmarked_at==m.writes && !memcmp(m.live,m.ref,m.size));
    const DollyPfsUnformatOmission single={omit==1u?9u:7u,
        omit==1u?"Ref/ZeroBin":"Ref/Ref.bin"};
    const DollyUnformatLocalRestartChoice restart={.omit=omit==3u?pair:&single,
                                                   .count=omit==3u?2u:1u};
    check_local_restart(&m,&off,j,iff,bytes,expected_engine,omit?&restart:NULL);
    for(unsigned stop=1;stop<=j->count+1u;++stop) {
        set_prefix(&m,j,0u);m.stop_at=stop;
        assert(LOCAL(APPLY,volatile_approve,&post_stop)==DOLLY_VET_SECTOR_UNCERTAIN &&
               offer && m.writes==stop && !m.unmarked_at && !memcmp(m.live+m.guard_at,"ABRT",4u));
        /* Optional emulator fixture: ABRT plus one applied metadata sector.
         * Never replace existing files and never modify the original inputs. */
        if(save_native_fixture && !sfs && stop==2u) {
            save_fixture("InterruptedPFS.hdf",m.live,m.size);
            save_fixture("local-pfs.iff",iff,bytes);
        }
        unsigned char *prefix=malloc(m.size);assert(prefix);memcpy(prefix,m.live,m.size);
        m.writes=m.authorized=0;
        if(altered) {
            memcpy(m.saved_packet,altered,bytes);
            assert(dolly_unformat_pfs_omit_execute(&off,m.size,identity,altered,bytes,
                     DOLLY_UNFORMAT_REFERENCE_RESUME,store,&m,NULL,&offer)
                   ==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer &&
                     !memcmp(m.live,prefix,m.size));
            memcpy(m.saved_packet,iff,bytes);
        }
        m.allow_store=0;
        assert(LOCAL(RESUME,store,NULL)==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
        m.allow_store=1;
        m.live[m.size-1u]^=1u;
        assert(LOCAL(RESUME,store,NULL)==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
        memcpy(m.live,prefix,m.size);
        assert(LOCAL(RESUME,store,NULL)==DOLLY_VET_SECTOR_VERIFIED && !memcmp(m.live,m.ref,m.size));
        memcpy(m.live,prefix,m.size);m.writes=m.authenticated=m.unmarked_at=0;
        assert(LOCAL(UNDO,store,NULL)==DOLLY_VET_SECTOR_VERIFIED && !memcmp(m.live,m.old,m.size));
        free(prefix);
    }
    #undef LOCAL
    printf("%s local DURF: Apply and %u cold Stop, Resume and Undo cases verified.\n",
           sfs?"SFS":"PFS",patches+1u);
    free(altered);free(pfs_review);free(iff);free(j);free(m.saved_packet);free(m.live);free(current.data);free(expected.data);
    return 0;
}

static int refuse_last_pfs_file(const char *path) {
    File current=load(path);
    Mock m={.old=current.data,.size=current.bytes};
    m.live=malloc(m.size);assert(m.live);
    memcpy(m.live,m.old,m.size);
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j));assert(j);
    const DollyUnformatReferenceOffline off={{&m,idle,flush,read_sector,write_sector},exclusive,read_aligned};
    void *iff=NULL;size_t bytes=0;
    assert(dolly_unformat_pfs_omit_prepare(&off,m.size,identity,1u,7u,"Ref/Ref.bin",
               NULL,j,&iff,&bytes,NULL)==DOLLY_UNFORMAT_REFERENCE_REFUSED &&
           !iff && !bytes && !m.writes && !memcmp(m.live,m.old,m.size));
    free(j);free(m.live);free(current.data);
    return 0;
}

static int sfs_select_projection(const char *current_path,const char *expected_path,int empty_only,
                                 int save_native_fixture) {
    DollyBlockSource *input=NULL,*oracle=NULL,*view=NULL;
    assert(dolly_block_open_file(current_path,&input)==DOLLY_BLOCK_OK &&
           dolly_block_open_file(expected_path,&oracle)==DOLLY_BLOCK_OK);
    DollyRdb *rdb=malloc(sizeof(*rdb));assert(rdb);
    assert(dolly_rdb_scan(input,0,512,16,rdb)==DOLLY_RDB_OK && rdb->partition_count);
    const DollyPartition *part=&rdb->partitions[0];
    const DollyVetLayout layout={part->start_bytes,part->length_bytes,512u,
                                 part->reserved_blocks,part->dos_type};
    DollyUnformatSfsReview review;
    assert(dolly_unformat_sfs_open_projection(input,&layout,NULL,&view,&review)==DOLLY_UNFORMAT_SFS_READY &&
           review.count==9u && !strcmp(review.directory,"OldTree"));
    dolly_block_close(view);view=NULL;
    uint32_t first=0,second=0,empty=0;
    for(unsigned i=0;i<review.count;++i) {
        const char *name=review.names+review.files[i].name_offset;
        if(!strcmp(name,"Ref00.bin"))first=review.files[i].object;
        if(!strcmp(name,"Ref01.bin"))second=review.files[i].object;
        if(!strcmp(name,"Empty.bin"))empty=review.files[i].object;
    }
    assert(first>=6u && first<second && second<empty && empty==21u);
    const DollyUnformatSfsSelection wanted[]={{empty,"Empty.bin"},{first,"Ref00.bin"}};
    const DollyUnformatSfsSelection reordered[]={wanted[1],wanted[0]};
    const DollyUnformatSfsSelection duplicate[]={wanted[0],wanted[0]};
    const DollyUnformatSfsSelection wrong[]={{empty,"Ref00.bin"},wanted[1]};
    const DollyUnformatSfsSelection absent[]={{99,"Absent.bin"},wanted[1]};
    const DollyVetHooks stop={NULL,stop_now,NULL};
    assert(dolly_unformat_sfs_select_projection(input,&layout,NULL,wanted,0,&view,&review)==
           DOLLY_UNFORMAT_SFS_REFUSED && !view && !review.count);
    assert(dolly_unformat_sfs_select_projection(input,&layout,NULL,duplicate,2u,&view,&review)==
           DOLLY_UNFORMAT_SFS_REFUSED && !view && !review.count);
    assert(dolly_unformat_sfs_select_projection(input,&layout,NULL,wrong,2u,&view,&review)==
           DOLLY_UNFORMAT_SFS_REFUSED && !view && !review.count);
    assert(dolly_unformat_sfs_select_projection(input,&layout,NULL,absent,2u,&view,&review)==
           DOLLY_UNFORMAT_SFS_REFUSED && !view && !review.count);
    assert(dolly_unformat_sfs_select_projection(input,&layout,&stop,wanted,2u,&view,&review)==
           DOLLY_UNFORMAT_SFS_STOPPED && !view && !review.count);
    for(unsigned i=0;i<(empty_only?1u:2u);++i) {
        assert(dolly_unformat_sfs_select_projection(input,&layout,NULL,i?reordered:wanted,
                   empty_only?1u:2u,&view,&review)==DOLLY_UNFORMAT_SFS_READY);
        assert(view && review.count==(empty_only?1u:2u));
        assert(review.files[review.count-1u].object==empty &&
               !review.files[review.count-1u].logical_bytes);
        if(!empty_only)assert(review.files[0].object==first && review.files[0].logical_bytes==32768u);
        const uint64_t size=dolly_block_size(view);
        assert(size==dolly_block_size(oracle));
        for(uint64_t at=0;at<size;at+=512u) {
            unsigned char have[512],want[512];
            assert(dolly_block_read(view,at,have,sizeof(have)).status==DOLLY_BLOCK_OK &&
                   dolly_block_read(oracle,at,want,sizeof(want)).status==DOLLY_BLOCK_OK &&
                   !memcmp(have,want,sizeof(have)));
        }
        dolly_block_close(view);view=NULL;
    }
    File current=load(current_path),expected=load(expected_path);
    Mock m={.old=current.data,.ref=expected.data,.size=current.bytes,.allow_store=1};
    assert(m.size==expected.bytes && m.size==dolly_block_size(input));
    m.live=malloc(m.size);assert(m.live);memcpy(m.live,m.old,m.size);
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j));assert(j);
    const DollyUnformatReferenceOffline off={{&m,idle,flush,read_sector,write_sector},exclusive,read_aligned};
    void *iff=NULL;size_t bytes=0;
    const unsigned count=empty_only?1u:2u;
    assert(dolly_unformat_sfs_select_prepare(&off,m.size,identity,1u,wanted,count,NULL,
               j,&iff,&bytes,&review)==DOLLY_UNFORMAT_REFERENCE_READY && iff &&
           j->count==(empty_only?6u:9u) && !m.writes);
    DollyUnformatResumeIff parsed;
    assert(dolly_unformat_resume_iff_decode(iff,bytes,&parsed) &&
           parsed.engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT);
    DollyUnformatReferenceJournal *again=malloc(sizeof(*again));assert(again);
    assert(dolly_unformat_reference_iff_journal(iff,bytes,again) && again->count==j->count);
    free(again);
    m.guard_at=layout.start;m.guard_end=layout.start+layout.length;
    m.saved_packet=malloc(bytes);assert(m.saved_packet);m.packet_bytes=bytes;
    memcpy(m.saved_packet,iff,bytes);
    int offer=-1;
    const DollyVetHooks after_write={&m,guarded_stop,NULL};
    #define SFS_SEL(mode,receipt,hooks,pkt) dolly_unformat_sfs_select_execute(&off,m.size,identity, \
        pkt,bytes,DOLLY_UNFORMAT_REFERENCE_##mode,receipt,&m,hooks,&offer)
    unsigned char *altered=malloc(bytes),*payload=malloc(parsed.payload_size);
    assert(altered && payload);
    memcpy(payload,parsed.payload,parsed.payload_size);
    assert(!memcmp(payload,"DUS1",4u) && payload[11]==count &&
           payload[15]==(empty_only?empty:first) && payload[19]==10u);
    payload[15]=(unsigned char)(empty_only?first:second);
    memcpy(payload+20,empty_only?"Ref00.bin":"Ref01.bin",10u);
    const DollyUnformatResumeIff false_view={parsed.start,parsed.length,parsed.original_dos_type,
         parsed.engine,parsed.original_sector,parsed.final_sector,payload,parsed.payload_size};
    assert(dolly_unformat_resume_iff_encode(&false_view,altered,bytes));
    memcpy(m.saved_packet,altered,bytes);
    assert(SFS_SEL(APPLY,volatile_approve,NULL,altered)==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
    memcpy(m.saved_packet,iff,bytes);
    assert(SFS_SEL(APPLY,volatile_approve,NULL,iff)==DOLLY_VET_SECTOR_VERIFIED && !offer &&
           m.writes==j->count+2u && m.unmarked_at==m.writes && !memcmp(m.live,m.ref,m.size));
    const DollyUnformatLocalRestartChoice restart={.keep=wanted,.count=count};
    check_local_restart(&m,&off,j,iff,bytes,DOLLY_UNFORMAT_RESUME_SFS_SELECT,&restart);
    for(unsigned stop_at=1;stop_at<=j->count+1u;++stop_at) {
        set_prefix(&m,j,0u);m.stop_at=stop_at;
        assert(SFS_SEL(APPLY,volatile_approve,&after_write,iff)==DOLLY_VET_SECTOR_UNCERTAIN &&
               offer && !m.unmarked_at && m.writes==stop_at);
        if(save_native_fixture && stop_at==2u) {
            save_fixture("InterruptedSFS.hdf",m.live,m.size);
            save_fixture("selected-sfs.iff",iff,bytes);
        }
        unsigned char *prefix=malloc(m.size);assert(prefix);memcpy(prefix,m.live,m.size);
        memcpy(m.saved_packet,altered,bytes);
        m.writes=m.authorized=0;
        assert(SFS_SEL(RESUME,store,NULL,altered)==DOLLY_VET_SECTOR_REFUSED &&
               !m.writes && !offer && !memcmp(m.live,prefix,m.size));
        memcpy(m.saved_packet,iff,bytes);
        assert(SFS_SEL(RESUME,store,NULL,iff)==DOLLY_VET_SECTOR_VERIFIED &&
               !memcmp(m.live,m.ref,m.size));
        memcpy(m.live,prefix,m.size);m.writes=m.authenticated=m.unmarked_at=0;
        assert(SFS_SEL(UNDO,store,NULL,iff)==DOLLY_VET_SECTOR_VERIFIED &&
               !memcmp(m.live,m.old,m.size));
        free(prefix);
    }
    #undef SFS_SEL
    printf("SFS selective DURF: Apply and %u cold Stop, Resume and Undo cases verified.\n",j->count+1u);
    free(j);free(iff);free(altered);free(payload);free(m.saved_packet);free(m.live);
    free(current.data);free(expected.data);
    free(rdb);dolly_block_close(oracle);dolly_block_close(input);
    puts("SFS selection matches independent oracle; empty, wrong identity, duplicate and Stop checked.");
    return 0;
}

int main(int argc,char **argv) {
    if(argc>=4 && (!strcmp(argv[1],"--sfs-select-mixed") || !strcmp(argv[1],"--sfs-select-empty"))) {
        assert(argc==4 || (argc==5 && !strcmp(argv[4],"--save-native-fixture")));
        return sfs_select_projection(argv[2],argv[3],!strcmp(argv[1],"--sfs-select-empty"),argc==5);
    }
    if(argc==3 && !strcmp(argv[1],"--pfs-omit-last"))return refuse_last_pfs_file(argv[2]);
    if(argc>=4 && !strcmp(argv[1],"--local")) {
        assert(argc==4 || (argc==5 && !strcmp(argv[4],"--save-native-fixture")));
        return local_test(argv[2],argv[3],argc==5,0,0,0);
    }
    if(argc>=4 && !strcmp(argv[1],"--pfs-omit-empty")) {
        assert(argc==4 || (argc==5 && !strcmp(argv[4],"--save-native-fixture")));
        return local_test(argv[2],argv[3],argc==5,0,1,1u);
    }
    if(argc>=4 && !strcmp(argv[1],"--pfs-omit-pair")) {
        assert(argc==4 || (argc==5 && !strcmp(argv[4],"--save-native-fixture")));
        return local_test(argv[2],argv[3],argc==5,0,1,3u);
    }
    if(argc==4 && !strcmp(argv[1],"--pfs-omit-fragmented"))return local_test(argv[2],argv[3],0,0,1,2u);
    if(argc==4 && !strcmp(argv[1],"--local-pfs-mixed-review"))return local_test(argv[2],argv[3],0,0,1,0);
    if(argc==4 && !strcmp(argv[1],"--local-sfs"))return local_test(argv[2],argv[3],0,1,0,0);
    if(argc==4 && !strcmp(argv[1],"--local-sfs-empty"))return local_test(argv[2],argv[3],0,1,1,0);
    assert(argc==3 || (argc==4 && !strcmp(argv[3],"2")));
    const unsigned part=argc==4?2u:1u;
    File current=load(argv[1]),reference=load(argv[2]);
    assert(current.bytes==reference.bytes);
    Mock m={.old=current.data,.ref=reference.data,.size=current.bytes,.allow_store=1};
    m.live=malloc(m.size);
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j)),*decoded=malloc(sizeof(*decoded));
    assert(m.live && j && decoded);
    memcpy(m.live,m.old,m.size);
    DollyBlockSource *ref=NULL;
    assert(dolly_block_open_backend(reference.bytes,read_file,leave_open,&reference,&ref)==DOLLY_BLOCK_OK);
    const DollyUnformatReferenceOffline off={{&m,idle,flush,read_sector,write_sector},exclusive,read_aligned};
    const DollyVetHooks stop={NULL,stop_now,NULL};
    assert(dolly_unformat_reference_prepare(&off,m.size,identity,part,ref,&stop,j)==DOLLY_UNFORMAT_REFERENCE_STOPPED);
    assert(!j->count && !m.writes);
    if(part==2u) {
        assert(dolly_unformat_reference_prepare(&off,m.size,identity,1u,ref,NULL,j)==
               DOLLY_UNFORMAT_REFERENCE_REFUSED && !j->count && !m.writes);
        m.live[m.size-1u]^=1u; /* Even an unrelated partition must match the reference. */
        assert(dolly_unformat_reference_prepare(&off,m.size,identity,part,ref,NULL,j)==
               DOLLY_UNFORMAT_REFERENCE_REFUSED && !j->count && !m.writes);
        m.live[m.size-1u]^=1u;
    }
    assert(dolly_unformat_reference_prepare(&off,m.size,identity,part,ref,NULL,j)==DOLLY_UNFORMAT_REFERENCE_READY);
    assert(j->count>=3u && !m.writes && !memcmp(m.live,m.old,m.size));

    const size_t n=dolly_unformat_reference_journal_size(j);
    unsigned char *packet=malloc(n),*forge=malloc(n);
    m.saved_packet=malloc(n);m.packet_bytes=n;
    assert(packet && forge && m.saved_packet && n);
    assert(dolly_unformat_reference_journal_encode(j,packet,n) &&
           dolly_unformat_reference_journal_decode(packet,n,decoded) &&
           dolly_unformat_reference_journal_encode(decoded,forge,n) && !memcmp(packet,forge,n));
    assert(!dolly_unformat_reference_journal_decode(packet,n-1u,decoded));
    #define EXEC(mode,bytes) dolly_unformat_reference_execute(&off,m.size,identity,ref,(bytes),n,(mode),store,&m,NULL)
    #define APPLY DOLLY_UNFORMAT_REFERENCE_APPLY
    #define RESUME DOLLY_UNFORMAT_REFERENCE_RESUME
    #define UNDO DOLLY_UNFORMAT_REFERENCE_UNDO
    #define EXACT(val) assert(!memcmp(m.live,(val),m.size))
    memcpy(forge,packet,n);forge[n-1u]^=1u;
    assert(EXEC(APPLY,forge)==DOLLY_VET_SECTOR_REFUSED);
    assert(!m.persisted && !m.writes);
    unsigned char wrong_id[32];
    memcpy(wrong_id,identity,sizeof(wrong_id));wrong_id[31]=7u;
    assert(dolly_unformat_reference_execute(&off,m.size,wrong_id,ref,packet,n,APPLY,store,&m,NULL)==
           DOLLY_VET_SECTOR_REFUSED);
    m.allow_store=0;
    assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_REFUSED);
    assert(!m.persisted && !m.writes);
    m.allow_store=1;m.break_lock=1;
    assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_REFUSED);
    assert(m.online && !m.writes);
    set_prefix(&m,j,0u);m.mutate_at_receipt=1;
    assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);
    assert(m.live[m.size-1u]!=(m.old[m.size-1u]));
    set_prefix(&m,j,0u);m.packet_mutate=1;
    memcpy(forge,packet,n);
    assert(EXEC(APPLY,forge)==DOLLY_VET_SECTOR_REFUSED && !m.writes);

    set_prefix(&m,j,0u);
    memcpy(forge,packet,n);forge[160u+8u+512u+17u]^=1u;
    dolly_sha256_once(forge,n-32u,forge+n-32u);
    memcpy(m.saved_packet,forge,n); /* Simulated receipt cannot cure invented bytes. */
    assert(dolly_unformat_reference_journal_decode(forge,n,decoded));
    assert(EXEC(RESUME,forge)==DOLLY_VET_SECTOR_REFUSED);
    assert(!m.writes && !m.authenticated);EXACT(m.old);
    reference.data[reference.bytes-1u]^=1u;
    assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);
    reference.data[reference.bytes-1u]^=1u;
    m.live[m.size-1u]^=1u;
    assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);
    set_prefix(&m,j,0u);
    const DollyVetRootChecksumPlan *second=&j->patches[1];
    memcpy(m.live+second->offset,second->after,512u); /* Non-prefix mix. */
    memcpy(m.saved_packet,packet,n);
    assert(EXEC(UNDO,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);

    set_prefix(&m,j,0u);
    assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_VERIFIED && m.writes==j->count);EXACT(m.ref);
    m.persisted=m.writes=0; /* Cold operation carries only the authorized serialized record. */
    assert(EXEC(UNDO,packet)==DOLLY_VET_SECTOR_VERIFIED && m.writes==j->count);EXACT(m.old);

    set_prefix(&m,j,0u);
    const DollyVetHooks after_write={&m,stop_after_write,NULL};
    assert(dolly_unformat_reference_execute(&off,m.size,identity,ref,packet,n,APPLY,store,&m,&after_write)==
           DOLLY_VET_SECTOR_UNCERTAIN);
    assert(m.writes==1u);
    m.persisted=m.writes=0;
    assert(EXEC(UNDO,packet)==DOLLY_VET_SECTOR_VERIFIED && m.writes==1u);EXACT(m.old);

    const unsigned step=m.size>1024u*1024u?(j->count-1u):1u;
    for(unsigned depth=0;depth<=j->count;depth+=step) {
        set_prefix(&m,j,depth);
        if(depth)assert(EXEC(APPLY,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);
        assert(EXEC(RESUME,packet)==DOLLY_VET_SECTOR_VERIFIED && m.writes==j->count-depth);
        EXACT(m.ref);
        set_prefix(&m,j,depth);
        assert(EXEC(UNDO,packet)==DOLLY_VET_SECTOR_VERIFIED && m.writes==depth);
        EXACT(m.old);
    }
    const unsigned faults[]={1u,j->count/2u,j->count};
    const unsigned slots=m.size>1024u*1024u?1u:3u;
    for(unsigned direction=0;direction<2u;++direction)
        for(unsigned slot=0;slot<slots;++slot)for(Fault f=BEFORE;f<=FLUSH;++f) {
            const unsigned write=faults[slot],i=direction?j->count-write:write-1u;
            set_prefix(&m,j,direction?j->count:0u);
            const DollyVetRootChecksumPlan *p=&j->patches[i];
            unsigned torn=0;
            while(torn<512u && p->before[torn]!=p->after[torn])++torn;
            assert(torn<512u);
            m.torn_byte=p->offset+torn;m.fail_at=write;m.fault=f;
            assert(EXEC(direction?UNDO:APPLY,packet)==DOLLY_VET_SECTOR_UNCERTAIN);
            assert(m.writes==write);
            m.writes=m.fail_at=m.persisted=m.authenticated=0;m.fault=NONE;
            if(f==TORN) {
                assert(EXEC(UNDO,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);
                assert(EXEC(RESUME,packet)==DOLLY_VET_SECTOR_REFUSED && !m.writes);
            } else {
                assert(EXEC(UNDO,packet)==DOLLY_VET_SECTOR_VERIFIED);
                EXACT(m.old);
            }
        }

    /* Guarded DURF approval covers the exact envelope, not merely its
     * payload. Full-file comparisons include the RDB and neighbors. */
    m.guard_at=j->layout.start;
    m.guard_end=j->layout.start+j->layout.length;
    const unsigned char *o=m.old+m.guard_at;
    const uint32_t type=(uint32_t)o[0]<<24|(uint32_t)o[1]<<16|(uint32_t)o[2]<<8|o[3];
    const DollyUnformatResumeIff env={j->layout.start,j->layout.length,type,
        DOLLY_UNFORMAT_RESUME_DUR1,m.old+m.guard_at,m.ref+m.guard_at,packet,n};
    const size_t envelope_bytes=dolly_unformat_resume_iff_size(&env);
    unsigned char *envelope=malloc(envelope_bytes),*other=malloc(envelope_bytes);
    free(m.saved_packet);m.saved_packet=malloc(envelope_bytes);m.packet_bytes=envelope_bytes;
    assert(envelope_bytes && envelope && other && m.saved_packet);
    assert(dolly_unformat_resume_iff_encode(&env,envelope,envelope_bytes));
    void *built=NULL;size_t built_size=0;
    const int is_sfs=(type&UINT32_C(0xffffff00))==UINT32_C(0x53465300);
    assert(dolly_unformat_reference_build_iff(j,ref,&built,&built_size));
    assert(built_size==envelope_bytes && !memcmp(built,envelope,built_size));
    DollyUnformatResumeIff parsed;
    assert(dolly_unformat_resume_iff_decode(built,built_size,&parsed) &&
           parsed.original_dos_type==type &&
           !memcmp(parsed.original_sector,m.old+m.guard_at,512u) &&
           !memcmp(parsed.final_sector,m.ref+m.guard_at,512u));
    *decoded=*j;
    if(is_sfs)decoded->patches[decoded->count-1u].before[0]^=1u;
    else reference.data[m.guard_at]^=1u;
    void *invalid=built;size_t invalid_n=built_size;
    assert(!dolly_unformat_reference_build_iff(decoded,ref,&invalid,&invalid_n) && !invalid && !invalid_n);
    if(!is_sfs)reference.data[m.guard_at]^=1u;
    free(built);
    int offer=-1;
    const DollyVetHooks live_stop={&m,guarded_stop,NULL};
    #define GUARDED(mode,hooks,blob) dolly_unformat_reference_execute_guarded(&off,m.size,identity,ref,(blob),m.packet_bytes,(mode),store,&m,(hooks),&offer)
    set_prefix(&m,j,0u);
    assert(GUARDED(APPLY,&stop,envelope)==DOLLY_VET_SECTOR_REFUSED && !offer && !m.writes);
    EXACT(m.old);
    assert(GUARDED(APPLY,NULL,envelope)==DOLLY_VET_SECTOR_VERIFIED && !offer);
    assert(m.writes==j->count+2u && m.unmarked_at==m.writes);EXACT(m.ref);
    m.persisted=m.writes=0;
    assert(GUARDED(RESUME,NULL,envelope)==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
    EXACT(m.ref);

    const unsigned stop_slots[]={1u,j->count/2u,j->count,j->count+1u};
    for(unsigned t=0;t<sizeof(stop_slots)/sizeof(*stop_slots);++t) {
        set_prefix(&m,j,0u);
        m.stop_at=stop_slots[t];
        assert(GUARDED(APPLY,&live_stop,envelope)==DOLLY_VET_SECTOR_UNCERTAIN && offer);
        assert(m.writes==m.stop_at && !m.unmarked_at && !memcmp(m.live+m.guard_at,"ABRT",4u));
        if(t==0) {
            assert(!memcmp(m.live,m.old,(size_t)m.guard_at));
            assert(!memcmp(m.live+m.guard_at+4,m.old+m.guard_at+4,m.size-(size_t)m.guard_at-4u));
            memcpy(other,envelope,envelope_bytes);other[envelope_bytes-1u]^=1u;
            assert(GUARDED(RESUME,NULL,other)==DOLLY_VET_SECTOR_REFUSED && !offer);
            assert(m.writes==m.stop_at);
            m.live[m.guard_at+9u]^=1u;
            assert(GUARDED(RESUME,NULL,envelope)==DOLLY_VET_SECTOR_REFUSED && !offer);
            assert(m.writes==m.stop_at);
            m.live[m.guard_at+9u]^=1u;
        }
        m.persisted=m.writes=0;
        assert(GUARDED(t==1u?UNDO:RESUME,NULL,envelope)==DOLLY_VET_SECTOR_VERIFIED && !offer);
        assert(m.unmarked_at==m.writes && m.authenticated);
        EXACT(t==1u?m.old:m.ref);
    }
    set_prefix(&m,j,0u);
    m.fault=BEFORE;m.fail_at=j->count+2u;
    assert(GUARDED(APPLY,NULL,envelope)==DOLLY_VET_SECTOR_UNCERTAIN && !offer);
    assert(!memcmp(m.live+m.guard_at,"ABRT",4u));
    m.writes=m.fail_at=m.persisted=0;m.fault=NONE;
    assert(GUARDED(RESUME,NULL,envelope)==DOLLY_VET_SECTOR_VERIFIED && m.writes==1u);
    EXACT(m.ref);
    set_prefix(&m,j,0u);
    m.fault=FLUSH;m.fail_at=1u;
    assert(GUARDED(APPLY,NULL,envelope)==DOLLY_VET_SECTOR_UNCERTAIN && !offer && m.writes==1u);
    assert(!memcmp(m.live+m.guard_at,"ABRT",4u));

    set_prefix(&m,j,0u);
    memcpy(m.saved_packet,envelope,envelope_bytes); /* In this call: memory-only approval. */
    #define VOLATILE(hooks) dolly_unformat_reference_apply_volatile(&off,m.size,identity,ref, \
        envelope,envelope_bytes,volatile_approve,&m,(hooks),&offer)
    m.allow_store=0;
    assert(VOLATILE(NULL)==DOLLY_VET_SECTOR_REFUSED && !offer && !m.writes && !m.authorized);
    EXACT(m.old);
    m.allow_store=1;
    assert(VOLATILE(NULL)==DOLLY_VET_SECTOR_VERIFIED && !offer &&
           m.authorized==1u && !m.persisted && !m.authenticated && m.unmarked_at==m.writes);
    EXACT(m.ref);
    set_prefix(&m,j,0u);
    m.stop_at=j->count+1u; /* Filesystem body is restored but sector zero still bears ABRT. */
    assert(VOLATILE(&live_stop)==DOLLY_VET_SECTOR_UNCERTAIN && offer &&
           m.writes==m.stop_at && m.authorized==1u && !m.persisted && !m.unmarked_at);
    assert(!memcmp(m.live+m.guard_at,"ABRT",4u) &&
           !memcmp(m.live+m.guard_at+4u,m.ref+m.guard_at+4u,508u));
    m.writes=m.authorized=0;
    m.saved_packet[envelope_bytes-1u]^=1u;
    assert(GUARDED(RESUME,NULL,envelope)==DOLLY_VET_SECTOR_REFUSED && !m.writes && !offer);
    m.saved_packet[envelope_bytes-1u]^=1u;
    assert(GUARDED(RESUME,NULL,envelope)==DOLLY_VET_SECTOR_VERIFIED &&
           m.writes==1u && !offer && m.authenticated);
    EXACT(m.ref);

    check_persistence(&m,j,ref,envelope,envelope_bytes);
    free(envelope);free(other);
    printf("DUR1 mock validated %u exact patches for %08lx; normalized preimage, cold resume/undo and refusal cases passed.\n",
           j->count,(unsigned long)j->layout.dos_type);
    dolly_block_close(ref);free(current.data);free(reference.data);free(m.live);
    free(packet);free(forge);free(m.saved_packet);free(j);free(decoded);
    return 0;
}
