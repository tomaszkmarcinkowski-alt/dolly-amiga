#ifndef DOLLY_AMIGA_HFS_MDB_COMMIT_H
#define DOLLY_AMIGA_HFS_MDB_COMMIT_H
#include "dolly_block_target.h"
#include <string.h>

enum { HFS_MDB_SECTOR=512, HFS_MDB_DEFINED=162 };
typedef struct HfsFileMdbEdit {
    uint64_t offset;
    unsigned first,limit;
    unsigned char before[HFS_MDB_SECTOR],after[HFS_MDB_SECTOR];
} HfsFileMdbEdit;

/* The plugin proves semantics. Independently enforce a native write envelope:
 * one index record in an inline Catalog extent, not its pointer or slot table. */
static inline unsigned hfs_edit_read16(const unsigned char *p) {
    return (unsigned)p[0]*256u+p[1];
}

static inline int dolly_hfs_inline_index_edit(const unsigned char *mdb,uint64_t sectors,
                                              HfsFileMdbEdit *edit,unsigned first) {
    if(sectors<6u || memcmp(mdb,"BD",2u) || edit->offset%512u)return 0;
    const uint64_t sector=edit->offset/512u;
    const unsigned start=hfs_edit_read16(mdb+28),count=hfs_edit_read16(mdb+18);
    const uint32_t block=(uint32_t)hfs_edit_read16(mdb+20)*65536u+hfs_edit_read16(mdb+22);
    if(start<3u || sector<start || sector>=sectors-2u || !block || block%512u)return 0;
    const uint64_t allocation=(sector-start)/(block/512u);
    int inline_catalog=0;
    for(unsigned i=0;i<3u;++i) {
        const unsigned from=hfs_edit_read16(mdb+150u+4u*i);
        const unsigned n=hfs_edit_read16(mdb+152u+4u*i);
        if(n && from<count && n<=count-from && allocation>=from && allocation-from<n)
            inline_catalog=1;
    }
    const unsigned char *old=edit->before,*next=edit->after;
    if(!inline_catalog || old[8]!=0u || old[9]!=2u || first<16u || first>512u-5u)return 0;
    const unsigned records=hfs_edit_read16(old+10);
    if(!records || records>(512u-14u-2u)/12u)return 0;
    const unsigned table=512u-2u*(records+1u);
    unsigned record=14u;
    if(hfs_edit_read16(old+510u)!=record)return 0;
    unsigned limit=0;
    for(unsigned i=0;i<records;++i) {
        const unsigned end=hfs_edit_read16(old+508u-2u*i);
        if(end<=record || end>table || end%2u || end-record<12u)return 0;
        if(first==record+2u) {
            const unsigned key=old[record],len=old[record+6u],new_len=next[record+6u];
            if(key<6u || key>37u || new_len>31u || new_len>key-6u ||
               ((key+2u)&~1u)+4u!=end-record ||
               (new_len!=len && (key!=37u || end-record!=42u)))return 0;
            limit=first+5u+new_len;
        }
        record=end;
    }
    if(!limit || memcmp(old,next,first) || !memcmp(old+first,next+first,limit-first) ||
       memcmp(old+limit,next+limit,512u-limit))return 0;
    edit->first=first;
    edit->limit=limit;
    return 1;
}

/* Overflow records are fixed (1 length byte, 7 key bytes, 4 child
 * bytes). Enforce a single complete key envelope independently of the
 * plugin, in a sector covered by the MDB's logical overflow fork. */
static inline int dolly_hfs_inline_extent_index_edit(const unsigned char *mdb,uint64_t sectors,
                                                     HfsFileMdbEdit *edit,unsigned first) {
    if(sectors<6u || memcmp(mdb,"BD",2u) || edit->offset%512u)return 0;
    const uint64_t sector=edit->offset/512u;
    const unsigned start=hfs_edit_read16(mdb+28),count=hfs_edit_read16(mdb+18);
    const uint32_t block=(uint32_t)hfs_edit_read16(mdb+20)*65536u+hfs_edit_read16(mdb+22);
    const uint32_t size=(uint32_t)hfs_edit_read16(mdb+130)*65536u+hfs_edit_read16(mdb+132);
    if(start<3u || sector<start || sector>=sectors-2u || !block || block%512u ||
       size<1024u || size%512u)return 0;
    const uint64_t allocation=(sector-start)/(block/512u);
    uint64_t prefix=0,logical=0;
    unsigned matches=0;
    for(unsigned i=0;i<6u;++i) {
        const unsigned at=(i<3u?134u:150u)+4u*(i%3u);
        const unsigned from=hfs_edit_read16(mdb+at),n=hfs_edit_read16(mdb+at+2u);
        if(n && (from>=count || n>count-from))return 0;
        if(n && allocation>=from && allocation-from<n) {
            if(i>=3u)return 0;
            logical=prefix+(sector-start-(uint64_t)from*(block/512u));
            ++matches;
        }
        if(i<3u)prefix+=(uint64_t)n*(block/512u);
    }
    if(matches!=1u || logical==0 || logical>=size/512u || prefix<size/512u)return 0;
    const unsigned char *old=edit->before,*next=edit->after;
    if(old[8]!=0u || old[9]!=2u || first<15u || first>512u-7u)return 0;
    const unsigned records=hfs_edit_read16(old+10);
    if(!records || records>(512u-16u)/14u || hfs_edit_read16(old+510u)!=14u)return 0;
    const unsigned table=512u-2u*(records+1u);
    if(14u+12u*records>table)return 0;
    unsigned matched=0;
    for(unsigned i=0;i<records;++i) {
        const unsigned at=14u+i*12u;
        if(old[at]!=7u || hfs_edit_read16(old+508u-2u*i)!=at+12u)return 0;
        if(first==at+1u)matched=1;
    }
    const unsigned limit=first+7u;
    if(!matched || memcmp(old,next,first) || !memcmp(old+first,next+first,7u) ||
       memcmp(old+limit,next+limit,512u-limit))return 0;
    edit->first=first;
    edit->limit=limit;
    return 1;
}

/* A leaf-record counter is writable only in node zero of exactly one
 * inline metadata fork. Never accept a similarly formatted data sector. */
static inline int dolly_hfs_inline_leaf_header_edit(const unsigned char *mdb,uint64_t sectors,
                                                   HfsFileMdbEdit *edit,unsigned first) {
    if(sectors<6u || memcmp(mdb,"BD",2u) || edit->offset%512u || (first!=16u && first!=20u && first!=24u && first!=28u && first!=36u && first!=40u))return 0;
    const unsigned start=hfs_edit_read16(mdb+28),count=hfs_edit_read16(mdb+18);
    const uint32_t block=(uint32_t)hfs_edit_read16(mdb+20)*65536u+hfs_edit_read16(mdb+22);
    const uint64_t sector=edit->offset/512u;
    if(start<3u || sector<start || sector>=sectors-2u || !block || block%512u)return 0;
    const unsigned stride=block/512u;
    if((sector-start)%stride)return 0;
    const uint64_t allocation=(sector-start)/stride;
    uint32_t total=0;
    unsigned key=0,owners=0;
    for(unsigned tree=0;tree<2u;++tree) {
        const unsigned base=tree?150u:134u;
        uint64_t blocks=0;
        for(unsigned i=0;i<3u;++i) {
            const unsigned from=hfs_edit_read16(mdb+base+4u*i);
            const unsigned n=hfs_edit_read16(mdb+base+4u*i+2u);
            if(n && (from>=count || n>count-from))return 0;
            blocks+=n;
            if(n && allocation>=from && allocation-from<n)++owners;
        }
        if(hfs_edit_read16(mdb+base+2u) && allocation==hfs_edit_read16(mdb+base)) {
            const unsigned at=tree?146u:130u;
            const uint32_t bytes=(uint32_t)hfs_edit_read16(mdb+at)*65536u+hfs_edit_read16(mdb+at+2u);
            if(key || bytes<512u || bytes%512u || (!tree && blocks*stride<bytes/512u))return 0;
            total=bytes/512u;
            key=tree?37u:7u;
        }
    }
    const unsigned char *old=edit->before,*next=edit->after;
    if(!key || owners!=1u || old[8]!=1u || old[9] || hfs_edit_read16(old+10)!=3u ||
       old[4] || old[5] || old[6] || old[7] ||
       hfs_edit_read16(old+510u)!=14u || hfs_edit_read16(old+508u)!=120u ||
       hfs_edit_read16(old+506u)!=248u || hfs_edit_read16(old+504u)!=504u ||
       (!hfs_edit_read16(old+14u) && first<36u) || hfs_edit_read16(old+32u)!=512u ||
       hfs_edit_read16(old+34u)!=key ||
       (first!=36u && (uint32_t)hfs_edit_read16(old+36u)*65536u+hfs_edit_read16(old+38u)!=total) ||
       memcmp(old,next,first) || !memcmp(old+first,next+first,4u) ||
       memcmp(old+first+4u,next+first+4u,512u-first-4u))return 0;
    const uint32_t value=(uint32_t)hfs_edit_read16(next+first)*65536u+hfs_edit_read16(next+first+2u);
    if(first==36u ? value!=total : first==40u ? value>=total :
       (!value || (first!=20u && value>=total)))return 0;
    if(first==16u &&
       (hfs_edit_read16(old+14u)!=1u || memcmp(next+16u,old+24u,4u) ||
        memcmp(next+16u,old+28u,4u)))return 0;
    edit->first=first;
    edit->limit=first+4u;
    return 1;
}

/* Snapshot only the known changed sectors for review of a read-only
 * projection. The resulting records have no writable byte range. */
static inline unsigned dolly_hfs_copy_snapshot(DollyBlockSource *source,DollyBlockSource *view,
                    uint64_t bytes,uint32_t sector,uint32_t auxiliary,HfsFileMdbEdit edits[2]) {
    const unsigned count=auxiliary?2u:1u;
    if(bytes%HFS_MDB_SECTOR || bytes<6u*HFS_MDB_SECTOR || sector==auxiliary)return 0;
    for(unsigned i=0;i<2;++i) {
        HfsFileMdbEdit *e=&edits[i];
        memset(e,0,sizeof(*e));
        if(i>=count)break;
        const uint32_t current=i?auxiliary:sector;
        if(current<3u || current>=bytes/HFS_MDB_SECTOR-2u)return 0;
        e->offset=(uint64_t)current*HFS_MDB_SECTOR;
        if(dolly_block_read(source,e->offset,e->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(view,e->offset,e->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           !memcmp(e->before,e->after,HFS_MDB_SECTOR))return 0;
    }
    return count;
}

static inline int dolly_hfs_same_edits(const HfsFileMdbEdit a[2],const HfsFileMdbEdit b[2]) {
    for(unsigned i=0;i<2u;++i)
        if(a[i].offset!=b[i].offset || a[i].first!=b[i].first || a[i].limit!=b[i].limit ||
           memcmp(a[i].before,b[i].before,HFS_MDB_SECTOR) ||
           memcmp(a[i].after,b[i].after,HFS_MDB_SECTOR))return 0;
    return 1;
}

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
