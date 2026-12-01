# Pack format, version 1

A pack is a folder with a `pack.json` and PNG images. There are two types:

- `character`: the pet's animations for the home screen and the runner.
- `scene`: a background made of layers, used on the home screen, in the runner, or both.

You edit the source pack. The PC tool validates it and compiles it into the device format.
The device never reads PNG.

## Source layout

```
blob/
  pack.json
  idle/0001.png 0002.png ...
  blink/0001.png ...
  run/...
```

- One folder per animation, named after the animation.
- Frames are PNGs with alpha, played in natural sort order (2 before 10).
- All frames of one animation have the same size. Different animations may differ.
- Frame count and frame size come from the files, not from `pack.json`.
- An animation that uses only defaults needs no entry in `pack.json`. Its folder is enough.

Names of packs, animations and images use lowercase letters, digits and underscores.

## Character pack

```json
{
  "$schema": "../../tools/studio/schema/pack.schema.json",
  "format": 1,
  "type": "character",
  "name": "Blob",
  "fps": 12,
  "animations": {
    "idle": {
      "fps": 8,
      "loop": true,
      "random": { "every_s": [4, 10], "pick": { "blink": 3, "look_around": 1 } }
    },
    "look_around": { "fps": 10 },
    "sleep":       { "fps": 3, "loop": true },
    "run":         { "fps": 24, "loop": true, "events": { "2": "step", "6": "step" } },
    "walk":        { "fallback": "run" },
    "dash":        { "durations_ms": [40, 40, 40, 80, 120], "interruptible": false },
    "jump":        { "fps": 20, "next": "fall" },
    "fall":        { "fps": 10, "loop": true }
  },
  "transitions": [
    { "from": "any",   "to": "sleep", "via": "lie_down" },
    { "from": "sleep", "to": "any",   "via": "wake_up" },
    { "from": "fall",  "to": "run",   "via": "land" }
  ],
  "reactions": {
    "button_hold": "happy",
    "swipe_up": "backflip",
    "shake": null
  }
}
```

`$schema` is optional. It gives VS Code autocomplete and inline errors.

### Pack fields

| Field | Default | Meaning |
|---|---|---|
| format | required | Format version, currently 1 |
| type | required | `character` |
| name | required | Display name |
| id | folder name | Unique id |
| author | none | Free text |
| fps | 12 | Default speed for every animation |
| scale | 1 | Integer upscale on the device. 1 for smooth art, 2 to 4 for pixel art |
| filter | depends on scale | `nearest` or `linear`. Nearest when scale is above 1 |
| resize | 1 | Factor the tool applies to source frames before compiling, for art drawn larger than needed |
| anchor | bottom center | `[x, y]` feet position in source frame pixels. Frames line up on this point |
| hitbox | first frame | `[x, y, w, h]` in source frame pixels: where a tap counts as on the pet, and the runner's collision box. Defaults to the opaque area of the first frame |
| load | `auto` | RAM hint: `auto`, `all` or `on_demand`. See [design.md](design.md#memory-and-loading) |
| faces | `right` | Which way the frames look. The pet is mirrored to walk the other way |
| animations | none | Per animation settings |
| transitions | none | See Transitions |
| reactions | none | See Reactions |

### Animation fields

| Field | Default | Meaning |
|---|---|---|
| fps | pack fps | Playback speed |
| durations_ms | none | One duration per frame. Overrides fps. Must match the frame count |
| loop | false | Repeat until the state changes |
| next | none | What plays after a non-looping animation ends. Without it the pet logic decides, usually idle |
| random | none | Loops only. `{ "every_s": [min, max], "pick": { "name": weight } }` plays one of the picks now and then, then resumes |
| events | none | `{ "frame": "name" }`. Frame numbers start at 1. Unknown event names are ignored |
| fallback | none | Animation to use when this one has no frames |
| interruptible | true | When false, a state change waits until the animation finishes |
| anchor, hitbox | pack value | Per animation override. Pack values only make sense when all frames share a size |

### Slots

Slots are the animation names the firmware asks for. Any other name is a helper, played through
`next`, `via`, `random` or `fallback`.

| Group | Slots |
|---|---|
| home | idle (required), happy, sad, hungry, tired, eat, sleep, poked, petted, dizzy, startled, stroll, scamper |
| runner | walk, run, dash, jump, fall, hurt |

The runner plays walk below its run speed and run above it, dash for a dash, jump on a jump
(which should flow into fall through `next`), fall when the pet is in the air after a dash or a
hit, and hurt for a hit. Sky Hop uses the same group: jump on every bounce, flowing into fall,
and walk while it waits to start.

`stroll` is the home screen walk, at home size. The runner's `walk` is a separate, smaller
animation. Without a stroll animation the pet glides there in its idle animation, and it does
not wander on its own. `scamper` is the home screen run, used now and then when the pet wanders.
Without it the pet only strolls.

The list grows with the pet logic. A pack never fails because it lacks a newer slot.

Built-in fallbacks for missing slots:

| Missing | Uses |
|---|---|
| walk | run |
| run | walk |
| dash | run |
| fall | jump |
| scamper | stroll |
| anything else | idle |

A built-in fallback is one step only. If walk and run are both missing, walk uses idle. A
`fallback` in `pack.json` replaces the built-in one and may chain further.

### Transitions

When the logic changes the state from A to B, the player looks for a rule that matches. If one
matches, it plays `via` first and then B. Without a rule, B starts directly.

When several rules match, the most specific wins:

1. `from` A and `to` B
2. `from` any and `to` B
3. `from` A and `to` any

`from` matches the current state or the animation playing right now. So a rule from fall also
applies when jump has flowed into fall through `next`, while the state is still jump.

A `via` animation must not loop. `any` is reserved and cannot be an animation name.

Setting the current state again restarts it, unless it loops. While a non-interruptible animation
plays, the newest state request waits until it ends.

### Reactions

`reactions` maps an input to the state or animation it plays. Anything not listed keeps its
default, and `null` turns a default off.

| Input | Default | Effect on the needs |
|---|---|---|
| tap | poked | mood up a little. Five taps within 4 s make the pet dizzy instead |
| double_tap | happy | mood up a little |
| stroke | petted | mood up, at most every 1.5 s |
| swipe_up, swipe_down, swipe_left, swipe_right | none | none |
| button_hold | none | none (BOOT button, held) |
| shake | dizzy | mood down |
| loud_sound | startled | mood down a little |

- **The effect belongs to the input,** so stroking raises the mood whatever animation a pack plays
  for it.
- **A looping reaction** plays for 3 s, then the pet goes back to the state its needs call for.
- **A sleeping pet** wakes up from any input except a stroke, and plays no reaction.
- **Tap and double tap count on the pet only,** inside the current animation's hitbox, and so
  does a stroke that starts on it. Off the pet, a tap makes it stroll there and a double tap
  zooms in. At 2x any double tap zooms out, since a big pet can fill the screen.
- **In the editor,** an animation's "Plays on" sets these: ticking "Tap on the pet" on `petted`
  writes `"reactions": {"tap": "petted"}`.
- **Fixed inputs** cannot be mapped: BOOT (short press) opens and closes the menu, and the PWR
  button turns the screen on and off. Holding PWR switches the board off in hardware.

### Timing

- Every animation runs on its own clock in milliseconds. An fps value becomes a per-frame
  duration.
- The screen redraws about 30 times per second. Faster animations skip frames but keep their
  speed, so animations at different fps mix without problems.
- fps can be 1 to 60. Durations can be 10 ms to 60 s.

### Size

- On-screen size is frame size times scale.
- Recommended: home pet up to about 300 px, runner character about 100 to 140 px. The tool warns
  outside these ranges.
- The visible area is a 466 px circle. The tool preview shows the mask.
- With a scale above 1 and the nearest filter, the device scales pixel art up itself: character
  frames each time one is shown, scene images once when the scene opens. Frames stay small in
  RAM and the pixels stay crisp to the edge. (LVGL's own scaling would cut off the last scaled
  pixels at the right and bottom edges.)

## Sounds

Both pack types can have sounds: WAV files in a `sounds/` folder, and a `sounds` field that says
what plays them.

```json
"sounds": {
  "jump": "boing",
  "step": "tap",
  "hurt": "ko",
  "coin": "ding",
  "music_game": "chase"
}
```

- **Keys are triggers:** an animation name (the sound plays when the animation starts), an event
  name from `events` (plays on that frame), or a game trigger: `coin`, `crate`, `spring`,
  `game_over`, `menu`.
- **Triggers starting with `music` loop as music:** `music` at home while the pet is awake,
  `music_game` in the games. Usually the scene brings `music` and the pet `music_game`.
- **Values are file names** in `sounds/` without `.wav`. One file can serve several triggers.
- **Any PCM WAV works,** 8 to 32 bit, mono or stereo, any rate. The tool converts it to 16-bit
  mono at 16 kHz. Effects stay in RAM, so keep them short (the tool warns above 3 s). Music
  streams from storage and can be long.
- **The pet's pack is asked first,** then the scene's, so a pet can bring its own music.
- In the editor, a sound's "Plays on" ticks triggers, and an animation's Sound field picks its sound.

## Scene pack

```json
{
  "format": 1,
  "type": "scene",
  "name": "Meadow",
  "use": ["home", "runner"],
  "ground_y": 380,
  "layers": [
    { "image": "sky",    "scroll": 0 },
    { "image": "clouds", "scroll": 0.1, "drift": 4 },
    { "image": "hills",  "scroll": 0.4 },
    { "image": "ground", "scroll": 1, "repeat": true }
  ],
  "night": { "sky": "sky_night" }
}
```

Each image is `<name>.png`, or a folder `<name>/` of frames for an animated layer.

### Scene fields

| Field | Default | Meaning |
|---|---|---|
| format, type, name, id, author | | As in character packs, with type `scene` |
| scale, filter, resize | | As in character packs |
| use | both | Where it can be selected: `home`, `runner` |
| ground_y | none | The line the character's anchor stands on, in scene pixels from the top. Without it the pet stands a bit below the middle. The runner moves the scene so this line meets its own ground |
| layers | required | Drawn back to front |
| night | none | `{ "image": "replacement" }` swapped in at night (22:00 to 07:00). The replacement needs the same size and frame count |

### Layer fields

| Field | Default | Meaning |
|---|---|---|
| image | required | Image or frame folder name |
| scroll | 0 | Runner parallax. 0 stays still, 1 moves with the ground |
| drift | 0 | Own movement to the left in pixels per second, for clouds |
| repeat | false | Tile horizontally. Without repeat a layer is centered, and one that drifts or scrolls in the runner wraps around the screen |
| y | 0 | Vertical offset in scene pixels |
| fps, loop | pack fps, true | Animated layers only |

At scale 1 a full-screen layer is 466x466. At scale 2 it is 233x233. Layers that scroll should
be wider than the screen or repeat. The home screen shows the scene at scroll position 0, and
drift still applies there.

Scenes and characters shown together should use the same scale so pixels match. The pet loads
scene images fully decoded, outside the character's RAM budget.

## Validation

The tool rejects a pack when:

- a character has no idle
- frames in one animation differ in size
- `durations_ms` does not match the frame count
- `next`, `via`, `fallback`, a `random` pick, a reaction or a `night` image names something that does not exist
- a `via` animation loops
- `random` is set on an animation that does not loop
- an event sits on a frame that does not exist
- an animation is named `any`
- fallbacks form a loop
- `format` is newer than the tool knows

It warns when:

- the on-screen size is outside the recommended range
- the pack does not fit the RAM budget fully decoded
- an animation is never played (not a slot and not referenced)

## Compiled device format

```
<id>/
  manifest.json      every default resolved
  anim/<name>.bin    frames of one animation
  img/<name>.bin     scene layers
  snd/<name>.wav     sounds, 16-bit mono at 16 kHz
```

`manifest.json` holds everything from `pack.json` with defaults filled in, so the device does no
guessing:

- Every animation lists its frame count, size, `durations_ms` (fps already converted), anchor,
  hitbox, `groups`, `ram_bytes` (decoded) and `stored_bytes`.
- `next`, `via` and `random` picks name animations that have frames. Fallbacks are already
  followed.
- `aliases` maps every slot or fallback entry without frames to the animation that plays instead.
- Events are `[frame, name]` pairs with frames counted from 0.

The device plans RAM use from the manifest without reading frame data.

`.bin` files are little endian:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Magic `PPAN` |
| 4 | 2 | Version, 1 |
| 6 | 2 | Frame count |
| 8 | 2 | Width |
| 10 | 2 | Height |
| 12 | 1 | Color format. 1 is RGB565 with 8-bit alpha |
| 13 | 1 | Flags. Bit 0 is LZ4 |
| 14 | 2 | Reserved |
| 16 | 16 per frame | Frame table: x, y, w, h of the trimmed area (2 bytes each), data offset (4), data size (4) |

Frame data follows the table. Only the bounding box of non-transparent pixels is stored, and x, y
place it inside the full frame. Pixels use LVGL's RGB565A8 layout: the color plane, then the
alpha plane. With the LZ4 flag, each frame is its own raw LZ4 block, so frames decode one at a
time. A frame with no opaque pixels has w and h 0 and no data.

A compiled scene has `img/<name>.bin` files in the same format, one per image, and its manifest
lists `images` (frame count, size and byte sizes per image) and `layers` (image, night image,
scroll, drift, repeat, y, `durations_ms` and loop, in scene pixels after `resize`).

## .ppk file

One compiled pack in one file, for the SD card, the board page and sharing. `studio export` and
File, Export .ppk write it.

- A zip archive of the compiled folder above, with `manifest.json` as the first entry.
- Every file is stored without compression and with its sizes in the local header (no data
  descriptor), so the board unpacks it in one pass without reading the central directory. The
  `.bin` files are LZ4 already.
- Names use letters, digits, `_`, `-`, `.` and `/` only. The board rejects absolute names and
  `..`, checks each file's CRC-32, and takes the pack id from the manifest.
- A `.ppk` in `packs/` on the SD card is installed at start and then deleted. One that fails is
  renamed to `.ppk.bad`.
