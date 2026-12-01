"""Puts packs on the board over USB: into the internal flash as a LittleFS image written with esptool,
or onto the SD card through the firmware's serial console."""

from __future__ import annotations

import shutil
import tempfile
import zlib
from pathlib import Path

from littlefs import LittleFS, LittleFSError
from serial.tools import list_ports

from .paths import PARTITIONS

PARTITION = "assets"
ESPRESSIF_VID = 0x303A
BAUD = 921600
REPLY_TIMEOUT_S = 10
PUT_BLOCK = 4096  # must match CHUNK in firmware/main/console.c
SD_PACKS = "/sdcard/packs"
SD_STAGING = "/sdcard/.pocketpal/staging"

# Must match the firmware's LittleFS settings, see firmware/sdkconfig.defaults.
BLOCK_SIZE = 4096
NAME_MAX = 64
IO_SIZE = 128


class DeviceError(Exception):
    pass


def _number(text: str) -> int:
    text = text.strip().upper()
    for suffix, factor in (("K", 1024), ("M", 1024 * 1024)):
        if text.endswith(suffix):
            return int(text[:-1], 0) * factor
    return int(text, 0)


def partition(name: str = PARTITION, table: Path = PARTITIONS) -> tuple[int, int]:
    """Offset and size of a partition that has an explicit offset in the CSV table."""
    for line in table.read_text(encoding="utf-8").splitlines():
        cells = [c.strip() for c in line.split("#", 1)[0].split(",")]
        if len(cells) >= 5 and cells[0] == name and cells[3]:
            return _number(cells[3]), _number(cells[4])
    raise DeviceError(f"{table} has no {name} partition with an offset")


def image(packs_root: Path, size: int) -> tuple[bytes, int]:
    """A LittleFS image of `size` bytes holding packs_root under /packs, and the bytes its files take."""
    fs = LittleFS(block_size=BLOCK_SIZE, block_count=size // BLOCK_SIZE, name_max=NAME_MAX,
                  read_size=IO_SIZE, prog_size=IO_SIZE)
    fs.mkdir("packs")
    total = 0
    try:
        for path in sorted(packs_root.rglob("*")):
            target = "packs/" + path.relative_to(packs_root).as_posix()
            if path.is_dir():
                fs.makedirs(target, exist_ok=True)
                continue
            data = path.read_bytes()
            with fs.open(target, "wb") as f:
                f.write(data)
            total += len(data)
    except LittleFSError as e:
        raise DeviceError(f"the packs do not fit the {size / 2**20:.1f} MB assets partition ({e})") from None
    return bytes(fs.context.buffer), total


def find_port() -> str:
    """The serial port of the one connected board."""
    ports = [p.device for p in list_ports.comports() if p.vid == ESPRESSIF_VID]
    if not ports:
        raise DeviceError("no board found on USB. Plug it in, or name the port with --port")
    if len(ports) > 1:
        raise DeviceError(f"several boards found ({', '.join(ports)}), pick one with --port")
    return ports[0]


class Console:
    """The board's USB serial console, for installing packs on the SD card. Needs the PocketPal firmware."""

    def __init__(self, port: str):
        import serial

        self.serial = serial.Serial()
        self.serial.port = port
        self.serial.baudrate = 115200
        self.serial.timeout = REPLY_TIMEOUT_S
        self.serial.dtr = False  # toggling DTR or RTS resets the board
        self.serial.rts = False
        try:
            self.serial.open()
        except serial.SerialException as e:
            raise DeviceError(f"cannot open {port}: {e}") from None
        self.serial.reset_input_buffer()

    def close(self) -> None:
        self.serial.close()

    def _reply(self) -> str:
        """The next @@ reply, skipping log lines."""
        while True:
            line = self.serial.readline()
            if not line:
                raise DeviceError("the board did not answer. Is the PocketPal firmware running?")
            text = line.decode("utf-8", errors="replace").strip()
            if text.startswith("@@"):
                if text.startswith("@@err"):
                    raise DeviceError(f"board: {text[6:]}")
                return text[2:]

    def command(self, line: str) -> str:
        self.serial.write(line.encode() + b"\n")
        return self._reply()

    def put(self, path: str, data: bytes) -> None:
        """Sends a file in blocks, waiting for the board after each one."""
        if self.command(f"put {path} {len(data)} {zlib.crc32(data)}") != "ready":
            raise DeviceError(f"board refused {path}")
        for start in range(0, max(len(data), 1), PUT_BLOCK):
            self.serial.write(data[start:start + PUT_BLOCK])
            reply = self._reply()
            if reply == "ok":
                return
            if reply != "next":
                raise DeviceError(f"unexpected answer {reply!r} while sending {path}")
        if len(data) == 0:
            return
        raise DeviceError(f"the board did not confirm {path}")

    def has_sd(self) -> bool:
        return self.command("storage") == "ok sd=1"


def install_sd(packs_root: Path, port: str, progress=print) -> None:
    """Copies compiled packs onto the board's SD card, one pack at a time, and lets the board reload them.

    Each pack goes to a staging folder first and replaces the old one only once it is complete.
    Packs already on the card that are not in packs_root stay.
    """
    console = Console(port)
    try:
        if not console.has_sd():
            raise DeviceError("the board has no SD card")
        for pack in sorted(p for p in packs_root.iterdir() if p.is_dir()):
            staging = f"{SD_STAGING}/{pack.name}"
            console.command(f"rm {staging}")
            files = sorted(f for f in pack.rglob("*") if f.is_file())
            for f in files:
                console.put(f"{staging}/{f.relative_to(pack).as_posix()}", f.read_bytes())
            console.command(f"rm {SD_PACKS}/{pack.name}")
            console.command(f"mv {staging} {SD_PACKS}/{pack.name}")
            progress(f"{pack.name}: {len(files)} files on the SD card")
        console.command("reload")
    finally:
        console.close()


def install_folder(packs_root: Path, card: Path) -> None:
    """Copies compiled packs into <card>/packs/, for an SD card in a card reader. Other packs there stay."""
    if not card.is_dir():
        raise DeviceError(f"{card} is not a folder or drive")
    target = card / "packs"
    target.mkdir(exist_ok=True)
    for pack in sorted(p for p in packs_root.iterdir() if p.is_dir()):
        staging = target / f".{pack.name}.new"
        if staging.exists():
            shutil.rmtree(staging)
        shutil.copytree(pack, staging)
        if (target / pack.name).exists():
            shutil.rmtree(target / pack.name)
        staging.rename(target / pack.name)


def write(data: bytes, offset: int, port: str) -> None:
    """Writes `data` to flash at `offset`, then resets the board."""
    import esptool  # slow to import, and only needed here

    with tempfile.TemporaryDirectory(prefix="pocketpal-") as tmp:
        path = Path(tmp) / "assets.bin"
        path.write_bytes(data)
        try:
            esptool.main(["--chip", "esp32s3", "--port", port, "--baud", str(BAUD), "write-flash", hex(offset), str(path)])
        except (esptool.FatalError, OSError) as e:
            raise DeviceError(f"flashing over {port} failed: {e}") from None
