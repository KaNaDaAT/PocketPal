"""Compiles a checked source pack into the device format (docs/pack-format.md)."""

from __future__ import annotations

import json
import shutil
import struct
from dataclasses import dataclass, field
from pathlib import Path

import lz4.block
import numpy as np
from PIL import Image

from . import audio, slots
from .pack import FORMAT, SourcePack

MAGIC = b"PPAN"
BIN_VERSION = 1
COLOR_RGB565A8 = 1
FLAG_LZ4 = 1
HEADER = struct.Struct("<4sHHHHBBH")
FRAME = struct.Struct("<HHHHII")

SCREEN_PX = 466
MIN_LZ4_SAVING = 0.1
RAM_BUDGET = 4 * 1024 * 1024
HOME_MAX_PX = 300
RUNNER_PX = (100, 140)
DEFAULT_FPS = 12


@dataclass
class AnimReport:
    name: str
    frames: int
    size: tuple[int, int]
    groups: list[str]
    ram_bytes: int
    stored_bytes: int
    compressed: bool


@dataclass
class Report:
    pack_id: str
    out_dir: Path
    anims: list[AnimReport] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)
    sounds: dict[str, int] = field(default_factory=dict)  # file name to compiled bytes

    @property
    def ram_bytes(self) -> int:
        return sum(a.ram_bytes for a in self.anims)

    @property
    def stored_bytes(self) -> int:
        return sum(a.stored_bytes for a in self.anims)


@dataclass
class Frame:
    x: int
    y: int
    w: int
    h: int
    data: bytes


def build(pack: SourcePack, out_root: Path) -> Report:
    """Writes <out_root>/<id>/ and replaces an older copy only once the new one is complete."""
    out_root = Path(out_root)
    out_root.mkdir(parents=True, exist_ok=True)
    dest = out_root / pack.id
    tmp = out_root / f".{pack.id}.tmp"
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir()

    report = Report(pack.id, dest, warnings=list(pack.warnings))
    meta = pack.meta
    scale = meta.get("scale", 1)
    nearest = meta.get("filter", "nearest" if scale > 1 else "linear") == "nearest"
    manifest = {
        "format": FORMAT,
        "type": pack.type,
        "id": pack.id,
        "name": meta["name"],
        "author": meta.get("author", ""),
        "scale": scale,
        "filter": "nearest" if nearest else "linear",
    }
    if pack.type == "scene":
        manifest.update(_scene(pack, tmp, report, nearest))
    else:
        manifest.update(_character(pack, tmp, report, nearest))
    if meta.get("sounds"):
        manifest["sounds"] = _sounds(pack, tmp, report)
    (tmp / "manifest.json").write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8")

    if pack.type == "character" and report.ram_bytes > RAM_BUDGET:
        report.warnings.append(
            f"needs {report.ram_bytes / 2**20:.1f} MB fully decoded, more than the {RAM_BUDGET // 2**20} MB budget"
        )
    if dest.exists():
        shutil.rmtree(dest)
    tmp.rename(dest)
    return report


def _character(pack: SourcePack, tmp: Path, report: Report, nearest: bool) -> dict:
    meta = pack.meta
    scale = meta.get("scale", 1)
    resize = meta.get("resize", 1)
    (tmp / "anim").mkdir()
    groups = _groups(pack)
    entries = {}
    for name, anim in sorted(pack.animations.items()):
        if not anim.frames:
            continue
        if not groups[name]:
            report.warnings.append(f"{name}: never played (not a slot and not referenced)")
        frames, size = _load_frames(anim.frames, resize, nearest)
        stored, compressed = _write_bin(tmp / "anim" / f"{name}.bin", size, frames)
        ram = sum(len(f.data) for f in frames)
        entries[name] = _entry(pack, anim.settings, name, frames, size, resize, sorted(groups[name]), ram, stored)
        report.anims.append(AnimReport(name, len(frames), size, sorted(groups[name]), ram, stored, compressed))
        _check_size(report, name, size, scale, groups[name])
    return {
        "load": meta.get("load", "auto"),
        "faces": meta.get("faces", "right"),
        "animations": entries,
        "aliases": _aliases(pack),
        "transitions": [
            {"from": t["from"], "to": t["to"], "via": pack.resolve(t["via"])}
            for t in meta.get("transitions", [])
        ],
        "reactions": meta.get("reactions", {}),
    }


def _scene(pack: SourcePack, tmp: Path, report: Report, nearest: bool) -> dict:
    meta = pack.meta
    scale = meta.get("scale", 1)
    resize = meta.get("resize", 1)
    night = meta.get("night", {})
    (tmp / "img").mkdir()

    images = {}
    for name in sorted({layer["image"] for layer in meta["layers"]} | set(night.values())):
        frames, size = _load_frames(pack.images[name].frames, resize, nearest)
        stored, compressed = _write_bin(tmp / "img" / f"{name}.bin", size, frames)
        ram = sum(len(f.data) for f in frames)
        images[name] = {"frames": len(frames), "size": list(size), "ram_bytes": ram, "stored_bytes": stored}
        report.anims.append(AnimReport(name, len(frames), size, ["scene"], ram, stored, compressed))

    fps = meta.get("fps", DEFAULT_FPS)
    layers = []
    for layer in meta["layers"]:
        count = images[layer["image"]]["frames"]
        entry = {
            "image": layer["image"],
            "scroll": layer.get("scroll", 0),
            "drift": layer.get("drift", 0) * resize,
            "repeat": layer.get("repeat", False),
            "y": round(layer.get("y", 0) * resize),
            "durations_ms": [max(1, round(1000 / layer.get("fps", fps)))] * count,
            "loop": layer.get("loop", True),
        }
        if layer["image"] in night:
            entry["night"] = night[layer["image"]]
        layers.append(entry)

    out = {"use": meta.get("use", ["home", "runner"]), "images": images, "layers": layers}
    canvas = SCREEN_PX / scale
    if "ground_y" in meta:
        out["ground_y"] = round(meta["ground_y"] * resize)
        if not 0 < out["ground_y"] <= canvas:
            report.warnings.append(f"ground_y {out['ground_y']} is outside the {canvas:.0f} px tall scene")
    return out


def _sounds(pack: SourcePack, tmp: Path, report: Report) -> dict:
    """Converts the sounds that triggers use into snd/<name>.wav."""
    (tmp / "snd").mkdir()
    triggers = pack.meta["sounds"]
    for name in sorted(set(triggers.values())):
        data = audio.convert(pack.sounds[name])
        (tmp / "snd" / f"{name}.wav").write_bytes(data)
        report.sounds[name] = len(data)
    return dict(triggers)


def _load_frames(paths: list[Path], resize: float, nearest: bool) -> tuple[list[Frame], tuple[int, int]]:
    frames = []
    size = (0, 0)
    for path in paths:
        with Image.open(path) as src:
            im = src.convert("RGBA")
        if resize != 1:
            target = (max(1, round(im.width * resize)), max(1, round(im.height * resize)))
            if nearest:
                im = im.resize(target, Image.Resampling.NEAREST)
            else:
                im = im.convert("RGBa").resize(target, Image.Resampling.LANCZOS).convert("RGBA")
        size = im.size
        frames.append(_encode(im))
    return frames, size


def _encode(im: Image.Image) -> Frame:
    """Trims to the opaque bounding box and converts to LVGL RGB565A8 (color plane, then alpha)."""
    px = np.asarray(im)
    ys, xs = np.nonzero(px[:, :, 3])
    if len(xs) == 0:
        return Frame(0, 0, 0, 0, b"")
    x0, x1, y0, y1 = int(xs.min()), int(xs.max()) + 1, int(ys.min()), int(ys.max()) + 1
    crop = px[y0:y1, x0:x1].astype(np.uint16)
    r, g, b, a = crop[..., 0], crop[..., 1], crop[..., 2], crop[..., 3]
    color = (((r * 31 + 127) // 255) << 11) | (((g * 63 + 127) // 255) << 5) | ((b * 31 + 127) // 255)
    color[a == 0] = 0
    data = color.astype("<u2").tobytes() + a.astype(np.uint8).tobytes()
    return Frame(x0, y0, x1 - x0, y1 - y0, data)


def _write_bin(path: Path, size: tuple[int, int], frames: list[Frame]) -> tuple[int, bool]:
    """Writes one animation file. Returns its size and whether LZ4 was used."""
    packed = [lz4.block.compress(f.data, mode="high_compression", compression=12, store_size=False) if f.data else b""
              for f in frames]
    raw_total = sum(len(f.data) for f in frames)
    compressed = raw_total > 0 and sum(map(len, packed)) <= raw_total * (1 - MIN_LZ4_SAVING)
    payloads = packed if compressed else [f.data for f in frames]

    offset = HEADER.size + FRAME.size * len(frames)
    table = []
    for f, payload in zip(frames, payloads):
        table.append(FRAME.pack(f.x, f.y, f.w, f.h, offset, len(payload)))
        offset += len(payload)
    header = HEADER.pack(MAGIC, BIN_VERSION, len(frames), size[0], size[1], COLOR_RGB565A8,
                         FLAG_LZ4 if compressed else 0, 0)
    path.write_bytes(header + b"".join(table) + b"".join(payloads))
    return offset, compressed


def _entry(pack: SourcePack, s: dict, name: str, frames: list[Frame], size: tuple[int, int], resize: float,
           groups: list[str], ram: int, stored: int) -> dict:
    fps = s.get("fps", pack.meta.get("fps", DEFAULT_FPS))
    durations = s.get("durations_ms") or [max(1, round(1000 / fps))] * len(frames)
    anchor = s.get("anchor", pack.meta.get("anchor"))
    anchor = [round(v * resize) for v in anchor] if anchor else [size[0] // 2, size[1]]
    hitbox = s.get("hitbox", pack.meta.get("hitbox"))
    if hitbox:
        hitbox = [round(v * resize) for v in hitbox]
    else:
        first = frames[0]
        hitbox = [first.x, first.y, first.w, first.h] if first.w else [0, 0, size[0], size[1]]

    entry = {
        "file": f"anim/{name}.bin",
        "frames": len(frames),
        "size": list(size),
        "durations_ms": durations,
        "loop": s.get("loop", False),
        "interruptible": s.get("interruptible", True),
        "anchor": anchor,
        "hitbox": hitbox,
        "groups": groups,
        "ram_bytes": ram,
        "stored_bytes": stored,
    }
    if "next" in s:
        entry["next"] = pack.resolve(s["next"])
    if "random" in s:
        low, high = s["random"]["every_s"]
        entry["random"] = {
            "every_ms": [round(low * 1000), round(high * 1000)],
            "pick": [[pack.resolve(n), w] for n, w in s["random"]["pick"].items()],
        }
    if "events" in s:
        entry["events"] = sorted([int(frame) - 1, event] for frame, event in s["events"].items())
    return entry


def _aliases(pack: SourcePack) -> dict[str, str]:
    """Every slot or fallback entry without frames, mapped to the animation that plays instead."""
    names = set(slots.ALL) | {n for n, a in pack.animations.items() if not a.frames}
    aliases = {}
    for name in sorted(names):
        target = pack.resolve(name)
        if target and target != name:
            aliases[name] = target
    return aliases


def _groups(pack: SourcePack) -> dict[str, set[str]]:
    """Which screens need each animation, following next, random picks and transitions."""
    anims = pack.animations
    groups: dict[str, set[str]] = {name: set() for name, a in anims.items() if a.frames}

    def mark(name: str, group: str) -> None:
        target = pack.resolve(name)
        if target is None or group in groups[target]:
            return
        groups[target].add(group)
        s = anims[target].settings
        if "next" in s:
            mark(s["next"], group)
        for pick in s.get("random", {}).get("pick", {}):
            mark(pick, group)

    for group, names in slots.GROUPS.items():
        for name in names:
            mark(name, group)
    for target in pack.meta.get("reactions", {}).values():
        if target:
            mark(target, "home")
    for t in pack.meta.get("transitions", []):
        for end in (t["from"], t["to"]):
            if end == "any":
                continue
            ends = {g for g, names in slots.GROUPS.items() if end in names}
            target = pack.resolve(end)
            for group in ends | (groups.get(target, set()) if target else set()):
                mark(t["via"], group)
    return groups


def _check_size(report: Report, name: str, size: tuple[int, int], scale: int, groups: set[str]) -> None:
    px = max(size) * scale
    if "home" in groups and px > HOME_MAX_PX:
        report.warnings.append(f"{name}: {px} px on screen, home animations should stay under {HOME_MAX_PX}")
    if "runner" in groups and not RUNNER_PX[0] <= px <= RUNNER_PX[1]:
        report.warnings.append(f"{name}: {px} px on screen, runner animations should be {RUNNER_PX[0]} to {RUNNER_PX[1]}")
