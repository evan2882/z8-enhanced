# SPDX-License-Identifier: GPL-3.0-only
"""Compile the tested G9 camera gyro payload and check its attachment sites."""

# Adapted from the local G8 gyro linker based on YCX81's z8-extended.
import struct
from pathlib import Path
from tempfile import TemporaryDirectory

from ..toolchain import ROM as MAIN_BASE
from ..toolchain import branch, digest, replace, require, run

HERE = Path(__file__).resolve().parent
BANK_START = 0x40B80000
BANK_END = 0x40B85000
CONFIG_WORKER = 0x401B3168
PAYLOAD_SHA256 = "9fd6a9c70f7ea15d322f02fdb535717e00629a880bfea856220951a5519d7a08"

RATE_SITE = 0x41086520
RATE_BLOCK = (0x528EA629, 0x6B09011F, 0x54FFF203, 0x94000002)
# (address, link, original symbol, new symbol). Resolve the compiled Layer 0
# callback from its actual BL. Never import builds from a different profile.
SITES = (
    (0x40C8AC58, True, "posture_delay", "nraw_posture_hook"),
    (0x408B687C, False, "real_open", "nraw_open_hook"),
    (0x408B6B18, False, "real_open", "nraw_open_hook"),
    (0x402DD580, True, "real_close", "nraw_close_hook"),
    (0x40EC06E0, True, "real_history", "nraw_reply_hook"),
    (0x409E4A44, True, "real_config_tick", "nraw_worker_hook"),
    (0x40F6DF38, True, "real_frame", "nraw_frame_hook"),
    (0x410863EC, True, "real_notify", "nraw_notify_hook"),
    (0x41086524, True, "real_notify", "nraw_notify_hook"),
)
ROM = {
    "imu_open": 0x40CA5C90,
    "imu_transfer": 0x40CA5E50,
    "imu_close": 0x40CA5D78,
    "camera_open": 0x402DD4F8,
    "camera_close": 0x402DD558,
    "camera_write": 0x402DD78C,
    "camera_lock": 0x40D2BFB4,
    "camera_unlock": 0x40D2BF60,
    "locked_rename": 0x408B8D48,
    "camera_allocate": 0x40D2C408,
    "camera_time": 0x40C7C778,
    "alarm_create": 0x40177094,
    "alarm_start_task": 0x40177430,
    "alarm_start_irq": 0x4017768C,
    "vr_expired": 0x4107B6B8,
}
ORIGINAL = {
    "posture_delay": 0x40D2D654,
    "real_open": 0x408B6880,
    "real_close": 0x408B7FF0,
    "real_history": 0x40EBD14C,
    "real_frame": 0x41068A28,
    "real_notify": 0x4108652C,
}
FLAGS = [
    "--target=aarch64-none-elf",
    "-std=c11",
    "-Os",
    "-march=armv8-a",
    "-mgeneral-regs-only",
    "-mno-outline-atomics",
    "-ffixed-x18",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-fno-unwind-tables",
    "-fstack-usage",
    "-Wall",
    "-Wextra",
    "-Werror",
]


def targets():
    return dict(
        ROM,
        **ORIGINAL,
        real_config_tick=CONFIG_WORKER,
        rate_skip=0x41086360,
        rate_notify=RATE_SITE + 4,
    )


def compile_payload(llvm_bin):
    """Return a verified AArch64 payload and its function addresses."""
    definitions = dict(targets(), bank_start=BANK_START, bank_end=BANK_END)
    with TemporaryDirectory(prefix="z8-g9-link-") as path:
        work = Path(path)
        for unit in ("gyro", "port"):
            run(
                llvm_bin,
                "clang",
                *FLAGS,
                "-I",
                HERE,
                "-c",
                HERE / f"{unit}.c",
                "-o",
                unit + ".o",
                cwd=work,
            )
        run(
            llvm_bin,
            "ld.lld",
            "-T",
            HERE / "gyro.ld",
            "-z",
            "max-page-size=4096",
            "--no-undefined",
            *(f"--defsym={name}={address:#x}" for name, address in definitions.items()),
            "port.o",
            "gyro.o",
            "-o",
            "gyro.elf",
            cwd=work,
        )
        run(llvm_bin, "llvm-objcopy", "-O", "binary", "gyro.elf", "gyro.bin", cwd=work)
        require(
            not run(llvm_bin, "llvm-nm", "-u", "gyro.elf", cwd=work).strip(),
            "Undefined gyro symbol",
        )
        payload = (work / "gyro.bin").read_bytes()
        require(
            len(payload) == 20400 and digest(payload) == PAYLOAD_SHA256,
            "G9 payload differs from the recorded 04.99.g9 build. Use LLVM 21.1.8.",
        )
        symbols = {}
        symtab = run(
            llvm_bin, "llvm-nm", "--defined-only", "gyro.elf", cwd=work
        ).decode("ascii")
        for line in symtab.splitlines():
            address, kind, name = line.split()
            require(kind not in "DdBbGgSs", "Unexpected writable gyro section")
            if kind == "T":
                pc = int(address, 16)
                require(
                    BANK_START <= pc < BANK_START + len(payload),
                    "Gyro address outside code",
                    name,
                )
                symbols[name] = pc

        stack = {}
        for usage in work.glob("*.su"):
            for line in usage.read_text().splitlines():
                name, size, kind = line.split("\t")
                require(kind == "static" and int(size) <= 512, "Gyro stack bound", name)
                stack[name.rsplit(":", 1)[-1]] = int(size)
        for name, bound in (
            ("nraw_reply_hook", 64),
            ("faster_frame", 64),
            ("alarm_tick", 128),
        ):
            require(stack[name] <= bound, "Gyro stack bound", name)
    return payload, symbols


def apply(image, payload, symbols):
    """Attach only gyro functions to an already checked plain MAIN in memory."""
    result = bytearray(image)
    base = BANK_START - MAIN_BASE
    original_targets = targets()
    require(
        struct.unpack_from("<4I", result, RATE_SITE - 8 - MAIN_BASE) == RATE_BLOCK,
        "Unexpected Body VR timing branch",
    )
    replace(
        result,
        base,
        bytes(BANK_END - BANK_START),
        payload.ljust(BANK_END - BANK_START, b"\0"),
    )
    for pc, link, old, new in SITES:
        replace(
            result,
            pc - MAIN_BASE,
            branch(pc, original_targets[old], link),
            branch(pc, symbols[new], link),
        )
    replace(
        result,
        RATE_SITE - MAIN_BASE,
        struct.pack("<I", RATE_BLOCK[2]),
        branch(RATE_SITE, symbols["nraw_rate_gate"]),
    )
    return bytes(result)
