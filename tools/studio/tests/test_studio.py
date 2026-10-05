"""Run from tools/studio: python -m unittest discover tests"""

import json
import struct
import tempfile
import unittest
from pathlib import Path

import lz4.block
from PIL import Image

from studio import compile as compiler
from studio import placeholder
from studio.pack import PackError, load


def write_pack(root: Path, meta: dict, frames: dict[str, list[Image.Image]]) -> Path:
    root.mkdir(parents=True, exist_ok=True)
    base = {"format": 1, "type": "character", "name": "Test"}
    (root / "pack.json").write_text(json.dumps({**base, **meta}), encoding="utf-8")
    for name, images in frames.items():
        (root / name).mkdir()
        for i, im in enumerate(images):
            im.save(root / name / f"{i + 1}.png")
    return root


def dot(size=(8, 8), at=(3, 4), color=(255, 0, 0, 255)) -> Image.Image:
    im = Image.new("RGBA", size, (0, 0, 0, 0))
    im.putpixel(at, color)
    return im


def read_bin(path: Path) -> tuple[tuple, list[tuple]]:
    data = path.read_bytes()
    header = compiler.HEADER.unpack_from(data)
    frames = []
    for i in range(header[2]):
        x, y, w, h, off, size = compiler.FRAME.unpack_from(data, compiler.HEADER.size + i * compiler.FRAME.size)
        payload = data[off:off + size]
        if header[6] & compiler.FLAG_LZ4 and payload:
            payload = lz4.block.decompress(payload, uncompressed_size=w * h * 3)
        frames.append((x, y, w, h, payload))
    return header, frames


class StudioTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def problems(self, meta: dict, frames: dict) -> str:
        with self.assertRaises(PackError) as ctx:
            load(write_pack(self.dir / "p", meta, frames))
        return "\n".join(ctx.exception.problems)

    def test_build_trims_and_encodes(self):
        root = write_pack(self.dir / "p", {"fps": 10}, {"idle": [dot(), dot(at=(0, 0), color=(0, 0, 255, 128))]})
        report = compiler.build(load(root), self.dir / "out")
        manifest = json.loads((report.out_dir / "manifest.json").read_text())
        idle = manifest["animations"]["idle"]
        self.assertEqual(idle["durations_ms"], [100, 100])
        self.assertEqual(idle["anchor"], [4, 8])
        self.assertEqual(idle["hitbox"], [3, 4, 1, 1])

        header, frames = read_bin(report.out_dir / "anim" / "idle.bin")
        self.assertEqual(header[:6], (b"PPAN", 1, 2, 8, 8, compiler.COLOR_RGB565A8))
        self.assertEqual(frames[0], (3, 4, 1, 1, struct.pack("<H", 0xF800) + bytes([255])))
        self.assertEqual(frames[1], (0, 0, 1, 1, struct.pack("<H", 0x001F) + bytes([128])))

    def test_empty_frame(self):
        root = write_pack(self.dir / "p", {}, {"idle": [Image.new("RGBA", (4, 4))]})
        report = compiler.build(load(root), self.dir / "out")
        _, frames = read_bin(report.out_dir / "anim" / "idle.bin")
        self.assertEqual(frames[0], (0, 0, 0, 0, b""))

    def test_aliases(self):
        root = write_pack(self.dir / "p", {}, {"idle": [dot()], "run": [dot()]})
        pack = load(root)
        self.assertEqual(pack.resolve("walk"), "run")
        self.assertEqual(pack.resolve("dash"), "run")
        self.assertEqual(pack.resolve("hurt"), "idle")
        self.assertIsNone(pack.resolve("nonsense"))

    def test_builtin_fallback_is_one_hop(self):
        pack = load(write_pack(self.dir / "p", {}, {"idle": [dot()]}))
        self.assertEqual(pack.resolve("walk"), "idle")

    def test_missing_idle(self):
        self.assertIn("idle: required", self.problems({}, {"run": [dot()]}))

    def test_durations_must_match(self):
        meta = {"animations": {"idle": {"durations_ms": [100]}}}
        self.assertIn("1 durations but 2 frames", self.problems(meta, {"idle": [dot(), dot()]}))

    def test_via_must_not_loop(self):
        meta = {"animations": {"spin": {"loop": True}},
                "transitions": [{"from": "any", "to": "sleep", "via": "spin"}]}
        self.assertIn("loops", self.problems(meta, {"idle": [dot()], "spin": [dot()]}))

    def test_unknown_references(self):
        meta = {"animations": {"idle": {"next": "nope", "loop": True, "random": {"every_s": [1, 2], "pick": {"gone": 1}}}}}
        problems = self.problems(meta, {"idle": [dot()]})
        self.assertIn("next 'nope'", problems)
        self.assertIn("pick 'gone'", problems)

    def test_random_needs_loop(self):
        meta = {"animations": {"idle": {"random": {"every_s": [1, 2], "pick": {"idle": 1}}}}}
        self.assertIn("random needs", self.problems(meta, {"idle": [dot()]}))

    def test_frames_must_match_in_size(self):
        self.assertIn("differ in size", self.problems({}, {"idle": [dot(), dot(size=(9, 8))]}))

    def test_transition_any_to_any(self):
        meta = {"transitions": [{"from": "any", "to": "any", "via": "idle"}]}
        self.assertIn("both be any", self.problems(meta, {"idle": [dot()]}))

    def test_fallback_loop(self):
        meta = {"animations": {"a": {"fallback": "b"}, "b": {"fallback": "a"}}}
        self.assertIn("a: fallback", self.problems(meta, {"idle": [dot()]}))

    def test_schema_errors_name_the_field(self):
        problems = self.problems({"animations": {"idle": {"fps": 500}}}, {"idle": [dot()]})
        self.assertIn("animations.idle.fps", problems)

    def test_newer_format(self):
        self.assertIn("newer", self.problems({"format": 2}, {"idle": [dot()]}))

    def test_placeholders_build(self):
        for style in ("pixel", "smooth"):
            report = compiler.build(load(placeholder.generate(self.dir / "src", style)), self.dir / "out")
            size_warnings = [w for w in report.warnings if "px on screen" in w or "never played" in w]
            self.assertEqual(size_warnings, [], style)
            manifest = json.loads((report.out_dir / "manifest.json").read_text())
            self.assertEqual(manifest["animations"]["jump"]["next"], "fall")
            self.assertEqual(manifest["animations"]["land"]["groups"], ["runner"])

    def test_placeholder_never_overwrites_foreign_folders(self):
        write_pack(self.dir / "blob", {}, {"idle": [dot()]})
        with self.assertRaises(FileExistsError):
            placeholder.generate(self.dir, "smooth")


if __name__ == "__main__":
    unittest.main()
