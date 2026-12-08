#include "dolly_operation_plugin.h"

    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLP"
    .long DOLLY_PLUGIN_MANIFEST_BYTES + 8
    .long DOLLY_PLUGIN_ABI
    .long 0x50465300
    .long 9
    .long 1
    .long 0x50465303
    .long (1 << DOLLY_PLUGIN_PREVIEW_SLOT) + (1 << DOLLY_PLUGIN_COPY_SLOT) + (1 << DOLLY_PLUGIN_GROW_SLOT) + (1 << DOLLY_PLUGIN_SHRINK_SLOT)
    .ascii "DOPT"
    .long DOLLY_PLUGIN_TABLE_BYTES
    .long pfs_probe - _dolly_plugin_header
    .long pfs_operation - _dolly_plugin_header
    .long pfs_operation - _dolly_plugin_header
    .long pfs_operation - _dolly_plugin_header
    .long pfs_operation - _dolly_plugin_header
    .long 0,0,0

    .ascii "DOLO"
    .long DOLLY_OPERATION_MANIFEST_BYTES,DOLLY_OPERATION_ABI,DOLLY_OPERATION_PFS_VET,4
    .long pfs_audit - _dolly_plugin_header
pfs_audit:
    jmp _dolly_disk_vet_plugin_entry

pfs_operation:
    jmp _dolly_pfs_plugin_entry

pfs_probe:
    /* PFS/3 uses a PFS/1 on-disk signature. Require the exact RDB DosType. */
    moveq #0,%d0
    rts
