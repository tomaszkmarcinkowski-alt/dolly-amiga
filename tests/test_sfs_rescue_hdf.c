#include "dolly_sfs_rescue_hdf.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SECTOR = 512, FIXTURES = 4, FIRST_SIZE = 72 * SECTOR + 49 };
static const char *const original_names[FIXTURES] = {
    "012345678901234567890123456789-First.bin",
    "012345678901234567890123456789-Second.bin",
    "SameCase.bin",
    "samecase.bin"
};
static const uint32_t file_sizes[FIXTURES] = { FIRST_SIZE, 8194, 512, 157 };

typedef struct Output {
    unsigned char *data;
    size_t size,written;
    unsigned polls,writes,stop_at,fail_at;
} Output;

static uint32_t word(const unsigned char *p,unsigned n) {
    p+=4u*n;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static void check_sum(const unsigned char *p,unsigned n) {
    uint32_t sum=0;
    for(unsigned i=0;i<n;++i)sum+=word(p,i);
    assert(!sum);
}

static const unsigned char *sector_at(const Output *m,uint32_t sector) {
    assert(sector<m->size/SECTOR);
    return m->data+(size_t)sector*SECTOR;
}

static int write_image(void *ctx,uint64_t offset,const void *bytes,size_t n) {
    Output *m=ctx;
    assert(offset==m->written && n && n<=m->size-m->written);
    if(++m->writes==m->fail_at)return 0;
    memcpy(m->data+m->written,bytes,n);
    m->written+=n;
    return 1;
}

static int poll(void *ctx) {
    Output *m=ctx;
    return ++m->polls!=m->stop_at;
}

static unsigned char expected_byte(unsigned file,uint32_t byte) {
    /* Varies on both sides of payload-block and extension boundaries. */
    return (unsigned char)(13u*file+3u*byte+7u*(byte/512u));
}

static int send_file(DollySfsRescueHdf *h,unsigned i) {
    unsigned char chunk[8192];
    for(uint32_t offset=0;offset<file_sizes[i];) {
        uint32_t n=file_sizes[i]-offset;
        if(n>sizeof(chunk))n=sizeof(chunk);
        for(uint32_t j=0;j<n;++j)chunk[j]=expected_byte(i,offset+j);
        if(!dolly_sfs_rescue_hdf_stage(h,i,chunk,n))return 0;
        offset+=n;
    }
    return 1;
}

static unsigned name_hash(const char *name) {
    unsigned h=(unsigned)strlen(name);
    while(*name) {
        unsigned c=(unsigned char)*name++;
        if(c>='a' && c<='z')c-='a'-'A';
        h=(h*13u+c)&2047u;
    }
    return h%72u;
}

typedef struct Volume {
    const Output *image;
    uint32_t start,blocks,root;
} Volume;

static const unsigned char *vol_block(const Volume *v,uint32_t block) {
    assert(block<v->blocks);
    return sector_at(v->image,v->start+block);
}

/* DOS/1 has 127 bitmap words per inline page, serialized in big
 * endian; the bit zero in the first word describes reserved block 2. */
static void expect_allocated(const Volume *v,uint32_t block) {
    enum { BITS_PER_PAGE=127*32 };
    assert(block>=2 && block<v->blocks);
    const unsigned char *root=vol_block(v,v->root);
    uint32_t bit=block-2u, page_index=bit/BITS_PER_PAGE;
    assert(page_index<25u);
    uint32_t page_block=word(root,79u+page_index);
    assert(page_block);
    const unsigned char *bitmap=vol_block(v,page_block);
    check_sum(bitmap,128);
    bit%=BITS_PER_PAGE;
    assert(!(word(bitmap,1u+bit/32u)&(UINT32_C(1)<<(bit%32u))));
}

static Volume open_volume(const Output *m) {
    const unsigned char *rdb=sector_at(m,0);
    assert(word(rdb,0)==UINT32_C(0x5244534b) && word(rdb,4)==SECTOR);
    assert(word(rdb,1)>=5 && word(rdb,1)<=128);
    check_sum(rdb,word(rdb,1));
    const unsigned char *part=sector_at(m,word(rdb,7));
    assert(word(part,0)==UINT32_C(0x50415254) && word(part,4)==UINT32_MAX);
    assert(word(part,1)>=49 && word(part,1)<=128);
    check_sum(part,word(part,1));
    assert(word(part,38)==2 && word(part,48)==UINT32_C(0x444f5301));
    uint32_t per_cyl=word(part,35)*word(part,37);
    assert(per_cyl && word(part,42)>word(part,41));
    Volume v={m,word(part,41)*per_cyl,(word(part,42)-word(part,41)+1u)*per_cyl,0};
    assert(v.start+v.blocks==m->size/SECTOR);
    const unsigned char *boot=vol_block(&v,0);
    assert(word(boot,0)==UINT32_C(0x444f5301));
    v.root=(v.blocks+1u)/2u;
    const unsigned char *root=vol_block(&v,v.root);
    assert(word(root,0)==2 && word(root,3)==72 && word(root,127)==1);
    assert(word(root,78)==UINT32_MAX && !word(root,104));
    expect_allocated(&v,v.root);
    for(unsigned i=79;i<104 && word(root,i);++i)expect_allocated(&v,word(root,i));
    check_sum(root,128);
    return v;
}

static unsigned char *extract(const Volume *v,const char *name,uint32_t *length) {
    const unsigned char *root=vol_block(v,v->root);
    const size_t name_len=strlen(name);
    unsigned chain=0;
    uint32_t header=word(root,6u+name_hash(name));
    const unsigned char *block=NULL;
    while(header) {
        assert(++chain<=FIXTURES+1u);
        expect_allocated(v,header);
        block=vol_block(v,header);
        assert(word(block,0)==2 && word(block,1)==header && word(block,125)==v->root);
        check_sum(block,128);
        if(block[432]==name_len && !memcmp(block+433,name,name_len))break;
        header=word(block,124);
    }
    assert(header && block && word(block,127)==UINT32_MAX-2u);
    *length=word(block,81);
    assert(*length && *length<=(uint64_t)v->blocks*SECTOR);
    unsigned char *payload=calloc(1,(size_t)*length+1u);
    assert(payload);
    uint32_t offset=0;
    do {
        unsigned pointers=word(block,2);
        assert(pointers<=72);
        for(unsigned i=0;i<pointers;++i) {
            uint32_t data=word(block,77u-i);
            assert(data && offset<*length);
            size_t bytes=*length-offset;
            if(bytes>SECTOR)bytes=SECTOR;
            expect_allocated(v,data);
            memcpy(payload+offset,vol_block(v,data),bytes);
            offset+=(uint32_t)bytes;
        }
        uint32_t next=word(block,126);
        if(!next)break;
        assert(offset<*length && pointers==72);
        expect_allocated(v,next);
        block=vol_block(v,next);
        assert(word(block,0)==16 && word(block,1)==next && word(block,125)==header);
        assert(word(block,127)==UINT32_MAX-2u);
        check_sum(block,128);
    } while(1);
    assert(offset==*length);
    return payload;
}

static DollySfsRescueHdf *new_writer(const DollyVetSfsCandidate *const *items,
                                    unsigned count,Output *m) {
    DollySfsRescueHdf *h=NULL;
    assert(!dolly_sfs_rescue_hdf_plan(items,count,&h) && h);
    uint64_t size=dolly_sfs_rescue_hdf_size(h);
    assert(size>=4u*SECTOR && size<=20u*1024u*1024u);
    m->size=(size_t)size;
    m->data=calloc(1,m->size);
    assert(m->data);
    return h;
}

static void verify_metadata_and_payloads(const Output *m) {
    const Volume v=open_volume(m);
    uint32_t length;
    unsigned char *manifest=extract(&v,"Recovery-manifest.txt",&length);
    assert(length && !memchr(manifest,0,length));
    for(unsigned i=0;i<FIXTURES;++i) {
        char target[31];
        assert(snprintf(target,sizeof(target),"item-%02u.unverified",i+1u)>0);
        const char *entry=strstr((char *)manifest,target);
        assert(entry);
        const char *begin=entry;
        while(begin!=(char *)manifest && begin[-1]!='\n')--begin;
        const char *original=strstr(begin,original_names[i]);
        const char *end=strchr(begin,'\n');
        assert(original && (!end || original<end));
        unsigned char *payload=extract(&v,target,&length);
        assert(length==file_sizes[i]);
        for(uint32_t j=0;j<length;++j)assert(payload[j]==expected_byte(i,j));
        free(payload);
    }
    free(manifest);
}

static void test_failures(const DollyVetSfsCandidate *const *items) {
    unsigned char one=0;
    Output m={0};
    DollySfsRescueHdf *h=new_writer(items,FIXTURES,&m);
    assert(dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    assert(!dolly_sfs_rescue_hdf_stage(h,1,&one,1u)); /* Wrong first index. */
    assert(!dolly_sfs_rescue_hdf_stage(h,0,&one,1u)); /* Invalid call poisons the writer. */
    assert(!dolly_sfs_rescue_hdf_finish(h));
    dolly_sfs_rescue_hdf_free(h);free(m.data);

    m=(Output){0};h=new_writer(items,FIXTURES,&m);
    assert(dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    assert(dolly_sfs_rescue_hdf_stage(h,0,&one,1u));
    assert(!dolly_sfs_rescue_hdf_finish(h)); /* Truncated stream. */
    dolly_sfs_rescue_hdf_free(h);free(m.data);

    m=(Output){.stop_at=1};h=new_writer(items,FIXTURES,&m);
    assert(!dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    m.stop_at=0;
    assert(!dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m)); /* Cannot restart cancelled staging. */
    assert(!m.written && !dolly_sfs_rescue_hdf_finish(h));
    dolly_sfs_rescue_hdf_free(h);free(m.data);

    m=(Output){0};h=new_writer(items,FIXTURES,&m);
    assert(dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    m.stop_at=m.polls+1u;
    assert(!send_file(h,0));
    assert(!dolly_sfs_rescue_hdf_finish(h));
    dolly_sfs_rescue_hdf_free(h);free(m.data);

    m=(Output){0};h=new_writer(items,FIXTURES,&m);
    assert(dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    m.fail_at=m.writes+1u;
    int success=1;
    for(unsigned i=0;i<FIXTURES && success;++i)success=send_file(h,i);
    assert(!success || !dolly_sfs_rescue_hdf_finish(h));
    assert(m.written!=m.size);
    dolly_sfs_rescue_hdf_free(h);free(m.data);
}

static void verify_cap_image(const DollyVetSfsCandidate *const *items) {
    Output m={0};
    DollySfsRescueHdf *h=new_writer(items,1u,&m);
    assert(dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    unsigned char chunk[8192];
    memset(chunk,0x6a,sizeof(chunk));
    for(uint32_t offset=0;offset<items[0]->size;offset+=sizeof(chunk))
        assert(dolly_sfs_rescue_hdf_stage(h,0,chunk,sizeof(chunk)));
    assert(dolly_sfs_rescue_hdf_finish(h) && m.written==m.size);
    const Volume v=open_volume(&m);
    const unsigned char *root=vol_block(&v,v.root);
    assert(word(root,80)); /* This case must span multiple inline bitmap pages. */
    uint32_t length=0;
    unsigned char *data=extract(&v,"item-01.unverified",&length);
    assert(length==items[0]->size);
    for(uint32_t i=0;i<length;++i)assert(data[i]==0x6a);
    free(data);
    dolly_sfs_rescue_hdf_free(h);free(m.data);
}

int main(int argc,char **argv) {
    assert(argc==1 || argc==2);
    assert(!strncmp(original_names[0],original_names[1],30));
    assert(strcmp(original_names[0],original_names[1]));
    assert(strcmp(original_names[2],original_names[3]));
    assert(name_hash(original_names[2])==name_hash(original_names[3]));
    DollyVetSfsCandidate candidates[FIXTURES]={{0}};
    const DollyVetSfsCandidate *items[FIXTURES];
    for(unsigned i=0;i<FIXTURES;++i) {
        candidates[i].partition=1;
        candidates[i].container=8;
        candidates[i].size=file_sizes[i];
        candidates[i].evidence=DOLLY_VET_SFS_LINKED;
        strcpy(candidates[i].name,original_names[i]);
        items[i]=&candidates[i];
    }
    candidates[0].evidence=DOLLY_VET_SFS_HISTORICAL;
    DollySfsRescueHdf *h=NULL;
    assert(dolly_sfs_rescue_hdf_plan(items,FIXTURES,&h) && !h);
    candidates[0].evidence=DOLLY_VET_SFS_LINKED;

    /* Sizing refusals must happen in the non-I/O planning phase. */
    const uint64_t cap=UINT64_C(8)*1024u*1024u;
    candidates[0].size=cap+1u;
    assert(dolly_sfs_rescue_hdf_plan(items,1u,&h) && !h);
    candidates[0].size=cap;
    assert(dolly_sfs_rescue_hdf_plan(items,FIXTURES,&h) && !h); /* Aggregate cap. */
    assert(!dolly_sfs_rescue_hdf_plan(items,1u,&h) && h);
    assert(dolly_sfs_rescue_hdf_size(h)>cap);
    dolly_sfs_rescue_hdf_free(h);
    verify_cap_image(items);
    candidates[0].size=file_sizes[0];

    Output m={0};
    h=new_writer(items,FIXTURES,&m);
    assert(dolly_sfs_rescue_hdf_begin(h,write_image,poll,&m));
    for(unsigned i=0;i<FIXTURES;++i)assert(send_file(h,i));
    assert(dolly_sfs_rescue_hdf_finish(h) && m.written==m.size && m.writes);
    verify_metadata_and_payloads(&m);
    if(argc==2) {
        FILE *f=fopen(argv[1],"wb");
        assert(f && fwrite(m.data,1,m.size,f)==m.size && fclose(f)==0);
    }
    dolly_sfs_rescue_hdf_free(h);free(m.data);
    test_failures(items);
    return 0;
}
