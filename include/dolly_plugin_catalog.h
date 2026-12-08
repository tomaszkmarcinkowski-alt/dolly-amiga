#ifndef DOLLY_PLUGIN_CATALOG_H
#define DOLLY_PLUGIN_CATALOG_H
#include "dolly_plugin_api.h"

enum {
    DOLLY_PLUGIN_MAX_HUNKS=32, DOLLY_PLUGIN_MAX_VARIANTS=8,
    DOLLY_PLUGIN_DESCRIPTOR_MAX=DOLLY_PLUGIN_MANIFEST_BYTES+8*DOLLY_PLUGIN_MAX_VARIANTS+DOLLY_PLUGIN_TABLE_BYTES+2*DOLLY_PLUGIN_OPERATION_EXTENSION_BYTES,
    DOLLY_PLUGIN_PREFIX_MAX=28+4*DOLLY_PLUGIN_MAX_HUNKS+DOLLY_PLUGIN_DESCRIPTOR_MAX
};

typedef struct DollyPluginDescriptor {
    uint32_t code_bytes,descriptor_bytes,operation_offset,ffs_audit_offset;
    unsigned char descriptor[DOLLY_PLUGIN_DESCRIPTOR_MAX];
} DollyPluginDescriptor;

int dolly_plugin_decode(const void *prefix,size_t bytes,DollyPluginDescriptor *out);
int dolly_plugin_check_loaded(const DollyPluginDescriptor *descriptor,const void *code,size_t bytes);
/* Writable slots that can satisfy the selected copy mode. Zero length is unknown. */
uint32_t dolly_plugin_copy_slots(int resize,uint64_t source_bytes,uint64_t target_bytes);
uint32_t dolly_plugin_revision(const DollyPluginDescriptor *descriptor);
uint32_t dolly_plugin_capabilities(const DollyPluginDescriptor *descriptor,uint32_t dos_type);
#endif
