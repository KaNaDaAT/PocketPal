"""The .ppk file: one compiled pack in a zip, stored without compression so the board can unpack
it in one pass (core/src/ppk.c). The .bin files are LZ4 already."""

from __future__ import annotations

import json
import tempfile
import zipfile
from pathlib import Path

from . import compile as compiler
from .pack import SourcePack

SUFFIX = ".ppk"
# Zip times start in 1980. A fixed one keeps the same pack byte for byte the same.
STAMP = (2026, 1, 1, 0, 0, 0)


def write(compiled: Path, out: Path) -> Path:
    """Packs the compiled pack folder `compiled` (with its manifest.json) into the file `out`."""
    files = sorted(p for p in compiled.rglob("*") if p.is_file())
    names = [p.relative_to(compiled).as_posix() for p in files]
    if "manifest.json" not in names:
        raise ValueError(f"{compiled} has no manifest.json")
    order = sorted(zip(names, files), key=lambda item: (item[0] != "manifest.json", item[0]))
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(out.name + ".part")
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_STORED) as z:
        for name, path in order:
            info = zipfile.ZipInfo(name, STAMP)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = 0o644 << 16
            z.writestr(info, path.read_bytes())
    tmp.replace(out)
    return out


def export(pack: SourcePack, out: Path) -> tuple[compiler.Report, Path]:
    """Compiles `pack` and writes it as a .ppk. `out` is a file, or a folder that gets <id>.ppk."""
    target = out / f"{pack.id}{SUFFIX}" if out.is_dir() or not out.suffix else out
    with tempfile.TemporaryDirectory(prefix="pocketpal-") as tmp:
        report = compiler.build(pack, Path(tmp))
        write(report.out_dir, target)
    return report, target


def manifest(path: Path) -> dict:
    """The manifest inside a .ppk."""
    with zipfile.ZipFile(path) as z:
        return json.loads(z.read("manifest.json"))
