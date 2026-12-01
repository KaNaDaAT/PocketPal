"""Run from tools/studio: python -m unittest discover tests"""

import http.server
import io
import json
import shutil
import struct
import tempfile
import threading
import unittest
import wave
import zipfile
from pathlib import Path

import lz4.block
import numpy as np
from littlefs import LittleFS
from PIL import Image

from studio import compile as compiler
from studio import audio, device, examples, placeholder, ppk, slots, synth
from studio.pack import SCHEMA_PATH, PackError, load
from studio.ui import create_app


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

    def test_reactions(self):
        meta = {"reactions": {"tap": "wave", "shake": None}}
        root = write_pack(self.dir / "p", meta, {"idle": [dot()], "wave": [dot()]})
        report = compiler.build(load(root), self.dir / "out")
        manifest = json.loads((report.out_dir / "manifest.json").read_text())
        self.assertEqual(manifest["reactions"], {"tap": "wave", "shake": None})
        self.assertEqual(manifest["animations"]["wave"]["groups"], ["home"])
        self.assertFalse([w for w in report.warnings if "never played" in w])

    def test_reaction_targets_must_exist(self):
        self.assertIn("reactions.tap", self.problems({"reactions": {"tap": "nope"}}, {"idle": [dot()]}))

    def test_schema_inputs_match_slots(self):
        schema = json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))
        self.assertEqual(tuple(schema["properties"]["reactions"]["propertyNames"]["enum"]), slots.INPUTS)

    def write_scene(self, meta: dict, images: dict[str, Image.Image]) -> Path:
        root = self.dir / "s"
        root.mkdir()
        base = {"format": 1, "type": "scene", "name": "Scene"}
        (root / "pack.json").write_text(json.dumps({**base, **meta}), encoding="utf-8")
        for name, im in images.items():
            im.save(root / f"{name}.png")
        return root

    def test_scene_builds(self):
        meta = {"ground_y": 300, "layers": [{"image": "sky"}, {"image": "ground", "repeat": True, "y": 380}],
                "night": {"sky": "dark"}}
        sky = Image.new("RGBA", (466, 466), (0, 0, 255, 255))
        root = self.write_scene(meta, {"sky": sky, "dark": sky, "ground": dot(size=(32, 16))})
        report = compiler.build(load(root), self.dir / "out")
        manifest = json.loads((report.out_dir / "manifest.json").read_text())
        self.assertEqual(manifest["type"], "scene")
        self.assertEqual(manifest["layers"][0]["night"], "dark")
        self.assertEqual(manifest["images"]["sky"]["size"], [466, 466])
        self.assertTrue((report.out_dir / "img" / "dark.bin").is_file())

    def test_scene_problems(self):
        meta = {"layers": [{"image": "sky"}, {"image": "gone"}], "night": {"sky": "dark"}}
        with self.assertRaises(PackError) as ctx:
            load(self.write_scene(meta, {"sky": dot(size=(4, 4), at=(0, 0)), "dark": dot(size=(5, 4), at=(0, 0))}))
        problems = "\n".join(ctx.exception.problems)
        self.assertIn("'gone' does not exist", problems)
        self.assertIn("same size", problems)

    def test_scene_rejects_character_fields(self):
        meta = {"layers": [{"image": "sky"}], "animations": {}}
        with self.assertRaises(PackError) as ctx:
            load(self.write_scene(meta, {"sky": dot()}))
        self.assertIn("animations: not allowed in a scene pack", "\n".join(ctx.exception.problems))

    def test_placeholder_scenes_build(self):
        for style in ("pixel", "smooth"):
            report = compiler.build(load(placeholder.generate_scene(self.dir / "src", style)), self.dir / "out")
            self.assertEqual(report.warnings, [], style)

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

    def test_sounds_compile_to_board_format(self):
        root = write_pack(self.dir / "p", {"sounds": {"jump": "boing", "music": "tune"}}, {"idle": [dot()]})
        (root / "sounds").mkdir()
        stereo = np.stack([np.sin(np.arange(4410) / 10), np.zeros(4410)], axis=1)
        with wave.open(str(root / "sounds" / "boing.wav"), "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(44100)
            w.writeframes((stereo * 20000).astype("<i2").tobytes())
        (root / "sounds" / "tune.wav").write_bytes(audio.encode(np.zeros(800, np.float32)))
        report = compiler.build(load(root), self.dir / "out")
        manifest = json.loads((report.out_dir / "manifest.json").read_text())
        self.assertEqual(manifest["sounds"], {"jump": "boing", "music": "tune"})
        with wave.open(str(report.out_dir / "snd" / "boing.wav"), "rb") as w:
            self.assertEqual((w.getnchannels(), w.getsampwidth(), w.getframerate()), (1, 2, audio.RATE))
            self.assertEqual(w.getnframes(), 1600)

    def test_sound_problems(self):
        text = self.problems({"sounds": {"jump": "nope"}}, {"idle": [dot()]})
        self.assertIn("sounds.jump: sounds/nope.wav does not exist", text)

    def test_sounds_folder_is_not_an_animation(self):
        root = write_pack(self.dir / "p", {}, {"idle": [dot()]})
        (root / "sounds").mkdir()
        (root / "sounds" / "unused.wav").write_bytes(audio.encode(np.zeros(10, np.float32)))
        pack = load(root)
        self.assertNotIn("sounds", pack.animations)
        self.assertIn("sounds/unused.wav: no trigger plays it", pack.warnings)

    def test_placeholder_sounds_are_valid(self):
        for name, make in synth.EFFECTS.items():
            samples = make()
            self.assertGreater(len(samples), 0, name)
            self.assertLessEqual(float(np.abs(samples).max()), 1.0, name)

    def test_install_onto_a_card_in_the_pc(self):
        compiler.build(load(write_pack(self.dir / "src" / "p", {}, {"idle": [dot()]})), self.dir / "built")
        card = self.dir / "card"
        card.mkdir()
        (card / "packs" / "other").mkdir(parents=True)
        device.install_folder(self.dir / "built", card)
        self.assertEqual(sorted(p.name for p in (card / "packs").iterdir()), ["other", "p"])
        self.assertTrue((card / "packs" / "p" / "manifest.json").is_file())

    def test_flash_image_holds_the_packs(self):
        self.assertEqual(device.partition(), (0x410000, 0xBF0000))
        compiler.build(load(write_pack(self.dir / "src" / "p", {}, {"idle": [dot()]})), self.dir / "packs")
        data, used = device.image(self.dir / "packs", 64 * device.BLOCK_SIZE)
        fs = LittleFS(block_size=device.BLOCK_SIZE, block_count=0, name_max=device.NAME_MAX, mount=False)
        fs.context.buffer = bytearray(data)
        fs.mount()
        self.assertEqual(sorted(fs.listdir("packs/p")), ["anim", "manifest.json"])
        self.assertGreater(used, 0)


class EditorTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.client = create_app().test_client()

    def tearDown(self):
        self.tmp.cleanup()

    def upload(self, root: Path, name: str, count: int, mode: str = "replace"):
        files = []
        for i in range(count):
            buf = io.BytesIO()
            dot(at=(i, 4)).save(buf, "PNG")
            files.append((io.BytesIO(buf.getvalue()), f"frame{i + 1}.png"))
        return self.client.post("/api/frames", data={"path": str(root), "name": name, "mode": mode, "files": files})

    def test_opens_packs_with_problems(self):
        root = write_pack(self.dir / "p", {"animations": {"idle": {"next": "nope"}}}, {"idle": [dot()]})
        scan = self.client.post("/api/open", json={"path": str(root)}).get_json()
        self.assertEqual(scan["animations"][0]["frames"], 1)
        self.assertTrue(any("nope" in p for p in scan["problems"]))

    def test_new_pack_frames_and_save(self):
        scan = self.client.post("/api/new-pack", json={"parent": str(self.dir), "id": "cat", "type": "character"}).get_json()
        root = Path(scan["path"])
        self.assertEqual(self.upload(root, "idle", 3).status_code, 200)
        self.assertEqual(sorted(p.name for p in (root / "idle").iterdir()), ["0001.png", "0002.png", "0003.png"])
        self.upload(root, "idle", 2, "append")
        self.assertEqual(len(list((root / "idle").iterdir())), 5)
        scan = self.upload(root, "idle", 1).get_json()
        self.assertEqual(scan["animations"][0]["frames"], 1)
        self.assertEqual(len(list((root / ".trash").iterdir())), 1)

        meta = {**scan["meta"], "fps": 6, "reactions": {"tap": "idle"}}
        scan = self.client.post("/api/save", json={"path": str(root), "meta": meta}).get_json()
        self.assertEqual(scan["problems"], [])
        self.assertEqual(list(json.loads((root / "pack.json").read_text())), list(meta))

    def test_frames_are_served_by_name_only(self):
        root = write_pack(self.dir / "p", {}, {"idle": [dot()]})
        with self.client.get(f"/api/frame?path={root}&name=idle&i=0") as ok:
            self.assertEqual(ok.mimetype, "image/png")
        self.assertEqual(self.client.get(f"/api/frame?path={root}&name=..&i=0").status_code, 404)
        self.assertEqual(self.client.get(f"/api/frame?path={root}&name=idle&i=5").status_code, 404)

    def test_sound_upload(self):
        root = write_pack(self.dir / "p", {}, {"idle": [dot()]})
        good = (io.BytesIO(audio.encode(np.zeros(160, np.float32))), "x.wav")
        scan = self.client.post("/api/sounds", data={"path": str(root), "name": "boop", "file": good}).get_json()
        self.assertEqual(scan["sounds"], [{"name": "boop", "seconds": 0.01}])
        bad = self.client.post("/api/sounds", data={"path": str(root), "name": "bad", "file": (io.BytesIO(b"nope"), "b.wav")})
        self.assertEqual(bad.status_code, 400)
        self.assertEqual(sorted(p.name for p in (root / "sounds").iterdir()), ["boop.wav"])

    def test_rejects_files_that_are_not_png(self):
        root = write_pack(self.dir / "p", {}, {"idle": [dot()]})
        response = self.client.post("/api/frames", data={
            "path": str(root), "name": "idle", "files": [(io.BytesIO(b"hello"), "a.png")]})
        self.assertEqual(response.status_code, 400)
        self.assertEqual(len(list((root / "idle").iterdir())), 1)


class ExamplesTest(unittest.TestCase):
    def test_examples_build_the_guide_packs(self):
        """The pictures of docs/make-your-own.md make valid packs with the pack.json it shows."""
        with tempfile.TemporaryDirectory() as tmp:
            out = examples.generate(Path(tmp) / "ex")
            idle = sorted((out / "sprout" / "idle").glob("*.png"))
            self.assertEqual(len(idle), 8)
            self.assertEqual(len(list((out / "sprout" / "happy").glob("*.png"))), 6)
            self.assertEqual(Image.open(out / "garden" / "garden.png").size, (466, 466))
            with Image.open(idle[0]) as im:
                self.assertEqual(im.size, (200, 200))
                self.assertGreater(im.getchannel("A").getbbox()[3], 190)  # feet at the bottom edge

            sprout = Path(tmp) / "sprout"
            for anim in ("idle", "happy"):
                shutil.copytree(out / "sprout" / anim, sprout / anim)
            (sprout / "pack.json").write_text(json.dumps({"format": 1, "type": "character", "name": "Sprout",
                "animations": {"idle": {"fps": 8, "loop": True}, "happy": {"fps": 12}}}))
            garden = Path(tmp) / "garden"
            shutil.copytree(out / "garden", garden)
            (garden / "pack.json").write_text(json.dumps({"format": 1, "type": "scene", "name": "Garden",
                "ground_y": 380, "layers": [{"image": "garden", "scroll": 0},
                                            {"image": "clouds", "scroll": 0, "drift": 6, "y": 30, "repeat": True}]}))
            for root in (sprout, garden):
                report = compiler.build(load(root), Path(tmp) / "out")
                self.assertFalse([w for w in report.warnings if "outside" in w], report.warnings)


class PpkTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.root = write_pack(self.dir / "cat", {}, {"idle": [dot(), dot(at=(4, 4))]})

    def tearDown(self):
        self.tmp.cleanup()

    def test_stored_with_manifest_first(self):
        _, path = ppk.export(load(self.root), self.dir / "out")
        self.assertEqual(path.name, "cat.ppk")
        with zipfile.ZipFile(path) as z:
            infos = z.infolist()
        self.assertEqual(infos[0].filename, "manifest.json")
        self.assertIn("anim/idle.bin", [i.filename for i in infos])
        for info in infos:  # core/src/ppk.c reads local headers only
            self.assertEqual(info.compress_type, zipfile.ZIP_STORED)
            self.assertEqual(info.flag_bits & 0x9, 0)
        self.assertEqual(ppk.manifest(path)["id"], "cat")
        again = ppk.export(load(self.root), self.dir / "again.ppk")[1]
        self.assertEqual(path.read_bytes(), again.read_bytes())

    def test_upload_posts_one_ppk(self):
        received = {}

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                received["path"] = self.path
                received["body"] = self.rfile.read(int(self.headers["Content-Length"]))
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b'{"ok":true,"id":"cat"}')

            def log_message(self, *args):
                pass

        server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=server.handle_request, daemon=True).start()
        client = create_app().test_client()
        reply = client.post("/api/upload", json={"path": str(self.root), "device": f"127.0.0.1:{server.server_port}"})
        server.server_close()
        self.assertEqual(reply.status_code, 200, reply.get_json())
        self.assertEqual(received["path"], "/api/install")
        with zipfile.ZipFile(io.BytesIO(received["body"])) as z:
            self.assertEqual(json.loads(z.read("manifest.json"))["id"], "cat")


if __name__ == "__main__":
    unittest.main()
