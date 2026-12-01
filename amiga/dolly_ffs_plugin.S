#include "dolly_ffs_plugin.h"

    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLP"
    .long DOLLY_PLUGIN_MANIFEST_BYTES + 8 * 8
    .long DOLLY_PLUGIN_ABI
    .long 0x444f5300
    .long 2
    .long 8
    .set dos_type,0x444f5300
    .rept 8
    .long dos_type
    .if (dos_type & 0xfffffffd) == 0x444f5301
    .long 14 /* Smart Copy, grow, shrink */
    .else
    .long 2 /* Smart Copy */
    .endif
    .set dos_type,dos_type+1
    .endr
    .ascii "DOPT"
    .long DOLLY_PLUGIN_TABLE_BYTES
    .long ffs_probe - _dolly_plugin_header
    .long 0
    .long ffs_copy - _dolly_plugin_header
    .long ffs_resize - _dolly_plugin_header
    .long ffs_resize - _dolly_plugin_header
    .long 0,0,0

ffs_copy:
    jmp _dolly_ffs_plugin_copy_entry

ffs_resize:
    jmp _dolly_ffs_plugin_resize_entry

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
