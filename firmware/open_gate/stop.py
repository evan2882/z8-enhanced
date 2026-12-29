# SPDX-License-Identifier: GPL-3.0-only
"""Construct the driver 7 Stop trial in memory. Verify every overwritten instruction."""

from pathlib import Path

from ..toolchain import ROM, branch, replace, require

HERE = Path(__file__).resolve().parent
BANK = 0x40947000
HOOKS = {
    0x4115E674: ("rx_ready", "f835ef97", True),
    0x40F7B668: ("record_job", "9de90294", True),
    0x4103C26C: ("preview_job", "afd50194", True),
    0x4115FB0C: ("init_stop", "ff0f00b9", False),
    0x4115FBBC: ("stop_wait", "a630ef97", True),
    0x4115FBC0: ("select_stop", "60010037", False),
    0x4115FC0C: ("finish_stop", "0000152a", False),
    0x40C2B38C: ("ff_dispatch", "00013fd6", True),
    0x40D2BCB0: ("ff_post", "bb3ed197", True),
    0x40963610: ("reset", "f493ff17", False),
    0x411588F8: ("commit", "c6c5df17", False),
    0x40F4BC70: ("edges", "f40f1ef8", False),
    0x40F6A300: ("callback", "00013fd6", True),
}


def apply(image, assemble):
    code, lab, refs = assemble(HERE / "return.S", BANK)
    require(len(code) <= 4096, "Stop bank full")
    for ref in refs:
        p = int(ref["pc"], 16)
        dest = int(ref["target"], 16)
        require(
            ref["kind"] in (282, 283)
            and code[p - BANK : p - BANK + 4] == branch(p, dest, ref["kind"] == 283),
            "relocation",
        )
    buf = bytearray(image)
    replace(buf, BANK - ROM, bytes(len(code)), code)
    for pc, (name, old, link) in HOOKS.items():
        replace(buf, pc - ROM, bytes.fromhex(old), branch(pc, lab[name], link))
    return bytes(buf)
