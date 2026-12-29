# SPDX-License-Identifier: GPL-3.0-only
"""Reuse only the existing full-list allocation, validation and conversion routines.
There is no prior capture, recovery or receiver patch in this assembly.
"""

from pathlib import Path

from ..toolchain import ROM, branch, digest, replace, require

HERE = Path(__file__).resolve().parent
MAP_SOURCE = "ready_map_0480.S"
MAP_ADDRESS = 0x40948910
CONVERTER_SHA256 = "7e3b6a7a6d28ee74ad2c63ec3a160fd3f72ea9768751ee79071790b74097e409"
EXTERNAL = (
    (283, 0x40183490),
    (283, 0x40D2C408),
    (282, 0x41176CFC),
    (283, 0x41186810),
    (283, 0x40D2B9C8),
    (282, 0x4094A944),
    (282, 0x4094933C),
    (282, 0x4094AA44),
    (282, 0x4116A7A8),
    (282, 0x4116A854),
    (282, 0x4116A85C),
    (282, 0x4116A924),
    (282, 0x4116A824),
    (283, 0x40D2C448),
    (282, 0x40F58964),
    (282, 0x4116A48C),
    (282, 0x4116A47C),
)


def install(buf, assemble):
    first = MAP_ADDRESS
    for name, sha in {
        MAP_SOURCE: "e51780cd5c333fa7bfba8d8483d4963a303cf9e0724b238d7a928899f80e8d35",
        "map_rebase_0480.S": CONVERTER_SHA256,
        "admission_0484.S": "7bf5fde1fd2805bf42ed15a4d2f98e3fba9e2997dbe48fae8d7ef3ba8d3661c8",
    }.items():
        require(digest((HERE / name).read_bytes()) == sha, "recheck map code", name)
    code, labels, references = assemble(HERE / MAP_SOURCE, first)
    require(
        tuple((x["kind"], int(x["target"], 16)) for x in references) == EXTERNAL,
        "map references",
    )
    code = bytearray(code)
    z, h, _ = assemble(HERE / "row_list_0483.S", 0x40949CF0)
    a, k, _ = assemble(HERE / "admission_0484.S", 0x40948C80)
    require(
        h["reset_descriptor"] == 0x40949CF0 and k["after_mapping"] == 0x40948C80,
        "placement",
    )

    def write(pc, data):
        replace(buf, pc - ROM, bytes(len(data)), data)

    write(h["reset_descriptor"], z)
    write(k["after_mapping"], a)
    for pc, old, name in (
        (0x409490C0, "00ff0011", "allocation_size"),
        (0x40949BE8, "ea02188b", "allocation_end"),
        (0x40949C40, "80a24091", "capture_source"),
        (0x40949C98, "a88219aa", "bind_output"),
        (0x4094AE40, "80a24091", "verify_lists"),
    ):
        replace(code, pc - first, bytes.fromhex(old), branch(pc, h[name]))
    # After the existing post-mapping call return Nikon's original event 4.
    replace(
        code,
        0x4094AFD8 - first,
        bytes.fromhex("400b8052") + branch(0x4094AFDC, 0x40F58964),
        bytes.fromhex("e0031e32c0035fd6"),
    )
    for start, end in [
        ("cached_source", "source_end"),
        ("rebase_rows", "converter_end"),
        ("prepare_once", "prepare_end"),
        ("register_source", "alternate_primary"),
        ("allocate_map", "allocation_end"),
        ("check_copy", "gates_end"),
    ]:
        write(labels[start], code[labels[start] - first : labels[end] - first])
    write(
        labels["map_cleanup"], code[labels["map_cleanup"] - first : 0x4094AFE0 - first]
    )
    for pc, old, addr, link in [
        (0x40D6AFB0, "e0031e32", k["after_mapping"], True),
        (0x41176CF8, "000100f9", labels["register_source"], False),
    ]:
        replace(buf, pc - ROM, bytes.fromhex(old), branch(pc, addr, link))
