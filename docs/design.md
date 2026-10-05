# PocketPal design

A pocket pet with minigames. The pet reacts to touch, motion, sound and time. Its look comes
from animation packs that are drawn by hand and managed from a PC over Wi-Fi. Firmware updates
go over USB only.

## Hardware

Waveshare ESP32-S3-Touch-AMOLED-1.75, variant without case and GPS.

| Part | Chip | Notes |
|---|---|---|
| MCU | ESP32-S3R8 | 2x LX7 at 240 MHz, Wi-Fi 4, BLE 5 |
| PSRAM | in the MCU package | 8 MB, not expandable |
| Flash | external | 16 MB |
| Display | CO5300 | 1.75 inch round AMOLED, 466x466, QSPI. Brightness by panel command, no backlight pin |
| Touch | CST9217 | I2C 0x5A, INT GPIO11, RST GPIO40 |
| IMU | QMI8658 | I2C 0x6B, accelerometer and gyro, INT2 on GPIO21 |
| RTC | PCF85063 | I2C 0x51, keeps time while the board is off |
| PMU | AXP2101 | I2C 0x34, battery and charging |
| IO expander | TCA9554 | I2C 0x20, power button state, RTC, PMU and IMU interrupts |
| Speaker | ES8311 codec, NS4150B amp | I2C 0x18, amp enable GPIO46 |
| Microphones | ES7210 | I2C 0x40, two front mics |
| microSD | | 1-bit SDMMC on GPIO1, 2, 3 |

All I2C devices share one bus (SCL GPIO14, SDA GPIO15). The full pinout lives in the Waveshare
board support package (BSP), which we use instead of writing our own drivers.

## Architecture

```
core/          portable C: pet logic, runner, animation player, pack loader, screens (LVGL 9)
firmware/      ESP-IDF app: board bring-up, storage, Wi-Fi sync, HTTP API, USB setup
sim/           Windows simulator: core/ in a 466x466 SDL window
tools/studio/  PC tool (Python): import art, validate, preview, compile, upload
packs/         source packs, including the built-in default pack
docs/
```

- `core/` never includes ESP-IDF or SDL headers. It reaches the platform through a small HAL:
  time, input events, storage, sensors, audio, settings.
- `firmware/` and `sim/` each implement that HAL. Everything else is shared.
- Both pin the same LVGL 9 version, so the simulator shows what the board will show.
- C11 for core, firmware and simulator. Python 3 for the PC tool.

Toolchain: ESP-IDF 6.0.3 with the `waveshare/esp32_s3_touch_amoled_1_75` BSP 3.0.1 and LVGL 9.6.0.
Simulator: MSYS2 UCRT64 gcc, SDL2, CMake, Ninja.

## Pet

The pet has three needs: hunger, energy and mood. Each drifts over time. The RTC keeps time
while the board is off, so on wake the pet catches up on the time that passed.

The logic decides which state the pet is in. The pack decides how that state looks and how the
pet moves between states. States map one to one onto the home slots in
[pack-format.md](pack-format.md).

| Input | Source | Reaction |
|---|---|---|
| Tap | touch | poked |
| Stroke | touch | petted, mood up |
| Long press | touch | menu |
| Shake | IMU | wakes up, dizzy |
| Loud sound | microphones | startled |
| Night | RTC | gets tired, sleeps |
| Charging | PMU | eats or sleeps |

The pet state is saved to NVS regularly and before sleep.

## Runner

An auto-runner in a horizontal band through the middle of the circle. Full-screen redraws over
QSPI top out around 40 fps, and a band keeps the game smooth while suiting the round screen.

- Tap to jump, swipe right to dash.
- Speed ramps up. The character switches from walk to run past a speed threshold.
- Playing raises mood and costs energy.

## Art styles

Both styles are supported, chosen per pack:

- Pixel art: drawn small and scaled up on the device by an integer factor with nearest
  neighbor filtering. A full pack is around 1 MB.
- Smooth art: drawn at final size (scale 1), or larger and scaled down by the PC tool. A pet
  up to 240 px tall costs about 169 KB per frame, so a full pack is 10 to 20 MB.

The PC tool trims transparent borders from every frame and can compress frames with LZ4.

## Memory and loading

The animation cache gets a fixed share of the 8 MB PSRAM. Display buffers, LVGL and Wi-Fi need
the rest. The default budget is 4 MB and gets tuned once real numbers exist.

Two choices decide how a pack uses that budget:

- keep: `all` loads the whole pack when it is activated. `on_demand` caches animations as they
  are needed.
- form: `decoded` stores frames ready to draw, with no CPU cost per frame but the most RAM.
  `compressed` stores frames LZ4 compressed and decodes each one into a scratch buffer when it
  is shown. That costs roughly 5 to 15 ms per large frame (to be measured).

`auto` is the default and picks the first option that fits:

1. all, decoded
2. all, compressed
3. on_demand, compressed

How on_demand works:

- Resident animations always stay loaded: idle and the animations its random picks use.
- Animations belong to groups. Starting the runner loads the whole runner group before the
  first frame, so a jump never waits on the card.
- On a state change, the current animation keeps playing until the new one is loaded.
- When an animation starts, its next, via and fallback targets are queued for prefetch. The
  logic can also hint at likely states, for example prefetching eat when the pet is hungry.
- Eviction is least recently used. Resident and playing animations are never evicted.

The pack can suggest a mode with its `load` field, and a device setting overrides it. The PC
tool reports a pack's RAM needs in every mode before uploading.

Status: M1 implements `all, decoded` only. The smooth placeholder pack needs 9.1 MB that way, so
the other modes have to land before smooth packs can run on the board.

## Storage

Partition table for the 16 MB flash:

| Partition | Size | Content |
|---|---|---|
| nvs | 24 KB | settings, Wi-Fi credentials, pairing token, pet save |
| phy_init | 4 KB | RF calibration |
| factory | 4 MB | firmware |
| assets | about 11.9 MB | LittleFS with the built-in default pack |

There are no OTA partitions because firmware updates go over USB. Adding OTA later means a new
partition table, flashed over USB.

User packs live on the microSD card (FAT32, 4 to 32 GB recommended) under `/sdcard/packs/`.
Without a card only the built-in pack is available.

Packs are stored compiled: one manifest plus one binary file per animation or image. A few large
files read much faster on FAT than many small ones.

## Sync

- The pet joins the home Wi-Fi. Wi-Fi is off except in sync mode, to save battery.
- First setup: the PC tool sends the Wi-Fi name and password over USB serial. The pet stores
  them in NVS.
- Discovery: mDNS name `pocketpal.local`, service `_pocketpal._tcp`.
- Pairing: on first contact the pet shows a 4-digit code. The tool sends it and gets a token,
  which every later request carries.
- Fallback: if the home network is not in range, the pet opens a hotspot `PocketPal-XXXX` and
  shows the password on screen.

HTTP API v1, JSON bodies:

| Method | Path | Purpose |
|---|---|---|
| GET | /api/info | firmware version, free space, active packs, RAM budget |
| POST | /api/pair | trade the code for a token |
| GET | /api/packs | list installed packs |
| PUT | /api/packs/{id}/files/{path} | upload one file into staging |
| POST | /api/packs/{id}/commit | verify the staged pack and swap it in |
| DELETE | /api/packs/{id} | remove a pack |
| PUT | /api/active | choose character, home scene and runner scene |
| GET, PUT | /api/settings | RAM budget, load mode |

Uploads land in staging and only a commit replaces the live pack, so a dropped connection never
leaves half a pack behind.

## PC tool (Pal Studio)

Python desktop app. It starts as a CLI and gets a PySide6 GUI once the CLI works.

- Import a folder of PNGs per animation. Krita, Aseprite or any tool that exports PNG frames
  works. Aseprite JSON sheets can come later.
- Edit `pack.json` through the GUI, or by hand in VS Code with the JSON Schema.
- Validate with clear errors that name the field.
- Preview animations and transitions with the round mask at real on-screen size.
- Compile: resize, trim, convert to RGB565 with alpha, compress, write the manifest.
- Report storage and RAM needs per load mode.
- Deploy to the simulator folder, or upload to the pet over Wi-Fi.
- Setup: send Wi-Fi credentials over USB, pair.

## Simulator

- A round 466x466 window with the circle mask.
- The mouse acts as touch. Keys: S shake, N loud noise, C toggle charging, F fast-forward time.
- Storage is a local folder that mirrors the SD card layout.
- Later it serves the same HTTP API on localhost, so the upload path can be tested without the
  board. Until then the tool copies packs straight into its folder.

## Milestones

Before the board arrives:

1. M0 Toolchain and skeleton. The simulator opens a round window with a placeholder animation,
   and the firmware compiles.
2. M1 Pack format: tool import, validate, compile and deploy. Loader and player in the simulator.
   A placeholder default pack that fills every slot.
3. M2 Pet logic, home screen, scenes, and the remaining RAM modes from Memory and loading.
4. M3 Runner.

After it arrives:

5. M4 Bring-up: flash, display, touch, brightness, IMU, battery, microSD.
6. M5 Sync: Wi-Fi setup, pairing, HTTP API, upload from the tool.
7. M6 Polish: sleep and power saving, sound.

## Open questions

- Can the pet die, or only get sad or sick?
- How does feeding work? Food items, a menu?
- Runner obstacles and collectibles: built-in shapes, or part of scene packs?
- Growth stages (baby, adult) inside one character pack?
- Sounds in packs?
- Should sync mode turn on automatically while charging?

## References

- [Waveshare wiki](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.75)
- [Hardware reference with full pinout](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75/blob/main/HARDWARE_REFERENCE.md)
- [BSP on the ESP Component Registry](https://components.espressif.com/components/waveshare/esp32_s3_touch_amoled_1_75)
- [BSP source](https://github.com/waveshareteam/Waveshare-ESP32-components)
