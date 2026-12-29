#include "dolly_read_salvage.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
typedef struct Mock {
    unsigned reads,zeros,bad_mask,stop_sector;
    unsigned zeroed[8];
    int short_prefix;
} Mock;
enum { SECTOR=512, SECTORS=6 };
static DollyBlockReadResult read_blocks(void *opaque,uint64_t offset,void *buffer,size_t bytes) {
    Mock *m=opaque;
    size_t done=0;
    ++m->reads;
    while(done<bytes) {
        unsigned n=(unsigned)((offset+done)/SECTOR);
        if(n==m->stop_sector)return (DollyBlockReadResult){DOLLY_BLOCK_EDEVICE,done};
        if(m->bad_mask&(1u<<n)) {
            memset((unsigned char *)buffer+done,0x99,SECTOR);
            return (DollyBlockReadResult){m->short_prefix?DOLLY_BLOCK_ESHORT:DOLLY_BLOCK_EIO,done};
        }
        memset((unsigned char *)buffer+done,n+1,SECTOR);
        done+=SECTOR;
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}
static void on_zero(void *opaque,uint64_t offset,DollyBlockStatus status) {
    Mock *m=opaque;
    assert(dolly_read_retryable(status));
    m->zeroed[m->zeros++]=(unsigned)(offset/SECTOR);
}
int main(void) {
    unsigned char buf[SECTORS*SECTOR];
    Mock m={.bad_mask=(1u<<2)|(1u<<4),.stop_sector=99};
    DollyBlockReadResult r=dolly_read_salvage(read_blocks,&m,0,buf,sizeof(buf),SECTOR,on_zero);
    assert(r.status==DOLLY_BLOCK_OK && r.bytes_read==sizeof(buf));
    assert(m.reads==5 && m.zeros==2 && m.zeroed[0]==2 && m.zeroed[1]==4);
    for(unsigned i=0;i<sizeof(buf);++i) {
        unsigned n=i/SECTOR;
        assert(buf[i]==((m.bad_mask&(1u<<n))?0:n+1));
    }
    m=(Mock){.bad_mask=1u<<3,.stop_sector=99,.short_prefix=1};
    r=dolly_read_salvage(read_blocks,&m,3*SECTOR,buf,SECTOR,SECTOR,on_zero);
    assert(r.status==DOLLY_BLOCK_OK && r.bytes_read==SECTOR && m.reads==1 && m.zeros==1);
    for(unsigned i=0;i<SECTOR;i++)assert(buf[i]==0);
    m=(Mock){.bad_mask=1u<<1,.stop_sector=3};
    r=dolly_read_salvage(read_blocks,&m,0,buf,sizeof(buf),SECTOR,on_zero);
    assert(r.status==DOLLY_BLOCK_EDEVICE && r.bytes_read==3*SECTOR && m.zeros==1);
    m=(Mock){.stop_sector=0};
    r=dolly_read_salvage(read_blocks,&m,0,buf,sizeof(buf),SECTOR,on_zero);
    assert(r.status==DOLLY_BLOCK_EDEVICE && m.reads==1 && m.zeros==0);
    m=(Mock){.stop_sector=99};
    r=dolly_read_salvage(read_blocks,&m,0,buf,sizeof(buf),SECTOR,on_zero);
    assert(r.status==DOLLY_BLOCK_OK && m.reads==1 && m.zeros==0);
    r=dolly_read_salvage(read_blocks,&m,1,buf,sizeof(buf),SECTOR,on_zero);
    assert(r.status==DOLLY_BLOCK_EINVAL && m.reads==1);
    puts("Sector salvage checks passed");
    return 0;
}
