#include "dolly_hfs_audit.h"
#include <assert.h>
#include <string.h>

enum { SECTOR=512, MAP=3, DATA=19, LIMIT=65535 };
typedef struct SparseVolume {
    unsigned char mdb[SECTOR];
    unsigned char map[16*SECTOR];
    uint32_t total;
    int bad_sector;
    unsigned reads;
} SparseVolume;

static void put16(unsigned char *p,uint32_t n) {
    p[0]=(unsigned char)(n>>8);p[1]=(unsigned char)n;
}
static void put32(unsigned char *p,uint32_t n) {
    put16(p,n>>16);put16(p+2,n);
}
static uint64_t image_bytes(const SparseVolume *f) {
    return (uint64_t)(DATA+f->total+2u)*SECTOR;
}
static int present(const SparseVolume *f,uint32_t bit) {
    return (f->map[bit/8u]&(0x80u>>(bit%8u)))!=0;
}
static void mark(SparseVolume *f,uint32_t from,uint32_t to) {
    for(uint32_t bit=from;bit<to;++bit)
        f->map[bit/8u]|=(unsigned char)(0x80u>>(bit%8u));
}
static DollyBlockReadResult read_sparse(void *context,uint64_t offset,void *out,size_t bytes) {
    SparseVolume *f=context;
    if(offset%SECTOR || bytes!=SECTOR)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    ++f->reads;
    const uint64_t sector=offset/SECTOR;
    if(sector==(uint64_t)f->bad_sector)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    if(sector==2u || offset==image_bytes(f)-2u*SECTOR)memcpy(out,f->mdb,SECTOR);
    else if(sector>=MAP && sector<DATA)memcpy(out,f->map+(sector-MAP)*SECTOR,SECTOR);
    else return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,SECTOR};
}
static void close_sparse(void *context) {(void)context;}

int main(void) {
    SparseVolume f={.bad_sector=-1};
    DollyHfsAudit report;
    DollyBlockSource *source=NULL;
    put16(f.mdb,0x4244);put16(f.mdb+10,0x0100);put16(f.mdb+14,MAP);
    put32(f.mdb+20,SECTOR);put16(f.mdb+28,DATA);
    /* One metadata extent occupies only middle bits in a byte; the
     * other starts in the previous sector and ends in a partial byte. */
    put32(f.mdb+130,3u*SECTOR);put16(f.mdb+134,2);put16(f.mdb+136,3);
    put32(f.mdb+146,11u*SECTOR);put16(f.mdb+150,4093);put16(f.mdb+152,11);
    uint32_t seed=0x4519u;
    for(unsigned n=0;n<160u;++n) {
        f.total=n<128u?4104u+n%16u:LIMIT-(n%16u);
        put16(f.mdb+18,f.total);
        for(unsigned b=0;b<sizeof(f.map);++b) {
            seed=1664525u*seed+1013904223u;
            f.map[b]=n%4u==0?0u:n%4u==1?0xffu:(unsigned char)(seed>>24);
        }
        mark(&f,2,5);
        mark(&f,4093,4104);
        for(uint32_t p=f.total;p<(f.total+7u)/8u*8u;++p)
            mark(&f,p,p+1u); /* Undeclared padding can never be allocated. */
        const unsigned missing[]={2,4,4093,4095,4096,4103};
        unsigned clear=missing[(n/2u)%(sizeof(missing)/sizeof(*missing))];
        if(n%2u)f.map[clear/8u]&=(unsigned char)~(0x80u>>(clear%8u));
        unsigned allocated=0,last=0;
        for(uint32_t k=0;k<f.total;++k)
            if(present(&f,k)) {
                ++allocated;
                last=k+1u;
            }
        put16(f.mdb+34,f.total-allocated);
        assert(dolly_block_open_backend(image_bytes(&f),read_sparse,close_sparse,&f,&source)==DOLLY_BLOCK_OK);
        f.reads=0;
        const DollyHfsAuditStatus expected=n%2u?DOLLY_HFS_AUDIT_ISSUES:DOLLY_HFS_AUDIT_OK;
        assert(dolly_hfs_audit(source,0,image_bytes(&f),&report)==expected);
        assert(report.issues==(n%2u?DOLLY_HFS_METADATA_MARKED_FREE:0u));
        assert(report.allocated_blocks==allocated && report.free_blocks==f.total-allocated);
        assert(report.last_allocated_plus_one==last && f.reads==2u+(f.total+4095u)/4096u);
        f.bad_sector=MAP+1;
        assert(dolly_hfs_audit(source,0,image_bytes(&f),&report)==DOLLY_HFS_AUDIT_READ_ERROR);
        f.bad_sector=-1;
        dolly_block_close(source);
    }
    return 0;
}
