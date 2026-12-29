/* Offline 04.96 test of the 8.3K 3:2 path. No camera installer.
 * Keep a separate per-configuration tag, scoped to the ordinary single-owner
 * configuration sequence in the replay. No dependency on a live menu read
 * after the recording decision. See timing.S for the committed state.
 */
#define DECISION 0xA0FF6F1FC
#define APPLIED  0xA0FF6F1FA
#define CTX      0xA029BDCE8
#define SZ_PTR   0xA0496F6A0
.text
.balign 16
/* x8..x11 already saved. Set only after all N-RAW/FX/phase tests. */
decide:
    mov w8, #5520
    cmp w11, w8
    ldr w8, [x19,#0x390]
    ccmp w8, #3, #0, eq
    cset w10, eq
    cbz w10, 1f
    stp x0,x1,[sp,#-160]!
    stp x2,x3,[sp,#16]
    stp x4,x5,[sp,#32]
    stp x6,x7,[sp,#48]
    stp x10,x11,[sp,#64]
    stp x12,x13,[sp,#80]
    stp x14,x15,[sp,#96]
    stp x16,x17,[sp,#112]
    stp x18,x30,[sp,#128]
    bl preflight
    cmp w0,#0
    ldp x18,x30,[sp,#128]
    ldp x16,x17,[sp,#112]
    ldp x14,x15,[sp,#96]
    ldp x12,x13,[sp,#80]
    ldp x10,x11,[sp,#64]
    ldp x6,x7,[sp,#48]
    ldp x4,x5,[sp,#32]
    ldp x2,x3,[sp,#16]
    ldp x0,x1,[sp],#160
    b.ne 1f
    mov w10,wzr
    mov w11,#4688
1:
    ldr x9, =DECISION
    stlr w10, [x9]
    ldr x9, =0xA02A979EE
    b original_40960080

/* The original full-height test already matched. x10 is overwritten on return. */
select_driver:
    /* The two in-flight live callers can outlast a pending UI snapshot.
     * Qualify the inner and outer call sites before using committed state.
     * Admission, initial selection and unrelated callers still use pending. */
    ldr x10, =0x41162f60
    cmp x30,x10
    b.ne 1f
    ldr x9,[sp,#0x48]
    ldr x10,=0x40f5f264
    cmp x9,x10
    ldr x10,=0x40f5b990
    ccmp x9,x10,#4,ne
    b.ne 1f
    ldr x10,=APPLIED
    ldarb w10,[x10]
    b 2f
1:  ldr x10, =DECISION
    ldar w10, [x10]
2:  cmp w10, #1
    mov w9, #2
    mov w10, #7
    csel w9, w10, w9, eq
    b original_40960194

/* Limit the elevated raw-height threshold to this exact request. */
raw_height:
    ldr x10, =DECISION
    ldar w10, [x10]
    cmp w10, #1
    mov w10, #30000
    b.ne 1f
    mov w10, #50000
    cmp w9, w10
    b.eq 1f
    mov w10, #30000
1:  b original_40960308

/* Restore live registers and NZCV before resuming each native function.
 * Require the active mode, the effective rate and the exact local SZ record.
 * No shared calibration table is overwritten. */
.macro enter_case
    stp x15, x16, [sp,#-32]!
    mrs x15, nzcv
    stp x15, x17, [sp,#16]
    ldr x16, =APPLIED
    ldarb w16,[x16]
    cmp w16,#1
    b.ne 9f
    ldr x16, =CTX
    ldr w17,[x16]
    cmp w17,#7
    b.ne 9f
    ldr w17,[x16,#0xa8]
    cmp w17,#3
    b.ne 9f
    ldr x16, =SZ_PTR
    ldr x16,[x16]
    cbz x16, 9f
.endm
.macro match base,offset
    ldr x17, =\offset
    add x16,x16,x17
    cmp \base,x16
    b.ne 9f
.endm
.macro leave_case
9:  ldp x15, x17, [sp,#16]
    msr nzcv,x15
    ldp x15, x16, [sp],#32
.endm

/* Only the existing 16-byte transfer. 0x39 and all clock fields remain native. */
sensor_packet:
    mov x21,x0
    enter_case
    cmp w1,#16
    b.ne 9f
    match x0,0xe608a
    adr x21, packet
    leave_case
    b original_41177e5c

input_rows:
    enter_case
    match x23,0x5b0
    /* Check the complete offset in a scratch register. */
    mov w17,#0x2d60
    cmp w8,w17
    b.ne 9f
    mov w8,#5520
    b 8f
9:  ldrh w8,[x23,x8]
8:  leave_case
    b original_41169a84

/* Substitute a copy for this one grid read series, ending at 4116A3C0. */
input_grid:
    mov w8,#0x2d92
    enter_case
    match x26,0x5b0
    adr x26, grid
    mov w17,#0x2d50
    sub x26,x26,x17
    leave_case
    b original_4116a2cc

description:
    mov x20,x0
    enter_case
    match x0,0xc660
    adr x20, window
    leave_case
    b original_4116d1c4

/* Retain the existing width and maximum comparisons. */
limits:
    ldrh w7,[x19,x5]
    enter_case
    match x19,0x1100
    mov w17,#0xb564
    cmp w5,w17
    b.ne 9f
    mov w7,#5520
    leave_case
    b original_4116f6d4

/* Two reads of the timing index. Test the hypothesis that the 79-count
 * margin is conserved across 208 additional groups. Never alter H or V. */
timing_setup:
    ldrh w8,[x8,x10]
    enter_case
    cmp w20,#5
    b.ne 9f
    cmp w8,#1252
    b.ne 9f
    mov w8,#1460
    leave_case
    b original_4117581c
timing_query:
    ldrh w0,[x8,x9]
    enter_case
    cmp w0,#1252
    b.ne 9f
    mov w0,#1460
    leave_case
    b original_41171e24
.ltorg
.balign 16
packet:
    .space 16
grid:
    .space 112
window:
    .space 256

/* The parent saves x8 and x9 across the original reset and barrier. */
reset_state:
    str wzr,[x8]
    str wzr,[x8,#4]
    b original_40949cf0

/* Require a valid full list before committing the configuration.
 * The call preserves x19...x29. Do not disturb setup temporaries. */
preflight:
    ldr x16, =SZ_PTR
    ldr x16,[x16]
    cbz x16,1f
    tst x16,#7
    b.ne 1f
    adr x17,anchors
2:  ldp x8,x9,[x17],#16
    cbz x8,3f
    ldr x8,[x16,x8]
    cmp x8,x9
    b.eq 2b
    b 1f
3:  ldr x16, =CTX
    ldrb w17,[x16,#0xd5]
    cbnz w17,1f
    ldr x17,[x16,#0x90]
    cbnz x17,1f
    b original_4094ade8
1:  mov w0,wzr
    ret

/* This branch replaces the lower-bound comparison in the rate filter. */
menu_gate:
    cmp w1,#3
    b.ne 1f
    ldr x8,=0xa0ff6ff90
    ldar x8,[x8]
    cmp x8,#2
    b.eq 1f
    cmp w1,#4
1:  b original_40962eb4

.macro need_map other
    cbnz w19,\other
    ldr x9,=CTX
    cmp x20,x9
    b.ne \other
    ldr w9,[x20]
    cmp w9,#7
    b.ne \other
    ldr x9,=APPLIED
    ldarb w9,[x9]
    cmp w9,#1
    b.ne \other
.endm

enable_map:
    need_map 1f
    cbz w8,3f
    ldr x9,[x20,#0x90]
    cbnz x9,3f
    ldrb w9,[x20,#0xd5]
    cbnz w9,3f
1:  cbz w8,2f
    b original_4116a7a8
2:  b original_4116a854
3:  b original_4116a85c

choose_map:
    need_map 1f
    cmp w0,#16
    b.ne 2f
    str w0,[x20,#0x168]
    bl original_4094ade8
    cbz w0,2f
    mov w8,w0
    b original_4116a924
1:  sub w8,w0,#13
    b original_4116a824
2:  b original_4116a85c

check_secondary:
    ldr x9,=CTX
    cmp x19,x9
    b.ne 1f
    ldr w9,[x19]
    cmp w9,#7
    b.ne 1f
    ldr x9,=APPLIED
    ldarb w9,[x9]
    cmp w9,#1
    b.ne 1f
    b original_4116a48c
1:  mov w0,wzr
    b original_4116a47c
.ltorg

.balign 16
anchors:
    .space 16*9
