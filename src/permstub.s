| AAText - template of the permanent patch block
|
| graphics.library is patched only once per boot. The first AAText copies
| this template to memory of its own that is never freed, registers it as
| the public semaphore "AAText.patch" and points the Text(), TextLength(),
| TextExtent() and TextFit() vectors at the stubs inside the copy. Later
| starts of AAText find the block and only fill in the hook pointers; QUIT
| clears them again and waits for the use counter. The vectors are never
| restored, so quitting does not race with callers or with other programs
| that patched the same functions after us.
|
| Everything below is position independent: the code reaches the fields
| PC-relative, the copy works at any address. The layout must match
| struct AAPatchBlock in patch.h (checked there at compile time).
|
| A stub with hook pointer NULL jumps straight to the original function
| with all registers unchanged. Otherwise it calls the hook (a C function)
| with the register arguments on the stack, as the old stubs did. The use
| counter is raised before the hook pointer is read and lowered only after
| the hook has returned, so a QUIT that cleared the hooks and saw the
| counter at 0 knows nobody is inside the hook code any more.

        .text
        .even

        .globl  _aa_PermBlock
        .globl  _aa_PermBlockEnd
        .globl  _aa_PermText
        .globl  _aa_PermTextLength
        .globl  _aa_PermTextExtent
        .globl  _aa_PermTextFit

_aa_PermBlock:
        .skip   48                      | struct SignalSemaphore + pad
        .long   0                       | 48 magic
        .word   0                       | 52 version
        .word   0                       | 54 size
pb_use: .long   0                       | 56 use counter
pb_hook:
        .long   0,0,0,0                 | 60 hook[4]
pb_orig:
        .long   0,0,0,0                 | 76 orig[4]
        .word   0,0,0,0                 | 92 entry[4]
        .long   0                       | 100 owner
        .long   0,0,0,0,0,0,0           | 104 reserved[7]
        .skip   16                      | 132 name
                                        | 148 code

| raise the use counter, keep all registers
        .macro  PS_ENTER idx
        move.l  %a0,-(%sp)
        lea     pb_use(%pc),%a0
        addq.l  #1,(%a0)
        move.l  (%sp)+,%a0
        move.l  pb_hook+4*\idx(%pc),-(%sp)      | sets Z when NULL
        beq.s   9f
        .endm

| after the hook: drop arguments and hook slot, lower the counter
        .macro  PS_LEAVE bytes
        lea     \bytes(%sp),%sp
        lea     pb_use(%pc),%a0
        subq.l  #1,(%a0)
        rts
        .endm

| no hook: the NULL slot on the stack saves a0 while the counter goes
| down, then jump to the original with every register as the caller set
        .macro  PS_PASS idx
9:      move.l  %a0,(%sp)
        lea     pb_use(%pc),%a0
        subq.l  #1,(%a0)
        move.l  (%sp)+,%a0
        move.l  pb_orig+4*\idx(%pc),-(%sp)
        rts
        .endm

| Text(rp, string, count)   A1, A0, D0
_aa_PermText:
        PS_ENTER 0
        move.l  %a6,-(%sp)
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  %a1,-(%sp)
        move.l  16(%sp),%a0
        jsr     (%a0)
        PS_LEAVE 20
        PS_PASS 0

| TextLength(rp, string, count)   A1, A0, D0
_aa_PermTextLength:
        PS_ENTER 1
        move.l  %a6,-(%sp)
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  %a1,-(%sp)
        move.l  16(%sp),%a0
        jsr     (%a0)
        PS_LEAVE 20
        PS_PASS 1

| TextExtent(rp, string, count, textExtent)   A1, A0, D0, A2
_aa_PermTextExtent:
        PS_ENTER 2
        move.l  %a6,-(%sp)
        move.l  %a2,-(%sp)
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  %a1,-(%sp)
        move.l  20(%sp),%a0
        jsr     (%a0)
        PS_LEAVE 24
        PS_PASS 2

| TextFit(rp, string, strLen, textExtent, constrainingExtent,
|         strDirection, constrainingBitWidth, constrainingBitHeight)
|   A1, A0, D0, A2, A3, D1, D2, D3
_aa_PermTextFit:
        PS_ENTER 3
        move.l  %a6,-(%sp)
        move.l  %d3,-(%sp)
        move.l  %d2,-(%sp)
        move.l  %d1,-(%sp)
        move.l  %a3,-(%sp)
        move.l  %a2,-(%sp)
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  %a1,-(%sp)
        move.l  36(%sp),%a0
        jsr     (%a0)
        PS_LEAVE 40
        PS_PASS 3

        .even
_aa_PermBlockEnd:
