/* The caller at 4116d100 saves x20 and LR. Nikon translates the address at
 * 4116d1b8, then stores the returned address in x20 at 4094825c. Preserve
 * the original through the one call in a callee-saved register. Only use
 * caller scratch x12 between the call and the following local comparison.
 * Do not alter the pointer in x0 or the 256-byte cache operation. */
.text
.balign 16
preserve_source:
    mov x20,x0
    bl original_41186718
    mov x12,x20
    b original_4116d1bc

/* Copied to the existing CMP site in the verified 04.97 selector. */
compare_source:
    cmp x12,x16
