# SPDX-License-Identifier: GPL-3.0-only
"""Compile and relocate the camera feature source with local LLVM."""

# The .text relocation logic derives from NikonFirmwarePatch v0.5.2,
# patches/z8patch/asm.py, by Xinmiao Zhao and contributors.

import hashlib
import struct
import subprocess

ROM = 0x40160000


def require(condition, *details):
    if not condition:
        raise ValueError(" ".join(map(str, details)))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def branch(pc, target, link=False):
    delta = target - pc
    require(delta % 4 == 0 and -(1 << 27) <= delta < 1 << 27, "Branch range", hex(pc))
    opcode = 0x94000000 if link else 0x14000000
    return struct.pack("<I", opcode | ((delta // 4) & 0x03FFFFFF))


def replace(image, offset, before, after):
    require(
        offset >= 0
        and len(before) == len(after)
        and image[offset : offset + len(before)] == before,
        "Unexpected bytes at MAIN offset",
        hex(offset),
    )
    image[offset : offset + len(after)] = after


def run(llvm_bin, name, *args, cwd=None):
    tool = llvm_bin / name
    require(tool.is_file(), "Missing LLVM tool", tool)
    return subprocess.check_output([tool, *map(str, args)], cwd=cwd)


def assemble(llvm_bin, source, address):
    """Relocate the assembler's .text and retain labels for the feature sites."""
    obj = run(llvm_bin, "clang", "--target=aarch64-none-elf", "-c", source, "-o", "-")
    require(obj[:6] == b"\x7fELF\x02\x01", "Expected little-endian ELF64", source)
    require(struct.unpack_from("<H", obj, 18)[0] == 183, "Expected AArch64", source)
    table = struct.unpack_from("<Q", obj, 40)[0]
    entry_size, count, names_index = struct.unpack_from("<HHH", obj, 58)
    require(entry_size == 64, "Unexpected section layout", source)
    sections = [
        struct.unpack_from("<IIQQQQIIQQ", obj, table + index * entry_size)
        for index in range(count)
    ]

    def data(section):
        offset, size = section[4:6]
        return obj[offset : offset + size]

    def string(pool, offset):
        return pool[offset : pool.index(0, offset)].decode("ascii")

    names = data(sections[names_index])
    by_name = {
        string(names, section[0]): index for index, section in enumerate(sections)
    }
    for section in sections:
        allocated = section[2] & 2 and section[5]
        require(
            not allocated or string(names, section[0]) == ".text",
            "Extra allocated section",
        )
    text_index = by_name[".text"]
    text = bytearray(data(sections[text_index]))
    symtab = sections[by_name[".symtab"]]
    pool = data(sections[symtab[6]])
    symbols = [
        (string(pool, name), index, value)
        for name, _info, _other, index, value, _size in struct.iter_unpack(
            "<IBBHQQ", data(symtab)
        )
    ]
    labels = {
        name: address + value
        for name, section, value in symbols
        if section == text_index and name and not name.startswith("$")
    }
    relocations = []
    for section in sections:
        if section[1] != 4:
            continue
        require(
            section[7] == text_index and section[9] == 24, "Unexpected relocation table"
        )
        for offset, info, addend in struct.iter_unpack("<QQq", data(section)):
            kind = info & 0xFFFFFFFF
            name, index, value = symbols[info >> 32]
            require(kind in (282, 283), "Unexpected relocation", kind, name)
            if index == text_index:
                target = address + value + addend
            else:
                require(
                    index == 0 and name.startswith("original_"),
                    "Unknown reference",
                    name,
                )
                target = int(name.removeprefix("original_"), 16) + addend
            pc = address + offset
            current = struct.unpack_from("<I", text, offset)[0]
            opcode = 0x94000000 if kind == 283 else 0x14000000
            require(current & 0xFC000000 == opcode, "Wrong branch instruction", hex(pc))
            text[offset : offset + 4] = branch(pc, target, link=kind == 283)
            relocations.append(
                {"pc": hex(pc), "target": hex(target), "kind": kind, "symbol": name}
            )
    return bytes(text), labels, relocations
