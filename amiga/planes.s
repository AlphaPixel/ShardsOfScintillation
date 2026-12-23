* Chunky to planar for aga.c: n blocks of 32 screen pixels, one byte each, to a longword in each of 8 planes.
* planes320(const u8 *from, u32 *out, u8 *solid, int n)  one pixel per byte
* planes160(const u8 *from, u32 *out, u8 *solid, int n)  each byte makes two pixels
* solid holds, for each block, the one colour this buffer already shows there, or 255. Such blocks are skipped: mostly sky.
* GNU as: --register-prefix-optional

PLANE = 40*200

        .macro  SWAPBITS a, b, n, mask          | exchange a's low half of every 2n bits with b's high half
        move.l  \b,d4
        lsr.l   #\n,d4
        eor.l   \a,d4
        and.l   \mask,d4
        eor.l   d4,\a
        lsl.l   #\n,d4
        eor.l   d4,\b
        .endm
        .macro  WORDS a, b                      | the same for 16 bits
        move.l  \a,d4
        swap    \b
        move.w  \b,\a
        swap    \b
        swap    d4
        move.w  \b,d4
        move.l  d4,\b
        .endm
        .macro  PUT reg, plane                  | a1 points at plane 4, to keep offsets in 16 bits
        move.l  \reg,((\plane)-4)*PLANE(a1)
        .endm
        .macro  ENTER
        movem.l d2-d7/a2-a6,-(sp)
        movea.l 48(sp),a0
        movea.l 52(sp),a1
        movea.l 56(sp),a5
        move.l  60(sp),d7
        subq.l  #8,sp
        lea     4*PLANE(a1),a1
        subq.w  #1,d7
        .endm

        .text
        .globl  planes320, planes160
planes320:
        ENTER
block:  move.l  (a0)+,d0
        move.l  (a0)+,d1
        move.l  (a0)+,d2
        move.l  (a0)+,d3
        cmp.l   d0,d1
        bne.s   mixed
        cmp.l   d0,d2
        bne.s   mixed
        cmp.l   d0,d3
        bne.s   mixed
        cmp.l   (a0),d0
        bne.s   mixed
        cmp.l   4(a0),d0
        bne.s   mixed
        cmp.l   8(a0),d0
        bne.s   mixed
        cmp.l   12(a0),d0
        bne.s   mixed
        move.l  d0,d4
        rol.l   #8,d4
        cmp.l   d0,d4
        bne.s   mixed
        cmp.b   (a5),d0
        bne.s   fresh
        lea     16(a0),a0
        addq.l  #1,a5
        addq.l  #4,a1
        dbra    d7,block
        bra     leave
fresh:  move.b  d0,(a5)+
        bra.s   go
mixed:  st      (a5)+
go:     move.l  #0x00ff00ff,d5
        move.l  #0x0f0f0f0f,d6
        SWAPBITS d0,d2,8,d5
        SWAPBITS d1,d3,8,d5
        SWAPBITS d0,d1,4,d6
        SWAPBITS d2,d3,4,d6
        movea.l d0,a2
        movea.l d1,a3
        movea.l d2,a4
        movea.l d3,a6
        move.l  (a0)+,d0
        move.l  (a0)+,d1
        move.l  (a0)+,d2
        move.l  (a0)+,d3
        SWAPBITS d0,d2,8,d5
        SWAPBITS d1,d3,8,d5
        SWAPBITS d0,d1,4,d6
        SWAPBITS d2,d3,4,d6
        move.l  d1,(sp)
        move.l  d3,4(sp)
        move.l  a2,d1
        move.l  a4,d3
        move.l  #0x33333333,d5
        move.l  #0x55555555,d6
        WORDS   d1,d0
        WORDS   d3,d2
        SWAPBITS d1,d0,2,d5
        SWAPBITS d3,d2,2,d5
        SWAPBITS d1,d3,1,d6
        PUT     d1,7
        SWAPBITS d0,d2,1,d6
        PUT     d3,6
        move.l  a3,d1
        PUT     d0,5
        move.l  a6,d3
        move.l  (sp),d0
        PUT     d2,4
        move.l  4(sp),d2
        WORDS   d1,d0
        WORDS   d3,d2
        SWAPBITS d1,d0,2,d5
        SWAPBITS d3,d2,2,d5
        SWAPBITS d1,d3,1,d6
        PUT     d1,3
        SWAPBITS d0,d2,1,d6
        PUT     d3,2
        PUT     d0,1
        PUT     d2,0
        addq.l  #4,a1
        dbra    d7,block
leave:  addq.l  #8,sp
        movem.l (sp)+,d2-d7/a2-a6
        rts

        .macro  DOUBLED reg, plane              | reg holds 16 pairs of bits, for this plane and the next one down
        move.l  \reg,d4
        and.l   d6,d4
        eor.l   d4,\reg
        move.l  d4,d5
        lsr.l   #1,d5
        or.l    d5,d4
        PUT     d4,\plane
        move.l  \reg,d5
        add.l   d5,d5
        or.l    d5,\reg
        PUT     \reg,(\plane-1)
        .endm

planes160:
        ENTER
half:   move.l  (a0)+,d0
        move.l  (a0)+,d1
        move.l  (a0)+,d2
        move.l  (a0)+,d3
        cmp.l   d0,d1
        bne.s   mixed2
        cmp.l   d0,d2
        bne.s   mixed2
        cmp.l   d0,d3
        bne.s   mixed2
        move.l  d0,d4
        rol.l   #8,d4
        cmp.l   d0,d4
        bne.s   mixed2
        cmp.b   (a5),d0
        bne.s   fresh2
        addq.l  #1,a5
        addq.l  #4,a1
        dbra    d7,half
        bra     leave
fresh2: move.b  d0,(a5)+
        bra.s   go2
mixed2: st      (a5)+
go2:    move.l  #0x00ff00ff,d5
        move.l  #0x0f0f0f0f,d6
        WORDS   d0,d2
        WORDS   d1,d3
        SWAPBITS d0,d1,8,d5
        SWAPBITS d2,d3,8,d5
        SWAPBITS d0,d2,4,d6
        SWAPBITS d1,d3,4,d6
        move.l  #0x33333333,d5
        SWAPBITS d0,d1,2,d5
        SWAPBITS d2,d3,2,d5
        move.l  #0xaaaaaaaa,d6
        DOUBLED d0,7
        DOUBLED d1,5
        DOUBLED d2,3
        DOUBLED d3,1
        addq.l  #4,a1
        dbra    d7,half
        bra     leave
