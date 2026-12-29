# SPDX-License-Identifier: GPL-3.0-only
"""Add an explicit N-RAW 3:2 frame-size row. Keep all previous combinations.
The menu and i menu use the same ordinary 50p selector as 16:9. The added
item retains the Open Gate flag. See format_patch/e1.py and patcher.py.
"""

import struct

from ..toolchain import ROM, require

TABLE, DATA = 0x4327C5A0, 0x439DAF58
TEXT, END = 0x40A50000, 0x40A78000
MOVED = 0x40985C00
NEW = 3263
CONTROL = 0x35BF
IMENU = 0x408C5000
IMEM = 0xA0FF6F200


def read(buf, addr, fmt):
    return struct.unpack_from("<" + fmt, buf, addr - ROM)


def put(buf, addr, fmt, *values):
    struct.pack_into("<" + fmt, buf, addr - ROM, *values)


def label(buf, n, key):
    t = read(buf, TABLE + 8 * n, "Q")[0]
    b0 = read(buf, DATA + 8 * n, "Q")[0]
    a, e = read(buf, t + 4 * key, "2i")
    return bytes(buf[b0 + a - ROM : b0 + e - ROM]).decode("utf-16le")


def strings(src, buf):
    """Keep separate offset tables for all 30 languages and 6 directory aliases.
    Use the 3 unused tails in the existing groups to make space for one extra
    offset per table. Move the displaced last table of each group to verified
    zero fill, clear of both the 04.96 LUT code and the next 0x40990000 bank.
    """

    def span(image, va, count):
        return image[va - ROM : va - ROM + count]

    require(
        not any(span(src, MOVED, 3 * 13060)) and MOVED + 3 * 13060 <= 0x40990000,
        "text reserve",
    )
    require(not any(span(src, 0x40A77A0C, END - 0x40A77A0C)), "occupied text tail")
    directory = {}
    blocks = {}
    pool = bytearray()
    for n in range(36):
        t = read(src, TABLE + 8 * n, "Q")[0]
        b0 = read(src, DATA + 8 * n, "Q")[0]
        if t in directory:
            require(
                t == 0x40A80000 and b0 == read(src, DATA, "Q")[0], "unexpected alias"
            )
            continue
        require(t == 0x40A80000 + 0x3300 * n, "offset layout")
        base, last = next(
            (a, e) for a, e in [(0, 24), (26, 27), (32, 34)] if a <= n <= e
        )
        new = t + 4 * (n - base)
        if n == last:
            new = MOVED + [24, 27, 34].index(last) * 13060
        else:
            require(new + 13060 <= 0x40A80000 + 0x3300 * (last + 1), "group overlap")
        old = read(src, t, "3264i")
        a, e = b0 + old[3137], b0 + old[-1]
        require(TEXT <= a < e <= END, "private label bounds")
        localized = label(src, n, 3137)
        require(localized.count("30") == 1, "rate spelling", n, localized)
        text = localized.replace("30", "50").encode("utf-16le")
        if a not in blocks:
            blocks[a] = (TEXT + len(pool), e, text)
            pool.extend(span(src, a, e - a))
            pool.extend(text)
        start, previous, expected = blocks[a]
        require(previous == e and text == expected, "mismatched alias")
        offsets = (
            old[:3137]
            + tuple(x + (start - a) for x in old[3137:])
            + (start - b0 + e - a + len(text),)
        )
        put(buf, new, "3265i", *offsets)
        put(buf, TABLE + 8 * n, "Q", new)
        directory[t] = new
    require(
        len(directory) == 30 and len(blocks) == 29 and len(pool) <= END - TEXT,
        "text capacity",
    )
    buf[TEXT - ROM : TEXT - ROM + len(pool)] = pool
    for n in range(36):
        t0 = read(src, TABLE + 8 * n, "Q")[0]
        t = read(buf, TABLE + 8 * n, "Q")[0]
        require(
            t == directory[t0] and span(src, t0, 3137 * 4) == span(buf, t, 3137 * 4),
            "native strings",
            n,
        )
        for key in range(3137, 3263):
            require(label(src, n, key) == label(buf, n, key), "changed label", n, key)
        require(
            label(buf, n, NEW) == label(src, n, 3137).replace("30", "50"),
            "new label",
            n,
        )
    return len(pool)


def install(src):
    buf = bytearray(src)
    strings(src, buf)

    def word(addr, old, new):
        require(read(src, addr, "I")[0] == old, "unexpected word", hex(addr))
        put(buf, addr, "I", new)

    # The 3:2 validator alone cannot keep the flag set. The property
    # setter rechecks the pair after the native 125C write. The live-view
    # gate and its local AF and magnification projections must agree too.
    for addr, reg in ((0x4096326C, 13), (0x40962938, 9), (0x40962DF0, 1)):
        word(addr, 0x51001000 + 33 * reg, 0x51000C00 + 33 * reg)
        word(addr + 4, 0x7100081F + 32 * reg, 0x71000C1F + 32 * reg)
    for addr in (
        0x40960D88,
        0x40960E3C,
        0x40960EEC,
        0x40960F9C,
        0x4096104C,
        0x409610F4,
        0x4096171C,
        0x40961B60,
        0x40961C30,
        0x40961D08,
        0x40961DBC,
        0x40961EAC,
        0x40961F64,
        0x4096201C,
        0x409620EC,
        0x4096218C,
        0x4096222C,
        0x409622CC,
        0x40962388,
        0x4096244C,
        0x4096250C,
        0x409625CC,
        0x4096268C,
    ):
        # require_selected_video in menu_repair_hooks.S. Confirm source
        # pointer to the size-6 live-view rate. Never alter the 4.1K filters.
        insn = read(src, addr - 8, "I")[0]
        delta = (insn >> 5) & 0x7FFFF
        ptr = addr - 8 + 4 * (delta if delta < 0x40000 else delta - 0x80000)
        require(
            insn & 0xFF00001F == 0x58000011 and read(src, ptr, "Q")[0] == 0xA03BB71DC,
            "live rate reference",
            hex(addr),
        )
        word(addr, 0x51001231, 0x51000E31)
        word(addr + 4, 0x71000A3F, 0x71000E3F)
    # Page, event, and master table. First ten rows are the older OG extension.
    for address, size in [(0x408C0000, 24), (0x408C2000, 44), (0x408C3000, 8)]:
        a = address - ROM
        require(not any(src[a + 90 * size : a + 91 * size]), "page bounds")
        block = src[a : a + 90 * size]
        buf[a + size : a + 91 * size] = block
        buf[a : a + size] = block[62 * size : 63 * size]
    require(read(buf, 0x408C0000, "5I") == (0x30F2, 6, 3, 6, 0), "8K stock selector")
    require(read(buf, 0x408C2000 + 24, "I")[0] == 0x30F2, "stock row")
    put(buf, 0x408C0000, "6I", CONTROL, 6, 3, 6, 1, 0x8000000A)
    put(buf, 0x408C2000, "I", NEW)
    put(buf, 0x408C2000 + 24, "I", CONTROL)
    page = ROM + 79480592
    require(read(src, page + 16, "QQH") == (0x408C2000, 0x408C3000, 90), "page")
    put(buf, page + 32, "H", 91)
    for a, old, delta in [
        (0x4056C73C, 4043309087 | (16 + 24 * 90) << 10 | 23 << 5, 24 << 10),
        (0x40570334, 1384120321 | 90 << 5, 32),
        (0x40572E44, 2457862165 | 89 << 5, 32),
    ]:
        word(a, old, old + delta)
    # Row number 0 now maps to 16:9 item 1. Old controls and icons retain their identities.
    word(0x409611DC, 0x5286B808, 0x5286B7E8)
    word(0x409611E4, 0x7100251F, 0x7100291F)
    word(0x409611EC, 0x11000908, 0x11000508)
    word(0x40967084, 0x5286B801, 0x5286B7E1)
    word(0x409670C4, 0x71002ABF, 0x71002EBF)
    word(0x409670D8, 0x42B20330, 0x42B20324)
    # Include the native 8K50 header and option in the 3:2 list on both qualities.
    p = IMENU
    require(read(src, p, "QQ") == (IMEM + 16, 10), "active list")
    put(buf, p + 8, "Q", 11)
    put(buf, p + 16 + 10 * 8, "II", 10, 10)
    put(buf, p + 0xA8, "I", 11)
    labels = [NEW, 3137, 3138, 3139, *range(3225, 3232)]
    for idx in range(11):
        for off, n in [
            (0xB0, 6),
            (0x278, 6),
            (0x440, 2),
            (0x4D8, 2),
            (0x570, 1),
            (0x5C0, 6),
            (0x788, 6),
            (0x950, 6),
        ]:
            data = list(read(src, 0x408C4000 + off + (idx + 1) * 4 * n, f"{n}I"))
            if off in (0xB0, 0x278):
                data[4] = idx
            elif off != 0x570:
                data[0] = idx
            if off == 0x5C0:
                data[2] = labels[idx]
            put(buf, p + off + idx * 4 * n, f"{n}I", *data)
    word(0x40963330, 0x5280014C, 0x5280016C)
    word(0x40967934, 0x91001108, 0x91000908)
    word(0x4096793C, 0x52800149, 0x52800169)
    require(
        read(src, 0x40967944, "11I") == tuple(labels[1:] + [0xD503201F]),
        "strip labels and padding",
    )
    put(buf, 0x40967944, "11I", *labels)
    return bytes(buf)
