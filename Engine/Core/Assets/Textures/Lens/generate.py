"""Regenerate the self-authored lens dirt image (requires Pillow and numpy).

Bright where the front lens element is dirty, black where it is clean: soft
out-of-focus dust discs, fine specks, and a few smudges.
"""

from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).parent
WIDTH, HEIGHT = 1024, 576
rng = np.random.default_rng(7)


def discs(count, radius, strength, blur, rim):
    layer = np.zeros((HEIGHT, WIDTH), np.float32)
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH]
    for _ in range(count):
        # Denser toward the edges, where cleaning misses.
        while True:
            cx, cy = rng.uniform(0, WIDTH), rng.uniform(0, HEIGHT)
            if rng.uniform() < 0.35 + np.hypot(cx / WIDTH - 0.5, cy / HEIGHT - 0.5):
                break
        r = rng.uniform(*radius)
        distance = np.hypot(x - cx, (y - cy) * rng.uniform(0.9, 1.1)) / r
        body = np.clip((1 - distance) * r / blur, 0, 1)
        edge = np.exp(-((distance - 0.92) / 0.06) ** 2) * rim
        layer += (body * (0.55 + 0.45 * distance.clip(0, 1)) + edge * body) * rng.uniform(*strength)
    return layer


def smudges(count):
    image = Image.new("L", (WIDTH, HEIGHT))
    draw = ImageDraw.Draw(image)
    for _ in range(count):
        cx, cy = rng.uniform(0, WIDTH), rng.uniform(0, HEIGHT)
        angle, length = rng.uniform(0, np.pi), rng.uniform(80, 260)
        for stroke in range(14):
            offset = (stroke - 7) * rng.uniform(3, 6)
            ox, oy = cx - np.sin(angle) * offset, cy + np.cos(angle) * offset
            dx, dy = np.cos(angle) * length / 2, np.sin(angle) * length / 2
            draw.line((ox - dx, oy - dy, ox + dx, oy + dy), fill=int(rng.uniform(15, 70)), width=2)
    return np.asarray(image.filter(ImageFilter.GaussianBlur(5)), np.float32) / 255


dirt = (discs(90, (10, 46), (0.03, 0.16), 5, 0.6)
        + discs(260, (2, 7), (0.08, 0.4), 2, 0.0)
        + smudges(9) * 0.6)
# Slightly warm and cool dust.
tint = np.stack([dirt, dirt * 0.97, dirt * 0.92], -1)
Image.fromarray((np.clip(tint, 0, 1) * 255).astype(np.uint8)).save(ROOT / "lens_dirt.png")
