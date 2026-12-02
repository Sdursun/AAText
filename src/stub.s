| AAText - assembly entry points

        .text
        .even

| RawDoFmt() putchar callback: character in D0, forwarded to
| exec/RawPutChar() (LVO -516), which writes to the serial port.

        .globl  _aa_RawPutChProc
_aa_RawPutChProc:
        movem.l %d0-%d1/%a0-%a1/%a6,-(%sp)
        move.l  4,%a6
        jsr     -516(%a6)
        movem.l (%sp)+,%d0-%d1/%a0-%a1/%a6
        rts

| LONG aa_CallOnStack(struct StackSwapStruct *sss, LONG (*func)(APTR), APTR arg)
| Switches to the stack described by sss (exec/StackSwap, LVO -732),
| calls func(arg) there and switches back. Returns func's result.

        .globl  _aa_CallOnStack
_aa_CallOnStack:
        movem.l %d2/%a2-%a3/%a6,-(%sp)  | 16 bytes, args start at 20(sp)
        move.l  20(%sp),%a2             | sss
        move.l  24(%sp),%a3             | func
        move.l  28(%sp),%d2             | arg
        move.l  4,%a6
        move.l  %a2,%a0
        jsr     -732(%a6)               | StackSwap: now on the new stack
        move.l  %d2,-(%sp)
        jsr     (%a3)
        addq.l  #4,%sp
        move.l  %d0,%d2
        move.l  4,%a6
        move.l  %a2,%a0
        jsr     -732(%a6)               | StackSwap: back on the old stack
        move.l  %d2,%d0
        movem.l (%sp)+,%d2/%a2-%a3/%a6
        rts

| ---------------------------------------------------------------------
| Calling the original functions from C with register arguments.

| LONG aa_CallTextLength(fn, rp, string, count, gfx)
        .globl  _aa_CallTextLength
_aa_CallTextLength:
        movem.l %a2/%a6,-(%sp)          | 8 bytes, args start at 12(sp)
        move.l  12(%sp),%a2             | fn
        move.l  16(%sp),%a1
        move.l  20(%sp),%a0
        move.l  24(%sp),%d0
        move.l  28(%sp),%a6
        jsr     (%a2)
        movem.l (%sp)+,%a2/%a6
        rts

| LONG aa_CallTextExtent(fn, rp, string, count, te, gfx)
        .globl  _aa_CallTextExtent
_aa_CallTextExtent:
        movem.l %a2-%a3/%a6,-(%sp)      | 12 bytes, args start at 16(sp)
        move.l  16(%sp),%a3             | fn
        move.l  20(%sp),%a1
        move.l  24(%sp),%a0
        move.l  28(%sp),%d0
        move.l  32(%sp),%a2
        move.l  36(%sp),%a6
        jsr     (%a3)
        movem.l (%sp)+,%a2-%a3/%a6
        rts

| ULONG aa_CallTextFit(fn, rp, string, len, te, cte, dir, bw, bh, gfx)
        .globl  _aa_CallTextFit
_aa_CallTextFit:
        movem.l %d2-%d3/%a2-%a4/%a6,-(%sp)  | 24 bytes, args start at 28(sp)
        move.l  28(%sp),%a4             | fn
        move.l  32(%sp),%a1
        move.l  36(%sp),%a0
        move.l  40(%sp),%d0
        move.l  44(%sp),%a2
        move.l  48(%sp),%a3
        move.l  52(%sp),%d1
        move.l  56(%sp),%d2
        move.l  60(%sp),%d3
        move.l  64(%sp),%a6
        jsr     (%a4)
        movem.l (%sp)+,%d2-%d3/%a2-%a4/%a6
        rts
