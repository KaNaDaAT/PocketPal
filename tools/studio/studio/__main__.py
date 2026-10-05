"""Pal Studio command line. Run `python -m studio --help`."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from . import compile as compiler
from . import placeholder
from .pack import PackError, load

REPO = Path(__file__).resolve().parents[3]
SIM_PACKS = REPO / "sim" / "storage" / "packs"
BUILD_DIR = REPO / "build"


def _mb(n: int) -> str:
    return f"{n / 2**20:.2f} MB"


def _print_report(report: compiler.Report) -> None:
    kind = "images" if all(a.groups == ["scene"] for a in report.anims) else "animations"
    print(f"{report.pack_id}: {len(report.anims)} {kind}, "
          f"{_mb(report.ram_bytes)} in RAM, {_mb(report.stored_bytes)} stored, written to {report.out_dir}")
    for a in report.anims:
        lz4 = " lz4" if a.compressed else ""
        groups = ",".join(a.groups) or "-"
        print(f"  {a.name:<12} {a.frames:>3} frames  {a.size[0]:>3}x{a.size[1]:<3}  {groups:<11} "
              f"{a.ram_bytes / 1024:>8.1f} KB RAM  {a.stored_bytes / 1024:>8.1f} KB stored{lz4}")
    for w in report.warnings:
        print(f"warning: {w}")


def _build(pack_dir: Path, out: Path) -> None:
    pack = load(pack_dir)
    _print_report(compiler.build(pack, out))


def cmd_validate(args: argparse.Namespace) -> None:
    pack = load(args.pack)
    for w in pack.warnings:
        print(f"warning: {w}")
    if pack.type == "scene":
        print(f"ok: {pack.id}, scene with {len(pack.meta['layers'])} layers")
    else:
        print(f"ok: {pack.id}, {sum(1 for a in pack.animations.values() if a.frames)} animations")


def cmd_build(args: argparse.Namespace) -> None:
    _build(args.pack, args.out)


def cmd_deploy(args: argparse.Namespace) -> None:
    _build(args.pack, SIM_PACKS)


def cmd_placeholder(args: argparse.Namespace) -> None:
    styles = ("pixel", "smooth") if args.style == "both" else (args.style,)
    for style in styles:
        for generate in (placeholder.generate, placeholder.generate_scene):
            root = generate(args.out, style)
            print(f"generated {root}")
            if args.deploy:
                _build(root, SIM_PACKS)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="studio", description="Check, compile and deploy PocketPal packs.")
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("validate", help="check a source pack")
    p.add_argument("pack", type=Path)
    p.set_defaults(func=cmd_validate)

    p = sub.add_parser("build", help="compile a source pack into the device format")
    p.add_argument("pack", type=Path)
    p.add_argument("-o", "--out", type=Path, default=BUILD_DIR / "compiled")
    p.set_defaults(func=cmd_build)

    p = sub.add_parser("deploy", help="compile a source pack into the simulator storage")
    p.add_argument("pack", type=Path)
    p.set_defaults(func=cmd_deploy)

    p = sub.add_parser("placeholder", help="generate the placeholder blob and meadow packs")
    p.add_argument("--style", choices=("pixel", "smooth", "both"), default="both")
    p.add_argument("-o", "--out", type=Path, default=BUILD_DIR / "packs")
    p.add_argument("--deploy", action="store_true", help="also deploy them to the simulator")
    p.set_defaults(func=cmd_placeholder)

    args = parser.parse_args(argv)
    try:
        args.func(args)
    except PackError as e:
        for problem in e.problems:
            print(f"error: {problem}", file=sys.stderr)
        return 1
    except FileExistsError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
