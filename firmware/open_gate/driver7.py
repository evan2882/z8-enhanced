# SPDX-License-Identifier: GPL-3.0-only
"""Build the driver 7 mode, timing and sensor setup in memory."""

import struct
from pathlib import Path

from ..toolchain import ROM, branch, replace, require
from . import correction

HERE = Path(__file__).resolve().parent

BANK = 0x40948000
CODE = HERE / "driver7.S"
DECISION = 0xA0FF6F1FC
APPLIED = DECISION - 2
GUARDS = {
    0x40960128: ("invalid", "e827bfa9"),
    0x411588F8: ("commit", "c00200b9"),
    0x4115FEB8: ("switch_profile", "3f01086b"),
    0x40F5A74C: ("reuse", "00030054"),
    0x410354C4: ("meter", "f4060036"),
    0x40F5B8FC: ("late", "490140b9"),
}
HOOKS = {
    0x40963610: ("reset_state", "1f010079"),
    0x40962EB0: ("menu_gate", "3f100071"),
    0x4116A7A4: ("enable_map", "88050034"),
    0x4116A820: ("choose_map", "08340051"),
    0x4116A478: ("check_secondary", "e0031f2a"),
    0x4096007C: ("decide", "291f0058"),
    0x40960190: ("select_driver", "49008052"),
    0x40960304: ("raw_height", "0aa68e52"),
    0x41177E58: ("sensor_packet", "f50300aa"),
    0x41169A80: ("input_rows", "e86a6878"),
    0x4116A2C8: ("input_grid", "48b28552"),
    0x4116D1C0: ("description", "f40300aa"),
    0x4116F6D0: ("limits", "676a6578"),
    0x41175818: ("timing_setup", "08696a78"),
    0x41171E20: ("timing_query", "00696978"),
}
# Subtract rate 3 instead of 4, accept the same upper endpoint of 6.
RANGES = {
    0x40960050: "081100511f090071",
    0x409603C4: "291100513f090071",
    0x40960414: "291100513f090071",
    0x40960D08: "4a1100515f090071",
}


def block(assemble, sensor_table):
    c, lab, rel = assemble(CODE, BANK)
    sz = sensor_table
    packet = bytearray(sz[0xE608A:0xE609A])
    grid = bytearray(sz[0x3300:0x3370])
    window = bytearray(sz[0xC660:0xC760])
    require(
        struct.unpack_from("<HH", packet, 10) == (629, 1173) and sz[0xE60AB] == 1,
        "d7 fast",
    )
    struct.pack_into("<HH", packet, 10, 213, 1381)
    struct.pack_into("<H", grid, 16, 5520)
    grid[0x44:0x49] = bytes((17, 0, 0, 7, 2))
    grid[0x4E] = 29
    # Retain Y = 50 and its mirror. Use the same full list as the 5520 profile.
    struct.pack_into("<H", window, 4, 5520)
    window[0x7C:0x94] = sz[0xC460 + 0x7C : 0xC460 + 0x94]
    struct.pack_into("<H", window, 0xDE, 16384 - 50 - 5520 // 2)
    payload = bytearray(c)
    for key, part in [("packet", packet), ("grid", grid), ("window", window)]:
        replace(payload, lab[key] - BANK, bytes(len(part)), part)
    checks = (0xE3290, 0xE6088, 0xE6090, 0xE60A8, 0x3308, 0x3310, 0xC660, 0xC738)
    vec = b"".join(struct.pack("<Q", addr) + sz[addr : addr + 8] for addr in checks)
    replace(payload, lab["anchors"] - BANK, bytes(len(vec)), vec)
    for e in rel:
        addr = int(e["pc"], 16)
        dst = int(e["target"], 16)
        require(
            e["kind"] in (282, 283)
            and payload[addr - BANK : addr - BANK + 4]
            == branch(addr, dst, e["kind"] == 283),
            "relocation",
        )
    require(len(payload) < 0x910 and len(rel) >= len(HOOKS), "size", len(rel))
    return bytes(payload), lab


def apply(image, assemble, sensor_table):
    buf = bytearray(image)
    code, labels = block(assemble, sensor_table)
    replace(buf, BANK - ROM, bytes(len(code)), code)
    for addr, (key, old) in HOOKS.items():
        replace(buf, addr - ROM, bytes.fromhex(old), branch(addr, labels[key]))
    for addr, old in RANGES.items():
        x, y = struct.unpack("<II", bytes.fromhex(old))
        replace(
            buf, addr - ROM, bytes.fromhex(old), struct.pack("<II", x - 1024, y + 1024)
        )
    base = 0x4094A000
    guards, targets, rel = assemble(HERE / "timing.S", base)
    require(len(guards) < 0xCD0 and len(rel) >= len(GUARDS), "guard bank")
    replace(buf, base - ROM, bytes(len(guards)), guards)
    for addr, (key, old) in GUARDS.items():
        replace(buf, addr - ROM, bytes.fromhex(old), branch(addr, targets[key]))
    correction.install(buf, assemble)
    pc = 0x40949EE8
    replace(
        buf, pc - ROM, bytes.fromhex("5f400071"), branch(pc, targets["compare_lists"])
    )
    return bytes(buf)
