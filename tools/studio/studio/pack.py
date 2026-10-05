"""Loads a source pack folder and checks it against docs/pack-format.md."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from jsonschema import Draft202012Validator
from PIL import Image

from . import slots

FORMAT = 1
SCHEMA_PATH = Path(__file__).resolve().parent.parent / "schema" / "pack.schema.json"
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

    @property
    def id(self) -> str:
        return self.meta.get("id", self.root.name)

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

    problems = _schema_problems(meta)
    if problems:
        raise PackError(problems)
    if meta["type"] != "character":
        raise PackError(["scene packs are not supported yet"])
    if "id" not in meta and not NAME_RE.fullmatch(root.name):
        raise PackError([f"folder name {root.name!r} is not a valid id, set \"id\" in pack.json"])

    pack = SourcePack(root, meta, {})
    _scan_frames(pack, problems)
    if not problems:
        _check(pack, problems)
    if problems:
        raise PackError(problems)
    return pack


def _schema_problems(meta: dict) -> list[str]:
    validator = Draft202012Validator(json.loads(SCHEMA_PATH.read_text(encoding="utf-8")))
    problems = []
    for err in sorted(validator.iter_errors(meta), key=lambda e: [str(p) for p in e.absolute_path]):
        where = ".".join(str(p) for p in err.absolute_path) or "pack.json"
        problems.append(f"{where}: {err.message}")
    return problems


def _natural_key(path: Path) -> list:
    return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", path.name.lower())]


def _scan_frames(pack: SourcePack, problems: list[str]) -> None:
    settings = pack.meta.get("animations", {})
    for folder in sorted(p for p in pack.root.iterdir() if p.is_dir() and not p.name.startswith(".")):
        name = folder.name
        if name == "any" or not NAME_RE.fullmatch(name):
            problems.append(f"{name}/: folder names use lowercase letters, digits and underscores, and cannot be 'any'")
            continue
        frames = sorted((p for p in folder.iterdir() if p.suffix.lower() == ".png"), key=_natural_key)
        if not frames:
            problems.append(f"{name}/: no PNG frames")
            continue
        sizes = set()
        for frame in frames:
            try:
                with Image.open(frame) as im:
                    sizes.add(im.size)
            except OSError as e:
                problems.append(f"{name}/{frame.name}: cannot read ({e})")
        if len(sizes) > 1:
            listed = ", ".join(f"{w}x{h}" for w, h in sorted(sizes))
            problems.append(f"{name}/: frames differ in size ({listed})")
            continue
        if sizes:
            pack.animations[name] = Animation(name, frames, sizes.pop(), settings.get(name, {}))
    for name, entry in settings.items():
        if name not in pack.animations:
            pack.animations[name] = Animation(name, [], None, entry)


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
