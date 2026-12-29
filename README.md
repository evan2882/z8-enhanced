# Z8 Enhanced

Nikon Z8 source for **8.3K Open Gate 50p** and **250 Hz independent gyro logging**. The 04.99.g9 camera test recorded 945 distinct RAW pictures over 18.90 seconds. Gyroflow imported all 5,027 readings from the independent track, which averaged 248.709 Hz. [Camera test report](docs/camera-g9.md) · [Measurements](docs/camera-g9.json)

| Feature | Source |
| --- | --- |
| 8.3K Open Gate 50p | [Driver 7 sensor setup, timing, correction, menu and Stop](firmware/open_gate) |
| G9 gyro | [Camera IMU reader, FIFO averaging, linker and sidecar writer](firmware/gyro) |
| Verification | [Local LLVM build and feature checks](firmware/README.md) |

## ⚠️ Experimental and not thoroughly tested. Use with extreme caution.

> [!WARNING]
> **Do not rely on these builds for paid, critical, or unrepeatable shoots.** Camera testing covered two short 23.976 fps G8 clips and one 18.90-second 50p G9 clip. Long takes, other camera bodies, firmware versions, and recording modes remain unverified. Passing the desktop tests gives no assurance of reliable camera operation.
>
> **Experimental camera firmware can stop recording, corrupt footage, or leave the camera unable to start.** Downgrade and recovery are unverified. If you already use an experimental build, back up your footage, use a spare card, and play back short test recordings before relying on it.
>
> **Check the footage and gyro data separately.** A passing sidecar check confirms the log structure and timing checks only. Review the video for recording errors and preview stabilization in Gyroflow before relying on the result.

## G8 reference

G8 recorded a separate 120 Hz gyro stream alongside N-RAW on one Nikon Z8 with Sport VR enabled. Its portable writer and host tests are available under [src](src) and [tests](tests).

| On-camera result | DSC_0912 | DSC_0913 |
| --- | ---: | ---: |
| Independent gyro mean rate | 120.000 Hz | 119.999 Hz |
| Longest sample interval | 9.261 ms | 9.261 ms |
| Samples imported in Gyroflow 1.6.3 | 2,075 | 3,520 |
| Highest measured rotation on any axis | 118.18°/s | 120.88°/s |
| Median absolute X difference against Body VR, native → calibrated | 22.53 → 0.10°/s | 23.04 → 0.53°/s |

Both recordings used 4128 × 2752 N-RAW at 23.976 fps, the NIKKOR Z 26mm f/2.8 lens, Sport VR on, and Electronic VR off. The test report identifies the firmware and profile by checksum and gives the per-axis results. [Camera test report](docs/camera-g8.md) · [Machine-readable measurements](docs/camera-g8.json)

## Check an existing recording

Use Python 3.10 or newer. Keep the NEV and its sidecars in one directory with their original names. A marked G8 take with independent gyro should have files named like these.

| File | Contents |
| --- | --- |
| `DSC_1234.NEV` | N-RAW source |
| `DSC_1234R.GCSV` | Calibrated independent gyro in Gyroflow format |
| `DSC_1234.GCSV` | Separate Body VR stream, which can flatten near ±66°/s |
| `DSC_1234.GYR` | Recording and logger diagnostics |
| `DSC_1234.MP4` | Matching proxy, when available |

```sh
python3 check_take.py /path/to/DSC_1234.NEV
```

For independent capture, check for `structure_ok`, calibration `z8_0911_v1`, and the independent cadence in the JSON output. G8 (`04.76.g8`) targets 120 Hz. G9 (`04.99.g9`) targets 250 Hz from its FIFO and flags the 120 Hz direct-read fallback for review. The checker returns 0 for a structural pass, 1 when the results need review, and 2 for invalid input or a read failure. It checks sidecar contents and the NEV size. Review the footage separately for damaged frames. A leftover `.GCT` or a stale sidecar from a reused filename can make a take unsuitable for stabilization.

### Open the log in Gyroflow

1. Open the matching video or a frame- and time-matched transcode. Use a lens profile that matches the lens, crop and aspect ratio of the actual input.
2. In **Motion data**, open the matching `R.GCSV`. Keep its embedded `xYz` orientation. When reproducing the test, leave manual axis flips and extra bias correction off.
3. Synchronize each clip separately and preview motion through several turns. GCSV time comes from recording-file open, with the first imported gyro reading treated as time zero. The optical offsets listed in the test report apply only to those two clips. [Gyroflow synchronization guide](https://docs.gyroflow.xyz/app/getting-started/basic-usage/synchronization)

## Run the portable writer tests

Run these commands from the repository root with a C11 compiler and POSIX threads. The tests use in-memory files and simulated motions.

```sh
mkdir -p build
cc -std=c11 -O2 -Wall -Wextra -Werror -Isrc \
  src/gyro.c tests/gyro_0476_host.c -o build/gyro-host
./build/gyro-host
cc -std=c11 -O2 -Wall -Wextra -Werror -Isrc -pthread \
  src/gyro.c tests/gyro_0476_threads.c -o build/gyro-threads
./build/gyro-threads
```

The G9 writer patch builds against the same host tests. [G9 test instructions](docs/camera-g9.md#run-the-g9-writer-tests)

Recompute the G8 comparison with Python, NumPy and the original six sidecars. [G8 reproduction instructions](docs/camera-g8.md#recheck-the-evidence)

## Scope and risk

- The tests cover one body, one lens, two short N-RAW takes, and one frame rate. Timing and recording stability on other hardware, firmware versions and modes are open. The FIFO timestamps are estimated and the test did not measure absolute clock accuracy.
- The fixed bias and axis fit is specific to the tested body. The ~0.53°/s difference in DSC_0913 is between two sensors during motion. Stationary bias, temperature dependence and final stabilization with IBIS still need separate tests. The gyro file describes body motion and lacks the sensor shift applied by IBIS.
- Experimental firmware can interrupt recording, corrupt footage or leave the camera unable to start. A failed update may need service. A card marker acts after startup, and downgrade and recovery paths are unverified. For supported camera updates and their precautions, use Nikon’s documentation. [Nikon Z8 Download Center](https://downloadcenter.nikonimglib.com/en/products/616/Z_8.html)

Independent project. Nikon does not endorse or support G8. See the [upstream credits and modification notice](NOTICE.md) and [GPL-3.0 license text](LICENSE).
