"""Glazed wall tile for road tunnels (RoadTunnels' wall material).

Writes Engine/Core/Assets/Roads/Textures/TunnelTile/tunnel_tile_color.png and
tunnel_tile_normal.png: 8 x 8 square tiles per repeat (cream glaze with a slight
tint and value variation per tile, a soft darker rim), grey grout lines, and a
tangent-space normal map in which the grout is recessed and each tile's edge
rounds off. tunnel_tile.material repeats it every 1.2 m (15 cm tiles, as in the
city's vehicular tubes). Run with the system python; needs numpy and Pillow.
"""
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "Engine" / "Core" / "Assets" / "Roads" / "Textures" / "TunnelTile"
SIZE, TILES = 1024, 8
GROUT = 0.045          # grout line width, share of a tile
BEVEL = 0.06           # rounded tile edge, share of a tile
GLAZE = np.array([0.86, 0.82, 0.70])
GROUT_COLOUR = np.array([0.42, 0.41, 0.38])


def main():
    rng = np.random.default_rng(20261210)
    u = (np.arange(SIZE) + 0.5) / SIZE * TILES
    x, y = np.meshgrid(u, u)
    fx, fy = x - np.floor(x), y - np.floor(y)
    # Distance to the tile's edge (share of a tile), inside the grout's half on each side.
    edge = np.minimum(np.minimum(fx, 1 - fx), np.minimum(fy, 1 - fy))
    tile = np.clip((edge - GROUT / 2) / BEVEL, 0.0, 1.0)            # 0 in the grout, 1 on the flat glaze
    # Height: grout down, tile edges rounded up to the flat.
    height = np.sin(tile * np.pi / 2)
    ix, iy = np.floor(x).astype(int) % TILES, np.floor(y).astype(int) % TILES
    tint = rng.normal(0.0, 0.006, (TILES, TILES, 3)) + rng.normal(0.0, 0.022, (TILES, TILES, 1))
    glaze = np.clip(GLAZE + tint[iy, ix], 0, 1)
    rim = 1.0 - 0.10 * (1.0 - tile)                                  # the glaze darker toward the edge
    fine = 1.0 + rng.normal(0.0, 0.012, (SIZE, SIZE, 1))
    colour = np.where(tile[..., None] > 0.0, glaze * rim[..., None], GROUT_COLOUR) * fine
    OUT.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.clip(np.rint(colour * 255), 0, 255).astype(np.uint8)).save(OUT / "tunnel_tile_color.png")
    # Normals from the height (wrapping, so the repeat tiles).
    strength = 2.5
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * strength
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * strength
    normal = np.dstack([-dx, dy, np.ones_like(height)])
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    Image.fromarray(np.rint((normal * 0.5 + 0.5) * 255).astype(np.uint8)).save(OUT / "tunnel_tile_normal.png")
    print(f"wrote {OUT.relative_to(ROOT)}: tunnel_tile_color.png, tunnel_tile_normal.png ({SIZE} px, {TILES} tiles)")


if __name__ == "__main__":
    main()
