#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read-only checks for Z8 04.76.g1–g8 and 04.99.g9 gyro sidecars."""

import argparse
import json
from pathlib import Path
import re


DATA_ROW = re.compile(r"\d+,-?\d+,-?\d+,-?\d+")
# Integer limits from the g1 signed 16-bit inputs, Q32 conversion and
# shortest accepted 2 ms request interval. The endpoints are asymmetric.
MIN_RATE, MAX_RATE = -3490659, 3490552
MIN_INTERVAL_US = 2000
G9 = "04.99.g9"
VERSIONS = tuple(f"04.76.g{n}" for n in range(1, 9)) + (G9,)
TIMED = VERSIONS[3:]
INDEPENDENT = VERSIONS[5:]


def lines(path):
    # A torn final write or a file from another application must not count
    # as a complete take. Every line in this logger's format fits in 128 B.
    with path.open("rb") as f:
        while True:
            raw = f.readline(129)
            if not raw:
                return
            if len(raw) > 128 or not raw.endswith(b"\n"):
                raise ValueError(f"Overlong or incomplete line in {path.name}")
            yield raw.decode("ascii").rstrip("\r\n")


def fields(source, separator, stop=None):
    data = {}
    for line in source:
        if line == stop:
            return data
        name, sep, value = line.partition(separator)
        if not sep or not value or name in data or len(data) >= (40 if separator == '=' else 32):
            raise ValueError("Invalid or repeated header field")
        data[name] = value
    if stop is not None:
        raise ValueError("Missing GCSV column names")
    return data


def inspect_log(path, movie, *, estimated=False):
    source = lines(path)
    if next(source, "") != "GYROFLOW IMU LOG":
        raise ValueError("Missing GCSV signature")
    header = fields(source, ",", "t,gx,gy,gz")
    version = header.get("firmware")
    current = version in VERSIONS[1:]
    trial = "requested_hz" in header
    if trial and (version not in VERSIONS[2:] or header["requested_hz"] != "120"):
        raise ValueError("Unexpected logging target")
    fast = trial and version in TIMED
    sync = header.get("sync")
    aligned = (current and sync == "estimated_2997") or (fast and sync == "estimated_11988")
    expected = {
        "firmware": version if current else "04.76.g1",
        "version": "1.3", "orientation": "yxz" if current else "YXZ",
        "tscale": "0.000001", "gscale": "0.00001", "src": "body",
        "sync": sync if aligned else "NEV_open",
        "vendor": "Nikon", "id": "Z8_BodyVR_capture", "mode": "video",
        "clock": "request_midpoint_us", "ibis_comp": "0", "calibration": "provisional",
    }
    if estimated:
        if version not in VERSIONS[4:] or not trial:
            raise ValueError("Expected a marked Body VR turn estimate")
        expected.update(id="Z8_BodyVR_turn_estimate", src="body_plus_estimate", calibration="turn_estimate")
    for key, value in expected.items():
        if header.get(key) != value:
            raise ValueError(f"Unexpected or missing {key} in {path.name}")
    origin = header.get("origin_us", "")
    if aligned:
        ranges = [(362000, 396000)]
        if fast:
            if sync == "estimated_11988":
                ranges = [(327500, 338500)]
            else:
                ranges.append((346055, 357055))
        if not origin.isdecimal() or not any(lo <= int(origin) <= hi for lo, hi in ranges):
            raise ValueError("Missing or invalid estimated origin")
    elif "origin_us" in header:
        raise ValueError("Unexpected origin on an open-relative log")
    if header.get("videofilename", "").casefold() != movie.name.casefold():
        raise ValueError("The embedded movie name does not match this NEV")
    count = first = last = longest = 0
    shortest = None
    baseline = None
    changed = False
    first_steady = None
    steady_count = near_target = 0
    worst_steady = slow_run = longest_slow_run = 0
    limit = [0, 0, 0]
    for row in source:
        if not DATA_ROW.fullmatch(row):
            raise ValueError(f"Malformed data row {count + 1}")
        t, pitch, yaw, roll = map(int, row.split(","))
        rates = (pitch, yaw, roll)
        for i, speed in enumerate(rates):
            limit[i] += abs(speed) >= 113446  # 65 degrees/s, rounded GCSV units
        # Only an explicitly aligned take may start at zero.
        bad_start = t != 0 if aligned else t < MIN_INTERVAL_US // 2
        if t >= 2**64 or (t - last < MIN_INTERVAL_US if count else bad_start):
            raise ValueError(f"Invalid timestamp on data row {count + 1}")
        if min(rates) < MIN_RATE or max(rates) > MAX_RATE:
            raise ValueError(f"Out-of-range rate on data row {count + 1}")
        if count:
            longest = max(longest, t - last)
            shortest = t - last if shortest is None else min(shortest, t - last)
            changed |= rates != baseline
        else:
            first, baseline = t, rates
        if t >= first + 500000:
            if first_steady is None:
                first_steady = t
            else:
                dt = t - last
                near_target += 7000 <= dt <= 11000
                worst_steady = max(worst_steady, dt)
                slow_run = slow_run + 1 if dt > 11000 else 0
                longest_slow_run = max(longest_slow_run, slow_run)
            steady_count += 1
        last = t
        count += 1
    if count < 2:
        raise ValueError("Too few motion rows")
    steady_hz = (steady_count - 1) * 1e6 / (last - first_steady) if steady_count >= 2 else None
    return {
        "firmware": header["firmware"], "orientation": header["orientation"],
        "sync": header["sync"], "origin_us": int(origin or 0),
        "requested_hz": 120 if trial else None,
        "mean_hz_after_500ms": round(steady_hz, 3) if steady_hz else None,
        "intervals_7_to_11ms_percent": round(100 * near_target / (steady_count - 1), 2) if steady_hz else None,
        "largest_interval_after_500ms_us": worst_steady,
        "longest_slow_run_after_500ms": longest_slow_run,
        "samples_at_65_dps": dict(zip(("pitch", "yaw", "roll"), limit)),
        "rows": count, "first_us": first, "last_us": last, "span_s": (last - first) / 1e6,
        "mean_hz": round((count - 1) * 1e6 / (last - first), 3),
        "smallest_interval_us": shortest, "largest_interval_us": longest, "rates_vary": changed,
    }


def inspect_report(path, movie):
    source = lines(path)
    signature = next(source, "")
    version = {f"Z8 {v} Body VR": v for v in VERSIONS}.get(signature)
    if not version:
        raise ValueError("Unrecognized diagnostic")
    note = fields(source, "=")
    if note.pop("movie", "").casefold() != movie.name.casefold():
        raise ValueError("The diagnostic names a different movie")
    required = {"file_open_us", "file_close_us", "replies", "valid_intervals",
                "invalid_time", "gaps", "overflow", "error"}
    if version in TIMED and "alarm_posts" in note:
        required.update({"alarm_posts", "short_retries", "restarts", "last_stop",
                         "measured_delays", "delay_sum_us", "peak_delay_us",
                         "near_limit_pitch", "near_limit_yaw", "near_limit_roll"})
        if version in VERSIONS[4:] and "estimated_axes" in note:
            required.update({"estimated_axes", "estimate_error"})
        elif version in INDEPENDENT and "raw_status" in note:
            required.update({"raw_status", "raw_id", "raw_config", "raw_restored", "raw_rows", "raw_error"})
            if version in ("04.76.g7", "04.76.g8", G9):
                required.update({"raw_fifo", "raw_packets", "raw_backlog", "raw_slow", "raw_peak_us",
                                 "raw_phase_us", "raw_wait_flags"})
    if set(note) != required or not all(v.isdecimal() for v in note.values()):
        raise ValueError("Invalid or incomplete diagnostic")
    return version, {k: int(v) for k, v in note.items()}


def compare_estimate(raw, extra, movie, log, note):
    if note["estimate_error"]:
        raise ValueError(f"Estimate file error {note['estimate_error']}. Use the measured log.")
    if extra is None:
        raise ValueError("The separate E.GCSV estimate is missing.")
    info = inspect_log(extra, movie, estimated=True)
    if any(info[k] != log[k] for k in ("firmware", "sync", "origin_us", "requested_hz", "rows")):
        raise ValueError("Estimate header or length differs from the measured log.")
    a, b = lines(raw), lines(extra)
    for stream in (a, b):
        next(stream)
        fields(stream, ",", "t,gx,gy,gz")
    changes = [0, 0, 0]
    for before, after in zip(a, b):
        t, *v = map(int, before.split(","))
        u, *w = map(int, after.split(","))
        if t != u:
            raise ValueError("Estimate timestamps differ from the measured log.")
        for i, (x, y) in enumerate(zip(v, w)):
            if x != y:
                if not (111702 <= abs(x) <= 116937 and x * y > 0 and 0 < abs(y) - abs(x) <= 209440):
                    raise ValueError("Unexpected rate change in E.GCSV.")
                changes[i] += 1
    if sum(changes) != note["estimated_axes"]:
        raise ValueError("Estimate count differs from the GYR report.")
    return {"file": extra.name, "estimated_rates": dict(zip(("pitch", "yaw", "roll"), changes))}


RAW_STATES = {
    0: "not started", 1: "posture task did not claim request", 2: "unsupported board variant",
    3: "I2C error or unexpected handle", 4: "unrecognized chip or register bank",
    5: "unsupported sensor settings", 6: "ended during warmup", 7: "streaming",
    8: "invalid raw value", 9: "raw queue full", 10: "could not verify sensor restoration",
    11: "busy or shutdown unconfirmed", 12: "G6 timing stop (slow read or wait context flag)",
    13: "excessive FIFO backlog", 14: "invalid FIFO packet or count",
    15: "no reliable sample clock or sensor data",
}


def inspect_raw(result, path, movie, note):
    issues = result["issues"]
    status = note["raw_status"]
    version = result["log"]["firmware"]
    info = result["independent_gyro"] = {
        "status": RAW_STATES.get(status, "unknown"), "who_am_i": hex(note["raw_id"]),
        "power_before": hex(note["raw_config"] & 255), "gyro_config": hex(note["raw_config"] >> 8),
        "axes": "native sensor XYZ, not aligned to the camera",
    }
    fifo = note.get("raw_fifo", 0)
    averaged_fifo = version == G9 and fifo == 2
    target = 250 if averaged_fifo else 120
    if fifo not in (0, 2):
        issues.append("FIFO restoration was not verified.")
    if version == G9 and not averaged_fifo:
        issues.append("The independent gyro did not reach the 200 Hz stabilization minimum.")
    if fifo and status == 7:
        packets = note["raw_packets"]
        rows = note["raw_rows"]
        if averaged_fifo:
            plausible = packets // 4 == rows
            info.update(combined_packets=rows * 4, trailing_packets=packets - rows * 4)
        else:
            plausible = 7 * (rows - 1) < packets <= 10 * rows + 8
        if not plausible or not 0 < note["raw_backlog"] <= 192:
            issues.append("Packet counts are inconsistent with 1 kHz capture.")
    if status != 7:
        issues.append(f"Independent gyro reported {info['status']}.")
    if note["raw_error"]:
        raise ValueError(f"Independent gyro file error {note['raw_error']}. Ignore any R.GCSV.")
    if note["raw_rows"] < 2:
        if path or status == 7:
            issues.append("No valid raw stream was published. Check for a stale R.GCSV.")
        return
    if not path or note["raw_id"] != 0x42 or note["raw_config"] not in (0x603, 0x623, 0x60f, 0x62f):
        raise ValueError("Missing independent gyro file or unexpected IMU configuration.")
    if not note["raw_config"] & 12 and note["raw_restored"] != 1:
        issues.append("Original power setting was not confirmed after the take.")
    source = lines(path)
    if next(source, "") != "GYROFLOW IMU LOG":
        raise ValueError("Invalid R.GCSV signature")
    hdr = fields(source, ",", "t,gx,gy,gz")
    expected = dict(version="1.3", id="Z8_posture_ICM42605", vendor="TDK", orientation="XYZ",
                    tscale="0.000001", gscale="0.001065264436", mode="video", src="posture_gyro",
                    ibis_comp="0", firmware=version, calibration="native_unmapped", sync="NEV_open",
                    requested_hz=str(target), clock="fifo_estimated_us" if fifo else "read_midpoint_us")
    calibrated = version in ("04.76.g8", G9)
    counts = 524288 if calibrated else 32768
    limits = (575575, 528320, 540394) if calibrated else (32767,) * 3
    if calibrated:
        expected.update(orientation="xYz", calibration="z8_0911_v1", gscale="0.00006657902725")
        info.update(axes="Gyroflow xYz, camera-calibrated Q4 counts", calibration="z8_0911_v1")
    if hdr.pop("videofilename", "").casefold() != movie.name.casefold() or hdr != expected:
        raise ValueError("Unexpected raw gyro header or movie name.")
    peaks = [0, 0, 0]
    first = last = maximum = good = changed = above = count = 0
    interval_min, interval_max = (3800, 4200) if averaged_fifo else (7000, 11000)
    prior = None
    for line in source:
        if not DATA_ROW.fullmatch(line):
            raise ValueError("Malformed raw gyro sample.")
        t, *values = map(int, line.split(","))
        if t <= last or t > note["file_close_us"] - note["file_open_us"] or any(
                abs(v) > limit for v, limit in zip(values, limits)):
            raise ValueError("Invalid raw gyro timestamp or count.")
        if not count:
            first = t
        else:
            interval = t - last
            maximum = max(maximum, interval)
            good += interval_min <= interval <= interval_max
            changed += values != prior
        last, prior = t, values
        count += 1
        above += max(map(abs, values)) * 2000 > 66 * counts
        peaks = [max(p, abs(x)) for p, x in zip(peaks, values)]
    if count != note["raw_rows"]:
        raise ValueError("Raw gyro length differs from GYR report.")
    hz = 1e6 * (count - 1) / (last - first)
    tail = note["file_close_us"] - note["file_open_us"] - last
    if first > 500000 or tail > 150000:
        issues.append("Independent gyro coverage starts late or ends early.")
    info.update(file=path.name, rows=count, mean_hz=round(hz, 3), largest_gap_us=maximum,
                clock=hdr["clock"], end_shortfall_us=tail, span_s=(last-first)/1e6,
                first_us=first, last_us=last,
                changed_rows=changed, rows_over_66_dps=above,
                abs_peak_dps_xyz=[round(v * 2000 / counts, 2) for v in peaks])
    interval_metric = "intervals_3p8_to_4p2ms_percent" if averaged_fifo else "intervals_7_to_11ms_percent"
    info[interval_metric] = round(good * 100 / (count - 1), 2)
    if version == G9:
        info["requested_hz"] = target
    tolerance = 5 if averaged_fifo else 1
    gap_limit = 6000 if averaged_fifo else 20000
    if last - first < 1500000 or abs(hz - target) > tolerance or good < .95 * (count - 1) or maximum > gap_limit:
        issues.append(f"Independent {target} Hz cadence was not confirmed.")
    if not changed:
        issues.append("Independent gyro samples are constant.")


def inspect_take(movie):
    movie = Path(movie)
    if movie.suffix.upper() != ".NEV" or not movie.is_file():
        raise ValueError("Choose one existing .NEV file")
    issues = []
    result = {"movie": movie.name, "movie_bytes": movie.stat().st_size, "issues": issues}
    if not result["movie_bytes"]:
        issues.append("The movie is empty.")
    nearby = {}
    for item in movie.parent.iterdir():
        ext = item.suffix.upper()
        if (item.stem[:-1].casefold() == movie.stem.casefold() and item.stem[-1:].upper() in ("E", "R")
                and ext in (".GCSV", ".GCT")):
            ext = item.stem[-1:].upper() + ext
        elif item.stem.casefold() != movie.stem.casefold() or ext not in (".GCSV", ".GYR", ".GCT"):
            continue
        if ext in nearby or item.is_symlink() or not item.is_file():
            raise ValueError(f"Ambiguous or non-regular sidecar for {ext}")
        nearby[ext] = item
    if "R.GCT" in nearby:
        issues.append("A raw gyro stage remains. Preserve it and check the GYR report.")
    if "E.GCT" in nearby:
        issues.append("An estimate stage remains. Preserve it and check the GYR report.")
    if ".GCT" in nearby:
        issues.append("A stage remains. Preserve it and check for an older GCSV.")
    if ".GYR" in nearby:
        try:
            report_version, note = inspect_report(nearby[".GYR"], movie)
            result["diagnostic"] = note
            if note["error"] == 6:
                issues.append("Publication failed. Any existing GCSV may belong to an older take.")
            elif note["error"]:
                issues.append(f"Sidecar file error {note['error']}.")
            if not note["replies"]:
                issues.append("No Body VR replies were logged.")
            elif note["valid_intervals"] < 2:
                issues.append("Too few valid intervals to publish a log.")
            if note["gaps"] or note["invalid_time"] or note["overflow"]:
                issues.append("The camera reported gaps, timing errors or dropped samples.")
            if not issues and "alarm_posts" not in note:
                issues.append("An unexpected diagnostic exists. Check for a reused filename.")
        except ValueError as exc:
            issues.append(str(exc))
    if ".GCSV" not in nearby:
        issues.append("No matching GCSV found.")
    else:
        try:
            log = result["log"] = inspect_log(nearby[".GCSV"], movie)
            note = result.get("diagnostic", {})
            if "alarm_posts" in note and (
                log["firmware"] != report_version or log["firmware"] not in TIMED or log["requested_hz"] != 120
                or note["valid_intervals"] != log["rows"]
            ):
                issues.append("Timing report does not match the log. Check for reused filenames.")
            if log["firmware"] in TIMED and log["requested_hz"] == 120:
                if "alarm_posts" not in note:
                    issues.append("The 120 Hz timing report is missing or incomplete.")
                if not 119 <= (log["mean_hz_after_500ms"] or 0) <= 121:
                    issues.append("The mean is outside the 119–121 Hz test range.")
                if log["longest_slow_run_after_500ms"] >= 3 or log["largest_interval_after_500ms_us"] > 20000:
                    issues.append("Check for a pause or fallback in the 120 Hz stream.")
            if log["requested_hz"] == 120 and (
                log["span_s"] < 1.5 or not 115 <= (log["mean_hz_after_500ms"] or 0) <= 125
                or (log["intervals_7_to_11ms_percent"] or 0) < 95
            ):
                issues.append("Sustained 120 Hz was not confirmed. Check timing and recording length.")
            if not log["rates_vary"]:
                issues.append("Rates are constant. Check a take with deliberate movement.")
            if "estimated_axes" in note:
                result["turn_estimate"] = compare_estimate(nearby[".GCSV"], nearby.get("E.GCSV"), movie, log, note)
            elif "E.GCSV" in nearby:
                issues.append("Unconfirmed E.GCSV. Check for a reused filename.")
            if "raw_status" in note:
                if log["firmware"] not in INDEPENDENT or log["firmware"] != report_version or not log["requested_hz"]:
                    raise ValueError("Raw diagnostic does not match the measured log.")
                inspect_raw(result, nearby.get("R.GCSV"), movie, note)
            elif "R.GCSV" in nearby:
                issues.append("Unconfirmed R.GCSV. Check for a reused filename.")
            if log["largest_interval_us"] > 200000:
                issues.append("At least one interval exceeds 200 ms.")
        except ValueError as exc:
            issues.append(str(exc))
    if result.get("log", {}).get("firmware") == G9 and "independent_gyro" not in result:
        issues.append("No independent stabilization track. Check GYRO120.ON and GYRORAW.ON.")
    result["status"] = "review" if issues else "structure_ok"
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("movie", type=Path)
    try:
        result = inspect_take(parser.parse_args().movie)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))
    return int(bool(result["issues"]))


if __name__ == "__main__":
    raise SystemExit(main())
