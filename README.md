# PocketPal

Working title. A pocket pet with minigames for the Waveshare ESP32-S3-Touch-AMOLED-1.75
(466x466 round AMOLED). You draw the animations yourself and manage them from your PC over Wi-Fi.

- [Design](docs/design.md)
- [Pack format](docs/pack-format.md)

Status: M0. The simulator runs a placeholder pet and the firmware builds. The board has not
arrived yet.

## Layout

| Folder | Content |
|---|---|
| `core/` | Shared C code: pet, game, screens. Builds for the simulator and the firmware |
| `sim/` | Windows simulator, a 466x466 SDL window |
| `firmware/` | ESP-IDF app for the board |
| `docs/` | Design and pack format |

## Simulator

Needs MSYS2 with the UCRT64 packages `gcc`, `SDL2`, `cmake` and `ninja`:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

Build and run from PowerShell:

```powershell
.\sim\build.ps1 -Run
```

Click to tap. `.\sim\build.ps1 -Run --snapshot out.png --after 1500` saves a screenshot after
1.5 s and exits. Set `MSYS2_ROOT` if MSYS2 is not in `C:\msys64`.

## Firmware

Needs ESP-IDF 6.0 or newer, installed with the ESP-IDF Installation Manager (`eim`). The script
loads the environment eim selected and passes its arguments to `idf.py`:

```powershell
.\firmware\build.ps1 build
.\firmware\build.ps1 -p COM5 flash monitor
```

Set `IDF_ACTIVATE` to an activation script to use a different install.
