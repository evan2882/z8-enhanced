# SPDX-License-Identifier: GPL-3.0-only
"""Apply the 04.98 source-pointer change to the driver 7 descriptor."""

from pathlib import Path

from ..toolchain import ROM, branch, replace, require

BANK = 0x409487E0
CALL = 0x4116D1B8
COMPARE = 0x409482AC


def changes(assemble):
    code, labels, references = assemble(Path(__file__).with_suffix(".S"), BANK)
    require(
        len(code) == 20
        and labels["preserve_source"] == BANK
        and labels["compare_source"] == BANK + 16
        and len(references) == 2,
        "Descriptor selector layout",
    )
    require(
        code[4:8] == branch(BANK + 4, 0x41186718, True)
        and code[12:16] == branch(BANK + 12, CALL + 4),
        "Descriptor selector branches",
    )
    return (
        (CALL, branch(CALL, 0x41186718, True), branch(CALL, BANK)),
        (BANK, bytes(16), code[:16]),
        (COMPARE, bytes.fromhex("1f0010eb"), code[16:]),
    )


def apply(image, assemble):
    result = bytearray(image)
    for pc, before, after in changes(assemble):
        replace(result, pc - ROM, before, after)
    return bytes(result)
