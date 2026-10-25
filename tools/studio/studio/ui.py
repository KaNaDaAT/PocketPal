"""Pal Studio editor: a local web app over source pack folders. Run `studio.ps1 ui`."""

from __future__ import annotations

import contextlib
import io
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

from flask import Flask, abort, jsonify, render_template, request, send_file
from PIL import Image
from serial.tools import list_ports

from . import compile as compiler
from . import device, slots
from .__main__ import BUILD_DIR, REPO, SIM_PACKS, flash_packs
from .pack import NAME_RE, SCHEMA_PATH, PackError, _natural_key, load

PLACES = (
    ("Repository", REPO),
    ("Placeholder packs", REPO / "build" / "packs"),
    ("Home", Path.home()),
)
TRASH = ".trash"


class EditorError(Exception):
    pass


def _pack_root(value: str | None) -> Path:
    root = Path(value or "")
    if not (root / "pack.json").is_file():
        raise EditorError(f"{root} is not a pack folder (no pack.json)")
    return root


def _name(value: str | None) -> str:
    name = (value or "").strip()
    if name == "any" or not NAME_RE.fullmatch(name):
        raise EditorError("names use 1 to 31 lowercase letters, digits and underscores")
    return name


def _frames(folder: Path) -> list[Path]:
    return sorted((p for p in folder.iterdir() if p.suffix.lower() == ".png"), key=_natural_key)


def _asset(name: str, frames: list[Path]) -> dict:
    size = None
    if frames:
        with Image.open(frames[0]) as im:
            size = list(im.size)
    return {"name": name, "frames": len(frames), "size": size}


def _report(report: compiler.Report) -> dict:
    return {
        "pack_id": report.pack_id,
        "out_dir": str(report.out_dir),
        "ram_bytes": report.ram_bytes,
        "stored_bytes": report.stored_bytes,
        "warnings": report.warnings,
        "anims": [{"name": a.name, "frames": a.frames, "size": list(a.size), "groups": a.groups,
                   "ram_bytes": a.ram_bytes, "stored_bytes": a.stored_bytes, "compressed": a.compressed}
                  for a in report.anims],
    }


def scan(root: Path) -> dict:
    """Everything the editor shows about a pack. Unlike load(), it also opens packs with problems."""
    text = (root / "pack.json").read_text(encoding="utf-8")
    meta, error = None, None
    try:
        meta = json.loads(text)
        if not isinstance(meta, dict):
            meta, error = None, "pack.json must hold an object"
    except json.JSONDecodeError as e:
        error = f"pack.json line {e.lineno} column {e.colno}: {e.msg}"
    kind = (meta or {}).get("type")
    animations, images = [], []
    for path in sorted(root.iterdir(), key=lambda p: p.name):
        if path.name.startswith("."):
            continue
        if path.is_dir():
            (images if kind == "scene" else animations).append(_asset(path.name, _frames(path)))
        elif kind == "scene" and path.suffix.lower() == ".png":
            images.append(_asset(path.stem, [path]))
    if kind != "scene":
        known = {a["name"] for a in animations}
        animations += [_asset(n, []) for n in (meta or {}).get("animations", {}) if n not in known]
    problems, warnings = [], []
    if error:
        problems = [error]
    else:
        try:
            warnings = load(root).warnings
        except PackError as e:
            problems = e.problems
    return {
        "path": str(root),
        "id": (meta or {}).get("id") or root.name,
        "type": kind,
        "meta": meta,
        "text": text,
        "animations": sorted(animations, key=lambda a: a["name"]),
        "images": sorted(images, key=lambda a: a["name"]),
        "problems": problems,
        "warnings": warnings,
    }


def _trash(root: Path, path: Path) -> None:
    """Moves a file or folder into the pack's hidden .trash folder instead of deleting it."""
    target = root / TRASH / f"{path.name}-{time.strftime('%Y%m%d-%H%M%S')}"
    target.parent.mkdir(exist_ok=True)
    shutil.move(str(path), str(target))


def _captured(fn, *args) -> str:
    """Runs fn and returns what it printed."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        fn(*args)
    return out.getvalue()


def _schema_ref(root: Path) -> str:
    try:
        return os.path.relpath(SCHEMA_PATH, root).replace(os.sep, "/")
    except ValueError:
        return SCHEMA_PATH.as_uri()  # other drive


def create_app() -> Flask:
    here = Path(__file__).resolve().parent
    app = Flask(__name__, template_folder=str(here / "templates"), static_folder=str(here / "static"))
    app.json.sort_keys = False  # keep pack.json in the author's order

    @app.errorhandler(EditorError)
    @app.errorhandler(device.DeviceError)
    @app.errorhandler(PackError)
    @app.errorhandler(OSError)
    def failed(e):
        return jsonify({"error": str(e)}), 400

    @app.get("/")
    def index():
        return render_template("index.html")

    @app.get("/api/state")
    def api_state():
        return jsonify({
            "repo": str(REPO),
            "sim_packs": str(SIM_PACKS),
            "slots": {"home": slots.HOME, "runner": slots.RUNNER},
            "fallback": slots.BUILTIN_FALLBACK,
            "inputs": slots.INPUTS,
            "places": [{"label": label, "path": str(path)} for label, path in PLACES if path.is_dir()],
        })

    @app.get("/api/browse")
    def api_browse():
        path = Path(request.args.get("path") or REPO)
        if not path.is_dir():
            raise EditorError(f"{path} is not a folder")
        entries = []
        for p in sorted(path.iterdir(), key=lambda p: p.name.lower()):
            if not p.is_dir() or p.name.startswith((".", "__")):
                continue
            kind = None
            if (p / "pack.json").is_file():
                try:
                    kind = json.loads((p / "pack.json").read_text(encoding="utf-8")).get("type", "?")
                except (ValueError, AttributeError):
                    kind = "?"
            entries.append({"name": p.name, "path": str(p), "pack": kind})
        parent = path.parent if path.parent != path else None
        return jsonify({"path": str(path), "parent": str(parent) if parent else None,
                        "pack": (path / "pack.json").is_file(), "entries": entries})

    @app.get("/api/ports")
    def api_ports():
        ports = [{"device": p.device, "description": p.description, "board": p.vid == device.ESPRESSIF_VID}
                 for p in list_ports.comports()]
        return jsonify(sorted(ports, key=lambda p: not p["board"]))

    @app.post("/api/open")
    def api_open():
        return jsonify(scan(_pack_root(request.json.get("path"))))

    @app.get("/api/frame")
    def api_frame():
        try:
            root = _pack_root(request.args.get("path"))
            name = _name(request.args.get("name"))
            index = int(request.args.get("i", "0"))
        except (EditorError, ValueError):
            abort(404)
        folder = root / name
        frames = _frames(folder) if folder.is_dir() else [root / f"{name}.png"]
        if not 0 <= index < len(frames) or not frames[index].is_file():
            abort(404)
        return send_file(frames[index], mimetype="image/png", max_age=0)

    @app.post("/api/save")
    def api_save():
        root = _pack_root(request.json.get("path"))
        meta = request.json.get("meta")
        if not isinstance(meta, dict):
            raise EditorError("nothing to save")
        (root / "pack.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        return jsonify(scan(root))

    @app.post("/api/new-pack")
    def api_new_pack():
        parent = Path(request.json.get("parent") or "")
        pack_id = _name(request.json.get("id"))
        kind = request.json.get("type")
        name = (request.json.get("name") or "").strip() or pack_id
        if kind not in ("character", "scene"):
            raise EditorError("type is character or scene")
        if not parent.is_dir():
            raise EditorError(f"{parent} is not a folder")
        root = parent / pack_id
        if root.exists():
            raise EditorError(f"{root} already exists")
        root.mkdir()
        meta = {"$schema": _schema_ref(root), "format": 1, "type": kind, "name": name}
        if kind == "scene":
            meta["layers"] = []
        (root / "pack.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        return jsonify(scan(root))

    @app.post("/api/frames")
    def api_frames():
        """Stores uploaded PNGs as an animation or scene image. Replaced frames go to .trash."""
        root = _pack_root(request.form.get("path"))
        name = _name(request.form.get("name"))
        append = request.form.get("mode") == "append"
        files = sorted(request.files.getlist("files"), key=lambda f: _natural_key(Path(f.filename or "")))
        if not files:
            raise EditorError("pick at least one PNG")
        data = []
        for f in files:
            raw = f.read()
            try:
                with Image.open(io.BytesIO(raw)) as im:
                    if im.format != "PNG":
                        raise EditorError(f"{f.filename} is not a PNG")
            except OSError:
                raise EditorError(f"{f.filename} is not an image") from None
            data.append(raw)
        scene = json.loads((root / "pack.json").read_text(encoding="utf-8")).get("type") == "scene"
        folder, single = root / name, root / f"{name}.png"
        if scene and len(data) == 1 and not append and not folder.is_dir():
            if single.exists():
                _trash(root, single)
            single.write_bytes(data[0])
            return jsonify(scan(root))
        if single.exists():
            _trash(root, single)
        start = 1
        if folder.is_dir() and not append and _frames(folder):
            _trash(root, folder)
        elif folder.is_dir():
            start = len(_frames(folder)) + 1
        folder.mkdir(exist_ok=True)
        for i, raw in enumerate(data):
            (folder / f"{start + i:04d}.png").write_bytes(raw)
        return jsonify(scan(root))

    @app.post("/api/remove")
    def api_remove():
        """Moves an animation or image folder into the pack's .trash folder."""
        root = _pack_root(request.json.get("path"))
        name = _name(request.json.get("name"))
        targets = [p for p in (root / name, root / f"{name}.png") if p.exists()]
        for p in targets:
            _trash(root, p)
        return jsonify(scan(root))

    @app.post("/api/validate")
    def api_validate():
        return jsonify(scan(_pack_root(request.json.get("path"))))

    @app.post("/api/build")
    def api_build():
        root = _pack_root(request.json.get("path"))
        return jsonify(_report(compiler.build(load(root), BUILD_DIR / "compiled")))

    @app.post("/api/deploy")
    def api_deploy():
        root = _pack_root(request.json.get("path"))
        return jsonify(_report(compiler.build(load(root), SIM_PACKS)))

    @app.post("/api/flash")
    def api_flash():
        """Deploys the pack to the simulator, then writes all simulator packs to the board."""
        root = _pack_root(request.json.get("path"))
        compiler.build(load(root), SIM_PACKS)
        port = request.json.get("port") or None
        return jsonify({"log": _captured(flash_packs, [], port)})

    @app.post("/api/start-sim")
    def api_start_sim():
        exe = REPO / "sim" / "build" / "pocketpal_sim.exe"
        if not exe.is_file():
            raise EditorError("build the simulator first: sim\\build.ps1")
        env = dict(os.environ, PATH=os.environ.get("MSYS2_ROOT", r"C:\msys64") + r"\ucrt64\bin;" + os.environ["PATH"])
        proc = subprocess.Popen([str(exe)], cwd=str(exe.parent), env=env, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        return jsonify({"pid": proc.pid})

    @app.post("/api/reveal")
    def api_reveal():
        root = _pack_root(request.json.get("path"))
        target = root / (request.json.get("name") or "")
        if not target.exists():
            target = root
        if sys.platform == "win32":
            os.startfile(target)
        else:
            subprocess.Popen(["xdg-open", str(target)])
        return jsonify({})

    return app
