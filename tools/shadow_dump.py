"""Reads a sun shadow atlas dump (ENGINE_SHADOW_DUMP=<path>, written by
SceneRendererDirectionalShadowSubmission) and shows it from the light.

For each cascade tile: the world position of every texel's stored depth (the
nearest caster to the sun there, or the ground), as a height image, and the
hole texels: ground under casters, a texel whose stored point lies near the
ground while all eight around it hold casters well above it (light the
shadow map lets through). Prints where the holes are and what surrounds them.

Usage: python tools/shadow_dump.py <path> [--cascade N] [--rise 30] [--out <png>]
       [--box x0 z0 x1 z1]   (only holes whose ground point is in the box)
"""

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def load(path):
    meta = json.loads(Path(f"{path}.json").read_text())
    depth = np.fromfile(f"{path}.f32", dtype=np.float32).reshape(meta["height"], meta["width"])
    return meta, depth


def tile_points(meta, depth, cascade):
    """World points (H x W x 3) of a cascade tile's stored depths, and a mask of
    texels holding anything (reverse-Z: 0 is the clear value, nothing drawn)."""
    size = meta["tileSize"]
    tile = meta["tiles"][cascade]
    x0, y0 = (tile & 1) * size, (tile >> 1) * size
    d = depth[y0:y0 + size, x0:x0 + size].astype(np.float64)
    vp = np.array(meta["viewProjections"][cascade], dtype=np.float64).reshape(4, 4).T   # glm is column-major
    inverse = np.linalg.inv(vp)
    v, u = np.mgrid[0:size, 0:size]
    ndc = np.stack([(u + .5) / size * 2 - 1, 1 - (v + .5) / size * 2, d, np.ones_like(d)], axis=-1)
    world = ndc @ inverse.T
    world = world[..., :3] / world[..., 3:4]
    return world, d > 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("path")
    parser.add_argument("--cascade", type=int, default=2)
    parser.add_argument("--rise", type=float, default=30.0, help="m a neighbour must stand above a hole")
    parser.add_argument("--out", default=None)
    parser.add_argument("--box", type=float, nargs=4, default=None)
    args = parser.parse_args()

    meta, depth = load(args.path)
    print(f"atlas {meta['width']}x{meta['height']}, tile {meta['tileSize']}, cascades {meta['cascades']}, "
          f"tiles {meta['tiles']}, to light {meta['toLight']}")
    world, drawn = tile_points(meta, depth, args.cascade)
    y = np.where(drawn, world[..., 1], np.nan)
    ground = np.nanpercentile(y, 5)
    print(f"cascade {args.cascade}: drawn {drawn.mean():.1%} of texels, heights {np.nanmin(y):.1f}..{np.nanmax(y):.1f}, "
          f"ground ~{ground:.1f}")

    # Holes: low texels whose 8 neighbours all stand `rise` m higher.
    low = drawn & (y < ground + 2.0)
    high = np.nan_to_num(y, nan=-1e9) > ground + args.rise
    neighbours = np.zeros_like(high, dtype=np.int32)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if dx or dy:
                neighbours += np.roll(np.roll(high, dy, 0), dx, 1)
    holes = low & (neighbours == 8)
    hv, hu = np.nonzero(holes)
    points = world[hv, hu]
    if args.box:
        x0, z0, x1, z1 = args.box
        inside = (points[:, 0] >= min(x0, x1)) & (points[:, 0] <= max(x0, x1)) & \
                 (points[:, 2] >= min(z0, z1)) & (points[:, 2] <= max(z0, z1))
        hv, hu, points = hv[inside], hu[inside], points[inside]
    print(f"holes: {len(hv)}")
    if len(hv):
        print(f"  ground points x {points[:,0].min():.1f}..{points[:,0].max():.1f}, "
              f"z {points[:,2].min():.1f}..{points[:,2].max():.1f}")
        # The casters around the holes: world positions of the neighbours.
        around = []
        for v, u in zip(hv, hu):
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    if dx or dy:
                        around.append(world[v + dy, u + dx])
        around = np.array(around)
        print(f"  casters around them: x {np.percentile(around[:,0],5):.1f}..{np.percentile(around[:,0],95):.1f}, "
              f"y {np.percentile(around[:,1],5):.1f}..{np.percentile(around[:,1],95):.1f}, "
              f"z {np.percentile(around[:,2],5):.1f}..{np.percentile(around[:,2],95):.1f}")
        # Hole spacing in texels (a lattice says seams).
        if len(hu) > 2:
            order = np.lexsort((hu, hv))
            du = np.diff(hu[order]); dv = np.diff(hv[order])
            same_row = dv == 0
            if same_row.any():
                print(f"  spacing along tile rows (texels): median {np.median(du[same_row]):.0f}")
        for v, u, p in list(zip(hv, hu, points))[:12]:
            ring = [world[v + dy, u + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1) if dx or dy]
            ring_y = np.array([r[1] for r in ring])
            print(f"   texel ({u},{v}) ground ({p[0]:.1f}, {p[1]:.1f}, {p[2]:.1f}); neighbours y "
                  f"{ring_y.min():.1f}..{ring_y.max():.1f}, at x {np.mean([r[0] for r in ring]):.1f} "
                  f"z {np.mean([r[2] for r in ring]):.1f}")

    if args.out:
        top = np.nanmax(y)
        shade = np.nan_to_num((y - ground) / max(top - ground, 1.0), nan=0.0)
        image = np.stack([shade, shade, shade], axis=-1)
        image[~drawn] = (0.0, 0.0, 0.3)
        image[holes] = (1.0, 0.0, 0.0)
        Image.fromarray((np.clip(image, 0, 1) * 255).astype(np.uint8)).save(args.out)
        print("wrote", args.out)


if __name__ == "__main__":
    main()
