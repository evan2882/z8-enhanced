/* The C3.11 loader has returned from mapping window 1. Both the
 * correction resource and the newly reset descriptor are now visible.
 * x30 is the continuation at 40d6afb4. The worker saved its own LR.
 * Preserve the original event 4 on success and every failure path.
 * No work in callbacks and no changes to the sensor's native wait.
 */
.text
.balign 16
after_mapping:
    ldr x8,=0xa0ff6f1fa
    ldarh w9,[x8]
    cbnz w9,.Lskip
    ldr x8,=0xa0496ff80
    ldar x0,[x8]
    /* The existing routine acquires the descriptor, checks the OS
     * context, pointer, cache, count and trailer, converts and verifies
     * an owned copy, and releases an unsuccessful allocation. */
    b original_40949070
.Lskip:
    mov w0,#4
    ret
.ltorg
