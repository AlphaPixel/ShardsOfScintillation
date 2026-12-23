* trace_rays, reflect, fill_floor and fill_between from forest.c by hand, for any 680x0. The C versions are the reference: both must give the same bytes.
* GNU as: --register-prefix-optional. vasm (mot syntax): change .globl to xdef.
*
* a1 ray (already stepped past)  a5 tables  a6 row
* a2 start x  d7 start z  d5 rx  d6 rz  d4 rise per metre  a4 candidate list  a3 tree  d0-d3 scratch

RTAB = 4
RNEAR = 8
RUPUP = 16
RUP = 20
RDROP2 = 22
RND = 24
RS = 26
RX = 28
RZ = 30
RTOP = 32
RTINT = 35
RTINT2 = 37
RFLOOR = 38

* Tables, with the centre of signed ones
TSECTOR = 480+4160
TRSQ = 8672
TREC = 13280+1024
TSKY = 18402
TBULGE = 18658

* Tree fields, from the pointer after x, z and r14 are read
OTOP = 0
OLOW = 2
OK = 4
OS = 6
OC = 8
OTRUNK = 10

        .text
        .globl trace_rays
trace_rays:
        movem.l d2-d7/a2-a6,-(sp)
        movea.l 48(sp),a6
        movea.l 52(sp),a1
        movea.l RTAB(a6),a5
        bra     more

ray:    movea.w (a1)+,a2
        move.w  (a1)+,d7
        move.w  (a1)+,d5
        move.w  (a1)+,d6
        addq.l  #2,a1
        move.w  (a1)+,d4
        addq.l  #4,a1

* trees this way
        move.w  d6,d0
        asr.w   #3,d0
        andi.w  #-128,d0
        move.w  d5,d1
        asr.w   #8,d1
        asr.w   #1,d1
        andi.w  #-2,d1
        add.w   d1,d0
        lea     TSECTOR(a5),a4
        move.w  (a4,d0.w),d0
        movea.l RNEAR(a6),a4
        adda.w  d0,a4

next:   move.w  (a4)+,d0
        bmi     none
        lea     (a5,d0.w),a3
        move.w  (a3)+,d0
        sub.w   a2,d0
        move.w  (a3)+,d1
        sub.w   d7,d1
        move.w  d0,d2
        muls.w  d6,d2
        move.w  d1,d3
        muls.w  d5,d3
        sub.l   d3,d2
        bpl.s   right
        neg.l   d2
right:  cmp.l   (a3)+,d2
        bge.s   next
        muls.w  d5,d0
        muls.w  d6,d1
        add.l   d1,d0
        add.l   d0,d0
        add.l   d0,d0
        swap    d0
        tst.w   d0
        ble.s   next
        muls.w  d4,d0
        lsl.l   #4,d0
        swap    d0
        add.w   -8(a1),d0
        cmp.w   OLOW(a3),d0
        blt     under
        move.w  OTOP(a3),d1
        sub.w   d0,d1
        muls.w  OK(a3),d1
        cmp.l   d1,d2
        bge.s   next

* a tree in a tree: sky or floor, by the second bounce's rise
        add.l   d2,d2
        add.l   d2,d2
        swap    d2
        moveq   #0,d0
        move.w  d2,d0
        lsl.l   #6,d0
        add.l   d1,d1
        add.l   d1,d1
        swap    d1
        addq.w  #1,d1
        divs.w  d1,d0
        lea     TBULGE(a5),a2
        moveq   #0,d3
        move.b  (a2,d0.w),d3
        muls.w  OC(a3),d3
        asr.l   #7,d3
        move.w  OS(a3),d2
        move.w  d4,d0
        muls.w  d2,d0
        lsl.l   #4,d0
        swap    d0
        sub.w   d3,d0
        muls.w  d2,d0
        lsl.l   #3,d0
        swap    d0
        lsl.w   #2,d4
        sub.w   d0,d4
        bmi.s   ground
        asr.w   #8,d4
        lea     TSKY(a5),a2
        move.b  (a2,d4.w),d0
        or.b    RTINT2(a6),d0
        bra     done
ground: moveq   #22,d0
        or.b    RTINT2(a6),d0
        bra     done

under:  tst.w   d0
        ble     next
        add.l   d2,d2
        add.l   d2,d2
        swap    d2
        cmp.w   OTRUNK(a3),d2
        bge     next
        moveq   #24,d0
        bra.s   tinted
haze:   moveq   #22,d0
        bra.s   tinted

none:   tst.w   d4
        bmi.s   down
        asr.w   #6,d4
        cmpi.w  #255,d4
        ble.s   sky
        move.w  #255,d4
sky:    lea     TSKY(a5),a2
        move.b  (a2,d4.w),d0
        bra.s   tinted

down:   neg.w   d4
        move.w  -8(a1),d0
        move.w  d0,d1
        asr.w   #2,d1
        cmp.w   d4,d1
        bge.s   haze
        ext.l   d0
        lsl.l   #8,d0
        lsl.l   #4,d0
        divs.w  d4,d0
        muls.w  d0,d5
        add.l   d5,d5
        add.l   d5,d5
        swap    d5
        add.w   a2,d5
        muls.w  d0,d6
        add.l   d6,d6
        add.l   d6,d6
        swap    d6
        add.w   d7,d6
        lsr.w   #8,d5
        moveq   #0,d0
        move.w  d6,d0
        move.b  d5,d0
        movea.l RFLOOR(a6),a3
        move.b  (a3,d0.l),d0
tinted: or.b    RTINT(a6),d0
done:   movea.l -4(a1),a0
        move.b  d0,(a0)
more:   cmpa.l  56(sp),a1
        bcs     ray
        movem.l (sp)+,d2-d7/a2-a6
        rts

* a0 row  a1 column  a2 line down the cone  a3 tables, then the ray  d0 drop from the tip  d1 rise  d4 d.n
        .globl reflect
reflect:
        movem.l d2-d7/a2-a3,-(sp)
        movea.l 36(sp),a0
        movea.l 40(sp),a1
        move.w  44(sp),d0
        andi.w  #-16,d0
        movea.l (a0),a2
        adda.w  d0,a2
        movea.l RTAB(a0),a3
        move.w  RUP(a0),d1
        move.w  8(a2),d0
        muls.w  d1,d0
        swap    d0
        asr.w   #3,d0
        andi.w  #-2,d0
        lea     TREC(a3),a3
        move.w  (a3,d0.w),d0
        muls.w  RDROP2(a0),d0
        add.l   d0,d0
        swap    d0
        move.w  (a1)+,d5
        move.w  (a1)+,d6
        move.w  (a2)+,d2
        move.w  (a2)+,d3
        move.w  d5,d4
        muls.w  d2,d4
        move.w  d6,d7
        muls.w  d3,d7
        add.l   d7,d4
        add.l   d4,d4
        swap    d4
        add.w   RND(a0),d4
        ble.s   1f
        moveq   #0,d4
1:      muls.w  d4,d2
        add.l   d2,d2
        add.l   d2,d2
        swap    d2
        sub.w   d2,d5
        muls.w  d4,d3
        add.l   d3,d3
        add.l   d3,d3
        swap    d3
        sub.w   d3,d6
        muls.w  RS(a0),d4
        lsl.l   #3,d4
        swap    d4
        sub.w   d4,d1
        move.w  d1,d2
        muls.w  d2,d2
        neg.l   d2
        add.l   (a1),d2
        add.l   RUPUP(a0),d2
        swap    d2
        asr.w   #2,d2
        cmpi.w  #48,d2
        blt.s   steep
        add.w   d2,d2
        lea     TRSQ-TREC(a3),a3
        move.w  (a3,d2.w),d2
        movea.l 48(sp),a3
        move.w  d0,d3
        muls.w  (a2)+,d3
        swap    d3
        add.w   RX(a0),d3
        move.w  d3,(a3)+
        move.w  d0,d3
        muls.w  (a2),d3
        swap    d3
        add.w   RZ(a0),d3
        move.w  d3,(a3)+
        muls.w  d2,d5
        lsl.l   #5,d5
        swap    d5
        move.w  d5,(a3)+
        muls.w  d2,d6
        lsl.l   #5,d6
        swap    d6
        move.w  d6,(a3)+
        move.w  RTOP(a0),d3
        sub.w   d0,d3
        move.w  d3,(a3)+
        muls.w  d2,d1
        lsl.l   #3,d1
        swap    d1
        move.w  d1,(a3)
        moveq   #1,d0
        movem.l (sp)+,d2-d7/a2-a3
        rts
steep:  moveq   #0,d0
        movem.l (sp)+,d2-d7/a2-a3
        rts

* a0 pixel  a1 texture  d0 row texel.fraction and column fraction  d1 column texel and more row fraction
* d2, d3 their steps  d4 texel address  d6 longs left  d7 UNSET. Only addx touches the X flag in the loops.
        .globl fill_floor
fill_floor:
        movem.l d2-d7,-(sp)
        movea.l 28(sp),a0
        move.l  32(sp),d6
        move.w  36(sp),d1
        move.w  38(sp),d0
        swap    d0
        move.w  40(sp),d0
        swap    d1
        move.w  42(sp),d1
        swap    d1
        move.w  44(sp),d3
        move.w  46(sp),d2
        swap    d2
        move.w  48(sp),d2
        swap    d3
        move.w  50(sp),d3
        swap    d3
        movea.l 52(sp),a1
        moveq   #0,d7
        subq.w  #1,d6
        move.l  d2,d4
        clr.w   d4
        add.l   d4,d0
        moveq   #0,d4
four:   cmp.l   (a0),d7
        bne.s   some
        .rept   4
        move.w  d0,d4
        move.b  d1,d4
        move.b  (a1,d4.l),(a0)+
        addx.l  d3,d1
        addx.l  d2,d0
        .endr
        dbra    d6,four
        movem.l (sp)+,d2-d7
        rts
some:   .rept   4
        cmp.b   (a0)+,d7
        bne.s   1f
        move.w  d0,d4
        move.b  d1,d4
        move.b  (a1,d4.l),-1(a0)
1:      addx.l  d3,d1
        addx.l  d2,d0
        .endr
        dbra    d6,four
        movem.l (sp)+,d2-d7
        rts

* a0 pixel  a1 below  a2 above  a3 end  d4 tint  d5 tint four times  d6 mask  d7 UNSET
        .globl fill_between
fill_between:
        movem.l d2-d7/a2-a3,-(sp)
        movea.l 36(sp),a0
        movea.l 40(sp),a3
        move.l  44(sp),d0
        movea.l a0,a1
        adda.l  d0,a1
        movea.l a0,a2
        suba.l  d0,a2
        move.l  48(sp),d4
        move.w  d4,d5
        lsl.w   #8,d5
        or.w    d4,d5
        move.w  d5,d0
        swap    d5
        move.w  d0,d5
        move.l  #0x60606060,d6
        moveq   #0,d7
        bra.s   check
long:   move.l  (a0),d0
        cmp.l   d7,d0
        bne.s   byte
        move.l  (a1),d0
        cmp.l   (a2),d0
        bne.s   byte
        move.l  d0,d1
        and.l   d6,d1
        cmp.l   d5,d1
        bne.s   byte
        move.l  d0,(a0)+
        addq.l  #4,a1
        addq.l  #4,a2
check:  move.l  a3,d3
        sub.l   a0,d3
        ble.s   filled
        moveq   #3,d0
        cmp.l   d0,d3
        ble.s   byte
        move.w  a0,d1
        and.w   d0,d1
        beq.s   long
byte:   cmp.b   (a0)+,d7
        bne.s   pass
        move.b  (a1)+,d0
        move.b  (a2)+,d1
        move.b  d0,d2
        and.b   d6,d2
        cmp.b   d4,d2
        bne.s   after
        cmp.b   d0,d1
        beq.s   fill
        move.b  d1,d2
        sub.b   d0,d2
        addq.b  #1,d2
        cmpi.b  #2,d2
        bhi.s   after
        move.b  d0,d2
        or.b    d1,d2
        btst    #4,d2
        bne.s   after
        eor.b   d0,d1
        andi.b  #0xe0,d1
        bne.s   after
fill:   move.b  d0,-1(a0)
after:  move.w  a0,d1
        andi.w  #3,d1
        beq.s   check
        cmpa.l  a3,a0
        bcs.s   byte
filled: movem.l (sp)+,d2-d7/a2-a3
        rts
pass:   addq.l  #1,a1
        addq.l  #1,a2
        bra.s   after
