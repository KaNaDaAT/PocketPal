"""Synthesized placeholder sounds and music. Everything here is generated, so it is free to use."""

from __future__ import annotations

import numpy as np

from .audio import RATE

C_MAJOR_ROOT = 60  # MIDI C4


def _t(seconds: float) -> np.ndarray:
    return np.arange(int(RATE * seconds)) / RATE


def _sweep(f0: float, f1: float, seconds: float) -> np.ndarray:
    """Phase of a tone gliding from f0 to f1 Hz, in cycles."""
    freq = np.geomspace(f0, f1, len(_t(seconds)))
    return np.cumsum(freq) / RATE


def _wave(phase: np.ndarray, shape: str, duty: float = 0.5) -> np.ndarray:
    frac = phase % 1.0
    if shape == "square":
        return np.where(frac < duty, 1.0, -1.0)
    if shape == "triangle":
        return 4 * np.abs(frac - 0.5) - 1
    return np.sin(2 * np.pi * phase)


def _envelope(n: int, attack: float = 0.005, release: float = 0.05) -> np.ndarray:
    a, r = max(1, int(RATE * attack)), max(1, int(RATE * release))
    env = np.ones(n)
    env[:a] = np.linspace(0, 1, min(a, n))[: min(a, n)]
    env[-min(r, n):] *= np.linspace(1, 0, min(r, n))
    return env


def _decay(n: int, speed: float) -> np.ndarray:
    return np.exp(-np.arange(n) / RATE * speed)


def _noise(seconds: float, seed: int, smooth: int = 1) -> np.ndarray:
    rng = np.random.default_rng(seed)
    n = rng.uniform(-1, 1, len(_t(seconds)))
    if smooth > 1:
        n = np.convolve(n, np.ones(smooth) / smooth, mode="same") * np.sqrt(smooth)
    return n


def _mix(*parts: np.ndarray) -> np.ndarray:
    out = np.zeros(max(len(p) for p in parts))
    for p in parts:
        out[: len(p)] += p
    return out


def _gap(seconds: float) -> np.ndarray:
    return np.zeros(int(RATE * seconds))


def jump() -> np.ndarray:
    s = _wave(_sweep(300, 760, 0.16), "square", 0.25)
    return 0.35 * s * _decay(len(s), 12) * _envelope(len(s))


def dash() -> np.ndarray:
    n = _noise(0.3, 1, smooth=6)
    shape = np.sin(np.linspace(0, np.pi, len(n))) ** 2
    return 0.5 * n * shape


def eat() -> np.ndarray:
    chomp = _noise(0.07, 2, smooth=10) * 0.5 + 0.3 * _wave(_sweep(220, 140, 0.07), "triangle")
    chomp *= _decay(len(chomp), 30) * _envelope(len(chomp), 0.002, 0.01)
    return np.concatenate([chomp, _gap(0.05), chomp, _gap(0.05), chomp * 0.8])


def step() -> np.ndarray:
    s = _wave(_sweep(140, 60, 0.05), "sine")
    return 0.3 * s * _decay(len(s), 60) * _envelope(len(s), 0.001, 0.01)


def squeak() -> np.ndarray:
    s = _wave(_sweep(900, 1500, 0.12), "sine")
    return 0.3 * s * _envelope(len(s), 0.005, 0.04)


def ko() -> np.ndarray:
    t = _t(0.6)
    phase = _sweep(620, 150, 0.6) + 0.3 * np.sin(2 * np.pi * 9 * t) / (2 * np.pi)
    s = _wave(phase, "square", 0.5)
    return 0.3 * s * _envelope(len(s), 0.005, 0.15)


def coin() -> np.ndarray:
    a = _wave(_t(0.07) * 988, "square", 0.25)
    b = _wave(_t(0.2) * 1319, "square", 0.25) * _decay(len(_t(0.2)), 12)
    return 0.25 * np.concatenate([a * _envelope(len(a), 0.002, 0.005), b * _envelope(len(b), 0.002, 0.05)])


def spring() -> np.ndarray:
    t = _t(0.4)
    phase = _sweep(200, 700, 0.4) + 0.5 * np.sin(2 * np.pi * 18 * t) / (2 * np.pi)
    s = _wave(phase, "sine")
    return 0.4 * s * _decay(len(s), 5) * _envelope(len(s))


def crate() -> np.ndarray:
    crunch = _noise(0.18, 3, smooth=3) * _decay(len(_t(0.18)), 18)
    thud = _wave(_sweep(110, 50, 0.15), "sine") * _decay(len(_t(0.15)), 20)
    return 0.45 * _mix(crunch, thud)


def menu() -> np.ndarray:
    s = _wave(_t(0.03) * 1100, "sine")
    return 0.2 * s * _decay(len(s), 80)


def game_over() -> np.ndarray:
    notes = [72, 67, 64, 60]
    parts = [_note(m, 0.16 if i < 3 else 0.5, "triangle", 0.35) for i, m in enumerate(notes)]
    return np.concatenate(parts)


def _freq(midi: int) -> float:
    return 440.0 * 2 ** ((midi - 69) / 12)


def _note(midi: int, seconds: float, shape: str, volume: float, duty: float = 0.5) -> np.ndarray:
    s = _wave(_t(seconds) * _freq(midi), shape, duty)
    return volume * s * _envelope(len(s), 0.004, min(0.06, seconds / 3))


def _track(notes: list[tuple[int | None, float]], beat: float, shape: str, volume: float, duty: float = 0.5) -> np.ndarray:
    """notes: (midi or None for a rest, beats)."""
    parts = [_note(m, b * beat, shape, volume, duty) if m is not None else _gap(b * beat) for m, b in notes]
    return np.concatenate(parts)


def _hats(beats: int, beat: float) -> np.ndarray:
    hat = _noise(0.03, 4) * _decay(len(_t(0.03)), 120) * 0.12
    eighth = np.zeros(int(RATE * beat / 2))
    eighth[: len(hat)] = hat
    return np.tile(eighth, beats * 2)


# Chords by root in C major: C, Am, F, G.
_PROGRESSION = (0, -3, 5, 7)


def music_home() -> np.ndarray:
    """A calm loop, 8 bars at 96 bpm."""
    beat = 60 / 96
    lead, bass = [], []
    phrase = [(76, 1), (79, 1), (76, 0.5), (74, 0.5), (72, 1)]
    answers = [[(72, 1), (74, 1), (76, 2)], [(77, 1), (76, 1), (74, 2)], [(72, 1), (71, 1), (72, 2)],
               [(74, 1), (76, 1), (79, 2)]]
    for bar in range(8):
        root = C_MAJOR_ROOT - 12 + _PROGRESSION[bar % 4]
        lead += phrase if bar % 2 == 0 else answers[(bar // 2) % 4]
        bass += [(root, 1), (root + 7, 1), (root + 12, 1), (root + 7, 1)]
    return _mix(_track(lead, beat, "square", 0.16, 0.25), _track(bass, beat, "triangle", 0.3))


def music_game() -> np.ndarray:
    """A brisk loop, 8 bars at 140 bpm."""
    beat = 60 / 140
    lead, bass = [], []
    riffs = [[(72, 0.5), (76, 0.5), (79, 0.5), (76, 0.5), (84, 1), (79, 1)],
             [(81, 0.5), (79, 0.5), (76, 0.5), (72, 0.5), (74, 1), (76, 1)],
             [(77, 0.5), (81, 0.5), (84, 0.5), (81, 0.5), (79, 1), (77, 1)],
             [(79, 0.5), (77, 0.5), (76, 0.5), (74, 0.5), (71, 1), (None, 1)]]
    for bar in range(8):
        root = C_MAJOR_ROOT - 12 + _PROGRESSION[bar % 4]
        lead += riffs[bar % 4]
        bass += [(root, 0.5), (root + 12, 0.5)] * 4
    return _mix(_track(lead, beat, "square", 0.14, 0.5), _track(bass, beat, "triangle", 0.3), _hats(32, beat))


EFFECTS = {
    "jump": jump, "dash": dash, "eat": eat, "step": step, "squeak": squeak, "ko": ko, "coin": coin,
    "spring": spring, "crate": crate, "menu": menu, "game_over": game_over,
}
