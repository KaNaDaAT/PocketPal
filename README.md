# PocketPal

[![Latest release](https://img.shields.io/github/v/release/KaNaDaAT/PocketPal)](https://github.com/KaNaDaAT/PocketPal/releases/latest)
[![CI](https://github.com/KaNaDaAT/PocketPal/actions/workflows/ci.yml/badge.svg)](https://github.com/KaNaDaAT/PocketPal/actions/workflows/ci.yml)

A little pet that lives on a round screen. It gets hungry and tired, sleeps at night, wanders
around its scene, reacts when you tap, stroke or shake it, and plays two minigames with you.
You draw it yourself: every pet and every background is a pack of pictures you make with
**Pal Studio** on your PC and send to the board over Wi-Fi, an SD card or USB.

<p align="center">
  <img src="docs/images/pocketpal.png" width="300" alt="Blob, the default pixel pal, in its meadow on the round screen">
</p>

It runs on the [Waveshare ESP32-S3-Touch-AMOLED-1.75](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.75),
a 466 x 466 round AMOLED touch screen with an ESP32-S3, in a [3D-printed case](hardware/case) with a
stand.

<p align="center">
  <img src="docs/images/photos/pocketpal-and-studio.jpg" width="56%" alt="The PocketPal in its case, held in front of Pal Studio showing the same meadow scene">
  <img src="docs/images/photos/pocketpal-parts.jpg" width="40%" alt="The printed case parts next to the board and its battery, before assembly">
</p>

## Download

Get the latest version from [Releases](https://github.com/KaNaDaAT/PocketPal/releases/latest):

| File | What |
|---|---|
| `PalStudio-<version>-windows.zip` | Pal Studio for Windows 10 and 11, with the default packs, example pictures and the guide. Unzip and start `PalStudio.exe`, no install needed |
| `pocketpal-firmware-<version>.bin` | The firmware for setting up a board |
| `pocketpal-app-<version>.bin` | The firmware for updating a board, keeps the pet's progress |
| `pocketpal-packs-<version>.bin` | The default pets and backgrounds, for a board without an SD card |

The board shows a QR code for this page under Menu, About.

## Set up the board

Plug the board into the PC with a USB-C cable and flash both files. Either:

- **In the browser:** open the [ESP web flasher](https://espressif.github.io/esptool-js/) in Chrome
  or Edge, connect, and add `pocketpal-firmware-<version>.bin` at `0x0` and
  `pocketpal-packs-<version>.bin` at `0x410000`. Program.
- **With esptool** ([download](https://github.com/espressif/esptool/releases), or
  `pip install esptool`):

  ```powershell
  esptool --chip esp32s3 write-flash 0x0 pocketpal-firmware-v1.0.0.bin 0x410000 pocketpal-packs-v1.0.0.bin
  ```

The board restarts with a pet. To update it later, flash only `pocketpal-app-<version>.bin` at
`0x10000`. That keeps the pet's progress, the settings and the packs:

```powershell
esptool --chip esp32s3 write-flash 0x10000 pocketpal-app-v1.1.0.bin
```

A microSD card (FAT32) is optional. Packs on it are used along with the ones in the flash.

## Using it

| On the board | Does |
|---|---|
| BOOT | opens and closes the menu |
| BOOT twice | zooms in on the pet and out again |
| PWR | screen off and on (hold to switch the board off) |
| Tap, double tap the pet | pokes it, makes it happy |
| Stroke the pet | pets it |
| Tap the ground | it walks there |
| Shake the board | makes it dizzy |

The menu has **Feed**, **Play** (Jump & Run, and Sky Hop, which you steer by tilting the board),
**Pets** and **Scenes** to switch between installed packs, **Zoom**, **Sound** for volume and
music, **Sync** to receive packs over Wi-Fi, and **About** with the version.

## Make your own pal

Start `PalStudio.exe`. The guide **[Make your own pal and background](docs/make-your-own.md)**
([PDF](docs/make-your-own.pdf)) walks through one pal and one background from the example
pictures that come with Pal Studio, step by step, all the way onto the board. One looping idle
animation is enough for a complete pal.

<p align="center">
  <img src="docs/images/make-your-own/07-sprout-in-garden.png" width="640" alt="Pal Studio with Sprout standing in the garden">
</p>

To get packs onto the board:

- **Wi-Fi:** on the board, Menu, Sync opens a hotspot and shows its name, password and
  `http://192.168.4.1`. Join it, then use Board, Upload over Wi-Fi in Pal Studio, or open that
  address on any phone or PC to see the installed packs, delete them, and upload `.ppk` files.
  BOOT ends sync and turns Wi-Fi off.
- **SD card:** File, Export .ppk writes one file per pack. Copy it into `packs` on the card. The
  board installs it at the next start.
- **USB:** Board, Put packs on the board over USB.

The [pack format](docs/pack-format.md) describes every setting: animation slots, transitions,
reactions to touch and sensors, sounds and music, and scene layers.

## The case

The case is 3D printed: a rounded shell around the screen, a back cover and a stand that folds
out. [hardware/case](hardware/case) has every part as its own STL, all parts on one plate as 3MF
and STL.

<p align="center">
  <img src="hardware/case/images/case-front.png" width="45%" alt="The case from the front, with the round screen opening">
  <img src="hardware/case/images/case-back.png" width="45%" alt="The case from the back, with the stand folded out">
</p>

## Build from source

PocketPal is C for the board and the Windows simulator (shared code in `core/`) and Python for
Pal Studio. See [development](docs/development.md) for building the simulator, the firmware and
`PalStudio.exe`, and [releasing](docs/releasing.md) for publishing a new version: push a tag
such as `v1.1.0` and GitHub Actions builds and publishes the release.

## Documentation

- [Make your own pal and background](docs/make-your-own.md), the guide
- [Pack format](docs/pack-format.md)
- [Design](docs/design.md): pet logic, memory, storage and sync
- [Development](docs/development.md) and [releasing](docs/releasing.md)
- [The case](hardware/case): the print files

## How it was made

PocketPal was developed with [Claude Code](https://claude.com/claude-code) as an AI coding
assistant. The idea, the design, the decisions and the testing on the real board are mine, and
much of the code was written together with Claude.

## License

[MIT](LICENSE): use, change and share the code, the firmware and the case files as you like, also
commercially, as long as you keep the copyright notice. If you build on PocketPal, a link back to
this repository is appreciated. The Waveshare board package in `firmware/components/` keeps its
own Apache 2.0 license.
