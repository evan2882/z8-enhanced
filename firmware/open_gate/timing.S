/* Keep the live driver-7 decision separate from subsequent UI requests.
 * Aligned halfword after the two i-menu bytes, before the candidate word.
 * Low byte is current, high byte previous, both 0/1.
 */
#define PENDING 0xA0FF6F1FC
#define APPLIED 0xA0FF6F1FA
#define SENSOR 0xA029BDCE8
.text
.balign 16
.macro save
    stp x15,x16,[sp,#-32]!
    mrs x15,nzcv
    stp x15,x17,[sp,#16]
.endm
.macro restore
    ldp x15,x17,[sp,#16]
    msr nzcv,x15
    ldp x15,x16,[sp],#32
.endm

invalid:
    stp x8,x9,[sp,#-16]!
    ldr x8,=PENDING
    stlr wzr,[x8]
    b original_4096012c

commit:
    str w0,[x22]
    save
    ldr x16,=SENSOR
    cmp x22,x16
    b.ne 2f
    mov w15,wzr
    cmp w0,#7
    b.ne 1f
    ldp w16,w17,[sp,#0x60]
    cmp w16,#5
    ccmp w17,#4,#0,eq
    b.ne 1f
    ldp w16,w17,[sp,#0x68]
    cmp w16,#0
    ccmp w17,#3,#0,eq
    b.ne 1f
    ldr w16,[x19,#12]
    ldrb w17,[x19,#16]
    cmp w16,#3
    ccmp w17,#1,#0,eq
    b.ne 1f
    ldr x16,=PENDING
    ldar w16,[x16]
    cmp w16,#1
    cset w15,eq
1:  ldr x16,=APPLIED
    ldarb w17,[x16]
    orr w15,w15,w17,lsl #8
    stlrh w15,[x16]
2:  restore
    b original_411588fc

/* Skip the short path across two profile-2 requests if either is the
 * full-height request. This updates the transfer bank in both directions. */
switch_profile:
    stp x16,x17,[sp,#-16]!
    cmp w9,#2
    ccmp w8,#2,#0,eq
    b.ne 1f
    ldr x16,=SENSOR
    cmp x19,x16
    b.ne 1f
    ldr x16,=APPLIED
    ldarh w17,[x16]
    cbz w17,1f
    cmp w9,#0
    b 2f
1:  cmp w9,w8
2:  ldp x16,x17,[sp],#16
    b original_4115febc

reuse:
    b.ne 1f
    save
    cmp w8,#5
    b.ne 2f
    ldr w16,[sp,#0xf4]
    cmp w16,#4
    b.ne 2f
    ldr x16,=APPLIED
    ldarb w16,[x16]
    ldr x17,=PENDING
    ldar w17,[x17]
    cmp w16,w17
    b.ne 3f
2:  restore
    b original_40f5a7ac
3:  restore
1:  b original_40f5a750

/* Bound only faster time requests. Never shorten a requested longer frame
 * or reset a variable divisor to present nominal 50p. */
.macro live exit
    ldr x16,=APPLIED
    ldarb w16,[x16]
    cmp w16,#1
    b.ne \exit
    ldr x16,=SENSOR
    ldr w17,[x16]
    cmp w17,#7
    b.ne \exit
.endm
meter:
    save
    ldr w15,[sp,#0x1b8]
    cmp w15,#3
    b.hs 1f
    live 1f
    mov w15,#3
    str w15,[sp,#0x1b8]
1:  restore
    tbnz w20,#0,2f
    b original_410355a0
2:  b original_410354c8
late:
    ldr w9,[x10]
    save
    cmp w9,#3
    b.hs 1f
    ldr x15,=0xa03bbb590
    cmp x20,x15
    b.ne 1f
    live 1f
    mov w9,#3
1:  restore
    b original_40f5b900
.ltorg

/* Keep all the input and output comparisons. On the observed full list
 * the original 16-byte loop exhausted the 30,000-instruction update test
 * at the shortest shutter in our sweep. Process 64 bytes per loop, with
 * integer registers only. Reuse the original bounded tail for <64 bytes. */
.balign 16
compare_lists:
    cmp w2,#64
    b.lo 2f
1:  ldp x8,x9,[x0],#16
    ldp x10,x11,[x1],#16
    cmp x8,x10
    ccmp x9,x11,#0,eq
    .rept 3
    ldp x8,x9,[x0],#16
    ldp x10,x11,[x1],#16
    ccmp x8,x10,#0,eq
    ccmp x9,x11,#0,eq
    .endr
    b.ne 3f
    sub w2,w2,#64
    cmp w2,#64
    b.hs 1b
2:  cmp w2,#16
    b original_40949eec
3:  b original_40949f30
