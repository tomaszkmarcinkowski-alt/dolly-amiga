#include "dolly_amiga_source.h"
#include "dolly_read_salvage.h"
#include "amiga_mock_exec.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct Fixture { DollyBlockSource *source; unsigned zeros; uint64_t zero_offset; } Fixture;
static void dma(DollyDmaStatus s,const char *msg,void *data){(void)s;(void)msg;(void)data;assert(0);}
static DollyBlockReadResult read_blocks(void *ctx,uint64_t off,void *buf,size_t len) {
    return dolly_block_read(((Fixture *)ctx)->source,off,buf,len);
}
static void on_zero(void *ctx,uint64_t offset,DollyBlockStatus status){
    Fixture *f=ctx;
    assert(status==DOLLY_BLOCK_EIO || status==DOLLY_BLOCK_ESHORT);
    ++f->zeros;f->zero_offset=offset;
}
static void fault_case(int code,DollyBlockStatus expected,int attempts,int retries,int zeros) {
    const uint64_t base=UINT64_C(0x100000200);
    uint32_t retry_count=0;
    unsigned char guard[2050];
    Fixture f={0};
    DollyAmigaDeviceOptions opts={.device_name="mock.device",.capacity_bytes=UINT64_C(0x200000000),
      .physical_block_bytes=512,.max_transfer_bytes=1024,.dma_address_mask=0x00fffffe,
      .dma_alignment=2,.dma_profile_verified=1,.require_24bit_dma=1,.report_dma_problem=dma,
      .retry_limit=2,.retry_count=&retry_count};
    dolly_mock_set_nsd(1);
    assert(dolly_amiga_open_device(&opts,&f.source)==DOLLY_BLOCK_OK);
    dolly_mock_read_error_at(base+1024,code);
    memset(guard,0x77,sizeof guard);
    DollyBlockReadResult result=dolly_read_salvage(read_blocks,&f,base,guard+1,2048,512,on_zero);
    fprintf(stderr,"code=%d status=%d prefix=%zu reads=%d retries=%u zero=%u\n",
            code,result.status,result.bytes_read,dolly_mock_read_count(),retry_count,f.zeros);
    assert(result.status==expected && result.bytes_read==(zeros?2048:1024));
    assert(dolly_mock_read_count()==attempts && retry_count==(unsigned)retries);
    assert(f.zeros==(unsigned)zeros);
    if(zeros)assert(f.zero_offset==base+1024);
    assert(guard[0]==0x77 && guard[2049]==0x77);
    for(unsigned i=0;i<2048;i++) {
        unsigned char want=i<1024 || (zeros && i>=1536)?(unsigned char)((base+i)&255):
            zeros?0:0x77;
        assert(guard[i+1]==want);
    }
    dolly_block_close(f.source);
}
static void scsi_case(int mode,DollyBlockStatus expected,int attempts,int zeros) {
    const uint64_t base=UINT64_C(0x100000200);
    uint32_t retry_count=0;
    unsigned char guard[514];
    Fixture f={0};
    DollyAmigaDeviceOptions opts={.device_name="mock.device",.capacity_bytes=UINT64_C(0x200000000),
      .physical_block_bytes=512,.max_transfer_bytes=1024,.dma_address_mask=0x00fffffe,
      .dma_alignment=2,.dma_profile_verified=1,.require_24bit_dma=1,.report_dma_problem=dma,
      .required_read_end=base+512,.verified_uae_ide=1,.retry_limit=2,.retry_count=&retry_count};
    dolly_mock_set_nsd(0);
    assert(dolly_amiga_open_device(&opts,&f.source)==DOLLY_BLOCK_OK);
    dolly_mock_read_fault(-1,mode);
    memset(guard,0x77,sizeof guard);
    DollyBlockReadResult r=dolly_read_salvage(read_blocks,&f,base,guard+1,512,512,on_zero);
    fprintf(stderr,"SCSI mode=%d status=%d prefix=%zu reads=%d retries=%u zero=%u\n",
            mode,r.status,r.bytes_read,dolly_mock_read_count(),retry_count,f.zeros);
    assert(r.status==expected && r.bytes_read==(zeros?512:0));
    assert(dolly_mock_read_count()==attempts && retry_count==(unsigned)(attempts-1));
    assert(f.zeros==(unsigned)zeros);
    if(zeros)assert(f.zero_offset==base);
    assert(guard[0]==0x77 && guard[513]==0x77);
    for(unsigned i=1;i<=512;i++)assert(guard[i]==(zeros?0:0x77));
    dolly_block_close(f.source);
}
int main(void) {
    fault_case(HFERR_SelTimeout,DOLLY_BLOCK_EDEVICE,2,0,0);
    fault_case(TDERR_BadSecSum,DOLLY_BLOCK_OK,8,4,1);
    fault_case(TDERR_NoSecHdr,DOLLY_BLOCK_OK,8,4,1);
    fault_case(IOERR_SELFTEST,DOLLY_BLOCK_EDEVICE,2,0,0);
    fault_case(TDERR_PostReset,DOLLY_BLOCK_EDEVICE,2,0,0);
    fault_case(TDERR_NoMem,DOLLY_BLOCK_ENOMEM,2,0,0);
    fault_case(TDERR_DiskChanged,DOLLY_BLOCK_EDEVICE,2,0,0);
    fault_case(IOERR_NOCMD,DOLLY_BLOCK_EUNSUPPORTED,2,0,0);
    fault_case(IOERR_BADADDRESS,DOLLY_BLOCK_EINVAL,2,0,0);
    fault_case(HFERR_NoBoard,DOLLY_BLOCK_EDEVICE,2,0,0);
    fault_case(HFERR_DMA,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(HFERR_Phase,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(HFERR_Parity,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(HFERR_BadStatus,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(TDERR_NotSpecified,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(TDERR_SeekError,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(TDERR_BadSecPreamble,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(99,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    fault_case(0,DOLLY_BLOCK_EAMBIGUOUS,4,2,0);
    scsi_case(1,DOLLY_BLOCK_EAMBIGUOUS,3,0);
    scsi_case(3,DOLLY_BLOCK_EUNSUPPORTED,1,0);
    scsi_case(4,DOLLY_BLOCK_OK,3,1);
    scsi_case(5,DOLLY_BLOCK_EAMBIGUOUS,3,0);
    scsi_case(6,DOLLY_BLOCK_EAMBIGUOUS,3,0);
    scsi_case(7,DOLLY_BLOCK_OK,3,1);
    scsi_case(8,DOLLY_BLOCK_EAMBIGUOUS,3,0);
    return 0;
}
