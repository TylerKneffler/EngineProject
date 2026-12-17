"""The distant grass image: a seamless square of the near grass seen from above.

    python tools/generate_grass_sheet.py

Draws the blades of the GPU grass (Assets/Grass/EngineShaders/GrassBlades/GrassBlades.hlsl
and Assets/Shaders/GrassBlades.hlsl: density, heights, clumps, pockets, bend and
palettes; keep in step) over SIZE metres that repeat. RGB is the colour of the
highest blade at each texel, alpha its height as a share of the tallest blade.
GrassField's sheets (sheetLayers) show, at each height, the grass that reaches
it. The colour carries the light lost between the blades (PSGrassMain does not
darken the roots of textured grass).
Writes Assets/Textures/Grass/grass_sheet.ktx2 and Assets/Materials/Grass/grass_sheet.material.
"""
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402

ASSETS = Path(__file__).resolve().parents[1] / "Engine/Core/Assets"
SIZE, PIXELS = 16.0, 1024
SHORT_DENSITY, TALL_DENSITY, SHORT_UNDER_TALL = 300.0, 350.0, 0.25
SHORT_HEIGHT, TALL_HEIGHT = (0.15, 0.45), (0.70, 1.05)
CLUMP, TUSSOCK = 0.8, 16.0 / 7
POCKET_WIDTH, POCKET_THINNING, POCKET_LOWERING = 0.3, 0.9, 0.7
DRY_SHARE, WIDTH = 0.12, 0.0095
STEPS = 28
# The pockets between tussocks are drawn fainter than the blades' (0.7), as from
# far off their even spacing reads as scales; TINT brings the lit sheets to the
# blades' mean colour where the two meet (landscape_demo, measured 2026-12-16).
SHEET_POCKET_SHADE = 0.3
TINT = (0.57, 0.6, 0.55)
CUTOFF = 0.1   # GrassField.cpp SheetCutoff
PALETTE = {False: ((0.03, 0.065, 0.018), (0.065, 0.125, 0.032), (0.115, 0.175, 0.055)),
           True: ((0.016, 0.036, 0.011), (0.05, 0.10, 0.026), (0.16, 0.22, 0.07))}
DRY_TIP = (0.30, 0.26, 0.13)


def voronoi(points, size, random, low=0.0, span=1.0):
    """Index, offset and the two nearest distances of a repeating jittered grid."""
    cells = int(round(SIZE / size))
    size = SIZE / cells
    sites = (np.stack(np.meshgrid(np.arange(cells), np.arange(cells), indexing="ij"), -1) + low +
             span * random.random((cells, cells, 2))) * size
    cell = np.floor(points / size).astype(int)
    best = np.full(len(points), np.inf)
    second = best.copy()
    index, offset = np.zeros(len(points), int), np.zeros_like(points)
    for dx in (-1, 0, 1):
        for dz in (-1, 0, 1):
            at = cell + (dx, dz)
            wrapped = at % cells
            to = points - (sites[wrapped[:, 0], wrapped[:, 1]] + (at - wrapped) * size)
            distance = np.linalg.norm(to, axis=1)
            closer = distance < best
            second = np.where(closer, best, np.minimum(second, distance))
            best = np.where(closer, distance, best)
            index = np.where(closer, wrapped[:, 0] * cells + wrapped[:, 1], index)
            offset[closer] = to[closer]
    return index, offset, best, second, cells * cells


def grow(random, short, tall_density):
    """Blades over the square: root, control, tip, facing and colour along them."""
    count = int((short + tall_density) * SIZE * SIZE)
    root = random.random((count, 2)) * SIZE
    tall = random.random(count) * (short + tall_density) < tall_density
    clump, outward, near, _, clumps = voronoi(root, CLUMP, random)
    _, _, first, second, _ = voronoi(root, TUSSOCK, random, 0.15, 0.7)
    pocket = 1.0 - wa_smoothstep(0.0, TUSSOCK * POCKET_WIDTH, second - first)
    keep = tall | (random.random(count) >= pocket * POCKET_THINNING)
    root, tall, clump, outward, near, pocket = (a[keep] for a in (root, tall, clump, outward, near, pocket))
    count = len(root)
    clump_scale = (0.78 + 0.44 * random.random(clumps))[clump]
    lean_angle, lean_amount = (random.random(clumps) * 2 * np.pi)[clump], (0.05 + 0.12 * random.random(clumps))[clump]
    hue = random.random(clumps)[clump]
    r = random.random(count)
    height = np.where(tall, TALL_HEIGHT[0] + (TALL_HEIGHT[1] - TALL_HEIGHT[0]) * r,
                      SHORT_HEIGHT[0] + (SHORT_HEIGHT[1] - SHORT_HEIGHT[0]) * r ** 1.6)
    height *= clump_scale * np.where(tall, 1.0, 1.0 - POCKET_LOWERING * pocket)
    fan = np.arctan2(outward[:, 0], outward[:, 1]) + (random.random(count) - 0.5) * 1.2
    yaw = np.where(random.random(count) < 0.6, fan, random.random(count) * 2 * np.pi)
    rim = np.clip(near / (CLUMP * 0.7), 0, 1)
    bend = np.radians(np.where(tall, 4 + 26 * rim ** 2, 5 + 38 * rim ** 2) + (random.random(count) - 0.5) * 14)
    dry, shade = random.random(count) < DRY_SHARE, random.random(count)
    facing = np.stack([np.sin(yaw), np.zeros(count), np.cos(yaw)], 1)
    up = np.array([0.0, 1.0, 0.0])
    tip = up * np.cos(bend)[:, None] + facing * np.sin(bend)[:, None]
    tip += np.stack([np.cos(lean_angle) * lean_amount, np.zeros(count), np.sin(lean_angle) * lean_amount], 1)
    tip = wa.normalize(tip) * height[:, None]
    control = up * (height * 0.55)[:, None]
    palette = np.array([PALETTE[False], PALETTE[True]])[tall.astype(int)]
    tips = np.where(dry[:, None], DRY_TIP, palette[:, 2])
    tint = (0.88 + 0.24 * shade)[:, None] * np.stack([1 + (hue - 0.5) * 0.16, np.ones(count), 1 - (hue - 0.5) * 0.2], 1)

    def at(t):
        c = palette[:, 0] + (palette[:, 1] - palette[:, 0]) * t * 2 if t < 0.5 else palette[:, 1] + (tips - palette[:, 1]) * (t * 2 - 1)
        pocket_shade = 1 - pocket * SHEET_POCKET_SHADE
        c = c * tint * (pocket_shade + (1 - pocket_shade) * 0.5 * t)[:, None]
        # PSGrassMain's depth in the mass, between its sky and sun floors.
        return control * (2 * t * (1 - t)) + tip * t * t, c * (0.42 + 0.58 * wa_smoothstep(0.0, 0.75, t))
    return root, facing, at


def write(name, colour, alpha, cutoff, **fields):
    image = np.concatenate([wa.linear_to_srgb(np.clip(colour, 0, 1)), alpha[..., None]], -1)
    with tempfile.TemporaryDirectory() as folder:
        png = Path(folder) / f"{name}.png"
        wa.write_png(png, image)
        texture = wa.cook(png, ASSETS / f"Textures/Grass/{name}.ktx2", "color", cutoff, **fields)
    wa.write_material(ASSETS / f"Materials/Grass/{name}.material", baseColorTexture=wa.asset_path(texture),
                      alphaMode="Mask", alphaCutoff=cutoff, alphaEdgeFade=0, doubleSided=True, castsShadows=False,
                      baseColor=TINT, useVertexColors=True, roughness=0.9, foliageTranslucency=0.8)


def main():
    random = np.random.default_rng(18731)
    root, facing, at = grow(random, SHORT_DENSITY * SHORT_UNDER_TALL, TALL_DENSITY)
    count = len(root)
    tallest = TALL_HEIGHT[1] * 1.1
    top = np.zeros(PIXELS * PIXELS)
    colour = np.zeros((PIXELS * PIXELS, 3))
    across = np.stack([facing[:, 2], -facing[:, 0]], 1)
    for step in range(STEPS):
        t = (step + 0.5) / STEPS
        point, c = at(t)
        for side in (-0.5, 0.5):
            place = root + point[:, [0, 2]] + across * side * WIDTH
            pixel = np.floor(place / SIZE * PIXELS).astype(int) % PIXELS
            texel = pixel[:, 1] * PIXELS + pixel[:, 0]
            order = np.argsort(point[:, 1], kind="stable")     # the highest is written last
            texel, level, value = texel[order], point[order, 1], c[order]
            last = np.full(PIXELS * PIXELS, -1)
            last[texel] = np.arange(len(texel))
            hit = np.nonzero(last >= 0)[0]
            hit = hit[level[last[hit]] > top[hit]]
            top[hit], colour[hit] = level[last[hit]], value[last[hit]]
    covered = (top > 0).astype(float).reshape(PIXELS, PIXELS)
    alpha = np.clip(top / tallest, 0, 1).reshape(PIXELS, PIXELS)
    colour = wa.push_pull_fill(colour.reshape(PIXELS, PIXELS, 3), covered)
    write("grass_sheet", colour, alpha, CUTOFF, alpha_fill=True)
    print(f"grass_sheet: {count} blades, covers {covered.mean():.0%}, mean height {alpha.mean() * tallest:.2f} m, "
          f"mean colour {(colour * covered[..., None]).sum((0, 1)) / covered.sum()}")


def wa_smoothstep(low, high, value):
    t = np.clip((value - low) / (high - low), 0, 1)
    return t * t * (3 - 2 * t)


if __name__ == "__main__":
    main()
