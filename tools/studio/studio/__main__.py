"""Pal Studio command line. Run `python -m studio --help`."""

from __future__ import annotations

import argparse
import os
import shutil
import sys
import tempfile
from pathlib import Path
from urllib import error as urllib_error
from urllib import parse as urllib_parse
from urllib import request as urllib_request

from . import compile as compiler
from . import device
from . import examples, placeholder
from . import ppk
from .paths import BUILD_DIR, EXPORTS, FROZEN, SIM_PACKS
from .pack import PackError, load

DEFAULT_DEVICE_URL = os.environ.get("POCKETPAL_DEVICE_URL", "http://192.168.4.1")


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
    for name, size in report.sounds.items():
        print(f"  {name:<12} sound {size / 2 / 16000:>6.1f} s {size / 1024:>8.1f} KB stored")
    for w in report.warnings:
        print(f"warning: {w}")


def _build(pack_dir: Path, out: Path) -> None:
    pack = load(pack_dir)
    _print_report(compiler.build(pack, out))


def _deploy_sim(pack_dir: Path) -> None:
    _build(pack_dir, SIM_PACKS)


def _device_url(device: str | None) -> str:
    return (device or DEFAULT_DEVICE_URL).rstrip("/")


def _api_call(base_url: str, method: str, path: str, payload: bytes | None = None, content_type: str | None = None,
              timeout: float = 10) -> bytes:
    url = f"{base_url}{path}"
    headers = {}
    if content_type:
        headers["Content-Type"] = content_type
    req = urllib_request.Request(url, data=payload, headers=headers, method=method)
    try:
        with urllib_request.urlopen(req, timeout=timeout) as response:
            return response.read()
    except urllib_error.HTTPError as e:
        body = e.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"device rejected {method} {url}: {e.code} {body or e.reason}") from None
    except urllib_error.URLError as e:
        raise RuntimeError(f"device unavailable at {url}: {e.reason}") from None


def _deploy_device(pack_dir: Path, device: str | None = None) -> None:
    """Sends the pack as one .ppk to a board in sync mode, which installs and reloads it."""
    base_url = _device_url(device)
    pack = load(pack_dir)
    with tempfile.TemporaryDirectory(prefix="pocketpal-") as tmp:
        _, path = ppk.export(pack, Path(tmp))
        _api_call(base_url, "POST", "/api/install", path.read_bytes(), "application/octet-stream", timeout=120)
    print(f"deployed {pack.id} to {base_url}")


def _deploy_target(pack_dir: Path, target: str, device: str | None = None) -> None:
    if target == "device":
        _deploy_device(pack_dir, device)
        return
    _deploy_sim(pack_dir)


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


def cmd_export(args: argparse.Namespace) -> None:
    report, path = ppk.export(load(args.pack), args.out)
    _print_report(report)
    print(f"exported {path}")


def cmd_deploy(args: argparse.Namespace) -> None:
    _deploy_target(args.pack, args.target, args.device)


def cmd_placeholder(args: argparse.Namespace) -> None:
    styles = ("pixel", "smooth") if args.style == "both" else (args.style,)
    for style in styles:
        for generate in (placeholder.generate, placeholder.generate_scene):
            root = generate(args.out, style)
            print(f"generated {root}")
            if args.deploy:
                _deploy_target(root, args.target, args.device)


def flash_packs(packs: list[Path], port: str | None, image_out: Path | None = None, to: str = "flash") -> None:
    """Compiles `packs` (or takes the simulator's packs) and puts them on the board over USB.

    To "flash", the assets partition is rewritten and holds exactly these packs. To "sd", these
    packs are copied onto the SD card and other packs there stay.
    """
    offset, size = device.partition()
    with tempfile.TemporaryDirectory(prefix="pocketpal-") as tmp:
        root = Path(tmp) / "packs"
        if packs:
            for pack_dir in packs:
                _build(pack_dir, root)
        elif SIM_PACKS.is_dir() and any(SIM_PACKS.iterdir()):
            shutil.copytree(SIM_PACKS, root)
            print(f"packs from the simulator: {', '.join(sorted(p.name for p in root.iterdir()))}")
        else:
            raise device.DeviceError("name the packs to flash, or deploy some to the simulator first")
        if to == "sd":
            device.install_sd(root, port or device.find_port())
            print("the board reloaded its packs")
            return
        if to != "flash":
            device.install_folder(root, Path(to))
            print(f"copied to {Path(to) / 'packs'}. Put the card back in the board and restart it")
            return
        data, used = device.image(root, size)
    print(f"image: {_mb(used)} of packs in the {_mb(size)} assets partition at {offset:#x}")
    if image_out:
        image_out.write_bytes(data)
        print(f"wrote {image_out}")
        return
    port = port or device.find_port()
    device.write(data, offset, port)
    print(f"flashed to the board on {port}. It restarts with the new packs")


def cmd_flash(args: argparse.Namespace) -> None:
    flash_packs(args.packs, args.port, args.image, args.to)


def cmd_ui(args: argparse.Namespace) -> None:
    from .ui import create_app

    app = create_app()
    app.run(host=args.host, port=args.port, debug=args.debug)


def cmd_examples(args: argparse.Namespace) -> None:
    print(f"example artwork in {examples.generate(args.out)}")


def cmd_app(args: argparse.Namespace) -> None:
    from .desktop import run

    run(debug=args.debug)


def main(argv: list[str] | None = None) -> int:
    if argv is None:
        argv = sys.argv[1:]
    if FROZEN and not argv:
        argv = ["app"]  # the exe opened by double click
    parser = argparse.ArgumentParser(prog="studio", description="Check, compile and deploy PocketPal packs.")
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("validate", help="check a source pack")
    p.add_argument("pack", type=Path)
    p.set_defaults(func=cmd_validate)

    p = sub.add_parser("build", help="compile a source pack into the device format")
    p.add_argument("pack", type=Path)
    p.add_argument("-o", "--out", type=Path, default=BUILD_DIR / "compiled")
    p.set_defaults(func=cmd_build)

    p = sub.add_parser("export", help="compile a source pack into one .ppk file for the SD card or the board page")
    p.add_argument("pack", type=Path)
    p.add_argument("-o", "--out", type=Path, default=EXPORTS, help="file or folder (default: build/ppk)")
    p.set_defaults(func=cmd_export)

    p = sub.add_parser("deploy", help="compile a source pack and deploy it to the simulator or device")
    p.add_argument("pack", type=Path)
    p.add_argument("--target", choices=("sim", "device"), default="sim",
                   help="where to deploy the compiled pack (default: sim)")
    p.add_argument("--device", default=DEFAULT_DEVICE_URL,
                   help="base URL for a physical device, for example http://192.168.4.1")
    p.set_defaults(func=cmd_deploy)

    p = sub.add_parser("placeholder", help="generate the placeholder blob and meadow packs")
    p.add_argument("--style", choices=("pixel", "smooth", "both"), default="both")
    p.add_argument("-o", "--out", type=Path, default=BUILD_DIR / "packs")
    p.add_argument("--deploy", action="store_true", help="also deploy them to the selected target")
    p.add_argument("--target", choices=("sim", "device"), default="sim",
                   help="where to deploy the compiled pack (default: sim)")
    p.add_argument("--device", default=DEFAULT_DEVICE_URL,
                   help="base URL for a physical device, for example http://192.168.4.1")
    p.set_defaults(func=cmd_placeholder)

    p = sub.add_parser("examples", help="write the example PNGs of docs/make-your-own.md")
    p.add_argument("-o", "--out", type=Path, default=BUILD_DIR / "examples")
    p.set_defaults(func=cmd_examples)

    p = sub.add_parser("flash", help="write packs to the board over USB, replacing the ones on it")
    p.add_argument("packs", type=Path, nargs="*", help="source packs. Without any, the simulator's packs")
    p.add_argument("--port", help="serial port, for example COM3. Found automatically with one board")
    p.add_argument("--image", type=Path, help="only write the partition image to this file")
    p.add_argument("--to", default="flash",
                   help="flash: replace the packs in the board's internal flash. sd: add them to the board's SD card "
                        "over USB. A folder or drive such as E:\\: copy them onto an SD card in this PC")
    p.set_defaults(func=cmd_flash)

    p = sub.add_parser("app", help="open the editor in its own window")
    p.add_argument("--debug", action="store_true", help="allow the web inspector")
    p.set_defaults(func=cmd_app)

    p = sub.add_parser("ui", help="serve the editor for a browser at http://127.0.0.1:5000")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, default=5000)
    p.add_argument("--debug", action="store_true")
    p.set_defaults(func=cmd_ui)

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
    except (RuntimeError, device.DeviceError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except OSError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
