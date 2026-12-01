"""Loads a source pack folder and checks it against docs/pack-format.md."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from jsonschema import Draft202012Validator
from PIL import Image

from . import audio, slots

FORMAT = 1
from .paths import SCHEMA_PATH  # noqa: E402,F401  (re-exported)
NAME_RE = re.compile(r"^[a-z0-9_]{1,31}$")


class PackError(Exception):
    """The pack cannot be used. Carries every problem found, not just the first."""

    def __init__(self, problems: list[str]):
        super().__init__("\n".join(problems))
        self.problems = problems


@dataclass
class Animation:
    name: str
    frames: list[Path]
    size: tuple[int, int] | None
    settings: dict


@dataclass
class SourcePack:
    root: Path
    meta: dict
    animations: dict[str, Animation]
    warnings: list[str] = field(default_factory=list)
    images: dict[str, Animation] = field(default_factory=dict)
    sounds: dict[str, Path] = field(default_factory=dict)

    @property
    def id(self) -> str:
        return self.meta.get("id", self.root.name)

    @property
    def type(self) -> str:
        return self.meta["type"]

    def resolve(self, name: str) -> str | None:
        """Name of the animation with frames that plays for `name`, or None if there is none."""
        return _resolve(self.animations, name, ())


def load(root: Path) -> SourcePack:
    root = Path(root)
    manifest = root / "pack.json"
    if not manifest.is_file():
        raise PackError([f"{root}: no pack.json"])
    try:
        meta = json.loads(manifest.read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        raise PackError([f"pack.json line {e.lineno} column {e.colno}: {e.msg}"]) from None
    if not isinstance(meta, dict):
        raise PackError(["pack.json: must be an object"])
    fmt = meta.get("format")
    if isinstance(fmt, int) and fmt > FORMAT:
        raise PackError([f"pack.json: format {fmt} is newer than this tool knows ({FORMAT})"])

    problems = _type_problems(meta) or _schema_problems(meta)
    if problems:
        raise PackError(problems)
    if "id" not in meta and not NAME_RE.fullmatch(root.name):
        raise PackError([f"folder name {root.name!r} is not a valid id, set \"id\" in pack.json"])

    pack = SourcePack(root, meta, {}, sounds=audio.scan(root))
    if pack.type == "scene":
        _scan_images(pack, problems)
        if not problems:
            _check_scene(pack, problems)
    else:
        _scan_frames(pack, problems)
        if not problems:
            _check(pack, problems)
    _check_sounds(pack, problems)
    if problems:
        raise PackError(problems)
    return pack


def _check_sounds(pack: SourcePack, problems: list[str]) -> None:
    triggers = pack.meta.get("sounds", {})
    events = {e for a in pack.animations.values() for e in a.settings.get("events", {}).values()}
    known = set(pack.animations) | set(slots.ALL) | events | set(slots.SOUND_TRIGGERS)
    for trigger, name in triggers.items():
        if name not in pack.sounds:
            problems.append(f"sounds.{trigger}: {audio.FOLDER}/{name}.wav does not exist")
            continue
        if trigger not in known:
            pack.warnings.append(f"sounds.{trigger}: no animation, event or game trigger has this name")
        try:
            seconds = audio.duration(pack.sounds[name])
        except Exception as e:  # wave raises several unrelated types for broken files
            problems.append(f"{audio.FOLDER}/{name}.wav: not a PCM WAV file ({e})")
            continue
        if not trigger.startswith(audio.MUSIC_PREFIX) and seconds > audio.LONG_EFFECT_S:
            pack.warnings.append(f"sounds.{trigger}: {seconds:.1f} s is long for an effect, effects stay in RAM")
    for name in sorted(set(pack.sounds) - set(triggers.values())):
        pack.warnings.append(f"{audio.FOLDER}/{name}.wav: no trigger plays it")


CHARACTER_ONLY = ("animations", "transitions", "reactions", "anchor", "hitbox", "load", "faces")
SCENE_ONLY = ("use", "ground_y", "layers", "night")


def _type_problems(meta: dict) -> list[str]:
    """Fields of the other pack type. The schema forbids them too, but its errors do not name the field."""
    other = {"character": SCENE_ONLY, "scene": CHARACTER_ONLY}.get(meta.get("type"), ())
    return [f"{key}: not allowed in a {meta['type']} pack" for key in other if key in meta]


def _schema_problems(meta: dict) -> list[str]:
    validator = Draft202012Validator(json.loads(SCHEMA_PATH.read_text(encoding="utf-8")))
    problems = []
    for err in sorted(validator.iter_errors(meta), key=lambda e: [str(p) for p in e.absolute_path]):
        where = ".".join(str(p) for p in err.absolute_path) or "pack.json"
        problems.append(f"{where}: {err.message}")
    return problems


def _natural_key(path: Path) -> list:
    return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", path.name.lower())]


def _frame_size(where: str, frames: list[Path], problems: list[str]) -> tuple[int, int] | None:
    """The size all frames share, or None after recording why there is none."""
    sizes = set()
    for frame in frames:
        try:
            with Image.open(frame) as im:
                sizes.add(im.size)
        except OSError as e:
            problems.append(f"{where}{frame.name}: cannot read ({e})")
            return None
    if len(sizes) > 1:
        listed = ", ".join(f"{w}x{h}" for w, h in sorted(sizes))
        problems.append(f"{where}: frames differ in size ({listed})")
        return None
    return sizes.pop()


def _folder_frames(folder: Path, problems: list[str]) -> list[Path]:
    frames = sorted((p for p in folder.iterdir() if p.suffix.lower() == ".png"), key=_natural_key)
    if not frames:
        problems.append(f"{folder.name}/: no PNG frames")
    return frames


def _valid_name(name: str, where: str, problems: list[str]) -> bool:
    if name == "any" or not NAME_RE.fullmatch(name):
        problems.append(f"{where}: names use lowercase letters, digits and underscores, and cannot be 'any'")
        return False
    return True


def _scan_frames(pack: SourcePack, problems: list[str]) -> None:
    settings = pack.meta.get("animations", {})
    for folder in sorted(p for p in pack.root.iterdir() if p.is_dir() and not p.name.startswith(".")):
        name = folder.name
        if name == audio.FOLDER:
            continue
        if not _valid_name(name, f"{name}/", problems):
            continue
        frames = _folder_frames(folder, problems)
        size = _frame_size(f"{name}/", frames, problems) if frames else None
        if size:
            pack.animations[name] = Animation(name, frames, size, settings.get(name, {}))
    for name, entry in settings.items():
        if name not in pack.animations:
            pack.animations[name] = Animation(name, [], None, entry)


def _scan_images(pack: SourcePack, problems: list[str]) -> None:
    """Scene images: <name>.png, or a <name>/ folder of frames for an animated layer."""
    for path in sorted(p for p in pack.root.iterdir() if not p.name.startswith(".")):
        if path.name == audio.FOLDER:
            continue
        if path.is_dir():
            name, frames = path.name, _folder_frames(path, problems)
        elif path.suffix.lower() == ".png":
            name, frames = path.stem, [path]
        else:
            continue
        if not _valid_name(name, path.name, problems) or not frames:
            continue
        if name in pack.images:
            problems.append(f"{name}: both {name}.png and {name}/ exist")
            continue
        size = _frame_size(path.name, frames, problems)
        if size:
            pack.images[name] = Animation(name, frames, size, {})


def _check_scene(pack: SourcePack, problems: list[str]) -> None:
    images = pack.images
    used = set()
    for i, layer in enumerate(pack.meta["layers"]):
        name = layer["image"]
        used.add(name)
        if name not in images:
            problems.append(f"layers[{i}]: image {name!r} does not exist")
        elif len(images[name].frames) == 1 and ("fps" in layer or "loop" in layer):
            pack.warnings.append(f"layers[{i}]: {name} has one frame, so fps and loop are ignored")
    for day, night in pack.meta.get("night", {}).items():
        used.add(night)
        if day not in {layer["image"] for layer in pack.meta["layers"]}:
            problems.append(f"night.{day}: no layer uses {day!r}")
        elif night not in images:
            problems.append(f"night.{day}: image {night!r} does not exist")
        elif day in images and images[day].size != images[night].size:
            problems.append(f"night.{day}: {night!r} must be the same size as {day!r}")
        elif day in images and len(images[day].frames) != len(images[night].frames):
            problems.append(f"night.{day}: {night!r} must have as many frames as {day!r}")
    for name in sorted(set(images) - used):
        pack.warnings.append(f"{name}: image is not used by any layer")


def _resolve(animations: dict[str, Animation], name: str, seen: tuple[str, ...]) -> str | None:
    if name in seen:
        return None
    anim = animations.get(name)
    if anim is not None and anim.frames:
        return name
    explicit = anim.settings.get("fallback") if anim is not None else None
    if explicit:
        return _resolve(animations, explicit, (*seen, name))
    if name not in slots.ALL:
        return None
    builtin = animations.get(slots.BUILTIN_FALLBACK.get(name, ""))
    if builtin is not None and builtin.frames:
        return builtin.name
    idle = animations.get("idle")
    return "idle" if idle is not None and idle.frames else None


def _check(pack: SourcePack, problems: list[str]) -> None:
    anims = pack.animations
    idle = anims.get("idle")
    if idle is None or not idle.frames:
        problems.append("idle: required, add an idle/ folder with frames")
        return

    for name, anim in anims.items():
        s = anim.settings
        if not anim.frames:
            if "fallback" in s:
                if pack.resolve(name) is None:
                    problems.append(f"{name}: fallback does not lead to an animation with frames")
            elif name in slots.ALL:
                pack.warnings.append(f"{name}: no frames, uses {pack.resolve(name)}")
            else:
                problems.append(f"{name}: no frames folder and no fallback")
            continue

        count = len(anim.frames)
        if "fallback" in s:
            pack.warnings.append(f"{name}: has frames, so its fallback is ignored")
        if "durations_ms" in s and len(s["durations_ms"]) != count:
            problems.append(f"{name}: {len(s['durations_ms'])} durations but {count} frames")
        for frame in s.get("events", {}):
            if int(frame) > count:
                problems.append(f"{name}: event on frame {frame}, but there are only {count} frames")
        if "next" in s and pack.resolve(s["next"]) is None:
            problems.append(f"{name}: next {s['next']!r} does not exist")
        random = s.get("random")
        if random:
            if not s.get("loop"):
                problems.append(f"{name}: random needs \"loop\": true")
            low, high = random["every_s"]
            if low > high:
                problems.append(f"{name}: random every_s minimum is above the maximum")
            for pick in random["pick"]:
                if pack.resolve(pick) is None:
                    problems.append(f"{name}: random pick {pick!r} does not exist")

    for name, target in pack.meta.get("reactions", {}).items():
        if target is not None and pack.resolve(target) is None:
            problems.append(f"reactions.{name}: {target!r} does not exist")

    states = set(anims) | set(slots.ALL)
    for i, t in enumerate(pack.meta.get("transitions", [])):
        where = f"transitions[{i}]"
        if t["from"] == "any" and t["to"] == "any":
            problems.append(f"{where}: from and to cannot both be any")
        for key in ("from", "to"):
            if t[key] != "any" and t[key] not in states:
                problems.append(f"{where}: unknown {key} {t[key]!r}")
        via = pack.resolve(t["via"])
        if via is None:
            problems.append(f"{where}: via {t['via']!r} does not exist")
        elif anims[via].settings.get("loop"):
            problems.append(f"{where}: via {t['via']!r} loops, so it would never finish")
