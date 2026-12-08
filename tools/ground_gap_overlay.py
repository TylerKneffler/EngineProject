"""Marks object-layer placements (grass, weeds, bushes, trees) on a GameBackendCapture frame by how far
their root stands from the terrain under them: a ring at the root and a dotted line straight down (or up)
to the terrain height there, coloured red when the root floats, blue when it is buried, green when it
sits within the tolerance; gaps past --label get their size written beside the ring.

The frame's camera comes from the run's frames.jsonl (game_camera_view / game_camera_projection, written
since 2026-12-08), the placements from the scene's object archive and the ground from its height archive,
so it shows where the saved placements are, not what the renderer drew (no depth test: a placement behind
a wall is marked too; --distance keeps it to the near ones). Also prints the counts per layer in view.

Usage:
  python tools/ground_gap_overlay.py <capture run folder> [--terrain <dir with world.objects/.heights>]
      [--layers "Overgrowth weeds,Overgrowth bushes"] [--distance 60] [--tolerance 0.15] [--label 0.3]
Writes ground_gaps.png beside capture.png.
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_ground_rule as ground_rule  # noqa: E402  (Heights: the height archive sampler)
import terrain_object_archive as toa  # noqa: E402

DEFAULT_TERRAIN = ground_rule.TERRAIN   # the apocalypse city's archives
FLOAT, BURIED, OK = (255, 40, 40), (60, 140, 255), (60, 220, 90)


def camera(run):
    """(view, projection) of the run's last frame with a camera, column-major 4x4 numpy arrays."""
    last = None
    for line in (run / "frames.jsonl").read_text().splitlines():
        record = json.loads(line)
        if "game_camera_view" in record:
            last = record
    if last is None:
        sys.exit(f"{run}/frames.jsonl has no game_camera_view (capture with a GameBackendCapture from 2026-12-08 on)")
    to = lambda values: np.array(values, dtype=np.float64).reshape(4, 4).T   # column-major -> rows
    return to(last["game_camera_view"]), to(last["game_camera_projection"]), np.array(last["game_camera_position"])


def project(points, view, projection, width, height):
    """Screen pixels (x, y) and view depth of world points (n x 3)."""
    homogeneous = np.column_stack([points, np.ones(len(points))])
    eye = homogeneous @ view.T
    clip = eye @ projection.T
    w = clip[:, 3]
    with np.errstate(divide="ignore", invalid="ignore"):
        x = (clip[:, 0] / w * 0.5 + 0.5) * width
        y = (0.5 - clip[:, 1] / w * 0.5) * height
    return x, y, w


def dotted(draw, a, b, colour, dash=4, gap=3):
    length = math.dist(a, b)
    if length < 1:
        return
    step = (b[0] - a[0]) / length, (b[1] - a[1]) / length
    at = 0.0
    while at < length:
        end = min(at + dash, length)
        draw.line([(a[0] + step[0] * at, a[1] + step[1] * at), (a[0] + step[0] * end, a[1] + step[1] * end)],
                  fill=colour, width=2)
        at = end + gap


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("run", help="capture run folder (capture.png and frames.jsonl)")
    parser.add_argument("--terrain", default=str(DEFAULT_TERRAIN))
    parser.add_argument("--layers", default="Overgrowth weeds,Overgrowth bushes,Overgrowth trees")
    parser.add_argument("--distance", type=float, default=60.0, help="metres from the camera")
    parser.add_argument("--tolerance", type=float, default=0.15, help="metres counted as on the ground")
    parser.add_argument("--label", type=float, default=0.3, help="write the gap beside rings past this (m)")
    args = parser.parse_args()

    run = Path(args.run)
    image = Image.open(run / "capture.png").convert("RGB")
    width, height = image.size
    view, projection, eye = camera(run)
    terrain = Path(args.terrain)
    header, _, cells = toa.read(terrain / "world.objects")
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    heights = ground_rule.Heights(terrain / "world.heights")
    spacing = span_x / heights.cells_x
    wanted = [name.strip() for name in args.layers.split(",") if name.strip()]

    reach = int(math.ceil(args.distance / span_x)) + 1
    home = int(math.floor(eye[0] / span_x)), int(math.floor(eye[2] / span_z))
    roots = {name: [] for name in wanted}
    for cz in range(home[1] - reach, home[1] + reach + 1):
        for cx in range(home[0] - reach, home[0] + reach + 1):
            for name, placements, *_ in cells.get((cx, cz), []):
                if name in roots:
                    roots[name].extend((cx * span_x + p[1][0], p[1][1], cz * span_z + p[1][2]) for p in placements)

    draw = ImageDraw.Draw(image)
    for name in wanted:
        if not roots[name]:
            print(f"{name}: none within {args.distance:g} m")
            continue
        root = np.array(roots[name], dtype=np.float64)
        near = np.hypot(root[:, 0] - eye[0], root[:, 2] - eye[2]) <= args.distance
        root = root[near]
        ground = heights.at(root[:, 0], root[:, 2], span_x, spacing)
        has = ~np.isnan(ground)
        root, ground = root[has], ground[has]
        below = root.copy()
        below[:, 1] = ground
        rx, ry, rw = project(root, view, projection, width, height)
        gx, gy, gw = project(below, view, projection, width, height)
        seen = (rw > 0.1) & (gw > 0.1) & (rx > -20) & (rx < width + 20) & (ry > -20) & (ry < height + 20)
        gap = root[:, 1] - ground
        counts = {"floating": 0, "buried": 0, "on ground": 0}
        # Far ones first, so near rings and labels draw on top.
        for i in sorted(np.flatnonzero(seen), key=lambda k: -rw[k]):
            g = float(gap[i])
            colour = FLOAT if g > args.tolerance else BURIED if g < -args.tolerance else OK
            counts["floating" if colour is FLOAT else "buried" if colour is BURIED else "on ground"] += 1
            radius = max(3.0, min(12.0, 120.0 / rw[i]))
            if colour is not OK:
                dotted(draw, (rx[i], ry[i]), (gx[i], gy[i]), colour)
                draw.line([(gx[i] - radius, gy[i]), (gx[i] + radius, gy[i])], fill=colour, width=2)
            draw.ellipse([rx[i] - radius, ry[i] - radius, rx[i] + radius, ry[i] + radius], outline=colour, width=2)
            if abs(g) > args.label:
                draw.text((rx[i] + radius + 2, ry[i] - 6), f"{g:+.2f} m", fill=colour)
        in_view = int(seen.sum())
        print(f"{name}: {in_view} in view within {args.distance:g} m: " +
              ", ".join(f"{count} {kind}" for kind, count in counts.items()) +
              (f"; gap median {np.median(gap[seen]):+.2f} m, largest {gap[seen].max():+.2f} / "
               f"{gap[seen].min():+.2f} m" if in_view else ""))
    out = run / "ground_gaps.png"
    image.save(out)
    print(f"wrote {out}")


if __name__ == "__main__":
    main()
