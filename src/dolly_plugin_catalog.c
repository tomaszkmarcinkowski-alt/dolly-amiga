#include "dolly_plugin_catalog.h"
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
