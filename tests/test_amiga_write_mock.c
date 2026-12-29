#include "dolly_amiga_write.h"
#include "dolly_clone_names.h"
#include "amiga_mock_exec.h"
#include "dolly_io_plan.h"
#include <assert.h>
#include <string.h>

static unsigned calls;
static UWORD commands[3];
static UWORD fault;
static int skip_read_data;
static uint64_t dma_address=0x10000;
static uint64_t expected_offset=1024;
static size_t expected_bytes=512;
static int expected_nsd64;
static unsigned char saved[1024],bounce[1024];

enum { RDB_SECTORS=4, RDB_BYTES=512, PART=1 };
typedef enum RdbFault {
    RDB_CLEAN, RDB_BUSY_BEFORE_WRITE, RDB_PREFLIGHT_FLUSH, RDB_CHANGED_BEFORE_WRITE,
    RDB_WRITE_REJECTED, RDB_SHORT_WRITE, RDB_FLUSH_FAILED, RDB_READ_FAILED,
    RDB_READ_WITHOUT_DATA, RDB_FINAL_MISMATCH, RDB_BUSY_DURING_ROLLBACK,
    RDB_BUSY_AFTER_ROLLBACK_CHECK,
    RDB_OTHER_SECTOR_CHANGED, RDB_ROLLBACK_WRITE_FAILED, RDB_CHANGED_AFTER_ROLLBACK
} RdbFault;
static struct {
    unsigned char disk[RDB_SECTORS][RDB_BYTES];
    unsigned writes,flushes,reads_of_new_part,idle_checks;
    RdbFault fault;
    int active,skip_reads;
} rdb;

uint64_t dolly_mock_dma_address(void) { return dma_address; }

static LONG rdb_io(struct IOStdReq *request) {
    assert(!request->io_Flags && !request->io_Error && !request->io_Actual);
    if(request->io_Command==CMD_UPDATE) {
        assert(!request->io_Data && !request->io_Offset && !request->io_Length);
        ++rdb.flushes;
        if(rdb.fault==RDB_PREFLIGHT_FLUSH && rdb.flushes==1)return -1;
        if(rdb.fault==RDB_FLUSH_FAILED && rdb.writes==1)return -1;
        if(rdb.fault==RDB_CHANGED_BEFORE_WRITE && rdb.flushes==1)rdb.disk[0][0]^=1u;
        return 0;
    }
    assert(request->io_Data==bounce && request->io_Length==RDB_BYTES);
    assert(request->io_Offset%RDB_BYTES==0);
    const unsigned sector=request->io_Offset/RDB_BYTES;
    assert(sector<RDB_SECTORS);
    if(request->io_Command==CMD_WRITE) {
        assert(sector==PART);
        ++rdb.writes;
        size_t bytes=RDB_BYTES;
        if((rdb.writes==1 && (rdb.fault==RDB_SHORT_WRITE ||
            rdb.fault>=RDB_BUSY_DURING_ROLLBACK)) ||
           (rdb.writes==2 && rdb.fault==RDB_ROLLBACK_WRITE_FAILED))bytes/=2;
        memcpy(rdb.disk[PART],bounce,bytes);
        if((rdb.writes==1 && rdb.fault==RDB_OTHER_SECTOR_CHANGED) ||
           (rdb.writes==2 && rdb.fault==RDB_CHANGED_AFTER_ROLLBACK))rdb.disk[0][0]^=1u;
        request->io_Actual=bytes;
        return 0;
    }
    assert(request->io_Command==CMD_READ);
    request->io_Actual=RDB_BYTES;
    if(rdb.skip_reads)return 0;
    if(sector==PART && rdb.writes==1) {
        ++rdb.reads_of_new_part;
        if(rdb.fault==RDB_READ_WITHOUT_DATA)return 0;
        if(rdb.fault==RDB_READ_FAILED)return -1;
    }
    memcpy(bounce,rdb.disk[sector],RDB_BYTES);
    if(sector==PART && rdb.writes==1 && rdb.reads_of_new_part==2 &&
       rdb.fault==RDB_FINAL_MISMATCH)bounce[0]^=1u;
    return 0;
}

LONG DoIO(struct IORequest *io) {
    struct IOStdReq *request=(struct IOStdReq *)io;
    if(rdb.active)return rdb_io(request);
    assert(calls<3);
    commands[calls++]=request->io_Command;
    assert(request->io_Flags==0 && request->io_Error==0);
    if(request->io_Command==CMD_UPDATE) {
        assert(!request->io_Data && !request->io_Length && !request->io_Offset &&
               !request->io_Actual);
        return fault==CMD_UPDATE?-1:0;
    }
    assert(request->io_Offset==(uint32_t)expected_offset &&
           request->io_Actual==(uint32_t)(expected_offset>>32) &&
           request->io_Length==expected_bytes);
    assert(request->io_Data==bounce);
    if(request->io_Command==(expected_nsd64?DOLLY_NSCMD_TD_WRITE64:CMD_WRITE)) {
        memcpy(saved,bounce,expected_bytes);
        request->io_Actual=expected_bytes-(fault==request->io_Command);
    } else {
        assert(request->io_Command==(expected_nsd64?DOLLY_NSCMD_TD_READ64:CMD_READ));
        if(!skip_read_data)memcpy(bounce,saved,expected_bytes);
        if(fault==CMD_READ)bounce[0]^=1;
        request->io_Actual=expected_bytes;
    }
    return 0;
}

static int rdb_idle(void *context) {
    assert(context==&rdb);
    ++rdb.idle_checks;
    return !(rdb.fault==RDB_BUSY_BEFORE_WRITE && rdb.idle_checks==2) &&
           !(rdb.fault==RDB_BUSY_DURING_ROLLBACK && rdb.writes) &&
           !(rdb.fault==RDB_BUSY_AFTER_ROLLBACK_CHECK && rdb.idle_checks==4);
}

static void test_reviewed_rdb_snapshot(void) {
    struct IOStdReq request;
    unsigned char reviewed[sizeof(rdb.disk)];
    const DollyAmigaWriteTarget target={
        &request,bounce,sizeof(bounce),sizeof(reviewed),0,sizeof(reviewed),512,512,0x00fffffe,2,0,0
    };
    memset(&rdb,0,sizeof(rdb));
    rdb.active=1;
    memset(reviewed,0x33,sizeof(reviewed));
    memcpy(rdb.disk,reviewed,sizeof(reviewed));
    assert(dolly_amiga_rdb_snapshot_matches(&target,reviewed,sizeof(reviewed)));
    /* A different LSEG payload can retain the same additive checksum. */
    ++rdb.disk[2][27];
    --rdb.disk[2][31];
    assert(!dolly_amiga_rdb_snapshot_matches(&target,reviewed,sizeof(reviewed)));
    memcpy(rdb.disk,reviewed,sizeof(reviewed));
    rdb.disk[PART][192]^=1u;
    assert(!dolly_amiga_rdb_snapshot_matches(&target,reviewed,sizeof(reviewed)));
    memcpy(rdb.disk,reviewed,sizeof(reviewed));
    rdb.skip_reads=1;
    assert(!dolly_amiga_rdb_snapshot_matches(&target,reviewed,sizeof(reviewed)));
    assert(!rdb.writes && !rdb.flushes);
    rdb.active=0;
}

static void test_rdb_commit(void) {
    const struct {
        RdbFault fault;
        DollyRdbCommitStatus status;
        unsigned writes;
    } cases[]={
        {RDB_CLEAN,DOLLY_RDB_COMMIT_VERIFIED,1},
        {RDB_BUSY_BEFORE_WRITE,DOLLY_RDB_COMMIT_BUSY_OR_CHANGED,0},
        {RDB_PREFLIGHT_FLUSH,DOLLY_RDB_COMMIT_FLUSH_UNAVAILABLE,0},
        {RDB_CHANGED_BEFORE_WRITE,DOLLY_RDB_COMMIT_BUSY_OR_CHANGED,0},
        {RDB_WRITE_REJECTED,DOLLY_RDB_COMMIT_REJECTED,0},
        {RDB_SHORT_WRITE,DOLLY_RDB_COMMIT_ROLLED_BACK,2},
        {RDB_FLUSH_FAILED,DOLLY_RDB_COMMIT_ROLLED_BACK,2},
        {RDB_READ_FAILED,DOLLY_RDB_COMMIT_ROLLED_BACK,2},
        {RDB_READ_WITHOUT_DATA,DOLLY_RDB_COMMIT_ROLLED_BACK,2},
        {RDB_FINAL_MISMATCH,DOLLY_RDB_COMMIT_ROLLED_BACK,2},
        {RDB_BUSY_DURING_ROLLBACK,DOLLY_RDB_COMMIT_RECOVERY_REQUIRED,1},
        {RDB_BUSY_AFTER_ROLLBACK_CHECK,DOLLY_RDB_COMMIT_RECOVERY_REQUIRED,1},
        {RDB_OTHER_SECTOR_CHANGED,DOLLY_RDB_COMMIT_RECOVERY_REQUIRED,1},
        {RDB_ROLLBACK_WRITE_FAILED,DOLLY_RDB_COMMIT_RECOVERY_REQUIRED,2},
        {RDB_CHANGED_AFTER_ROLLBACK,DOLLY_RDB_COMMIT_RECOVERY_REQUIRED,2},
    };
    struct IOStdReq request;
    unsigned char original[sizeof(rdb.disk)],replacement[RDB_BYTES];
    const DollyAmigaWriteTarget target={
        &request,bounce,sizeof(bounce),sizeof(original),0,sizeof(original),512,512,0x00fffffe,2,0,0
    };
    for(unsigned sector=0;sector<RDB_SECTORS;++sector)
        memset(original+sector*RDB_BYTES,sector+1u,RDB_BYTES);
    memset(replacement,0xa5,sizeof(replacement));
    for(size_t i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
        memset(&rdb,0,sizeof(rdb));
        memcpy(rdb.disk,original,sizeof(original));
        rdb.active=1;
        rdb.fault=cases[i].fault;
        dma_address=rdb.fault==RDB_WRITE_REJECTED?0x1000000u:0x10000u;
        const DollyRdbCommitResult result=dolly_amiga_commit_rdb_part(&target,original,
                            sizeof(original),PART,replacement,rdb_idle,&rdb);
        assert(result.status==cases[i].status && rdb.writes==cases[i].writes);
        if(rdb.fault==RDB_WRITE_REJECTED)assert(!rdb.flushes && !rdb.idle_checks);
        if(rdb.fault!=RDB_CHANGED_BEFORE_WRITE && rdb.fault!=RDB_OTHER_SECTOR_CHANGED &&
           rdb.fault!=RDB_CHANGED_AFTER_ROLLBACK) {
            for(unsigned sector=0;sector<RDB_SECTORS;++sector)
                if(sector!=PART)assert(!memcmp(rdb.disk[sector],original+sector*RDB_BYTES,RDB_BYTES));
        }
        if(result.status==DOLLY_RDB_COMMIT_VERIFIED) {
            assert(result.part_verified && result.final_verified==RDB_SECTORS);
            assert(!memcmp(rdb.disk[PART],replacement,sizeof(replacement)));
        }
        if(result.status==DOLLY_RDB_COMMIT_ROLLED_BACK)
            assert(!memcmp(rdb.disk,original,sizeof(original)));
        if(rdb.fault==RDB_FINAL_MISMATCH)
            assert(result.part_verified && result.final_verified==PART);
    }
    rdb.active=0;
    dma_address=0x10000u;
}

static void test_volume_label_write(void) {
    struct IOStdReq request;
    unsigned char root[512];
    char label[32];
    uint32_t sum=0,seal;
    unsigned i;
    DollyAmigaWriteTarget target={
        &request,bounce,sizeof(bounce),8192,2048,4096,512,512,0x00fffffe,2,0,0
    };
    memset(saved,0,sizeof(saved));
    saved[3]=2;
    memset(saved+312,0xff,4);
    saved[511]=1;
    memcpy(saved+432,"\4Work",5);
    for(i=0;i<512;i+=4)
        sum+=(uint32_t)saved[i]<<24 | (uint32_t)saved[i+1]<<16 |
             (uint32_t)saved[i+2]<<8 | saved[i+3];
    seal=0u-sum;
    for(i=0;i<4;++i)saved[20+i]=(unsigned char)(seal>>(24u-8u*i));

    expected_offset=3072;
    assert(dolly_amiga_write_target_read(&target,expected_offset,root,sizeof(root)).status==DOLLY_BLOCK_OK);
    assert(calls==1 && commands[0]==CMD_READ);
    assert(dolly_clone_rename(DOLLY_CLONE_VOLUME_NAME,root,sizeof(root),"Work","Copy_of_Work"));
    calls=0;
    assert(dolly_amiga_write_batch(&target,1024,root,sizeof(root),1)==DOLLY_WRITE_VERIFIED);
    assert(calls==3 && commands[0]==CMD_WRITE && commands[1]==CMD_UPDATE && commands[2]==CMD_READ);
    assert(dolly_clone_read_name(DOLLY_CLONE_VOLUME_NAME,saved,512,label));
    assert(!strcmp(label,"Copy_of_Work"));
    calls=0;
    expected_offset=1024;
}

int main(void) {
    struct IOStdReq request;
    unsigned char input[512],crossing[1024];
    static unsigned char large_dma[4096],large_input[4096];
    const DollyAmigaWriteTarget large_sector={
        &request,large_dma,sizeof(large_dma),4096,0,4096,4096,4096,0x00fffffe,2,0,0
    };
    DollyAmigaWriteTarget target={
        &request,bounce,sizeof(bounce),2048,512,1024,512,512,0x00fffffe,2,0,0
    };
    test_reviewed_rdb_snapshot();
    test_rdb_commit();
    test_volume_label_write();
    assert(calls==0);
    assert(dolly_amiga_write_target_read(&large_sector,0,large_input,sizeof(large_input)).status==
           DOLLY_BLOCK_EINVAL);
    assert(dolly_amiga_write_batch(&large_sector,0,large_input,sizeof(large_input),1)==
           DOLLY_WRITE_REJECTED);
    assert(calls==0);
    memset(input,0xa5,sizeof(input));
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),0)==DOLLY_WRITE_COMPLETE);
    assert(calls==2 && commands[0]==CMD_WRITE && commands[1]==CMD_UPDATE);
    assert(memcmp(input,saved,sizeof(input))==0);
    calls=0;
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),1)==DOLLY_WRITE_VERIFIED);
    assert(calls==3 && commands[0]==CMD_WRITE && commands[1]==CMD_UPDATE &&
           commands[2]==CMD_READ);
    calls=0;
    assert(dolly_amiga_write_batch(&target,1024,input,sizeof(input),1)==DOLLY_WRITE_REJECTED);
    assert(dolly_amiga_write_batch(&target,512,bounce,sizeof(bounce),0)==DOLLY_WRITE_REJECTED);
    dma_address=0x1000000;
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),0)==DOLLY_WRITE_REJECTED);
    assert(calls==0);
    dma_address=0x10000;
    fault=CMD_WRITE;
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),1)==DOLLY_WRITE_FAILED);
    assert(calls==1);
    calls=0;
    fault=CMD_UPDATE;
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),1)==DOLLY_WRITE_FLUSH_FAILED);
    assert(calls==2);
    calls=0;
    fault=CMD_READ;
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),1)==DOLLY_WRITE_MISMATCH);
    assert(calls==3);
    calls=0;
    fault=0;
    skip_read_data=1;
    assert(dolly_amiga_write_batch(&target,512,input,sizeof(input),1)==DOLLY_WRITE_MISMATCH);
    assert(calls==3);
    calls=0;
    skip_read_data=0;
    target.start=UINT64_C(0xfffffe00);
    target.length=2048;
    target.capacity=target.start+target.length;
    target.max_transfer=1024;
    memset(crossing,0xa5,sizeof(crossing));
    expected_offset=target.start;
    expected_bytes=sizeof(crossing);
    assert(dolly_amiga_write_batch(&target,0,crossing,sizeof(crossing),1)==DOLLY_WRITE_REJECTED);
    assert(calls==0);
    target.nsd64=1;
    expected_bytes=sizeof(input);
    assert(dolly_amiga_write_batch(&target,0,input,sizeof(input),1)==DOLLY_WRITE_VERIFIED);
    assert(calls==3 && commands[0]==CMD_WRITE && commands[2]==CMD_READ);
    calls=0;
    expected_bytes=sizeof(crossing);
    expected_nsd64=1;
    assert(dolly_amiga_write_batch(&target,0,crossing,sizeof(crossing),1)==DOLLY_WRITE_VERIFIED);
    assert(calls==3 && commands[0]==DOLLY_NSCMD_TD_WRITE64 &&
           commands[1]==CMD_UPDATE && commands[2]==DOLLY_NSCMD_TD_READ64);
    calls=0;
    expected_offset=UINT64_C(0x100000200);
    expected_bytes=sizeof(input);
    assert(dolly_amiga_write_batch(&target,1024,input,sizeof(input),1)==DOLLY_WRITE_VERIFIED);
    assert(calls==3);
    calls=0;
    fault=DOLLY_NSCMD_TD_WRITE64;
    assert(dolly_amiga_write_batch(&target,1024,input,sizeof(input),1)==DOLLY_WRITE_FAILED);
    assert(calls==1 && commands[0]==DOLLY_NSCMD_TD_WRITE64);
    return 0;
}
