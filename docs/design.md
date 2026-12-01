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

The pet has three needs (core/src/pet.c), each from 0 to 100:

| Need | Awake, per hour | Asleep, per hour |
|---|---|---|
| hunger | +6 | +3 |
| energy | -5 | +15 |
| mood | -2, and another -4 while hungry or exhausted | unchanged |

- **Sleep:** the pet sleeps at night (22:00 to 07:00) and whenever its energy drops to 10. It
  wakes during the day once its energy is back to 60.
- **Waking it up:** a sleeping pet wakes up from any input except a stroke. That costs some mood,
  and it stays up for 15 minutes before it can fall asleep again.
- **Base state:** the state that fits the needs, in this order of priority: sleep, hungry
  (hunger 70 or more), tired (energy 25 or less), sad (mood 25 or less), otherwise idle.
- **The pet cannot die.** Neglect only makes it hungry, tired and sad. (This answers one of the
  open questions, and can be revisited.)
- **Catching up:** the clock keeps running while the board is off, and on start the pet catches
  up on the time that passed, in steps of an hour so nights count as nights. Gaps longer than a
  week count as a week.
- **Saving:** the pet is saved every minute and after menu actions (NVS on the board, a file in
  the simulator).

The logic decides which state the pet is in. The pack decides how that state looks and how the
pet moves between states. Inputs trigger reactions (see Reactions in
[pack-format.md](pack-format.md)), and each pack can remap them.

| Input | Source | Default |
|---|---|---|
| Tap, double tap, stroke on the pet | touch | poked, happy, petted |
| Tap off the pet | touch | strolls there (fixed) |
| Double tap off the pet | touch | zoom to 2x. At 2x any double tap zooms out (fixed) |
| Swipes | touch | none |
| Long press | touch | free, for example to carry the pet later |
| BOOT button | GPIO0 | short press: menu (fixed). Pressed twice: zoom (fixed). Held: none, packs can map it |
| PWR button | TCA9554 P4, high while pressed | short press: screen on and off (fixed). Held: board off in hardware |
| Shake | IMU, 4 jolts over 1 g within 0.8 s | dizzy |
| Tilt | IMU, sideways | steers in Sky Hop |
| Loud sound | microphones | startled |

### Menu

BOOT opens and closes the menu. Every level is a list made for the round screen (core/src/menu.c):
big items in one column, the current choice highlighted. A list that fits stands still in the
middle, a longer one becomes a wheel that snaps to the middle and fades toward the edges.
Tapping outside a list closes the menu, and every submenu ends in Back.

| Entry | Contains |
|---|---|
| Feed | Apple (hunger -20, mood +2), Sandwich (hunger -40, mood +3), Cake (hunger -15, mood +12). A pet with hunger 10 or less refuses, loses a little mood and looks sad |
| Play | Jump & Run, Sky Hop |
| Pets | every installed character pack by name |
| Scenes | None and every installed home scene by name |
| Zoom in, Zoom out | the same as a double tap off the pet |
| Sound | Louder and Quieter in steps of 10 (50% at first), Music on or off. Saved |

Dropdowns were the other option, but on a round screen they open small and close to the edge
where the circle cuts them off.

### Walking and zoom

- **Walking:** a tap off the pet makes it stroll there along the ground at 70 px per second with
  its `stroll` animation, mirrored when it heads the other way than `faces`. It stays within
  the part of the ground the circle shows, 50 px from the edge. Reactions stop it, and a
  sleeping pet stays put.
- **Wandering:** every 6 to 16 s an idle pet strolls somewhere new on its own. A pet with mood 60
  and energy 50 or more scampers there in three of ten trips, at 170 px per second with its
  `scamper` animation. A hungry or sad pet wanders less, a tired one not at all. A pack without
  stroll frames never wanders, since it would only glide.
- **Zoom:** two levels. 1x shows the whole scene. 2x doubles everything and the camera follows
  the pet, so the ground line stays where it is at 1x. Layers move with their `scroll` factor
  while the camera follows, so the sky stays still and the ground moves with the pet. The zoom
  is saved. Ways to zoom: a double tap, the menu's Zoom entry, or BOOT pressed twice.
- **How it is drawn:** core scales every pet up by the zoom itself, and pixel art pets also by
  their pack scale, so they stay crisp. At 1x scene images are scaled by LVGL, which cuts the
  last scaled pixel at the right edge, so repeated tiles overlap by that much. The decode buffers
  are sized for 2x, about 0.9 MB for the pixel placeholder pet and 1.4 MB for the smooth one.
- **Zoomed in, the scene is one still picture:** core paints all layers once into a picture
  twice as large (932 x 466, 0.85 MB) and LVGL only slides it with the camera. Layers then keep
  still: no parallax, drift or animated layers. Letting LVGL scale every layer on every refresh
  took 240 to 440 ms per refresh on the board, so taps got lost. Now it takes 20 to 100 ms.
- **Pinch zoom** would need a second finger, and the CST9217 driver reads only one touch point.

## Runner

Menu, Play, Jump & Run starts it (core/src/runner.c). The pet runs to the right through a band
across the middle of the circle, from y 70 to 396. Black caps above and below hold the score and
the hearts. Full-screen redraws over QSPI top out around 40 fps, and only the band redraws while
running, which keeps the game smooth and suits the round screen.

- **Controls:** tap to jump. Holding makes the jump higher, letting go early makes it a hop, and
  a tap just before landing jumps again on landing. Swipe right to dash: a short burst of speed
  that smashes crates, and hovers in the air. BOOT pauses (Resume, Quit).
- **Obstacles:** rocks have to be jumped. Crates can be jumped or dashed through. Stacks of two
  crates come after 20 s and need a dash. Coins hang over some obstacles and in some gaps.
- **Speed:** starts at 200 px per second and grows by 4 every second, up to 480. The pet walks
  below 290 and runs above.
- **Hearts:** three. A hit costs one, slows the pet down and keeps it safe for 1.5 s while it
  blinks. Without hearts the run ends, and the menu offers Again and Home.
- **Score:** a point per 10 px, 10 per coin, 25 per smashed crate. The best score is saved.
- **Needs:** a run raises mood by 3 plus 6 a minute, at most 15, and costs 8 energy a minute. An
  exhausted pet (energy 10 or less) refuses and looks tired. A sleeping pet is woken up.
- **Scene:** the home scene if it allows the runner, else the first runner scene, else plain
  ground. The scene's ground line goes on the runner's ground line, and layers scroll by their
  `scroll` factor. Layers that do not repeat wrap around.
- **Animations:** walk, run, dash, jump (which flows into fall through `next`), fall (in the air
  after a dash or a hit) and hurt, plus the transitions between them. The runner pins the whole
  runner group in RAM while it runs.
- **Obstacles and coins are built-in shapes** for now (see Open questions).

## Sky Hop

Menu, Play, Sky Hop starts it (core/src/hop.c). A climbing game like Doodle Jump over the whole
round screen: the pet bounces off platforms by itself, and you steer it.

- **Steering:** tilt the board sideways. However it is held when the game starts counts as
  level, and 0.4 g of tilt (about 25 degrees) is full speed. Holding a finger left or right of
  the middle steers too. Leaving one side of the screen comes back on the other.
- **Platforms:** green ones stand still. Blue ones move from about 250 points on, brown ones
  crumble after one bounce from about 600 points on, and now and then a spring sends the pet
  much higher. The gaps grow as the pet climbs, but always stay within one bounce.
- **Score:** a point per 10 px climbed. Falling off the bottom ends the game, and the menu
  offers Again and Home. The best score is saved.
- **Needs** change as in the runner. BOOT pauses.
- **Animations:** jump on every bounce, flowing into fall, and walk while it waits for the
  first tap. They are the runner's, so the runner group stays in RAM while it plays.

## Sound

The ES8311 codec and the speaker amp play 16-bit mono at 16 kHz (core/src/sound.c). Core mixes
one music loop under up to four effects, and the platform feeds the mix to the codec from its
own task (the simulator uses SDL audio, `--mute` silences it).

- **Packs map triggers to sounds** (see Sounds in pack-format.md). The pet's pack is asked first,
  then the scene's.
- **Triggers:** an animation's name plays when it starts (jump, dash, eat, hurt), an event name
  plays on its frame (step), and core fires coin, crate, spring, game_over and menu.
- **Music:** `music` loops at home while the pet is awake, `music_game` in both games. It stops
  with the screen.
- **Effects are read into RAM** when a pack opens, music streams from storage.
- **Volume** starts at 50% and is saved, with music on or off, under Menu, Sound.
- The placeholder sounds and both music loops are synthesized by `studio placeholder`
  (tools/studio/studio/synth.py), so there is no license to worry about.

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

Status (M2): all modes work in the simulator. The smooth placeholder pack needs 9.3 MB fully
decoded, `auto` keeps it compressed in about 0.8 MB, and `on_demand` with compressed frames runs
it in under 200 KB.

- The budget is soft. Resident and pinned animations always load, and the pet logs a warning
  when that goes over.
- The player pins the playing animation, the one a transition leads to, the loop a random pick
  returns to, and `next`.
- Loading is still synchronous. An on_demand state change waits for the card while the old
  frame stays on screen. Loading in the background, and the logic's prefetch hints, come once
  real numbers from the board exist.
- Scene images are always kept decoded and do not count against the character budget.
- Simulator flags: `--keep`, `--form` and `--budget KB`. The debug line shows the mode in use.

## Storage

Partition table for the 16 MB flash:

| Partition | Size | Content |
|---|---|---|
| nvs | 24 KB | settings, Wi-Fi credentials, pairing token, pet save |
| phy_init | 4 KB | RF calibration |
| factory | 4 MB | firmware |
| assets | about 11.9 MB | LittleFS with packs, written over USB by `studio flash` |

There are no OTA partitions because firmware updates go over USB. Adding OTA later means a new
partition table, flashed over USB.

The firmware stays in the internal flash. Packs can live in two places, and the board reads both:

- **The microSD card** (FAT32, 4 to 32 GB recommended) under `/sdcard/packs/`. `studio flash --to sd`
  copies packs onto it through the firmware's serial console, without taking the card out: each
  file goes in checked 4 KB blocks into a staging folder, which replaces the old pack once it is
  complete, and then the board reloads its packs. Other packs on the card stay. About 100 KB per
  second.
- **The `assets` partition** under `/assets/packs/`. `studio flash` (or `--to flash`) builds a
  LittleFS image of the packs (block size 4096, names up to 64 characters, as in
  `sdkconfig.defaults`) and writes it with esptool. That replaces every pack in it.

A pack on the card wins over a pack with the same id in the flash. The editor's Board menu asks
which of the two to use.

Packs are stored compiled: one manifest plus one binary file per animation or image. A few large
files read much faster on FAT than many small ones.

## Sync

- Menu, Sync opens a hotspot `PocketPal-XXXX` with a new 8-digit password each time and shows
  both on screen, with the address `http://192.168.4.1`. The password on the screen is the
  pairing: whoever can read it can upload. Wi-Fi is off outside this screen, to save battery,
  and BOOT ends it.
- At that address the board serves a small page (`firmware/main/web/index.html`): installed
  packs with delete buttons, free space, and an upload box for `.ppk` files. It needs no
  internet, so a phone works as well as the PC.
- Music stops while the screen is open, since it streams from pack files an upload may replace.
- Later: joining the home Wi-Fi (credentials sent over USB, mDNS `pocketpal.local`).

HTTP API, JSON replies:

| Method | Path | Purpose |
|---|---|---|
| GET | / | the device page |
| GET | /api/info | firmware version, and total and free bytes per storage |
| GET | /api/packs | installed packs: id, name, type, storage (`sd` or `flash`) |
| POST | /api/install | the body is a `.ppk`. Installs it and reloads the packs |
| DELETE | /api/packs/{id} | removes a pack from every storage |

An upload is written to `.pocketpal/upload.ppk` first, then unpacked into staging, and only a
complete, checked pack replaces the installed one, so a dropped connection never leaves half a
pack behind.

## PC tool (Pal Studio)

A Python CLI, plus an editor that runs as a local web app (Flask) instead of the PySide6 GUI
planned first. `studio.ps1 app` and the packaged `PalStudio.exe` (PyInstaller, one file) show it
in a WebView2 window through pywebview, `studio.ps1 ui` serves it to a browser.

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

5. M4 Bring-up: flash, display, touch, brightness, IMU, battery, microSD. Started: display,
   touch, packs in flash, BOOT, PWR and shake work, and 2x zoom is fast enough. Still open: RTC
   time, battery, microSD.
6. M5 Sync. Started: hotspot sync screen, device page, .ppk upload from the tool or a phone.
   Still open: joining the home Wi-Fi, mDNS.
7. M6 Polish: sleep and power saving. Sound is done.

## Open questions

- Foods are built in for now. Should they come from packs instead, with their own images and
  effects, maybe per character (a cat eats fish)?
- Should the pet react to the charger (eat or sleep)? Needs the PMU, so M4 at the earliest.
- Runner obstacles and coins are built-in shapes. Should runner scenes bring their own images?
- Growth stages (baby, adult) inside one character pack?
- Should sync mode turn on automatically while charging?

## References

- [Waveshare wiki](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.75)
- [Hardware reference with full pinout](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75/blob/main/HARDWARE_REFERENCE.md)
- [BSP on the ESP Component Registry](https://components.espressif.com/components/waveshare/esp32_s3_touch_amoled_1_75)
- [BSP source](https://github.com/waveshareteam/Waveshare-ESP32-components)
