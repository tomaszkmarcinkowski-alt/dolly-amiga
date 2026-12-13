#ifndef DOLLY_AMIGA_HFS_MDB_COMMIT_H
#define DOLLY_AMIGA_HFS_MDB_COMMIT_H
#include "dolly_block_target.h"

enum { HFS_MDB_SECTOR=512, HFS_MDB_DEFINED=162 };
typedef struct HfsFileMdbEdit {
    uint64_t offset;
    unsigned first,limit;
    unsigned char before[HFS_MDB_SECTOR],after[HFS_MDB_SECTOR];
} HfsFileMdbEdit;

typedef enum DollyHfsMdbOutcome {
    DOLLY_HFS_MDB_BLOCKED,
    DOLLY_HFS_MDB_WRITE_REJECTED,
    DOLLY_HFS_MDB_VERIFIED,
    DOLLY_HFS_MDB_ROLLED_BACK,
    DOLLY_HFS_MDB_RECOVERY_REQUIRED
} DollyHfsMdbOutcome;

typedef struct DollyHfsMdbIo {
    void *context;
    int (*safe)(void *,int restoring);
    DollyBlockWriteStatus (*write)(void *,uint64_t,const unsigned char *);
    int (*audit)(void *);
} DollyHfsMdbIo;

/* Caller supplies a validated plan against the same bounded target. A
 * driver can modify bytes before reporting failure, so include even failed
 * writes in rollback, except for a pre-I/O rejection. */
static inline DollyHfsMdbOutcome dolly_hfs_commit_mdb(
    const DollyHfsMdbIo *io,const HfsFileMdbEdit edits[2],unsigned pending) {
    unsigned attempted=0;
    if(!pending || (pending&~3u))return DOLLY_HFS_MDB_BLOCKED;
    for(unsigned i=2;i--;)if(pending&(1u<<i)) {
        if(!io->safe(io->context,0)) {
            if(!attempted)return DOLLY_HFS_MDB_BLOCKED;
            goto rollback;
        }
        const DollyBlockWriteStatus status=io->write(io->context,edits[i].offset,edits[i].after);
        if(status!=DOLLY_WRITE_REJECTED)attempted|=1u<<i;
        if(status!=DOLLY_WRITE_VERIFIED) {
            if(!attempted)return DOLLY_HFS_MDB_WRITE_REJECTED;
            goto rollback;
        }
    }
    if(io->safe(io->context,0) && io->audit(io->context))return DOLLY_HFS_MDB_VERIFIED;
rollback:;
    int restored=1;
    for(unsigned i=0;i<2;++i)if(attempted&(1u<<i)) {
        if(!io->safe(io->context,1) ||
           io->write(io->context,edits[i].offset,edits[i].before)!=DOLLY_WRITE_VERIFIED)restored=0;
    }
    return restored?DOLLY_HFS_MDB_ROLLED_BACK:DOLLY_HFS_MDB_RECOVERY_REQUIRED;
}
#endif
