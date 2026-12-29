# Nikon Z8 G9 · 8.3K Open Gate 50p and 250 Hz gyro

On 29 December 2026, a Nikon Z8 running 04.99.g9 recorded **945 distinct 8268 × 5512 N-RAW frames at 50 fps** over **18.90 seconds**. The corresponding independent gyro log averaged **248.709 Hz**. The camera used a NIKKOR Z 26mm f/2.8 lens and in-camera VR. [Measurements](camera-g9.json)

| Measurement | DSC_0944 |
| --- | ---: |
| Independent motion readings | 5,027 |
| Independent gyro intervals | 3.880–4.120 ms |
| Body VR rate after warmup | 120.000 Hz |
| FIFO packets processed | 20,109 |
| Logged overflows and file errors | 0 |
| NEV and MP4 writer reason and status | 0 and 0 |
| Motion readings imported into Gyroflow 1.6.3 | 5,027 |

G9 averages each complete group of four consecutive readings from the nominal 1 kHz gyro FIFO. All four vectors contribute to the output at the estimated midpoint. In this take, 20,108 packets contributed and one was left outside a complete group. The portable writer applies the existing three-axis calibration to the sum and divides once to retain fractional input counts. Its 1,024-entry independent queue holds about 4.1 seconds at the target rate. The Body VR reference has its own queue. [Portable writer patch](../src/gyro-g9.patch)

The 04.99.g9 source release includes the camera port and the Open Gate recording path. [G9 gyro source](../firmware/gyro) · [Open Gate source](../firmware/open_gate) · [Verification](../firmware/README.md)

## Video and stabilization

The NEV and MP4 had continuous 50p timestamps. All 945 RAW frames decoded and had distinct picture hashes and sampled green-plane signatures. The earlier repeating row-pattern check and broad dark-frame check both passed. NEV audio covered the full 18.90 seconds. These results cover one short take on one camera.

Gyroflow imported the independent `R.GCSV` in its embedded orientation, `xYz`. The log uses NEV open as its time origin and Gyroflow rebases it to the first sample. The preview used an estimated lens model and a fixed 1.23× crop after fitting timing and motion strength by axis. On 898 common frame pairs, RMS short-term image motion was 7.21°/s in the camera proxy, 4.95°/s with the original gyro track and 3.37°/s with per-axis tuning. The tuned preview reduced this measure by 53.2%. The result depends on the scene, lens estimate and VR setting. [Preview settings and measurements](camera-g9.json)

## Inspect a G9 take

Run the checker on the NEV with the matching GCSV and GYR files in the same directory. The independent file should contain `requested_hz,250` and `clock,fifo_estimated_us`. The checker counts groups, checks cadence and reports a 120 Hz fallback for review.

```sh
python3 check_take.py /path/to/DSC_0944.NEV
```

## Run the G9 writer tests

Apply the patch to a temporary copy of the portable source. The existing host tests cover formatting, writer congestion and concurrent completion with simulated inputs. The published C and header changes match the two source files used in the camera build by SHA-256.

```sh
work=$(mktemp -d)
cp -R src "$work/src"
patch -p1 -d "$work" < src/gyro-g9.patch
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$work/src" \
  "$work/src/gyro.c" tests/gyro_0476_host.c -o "$work/gyro-host"
"$work/gyro-host"
cc -std=c11 -O2 -Wall -Wextra -Werror -pthread -I"$work/src" \
  "$work/src/gyro.c" tests/gyro_0476_threads.c -o "$work/gyro-threads"
"$work/gyro-threads"
```
