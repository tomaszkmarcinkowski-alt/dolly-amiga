#include "dolly_plugin_api.h"
#include "dolly_operation_plugin.h"

    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLP"
    .long DOLLY_PLUGIN_MANIFEST_BYTES + 8 * 8
    .long DOLLY_PLUGIN_ABI
    .long 0x444f5300
    .long 11
    .long 8
    .set dos_type,0x444f5300
    .rept 8
    .long dos_type
    .long (1 << DOLLY_PLUGIN_PREVIEW_SLOT) + (1 << DOLLY_PLUGIN_COPY_SLOT) + (1 << DOLLY_PLUGIN_GROW_SLOT) + (1 << DOLLY_PLUGIN_SHRINK_SLOT)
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

    .ascii "DOLO"
    .long DOLLY_OPERATION_MANIFEST_BYTES,DOLLY_OPERATION_ABI,DOLLY_OPERATION_OFS_FFS_VET,DOLLY_OFS_FFS_VET_REVISION
    .long ffs_audit - _dolly_plugin_header
    .ascii "DOLO"
    .long DOLLY_OPERATION_MANIFEST_BYTES,DOLLY_OPERATION_ABI,DOLLY_OPERATION_UNDELETE,DOLLY_UNDELETE_REVISION
    .long ffs_undelete - _dolly_plugin_header
ffs_undelete:
    jmp _dolly_undelete_plugin_entry
ffs_audit:
    jmp _dolly_ffs_vet_plugin_entry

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
