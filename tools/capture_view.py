"""Turns GameBackendCapture's capture.ppm files into PNGs an agent or image viewer can open.

One capture: writes <capture>.png beside it.
Two captures (A/B): also writes a side-by-side image and an amplified difference image, and prints the
mean and maximum per-pixel difference, so "no visible change" can be checked rather than eyeballed.

Usage:
  python tools/capture_view.py <capture.ppm or its folder>
  python tools/capture_view.py <before> <after> [--out <folder>] [--gain 8]
"""
import argparse
import pathlib
import sys

from PIL import Image, ImageChops, ImageDraw


def resolve(path):
    p = pathlib.Path(path)
    if p.is_dir():
        p = p / "capture.ppm"
    if not p.is_file():
        sys.exit(f"no capture at {p}")
    return p


def to_png(ppm):
    image = Image.open(ppm).convert("RGB")
    png = ppm.with_suffix(".png")
    image.save(png)
    return image, png


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("captures", nargs="+", help="capture.ppm files or their folders (one or two)")
    parser.add_argument("--out", help="folder for the A/B images (default: the second capture's folder)")
    parser.add_argument("--gain", type=float, default=8.0, help="difference image amplification")
    args = parser.parse_args()
    if len(args.captures) > 2:
        sys.exit("give one capture, or two to compare")

    paths = [resolve(c) for c in args.captures]
    images = []
    for path in paths:
        image, png = to_png(path)
        images.append(image)
        print(f"wrote {png} ({image.width}x{image.height})")
    if len(images) == 1:
        return

    a, b = images
    if a.size != b.size:
        sys.exit(f"sizes differ: {a.size} vs {b.size}; capture both at the same --width/--height")
    out = pathlib.Path(args.out) if args.out else paths[1].parent
    out.mkdir(parents=True, exist_ok=True)

    side = Image.new("RGB", (a.width * 2, a.height))
    side.paste(a, (0, 0))
    side.paste(b, (a.width, 0))
    draw = ImageDraw.Draw(side)
    draw.text((8, 8), "A (before)", fill=(255, 255, 0))
    draw.text((a.width + 8, 8), "B (after)", fill=(255, 255, 0))
    side_path = out / "ab_side_by_side.png"
    side.save(side_path)

    diff = ImageChops.difference(a, b)
    values = list(diff.convert("L").getdata())
    mean = sum(values) / len(values)
    changed = sum(1 for v in values if v > 8) / len(values)
    diff_path = out / "ab_difference.png"
    diff.point(lambda v: min(255, int(v * args.gain))).save(diff_path)
    print(f"wrote {side_path}")
    print(f"wrote {diff_path} (x{args.gain:g})")
    print(f"difference: mean {mean:.2f}/255, max {max(values)}/255, pixels changed >8: {changed:.1%}")


if __name__ == "__main__":
    main()
