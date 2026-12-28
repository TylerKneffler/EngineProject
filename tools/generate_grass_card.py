"""The far grass cards' image: a strip of grass seen from the side that repeats across.

    python tools/generate_grass_card.py

Each GPU grass card (Assets/Shaders/GrassCards.hlsl) shows a part of the strip, a card
standing for many blades. RGB is the blades' colour, darker toward the roots as
PSGrassMain shades the near blades (it does not for textured grass), alpha their
outline. Colours are the blades' (generate_grass_sheet.py; keep in step).
Writes Assets/Textures/Grass/grass_card.ktx2 and Assets/Materials/Grass/grass_card.material.
"""
import tempfile
from pathlib import Path

import numpy as np

import generate_grass_sheet as sheet
import woodland_assets as wa

WIDTH, HEIGHT, SCALE = 1024, 64, 4      # texels; drawn SCALE times finer
COLUMNS = 64                            # blades side by side in the strip
CUTOFF = 0.35
# Brings the lit cards to the blades they stand among (grass_test, 2026-12-27).
GAIN = (0.8, 0.82, 0.8)


def main():
    random = np.random.default_rng(18731)
    wide, high = WIDTH * SCALE, HEIGHT * SCALE
    colour, alpha = np.zeros((high, wide, 3)), np.zeros((high, wide))
    column = wide / COLUMNS
    # Back to front: the rows behind are darker and taller, the front ones lower.
    for depth in (0.0, 1.0):
        count = int(COLUMNS * 0.8)
        for place in (np.arange(count) + random.random(count)) * wide / count:
            tall = random.random() < 0.7
            top = (0.98 - 0.25 * depth) * (0.55 + 0.45 * random.random() ** 0.7)
            lean = random.normal(0, 1.1) * column
            width = column * (0.62 + 0.4 * random.random())
            palette = [np.array(c) for c in sheet.PALETTE[tall]]
            if random.random() < sheet.DRY_SHARE:
                palette[2] = np.array(sheet.DRY_TIP)
            shade = (0.88 + 0.24 * random.random()) * (0.8 + 0.2 * depth)
            rows = int(top * high)
            for row in range(rows):
                t = row / rows
                half = 0.5 * width * (1.0 if t < 0.4 else ((1 - t) / 0.6) ** 0.7)
                middle = place + lean * t * t
                texels = np.arange(int(np.floor(middle - half)), int(np.ceil(middle + half))) % wide
                c = palette[0] + (palette[1] - palette[0]) * t * 2 if t < 0.5 else \
                    palette[1] + (palette[2] - palette[1]) * (t * 2 - 1)
                level = row / high      # depth in the mass, not along the blade
                colour[high - 1 - row, texels] = c * shade * (0.55 + 0.45 * sheet.wa_smoothstep(0.0, 0.5, level))
                alpha[high - 1 - row, texels] = 1.0
    filled = wa.push_pull_fill(colour, alpha)
    small = lambda image: image.reshape(HEIGHT, SCALE, WIDTH, SCALE, -1).mean((1, 3))
    weight = small(alpha[..., None])
    rgb = np.where(weight > 0, small(colour * alpha[..., None]) / np.maximum(weight, 1e-6), small(filled))
    image = np.concatenate([wa.linear_to_srgb(np.clip(rgb, 0, 1)), weight], -1)
    with tempfile.TemporaryDirectory() as folder:
        png = Path(folder) / "grass_card.png"
        wa.write_png(png, image)
        texture = wa.cook(png, sheet.ASSETS / "Textures/Grass/grass_card.ktx2", "color", CUTOFF)
    wa.write_material(sheet.ASSETS / "Materials/Grass/grass_card.material", baseColorTexture=wa.asset_path(texture),
                      alphaMode="Mask", alphaCutoff=CUTOFF, alphaEdgeFade=0, doubleSided=True, castsShadows=False,
                      baseColor=GAIN, useVertexColors=True, roughness=0.9, foliageTranslucency=0.8,
                      shader="Assets/Shaders/GrassCards.hlsl")
    print(f"grass_card: covers {weight.mean():.0%}, mean colour {(rgb * weight).sum((0, 1)) / weight.sum()}")


if __name__ == "__main__":
    main()
