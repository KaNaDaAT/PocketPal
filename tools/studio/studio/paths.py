"""Where Pal Studio keeps its files: in the source checkout, or, for the packaged exe, in the
folder next to it when that has a Packs folder and is writable, else in Documents\\PocketPal."""

from __future__ import annotations

import os
import shutil
import sys
from pathlib import Path

FROZEN = bool(getattr(sys, "frozen", False))
PACKAGE = Path(__file__).resolve().parent
SCHEMA_PATH = PACKAGE.parent / "schema" / "pack.schema.json"


def _documents() -> Path:
    docs = Path.home() / "Documents"
    return docs if docs.is_dir() else Path.home()


REPO: Path | None = None if FROZEN else PACKAGE.parents[2]
EXE_DIR: Path | None = Path(sys.executable).resolve().parent if FROZEN else None


def _writable(folder: Path) -> bool:
    probe = folder / ".pocketpal-write-test"
    try:
        probe.write_bytes(b"")
        probe.unlink()
        return True
    except OSError:
        return False


def _home() -> Path:
    if os.environ.get("POCKETPAL_HOME"):
        return Path(os.environ["POCKETPAL_HOME"])
    if REPO:
        return REPO
    if (EXE_DIR / "Packs").is_dir() and _writable(EXE_DIR):
        return EXE_DIR  # portable: the exe ships with a Packs folder next to it
    return _documents() / "PocketPal"  # installed somewhere read-only, such as Program Files


HOME = _home()

if REPO:
    SIM_PACKS = REPO / "sim" / "storage" / "packs"
    BUILD_DIR = REPO / "build"
    EXPORTS = BUILD_DIR / "ppk"
    PARTITIONS = REPO / "firmware" / "partitions.csv"
    SIM_EXE: Path | None = REPO / "sim" / "build" / "pocketpal_sim.exe"
    # pack.json files point their $schema here, so it has to outlive the program.
    SCHEMA_REF = SCHEMA_PATH
else:
    SIM_PACKS = HOME / "simulator" / "packs"
    BUILD_DIR = HOME / "build"
    EXPORTS = HOME / "Exports"
    PARTITIONS = PACKAGE.parent / "partitions.csv"
    SIM_EXE = None
    SCHEMA_REF = HOME / "schema" / "pack.schema.json"


def ensure_home() -> None:
    """Creates the PocketPal folder of the packaged exe, with a copy of the schema for VS Code.
    When that is not the exe's own folder, the first start copies the default packs and the
    example pictures shipped next to the exe into it."""
    if REPO:
        return
    first = not (HOME / "Packs").is_dir()
    for folder in (HOME / "Packs", EXPORTS, SIM_PACKS, SCHEMA_REF.parent):
        folder.mkdir(parents=True, exist_ok=True)
    if first and EXE_DIR and EXE_DIR != HOME:
        for name, target in (("Packs", HOME / "Packs"), ("Examples", HOME / "Examples")):
            if (EXE_DIR / name).is_dir():
                shutil.copytree(EXE_DIR / name, target, dirs_exist_ok=True)
    if not SCHEMA_REF.is_file() or SCHEMA_REF.read_bytes() != SCHEMA_PATH.read_bytes():
        shutil.copyfile(SCHEMA_PATH, SCHEMA_REF)


def schema_ref(root: Path) -> str:
    """The $schema value for a pack.json in `root`: relative where it can be."""
    try:
        return os.path.relpath(SCHEMA_REF, root).replace(os.sep, "/")
    except ValueError:
        return SCHEMA_REF.as_uri()  # other drive
