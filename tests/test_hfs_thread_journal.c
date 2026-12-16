#include "dolly_hfs_thread_journal.h"
#include "dolly_sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NDEBUG
#include <assert.h>

enum { S=512, J=DOLLY_HFS_THREAD_JOURNAL_BYTES };
typedef struct Fixture {
    unsigned char *data;
    size_t bytes;
    unsigned char journal[J];
    unsigned writes,load_calls,lose_lease_after,fail_flush_after;
    uint64_t order[2];
} Fixture;

static DollyBlockReadResult reader(void *opaque,uint64_t off,void *buf,size_t n) {
    Fixture *f=opaque;
    memcpy(buf,f->data+(size_t)off,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static void no_close(void *opaque) {(void)opaque;}
static int alive(void *opaque) {
    Fixture *f=opaque;
    return !f->lose_lease_after || f->writes<f->lose_lease_after;
}
static int load(void *opaque,void *buf,size_t n) {
    Fixture *f=opaque;
    assert(n==J);++f->load_calls;
    memcpy(buf,f->journal,n);
    return 1;
}
static int write_sync(void *opaque,uint64_t off,const void *buf) {
    Fixture *f=opaque;
    assert(!(off%S) && off+S<=f->bytes && f->writes<2u);
    f->order[f->writes++]=off;
    memcpy(f->data+(size_t)off,buf,S);
    return !f->fail_flush_after || f->writes<f->fail_flush_after;
}
static unsigned char *slurp(const char *path,size_t bytes) {
    FILE *f=fopen(path,"rb");
    unsigned char *data=malloc(bytes);
    assert(f && data && fread(data,1,bytes,f)==bytes && getc(f)==EOF);
    assert(!fclose(f));
    return data;
}
static void verify(const char *before,const char *after,const char *journal) {
    Fixture f={.bytes=819200};
    f.data=slurp(before,f.bytes);
    unsigned char *initial=slurp(before,f.bytes),*expected=slurp(after,f.bytes),*iff=slurp(journal,J);
    DollyBlockSource *source=NULL;
    DollyHfsThreadJournal decoded,prepared,wrong;
    DollyHfsThreadIo io={&f,alive,load,write_sync};
    assert(dolly_block_open_backend(f.bytes,reader,no_close,&f,&source)==DOLLY_BLOCK_OK);
    assert(dolly_hfs_thread_journal_decode(iff,J,&decoded));
    assert(!dolly_hfs_thread_journal_prepare(source,&prepared));
    unsigned char rebuilt[J];
    assert(dolly_hfs_thread_journal_encode(&prepared,rebuilt,J));
    assert(!memcmp(rebuilt,iff,J));
    const uint64_t h=(uint64_t)decoded.header_sector*S,l=(uint64_t)decoded.leaf_sector*S;
    assert(h!=l);
    for(unsigned state=0;state<4;++state) {
        for(int undo=0;undo<2;++undo) {
            memcpy(f.data,initial,f.bytes);
            memcpy(f.journal,iff,J);
            if(state&1u)memcpy(f.data+h,decoded.after[0],S);
            if(state&2u)memcpy(f.data+l,decoded.after[1],S);
            unsigned mask=99;
            assert(!dolly_hfs_thread_journal_admit(source,&decoded,&mask) && mask==state);
            f.writes=f.load_calls=0;
            const char *why;
            assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,undo,&why)==DOLLY_HFS_THREAD_DONE && !why);
            unsigned required=state^(undo?0u:3u);
            assert(f.writes==(unsigned)((required&1u)!=0)+(unsigned)((required&2u)!=0));
            assert(!memcmp(f.data,undo?initial:expected,f.bytes) && f.load_calls==1u);
            if(f.writes==2u)assert(f.order[0]==(undo?h:l) && f.order[1]==(undo?l:h));
        }
    }
    memcpy(f.data,initial,f.bytes);
    memcpy(f.journal,iff,J);
    f.writes=0;
    f.journal[100]^=1u;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,0,NULL)==DOLLY_HFS_THREAD_REFUSED && !f.writes);
    memcpy(f.journal,iff,J);
    f.data[123]^=1u;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,0,NULL)==DOLLY_HFS_THREAD_REFUSED && !f.writes);
    f.data[123]^=1u;
    f.data[h+123]^=1u;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,0,NULL)==DOLLY_HFS_THREAD_REFUSED && !f.writes);
    f.data[h+123]^=1u;
    /* Authenticated-style modification: even a valid codec checksum does
     * not let a forged postimage alter the target or pass semantic admission. */
    wrong=decoded;
    wrong.after[1][123]^=1u;
    assert(dolly_hfs_thread_journal_encode(&wrong,f.journal,J));
    assert(dolly_hfs_thread_journal_replay(source,&wrong,&io,0,NULL)==DOLLY_HFS_THREAD_REFUSED && !f.writes);
    assert(!memcmp(f.data,initial,f.bytes));
    memcpy(f.journal,iff,J);
    f.lose_lease_after=1u;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,0,NULL)==DOLLY_HFS_THREAD_INTERRUPTED && f.writes==1u);
    assert(f.order[0]==l && memcmp(f.data,initial,f.bytes) && memcmp(f.data,expected,f.bytes));
    f.writes=0;f.lose_lease_after=0;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,0,NULL)==DOLLY_HFS_THREAD_DONE && f.writes==1u);
    assert(f.order[0]==h && !memcmp(f.data,expected,f.bytes));
    f.writes=0;f.fail_flush_after=1u;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,1,NULL)==DOLLY_HFS_THREAD_UNVERIFIED && f.writes==1u);
    f.writes=0;f.fail_flush_after=0;
    assert(dolly_hfs_thread_journal_replay(source,&decoded,&io,1,NULL)==DOLLY_HFS_THREAD_DONE && f.writes==1u);
    assert(!memcmp(f.data,initial,f.bytes));

    for(unsigned i=0;i<J;++i) {
        assert(!dolly_hfs_thread_journal_decode(iff,i,&wrong));
        iff[i]^=0x01u;
        assert(!dolly_hfs_thread_journal_decode(iff,J,&wrong));
        iff[i]^=0x01u;
    }
    /* Re-sign invalid geometry/version to prove structural validation. */
    iff[23]=2u;
    dolly_sha256_once(iff,2140,iff+2148);
    assert(!dolly_hfs_thread_journal_decode(iff,J,&wrong));
    iff[23]=1u;
    memcpy(iff+36,iff+40,4u);
    dolly_sha256_once(iff,2140,iff+2148);
    assert(!dolly_hfs_thread_journal_decode(iff,J,&wrong));
    dolly_block_close(source);
    free(iff);free(expected);free(initial);free(f.data);
}
int main(int argc,char **argv) {
    assert(argc==4);
    verify(argv[1],argv[2],argv[3]);
    puts("HFTX v1 golden codec, all half-applied state replays, durable/lease/geometry/semantic refusals passed.");
    return 0;
}
