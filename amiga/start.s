* First code in the program, and the baked tables
        .text
        .globl _start
_start: movem.l d2-d7/a2-a6,-(sp)
        move.l  a0,-(sp)
        jsr     start
        addq.l  #4,sp
        movem.l (sp)+,d2-d7/a2-a6
        rts
        .globl baked
        .balign 4
baked:  .incbin "tables.bin"
