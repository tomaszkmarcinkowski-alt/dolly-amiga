#include "dolly_hfs_plus.h"
#include <assert.h>
#include <string.h>

/* Sparse, native-shaped wrapper: exercise bitmap sector boundaries without
 * allocating or storing the 96 MiB image. Only the addressed sectors exist. */
enum {
    SECTOR=512, FIRST=18, BLOCKS=49129, UNIT=2048, BITMAP=3, AREA=17,
    INNER=AREA*SECTOR+FIRST*UNIT, SPAN=BLOCKS*UNIT,
    OUTER=AREA*SECTOR+(FIRST+BLOCKS+4)*UNIT+2*SECTOR
};
typedef struct Fixture {
    unsigned char mdb[SECTOR],plus[SECTOR];
    int missing,flat;
    unsigned reads;
} Fixture;

static void put16(unsigned char *p,unsigned v) {
    p[0]=(unsigned char)(v>>8);p[1]=(unsigned char)v;
}
static void put32(unsigned char *p,unsigned v) {
    put16(p,v>>16);put16(p+2,v);
}
static void put_fork(unsigned char *p,unsigned bytes,unsigned start,unsigned count) {
    put32(p+4,bytes);put32(p+12,count);put32(p+16,start);put32(p+20,count);
}

static DollyBlockReadResult read_fixture(void *context,uint64_t offset,void *out,size_t bytes) {
    Fixture *f=context;
    unsigned char *p=out;
    if(offset%SECTOR || bytes!=SECTOR)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    ++f->reads;
    if(f->flat) {
        if(offset!=2*SECTOR && offset!=SPAN-2*SECTOR)
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        memcpy(p,f->plus,SECTOR);
    }else if(offset==2*SECTOR || offset==OUTER-2*SECTOR)memcpy(p,f->mdb,SECTOR);
    else if(offset==INNER+2*SECTOR || offset==INNER+SPAN-2*SECTOR)memcpy(p,f->plus,SECTOR);
    else if(offset/SECTOR>=BITMAP && offset/SECTOR<AREA) {
        memset(p,0xff,SECTOR);
        if(f->missing>=0) {
            unsigned bit=(unsigned)f->missing;
            if(BITMAP+bit/(8*SECTOR)==offset/SECTOR)
                p[(bit%(8*SECTOR))/8u]&=(unsigned char)~(0x80u>>(bit%8u));
        }
    }else return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,SECTOR};
}

static void close_fixture(void *context) {(void)context;}

int main(void) {
    Fixture f={.missing=-1};
    DollyBlockSource *source=NULL;
    DollyHfsPlusHeaders out;
    put16(f.mdb,0x4244);put32(f.mdb+2,1);put16(f.mdb+10,0x8300);
    put16(f.mdb+14,BITMAP);put16(f.mdb+18,FIRST+BLOCKS+4);put32(f.mdb+20,UNIT);
    put16(f.mdb+28,AREA);put16(f.mdb+124,0x482b);put16(f.mdb+126,FIRST);
    put16(f.mdb+128,BLOCKS);
    put16(f.plus,0x482b);put16(f.plus+2,4);put32(f.plus+4,0x100);
    put32(f.plus+16,1);put32(f.plus+40,SECTOR);put32(f.plus+44,SPAN/SECTOR);
    put_fork(f.plus+112,(SPAN/SECTOR+7)/8,3,49);
    put_fork(f.plus+192,SECTOR,52,1);put_fork(f.plus+272,SECTOR,53,1);
    assert(dolly_block_open_backend(OUTER,read_fixture,close_fixture,&f,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_hfs_plus_read_conversion_headers(source,0,OUTER,&out));
    assert(out.volume_start==INNER && out.volume_bytes==SPAN && f.reads==16u);
    const int bits[]={0,FIRST-1,FIRST,FIRST+1,23,24,4095,4096,4097,
                      FIRST+BLOCKS-2,FIRST+BLOCKS-1,FIRST+BLOCKS};
    for(unsigned i=0;i<sizeof(bits)/sizeof(*bits);++i) {
        f.missing=bits[i];
        const char *why=dolly_hfs_plus_read_conversion_headers(source,0,OUTER,&out);
        if(bits[i]<FIRST || bits[i]>=FIRST+BLOCKS)assert(!why);
        else assert(why && strstr(why,"Unverified HFS wrapper"));
    }
    dolly_block_close(source);
    f.flat=1;f.reads=0;
    assert(dolly_block_open_backend(SPAN,read_fixture,close_fixture,&f,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_hfs_plus_read_conversion_headers(source,0,SPAN,&out));
    assert(out.volume_start==0 && out.volume_bytes==SPAN && f.reads==2u);
    dolly_block_close(source);
    return 0;
}
