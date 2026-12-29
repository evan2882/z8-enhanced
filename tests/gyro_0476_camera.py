#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Recheck the G8 camera record from the six original text sidecars, read-only.

Requires NumPy. The separate image tracking and Gyroflow import results require
the original videos and are outside the scope of this sidecar check.
"""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
RECORDS = ROOT / "docs"
sys.path.insert(0, str(ROOT))
from check_take import inspect_log, inspect_raw, inspect_report


def rows(path):
    text = path.read_text(encoding="ascii").split("t,gx,gy,gz\n", 1)[1]
    return np.loadtxt(text.splitlines(), delimiter=",", dtype=np.int64)


def compare(folder, name, take, profile, settings):
    movie = folder / take["check"]["movie"]
    body, raw, report = (folder / (name + s) for s in (".GCSV", "R.GCSV", ".GYR"))
    for path in (body, raw, report):
        if sha256(path.read_bytes()).hexdigest() != take["sha256"][path.name]:
            raise ValueError(f"{path.name} differs from the recorded input")

    version, note = inspect_report(report, movie)
    result = dict(log=inspect_log(body, movie), diagnostic=note, issues=[])
    inspect_raw(result, raw, movie, note)
    assert version == result["log"]["firmware"] == "04.76.g8"
    for key, value in result.items():
        assert value == take["check"][key], (name, key)

    b, r = rows(body), rows(raw)
    ticks, counts = r[:, 0], r[:, 1:]
    intervals = np.diff(ticks)
    assert [intervals.min()/1000, intervals.max()/1000] == take["interval_range_ms"]
    # Recover the native integer triplets, then check every Q4 output exactly.
    matrix = np.array(profile["matrix_q14"], dtype=np.int64)
    offset = np.array(profile["intercept_q14"], dtype=np.int64)
    native = np.rint(np.linalg.solve(matrix, (counts*1024 - offset).T).T).astype(np.int64)
    assert np.max(np.abs(native)) <= 32767
    np.testing.assert_array_equal((native @ matrix.T + offset + 512) // 1024, counts)

    target = np.degrees(b[:, [2, 1, 3]] * 1e-5) * [1, -1, 1]
    query = b[:, 0] + settings["compare_r_at_body_plus_us"]
    valid = (b[:, 0] >= settings["compare_from_us"]) & (query >= ticks[0]) & (query <= ticks[-1])
    usable = valid[:, None] & (np.abs(target) < profile["fit_max_body_dps"])

    def aligned(values):
        return np.column_stack([np.interp(query, ticks, axis) for axis in values.T])

    before = aligned(native * (2000 / 32768)) - target
    measured = aligned(counts * (2000 / 524288))
    after = measured - target
    for key, window in (("errors_dps", valid),
                        ("early_dps", b[:, 0] < settings["early_before_s"] * 1e6),
                        ("later_dps", b[:, 0] >= settings["later_from_s"] * 1e6)):
        ref = take[key]
        mask = usable & window[:, None]
        np.testing.assert_array_equal(mask.sum(axis=0), ref["rows"])
        for field, data in (("native_med_abs", abs(before)), ("g8_med_abs", abs(after)),
                            ("g8_signed", after)):
            median = np.nanmedian(np.where(mask, data, np.nan), axis=0)
            np.testing.assert_allclose(median, ref[field], atol=5.01e-6, rtol=0)
        corr = [np.corrcoef(measured[m, i], target[m, i])[0, 1] for i, m in enumerate(mask.T)]
        np.testing.assert_allclose(corr, ref["correlation"], atol=5.01e-7, rtol=0)
    print(f"{name}: {len(r)} independent samples, timing and all three comparison windows match")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="directory holding DSC_0912 and DSC_0913 sidecars")
    args = parser.parse_args()
    if not __debug__:
        parser.error("Enable assertions")
    record = json.loads((RECORDS / "camera-g8.json").read_text())
    data = (RECORDS / "profile-g8.json").read_bytes()
    assert sha256(data).hexdigest() == record["build"]["profile_sha256"]
    profile = json.loads(data)
    assert profile["package_sha256"] == record["build"]["package_sha256"]
    assert set(record["takes"]) == {"DSC_0912", "DSC_0913"}
    for name, take in record["takes"].items():
        compare(args.folder, name, take, profile, record["test"])


if __name__ == "__main__":
    main()
