#ifndef DOLLY_APM_MBR_GUARD_H
#define DOLLY_APM_MBR_GUARD_H
#include <stdint.h>
#include <string.h>

static inline uint32_t dolly_apm_mbr_u32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

/* Given sector zero of a verified 512-byte-sector APM disk, accept either
 * no MBR signature or a complete, simple primary MBR whose ranges do not
 * overlap the selected APM volume. No EBR/GPT traversal, and ambiguous
 * or incomplete descriptors are not safe to write through. */
static inline int dolly_apm_mbr_disjoint(const unsigned char sector[512],uint64_t capacity,
                                        uint64_t start,uint64_t length) {
    const unsigned char empty[16]={0};
    uint64_t first[4],end[4];
    unsigned count=0;
    if(!start || !length || (start|length|capacity)%512u ||
       start>capacity || length>capacity-start)return 0;
    if(sector[510]!=0x55 || sector[511]!=0xaa)return 1;
    for(unsigned i=0;i<4;++i) {
        const unsigned char *p=sector+446u+i*16u;
        if(!memcmp(p,empty,sizeof(empty)))continue;
        /* Extended/hidden-extended and protective-GPT descriptors imply
         * further objects outside the scope of this guard. */
        const unsigned type=p[4];
        if((p[0] && p[0]!=0x80) || !type || type==0x05 || type==0x0f ||
           type==0x15 || type==0x1f || type==0x85 || type==0x91 ||
           type==0x9b || type==0xc5 || type==0xcf || type==0xd5 ||
           type==0xee || type==0xef)return 0;
        const uint64_t offset=(uint64_t)dolly_apm_mbr_u32(p+8)*512u;
        const uint64_t bytes=(uint64_t)dolly_apm_mbr_u32(p+12)*512u;
        if(!offset || !bytes || offset>capacity || bytes>capacity-offset ||
           (offset<start+length && start<offset+bytes))return 0;
        for(unsigned j=0;j<count;++j)
            if(offset<end[j] && first[j]<offset+bytes)return 0;
        first[count]=offset;end[count]=offset+bytes;++count;
    }
    return count!=0;
}
#endif
