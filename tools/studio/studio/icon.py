"""Draws the program icon, a round green pet. Run: python -m studio.icon OUT.ico"""

from __future__ import annotations

import sys
from pathlib import Path

from PIL import Image, ImageDraw

SIZE = 256


def draw() -> Image.Image:
    im = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((8, 8, SIZE - 8, SIZE - 8), fill=(24, 26, 28, 255))
    d.ellipse((48, 64, 208, 224), fill=(92, 192, 143, 255))
    for x in (100, 156):
        d.ellipse((x - 14, 118, x + 14, 152), fill=(24, 26, 28, 255))
        d.ellipse((x - 6, 124, x + 2, 134), fill=(255, 255, 255, 255))
    d.arc((108, 150, 148, 182), 20, 160, fill=(24, 26, 28, 255), width=6)
    return im


def main() -> None:
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "palstudio.ico")
    out.parent.mkdir(parents=True, exist_ok=True)
    draw().save(out, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    print(f"wrote {out}")


if __name__ == "__main__":
    main()
