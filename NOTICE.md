# License and upstream credits

The source in this repository is licensed under GPL-3.0-only. Preserve the existing copyright and attribution notices and the license text. This project is independent of Nikon. [License text](LICENSE)

## Source provenance

This publication contains the host-testable GCSV writer and checker from the local `gyro/0476-nraw-gcsv` branch of YCX81’s z8-extended, plus derived test notes. Upstream copyright © 2026 YCX81. The local branch started at upstream commit `655781a8528cde2be16ee8b438444090326c40b3`. The G8 writer was recorded privately at `6d16397a5a5d5f028a8a1e08dd688560d94f729b`. The latter hash identifies the tested source and is a local reference. [z8-extended baseline](https://github.com/YCX81/z8-extended/commit/655781a8528cde2be16ee8b438444090326c40b3) · [Upstream notices](https://github.com/YCX81/z8-extended/blob/655781a8528cde2be16ee8b438444090326c40b3/NOTICE.md)

Publication changes, 29 December 2026. The portable writer, header, host tests and log checker retain their source. The camera comparison script was adapted to the standalone file layout. The validation notes were edited for public use. The camera firmware, camera-specific port and private recording files are excluded.

G9 publication, 29 December 2026. The portable writer and header changes are derived from the local 04.99.g9 build. The checker adds support for its 250 Hz FIFO sidecar. The G9 report records the camera measurements and the Gyroflow comparison settings. [Portable writer patch](src/gyro-g9.patch) · [G9 report](docs/camera-g9.md)

## Firmware provenance and validation tools

| Project | Role |
| --- | --- |
| [XinmiaoZhao/NikonFirmwarePatch v0.5.2](https://github.com/XinmiaoZhao/NikonFirmwarePatch/releases/tag/v0.5.2) | The existing firmware used for camera testing inherited video-format changes from this release (`b01d1a6ab7c4db0db5419e74cc57f4c0366f84cf`) through the restored 04.76.p0 baseline. No NikonFirmwarePatch code is distributed here. |
| [WonderLantern/z8-qemu at d50b07d](https://github.com/WonderLantern/z8-qemu/commit/d50b07dbaeebae45b2cff936e5bfcd85251ac1fd) and [QEMU 11.1.1](https://github.com/qemu/qemu/tree/v11.1.1) | Earlier G1 emulator runs used this WonderLantern revision. These results covered simulated card writes and partial recording behavior. |
| [YCX81/z8-qemu](https://github.com/YCX81/z8-qemu) | z8-extended lists this companion repository. The pinned emulator revision for the G1 runs is credited to WonderLantern above. |
| [Unicorn 2.1.4](https://github.com/unicorn-engine/unicorn/releases/tag/2.1.4) | Earlier ARM writer and timing replays used Unicorn with simulated peripherals. The C host tests here use an in-memory harness. |
| [Gyroflow 1.6.3](https://github.com/gyroflow/gyroflow/releases/tag/v1.6.3) and [AdrianEddy/telemetry-parser](https://github.com/AdrianEddy/telemetry-parser/blob/8b3a55035119cee6b805a2d6a2978e509c03454b/src/gyroflow/gcsv.rs) | Gyroflow was the application used to verify GCSV imports. The pinned parser is a reference for GCSV axis conventions, scale and timestamp handling. |
| [TDK InvenSense ICM-42605](https://www.invensense.tdk.com/en-us/products/icm-42605) | Sensor and FIFO format reference. See document DS-000292 rev. 1.7 in the product resources. |

These linked projects supply provenance or validation context. The host tests require a C compiler and POSIX threads, the log checker uses Python’s standard library, and the optional sidecar comparison uses NumPy.
