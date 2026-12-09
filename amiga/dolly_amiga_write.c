#include "dolly_amiga_write.h"
#include "dolly_dma_policy.h"
#include "dolly_io_plan.h"
#include <string.h>
#ifdef DOLLY_AMIGA_MOCK
#include "amiga_mock_exec.h"
#else
#include <exec/io.h>
#include <proto/exec.h>
#endif

static DollyBlockStatus submit(struct IOStdReq *request,UWORD command,
                              uint64_t offset,void *data,size_t bytes) {
    request->io_Command=command;
    request->io_Flags=0;
    request->io_Error=0;
    request->io_Offset=(uint32_t)offset;
    request->io_Actual=(uint32_t)(offset>>32);
    request->io_Data=data;
    request->io_Length=(ULONG)bytes;
    if(DoIO((struct IORequest *)request) || request->io_Error)
        return DOLLY_BLOCK_EIO;
    return DOLLY_BLOCK_OK;
}

static DollyBlockStatus write_batch(void *opaque,uint64_t offset,const void *data,
                                   size_t bytes,size_t *written) {
    const DollyAmigaWriteTarget *target=opaque;
    DollyIoReadPlan plan;
    DollyBlockStatus status=dolly_io_plan_read(offset,bytes,target->sector_bytes,
                                       target->max_transfer,target->nsd64,&plan);
    if(status!=DOLLY_BLOCK_OK)return status;
    memcpy(target->bounce,data,bytes);
    status=submit(target->request,plan.command==DOLLY_NSCMD_TD_READ64 ?
                  DOLLY_NSCMD_TD_WRITE64 : CMD_WRITE,offset,target->bounce,bytes);
    *written=target->request->io_Actual;
    return status;
}

static DollyBlockStatus flush_batch(void *opaque) {
    const DollyAmigaWriteTarget *target=opaque;
    return submit(target->request,CMD_UPDATE,0,NULL,0);
}

int dolly_amiga_write_target_update(const DollyAmigaWriteTarget *target) {
    return target && target->request && flush_batch((void *)target)==DOLLY_BLOCK_OK;
}

DollyBlockReadResult dolly_amiga_write_target_read(const DollyAmigaWriteTarget *target,
                                       uint64_t offset,void *data,size_t bytes) {
    DollyBlockReadResult result={DOLLY_BLOCK_EINVAL,0};
    DollyIoReadPlan plan;
    if(target->sector_bytes!=512u || !bytes ||
       bytes>target->bounce_bytes || bytes>target->max_transfer ||
       offset>target->capacity || bytes>target->capacity-offset)return result;
    result.status=dolly_io_plan_read(offset,bytes,target->sector_bytes,
                                    target->max_transfer,target->nsd64,&plan);
    if(result.status!=DOLLY_BLOCK_OK)return result;
    result.status=submit(target->request,plan.command,offset,target->bounce,bytes);
    if(result.status!=DOLLY_BLOCK_OK)return result;
    if(target->request->io_Actual!=bytes) {
        result.status=DOLLY_BLOCK_ESHORT;
        return result;
    }
    if(data!=target->bounce)memcpy(data,target->bounce,bytes);
    result.bytes_read=bytes;
    return result;
}

static DollyBlockReadResult read_batch(void *opaque,uint64_t offset,void *data,
                                      size_t bytes) {
    const DollyAmigaWriteTarget *target=opaque;
    unsigned char *buffer=data;
    size_t i;
    /* The DMA buffer still contains the write data. A driver that reports
     * completion without updating it must not get a false match. */
    for(i=0;i<bytes;++i)buffer[i]^=0xffu;
    return dolly_amiga_write_target_read(target,offset,data,bytes);
}

static int dma_buffer_valid(const DollyAmigaWriteTarget *target,size_t bytes) {
#ifdef DOLLY_AMIGA_MOCK
    const uint64_t address=dolly_mock_dma_address();
#else
    const uint64_t address=(uintptr_t)target->bounce;
#endif
    return dolly_dma_check_buffer(address,bytes,target->dma_mask,target->dma_alignment)==DOLLY_DMA_OK;
}

DollyBlockWriteStatus dolly_amiga_write_batch(const DollyAmigaWriteTarget *target,
                       uint64_t offset,const void *data,size_t bytes,int verify) {
    DollyBlockTarget block;
    if(!target || !target->request || !target->bounce || !data || !bytes ||
       bytes>target->bounce_bytes || target->max_transfer>65536u ||
       target->sector_bytes!=512u)
        return DOLLY_WRITE_REJECTED;
    const uintptr_t source=(uintptr_t)data,dma=(uintptr_t)target->bounce;
    if((source<dma?dma-source:source-dma)<bytes || !dma_buffer_valid(target,bytes))
        return DOLLY_WRITE_REJECTED;
    block=(DollyBlockTarget){
        target->capacity,target->start,target->length,target->sector_bytes,
        target->max_transfer,(void *)target,write_batch,flush_batch,read_batch,target->nsd64
    };
    return dolly_block_write(&block,offset,data,bytes,verify,
                             target->bounce,target->bounce_bytes);
}

static int rdb_sector_matches(const DollyAmigaWriteTarget *target,uint64_t offset,
                              const unsigned char *expected) {
    unsigned char *bounce=target->bounce;
    /* Reject successful-looking reads that leave the DMA buffer unchanged. */
    for(size_t i=0;i<target->sector_bytes;++i)bounce[i]=expected[i]^0xffu;
    return dolly_amiga_write_target_read(target,offset,bounce,target->sector_bytes).status==DOLLY_BLOCK_OK &&
           memcmp(bounce,expected,target->sector_bytes)==0;
}

enum { RDB_SECTOR=512 };
static int rdb_target_valid(const DollyAmigaWriteTarget *target,size_t bytes) {
    return target && target->request && target->bounce && !target->start &&
           target->sector_bytes==RDB_SECTOR && bytes && !(bytes%RDB_SECTOR) &&
           target->length==bytes && bytes<=target->capacity &&
           target->max_transfer>=RDB_SECTOR && target->bounce_bytes>=RDB_SECTOR &&
           dma_buffer_valid(target,RDB_SECTOR);
}

int dolly_amiga_rdb_snapshot_matches(const DollyAmigaWriteTarget *target,
                                    const unsigned char *original,size_t bytes) {
    if(!original || !rdb_target_valid(target,bytes))return 0;
    for(size_t pos=0;pos<bytes;pos+=RDB_SECTOR)
        if(!rdb_sector_matches(target,pos,original+pos))return 0;
    return 1;
}

DollyRdbCommitResult dolly_amiga_commit_rdb_part(const DollyAmigaWriteTarget *target,
    const unsigned char *original,size_t bytes,unsigned part,const unsigned char *replacement,
    int (*idle)(void *),void *context) {
    DollyRdbCommitResult result={.status=DOLLY_RDB_COMMIT_REJECTED};
    if(!idle || !original || !replacement || part>=bytes/RDB_SECTOR || !rdb_target_valid(target,bytes))
        return result;
    const size_t offset=(size_t)part*RDB_SECTOR;
    result.status=DOLLY_RDB_COMMIT_BUSY_OR_CHANGED;
    if(!idle(context))return result;
    if(flush_batch((void *)target)!=DOLLY_BLOCK_OK) {
        result.status=DOLLY_RDB_COMMIT_FLUSH_UNAVAILABLE;
        return result;
    }
    if(!dolly_amiga_rdb_snapshot_matches(target,original,bytes))return result;
    if(!idle(context))return result;
    const DollyBlockWriteStatus write=dolly_amiga_write_batch(target,offset,replacement,RDB_SECTOR,1);
    if(write==DOLLY_WRITE_REJECTED) {
        result.status=DOLLY_RDB_COMMIT_REJECTED;
        return result;
    }
    if(write==DOLLY_WRITE_VERIFIED) {
        result.part_verified=1;
        for(size_t pos=0;pos<bytes;pos+=RDB_SECTOR) {
            if(!rdb_sector_matches(target,pos,pos==offset?replacement:original+pos))break;
            ++result.final_verified;
        }
        if(result.final_verified==bytes/RDB_SECTOR) {
            result.status=DOLLY_RDB_COMMIT_VERIFIED;
            return result;
        }
    }
    result.status=DOLLY_RDB_COMMIT_RECOVERY_REQUIRED;
    if(!idle(context))return result;
    for(size_t pos=0;pos<bytes;pos+=RDB_SECTOR)
        if(pos!=offset && !rdb_sector_matches(target,pos,original+pos))return result;
    if(!idle(context) ||
       dolly_amiga_write_batch(target,offset,original+offset,RDB_SECTOR,1)!=DOLLY_WRITE_VERIFIED)
        return result;
    if(!dolly_amiga_rdb_snapshot_matches(target,original,bytes))return result;
    result.status=DOLLY_RDB_COMMIT_ROLLED_BACK;
    return result;
}
