"""Draws the placeholder blob packs that stand in until real art exists."""

from __future__ import annotations

import json
import math
import os
import random
import shutil
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from PIL import Image, ImageDraw

from . import audio, synth
from .paths import schema_ref

AUTHOR = "PocketPal placeholder"
BODY = (127, 209, 174)
BODY_HURT = (232, 112, 112)
INK = (27, 27, 27)
WHITE = (238, 238, 238)
ACCENT = (255, 196, 92)
HEART = (240, 90, 120)
WATER = (110, 180, 240)
SUPERSAMPLE = 4


@dataclass(frozen=True)
class Pose:
    sx: float = 1.0
    sy: float = 1.0
    lift: float = 0.0
    dx: float = 0.0
    eyes: str = "open"
    blink: float = 0.0
    look: float = 0.0
    mouth: str = ""
    mouth_open: float = 0.5
    extra: str = ""
    phase: float = 0.0
    hurt: bool = False


def _wave(t: float) -> float:
    return math.sin(2 * math.pi * t)


def _breath(t: float) -> float:
    return (1 - math.cos(2 * math.pi * t)) / 2


def _hop(t: float) -> float:
    return abs(math.sin(math.pi * t))


PoseFn = Callable[[int, int], Pose]

ANIMATIONS: dict[str, tuple[str, int, PoseFn]] = {
    "idle": ("home", 8, lambda i, n: Pose(sx=1 + 0.03 * _breath(i / n), sy=1 - 0.05 * _breath(i / n))),
    "blink": ("home", 4, lambda i, n: Pose(blink=(0.5, 1.0, 0.5, 0.0)[i])),
    "look_around": ("home", 10, lambda i, n: Pose(look=(-0.5, -1, -1, -1, -0.5, 0.5, 1, 1, 1, 0.5)[i])),
    "happy": ("home", 8, lambda i, n: Pose(lift=0.1 * math.sin(math.pi * i / n), sx=1 + 0.06 * (1 - _hop(i / n)),
                                           eyes="happy", mouth="smile")),
    "sad": ("home", 6, lambda i, n: Pose(sx=1.04, sy=0.93 + 0.02 * _breath(i / n), dx=0.01 * _wave(i / n),
                                         blink=0.45, mouth="frown")),
    "hungry": ("home", 6, lambda i, n: Pose(dx=0.015 * _wave(i / n), mouth="o", mouth_open=0.3 + 0.4 * _breath(i / n))),
    "tired": ("home", 6, lambda i, n: Pose(sy=0.96 + 0.02 * _breath(i / n), dx=0.02 * _wave(i / n), blink=0.6,
                                           extra="sweat", phase=i / n)),
    "eat": ("home", 8, lambda i, n: Pose(mouth="o", mouth_open=0.9 if i % 2 == 0 else 0.1,
                                         eyes="open" if i % 2 == 0 else "happy", extra="food", phase=i / n)),
    "lie_down": ("home", 6, lambda i, n: Pose(sx=1 + 0.15 * (i + 1) / n, sy=1 - 0.3 * (i + 1) / n, blink=(i + 1) / n)),
    "sleep": ("home", 4, lambda i, n: Pose(sx=1.15, sy=0.7 + 0.02 * _breath(i / n), blink=1, extra="zzz", phase=i / n)),
    "wake_up": ("home", 6, lambda i, n: Pose(sx=1 + 0.15 * (1 - (i + 1) / n), sy=1 - 0.3 * (1 - (i + 1) / n),
                                             blink=1 - (i + 1) / n)),
    "poked": ("home", 6, lambda i, n: Pose(sx=(1.25, 1.15, 0.9, 0.95, 1.02, 1)[i], sy=(0.75, 0.85, 1.12, 1.05, 0.98, 1)[i],
                                           eyes="x" if i < 3 else "open")),
    "petted": ("home", 8, lambda i, n: Pose(sx=1 + 0.04 * _wave(2 * i / n), sy=1 - 0.04 * _wave(2 * i / n),
                                            eyes="happy", mouth="smile", extra="heart", phase=i / n)),
    "dizzy": ("home", 12, lambda i, n: Pose(dx=0.04 * _wave(i / n), eyes="spiral", mouth="o", mouth_open=0.2,
                                            extra="stars", phase=i / n)),
    "startled": ("home", 6, lambda i, n: Pose(lift=(0, 0.12, 0.18, 0.12, 0.04, 0)[i], sy=(0.85, 1.15, 1.1, 1.05, 0.95, 1)[i],
                                              eyes="wide", extra="bang")),
    "stroll": ("home", 8, lambda i, n: Pose(lift=0.03 * _hop(2 * i / n), sx=1 + 0.03 * (1 - _hop(2 * i / n)), look=1)),
    "scamper": ("home", 8, lambda i, n: Pose(lift=0.07 * _hop(2 * i / n), sx=1.05, sy=1 + 0.05 * _hop(2 * i / n), look=1)),
    "walk": ("runner", 8, lambda i, n: Pose(lift=0.03 * _hop(2 * i / n), sx=1 + 0.03 * (1 - _hop(2 * i / n)), look=1)),
    "run": ("runner", 8, lambda i, n: Pose(lift=0.07 * _hop(2 * i / n), sx=1.05, sy=1 + 0.05 * _hop(2 * i / n), look=1)),
    "dash": ("runner", 5, lambda i, n: Pose(sx=1.3, sy=0.8, eyes="wide", look=1, extra="speed", phase=i / n)),
    "jump": ("runner", 6, lambda i, n: Pose(sx=1 - 0.12 * (i + 1) / n, sy=1 + 0.2 * (i + 1) / n, look=1)),
    "fall": ("runner", 2, lambda i, n: Pose(sx=0.92 + 0.02 * i, sy=1.1 - 0.02 * i, eyes="wide", look=1)),
    "land": ("runner", 4, lambda i, n: Pose(sx=(1.3, 1.15, 1.05, 1)[i], sy=(0.7, 0.85, 0.95, 1)[i], look=1)),
    "hurt": ("runner", 6, lambda i, n: Pose(dx=0.03 * _wave(2 * i / n), eyes="x", hurt=i % 2 == 0)),
}

SETTINGS = {
    "idle": {"loop": True, "random": {"every_s": [3, 7], "pick": {"blink": 3, "look_around": 1}}},
    "blink": {"fps": 12},
    "look_around": {"fps": 6},
    "happy": {"fps": 10, "loop": True},
    "sad": {"fps": 4, "loop": True},
    "hungry": {"fps": 6, "loop": True},
    "tired": {"fps": 4, "loop": True},
    "eat": {"fps": 8},
    "lie_down": {"fps": 12},
    "sleep": {"fps": 3, "loop": True},
    "wake_up": {"fps": 12},
    "poked": {"fps": 15},
    "petted": {"fps": 10},
    "dizzy": {"fps": 10},
    "startled": {"fps": 12},
    "stroll": {"fps": 10, "loop": True, "events": {"1": "step", "5": "step"}},
    "scamper": {"fps": 16, "loop": True, "events": {"1": "step", "5": "step"}},
    "walk": {"fps": 10, "loop": True, "events": {"1": "step", "5": "step"}},
    "run": {"fps": 16, "loop": True, "events": {"1": "step", "5": "step"}},
    "dash": {"durations_ms": [40, 40, 40, 80, 120], "interruptible": False},
    "jump": {"fps": 20, "next": "fall"},
    "fall": {"fps": 10, "loop": True},
    "land": {"fps": 20},
    "hurt": {"fps": 12},
}

TRANSITIONS = [
    {"from": "any", "to": "sleep", "via": "lie_down"},
    {"from": "sleep", "to": "any", "via": "wake_up"},
    {"from": "fall", "to": "any", "via": "land"},
]


def generate(out_root: Path, style: str) -> Path:
    """Writes the `pixel` or `smooth` placeholder source pack and returns its folder."""
    smooth = style == "smooth"
    pack_id = "blob" if smooth else "blob_pixel"
    sizes = {"home": 240, "runner": 120} if smooth else {"home": 64, "runner": 40}
    root = Path(out_root) / pack_id
    _clear(root)

    for name, (group, count, pose) in ANIMATIONS.items():
        folder = root / name
        folder.mkdir(parents=True)
        for i in range(count):
            draw(pose(i, count), sizes[group], smooth).save(folder / f"{i + 1:04d}.png")

    schema = schema_ref(root)
    meta = {
        "$schema": schema,
        "format": 1,
        "type": "character",
        "name": "Blob" if smooth else "Blob (pixel)",
        "author": AUTHOR,
        "fps": 8,
    }
    if not smooth:
        meta["scale"] = 3
    meta["animations"] = SETTINGS
    meta["transitions"] = TRANSITIONS
    meta["reactions"] = {"button_hold": "happy", "swipe_up": "startled"}
    meta["sounds"] = CHARACTER_SOUNDS
    _write_sounds(root, {**synth.EFFECTS, "music_game": synth.music_game})
    (root / "pack.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    return root


SKY_TOP, SKY_BOTTOM = (90, 160, 230), (190, 225, 245)
NIGHT_TOP, NIGHT_BOTTOM = (8, 12, 36), (30, 40, 80)
HILL = (86, 150, 98)
GRASS, DIRT, PEBBLE = (104, 178, 92), (120, 86, 60), (150, 112, 84)
PETAL, STEM = (250, 220, 120), (70, 130, 70)


def generate_scene(out_root: Path, style: str) -> Path:
    """Writes the `pixel` or `smooth` meadow scene and returns its folder."""
    smooth = style == "smooth"
    scale = 1 if smooth else 3
    c = math.ceil(466 / scale)
    root = Path(out_root) / ("meadow" if smooth else "meadow_pixel")
    _clear(root)
    root.mkdir(parents=True)

    def save(name: str, size: tuple[int, int], paint: Callable[[ImageDraw.ImageDraw, int, int], None]) -> None:
        _render(size, smooth, paint).save(root / f"{name}.png")

    save("sky", (c, c), lambda d, w, h: _gradient(d, w, h, SKY_TOP, SKY_BOTTOM))
    save("sky_night", (c, c), _night_sky)
    save("clouds", (round(c * 1.4), round(c * 0.25)), _clouds)
    save("hills", (c, round(c * 0.3)), _hills)
    save("ground", (round(c * 0.25), round(c * 0.2)), _ground)
    flowers = root / "flowers"
    flowers.mkdir()
    for i in range(4):
        sway = (-1, 0, 1, 0)[i]
        _render((round(c * 0.25), round(c * 0.07)), smooth,
                lambda d, w, h, sway=sway: _flowers(d, w, h, sway)).save(flowers / f"{i + 1:04d}.png")

    ground_top = round(c * 0.8)
    meta = {
        "format": 1,
        "type": "scene",
        "name": "Meadow" if smooth else "Meadow (pixel)",
        "author": AUTHOR,
        "use": ["home", "runner"],
        "ground_y": ground_top + round(c * 0.02),
        "layers": [
            {"image": "sky", "scroll": 0},
            {"image": "clouds", "scroll": 0.1, "drift": round(c * 0.015, 1), "y": round(c * 0.08)},
            {"image": "hills", "scroll": 0.4, "repeat": True, "y": ground_top - round(c * 0.3) + round(c * 0.02)},
            {"image": "ground", "scroll": 1, "repeat": True, "y": ground_top},
            {"image": "flowers", "scroll": 1, "repeat": True, "y": ground_top - round(c * 0.06), "fps": 3},
        ],
        "night": {"sky": "sky_night"},
    }
    if not smooth:
        meta["scale"] = scale
    meta["sounds"] = {"music": "music"}
    _write_sounds(root, {"music": synth.music_home})
    (root / "pack.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
    return root


# Trigger to sound file. Animation names play when the animation starts, "step" is an event.
CHARACTER_SOUNDS = {
    "jump": "jump", "dash": "dash", "eat": "eat", "step": "step", "poked": "squeak", "hurt": "ko",
    "coin": "coin", "spring": "spring", "crate": "crate", "menu": "menu", "game_over": "game_over",
    "music_game": "music_game",
}


def _write_sounds(root: Path, sounds: dict[str, Callable[[], object]]) -> None:
    folder = root / audio.FOLDER
    folder.mkdir()
    for name, make in sounds.items():
        (folder / f"{name}.wav").write_bytes(audio.encode(make()))


def _render(size: tuple[int, int], smooth: bool, paint: Callable[[ImageDraw.ImageDraw, int, int], None]) -> Image.Image:
    k = SUPERSAMPLE if smooth else 1
    w, h = size[0] * k, size[1] * k
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    paint(ImageDraw.Draw(im), w, h)
    if smooth:
        im = im.convert("RGBa").resize(size, Image.Resampling.LANCZOS).convert("RGBA")
    return im


def _gradient(d: ImageDraw.ImageDraw, w: int, h: int, top: tuple, bottom: tuple) -> None:
    for y in range(h):
        t = y / max(1, h - 1)
        d.line((0, y, w, y), fill=tuple(round(a + (b - a) * t) for a, b in zip(top, bottom)))


def _night_sky(d: ImageDraw.ImageDraw, w: int, h: int) -> None:
    _gradient(d, w, h, NIGHT_TOP, NIGHT_BOTTOM)
    rng = random.Random(7)
    r = max(1, w // 300)
    for _ in range(60):
        x, y = rng.uniform(0, w), rng.uniform(0, h * 0.7)
        d.ellipse((x - r, y - r, x + r, y + r), fill=WHITE)


def _clouds(d: ImageDraw.ImageDraw, w: int, h: int) -> None:
    for cx in (0.15, 0.5, 0.82):
        x = cx * w
        for dx, dy, r in ((-0.06, 0.15, 0.32), (0.0, -0.05, 0.42), (0.06, 0.12, 0.34)):
            px, py, pr = x + dx * w, h * (0.55 + dy), h * r
            d.ellipse((px - pr * 1.6, py - pr, px + pr * 1.6, py + pr), fill=(255, 255, 255, 230))


def _hills(d: ImageDraw.ImageDraw, w: int, h: int) -> None:
    xs = list(range(0, w, max(1, w // 64))) + [w]
    points = [(x, h * (0.45 + 0.3 * math.sin(2 * math.pi * x / w * 2 + 0.8))) for x in xs]
    d.polygon([(0, h)] + points + [(w, h)], fill=HILL)


def _ground(d: ImageDraw.ImageDraw, w: int, h: int) -> None:
    d.rectangle((0, 0, w, h * 0.25), fill=GRASS)
    d.rectangle((0, h * 0.25, w, h), fill=DIRT)
    r = max(1, w // 40)
    for fx, fy in ((0.2, 0.5), (0.65, 0.7), (0.4, 0.85)):
        d.ellipse((fx * w - r, fy * h - r, fx * w + r, fy * h + r), fill=PEBBLE)


def _flowers(d: ImageDraw.ImageDraw, w: int, h: int, sway: int) -> None:
    lw = max(1, w // 60)
    for fx in (0.2, 0.55, 0.85):
        x = fx * w
        top = x + sway * lw
        d.line((x, h, top, h * 0.35), fill=STEM, width=lw)
        r = h * 0.18
        d.ellipse((top - r, h * 0.35 - r, top + r, h * 0.35 + r), fill=PETAL)


def _clear(root: Path) -> None:
    """Removes an earlier placeholder, but never a folder this module did not write."""
    if not root.exists():
        return
    manifest = root / "pack.json"
    try:
        ours = json.loads(manifest.read_text(encoding="utf-8")).get("author") == AUTHOR
    except (OSError, ValueError):
        ours = False
    if not ours:
        raise FileExistsError(f"{root} exists and is not a generated placeholder pack")
    shutil.rmtree(root)


def draw(pose: Pose, size: int, smooth: bool) -> Image.Image:
    k = SUPERSAMPLE if smooth else 1
    s = size * k
    im = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    bw, bh = 0.72 * s * pose.sx, 0.6 * s * pose.sy
    cx = s / 2 + pose.dx * s
    bottom = s * 0.97 - pose.lift * s
    top = bottom - bh
    d.ellipse((cx - bw / 2, top, cx + bw / 2, bottom), fill=BODY_HURT if pose.hurt else BODY)
    lw = max(1, round(s * 0.025))
    _eyes(d, pose, cx, top, bw, bh, s, lw)
    _mouth(d, pose, cx, top, bw, bh, lw)
    _extra(d, pose, cx, top, bw, s, lw)
    if smooth:
        im = im.convert("RGBa").resize((size, size), Image.Resampling.LANCZOS).convert("RGBA")
    return im


def _eyes(d: ImageDraw.ImageDraw, p: Pose, cx: float, top: float, bw: float, bh: float, s: float, lw: int) -> None:
    ey = top + bh * 0.38
    ew, eh = s * 0.07, s * 0.11
    for side in (-1, 1):
        x = cx + side * bw * 0.2 + p.look * bw * 0.08
        if p.eyes == "open":
            h = eh * (1 - p.blink)
            if h < lw * 1.5:
                d.line((x - ew / 2, ey, x + ew / 2, ey), fill=INK, width=lw)
            else:
                d.ellipse((x - ew / 2, ey - h / 2, x + ew / 2, ey + h / 2), fill=INK)
        elif p.eyes == "happy":
            d.arc((x - ew * 0.8, ey - eh * 0.3, x + ew * 0.8, ey + eh * 0.9), 200, 340, fill=INK, width=lw)
        elif p.eyes == "x":
            r = ew * 0.7
            d.line((x - r, ey - r, x + r, ey + r), fill=INK, width=lw)
            d.line((x - r, ey + r, x + r, ey - r), fill=INK, width=lw)
        elif p.eyes == "wide":
            r = ew * 0.9
            d.ellipse((x - r, ey - r * 1.2, x + r, ey + r * 1.2), fill=WHITE)
            d.ellipse((x - r * 0.5, ey - r * 0.5, x + r * 0.5, ey + r * 0.5), fill=INK)
        elif p.eyes == "spiral":
            r = ew * 0.9
            d.ellipse((x - r, ey - r, x + r, ey + r), outline=INK, width=lw)
            d.ellipse((x - r * 0.35, ey - r * 0.35, x + r * 0.35, ey + r * 0.35), fill=INK)


def _mouth(d: ImageDraw.ImageDraw, p: Pose, cx: float, top: float, bw: float, bh: float, lw: int) -> None:
    my = top + bh * 0.62
    mw = bw * 0.14
    if p.mouth == "smile":
        d.arc((cx - mw, my - mw, cx + mw, my + mw * 0.6), 20, 160, fill=INK, width=lw)
    elif p.mouth == "frown":
        d.arc((cx - mw, my, cx + mw, my + mw * 1.4), 200, 340, fill=INK, width=lw)
    elif p.mouth == "o":
        h = mw * (0.4 + p.mouth_open)
        d.ellipse((cx - mw * 0.55, my - h / 2, cx + mw * 0.55, my + h / 2), fill=INK)


def _extra(d: ImageDraw.ImageDraw, p: Pose, cx: float, top: float, bw: float, s: float, lw: int) -> None:
    if p.extra == "zzz":
        for i in range(3):
            t = (p.phase + i / 3) % 1
            z = s * (0.05 + 0.03 * t)
            x = cx + bw * 0.3 + t * s * 0.1
            y = max(s * 0.02, top - s * 0.05 - t * s * 0.22)
            d.line([(x, y), (x + z, y), (x, y + z), (x + z, y + z)], fill=WHITE, width=lw)
    elif p.extra == "heart":
        r = s * 0.035
        x = cx + bw * 0.3
        y = max(s * 0.02 + r, top - s * 0.04 - p.phase * s * 0.1)
        d.ellipse((x - 2 * r, y - r, x, y + r), fill=HEART)
        d.ellipse((x, y - r, x + 2 * r, y + r), fill=HEART)
        d.polygon([(x - 2 * r, y + r * 0.2), (x + 2 * r, y + r * 0.2), (x, y + r * 2.4)], fill=HEART)
    elif p.extra == "bang":
        x, y = cx + bw * 0.42, max(s * 0.03, top - s * 0.12)
        w = s * 0.03
        d.rectangle((x - w / 2, y, x + w / 2, y + s * 0.08), fill=ACCENT)
        d.ellipse((x - w / 2, y + s * 0.1, x + w / 2, y + s * 0.1 + w), fill=ACCENT)
    elif p.extra == "food":
        r = s * 0.06 * (1 - p.phase * 0.8)
        x, y = cx + bw * 0.3, top + s * 0.38
        d.ellipse((x - r, y - r, x + r, y + r), fill=ACCENT)
    elif p.extra == "sweat":
        r = s * 0.025
        x, y = cx + bw * 0.42, top + s * (0.05 + 0.08 * p.phase)
        d.ellipse((x - r, y - r, x + r, y + r), fill=WATER)
        d.polygon([(x - r, y), (x + r, y), (x, y - r * 2.2)], fill=WATER)
    elif p.extra == "speed":
        for i in range(3):
            y = top + s * (0.15 + 0.12 * i)
            x = s * 0.02 + (p.phase * s * 0.05)
            d.line((x, y, x + s * 0.12, y), fill=WHITE, width=lw)
    elif p.extra == "stars":
        for i in range(3):
            a = 2 * math.pi * (p.phase + i / 3)
            x = cx + math.cos(a) * bw * 0.35
            y = max(s * 0.06, top - s * 0.05 + math.sin(a) * s * 0.04)
            r = s * 0.035
            d.polygon([(x, y - r), (x + r * 0.4, y), (x, y + r), (x - r * 0.4, y)], fill=ACCENT)
            d.polygon([(x - r, y), (x, y - r * 0.4), (x + r, y), (x, y + r * 0.4)], fill=ACCENT)
