# Nikon Z8 G8 camera validation · 27 December 2026

The fixed profile `z8_0911_v1` improved agreement with Body VR in both follow-up recordings. G8 remains the test reference. Adaptive bias correction was deferred pending a controlled stationary test.

[Camera measurements and hashes](camera-g8.json) · [Calibration fit and offline replay](profile-g8.json) · [Project instructions](../README.md) · [Upstream credits](../NOTICE.md)

## Identify the historical test build

| Item | Reference |
| --- | --- |
| Local test branch and revision | `gyro/0476-nraw-gcsv` at `6d16397a5a5d5f028a8a1e08dd688560d94f729b` |
| Local baseline | Restored 04.76.p0 |
| Tested package SHA-256 | `1936d36117f32505ac8ddabdf8418d11415f95bb92b9ea87158c6c2ccdb4d5c8` |
| Recording log | `firmware,04.76.g8` and `calibration,z8_0911_v1` in the R file |

The baseline inherited video-format changes from NikonFirmwarePatch v0.5.2 and features from z8-extended. G8 applies axis and bias calibration in the writer. Sensor acquisition carries over from G7 and the Nikon VR module is the same as in the local baseline. The G8 header distinguishes the tested logger revision from the camera’s generic 04.76 version string. The original replay's `camera_tested: false` describes the offline DSC_0911 run. The physical results below came later.

## Two new recordings using the DSC_0911 profile

Both clips came from the same Z8 with a NIKKOR Z 26mm f/2.8 lens, 4128 × 2752 N-RAW at 23.976 fps, Sport VR on and Electronic VR off. The first clip begins with less motion. The second begins in motion. The gyro log spans include time before and after the encoded video.

| Measurement | DSC_0912 | DSC_0913 |
| --- | ---: | ---: |
| Video duration and exposure | 15.77 s · 1/125 s | 27.78 s · 1/250 s |
| Independent rows and log span | 2,075 · 17.283 s | 3,520 · 29.325 s |
| Independent mean rate | 120.000 Hz | 119.999 Hz |
| Independent interval range | 7.768–9.261 ms | 7.760–9.261 ms |
| Body VR rate after 500 ms | 119.982 Hz | 120.001 Hz |
| Independent rows over 66°/s on any axis | 245 | 377 |
| Independent peak magnitude X / Y / Z (°/s) | 107.99 / 118.18 / 37.12 | 120.88 / 83.27 / 68.55 |
| Proxy frame pairs tracked | 334 of 377 | 399 of 665 |
| Estimated log time minus video time | 383 ms | 399 ms |

All independent intervals were within 7–11 ms. The ICM-42605 FIFO supplies packets without individual timestamps. The logger estimates their times from the camera clock and queue depth. Neither log showed a gap. Both GYR files reported successful streaming, FIFO cleanup and power restoration (`raw_status=7`, `raw_fifo=2`, `raw_restored=1`), zero file errors, and no Body VR overflows or restarts.

### Calibration against the second sensor

The table gives median absolute differences from unclipped Body VR, in °/s. The original counts for each new take were recovered by inverting the [fixed matrix and intercept](profile-g8.json) and rounding to integers. Reapplying the fixed-point writer calculation reproduced every recorded triplet. No parameters were fitted to DSC_0912 or DSC_0913.

| R axis | DSC_0912 native → G8 | DSC_0913 native → G8 |
| --- | ---: | ---: |
| X · yaw | 22.535 → 0.104 | 23.036 → 0.527 |
| Y · negative pitch | 1.137 → 0.245 | 1.225 → 0.253 |
| Z · roll | 1.765 → 0.288 | 1.146 → 0.127 |

The comparison starts 150 ms after NEV open. For each Body VR time, linearly interpolate the R file 2.75 ms later, within the common time range. Compare axes separately and exclude reference magnitudes of 52°/s or more. This delay comes from DSC_0911 and only aligns the sensors for analysis. The files keep the original timestamps.

**Residuals.** Median signed X differences (G8 minus Body VR) were −0.075 and −0.527°/s. On DSC_0912, roll differed by −0.986°/s before 6 s and −0.173°/s from 6.5 s onward. A true constant bias of 0.53°/s would integrate to 5.3° over 10 s. That calculation illustrates the possible scale. These moving clips do not measure stationary bias or visible stabilization drift. Applying a further constant correction could introduce drift.

### What the video and Gyroflow confirmed

- Gyroflow 1.6.3 imported all 5,595 R samples. Exported signed rates matched the GCSV scale and orientation. With the first reading set to zero, every exported timestamp matched the corresponding log timestamp within 1 µs.
- Tracking the 1920 × 1080 MP4 proxies selected `xYz` on both recordings under all three geometry assumptions in [the measurement record](camera-g8.json). The main pass used 640 × 360 and a 69.241° horizontal field of view. Pan, tilt and roll correlations across tracked pairs were 0.992 / 0.983 / 0.935 and 0.987 / 0.977 / 0.965.
- For each clip, 25 tracked frame pairs had a mean pan magnitude over 70°/s on R and over 60°/s on Body VR. All 50 video estimates agreed with the R direction and exceeded 66°/s. Median magnitudes for Body VR / R / video were 65.5 / 90.3 / 102.5°/s and 65.5 / 99.0 / 104.7°/s.
- Neither clip passed every optical check. Scale and residuals differed, and held-out roll correlation on DSC_0913 was only 0.451. Body motion excludes IBIS sensor shift. Proxy geometry and scene motion also affect the comparison. Keep the optical offsets as observations for these clips only. Absolute gain and the final stabilized image remain unverified.

## G1–G8 development history

| Local source revision | Change and evidence |
| --- | --- |
| G1 · `01eb79a` | Frame-paced Body VR logging beside N-RAW. DSC_0906 supplied the original calibration data. |
| G2 · `49a908c` | Revised Body VR orientation, video origin and 50/60p handling. |
| G3 · `40c56d9` | Added the opt-in request timer. DSC_0907 fell back to frame pacing, while DSC_0908 sustained native 119.88p. |
| G4 · `d98e885` | Improved timer recovery. DSC_0909 held 120 Hz after startup but fast turns plateaued near ±66°/s. |
| G5 · `2131af0` | Added a separate optional E file with estimated turns. The DSC_0909 comparison used an offline replay. |
| G6 · `efd2e4b` | The independent sensor responded on DSC_0910. Direct polling stopped after 44 readings. |
| G7 · `389fa83` | Buffered sampling delivered 4,870 independent readings at 120.000 Hz on DSC_0911. Native X was about −22.5°/s in quiet windows. |
| G8 · `6d16397` | Calibrated all axes in the writer using DSC_0911 from 10.5 to 24 s. The offline replay of DSC_0911 is distinct from the two physical G8 recordings above. |

## Recheck the evidence

The measurement record contains hashes of the original sidecars and videos. The videos and camera logs are private. With the original six text sidecars for DSC_0912 and DSC_0913 available in one folder, run the following from the repository root. The check reads the sidecars without a camera, a video file or a Gyroflow installation.

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install numpy
python -B tests/gyro_0476_camera.py /path/to/original-sidecars
```

The script verifies SHA-256, timing, the original-to-calibrated count conversion and comparisons against Body VR. The video tracking and Gyroflow metadata results are archived observations. To assess a new clip, follow the [checker and Gyroflow steps](../README.md#check-an-existing-recording).

A future drift test can use a 60-second motionless tripod take with Sport VR on, then repeat after warmup and a power cycle. Measure stationary means and integrated rotation, excluding button presses. Include a deliberate slow pan in a separate take to make sure a proposed bias correction preserves slow motion.
