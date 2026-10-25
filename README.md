# PocketPal

Working title. A pocket pet with minigames for the Waveshare ESP32-S3-Touch-AMOLED-1.75
(466x466 round AMOLED). You draw the animations yourself and manage them from your PC over Wi-Fi.

- [Design](docs/design.md)
- [Pack format](docs/pack-format.md)

Status: M3 done, M4 (board bring-up) started. In the simulator the pet has needs, sleeps at night,
reacts to touch, buttons and sensors, wanders around its scene, and plays a jump and run. On the
board, display, touch, packs in the internal flash, BOOT, PWR and shaking work. Wi-Fi does not
work yet.

## Layout

| Folder | Content |
|---|---|
| `core/` | Shared C code: pack loader, animation player, screens. Builds for the simulator and the firmware |
| `sim/` | Windows simulator, a 466x466 SDL window |
| `firmware/` | ESP-IDF app for the board |
| `tools/studio/` | Pal Studio, the PC tool for packs (Python) |
| `docs/` | Design and pack format |

## Pal Studio

The script creates its Python environment on first use:

```powershell
.\tools\studio\studio.ps1 placeholder --deploy   # draw the placeholder pets and scenes, install them in the simulator
.\tools\studio\studio.ps1 validate path\to\pack  # check a pack
.\tools\studio\studio.ps1 build path\to\pack     # compile it into build\compiled
.\tools\studio\studio.ps1 deploy path\to\pack    # compile it into the simulator storage
.\tools\studio\studio.ps1 flash --port COM3      # write the simulator's packs to the board over USB
.\tools\studio\studio.ps1 ui                     # the editor, at http://127.0.0.1:5000
```

`flash` replaces every pack on the board with the ones you name, or with the simulator's packs
when you name none. It needs no SD card: the packs go into the board's `assets` partition. With
one board plugged in, `--port` can be left out.

### Editor

`studio.ps1 ui` serves the editor to your browser. It works on the pack folders on disk and
writes `pack.json` when you save (Ctrl+S).

- **Menu bar:** File (new, open, save), Pack (new animation or image, frames, validate,
  build), Run (deploy to the simulator, start it) and Board (flash over USB).
- **Left:** the pack's info, and its animations grouped into home and runner slots. Slots
  without frames show what plays instead. Scene packs list their images.
- **Middle:** the preview at device size with the round screen, anchor and hitbox, playing at
  the real timing. A character can stand in a scene, and a scene's runner scroll can be tried.
- **Right:** properties of the selection, or the raw `pack.json`. For an animation that includes
  "Plays on", which inputs play it, so for example a tap can pet instead of poke.
- **Bottom:** output, with problems, warnings and build reports.

Replaced frames are moved into a `.trash` folder inside the pack, never deleted.

`pack.json` files can point `$schema` at `tools/studio/schema/pack.schema.json` for autocomplete
in VS Code. Tests: `python -m unittest discover tests` from `tools/studio` with `PYTHONPATH=.`.

## Pack Studio UI

Run the browser UI from the repo root:

```powershell
cd .\tools\studio
.\.venv\Scripts\python.exe -m studio ui --host 127.0.0.1 --port 5000
```

It is a minimal end-to-end editor for the real pack format. The current version includes:
- opening and validating existing packs
- viewing animations and previewing the real frames
- editing metadata JSON and saving the pack
- building compiled output and showing warnings
- deploying to the simulator or a physical device when the device URL is reachable

The UI intentionally reuses the repository's pack schema, loader, compiler, and deployment flow
instead of inventing a separate format or a second compiler path.

## Simulator

Needs MSYS2 with the UCRT64 packages `gcc`, `SDL2`, `cmake` and `ninja`:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

Build and run from PowerShell:

```powershell
.\sim\build.ps1 -Run
```

It plays the packs in `sim\storage\packs`, which `studio.ps1 deploy` fills. Next to the round
screen a **Board** window has the board's BOOT and PWR buttons (hold BOOT for a long press), the
two sensors (shake, loud sound) and debug actions (time, states, pets, scenes, both games).

BOOT (B key, or the Board window) opens the menu: Feed (pick a food), Play, Pets and Scenes.
Click empty ground and the pet strolls there. Double click off the pet, the mouse wheel, or the
1 and 2 keys switch between the whole scene and a 2x view that follows the pet.
Scenes also change with the Board window's Next scene button or the C key.

Menu, Play, Jump & Run (or the J key) starts the runner. Click to jump, hold for a higher jump,
drag quickly to the right to dash through crates, and press BOOT to pause.

Menu, Play, Sky Hop (or the K key) starts the climbing game. On the board you tilt it to steer.
In the simulator A and D or the arrow keys tilt it, and holding the mouse left or right of the
middle steers as well.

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

`.\sim\build.ps1 -Test` runs the core tests. Set `MSYS2_ROOT` if MSYS2 is not in `C:\msys64`.

## Firmware

Needs ESP-IDF 6.0 or newer, installed with the ESP-IDF Installation Manager (`eim`). The script
loads the environment eim selected and passes its arguments to `idf.py`:

```powershell
.\firmware\build.ps1 build
.\firmware\build.ps1 -p COM3 flash monitor
```

Set `IDF_ACTIVATE` to an activation script to use a different install. Packs go on separately
with `studio.ps1 flash`, and flashing the firmware leaves them in place.

The board reads packs from the SD card when one is in and has packs, else from the `assets`
partition. BOOT opens the menu, BOOT pressed twice zooms, a short press on PWR turns the screen
off and on, and shaking the board makes the pet dizzy.

The USB serial port also takes debug commands, one per line: `zoom 1`, `zoom 2`, `boot`,
`boot2`, `pwr`, `shake`, `state NAME`, `hour`, `play`, `hop`, `scene`, `pet`, `imu` (logs the
accelerometer for 20 s) and `draw` (`draw off`),
which logs how long screen refreshes take. Any other line lists them.
