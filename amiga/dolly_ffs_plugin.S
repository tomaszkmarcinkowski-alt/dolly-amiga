#include "dolly_plugin_api.h"

    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLP"
    .long DOLLY_PLUGIN_MANIFEST_BYTES + 8 * 8
    .long DOLLY_PLUGIN_ABI
    .long 0x444f5300
    .long 3
    .long 8
    .set dos_type,0x444f5300
    .rept 8
    .long dos_type
    .if (dos_type & 0xfffffffd) == 0x444f5301
    .long (1 << DOLLY_PLUGIN_PREVIEW_SLOT) + (1 << DOLLY_PLUGIN_COPY_SLOT) + (1 << DOLLY_PLUGIN_GROW_SLOT) + (1 << DOLLY_PLUGIN_SHRINK_SLOT)
    .elseif (dos_type & 1)
    .long (1 << DOLLY_PLUGIN_PREVIEW_SLOT) + (1 << DOLLY_PLUGIN_COPY_SLOT)
    .else
    .long 1 << DOLLY_PLUGIN_COPY_SLOT
    .endif
    .set dos_type,dos_type+1
    .endr
    .ascii "DOPT"
    .long DOLLY_PLUGIN_TABLE_BYTES
    .long ffs_probe - _dolly_plugin_header
    .long ffs_operation - _dolly_plugin_header
    .long ffs_operation - _dolly_plugin_header
    .long ffs_operation - _dolly_plugin_header
    .long ffs_operation - _dolly_plugin_header
    .long 0,0,0

ffs_operation:
    jmp _dolly_ffs_plugin_entry

ffs_probe:
    moveq #0,%d0
    cmpi.l #4,8(%sp)
    bcs.s ffs_probe_done
    movea.l 4(%sp),%a0
    cmpi.b #'D',(%a0)
    bne.s ffs_probe_done
    cmpi.b #'O',1(%a0)
    bne.s ffs_probe_done
    cmpi.b #'S',2(%a0)
    bne.s ffs_probe_done
    cmpi.b #7,3(%a0)
    bhi.s ffs_probe_done
    move.l #0x444f5300,%d0
    move.b 3(%a0),%d0
ffs_probe_done:
    rts
