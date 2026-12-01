"""Example artwork for docs/make-your-own.md: plain PNGs, not packs, to build a pal and a background
from. Run: studio examples -o OUT"""

from __future__ import annotations

import math
import shutil
from pathlib import Path

from PIL import Image, ImageDraw

SS = 4  # drawn this many times larger, then scaled down for smooth edges
PAL = 200  # pal frame size
SCREEN = 466
GROUND_Y = 380  # where the garden's ground starts, the scene's ground_y

GREEN = (126, 200, 120, 255)
GREEN_DARK = (58, 118, 68, 255)
LEAF = (92, 176, 84, 255)
INK = (34, 40, 38, 255)
CHEEK = (236, 160, 150, 255)
SHINE = (186, 232, 178, 255)
WHITE = (255, 255, 255, 255)


def _canvas(w: int, h: int) -> tuple[Image.Image, ImageDraw.ImageDraw]:
    im = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)


def _done(im: Image.Image, w: int, h: int) -> Image.Image:
    return im.resize((w, h), Image.LANCZOS)


def _s(*values: float) -> list[float]:
    return [v * SS for v in values]


def _leaf(d: ImageDraw.ImageDraw, base: tuple[float, float], angle: float) -> None:
    """A stem and a leaf on top of the head, leaning by `angle` radians."""
    bx, by = base
    tip = (bx + math.sin(angle) * 22, by - math.cos(angle) * 22)
    d.line(_s(bx, by, *tip), fill=GREEN_DARK, width=4 * SS)
    # The leaf: a pointed shape along the stem direction, turned a little to the side.
    a = angle + 0.9
    ux, uy = math.sin(a), -math.cos(a)
    px, py = -uy, ux
    pts = []
    for i in range(21):
        t = i / 20
        along = t * 34
        wide = math.sin(t * math.pi) * 11
        pts.append((tip[0] + ux * along + px * wide, tip[1] + uy * along + py * wide))
    for i in range(20, -1, -1):
        t = i / 20
        along = t * 34
        wide = math.sin(t * math.pi) * 11
        pts.append((tip[0] + ux * along - px * wide, tip[1] + uy * along - py * wide))
    d.polygon([(x * SS, y * SS) for x, y in pts], fill=LEAF, outline=GREEN_DARK, width=2 * SS)


def sprout(squash: float = 0.0, lift: float = 0.0, sway: float = 0.0, eyes: str = "open",
           mouth: str = "smile") -> Image.Image:
    """One frame of Sprout. squash -1 to 1 flattens or stretches, lift raises it off the ground in
    pixels, eyes is open, closed or happy, mouth is smile or open."""
    im, d = _canvas(PAL, PAL)
    bottom = PAL - 4 - lift
    w = 124 * (1 + 0.06 * squash)
    h = 112 * (1 - 0.06 * squash)
    cx = PAL / 2
    top = bottom - h
    if lift < 1:
        for fx in (cx - 26, cx + 26):  # feet on the ground
            d.ellipse(_s(fx - 15, bottom - 10, fx + 15, bottom + 2), fill=GREEN_DARK)
    else:
        for fx in (cx - 22, cx + 22):  # dangling while in the air
            d.ellipse(_s(fx - 12, bottom - 6, fx + 12, bottom + 8), fill=GREEN_DARK)
    _leaf(d, (cx + 4, top + 4), sway)
    d.ellipse(_s(cx - w / 2, top, cx + w / 2, bottom), fill=GREEN, outline=GREEN_DARK, width=3 * SS)
    d.ellipse(_s(cx - w / 2 + 16, top + 14, cx - w / 2 + 40, top + 30), fill=SHINE)

    ey = top + h * 0.45
    for ex in (cx - 22, cx + 22):
        if eyes == "open":
            d.ellipse(_s(ex - 7, ey - 10, ex + 7, ey + 10), fill=INK)
            d.ellipse(_s(ex - 3, ey - 7, ex + 2, ey - 2), fill=WHITE)
        elif eyes == "closed":
            d.line(_s(ex - 8, ey + 2, ex + 8, ey + 2), fill=INK, width=3 * SS)
        else:  # happy: upside-down arcs
            d.arc(_s(ex - 9, ey - 6, ex + 9, ey + 10), 200, 340, fill=INK, width=3 * SS)
    for chx in (cx - 40, cx + 40):
        d.ellipse(_s(chx - 9, ey + 10, chx + 9, ey + 20), fill=CHEEK)
    my = ey + 18
    if mouth == "open":
        d.chord(_s(cx - 10, my - 6, cx + 10, my + 12), 0, 180, fill=(150, 50, 60, 255), outline=INK, width=2 * SS)
    else:
        d.arc(_s(cx - 9, my - 8, cx + 9, my + 6), 20, 160, fill=INK, width=3 * SS)
    return _done(im, PAL, PAL)


def idle_frames() -> list[Image.Image]:
    """8 frames of breathing and a leaf that sways, with a blink near the end."""
    frames = []
    for i in range(8):
        t = i / 8 * 2 * math.pi
        frames.append(sprout(squash=math.sin(t), sway=math.sin(t) * 0.25,
                             eyes="closed" if i == 6 else "open"))
    return frames


def happy_frames() -> list[Image.Image]:
    """6 frames of a little jump with happy eyes."""
    steps = [(0.8, 0), (-0.6, 14), (-0.3, 30), (-0.3, 30), (-0.6, 14), (0.8, 0)]
    return [sprout(squash=sq, lift=lift, sway=-0.3 if lift else 0.2, eyes="happy", mouth="open")
            for sq, lift in steps]


def garden() -> Image.Image:
    """The full background: sky, sun, hills and the ground from GROUND_Y down."""
    im, d = _canvas(SCREEN, SCREEN)
    top, bottom = (138, 196, 245), (222, 240, 255)
    for y in range(GROUND_Y * SS):
        t = y / (GROUND_Y * SS)
        d.line((0, y, SCREEN * SS, y), fill=tuple(round(a + (b - a) * t) for a, b in zip(top, bottom)) + (255,))
    for r, alpha in ((60, 50), (46, 90), (34, 255)):
        glow = Image.new("RGBA", im.size, (0, 0, 0, 0))  # drawn apart and blended, ImageDraw would replace
        ImageDraw.Draw(glow).ellipse(_s(340 - r, 96 - r, 340 + r, 96 + r), fill=(255, 226, 120, alpha))
        im.alpha_composite(glow)
    d.ellipse(_s(-80, 300, 260, 470), fill=(150, 205, 140, 255))
    d.ellipse(_s(180, 290, 560, 480), fill=(132, 192, 124, 255))
    d.rectangle(_s(0, GROUND_Y, SCREEN, SCREEN), fill=(98, 168, 80, 255))
    d.rectangle(_s(0, GROUND_Y, SCREEN, GROUND_Y + 6), fill=(126, 196, 98, 255))
    flowers = [(70, 400, (250, 240, 120)), (150, 420, (250, 160, 190)), (300, 410, (255, 255, 255)),
               (390, 428, (250, 240, 120)), (230, 440, (250, 160, 190))]
    for x, y, color in flowers:
        for a in range(5):
            ang = a / 5 * 2 * math.pi
            px, py = x + math.cos(ang) * 5, y + math.sin(ang) * 5
            d.ellipse(_s(px - 4, py - 4, px + 4, py + 4), fill=color + (255,))
        d.ellipse(_s(x - 3, y - 3, x + 3, y + 3), fill=(240, 180, 60, 255))
    return _done(im, SCREEN, SCREEN)


def clouds() -> Image.Image:
    """A wide strip of clouds on transparent ground, for a layer that drifts."""
    w, h = 700, 140
    im, d = _canvas(w, h)
    for cx, cy, k in ((110, 70, 1.0), (380, 50, 0.8), (590, 85, 1.1)):
        for dx, dy, r in ((-34, 8, 26), (-8, -10, 34), (26, 0, 28), (48, 12, 20), (0, 16, 26)):
            x, y, rr = cx + dx * k, cy + dy * k, r * k
            d.ellipse(_s(x - rr, y - rr, x + rr, y + rr), fill=(255, 255, 255, 235))
    return _done(im, w, h)


def board_view() -> Image.Image:
    """Sprout in its garden on the round screen, as the board shows it."""
    scene = garden().convert("RGBA")
    scene.alpha_composite(clouds(), (-40, 30))
    pal = idle_frames()[0]
    scene.alpha_composite(pal, (SCREEN // 2 - pal.width // 2, GROUND_Y - pal.height))
    mask = Image.new("L", (SCREEN, SCREEN), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, SCREEN - 1, SCREEN - 1), fill=255)
    round_ = Image.new("RGBA", (SCREEN, SCREEN), (0, 0, 0, 0))
    round_.paste(scene, (0, 0), mask)
    return round_


def generate(out: Path) -> Path:
    """Writes sprout/idle, sprout/happy and garden/ into `out`, replacing earlier copies."""
    out = Path(out)
    for name in ("sprout", "garden"):
        shutil.rmtree(out / name, ignore_errors=True)
    for anim, frames in (("idle", idle_frames()), ("happy", happy_frames())):
        folder = out / "sprout" / anim
        folder.mkdir(parents=True)
        for i, frame in enumerate(frames, 1):
            frame.save(folder / f"{anim}_{i:02d}.png")
    (out / "garden").mkdir(parents=True)
    garden().save(out / "garden" / "garden.png")
    clouds().save(out / "garden" / "clouds.png")
    return out
