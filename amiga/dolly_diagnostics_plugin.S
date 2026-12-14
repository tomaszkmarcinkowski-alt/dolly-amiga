#include "dolly_operation_plugin.h"
    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLO"
    .long DOLLY_OPERATION_MANIFEST_BYTES,DOLLY_OPERATION_ABI,DOLLY_OPERATION_DIAGNOSTICS,1
    .long entry - _dolly_plugin_header
entry:
    jmp _dolly_diagnostics_plugin_entry
