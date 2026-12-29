# SPDX-License-Identifier: GPL-3.0-only
"""Check the Z8 8.3K 50p and gyro source with local LLVM."""

import argparse
import json
from functools import cache
from pathlib import Path

from .gyro import link as gyro
from .open_gate import driver7, menu, stop, window
from .toolchain import ROM, assemble, digest, require, run

BASE_SHA256 = "e6240e016c5a87c45beefd85c7989bd50512f82cccb96a056ebcfef8e0273bb5"
VIDEO_SOURCE = Path(__file__).resolve().parent / "open_gate"
VIDEO_UNITS = (
    ("driver7.S", 0x40948000),
    ("timing.S", 0x4094A000),
    ("ready_map_0480.S", 0x40948910),
    ("row_list_0483.S", 0x40949CF0),
    ("admission_0484.S", 0x40948C80),
    ("return.S", 0x40947000),
    ("window.S", window.BANK),
)


def verify(llvm_bin, plain_main=None, sensor_table=None):
    @cache
    def assemble_unit(source, address):
        return assemble(llvm_bin, source, address)

    compiled = {}
    for name, address in VIDEO_UNITS:
        code, labels, references = assemble_unit(VIDEO_SOURCE / name, address)
        compiled[name] = {
            "base": hex(address),
            "bytes": len(code),
            "sha256": digest(code),
            "labels": len(labels),
            "relocations": len(references),
        }
    window_sites = window.changes(assemble_unit)
    payload, symbols = gyro.compile_payload(llvm_bin)
    report = {
        "compiler": run(llvm_bin, "clang", "--version").decode().splitlines()[0],
        "video_units": compiled,
        "descriptor_sites": [hex(pc) for pc, _, _ in window_sites],
        "gyro_payload": {
            "bytes": len(payload),
            "sha256": digest(payload),
            "symbols": len(symbols),
        },
    }
    require(
        (plain_main is None) == (sensor_table is None),
        "Provide both local inputs together.",
    )
    if plain_main is not None:
        image = plain_main.read_bytes()
        require(
            digest(image) == BASE_SHA256, "Expected the restored 04.76.p0 plain MAIN."
        )
        table = sensor_table.read_bytes()
        require(len(table) == 3981312, "Expected the Z8 SZ_Info adjustment resource.")
        video = driver7.apply(image, assemble_unit, table)
        video = stop.apply(video, assemble_unit)
        video = menu.install(video)
        video = window.apply(video, assemble_unit)
        combined = gyro.apply(video, payload, symbols)
        require(
            len(combined) == len(image)
            and all(
                combined[pc - ROM : pc - ROM + len(code)] == code
                for pc, _, code in window_sites
            ),
            "Combined feature layout",
        )
        report["in_memory"] = {
            "base": "04.76.p0 restored formats",
            "video_overlay_sha256": digest(video),
            "combined_overlay_sha256": digest(combined),
        }
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--llvm-bin", type=Path, required=True, help="Directory with LLVM 21.1.8 tools"
    )
    parser.add_argument(
        "--main",
        type=Path,
        help="Local restored 04.76.p0 plain MAIN for an in-memory check",
    )
    parser.add_argument(
        "--sensor-table", type=Path, help="Matching local SZ_Info adjustment resource"
    )
    args = parser.parse_args()
    try:
        report = verify(args.llvm_bin.resolve(), args.main, args.sensor_table)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
