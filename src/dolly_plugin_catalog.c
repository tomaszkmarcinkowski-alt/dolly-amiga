#include "dolly_plugin_catalog.h"
#include "dolly_operation_plugin.h"
#include <string.h>

static uint32_t word(const unsigned char *p) {
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}

static int entry_valid(uint32_t offset,uint32_t first,uint32_t code_bytes) {
    return offset>=first && offset<=code_bytes-2u && !(offset&1u);
}

int dolly_plugin_decode(const void *prefix,size_t bytes,DollyPluginDescriptor *out) {
    const unsigned char *p=prefix;
    *out=(DollyPluginDescriptor){0};
    if(bytes<28u || word(p)!=1011u || word(p+4) || word(p+12))return 0;
    uint32_t count=word(p+8);
    if(!count || count>DOLLY_PLUGIN_MAX_HUNKS || word(p+16)!=count-1u)return 0;
    size_t pos=20u+4u*count;
    if(bytes<pos+8u+DOLLY_PLUGIN_MANIFEST_BYTES ||
       (word(p+20)&0xc0000000u) || word(p+pos)!=1001u)return 0;
    uint32_t code_words=word(p+pos+4);
    if(code_words>word(p+20))return 0;
    uint32_t code_bytes=code_words*4u;
    const unsigned char *desc=p+pos+8u;
    uint32_t variants=word(desc+20),manifest=word(desc+4);
    if(memcmp(desc,"DOLP",4) || word(desc+8)!=DOLLY_PLUGIN_ABI || !word(desc+12) ||
       !word(desc+16) || variants>DOLLY_PLUGIN_MAX_VARIANTS ||
       manifest!=DOLLY_PLUGIN_MANIFEST_BYTES+8u*variants)return 0;
    uint32_t first=manifest+DOLLY_PLUGIN_TABLE_BYTES;
    if(first>code_bytes || first>bytes-pos-8u)return 0;
    uint32_t capabilities=0;
    for(uint32_t i=0;i<variants;++i) {
        const unsigned char *entry=desc+DOLLY_PLUGIN_MANIFEST_BYTES+8u*i;
        uint32_t dos_type=word(entry),caps=word(entry+4);
        if(!dos_type || (caps&~(uint32_t)DOLLY_PLUGIN_CAPABILITIES))return 0;
        for(uint32_t j=0;j<i;++j)
            if(word(desc+DOLLY_PLUGIN_MANIFEST_BYTES+8u*j)==dos_type)return 0;
        capabilities|=caps;
    }
    const unsigned char *table=desc+manifest;
    if(memcmp(table,"DOPT",4) || word(table+4)!=DOLLY_PLUGIN_TABLE_BYTES)return 0;
    uint32_t probe=word(table+8);
    if((capabilities && !probe) || (probe && !entry_valid(probe,first,code_bytes)))return 0;
    for(unsigned i=0;i<7u;++i) {
        uint32_t offset=word(table+12u+4u*i);
        if(capabilities&(1u<<i)) {
            if(!entry_valid(offset,first,code_bytes))return 0;
        } else if(offset)return 0;
    }
    out->code_bytes=code_bytes;
    out->descriptor_bytes=first;
    memcpy(out->descriptor,desc,first);
    return 1;
}

int dolly_plugin_check_loaded(const DollyPluginDescriptor *descriptor,const void *code,size_t bytes) {
    return descriptor->descriptor_bytes && descriptor->descriptor_bytes<=sizeof(descriptor->descriptor) &&
           descriptor->descriptor_bytes<=descriptor->code_bytes && descriptor->code_bytes<=bytes &&
           !memcmp(descriptor->descriptor,code,descriptor->descriptor_bytes);
}

uint32_t dolly_plugin_copy_slots(int resize,uint64_t source_bytes,uint64_t target_bytes) {
    const uint32_t copy=1u<<DOLLY_PLUGIN_COPY_SLOT;
    const uint32_t grow=1u<<DOLLY_PLUGIN_GROW_SLOT;
    const uint32_t shrink=1u<<DOLLY_PLUGIN_SHRINK_SLOT;
    if(!resize)return copy;
    if(!source_bytes || !target_bytes)return copy|grow|shrink;
    if(source_bytes==target_bytes)return copy;
    return target_bytes>source_bytes?grow:shrink;
}

uint32_t dolly_plugin_revision(const DollyPluginDescriptor *descriptor) {
    return descriptor->descriptor_bytes>=DOLLY_PLUGIN_MANIFEST_BYTES?word(descriptor->descriptor+16):0;
}

uint32_t dolly_plugin_capabilities(const DollyPluginDescriptor *descriptor,uint32_t dos_type) {
    if(!descriptor->descriptor_bytes)return 0;
    const unsigned char *p=descriptor->descriptor;
    uint32_t count=word(p+20);
    for(uint32_t i=0;i<count;++i) {
        const unsigned char *entry=p+DOLLY_PLUGIN_MANIFEST_BYTES+8u*i;
        if(word(entry)==dos_type)return word(entry+4);
    }
    return 0;
}

/* Operation descriptors are intentionally not visible to the DosType catalogue. */
int dolly_operation_plugin_decode(const void *prefix,size_t bytes,uint32_t operation,
                                  DollyPluginDescriptor *out) {
    const unsigned char *p=prefix;
    *out=(DollyPluginDescriptor){0};
    if(!p || bytes<28u || word(p)!=1011u || word(p+4) || word(p+12))return 0;
    const uint32_t count=word(p+8);
    if(!count || count>DOLLY_PLUGIN_MAX_HUNKS || word(p+16)!=count-1u)return 0;
    const size_t pos=20u+4u*count;
    if(bytes<pos+8u+DOLLY_OPERATION_MANIFEST_BYTES ||
       (word(p+20)&0xc0000000u) || word(p+pos)!=1001u)return 0;
    const uint32_t words=word(p+pos+4);
    if(words>word(p+20))return 0;
    const uint32_t code_bytes=words*4u;
    const unsigned char *d=p+pos+8u;
    uint32_t base=0,number=1,selected=0;
    uint32_t family=0;
    if(operation==DOLLY_OPERATION_OFS_FFS_VET || operation==DOLLY_OPERATION_UNDELETE) {
        family=UINT32_C(0x444f5300);
        number=2;
        selected=operation==DOLLY_OPERATION_UNDELETE;
    } else if(operation==DOLLY_OPERATION_SFS_VET)family=UINT32_C(0x53465300);
    else if(operation==DOLLY_OPERATION_PFS_VET)family=UINT32_C(0x50465300);
    if(family) {
        DollyPluginDescriptor fs;
        if(!dolly_plugin_decode(prefix,bytes,&fs) || fs.code_bytes!=code_bytes ||
           word(fs.descriptor+12)!=family)return 0;
        base=fs.descriptor_bytes;
    }
    const uint32_t total=base+number*DOLLY_OPERATION_MANIFEST_BYTES;
    if(bytes-pos-8u<total || code_bytes<total+2u)return 0;
    uint32_t offsets[2]={0};
    for(uint32_t i=0;i<number;i++) {
        const unsigned char *op=d+base+i*DOLLY_OPERATION_MANIFEST_BYTES;
        const uint32_t id=number==2?(i?DOLLY_OPERATION_UNDELETE:DOLLY_OPERATION_OFS_FFS_VET):operation;
        const uint32_t offset=word(op+20);
        if(memcmp(op,"DOLO",4) ||
           word(op+4)!=DOLLY_OPERATION_MANIFEST_BYTES || word(op+8)!=DOLLY_OPERATION_ABI ||
           !id || word(op+12)!=id || !word(op+16) ||
           !entry_valid(offset,total,code_bytes) || (i && offset==offsets[0]))return 0;
        offsets[i]=offset;
    }
    if(base) {
        const unsigned char *table=d+base-DOLLY_PLUGIN_TABLE_BYTES;
        for(unsigned i=0;i<8;i++) {
            const uint32_t offset=word(table+8u+4u*i);
            if(offset && offset<total)return 0;
        }
    }
    out->code_bytes=code_bytes;
    out->descriptor_bytes=total;
    out->operation_offset=offsets[selected];
    out->ffs_audit_offset=number==2?offsets[0]:0;
    memcpy(out->descriptor,d,total);
    return 1;
}

DollyPluginVersion dolly_operation_plugin_version(const void *prefix,size_t bytes,uint32_t id) {
    DollyPluginVersion v={0};
    const unsigned char *p=prefix;
    if(!p || bytes<28u || word(p)!=1011u || word(p+4) || word(p+12))return v;
    const uint32_t count=word(p+8);
    if(!count || count>DOLLY_PLUGIN_MAX_HUNKS || word(p+16)!=count-1u)return v;
    const size_t pos=20u+4u*count;
    if(bytes<pos+8u || (word(p+20)&0xc0000000u) || word(p+pos)!=1001u ||
       word(p+pos+4)>word(p+20))return v;
    p+=pos+8u;
    bytes-=pos+8u;
    const size_t code_bytes=4u*word(p-4);
    if(bytes>code_bytes)bytes=code_bytes;
    size_t off=0;
    if(bytes>=DOLLY_PLUGIN_MANIFEST_BYTES && !memcmp(p,"DOLP",4)) {
        v.filesystem_abi=word(p+8);
        v.filesystem_revision=word(p+16);
        const uint32_t variants=word(p+20);
        if(variants>DOLLY_PLUGIN_MAX_VARIANTS)return v;
        const size_t manifest=DOLLY_PLUGIN_MANIFEST_BYTES+8u*variants;
        if(word(p+4)!=manifest || bytes<manifest+DOLLY_PLUGIN_TABLE_BYTES ||
           memcmp(p+manifest,"DOPT",4) ||
           word(p+manifest+4)!=DOLLY_PLUGIN_TABLE_BYTES)return v;
        off=manifest+DOLLY_PLUGIN_TABLE_BYTES;
    }
    for(unsigned i=0;i<2u && bytes-off>=DOLLY_OPERATION_MANIFEST_BYTES;++i) {
        const unsigned char *op=p+off;
        if(memcmp(op,"DOLO",4) || word(op+4)!=DOLLY_OPERATION_MANIFEST_BYTES)break;
        if(word(op+12)==id) {
            v.operation_abi=word(op+8);
            v.operation_revision=word(op+16);
            break;
        }
        off+=DOLLY_OPERATION_MANIFEST_BYTES;
    }
    return v;
}

uint32_t dolly_operation_plugin_offset(const DollyPluginDescriptor *desc) {
    return desc->operation_offset;
}
