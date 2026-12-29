/* Pure host replay helper. Input and output are distinct bounded arrays
 * supplied by the test harness. Repack a full-height correction for a
 * four-row earlier receiver start. The original array is read-only.
 * x0 = source, w1 = length in halfwords including 0xffff
 * x2 = output, w3 = capacity in halfwords. Return zero on rejection.
 * No caller may publish a rejected output. The host owns cache and lifetime.
 */
.text
.balign 16
rebase_rows:
    cbz x0, .Lbad
    cbz x2, .Lbad
    orr x4, x0, x2
    tst x4, #15
    b.ne .Lbad
    mov w4, #0xdec3
    movk w4, #1, lsl #16
    cbz w1, .Lbad
    cmp w1, w4
    b.hi .Lbad
    cmp w3, #0x20, lsl #12
    b.hi .Lbad
    add w4, w1, #1
    cmp w3, w4
    b.lo .Lbad
    adds x4, x0, w1, uxtw #1
    b.cs .Lbad
    adds x5, x2, w3, uxtw #1
    b.cs .Lbad
    cmp x2, x4
    b.hs .Lvalid
    cmp x0, x5
    b.lo .Lbad
.Lvalid:
    mov w4, wzr             /* output count */
    mov w5, wzr             /* absolute last input row */
    mov w6, wzr             /* input upper page */
    mov w7, wzr             /* output upper page */
    mov w8, wzr             /* require a row after page marker */
    mov w9, wzr             /* require a pixel after row or column prefix */
    mov w10, #0xf000
    mov w11, #0xffff
    mov w16, #5574
    mov w17, #0xd002
    mov w15, wzr
.Lnext:
    ldrh w12, [x0], #2
    sub w1, w1, #1
    cmp w12, w11
    b.eq .Lend
    cbz w1, .Lbad
    cmp w12, w10
    b.hs .Lpage
    cbnz w15, .Lbad
    lsr w13, w12, #12
    cmp w13, #14
    b.eq .Lrow
    cbz w5, .Lbad
    cbnz w8, .Lbad
    cmp w13, #13
    b.ne .Lpixel
    cmp w12, w17
    b.hi .Lbad
    sub w13, w17, #1
    cmp w12, w13
    b.lo .Lbad
    mov w9, #1
    b .Lpush
.Lpixel:
    mov w9, wzr
    b .Lpush
.Lpage:
    cbnz w6, .Lbad
    cbnz w9, .Lbad
    cmp w12, w10
    b.ne .Lhigh
    cbnz w15, .Lbad
    and w13, w4, #7
    cmp w13, #7
    b.ne .Lbad
    mov w15, #1
    b .Lnext
.Lhigh:
    add w13, w10, #1
    cmp w12, w13
    b.ne .Lbad
    add w13, w4, w15
    and w13, w13, #7
    cmp w13, #7
    b.eq .Lbad
    mov w15, wzr
    mov w6, #0x1000
    mov w8, #1
    b .Lnext
.Lrow:
    cbnz w9, .Lbad
    and w13, w12, #0xfff
    add w13, w13, w6
    cmp w13, #54
    b.lo .Lbad
    cmp w13, w16
    b.hs .Lbad
    cmp w13, w5
    b.ls .Lbad
    mov w5, w13
    mov w8, wzr
    mov w9, #1
    sub w13, w13, #4
    cbnz w7, .Lcode
    tbz w13, #12, .Lcode
    and w14, w4, #7
    cmp w14, #7
    b.ne .Lswitch
    strh w10, [x2], #2
    add w4, w4, #1
.Lswitch:
    add w14, w10, #1
    strh w14, [x2], #2
    add w4, w4, #1
    mov w7, #1
.Lcode:
    mov w12, #0xe000
    bfxil w12, w13, #0, #12
.Lpush:
    strh w12, [x2], #2
    add w4, w4, #1
    b .Lnext
.Lend:
    orr w8, w8, w9
    orr w8, w8, w15
    orr w8, w8, w1
    cbnz w8, .Lbad
    strh w11, [x2]
    add w0, w4, #1
    ret
.Lbad:
    mov w0, wzr
    ret
