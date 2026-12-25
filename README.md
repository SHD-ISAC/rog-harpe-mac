# ROG Harpe Mac

A native macOS command-line utility for the **ROG Harpe Ace Aim Lab Edition** connected either via the **ROG OMNI Receiver** (`0b05:1ace`, paired mouse PID `0x1a94`) or **wired USB** (`0b05:1a92`). It uses macOS IOKit, runs on demand, verifies readback on every write, and saves changes to the mouse's active onboard profile unless `--no-save` is passed.

An owner used `v0.1.0-alpha.1` to set the four DPI stages of a Harpe Ace Aim Lab Edition to 1600, 2400, 3200 and 4800. After switching the mouse to wired mode and back to 2.4 GHz, `status` read back all four values in onboard profile 1 via the OMNI receiver. It also reported an active Booster and an 8000 Hz configured rate. In `v0.2.0` hardware testing over OMNI (`0b05:1ace`), full `status --raw` (including `Debounce`, `Acceleration`, and `Deceleration`), `profile set 1`, `rgb static 00FF00 --no-save`, and switching back to `rgb cycle --brightness 50 --no-save` with default `zone=all` (`0x03`) were all confirmed working. Wired mode, polling-rate writes, power/LOD/angle/debounce/accel writes still need hardware verification on macOS.

In a later test, the owner used the DPI control in Bluetooth mode and then returned to 2.4 GHz. The next `status` read the factory stages of 400, 800, 1600 and 3200 DPI. The owner restored the custom stages through the CLI and has been unable to reproduce the symptom since. If it recurs, capture the full `status` output, including `Onboard profile`, before reapplying settings.

## Download and try

Use the macOS universal archive and SHA256SUMS from [Releases](https://github.com/SHD-ISAC/rog-harpe-mac/releases). The binary targets macOS 13 or newer and contains Apple silicon and Intel slices.

~~~sh
shasum -a 256 -c SHA256SUMS
tar -xzf rog-harpe-mac-macos-universal.tar.gz
cd rog-harpe-mac
./rog-harpe-mac status
~~~

The initial pre-release uses an ad hoc signature. If Gatekeeper blocks the verified download, use **Open Anyway** for `rog-harpe-mac` under **System Settings → Privacy & Security → Security**, then try `status` again. [Apple's instructions](https://support.apple.com/en-us/102445)

Connect the receiver (or USB cable) and wake the mouse before running `status`. If macOS reports IOKit error `0xe00002e2`, allow your terminal app under **System Settings → Privacy & Security → Input Monitoring**, then quit and reopen the terminal.

## Global options

| Option | Effect |
| --- | --- |
| `--mode <auto\|omni\|wired>` | Choose connection mode (default: `auto`, preferring wired USB `0b05:1a92` if both are attached). |
| `--no-save` | Apply write commands to live mouse memory only; skip onboard flash commit (`50 03`). |
| `--raw` | Print raw 64-byte hex HID reports on `status`, `rgb status`, and `rgb` write commands (`TX`/`RX`). |

## Commands

### Status

| Command | Effect |
| --- | --- |
| `./rog-harpe-mac [status] [--raw]` | Read connection mode, battery/charging state, auto power off, low-battery warning, onboard profile, active DPI stage, four DPI values and RGB colors, Booster state (OMNI), polling rate, angle snapping/adjustment, lift-off distance, debounce time, acceleration/deceleration (when supported), and Scrollwheel RGB settings. |

When an optional query returns `FF AA` or is unavailable in the current connection mode, `status` reports it as `unsupported or unavailable` instead of failing the whole read.

### RGB lighting (zone: `scrollwheel`)

| Command | Effect |
| --- | --- |
| `./rog-harpe-mac rgb status [--raw]` | Read Scrollwheel RGB mode, color, brightness, speed, random color, and direction (with optional raw hex dump). |
| `./rog-harpe-mac rgb cycle [opts]` | Set `ColorCycle` mode (color defaults to `000000`). |
| `./rog-harpe-mac rgb static <RRGGBB> [opts]` | Set `Static` mode with hex color (`#` prefix optional). |
| `./rog-harpe-mac rgb breathing <RRGGBB> [opts]` | Set `Breathing` mode with hex color. |
| `./rog-harpe-mac rgb reactive <RRGGBB> [opts]` | Set `React` mode with hex color (`react` alias also accepted). |
| `./rog-harpe-mac rgb battery [opts]` | Set `BatteryState` mode. |
| `./rog-harpe-mac rgb off [--brightness 0-100] [--zone <all\|scrollwheel\|logo>] [--no-save] [--raw]` | Turn Scrollwheel LED off (`0xF0`). |
| `./rog-harpe-mac rgb set <mode> [RRGGBB] [opts]` | Generic RGB setter (omitting `RRGGBB` keeps the current color for color modes; omitting `--brightness` keeps current brightness). |

RGB options: `--brightness <0-100>`, `--speed <slow|medium|fast>`, `--direction <clockwise|counterclockwise|cw|ccw>`, `--random <on|off>`, `--zone <all|scrollwheel|logo>` (default: `all` / `0x03`, matching G-Helper and OpenRGB), `--no-save`, `--raw`.

RGB write commands always send `51 28` even when `12 03 00` already reports the same mode and brightness, so an animation stuck in a prior state can be re-triggered. Over OMNI (`0b05:1ace`), using `zone=all` (`0x03`) was confirmed on hardware to switch live between `Static` and `ColorCycle` even with `--no-save`.

Per `seerge/g-helper`'s `AsusMouse.cs` implementation for Harpe Ace Aim Lab Edition, the speed (`0x09`/`0x07`/`0x05`), direction (`0x00`/`0x01`), and random-color (`0x00`/`0x01`) bytes are only sent as non-zero for modes that declare support; for modes such as `ColorCycle`, `Static`, `Breathing`, `React`, `BatteryState`, and `Off`, the utility writes `0x00` for those bytes and prints a note if you explicitly pass them.

### Profile & DPI

| Command | Effect |
| --- | --- |
| `./rog-harpe-mac profile set <1-5> [--no-save]` | Switch active onboard profile (wire encodes `0..4`). |
| `./rog-harpe-mac dpi <1-4> <DPI> [--color RRGGBB] [--no-save]` | Set one DPI stage (50–36000 in steps of 50). Preserves existing stage RGB color if `--color` is omitted. |
| `./rog-harpe-mac dpi set <1-4> <DPI> [--color RRGGBB] [--no-save]` | Alias of `dpi STAGE DPI`. |
| `./rog-harpe-mac dpi active <1-4> [--no-save]` | Activate one DPI stage (1–4). |
| `./rog-harpe-mac stage <1-4> [--no-save]` | Legacy alias of `dpi active STAGE`. |

### Power

| Command | Effect |
| --- | --- |
| `./rog-harpe-mac power sleep <1\|2\|3\|5\|10\|never> [--no-save]` | Set auto power-off timeout (Read-Modify-Write preserves low-battery warning). |
| `./rog-harpe-mac power low-battery <0\|10\|20\|30\|40\|50> [--no-save]` | Set low-battery warning threshold (Read-Modify-Write preserves auto power-off). |

### Sensor & performance

| Command | Effect |
| --- | --- |
| `./rog-harpe-mac rate <125\|250\|500\|1000\|2000\|4000\|8000> [--no-save]` | Set polling rate. Rates above `1000 Hz` require an active ROG Polling Rate Booster on OMNI; wired USB mode caps at `1000 Hz`. |
| `./rog-harpe-mac angle snapping <on\|off> [--no-save]` | Toggle angle snapping. |
| `./rog-harpe-mac angle adjust <-30..30> [--no-save]` | Set angle tuning in degrees (signed 16-bit LE). |
| `./rog-harpe-mac lod <low\|high> [--no-save]` | Set lift-off distance. **Note:** per G-Helper, firmware command `51 35 FF 00 FF <lod>` also resets surface calibration to default. |
| `./rog-harpe-mac debounce <12\|16\|20\|24\|28\|32> [--no-save]` | Set button debounce time in ms (standard Harpe Ace range in G-Helper; prints a wired-mode hint if OMNI returns `FF AA`). |
| `./rog-harpe-mac accel <0-9> [--no-save]` | Set acceleration level (prints a wired-mode hint if unsupported over OMNI). |
| `./rog-harpe-mac decel <0-9> [--no-save]` | Set deceleration level (prints a wired-mode hint if unsupported over OMNI). |

## Examples

~~~sh
# Read full mouse state with raw HID packets
./rog-harpe-mac status --raw

# Read Scrollwheel RGB only
./rog-harpe-mac rgb status --raw

# Preview restoring ColorCycle / 50% / Medium / Clockwise without writing flash
./rog-harpe-mac rgb cycle --brightness 50 --speed medium --direction cw --no-save

# Persist RGB once confirmed
./rog-harpe-mac rgb cycle --brightness 50 --speed medium --direction cw

# Set DPI stage 4 to 3200 with orange indicator (#FF8000)
./rog-harpe-mac dpi set 4 3200 --color FF8000

# Set auto sleep to 3 min while keeping existing low-battery warning
./rog-harpe-mac power sleep 3

# Set wired-only/advanced tuning over USB cable
./rog-harpe-mac --mode wired debounce 12
./rog-harpe-mac --mode wired accel 0
./rog-harpe-mac --mode wired decel 0
~~~

## Safety & persistence

In OMNI mode, the utility checks the receiver's paired-device list (`01 A0 00`) for the Harpe Ace (`0x1a94` on mouse channel `0x03`) before querying settings. Combined registers (`12 07` power and `12 03` RGB) and DPI colors (`12 04 03`) always use Read-Modify-Write so unmodified fields are preserved. After every write, the utility reads back the live value; unless `--no-save` is passed, it commits to onboard flash (`50 03`), waits for the acknowledgment, and reads back again.

## Build from source & test

~~~sh
# Build macOS executable
clang -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror \
  rog-harpe-mac.c harpe_protocol.c \
  -framework IOKit -framework CoreFoundation -o rog-harpe-mac
./rog-harpe-mac --help

# Build and run unit tests (works on both macOS and Linux)
cc -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror \
  harpe_protocol.c tests/test_protocol.c -o test_protocol
./test_protocol
~~~

A push to `main` builds and tests the CLI. When `VERSION` names a new version, the workflow publishes the binary archive and its SHA256 checksum to a release for that commit.

Protocol references are the [G-Helper mouse implementation](https://github.com/seerge/g-helper/blob/main/app/Peripherals/Mouse/AsusMouse.cs), the [Harpe Ace Aim Lab Edition model definition](https://github.com/seerge/g-helper/blob/main/app/Peripherals/Mouse/Models/HarpeAceAimLab.cs), and the [RIGStats protocol notes](https://github.com/dvalfrid/rigstats/blob/main/docs/control-architecture.md#peripherals-battery-and-settings-research-290292).

ASUS and ROG are trademarks of ASUSTeK Computer Inc. This is a community project.
