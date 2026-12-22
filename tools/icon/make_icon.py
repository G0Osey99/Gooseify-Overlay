#!/usr/bin/env python3
"""Draws assets/icon/gooseify.ico: Lucide's bird (assets/fonts/lucide.ttf) on the menu's graphite.

    python3 tools/icon/make_icon.py      (needs Pillow)
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
BIRD = "\ue3c8"  # ICON_BIRD in core/ui/icons.h


def draw(size: int) -> Image.Image:
    k = 8  # drawn large, then scaled down
    n = size * k
    img = Image.new("RGBA", (n, n))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, n - 1, n - 1), radius=n * 0.22, fill="#19191b")
    font = ImageFont.truetype(str(ROOT / "assets/fonts/lucide.ttf"), int(n * (0.86 if size <= 24 else 0.7)))
    d.text((n / 2, n / 2), BIRD, font=font, fill="#6cb4ff", anchor="mm", stroke_width=n // 90 if size <= 24 else 0, stroke_fill="#6cb4ff")
    return img.resize((size, size), Image.LANCZOS)


if __name__ == "__main__":
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    images = [draw(s) for s in sizes]
    images[-1].save(ROOT / "assets/icon/gooseify.ico", sizes=[(s, s) for s in sizes], append_images=images[:-1])
