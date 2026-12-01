#include "dolly_plugin_api.h"

    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLP"
    .long DOLLY_PLUGIN_MANIFEST_BYTES + 16
    .long DOLLY_PLUGIN_ABI
    .long 0x53465300
    .long 4
    .long 2
    .long 0x53465300
    .long (1 << DOLLY_PLUGIN_PREVIEW_SLOT) + (1 << DOLLY_PLUGIN_COPY_SLOT) + (1 << DOLLY_PLUGIN_GROW_SLOT) + (1 << DOLLY_PLUGIN_SHRINK_SLOT)
    .long 0x53465302
    .long (1 << DOLLY_PLUGIN_PREVIEW_SLOT) + (1 << DOLLY_PLUGIN_COPY_SLOT) + (1 << DOLLY_PLUGIN_GROW_SLOT) + (1 << DOLLY_PLUGIN_SHRINK_SLOT)
    .ascii "DOPT"
    .long DOLLY_PLUGIN_TABLE_BYTES
    .long sfs_probe - _dolly_plugin_header
    .long sfs_operation - _dolly_plugin_header
    .long sfs_operation - _dolly_plugin_header
    .long sfs_operation - _dolly_plugin_header
    .long sfs_operation - _dolly_plugin_header
    .long 0,0,0

sfs_operation:
    jmp _dolly_sfs_plugin_entry

sfs_probe:
    /* The RDB DosType distinguishes layouts sharing the SFS root tag. */
    moveq #0,%d0
    rts
