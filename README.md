# PocketPal

Working title. A pocket pet with minigames for the Waveshare ESP32-S3-Touch-AMOLED-1.75
(466x466 round AMOLED). You draw the animations yourself and manage them from your PC over Wi-Fi.

- [Design](docs/design.md)
- [Pack format](docs/pack-format.md)

Status: M2. In the simulator the pet has needs, sleeps at night, reacts to touch, buttons and
sensors, and stands in a scene. The firmware builds. The board has not arrived yet.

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
.\tools\studio\studio.ps1 deploy path\to\pack    # compile it into the simulator storage
.\tools\studio\studio.ps1 build path\to\pack     # compile it into build\compiled
```

`pack.json` files can point `$schema` at `tools/studio/schema/pack.schema.json` for autocomplete
in VS Code. Tests: `python -m unittest discover tests` from `tools/studio` with `PYTHONPATH=.`.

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
two sensors (shake, loud sound) and debug actions (time, states, pets, scenes).

Hold on the screen for the menu: Feed (pick a food), Play, Pets and Scenes (pick from a list).
Scenes also change with the Board window's Next scene button or the C key.

| Input | Does |
|---|---|
| Click, double click | tap, double tap |
| Drag back and forth | stroke |
| Quick drag | swipe |
| Hold | menu |
| B, H | BOOT button, BOOT button held |
| S, N | shake, loud sound |
| P | PWR button (screen off and on) |
| F | one hour later |
| Left, Right | show the previous or next state |
| I | hand the state back to the pet logic |
| Up, Down | previous or next pack |
| C | next scene |

Options:
- `--pack ID`, `--scene ID` (empty for none), `--state NAME`, `--storage DIR`, `--advance HOURS`
- `--keep auto|all|on_demand`, `--form auto|decoded|compressed`, `--budget KB` for the RAM modes
- `--snapshot out.png --after MS` saves a screenshot and exits
- `--do MS:ACTION[:ARGS]` plays scripted input, for example `--do 300:long:233,300` or
  `--do 500:swipe:up`. Actions: `tap`, `double`, `long`, `stroke` (take `X,Y`), `swipe`, `key`.
  A trailing `@board` sends it to the Board window
- `--board` keeps the Board window open in snapshot runs and saves it as `OUT_board.png`

`.\sim\build.ps1 -Test` runs the core tests. Set `MSYS2_ROOT` if MSYS2 is not in `C:\msys64`.

## Firmware

Needs ESP-IDF 6.0 or newer, installed with the ESP-IDF Installation Manager (`eim`). The script
loads the environment eim selected and passes its arguments to `idf.py`:

```powershell
.\firmware\build.ps1 build
.\firmware\build.ps1 -p COM5 flash monitor
```

Set `IDF_ACTIVATE` to an activation script to use a different install.
