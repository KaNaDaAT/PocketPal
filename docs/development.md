# Development

How to build PocketPal from source: Pal Studio, the simulator and the firmware. To cut a
release, see [releasing](releasing.md).

## Layout

| Folder | Content |
|---|---|
| `core/` | Shared C code: pack loader, animation player, pet logic, screens. Builds for the simulator and the firmware |
| `sim/` | Windows simulator, a 466x466 SDL window |
| `firmware/` | ESP-IDF app for the board |
| `firmware/components/` | The Waveshare board package with one patch, see its README |
| `tools/studio/` | Pal Studio, the PC tool for packs (Python) |
| `docs/` | Design, pack format, the guide and these notes |
| `hardware/case/` | The 3D-printed case: print files and preview pictures |

## Pal Studio

The script creates its Python environment on first use:

```powershell
.\tools\studio\studio.ps1 app                    # the editor in its own window
.\tools\studio\studio.ps1 ui                     # or served to a browser at http://127.0.0.1:5000
.\tools\studio\studio.ps1 placeholder --deploy   # draw the placeholder pets and scenes, install them in the simulator
.\tools\studio\studio.ps1 examples               # the example pictures of the guide, in build\examples
.\tools\studio\studio.ps1 validate path\to\pack  # check a pack
.\tools\studio\studio.ps1 build path\to\pack     # compile it into build\compiled
.\tools\studio\studio.ps1 export path\to\pack    # one .ppk file for the SD card or the board page, in build\ppk
.\tools\studio\studio.ps1 deploy path\to\pack    # compile it into the simulator storage
.\tools\studio\studio.ps1 deploy path\to\pack --target device  # send it to a board in sync mode
.\tools\studio\studio.ps1 flash --to sd          # copy the simulator's packs onto the board's SD card
.\tools\studio\studio.ps1 flash --port COM3      # or write them into the board's internal flash
```

`flash` puts the packs you name on the board over USB, or the simulator's packs when you name
none. `--to sd` adds them to the SD card and keeps the others there, without taking the card
out. `--to E:\` copies them into `packs` on a card in a card reader (then put it back in the board
and restart it). `--to flash` (the default) replaces every pack in the board's `assets` partition
and needs no card. `--image FILE` only writes that partition image. With one board plugged in,
`--port` can be left out.

Packs can have sounds: WAV files in a `sounds/` folder, see
[pack format](pack-format.md#sounds). The placeholder packs come with synthesized effects and two
music loops.

### Editor

The editor works on the pack folders on disk and writes `pack.json` when you save (Ctrl+S).

- **Menu bar:** File (new, open, save, export .ppk), Pack (new animation or image, frames,
  validate, build), Run (deploy to the simulator, start it) and Board (install over USB, upload
  over Wi-Fi, open the board page).
- **Left:** the pack's info, and its animations grouped into home and runner slots. Slots
  without frames show what plays instead. Scene packs list their images.
- **Middle:** the preview at device size with the round screen, anchor and hitbox, playing at
  the real timing. A character can stand in a scene, and a scene's runner scroll can be tried.
- **Right:** properties of the selection, or the raw `pack.json`. For an animation that includes
  "Plays on", which inputs play it, so for example a tap can pet instead of poke.
- **Bottom:** output, with problems, warnings and build reports.

Replaced frames are moved into a `.trash` folder inside the pack, never deleted. `pack.json`
files can point `$schema` at `tools/studio/schema/pack.schema.json` for autocomplete in VS Code.

Tests: `python -m unittest discover tests` from `tools/studio` with `PYTHONPATH=.`.

### PalStudio.exe

`tools\studio\build-exe.ps1` builds `tools\studio\dist\`: `PalStudio.exe` (PyInstaller, one file,
no console), the default packs in `Packs`, the example pictures in `Examples`, and the guide as
`Guide.md` and `Guide.pdf`. It uses its own environment, `.venv-build`, with
`requirements-build.txt`.

The exe opens the editor in a WebView2 window through pywebview. It does not reload on F5 or
Ctrl+R, and closing it with unsaved changes asks first. Where it keeps files:

- In its own folder, when that has a `Packs` folder and is writable (a portable copy).
- Otherwise in `Documents\PocketPal`, for example when installed under Program Files. The first
  start copies the default packs and the examples there.
- `POCKETPAL_HOME` overrides both.

The simulator only comes with the source checkout.

## Simulator

Needs MSYS2 with the UCRT64 packages `gcc`, `SDL2`, `cmake` and `ninja`:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

Build and run from PowerShell:

```powershell
.\sim\build.ps1 -Run
```

It plays the packs in `sim\storage\packs`, which `studio.ps1 deploy` fills, and installs any
`.ppk` dropped there, as the board does. Next to the round screen a **Board** window has the
board's BOOT and PWR buttons (hold BOOT for a long press), the two sensors (shake, loud sound)
and debug actions (time, states, pets, scenes, both games).

| Input | Does |
|---|---|
| Click, double click on the pet | tap, double tap |
| Click off the pet | stroll there |
| Double click off the pet, wheel, 1, 2 | zoom. At 2x any double click zooms out |
| Drag back and forth on the pet | stroke |
| Quick drag | swipe |
| B, H | BOOT (menu), BOOT held |
| S, N | shake, loud sound |
| P | PWR button (screen off and on) |
| F | one hour later |
| Left, Right | show the previous or next state |
| I | hand the state back to the pet logic |
| Up, Down | previous or next pack |
| C | next scene |
| J, K | jump and run, sky hop |
| A, D | tilt left, right (sky hop) |

Options:
- `--pack ID`, `--scene ID` (empty for none), `--state NAME`, `--storage DIR`, `--advance HOURS`
- `--keep auto|all|on_demand`, `--form auto|decoded|compressed`, `--budget KB` for the RAM modes
- `--snapshot out.png --after MS` saves a screenshot and exits
- `--do MS:ACTION[:ARGS]` plays scripted input, for example `--do 300:long:233,300` or
  `--do 500:swipe:up`. Actions: `tap`, `double`, `long`, `stroke` (take `X,Y`), `swipe`, `key`.
  A trailing `@board` sends it to the Board window. While a script runs, the real mouse is ignored
- `--board` keeps the Board window open in snapshot runs and saves it as `OUT_board.png`
- `--mute` turns the sound off
- `--clean` hides the debug text, for screenshots

`.\sim\build.ps1 -Test` runs the core tests. Set `MSYS2_ROOT` if MSYS2 is not in `C:\msys64`.

## Firmware

Needs ESP-IDF 6.0 or newer, installed with the ESP-IDF Installation Manager (`eim`). The script
loads the environment eim selected and passes its arguments to `idf.py`:

```powershell
.\firmware\build.ps1 build
.\firmware\build.ps1 -p COM3 flash monitor
```

Set `IDF_ACTIVATE` to an activation script to use a different install. Packs go on separately
with `studio.ps1 flash`, and flashing the firmware leaves them in place. The version on the About
screen comes from `git describe`, or from `POCKETPAL_VERSION` when set (the release build sets it
to the tag).

The USB serial port takes debug commands, one per line: `zoom 1`, `zoom 2`, `boot`, `boot2`,
`pwr`, `shake`, `state NAME`, `hour`, `play`, `hop`, `sync`, `scene`, `pet`, `sound NAME`, `vol N`,
`imu` (logs the accelerometer for 20 s) and `draw` (`draw off`), which logs how long screen
refreshes take. Any other line lists them.
