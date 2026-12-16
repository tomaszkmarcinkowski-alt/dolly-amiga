    .text
    .globl _dolly_qa_exec_open
_dolly_qa_exec_open:
    move.l %d0,-(%sp)
    move.l %a1,-(%sp)
    move.l %a6,-(%sp)
    jsr _dolly_qa_exec_open_c
    lea 12(%sp),%sp
    rts

    .globl _dolly_qa_exec_close
_dolly_qa_exec_close:
    move.l %a1,-(%sp)
    move.l %a6,-(%sp)
    jsr _dolly_qa_exec_close_c
    addq.l #8,%sp
    rts

    .globl _dolly_qa_exec_expunge
_dolly_qa_exec_expunge:
    move.l %a6,-(%sp)
    jsr _dolly_qa_exec_expunge_c
    addq.l #4,%sp
    rts

    .globl _dolly_qa_exec_reserved
_dolly_qa_exec_reserved:
    moveq #0,%d0
    rts

    .globl _dolly_qa_exec_beginio
_dolly_qa_exec_beginio:
    move.l %a1,-(%sp)
    move.l %a6,-(%sp)
    jsr _dolly_qa_exec_beginio_c
    addq.l #8,%sp
    rts

    .globl _dolly_qa_exec_abortio
_dolly_qa_exec_abortio:
    move.l %a1,-(%sp)
    move.l %a6,-(%sp)
    jsr _dolly_qa_exec_abortio_c
    addq.l #8,%sp
    rts

    .globl _dolly_qa_exec_make
_dolly_qa_exec_make:
    /* NDK inline MakeLibrary casts void* to function pointer; call
     * directly with null init data/code, and no resident segment. */
    movem.l %a2/%a6,-(%sp)
    move.l 12(%sp),%a0
    suba.l %a1,%a1
    suba.l %a2,%a2
    move.l 16(%sp),%d0
    moveq #0,%d1
    move.l 4.w,%a6
    jsr -84(%a6)
    movem.l (%sp)+,%a2/%a6
    rts
