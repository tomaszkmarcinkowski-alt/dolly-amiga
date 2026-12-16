#include "dolly_hfs_plugin.h"

    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLO"
    .long DOLLY_OPERATION_MANIFEST_BYTES,DOLLY_OPERATION_ABI,DOLLY_OPERATION_HFS,DOLLY_HFS_OPERATION_REVISION
    .long entry - _dolly_plugin_header
entry:
    jmp _dolly_hfs_plugin_entry
