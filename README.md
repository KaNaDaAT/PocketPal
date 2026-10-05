# PocketPal

Working title. A pocket pet with minigames for the Waveshare ESP32-S3-Touch-AMOLED-1.75
(466x466 round AMOLED). You draw the animations yourself and manage them from your PC over Wi-Fi.

- [Design](docs/design.md)
- [Pack format](docs/pack-format.md)

Status: M1. Packs are checked and compiled by the PC tool and played in the simulator. The
firmware builds. The board has not arrived yet.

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
.\tools\studio\studio.ps1 placeholder --deploy   # draw the placeholder packs and install them in the simulator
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

It plays the packs in `sim\storage\packs`, which `studio.ps1 deploy` fills.

| Input | Does |
|---|---|
| Click | poke |
| Left, Right | previous or next state |
| Up, Down | previous or next pack |
| Space | poke |
| I | back to idle |

Options: `--pack ID`, `--state NAME`, `--storage DIR`, and `--snapshot out.png --after MS` to save
a screenshot and exit. Set `MSYS2_ROOT` if MSYS2 is not in `C:\msys64`.

## Firmware

Needs ESP-IDF 6.0 or newer, installed with the ESP-IDF Installation Manager (`eim`). The script
loads the environment eim selected and passes its arguments to `idf.py`:

```powershell
.\firmware\build.ps1 build
.\firmware\build.ps1 -p COM5 flash monitor
```

Set `IDF_ACTIVATE` to an activation script to use a different install.
