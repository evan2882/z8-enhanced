/* SPDX-License-Identifier: GPL-3.0-only */
ENTRY(nraw_worker_hook)
SECTIONS {
    . = bank_start;
    .text : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .rw : { *(.data .data.* .bss .bss.* COMMON .got .got.*) }
    ASSERT(SIZEOF(.rw) == 0, "mutable payload storage is not allowed")
    ASSERT(. <= bank_end, "N-RAW logger does not fit its bank")
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
}
