#include "dolly_hfs_audit.h"

enum { SECTOR=512, HFS=0x4244, PLUS=0x482b, HFSX=0x4858 };

typedef struct HfsExtent { uint32_t start,count; } HfsExtent;

typedef struct HfsMdb {
    uint32_t bitmap,first,size,total,free,attributes;
    HfsExtent inline_extents[6];
    uint32_t tree_bytes[2];
} HfsMdb;

static uint16_t u16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8 | p[1]);
}

static uint32_t u32(const unsigned char *p) {
    return (uint32_t)u16(p)<<16 | u16(p+2);
}

static int header_type(const unsigned char *p) {
    unsigned sig=u16(p);
    if(sig==PLUS || sig==HFSX ||
       (sig==HFS && (u16(p+124)==PLUS || u16(p+124)==HFSX)))return -1;
    return sig==HFS;
}

static int read_mdb(const unsigned char *p,uint64_t sectors,HfsMdb *v) {
    if(header_type(p)!=1)return 0;
    *v=(HfsMdb){.bitmap=u16(p+14),.first=u16(p+28),.size=u32(p+20),
        .total=u16(p+18),.free=u16(p+34),.attributes=u16(p+10),
        .tree_bytes={u32(p+130),u32(p+146)}};
    for(unsigned i=0;i<6;++i) {
        const unsigned char *extent=p+(i<3?134:150)+(i%3)*4;
        v->inline_extents[i]=(HfsExtent){u16(extent),u16(extent+2)};
    }
    return v->bitmap>=3 && v->total && v->size && v->size%SECTOR==0 &&
        v->bitmap+(v->total+4095u)/4096u<=v->first &&
        (uint64_t)v->first+(uint64_t)v->total*(v->size/SECTOR)<=sectors-2u;
}

static int inline_extents_valid(const HfsMdb *v) {
    for(unsigned i=0;i<6;++i) {
        const HfsExtent e=v->inline_extents[i];
        if(!(i%3) && (!e.count || !v->tree_bytes[i/3] ||
           v->tree_bytes[i/3]>(uint64_t)v->total*v->size))return 0;
        if(!e.count) {
            if(e.start)return 0;
            continue;
        }
        if(e.start>=v->total || e.count>v->total-e.start ||
           (i%3 && !v->inline_extents[i-1].count))return 0;
        for(unsigned j=0;j<i;++j) {
            const HfsExtent f=v->inline_extents[j];
            if(f.count && e.start<f.start+f.count && f.start<e.start+e.count)return 0;
        }
    }
    return 1;
}

DollyHfsAuditStatus dolly_hfs_audit(DollyBlockSource *source,uint64_t start,
                                   uint64_t bytes,DollyHfsAudit *out) {
    unsigned char sector[SECTOR];
    HfsMdb primary={0},alternate={0};
    const uint64_t capacity=dolly_block_size(source);
    if(!out)return DOLLY_HFS_AUDIT_INVALID_SPAN;
    *out=(DollyHfsAudit){0};
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       start>capacity || bytes>capacity-start)return DOLLY_HFS_AUDIT_INVALID_SPAN;
    if(dolly_block_read(source,start+2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK)
        return DOLLY_HFS_AUDIT_READ_ERROR;
    int type=header_type(sector);
    if(type<0)return DOLLY_HFS_AUDIT_NOT_STANDARD;
    int primary_ok=read_mdb(sector,bytes/SECTOR,&primary);
    if(dolly_block_read(source,start+bytes-2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK)
        return DOLLY_HFS_AUDIT_READ_ERROR;
    int alternate_ok=read_mdb(sector,bytes/SECTOR,&alternate);
    if(!type && !alternate_ok)return DOLLY_HFS_AUDIT_NOT_STANDARD;
    if(!primary_ok)out->issues|=DOLLY_HFS_BAD_PRIMARY;
    if(!alternate_ok)out->issues|=DOLLY_HFS_BAD_ALTERNATE;
    if(!primary_ok)return DOLLY_HFS_AUDIT_ISSUES;
    if(alternate_ok && (primary.bitmap!=alternate.bitmap || primary.first!=alternate.first ||
       primary.size!=alternate.size || primary.total!=alternate.total))
        out->issues|=DOLLY_HFS_MDB_LAYOUT_DIFFERS;
    if(!(primary.attributes & 0x0100u))out->issues|=DOLLY_HFS_NOT_CLEANLY_UNMOUNTED;
    int inline_ok=inline_extents_valid(&primary);
    if(!inline_ok)out->issues|=DOLLY_HFS_BAD_INLINE_EXTENTS;
    for(uint32_t base=0;base<primary.total;base+=4096u) {
        uint64_t offset=start+((uint64_t)primary.bitmap+base/4096u)*SECTOR;
        if(dolly_block_read(source,offset,sector,SECTOR).status!=DOLLY_BLOCK_OK)
            return DOLLY_HFS_AUDIT_READ_ERROR;
        uint32_t remaining=primary.total-base;
        if(remaining>4096u)remaining=4096u;
        for(uint32_t bit=0;bit<remaining;++bit) {
            uint32_t block=base+bit;
            if(sector[bit/8u] & (0x80u>>(bit%8u))) {
                ++out->allocated_blocks;
                out->last_allocated_plus_one=block+1u;
            }else if(inline_ok) {
                for(unsigned j=0;j<6;++j) {
                    const HfsExtent e=primary.inline_extents[j];
                    if(block>=e.start && block-e.start<e.count)
                        out->issues|=DOLLY_HFS_METADATA_MARKED_FREE;
                }
            }
        }
    }
    out->allocation_block_bytes=primary.size;
    out->recorded_free_blocks=primary.free;
    out->free_blocks=primary.total-out->allocated_blocks;
    out->bitmap_scanned=1;
    if(out->free_blocks!=primary.free)out->issues|=DOLLY_HFS_FREE_COUNT_DIFFERS;
    return out->issues?DOLLY_HFS_AUDIT_ISSUES:DOLLY_HFS_AUDIT_OK;
}
