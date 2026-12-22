* trace_run from forest.c by hand, for any 680x0. The C version is the reference: both must give the same bytes.
* GNU as: --register-prefix-optional. vasm (mot syntax): change .globl to xdef.
*
* a0 pixel  a1 column  a5 tables  a6 row  d7 bin position, 20 fraction bits
* While tracing: a2 px  d7 pz  d5 rx  d6 rz  d4 rise per metre  a4 candidate list  a3 tree  d0-d3 scratch

RBIN = 0
RTAB = 4
RNEAR = 8
RSTEP = 12
RUPUP = 16
RUP = 20
RDROP = 22
RND = 24
RY = 26
RS = 28
RX = 30
RZ = 32
RTOP = 34
RTINT = 37
RTINT2 = 39
RCOARSE = 40
RFLOOR = 44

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

* Locals: end of run, saved d7, repeat flag, height of the hit
END = 0
SAVE = 4
AGAIN = 8
PY = 10

        .text
        .globl trace_run
trace_run:
        movem.l d2-d7/a2-a6,-(sp)
        movea.l 48(sp),a6
        movea.l 52(sp),a0
        movea.l 56(sp),a1
        move.l  60(sp),d0
        move.l  64(sp),d7
        movea.l RTAB(a6),a5
        add.l   a0,d0
        lea     -12(sp),sp
        move.l  d0,END(sp)
        clr.w   AGAIN(sp)

pixel:  cmpi.b  #-1,(a0)
        bne     hidden
        move.l  d7,d0
        swap    d0
        andi.w  #-16,d0
        movea.l RBIN(a6),a2
        adda.w  d0,a2
        move.w  RY(a6),d0
        cmp.w   10(a2),d0
        bgt     hidden
        tst.w   AGAIN(sp)
        bne     copy
        move.w  RCOARSE(a6),AGAIN(sp)

* where on the cone
        move.w  RUP(a6),d0
        muls.w  8(a2),d0
        swap    d0
        asr.w   #4,d0
        add.w   d0,d0
        lea     TREC(a5),a4
        move.w  (a4,d0.w),d0
        muls.w  RDROP(a6),d0
        add.l   d0,d0
        swap    d0
        move.w  d0,d1
        muls.w  4(a2),d1
        swap    d1
        add.w   RX(a6),d1
        movea.w d1,a3
        move.l  d7,SAVE(sp)
        move.w  d0,d7
        muls.w  6(a2),d7
        swap    d7
        add.w   RZ(a6),d7
        neg.w   d0
        add.w   RTOP(a6),d0
        move.w  d0,PY(sp)

* reflect: d - 2(d.n)n
        move.w  (a1),d5
        move.w  2(a1),d6
        move.w  d5,d0
        muls.w  (a2),d0
        move.w  d6,d1
        muls.w  2(a2),d1
        add.l   d1,d0
        add.l   d0,d0
        swap    d0
        add.w   RND(a6),d0
        ble.s   facing
        moveq   #0,d0
facing: move.w  d0,d1
        muls.w  (a2),d1
        add.l   d1,d1
        add.l   d1,d1
        swap    d1
        sub.w   d1,d5
        move.w  d0,d1
        muls.w  2(a2),d1
        add.l   d1,d1
        add.l   d1,d1
        swap    d1
        sub.w   d1,d6
        muls.w  RS(a6),d0
        lsl.l   #3,d0
        swap    d0
        move.w  RUP(a6),d4
        sub.w   d0,d4

* make the level part unit length
        move.l  4(a1),d0
        add.l   RUPUP(a6),d0
        move.w  d4,d1
        muls.w  d1,d1
        sub.l   d1,d0
        swap    d0
        asr.w   #2,d0
        cmpi.w  #48,d0
        blt     zenith
        add.w   d0,d0
        lea     TRSQ(a5),a4
        move.w  (a4,d0.w),d0
        muls.w  d0,d5
        lsl.l   #5,d5
        swap    d5
        muls.w  d0,d6
        lsl.l   #5,d6
        swap    d6
        muls.w  d0,d4
        lsl.l   #3,d4
        swap    d4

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
        movea.l a3,a2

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
        add.w   PY(sp),d0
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
zenith: moveq   #15,d0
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
        move.w  PY(sp),d0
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
done:   move.b  d0,(a0)
        move.l  SAVE(sp),d7
step:   addq.l  #1,a0
        addq.l  #8,a1
        add.l   RSTEP(a6),d7
        cmpa.l  END(sp),a0
        bcs     pixel
        lea     12(sp),sp
        movem.l (sp)+,d2-d7/a2-a6
        rts

copy:   move.b  -1(a0),(a0)
hidden: clr.w   AGAIN(sp)
        bra.s   step
