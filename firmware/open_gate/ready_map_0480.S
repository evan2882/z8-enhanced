/* Host CPU prototype for the tested C3.11 registration and receiver paths.
 * It never modifies the source map. One private allocation, published once,
 * is retained for the lifetime of this initialized instance. No guessed
 * device scratch address is used. No code here measures real DMA or time.
 *
 * Only the exact ranges checked in ready_map_0480.py are linked. The
 * intervening gaps in this object belong to other parts of the experiment.
 */
#define FIRST       0x40948910
#define DESCRIPTOR  0xA0FF6FF90
#define RESOURCE    0xA0496FF80
#define CACHED      0xA0291CB68
#define FLAGS       0xA03424F10
#define POOL        0xA03203DC8
#define SENSOR      0xA029BDCE8
#define RUNNING     0xA0FF6F1FA
.text
.balign 16
/* x0 must be the registered cached resource, never the flash alternative.
 * Return the same base and halfword count in w1. Reject before walking it.
 */
cached_source:
    lsr x8,x0,#34
    cmp x8,#2
    b.ne .Lno_source
    tst x0,#15
    b.ne .Lno_source
    add x10,x0,#0x248,lsl #12
    lsr x8,x10,#34
    cmp x8,#2
    b.ne .Lno_source
    ldr x8,=FLAGS
    ldar w8,[x8]
    tbz w8,#5,.Lno_source
    ldr x8,=CACHED
    ldar x8,[x8]
    ldr x9,=RESOURCE
    ldar x9,[x9]
    cmp x0,x8
    ccmp x0,x9,#0,eq
    b.ne .Lno_source
    ldur w8,[x10,#-4]
    mov w9,#0x4e45
    movk w9,#0x4d44,lsl #16
    cmp w8,w9
    b.ne .Lno_source
    ldr w1,[x0,#4]
    sub w8,w1,#1
    mov w9,#0xdec3
    movk w9,#1,lsl #16
    cmp w8,w9
    b.hs .Lno_source
    ret
.Lno_source:
    mov x0,xzr
    ret
.ltorg
source_end:

/* Retain the pinned, tested converter. Give its four word stores a second
 * mode for read-only comparison, including the page and padding markers.
 * x3 low word is capacity, bit 32 requests comparison. w17 is the D002
 * constant in this leaf. Verify the four expansions at build time.
 */
.org 0x40948db0-FIRST
.macro map_word value,addr,increment:vararg
    tbz x3,#32,1f
    ldrh w17,[x2],#2
    cmp w17,\value
    b.ne .Lbad
    mov w17,#0xd002
    b 2f
1:
    strh \value,[x2],#2
2:
.endm
#define strh map_word
#include "map_rebase_0480.S"
#undef strh
converter_end:

/* Only the initial cache registration runs this allocation path. Never
 * allocate from the event callback, a per-frame operation or a menu read.
 * All callee-saved registers and the enclosing function's return survive.
 */
.org 0x40949070-FIRST
prepare_once:
    stp x19,x20,[sp,#-64]!
    stp x21,x22,[sp,#16]
    stp x23,x24,[sp,#32]
    stp x25,x30,[sp,#48]
    ldr x19,=DESCRIPTOR
    ldaxr x8,[x19]
    cbnz x8,.Lalready
    mov x8,#1
    stlxr w9,x8,[x19]
    cbnz w9,.Lout
    mov x20,x0
    bl original_40183490
    cbnz w0,.Lreject_boot
    mov x0,x20
    bl cached_source
    cbz x0,.Lreject_boot
    mov w21,w1
    /* Round up for a possible extra word, then isolate the entire last
     * cache line. Include slop so no allocator alignment is assumed. */
    lsl w24,w21,#1
    add w24,w24,#65
    and w24,w24,#-64
    add w0,w24,#63
    mov w1,wzr
    bl original_40d2c408
    cbz x0,.Lreject_boot
    mov x22,x0
    b .Lallocated
.Lalready:
    clrex
    b .Lout
.ltorg
prepare_end:

.org 0x409492b0-FIRST
/* Replacing a published source permanently withdraws the private copy.
 * Never destroy storage that a receiver may still be reading. A repeated
 * registration of the same address is checked against the actual words.
 */
register_source:
    stp x9,x10,[sp,#-16]!
    ldr x9,=DESCRIPTOR
    ldar x10,[x9]
    cbz x10,.Lset
    ldr x10,[x8]
    eor x10,x0,x10
    cbz x10,.Lset
    mov x10,#3
    stlr x10,[x9]
.Lset:
    stlr x0,[x8]
    ldp x9,x10,[sp],#16
    b original_41176cfc
.ltorg

/* The primary channel can proceed to the separate RID 0x52 path without
 * ever invoking the slot selector. Only intercept that leg if a change
 * follows the full-height decision. The other channel stays native. */
alternate_primary:
    ldr x9,=SENSOR
    cmp x19,x9
    b.ne .Lother_map
    ldr w9,[x19]
    cmp w9,#6
    b .Lcheck_active
.ltorg
register_end:

.org 0x40949be0-FIRST
allocate_map:
.Lallocated:
    add x23,x22,#63
    and x23,x23,#-64
    add x10,x23,x24
    /* The block must be wholly in pool 0 and in the CPU address family
     * that C3.11 translates to the receiver bus. */
    ldr x8,=POOL
    ldr x9,[x8,#16]
    ldr w8,[x8,#8]
    cmp x22,x9
    b.lo .Lreject_boot
    add x9,x9,x8
    cmp x10,x9
    b.hi .Lreject_boot
    lsr x8,x23,#34
    lsr x9,x10,#34
    cmp x8,#2
    ccmp x9,#2,#0,eq
    b.ne .Lreject_boot
    add x8,x20,#0x248,lsl #12
    cmp x23,x8
    b.hs .Lseparate
    cmp x10,x20
    b.hi .Lreject_boot
.Lseparate:
    mov x0,x23
    bl original_41186810
    tbz w0,#0,.Lfree_failed
    add x0,x20,#0x28,lsl #12
    add x0,x0,#0x930
    mov w1,w21
    mov x2,x23
    add w3,w21,#1
    bl rebase_rows
    cbz w0,.Lfree_failed
    mov w25,w0
    add x8,x23,x25,lsl #1
    add x9,x23,x24
.Lpad:
    cmp x8,x9
    b.hs .Lclean
    strh wzr,[x8],#2
    b .Lpad
.Lclean:
    mov x0,x23
    mov w1,w24
    bl original_40d2b9c8
    mov x0,x20
    bl cached_source
    cbz x0,.Lfree_failed
    cmp w1,w21
    b.ne .Lfree_failed
    orr x8,x21,x25,lsl #32
    stp x20,x23,[x19,#8]
    str x8,[x19,#24]
    mvn x9,x20
    mvn x10,x23
    mvn x8,x8
    stp x9,x10,[x19,#32]
    stp x8,x22,[x19,#48]
    ldaxr x8,[x19]
    cmp x8,#1
    b.ne .Lrevoked
    mov x8,#2
    stlxr w9,x8,[x19]
    cbz w9,.Lout
    b .Lfree_failed
.Lrevoked:
    clrex
    b .Lfree_failed
.ltorg
allocation_end:

.org 0x4094acd0-FIRST
/* Preserve the outer E4 context (including saved flags in x14).
 * The original grid has already saved x13 and x14..17 on this path.
 */
admit_resident:
    ldr x16,=SENSOR
    ldrb w17,[x16,#0xd5]
    cbnz w17,.Ldirect
    ldr x16,[x16,#0x90]
    cbnz x16,.Ldirect
    stp x0,x1,[sp,#-128]!
    stp x2,x3,[sp,#16]
    stp x4,x5,[sp,#32]
    stp x6,x7,[sp,#48]
    stp x8,x9,[sp,#64]
    stp x10,x11,[sp,#80]
    stp x12,x14,[sp,#96]
    stp x15,x30,[sp,#112]
    bl check_copy
    cmp w0,#0
    ldp x15,x30,[sp,#112]
    ldp x12,x14,[sp,#96]
    ldp x10,x11,[sp,#80]
    ldp x8,x9,[sp,#64]
    ldp x6,x7,[sp,#48]
    ldp x4,x5,[sp,#32]
    ldp x2,x3,[sp,#16]
    ldp x0,x1,[sp],#128
    b.eq .Ldirect
    ldr x13,[sp],#16
    b original_4094a944
.Ldirect:
    b original_4094933c

resident_grid:
    mov w16,#17
    strb w16,[x22,#0x10]
    b original_4094aa44

.macro target other
    cbnz w19,\other
    ldr x9,=SENSOR
    cmp x20,x9
    b.ne \other
    ldr w9,[x20]
    cmp w9,#6
    b.ne \other
    ldr x9,.Lrunning_address
    ldarh w9,[x9]
    cmp w9,#896
    b.ne \other
.endm

/* Enforce a transfer on the admitted session. A disabled input normally
 * returns success without calling the selector. Keep that for other modes.
 */
resident_enable:
    target .Lordinary_entry
    cbz w8,.Lskip
    ldr x9,[x20,#0x90]
    cbnz x9,.Lskip
    ldrb w9,[x20,#0xd5]
    cbnz w9,.Lskip
.Lordinary_entry:
    cbz w8,.Ldisabled
    b original_4116a7a8
.Ldisabled:
    b original_4116a854
.Lskip:
    b original_4116a85c

resident_slot:
    target .Lordinary_slot
    cmp w0,#14
    b.ne .Lskip
    str w0,[x20,#0x168]
    bl check_copy
    cbz w0,.Lskip
    mov w8,w0
    b original_4116a924
.Lordinary_slot:
    sub w8,w0,#13
    b original_4116a824

/* Compare every proposed word against the immutable private list, with
 * no writes to either allocation. Return count in w0 and address in x1. */
check_copy:
    stp x19,x20,[sp,#-48]!
    stp x21,x22,[sp,#16]
    stp x23,x30,[sp,#32]
    ldr x19,=DESCRIPTOR
    ldar x8,[x19]
    cmp x8,#2
    b.ne .Linvalid
    ldp x20,x21,[x19,#8]
    ldr x22,[x19,#24]
    ldp x8,x9,[x19,#32]
    ldr x10,[x19,#48]
    eon x8,x8,x20
    eon x9,x9,x21
    eon x10,x10,x22
    orr x8,x8,x9
    orr x8,x8,x10
    cbnz x8,.Linvalid
    mov x0,x20
    bl cached_source
    cbz x0,.Linvalid
    cmp w1,w22
    b.ne .Linvalid
    add x0,x20,#0x28,lsl #12
    add x0,x0,#0x930
    mov x2,x21
    add w3,w1,#1
    orr x3,x3,#0x100000000
    bl rebase_rows
    cbz w0,.Linvalid
    lsr x8,x22,#32
    cmp w0,w8
    b.ne .Linvalid
    /* The port rounds up to 16 bytes. The helper advances x2 past
     * the terminator, leaving at most seven more words to check. */
.Ltail:
    tst x2,#15
    b.eq .Ltail_done
    ldrh w8,[x2],#2
    cbnz w8,.Linvalid
    b .Ltail
.Ltail_done:
    ldar x8,[x19]
    cmp x8,#2
    b.ne .Linvalid
    mov x1,x21
    b .Lrestore_map
.Linvalid:
    mov w0,wzr
    mov x1,xzr
.Lrestore_map:
    ldp x23,x30,[sp,#32]
    ldp x21,x22,[sp,#16]
    ldp x19,x20,[sp],#48
    ret
.ltorg
.Lrunning_address:
    .quad RUNNING
gates_end:

.org 0x4094afb8-FIRST
map_cleanup:
.Lfree_failed:
    mov x0,x22
    bl original_40d2c448
.Lreject_boot:
    mov x8,#3
    stlr x8,[x19]
.Lout:
    ldp x25,x30,[sp,#48]
    ldp x23,x24,[sp,#32]
    ldp x21,x22,[sp,#16]
    ldp x19,x20,[sp],#64
    mov w0,#0x5a
    b original_40f58964
.Lcheck_active:
    b.ne .Lother_map
    ldr x9,.Lrunning_address
    ldarh w9,[x9]
    cmp w9,#896
    b.ne .Lother_map
    /* Keep the normal selector's failure and disable path intact. */
    b original_4116a48c
.Lother_map:
    mov w0,wzr
    b original_4116a47c
cleanup_end:
