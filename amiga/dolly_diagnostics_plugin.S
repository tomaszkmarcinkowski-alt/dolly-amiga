#include "dolly_operation_plugin.h"
#ifndef DOLLY_DIAG_SEGMENT_ID
#define DOLLY_DIAG_SEGMENT_ID DOLLY_OPERATION_DIAGNOSTICS
#endif
    .text
    .globl _dolly_plugin_header
_dolly_plugin_header:
    .ascii "DOLO"
    .long DOLLY_OPERATION_MANIFEST_BYTES,DOLLY_OPERATION_ABI,DOLLY_DIAG_SEGMENT_ID,1
    .long entry - _dolly_plugin_header
entry:
    jmp _dolly_diagnostics_plugin_entry
