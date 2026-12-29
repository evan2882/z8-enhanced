# Nikon Z8 8.3K Open Gate and gyro source

The Open Gate source is shared by 04.98.p0 and 04.99.g9. 04.98.p0 recorded 1,812 distinct frames at 50p in a 36.24-second camera test. 04.99.g9 recorded 945 distinct frames at 50p in 18.90 seconds with the independent gyro averaging 248.709 Hz. [G9 camera evidence](../docs/camera-g9.md)

## Video

Driver 7 uses a full-height 5520-row input and produces 8268 × 5512 N-RAW at 50 fps. The recording mode and sensor table changes are in [driver7.py](open_gate/driver7.py) and [driver7.S](open_gate/driver7.S). The frame pacing guards are in [timing.S](open_gate/timing.S). The correction code derives the full-height correction from the caller’s local sensor resource and verifies the translated map. The menu code preserves the 3:2 flag, and the descriptor selection compares the source address across the camera’s cache-address conversion. Stop checks apply to the active Driver 7 take. [Correction](open_gate/correction.py) · [Menu](open_gate/menu.py) · [Descriptor selection](open_gate/window.S) · [Stop and preview return](open_gate/return.S)

## Gyro

The camera port checks the posture IMU and uses its idle FIFO when available. It sums groups of four adjacent nominal 1 kHz packets and publishes the midpoint to the independent queue. The writer applies the G8 calibration and writes a nominal 250 Hz `R.GCSV` from bounded buffers. The separate Body VR reference targets 120 Hz. `GYRO120.ON` enables marked logging and `GYRORAW.ON` enables the independent stream. G9 uses the former startup observer’s code reservation for gyro logging. [Camera port](gyro/port.c) · [Sidecar writer](gyro/gyro.c) · [Linker placement](gyro/link.py) · [Gyro markers](gyro)

## Verify the source

Use Python 3.10 or newer and LLVM 21.1.8 with Clang, LLD, llvm-nm and llvm-objcopy in the same tools directory. From the repository root, assemble the recording code and compile the G9 gyro source. The gyro link is checked against the SHA-256 of the 20,400-byte payload from the camera-tested build.

```sh
python3 -m firmware.verify --llvm-bin /path/to/llvm/bin
```

With your own matching inputs, verify the video tables and the combined feature placement in memory. The base is the restored 04.76.p0 plain MAIN with SHA-256 `e6240e016c5a87c45beefd85c7989bd50512f82cccb96a056ebcfef8e0273bb5`. The second input is the `SZ_Info.bin` adjustment resource. This verifier prints diagnostics and hashes. Its output describes an in-memory check, separate from the camera installer.

```sh
python3 -m firmware.verify --llvm-bin /path/to/llvm/bin \
  --main /path/to/04.76.p0/main.main \
  --sensor-table /path/to/SZ_Info.bin
```

The root checker verifies sidecars from both G8 and G9. The host tests can also compile directly against the portable C in [firmware/gyro](gyro). [Sidecar and host test instructions](../docs/camera-g9.md)
