"""Sounds in packs: WAV files in sounds/, compiled to 16-bit mono WAV at RATE for the board."""

from __future__ import annotations

import wave
from pathlib import Path

import numpy as np

RATE = 16000
FOLDER = "sounds"
MUSIC_PREFIX = "music"
LONG_EFFECT_S = 3.0


class AudioError(Exception):
    pass


def scan(root: Path) -> dict[str, Path]:
    """The sounds/<name>.wav files of a source pack."""
    folder = Path(root) / FOLDER
    if not folder.is_dir():
        return {}
    return {p.stem: p for p in sorted(folder.iterdir()) if p.suffix.lower() == ".wav"}


def read(path: Path) -> tuple[np.ndarray, int]:
    """Samples as float32 mono in -1..1, and the sample rate. PCM WAV with 8 to 32 bits."""
    try:
        with wave.open(str(path), "rb") as w:
            width, channels, rate = w.getsampwidth(), w.getnchannels(), w.getframerate()
            raw = w.readframes(w.getnframes())
    except (wave.Error, EOFError) as e:
        raise AudioError(f"{Path(path).name}: not a PCM WAV file ({e})") from None
    if width == 1:
        samples = (np.frombuffer(raw, np.uint8).astype(np.float32) - 128) / 128
    elif width == 2:
        samples = np.frombuffer(raw, "<i2").astype(np.float32) / 32768
    elif width == 3:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3).astype(np.int32)
        samples = ((b[:, 0] | b[:, 1] << 8 | b[:, 2] << 16) << 8 >> 8).astype(np.float32) / 8388608
    elif width == 4:
        samples = np.frombuffer(raw, "<i4").astype(np.float32) / 2147483648
    else:
        raise AudioError(f"{Path(path).name}: {width * 8}-bit samples are not supported")
    return samples.reshape(-1, channels).mean(axis=1), rate


def duration(path: Path) -> float:
    with wave.open(str(path), "rb") as w:
        return w.getnframes() / w.getframerate()


def resample(samples: np.ndarray, rate: int, target: int = RATE) -> np.ndarray:
    if rate == target or not len(samples):
        return samples
    count = max(1, round(len(samples) * target / rate))
    return np.interp(np.linspace(0, len(samples) - 1, count), np.arange(len(samples)), samples).astype(np.float32)


def encode(samples: np.ndarray, rate: int = RATE) -> bytes:
    """A 16-bit mono WAV file."""
    pcm = (np.clip(samples, -1, 1) * 32767).astype("<i2").tobytes()
    header = b"RIFF" + (36 + len(pcm)).to_bytes(4, "little") + b"WAVEfmt " + (16).to_bytes(4, "little")
    header += (1).to_bytes(2, "little") + (1).to_bytes(2, "little") + rate.to_bytes(4, "little")
    header += (rate * 2).to_bytes(4, "little") + (2).to_bytes(2, "little") + (16).to_bytes(2, "little")
    return header + b"data" + len(pcm).to_bytes(4, "little") + pcm


def convert(path: Path) -> bytes:
    """Any PCM WAV as the board plays it: 16-bit mono at RATE."""
    samples, rate = read(path)
    return encode(resample(samples, rate))
