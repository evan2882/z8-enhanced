/* Z8 04.83. Reuse the bounded conversion, allocator, cache clean, and
 * registration lifecycle from ready_map_0480. The preview token remains
 * at +D18. Only this descriptor at +F90..FCF belongs to the new code.
 *
 * One pool allocation for the lifetime of the initialized resource.
 * D = 64-byte-aligned receiver copy, N = align64(2*(input_words+1)).
 * For maps of at least 512 words, keep [D+N,D+2N) for the input snapshot
 * and [D+2N,D+3N) for the output snapshot. Compare both word for word
 * instead of re-encoding the whole list on every menu/AE snapshot.
 * No old recovery workspace, host-supplied pointers or second allocation.
 */
#define LARGE 512
#define MAP     0xa0ff6ff90
#define POOL    0xa03203dc8
.text
.balign 16
/* Restore path has saved x8/x9. Its original barrier and restore follow. */
reset_descriptor:
    ldr x9,=MAP
    stp xzr,xzr,[x9]
    stp xzr,xzr,[x9,#16]
    stp xzr,xzr,[x9,#32]
    stp xzr,xzr,[x9,#48]
    b original_40963614

allocation_size:
    cmp w21,#LARGE
    add w0,w24,w24,lsl #1
    csel w0,w0,w24,hs
    add w0,w0,#63
    b original_409490c4

allocation_end:
    add x10,x23,x24
    add x11,x10,x24,lsl #1
    cmp w21,#LARGE
    csel x10,x11,x10,hs
    b original_40949bec

/* The original caller saved LR. Convert the snapshot, then compare with
 * current input and verify the translated rows before publication. */
capture_source:
    add x0,x20,#0x28,lsl #12
    add x0,x0,#0x930
    cmp w21,#LARGE
    b.lo .Lcaptured
    add x1,x23,x24
    lsl w2,w21,#1
    bl .Lcopy
    add x0,x23,x24
.Lcaptured:
    b original_40949c48

bind_output:
    cmp w21,#LARGE
    b.lo .Lpublish
    mov x0,x23
    add x1,x23,x24,lsl #1
    mov w2,w24
    bl .Lcopy
    add x0,x20,#0x28,lsl #12
    add x0,x0,#0x930
    mov w1,w21
    mov x2,x23
    add w3,w21,#1
    orr x3,x3,#0x100000000
    bl original_40948db0
    cmp w0,w25
    b.ne .Ldiscard
    add x0,x20,#0x28,lsl #12
    add x0,x0,#0x930
    add x1,x23,x24
    lsl w2,w21,#1
    bl .Lequal
    cbz w0,.Ldiscard
    mov x0,x23
    add x1,x23,x24,lsl #1
    mov w2,w24
    bl .Lequal
    cbz w0,.Ldiscard
    mov x0,x20
    bl original_40948910
    cbz x0,.Ldiscard
    cmp w1,w21
    b.ne .Ldiscard
.Lpublish:
    orr x8,x21,x25,lsl #32
    b original_40949c9c
.Ldiscard:
    b original_4094afb8

/* check_copy has validated the descriptor, inverses, resource, and
 * input count. Establish bounds from pool zero before reading either
 * private buffer. Both paths end at its original acquire/recheck. */
verify_lists:
    lsr x8,x22,#32
    sub x8,x8,#1
    cmp x8,x1
    b.hi .Lreject
    lsl x23,x1,#1
    add x23,x23,#65
    and x23,x23,#-64
    ldr x8,=POOL
    ldr x9,[x8,#16]
    ldr w10,[x8,#8]
    ldr x11,[x19,#56]
    cmp x11,x9
    b.lo .Lreject
    add x10,x9,x10
    cmp x11,x10
    b.hs .Lreject
    add x11,x11,#63
    and x11,x11,#-64
    cmp x11,x21
    b.ne .Lreject
    add x12,x21,x23
    cmp x12,x10
    b.hi .Lreject
    add x0,x20,#0x28,lsl #12
    cmp w1,#LARGE
    b.lo .Lshort
    add x13,x12,x23,lsl #1
    cmp x13,x10
    b.hi .Lreject
    add x0,x0,#0x930
    mov x1,x12
    lsl w2,w22,#1
    bl .Lequal
    cbz w0,.Lreject
    mov x0,x21
    add x1,x21,x23,lsl #1
    mov w2,w23
    bl .Lequal
    cbz w0,.Lreject
    mov x0,x20
    bl original_40948910
    cbz x0,.Lreject
    cmp w1,w22
    b.ne .Lreject
    ldp x8,x9,[x19,#8]
    cmp x8,x20
    ccmp x9,x21,#0,eq
    b.ne .Lreject
    ldr x8,[x19,#24]
    cmp x8,x22
    b.ne .Lreject
    lsr x0,x22,#32
    b original_4094ae7c
.Lshort:
    b original_4094ae44
.Lreject:
    b original_4094ae90

/* Both lengths are even. Never read the tail past the input count. */
.Lcopy:
    cmp w2,#16
    b.lo .Lcopy_tail
    ldp x8,x9,[x0],#16
    stp x8,x9,[x1],#16
    sub w2,w2,#16
    b .Lcopy
.Lcopy_tail:
    cbz w2,.Lcopied
    ldrh w8,[x0],#2
    strh w8,[x1],#2
    sub w2,w2,#2
    b .Lcopy_tail
.Lcopied:
    ret
.Lequal:
    cmp w2,#16
    b.lo .Ltail
    ldp x8,x9,[x0],#16
    ldp x10,x11,[x1],#16
    cmp x8,x10
    ccmp x9,x11,#0,eq
    b.ne .Ldifferent
    sub w2,w2,#16
    b .Lequal
.Ltail:
    cbz w2,.Lsame
    ldrh w8,[x0],#2
    ldrh w9,[x1],#2
    cmp w8,w9
    b.ne .Ldifferent
    sub w2,w2,#2
    b .Ltail
.Lsame:
    mov w0,#1
    ret
.Ldifferent:
    mov w0,wzr
    ret
.ltorg
