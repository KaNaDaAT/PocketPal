# Make your own pal and background

This guide builds two packs from the example pictures, step by step:

- **Sprout**, a pal with a breathing idle and a happy jump.
- **Garden**, a background with drifting clouds.

Then it puts them on the board. It takes about 15 minutes. Once it works, swap in your own
drawings.

## What you need

- `PalStudio.exe`, with the `Examples` folder next to it. In the source checkout, run
  `.\tools\studio\studio.ps1 examples` instead, which writes the same pictures to `build\examples`,
  and open the editor with `.\tools\studio\studio.ps1 app`.
- For the last part, the board with the PocketPal firmware (see the end of this guide), and an SD
  card, a USB-C cable or Wi-Fi.

The example pictures:

```
Examples\
  sprout\
    idle\   idle_01.png ... idle_08.png    8 frames, 200 x 200
    happy\  happy_01.png ... happy_06.png  6 frames, 200 x 200
  garden\
    garden.png   466 x 466, the whole screen, ground starts at y 380
    clouds.png   700 x 140, clouds on a transparent background
```

Frames are PNGs with a transparent background. All frames of one animation have the same size.
The pal's feet touch the bottom edge of the frame, because that is the point it stands on.

## Part 1: the pal

1. Start `PalStudio.exe`.

   ![The editor right after it starts](images/make-your-own/01-editor.png)

2. **File, New pack...**
   - Type: **character (a pet)**
   - Folder name: `sprout`
   - Display name: `Sprout`
   - In folder: leave it, it is the `Packs` folder next to the exe.

   ![The New pack dialog filled in for Sprout](images/make-your-own/02-new-pack.png)

   Create. The pack opens, still empty.
3. **Pack, New animation...**
   - Name: `idle`. This name is a slot: the board plays idle whenever nothing else happens.
   - Frames: pick all eight files in `Examples\sprout\idle`. Select them all at once (Ctrl+A in the
     file picker).

   ![The New animation dialog with eight frames picked](images/make-your-own/03-new-animation.png)

   Create. Sprout appears on the round screen in the middle.
4. On the right, under **Properties**, scroll down to **Playback**: set **FPS** to `8` and tick
   **Loop**. Press **Play** under the preview: Sprout breathes and blinks.
   ![Sprout playing, with FPS 8 and Loop set under Playback](images/make-your-own/04-idle-playback.png)

5. **Ctrl+S** saves. The badge at the bottom says `valid`.

That is a complete pal. Every state it has no animation for (happy, sleep, eat, the games) plays
idle instead. To give it one more:

6. **Pack, New animation...**, name `happy`, frames: the six files in `Examples\sprout\happy`.
   Under **Playback**, set **FPS** to `12` and leave Loop off. Save.

   The board plays happy when you double-tap the pet. The **Plays on** list under Properties
   shows which taps and gestures play an animation, and you can change it there.

## Part 2: the background

1. **File, New pack...**, type **scene (a background)**, folder name `garden`, display name
   `Garden`. Create.
2. **Pack, New image...**, name `garden`, pick `Examples\garden\garden.png`. Create.
3. On the right, press **Add as layer**. The garden fills the screen. Until it has a layer, the
   output says `layers: [] should be non-empty`, which is expected.

   ![The garden image selected, with the Add as layer button](images/make-your-own/05-add-as-layer.png)

4. **Pack, New image...**, name `clouds`, pick `Examples\garden\clouds.png`, then **Add as layer**.
   Layers are drawn back to front, so the clouds go over the garden.
5. Click **Composed scene** at the top of the list on the left to see the scene's settings:
   - Under **Where**, **Ground y**: `380`. That is where the ground starts in `garden.png`, and
     the pal stands on this line.
   - Under **Layers, back to front**, layer 2 (clouds): **Drift** `6` (pixels per second to the
     left), **Y** `30`, and tick **Repeat** so they wrap around.
   ![The scene settings: Ground y 380 and the two layers](images/make-your-own/06-scene-settings.png)

6. Press **Play**: the clouds drift. Save with **Ctrl+S**.

To see Sprout in its garden: open the sprout pack again (File, Open pack...), and set
**Background** above the preview to **Scene...** and pick the garden. This is how it looks on the
board too.

![Sprout standing in the garden](images/make-your-own/07-sprout-in-garden.png)

## Part 3: onto the board

1. With a pack open, **File, Export .ppk...** writes it as one file into the `Exports` folder
   next to the exe, and shows it in Explorer. Do it for both packs: `sprout.ppk` and
   `garden.ppk`.

   ![File, Export .ppk and the report it writes](images/make-your-own/08-export.png)

   The yellow warning is expected: Sprout has no walk or run of its own, so the games use its
   200 px idle, and runner animations are best at 100 to 140 px. It still works.
2. Pick one way to get them on the board:
   - **SD card:** copy both `.ppk` files into the `packs` folder on the card (make the folder if
     it is not there), put the card in the board and restart it. The board unpacks them while it
     starts and deletes the `.ppk` files.
   - **Wi-Fi:** on the board, press BOOT and pick **Sync**. The screen shows a Wi-Fi name, a
     password and `http://192.168.4.1`. Join that Wi-Fi with the PC, then in the editor use
     **Board, Upload over Wi-Fi...** for each pack. Or join it with a phone, open
     `http://192.168.4.1` and upload the `.ppk` files there. Press BOOT on the board when done.

     ![The Upload over Wi-Fi dialog](images/make-your-own/09-upload-wifi.png)

   - **USB:** plug the board in, then **Board, Put packs on the board over USB...** and pick
     **SD card in the board**. This installs the open pack and every other pack you deployed
     this way.
3. On the board, press BOOT: **Pets** lists Sprout and **Scenes** lists Garden.

## Your own pictures

Any drawing program works if it can export PNG frames with a transparent background: Krita,
Aseprite, Procreate, Photoshop. Keep in mind:

- Up to about 300 x 300 for a pal on the home screen. The screen is a 466 px circle, so the
  corners of a background never show.
- Same size for every frame of one animation, feet at the bottom edge, files numbered in order.
- Pixel art can be drawn small and enlarged on the board: set **Scale** to 2 or 3 under
  **Pack, Pack settings**.
- More slots to fill: sad, hungry, tired, eat, sleep, poked, petted, dizzy, stroll, and for the
  games walk, run, jump, fall, hurt. The New animation dialog lists the ones still missing. See
  [pack format](pack-format.md) for every setting.

## By hand, without the editor

A pack is just a folder with a `pack.json`, which the editor writes for you. These two match the
packs above:

`Packs\sprout\pack.json`, next to the folders `idle\` and `happy\` with the frames:

```json
{
  "format": 1,
  "type": "character",
  "name": "Sprout",
  "animations": {
    "idle": { "fps": 8, "loop": true },
    "happy": { "fps": 12 }
  }
}
```

`Packs\garden\pack.json`, next to `garden.png` and `clouds.png`:

```json
{
  "format": 1,
  "type": "scene",
  "name": "Garden",
  "ground_y": 380,
  "layers": [
    { "image": "garden", "scroll": 0 },
    { "image": "clouds", "scroll": 0, "drift": 6, "y": 30, "repeat": true }
  ]
}
```

In the source checkout the same steps run from PowerShell:

```powershell
.\tools\studio\studio.ps1 validate path\to\sprout
```

```powershell
.\tools\studio\studio.ps1 export path\to\sprout
```

```powershell
.\tools\studio\studio.ps1 flash --to sd path\to\sprout path\to\garden
```

## PocketPal firmware on a new board

Packs need the PocketPal firmware on the board. It is flashed once over USB from the source
checkout, with ESP-IDF installed (see Firmware in the README there):

```powershell
.\firmware\build.ps1 -p COM3 flash
```

Flashing the firmware leaves the packs on the board alone.
