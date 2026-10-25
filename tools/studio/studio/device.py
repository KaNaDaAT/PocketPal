"""Puts packs on the board over USB: a LittleFS image of the assets partition, written with esptool."""

from __future__ import annotations

import tempfile
from pathlib import Path

from littlefs import LittleFS, LittleFSError
from serial.tools import list_ports

REPO = Path(__file__).resolve().parents[3]
PARTITIONS = REPO / "firmware" / "partitions.csv"
PARTITION = "assets"
ESPRESSIF_VID = 0x303A
BAUD = 921600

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
