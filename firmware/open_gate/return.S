/* The preview edge ordering comes from C3.11. Reserve 16 bytes beyond the i-menu.
   No gate on the recorder, initial boot or a later preview request. */
#define TOKEN       0xa0ff6fd18
#define REPORT      0xa0ff6fd20
#define WITNESS     0xa0ff6fd24
#define APPLIED     0xa0ff6f1fa
#define CTX         0xa029bdce8
#define PHASE       0xa03bc22d4
#define CTRL        0xa03bc1ea4
#define ACTIVE      0xa03bc21d8
#define OWED        0xa03bc26e8
#define LIST        0xa03b837a0
#define SENSOR      0xa03bbb63c
#define WRITER      0xa0460bb1c
#define STAGE       0xa0496f470
#define GROUP       0xa0496efe0
.text
.balign 16
.macro save
    stp x9,x10,[sp,#-48]!
    stp x11,x12,[sp,#16]
    mrs x10,nzcv
    stp x10,x13,[sp,#32]
.endm
.macro restore
    ldp x10,x13,[sp,#32]
    msr nzcv,x10
    ldp x11,x12,[sp,#16]
    ldp x9,x10,[sp],#48
.endm
.macro expect addr, value, fail
    ldr x13,=\addr
    ldar w13,[x13]
    cmp w13,#\value
    b.ne \fail
.endm
reset:
    ldr x9,=TOKEN
    stp xzr,xzr,[x9]
    b original_409485e0
commit:
    save
    ldr x9,=CTX
    cmp x22,x9
    b.ne .Lcommitted
    ldr x9,=TOKEN
    stlr xzr,[x9]
    ldr x11,=PHASE
    ldar w11,[x11]
    cmp w11,#7
    b.eq 1f
    str xzr,[x9,#8]
1:
    cmp w0,#14
    b.ne .Lcommitted
    ldr x10,=APPLIED
    ldarb w10,[x10]
    cmp w10,#1
    b.ne .Lcommitted
    expect CTX,7,.Lcommitted
    expect PHASE,7,.Lcommitted
    expect CTRL,16,.Lcommitted
    expect SENSOR,15,.Lcommitted
    ldr x13,=WRITER
    ldar w13,[x13]
    bic w13,w13,#2
    cbnz w13,.Lcommitted
    expect OWED,0,.Lcommitted
    ldr x10,=ACTIVE
    ldar x10,[x10]
    cbz x10,.Lcommitted
    tst x10,#7
    b.ne .Lcommitted
    stlr x10,[x9]
.Lcommitted:
    restore
    b original_4094a010

/* A preview FE makes the next FF eligible. If the startup FF reached
   the worker first, consume the token at most once at the precise call. */
edges:
    save
    ldr x9,=TOKEN
    ldar x10,[x9]
    cbz x10,.Ledge
    ldr x11,=ACTIVE
    ldar x11,[x11]
    cmp x10,x11
    b.ne .Ledge
    ldr w11,=0x04190149
    cmp w0,w11
    b.ne .Ledge
    ldr x11,=0x40f58e18
    cmp x30,x11
    b.ne .Ledge
    ldaxr x12,[x9]
    cmp x12,x10
    b.ne .Ledgeclear
    stlxr w11,xzr,[x9]
    b .Ledge
.Ledgeclear:
    clrex
.Ledge:
    restore
    str x20,[sp,#-32]!
    b original_40f4bc74
callback:
    save
    ldr x9,=TOKEN
    ldar x10,[x9]
    cbz x10,.Lforward
    ldr x11,=ACTIVE
    ldar x11,[x11]
    cmp x10,x11
    b.ne .Lforward
    ldr x11,=0x40f4cc58
    cmp x8,x11
    b.ne .Lforward
    ldr w11,=0x04190001
    cmp w0,w11
    b.ne .Lforward
    expect PHASE,7,.Lforward
    expect CTX,14,.Lforward
    expect CTRL,8,.Lforward
    expect SENSOR,6,.Lforward
    expect WRITER,0,.Lforward
    expect OWED,0,.Lforward
    expect LIST,0,.Lforward
    ldaxr x12,[x9]
    cmp x12,x10
    b.ne .Lclear
    stlxr w11,xzr,[x9]
    cbnz w11,.Lforward
    restore
    mov w0,wzr
    ret
.Lclear:
    clrex
.Lforward:
    restore
    br x8
.ltorg

/* The original caller reserves +0..11. Use +4 for the separate cancel
   status, +8 for its attempted flag. Leave the primary result at +12. */
init_stop:
    str xzr,[sp,#8]
    b original_4115fb10

/* No clock scaling. One extra wait on the same event. Read the exact OS
   result before the standard boolean wrapper would discard it. */
.macro mark n
    mov w9,#\n
    stlr w9,[x27]
.endm
.macro primary delay
    mov w0,w24
    mov w1,#0x40
    mov w2,#2
    mov x3,x26
    mov w4,#\delay
    bl original_4017c040
    mov w28,w0
    bl original_40183490
    cbnz w0,.Lrejected
.endm
stop_wait:
    cmp w1,#0x40
    b.ne .Lnormal
    cbnz w21,.Lnormal
    ldr x10,[sp,#0x38]
    ldr x9,=0x4115f85c
    cmp x10,x9
    b.ne .Lnormal
    ldr x9,=APPLIED
    ldarb w9,[x9]
    cmp w9,#1
    b.ne .Lnormal
    expect PHASE,6,.Lnormal
    expect CTRL,14,.Lnormal
    expect SENSOR,13,.Lnormal
    expect WRITER,2,.Lnormal
    expect CTX,7,.Lnormal
    expect CTX+0xa8,3,.Lnormal
    ldr x10,=ACTIVE
    ldar x10,[x10]
    cbz x10,.Lnormal
    tst x10,#7
    b.ne .Lnormal
    ldr x9,=OWED
    ldar w9,[x9]
    cmp w9,#3
    b.hi .Lnormal
    stp x24,x25,[sp,#-64]!
    stp x26,x27,[sp,#16]
    stp x28,x30,[sp,#32]
    mov x25,x10
    mov x26,x2
    ldr x27,=REPORT
    ldar w24,[x19]
    str wzr,[x27,#4]
    mark 1
    primary 150
    cbz w28,.Limmediate
    cmn w28,#50
    b.ne .Lrejected
    bl owned
    cbz w0,.Lrejected
    mark 2
    str wzr,[x26]
late_wait:
    primary 40
    cbz w28,.Llate
    cmn w28,#50
    b.ne .Lrejected
    bl owned
    cbz w0,.Lrejected
    expect OWED,0,.Lrejected
    /* Clear only the two alternate flags, then poll once for a primary
       completion racing the end of the extra wait. Never issue both paths
       on a known primary completion. */
    mov w0,w24
    mov w1,#0x80
    movk w1,#0x20,lsl #16
    mvn w1,w1
    bl original_4017b95c
    cbnz w0,.Lrejected
    str wzr,[x26]
race_wait:
    primary 0
    cbz w28,.Llate
    cmn w28,#50
    b.ne .Lrejected
    bl owned
    cbz w0,.Lrejected
    expect OWED,0,.Lrejected
    /* Same mapped view and two read-only samples as the FF dispatcher.
       A disabled or pending alternate indication cannot prove freshness. */
    ldr x9,=0xa0280d8d0
    ldr x9,[x9]
    mov x10,#0x15080000
    cmp x9,x10
    b.ne .Lrejected
    ldr w10,[x9,#0x50]
    tbz w10,#10,.Lrejected
    ldr w10,[x9,#0x54]
    tbnz w10,#10,.Lrejected
    tbnz w10,#18,.Lrejected
    b issue_cancel
.Limmediate:
    ldr w9,[x26]
    tbz w9,#6,.Lrejected
    mark 3
    b .Ltrue
.Llate:
    bl owned
    cbz w0,.Lrejected
    ldr w9,[x26]
    tbz w9,#6,.Lrejected
    mark 4
.Ltrue:
    mov w0,#1
    b .Lreturn
.Lrejected:
    mark 8
.Lfalse:
    mov w0,wzr
.Lreturn:
    ldp x28,x30,[sp,#32]
    ldp x26,x27,[sp,#16]
    ldp x24,x25,[sp],#64
    ret
.Lnormal:
    b original_40d2be54

owned:
    ldar w9,[x19]
    cmp w9,w24
    b.ne .Lwrong
    ldr x9,=ACTIVE
    ldar x9,[x9]
    cmp x9,x25
    b.ne .Lwrong
    ldr x9,=APPLIED
    ldarb w9,[x9]
    cmp w9,#1
    b.ne .Lwrong
    expect PHASE,6,.Lwrong
    expect CTRL,14,.Lwrong
    expect SENSOR,13,.Lwrong
    expect WRITER,2,.Lwrong
    expect CTX,7,.Lwrong
    expect CTX+0xa8,3,.Lwrong
    ldr x9,=STAGE
    ldarb w10,[x9]
    mov w11,#3
    mov w12,#6
    ldr w13,[sp,#72]
    cmp w13,#0
    csel w11,w11,w12,eq
    cmp w10,w11
    b.ne .Lwrong
    ldrb w10,[x9,#0x78]
    cbnz w10,.Lwrong
    mov w0,#1
    ret
.Lwrong:
    mov w0,wzr
    ret
.ltorg

/* Native alternate from sequence 17. The ordinary Stop already issued
   3049. A different operation must receive its own late acknowledgement. */
issue_cancel:
    mark 5
    mov w9,#1
    str w9,[sp,#72]
    mov w0,#6
    bl original_41151100
    mov w0,#8
    mov w1,#6
    mov w2,wzr
    mov w3,wzr
    bl original_41178224
    mov w0,#0x3049
    bl original_4116a9c8
    mov w28,w0
    mov w0,wzr
    bl original_41169344
    orr w28,w28,w0
    mov w0,#1
    bl original_41169344
    orr w28,w28,w0
    str wzr,[sp,#48]
    add x9,x27,#4
    mov w10,#1
    stlr w10,[x9]
    mov w0,w24
    mov w1,#0x80
    mov w2,#2
    add x3,sp,#48
    mov w4,#40
cancel_wait:
    bl original_4017c040
    str w0,[sp,#52]
    bl original_40183490
    add x9,x27,#4
    ldar w10,[x9]
    stlr wzr,[x9]
    cbnz w0,.Linvalid
    cbnz w28,.Linvalid
    cmp w10,#3
    b.ne .Linvalid
    ldp w9,w10,[sp,#48]
    cbnz w10,.Linvalid
    tbz w9,#7,.Linvalid
    bl owned
    cbz w0,.Linvalid
    expect OWED,0,.Linvalid
    b .Lcomplete
.Linvalid:
    orr w28,w28,#0x100
.Lcomplete:
    mov w0,w24
    mov w1,#-129
    bl original_4017b95c
    cbz w0,.Lcleared
    orr w28,w28,#0x100
.Lcleared:
    mov w0,wzr
    mov w1,#1
    bl original_41169490
    orr w28,w28,w0
    mov w0,#1
    mov w1,#1
    bl original_41169490
    orr w28,w28,w0
    str w28,[sp,#68]
    cbnz w28,.Lcancel_failed
    mark 6
    b .Lfalse
.Lcancel_failed:
    mark 7
    b .Lfalse
.ltorg

/* At 40c2b38c w9 is enabled & pending. Never infer a cancel from
   disabled pending bits forwarded alongside unrelated FF events. */
ff_dispatch:
    tbz w9,#10,.Ltail
    ldr x10,=WITNESS
    ldar w11,[x10]
    eor w11,w11,#1
    cbnz w11,.Ltail
    mov w11,#2
    stlr w11,[x10]
.Ltail:
    br x8

/* The kernel IRQ post returns a status, which its wrapper later overwrites.
   Only a successful post from the alternate FF callback can confirm. */
ff_post:
    eor w9,w1,#128
    cbnz w9,.Lpost
    ldr x9,[sp,#24]
    ldr x10,=0x41151a90
    eor x9,x9,x10
    cbnz x9,.Lpost
    ldr x9,=WITNESS
    ldar w10,[x9]
    eor w10,w10,#2
    cbnz w10,.Lpost
    stp x9,x30,[sp,#-16]!
    bl original_4017b79c
    ldp x9,x30,[sp],#16
    cbnz w0,.Lposted
    mov w10,#3
    stlr w10,[x9]
.Lposted:
    ret
.Lpost:
    b original_4017b79c
.ltorg
select_stop:
    tbnz w0,#0,.Laccepted
    ldr w8,[sp,#8]
    cbz w8,.Lerror
    ldr w8,[sp,#4]
    orr w21,w21,w8
    cbnz w21,.Lerror
.Laccepted:
    b original_4115fbec
.Lerror:
    b original_4115fbc4

/* Both paths consume 0x40 and call 4116a9dc once. Complete the alternate
 * path with the same on/on/off/off pairs as 41162d38..41162db4. */
.macro pair call,enable
    mov w0,wzr
    mov w1,#\enable
    bl \call
    orr w21,w21,w0
    mov w0,#1
    mov w1,#\enable
    bl \call
    orr w21,w21,w0
.endm
finish_stop:
    orr w0,w0,w21
    ldr w8,[sp,#8]
    cbz w8,.Ldone_finish
    mov w21,w0
    pair original_41169358,1
    pair original_41169390,1
    pair original_41169358,0
    pair original_41169390,0
    mov w0,w21
.Ldone_finish:
    b original_4115fc10

/* The processor's wait tests, but does not consume, bit 16. Retire
   the previous registration before submitting either new job. */
.macro registration
    stp x0,x1,[sp,#-80]!
    stp x2,x3,[sp,#16]
    stp x4,x5,[sp,#32]
    stp x6,x7,[sp,#48]
    stp x8,x30,[sp,#64]
    ldr x0,=0xa03e1bf68
    mov w1,#16
    bl original_40d2bcc8
    ldp x8,x30,[sp,#64]
    ldp x6,x7,[sp,#48]
    ldp x4,x5,[sp,#32]
    ldp x2,x3,[sp,#16]
    ldp x0,x1,[sp],#80
.endm
.macro active7 fail
    ldr x9,=APPLIED
    ldarb w9,[x9]
    cmp w9,#1
    b.ne \fail
    expect CTX,7,\fail
    expect CTX+0xa8,3,\fail
.endm
record_job:
    save
    expect PHASE,1,.Lrecord
    expect CTRL,6,.Lrecord
    active7 .Lrecord
    registration
.Lrecord:
    restore
    b original_41035cdc
preview_job:
    save
    expect PHASE,7,.Llaunch
    expect CTRL,16,.Llaunch
    active7 .Llaunch
    expect SENSOR,15,.Llaunch
    expect WRITER,0,.Llaunch
    expect OWED,0,.Llaunch
    expect 0xa02f217c8,0,.Llaunch
    registration
.Llaunch:
    restore
    b original_410b1928
.ltorg

/* Distinct preview-ready event, after the transfer steps. Allow one extra
   40 ms only when the outgoing primary Stop did not need any grace.
   Never convert the other receiver bit into a Stop completion. */
rx_ready:
    cmp w1,#0x2000
    b.ne .Lrx_stock
    cmp w3,#100
    b.ne .Lrx_stock
    cbnz w21,.Lrx_stock
    expect REPORT,3,.Lrx_stock
    ldr x9,=APPLIED
    ldarh w9,[x9]
    cmp w9,#0x100
    b.ne .Lrx_stock
    expect CTX,14,.Lrx_stock
    expect PHASE,7,.Lrx_stock
    stp x24,x25,[sp,#-48]!
    stp x26,x27,[sp,#16]
    stp x28,x30,[sp,#32]
    ldar w24,[x0]
    ldr x9,=ACTIVE
    ldar x25,[x9]
    mov x26,x2
    ldr x27,=REPORT
    mov w0,w24
    mov w2,#2
    mov x3,x26
    mov w4,#100
    bl original_4017c040
    mov w28,w0
    bl original_40183490
    cbnz w0,.Lrx_fail
    cbz w28,.Lrx_result
    cmn w28,#50
    b.ne .Lrx_fail
    bl rx_owner
    cbz w0,.Lrx_fail
    mark 9
    str wzr,[x26]
    mov w0,w24
    mov w1,#0x2000
    mov w2,#2
    mov x3,x26
    mov w4,#40
rx_extra:
    bl original_4017c040
    mov w28,w0
    bl original_40183490
    cbnz w0,.Lrx_fail
    cbnz w28,.Lrx_fail
    bl rx_owner
    cbz w0,.Lrx_fail
    mark 10
.Lrx_result:
    ldr w9,[x26]
    tbz w9,#13,.Lrx_fail
    mov w0,#1
    b .Lrx_end
.Lrx_fail:
    mark 11
    mov w0,wzr
.Lrx_end:
    ldp x28,x30,[sp,#32]
    ldp x26,x27,[sp,#16]
    ldp x24,x25,[sp],#48
    ret
.Lrx_stock:
    b original_40d2be54
rx_owner:
    ldar w9,[x20]
    cmp w9,w24
    b.ne 1f
    ldr x9,=ACTIVE
    ldar x9,[x9]
    cmp x9,x25
    b.ne 1f
    expect CTX,14,1f
    expect PHASE,7,1f
    ldr x9,=APPLIED
    ldarh w9,[x9]
    cmp w9,#0x100
    cset w0,eq
    ret
1:  mov w0,wzr
    ret
.ltorg
