# ROG Harpe Mac

A native macOS command-line utility for the **ROG Harpe Ace Aim Lab Edition** paired to a **ROG OMNI Receiver** (USB ID 0b05:1ace). It uses macOS IOKit, runs on demand, and saves changes to the mouse's active onboard profile.

An owner used `v0.1.0-alpha.1` to set the four DPI stages of a Harpe Ace Aim Lab Edition to 1600, 2400, 3200 and 4800. After switching the mouse to wired mode and back to 2.4 GHz, `status` read back all four values in onboard profile 1 via the OMNI receiver. It also reported an active Booster and an 8000 Hz configured rate. GitHub Actions builds the universal binary and checks its argument handling. Polling-rate writes still need hardware testing.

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

Connect the receiver and wake the mouse before running `status`. If macOS reports IOKit error `0xe00002e2`, allow your terminal app under **System Settings → Privacy & Security → Input Monitoring**, then quit and reopen the terminal.

## Commands

| Command | Effect |
| --- | --- |
| ./rog-harpe-mac status | Read the active onboard profile, current DPI stage, four DPI values, Booster state, and configured polling rate. |
| ./rog-harpe-mac dpi 4 4800 | Set DPI stage 4 to 4800 and keep that stage's RGB color. |
| ./rog-harpe-mac stage 4 | Make stage 4 active. |
| ./rog-harpe-mac rate 1000 | Set the configured polling rate to 1000 Hz. |
| ./rog-harpe-mac rate 8000 | Set the configured polling rate to 8000 Hz when the Booster is active. |

DPI values range from 100 to 36000 in steps of 50. Base polling rates are 125, 250, 500 and 1000 Hz. The Booster adds 2000, 4000 and 8000 Hz. Status reports the configured rate from the device. Actual USB report timing requires a separate measurement.

The utility checks the receiver's paired-device list for the Harpe Ace before reading mouse settings. When a value changes, it checks the new settings, asks the mouse to save the active onboard profile, waits for the save acknowledgment, and checks the settings again. To verify persistence, turn the mouse off and back on, then run `status` in the same onboard profile.

## Build from source

~~~sh
clang -std=c17 -O2 -Wall -Wextra rog-harpe-mac.c \
  -framework IOKit -framework CoreFoundation -o rog-harpe-mac
./rog-harpe-mac --help
~~~

A push to main builds and tests the CLI. When VERSION names a new version, the workflow publishes the binary archive and its SHA256 checksum to a release for that commit.

Protocol references are the [G-Helper mouse implementation](https://github.com/seerge/g-helper/blob/main/app/Peripherals/Mouse/AsusMouse.cs) and the [RIGStats protocol notes](https://github.com/dvalfrid/rigstats/blob/main/docs/control-architecture.md#peripherals-battery-and-settings-research-290292).

ASUS and ROG are trademarks of ASUSTeK Computer Inc. This is a community project.
