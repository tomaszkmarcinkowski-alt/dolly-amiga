#include "dolly_hfs_plus.h"
#include <string.h>

enum { SECTOR=512, HFS_PLUS=0x482b, HFSX=0x4858 };

static uint16_t u16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8 | p[1]);
}

static uint32_t u32(const unsigned char *p) {
    return (uint32_t)u16(p)<<16 | u16(p+2);
}

static uint64_t u64(const unsigned char *p) {
    return (uint64_t)u32(p)<<32 | u32(p+4);
}

static int folder_id_valid(uint32_t id) {
    return id==0 || id==2 || id>=16;
}

static int fork_valid(const unsigned char *p,uint32_t blocks,uint32_t block_size,
                      uint64_t minimum_logical) {
    uint64_t logical=u64(p);
    uint32_t count=u32(p+12),inline_blocks=0;
    int ended=0;
    if(logical<minimum_logical || count>blocks || logical>(uint64_t)count*block_size ||
       (!logical && count))return 0;
    for(unsigned i=0;i<8;i++) {
        uint32_t first=u32(p+16+i*8),n=u32(p+20+i*8);
        if(!n) {
            if(first)return 0;
            ended=1;
        }else {
            if(ended || !first || first>=blocks || n>blocks-first ||
               n>count-inline_blocks)return 0;
            inline_blocks+=n;
        }
    }
    /* Beyond the inline extents, the overflow tree must be checked later. */
    return !count || (inline_blocks && (!ended || inline_blocks==count));
}

/* Apple TN1150: find a contiguous HFS+ payload from its Classic MDB. */
static const char *resolve_wrapper(DollyBlockSource *source,uint64_t *start,uint64_t *bytes,
                                   unsigned char *main,unsigned char *alt) {
    static const char invalid[]="Unverified HFS wrapper or embedded extent.";
    const uint64_t begin=*start,length=*bytes;
    if(dolly_block_read(source,begin+length-2u*SECTOR,alt,SECTOR).status!=DOLLY_BLOCK_OK)
        return "Cannot read the alternate HFS volume header.";
    const int a=u16(main)==0x4244u && u16(main+124)==HFS_PLUS;
    const int b=u16(alt)==0x4244u && u16(alt+124)==HFS_PLUS;
    if(!a && !b)return NULL;
    if(!a || !b || length<10u*SECTOR || (u16(main+10)&0x8300u)!=0x8300u ||
       memcmp(main+2,alt+2,4) || memcmp(main+10,alt+10,2) ||
       memcmp(main+14,alt+14,2) || memcmp(main+18,alt+18,6) ||
       memcmp(main+28,alt+28,2) || memcmp(main+124,alt+124,38))
        return invalid;
    const unsigned bits=u16(main+14),total=u16(main+18),first=u16(main+126),count=u16(main+128);
    const uint32_t unit=u32(main+20),created=u32(main+2);
    const uint64_t area=(uint64_t)u16(main+28)*SECTOR;
    if(unit<SECTOR || unit%SECTOR || !count || first+count>total || bits<3u ||
       (uint64_t)(bits+(total+4095u)/4096u)*SECTOR>area ||
       area+(uint64_t)total*unit>length-2u*SECTOR)return invalid;
    for(unsigned tree=0;tree<2;tree++) {
        for(unsigned i=0;i<3;i++) {
            const unsigned char *ext=main+(tree?150u:134u)+4u*i;
            unsigned at=u16(ext),n=u16(ext+2);
            if(n && (at+n>total || (at+n>first && at<first+count)))return invalid;
        }
    }
    unsigned prev=0;
    for(unsigned i=first,end=first+count;i<end;) {
        unsigned sector=bits+i/4096u;
        if(sector!=prev) {
            if(dolly_block_read(source,begin+(uint64_t)sector*SECTOR,alt,SECTOR).status!=DOLLY_BLOCK_OK)
                return "Cannot read the HFS wrapper allocation bitmap.";
            prev=sector;
        }
        unsigned offset=i%8u;
        unsigned step=8u-offset;
        if(step>end-i)step=end-i;
        const unsigned mask=((1u<<step)-1u)<<(8u-offset-step);
        if((alt[(i%4096u)/8u]&mask)!=mask)return invalid;
        i+=step;
    }
    uint64_t inner=begin+area+(uint64_t)first*unit,span=(uint64_t)count*unit;
    if(span<6u*SECTOR ||
       dolly_block_read(source,inner+2u*SECTOR,main,SECTOR).status!=DOLLY_BLOCK_OK ||
       u16(main)!=HFS_PLUS || u16(main+2)!=4 || u32(main+16)!=created)
        return invalid;
    *start=inner;
    *bytes=span;
    return NULL;
}

const char *dolly_hfs_plus_read_conversion_headers(DollyBlockSource *source,
                                                  uint64_t start,uint64_t bytes,
                                                  DollyHfsPlusHeaders *out) {
    unsigned char main[SECTOR],alt[SECTOR];
    const uint64_t capacity=dolly_block_size(source);
    if(!out)return "Missing report.";
    *out=(DollyHfsPlusHeaders){0};
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       start>capacity || bytes>capacity-start)return "Invalid HFS Plus source range.";
    if(dolly_block_read(source,start+2u*SECTOR,main,SECTOR).status!=DOLLY_BLOCK_OK)
        return "Cannot read the primary HFS Plus header.";
    const uint64_t selected_start=start;
    const char *wrapper=resolve_wrapper(source,&start,&bytes,main,alt);
    if(wrapper)return wrapper;
    if(u16(main)==HFSX)return "HFSX is not supported by this preflight.";
    if(u16(main)!=HFS_PLUS || u16(main+2)!=4)
        return "Expected an HFS Plus v4 volume, not HFS Standard or a disk map.";

    const uint32_t attrs=u32(main+4),bs=u32(main+40),count=u32(main+44),free_blocks=u32(main+48);
    if((attrs&0x2000u) || u32(main+12))return "Journaled HFS Plus is not supported by this preflight.";
    if(!(attrs&0x100u) || (attrs&0x800u))return "HFS Plus was not cleanly unmounted.";
    if(bs<SECTOR || (bs&(bs-1u)) || !count || (uint64_t)bs*count!=bytes || free_blocks>count)
        return "HFS Plus geometry does not match the selected source range.";
    if(start!=selected_start &&
       dolly_block_read(source,start+bytes-2u*SECTOR,alt,SECTOR).status!=DOLLY_BLOCK_OK)
        return "Cannot read the alternate HFS Plus header.";

    /* This first conversion subset refuses conflicting copies rather than
     * choosing one. At header level only the explicit Classic Finder
     * field is meaningful; the catalog can corroborate a legacy hint. */
    /* Mutable timestamps, counts and UUID alone are not gates. */
    if((start!=selected_start && u32(main+16)!=u32(alt+16)) ||
       u16(alt)!=HFS_PLUS || u16(alt+2)!=4 || u32(alt+12) ||
       (u32(alt+4)&0x2900u)!=(attrs&0x2900u) ||
       memcmp(main+40,alt+40,8) ||
       (u32(main+92)!=u32(alt+92) && u32(main+68)==u32(alt+68)) ||
       memcmp(main+112,alt+112,400))
        return "Primary and alternate HFS Plus layout or Classic blessing disagree.";
    for(unsigned i=0;i<5;i++) {
        uint64_t minimum=i==0?((uint64_t)count+7u)/8u:i<=2?SECTOR:0;
        if(!fork_valid(main+112+i*80,count,bs,minimum))
            return "Invalid HFS Plus metadata fork in the volume header.";
    }
    uint32_t classic=u32(main+92); /* finderInfo[3]; no unverified fallback here. */
    if(!folder_id_valid(classic))
        return "HFS Plus Classic blessing references a reserved catalog ID.";
    *out=(DollyHfsPlusHeaders){.allocation_block_bytes=bs,.total_blocks=count,
        .free_blocks=free_blocks,.files=u32(main+32),.folders=u32(main+36),
        .classic_blessing=classic,.volume_start=start,.volume_bytes=bytes};
    return NULL;
}
