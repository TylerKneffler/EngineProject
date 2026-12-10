"""Flicker check for still-camera captures: which pixels change from frame to frame.

Capture a burst of consecutive frames with the camera still, e.g.
  GameBackendCapture --scene <scene> --backend vulkan --camera-position x,y,z --camera-target x,y,z
      --warmup 1500 --frames 220 --capture-every 100 --capture-burst 4 --out <dir>
(seq_<n>.ppm: frames 0-3, 100-103, 200-203 of the measured run). Then

  python tools/flicker_overlay.py <run folder with seq_*.ppm> [<another run> ...] [--threshold 12]
      [--crop x0,y0,x1,y1]

For each run it writes flicker_red.png beside the frames: the last frame darkened, every pixel that
changed by more than the threshold (0-255, largest channel) between two consecutive frames of a
burst painted red (brighter = bigger change), and prints the share of such pixels. Compare runs at
the same pose (e.g. a feature on and off): what one shows red and the other not is that feature's
flicker. A static scene still shows some edge noise from the temporal jitter (the baseline).
"""

import argparse
import re
from pathlib import Path

import numpy as np
from PIL import Image


def bursts(folder):
    """The run's seq_<n>.ppm frames grouped into runs of consecutive frame numbers."""
    frames = sorted((int(re.search(r"seq_(\d+)", p.name).group(1)), p) for p in folder.glob("seq_*.ppm"))
    groups, last = [], None
    for number, path in frames:
        if last is None or number != last + 1:
            groups.append([])
        groups[-1].append(path)
        last = number
    return groups


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("runs", nargs="+", type=Path)
    parser.add_argument("--threshold", type=int, default=12)
    parser.add_argument("--crop", help="x0,y0,x1,y1: also write flicker_red_crop.png")
    args = parser.parse_args()
    for run in args.runs:
        groups = [g for g in bursts(run) if len(g) > 1]
        if not groups:
            print(f"{run}: no bursts of seq_*.ppm frames")
            continue
        change, last = None, None
        for group in groups:
            images = [np.asarray(Image.open(p).convert("RGB"), dtype=np.int16) for p in group]
            for a, b in zip(images, images[1:]):
                d = np.abs(a - b).max(axis=2)
                change = d if change is None else np.maximum(change, d)
            last = images[-1]
        out = last.astype(np.float32) * 0.45
        mask = change > args.threshold
        strength = np.clip(change / 64.0, 0.4, 1.0)
        out[mask] = np.stack([255.0 * strength[mask], np.zeros(mask.sum()), np.zeros(mask.sum())], axis=1)
        image = Image.fromarray(out.astype(np.uint8))
        image.save(run / "flicker_red.png")
        if args.crop:
            image.crop(tuple(int(v) for v in args.crop.split(","))).save(run / "flicker_red_crop.png")
        pairs = sum(len(g) - 1 for g in groups)
        print(f"{run}: {pairs} frame pairs, {mask.mean() * 100:.2f}% of pixels flicker (> {args.threshold}/255)"
              f" -> {run / 'flicker_red.png'}")


if __name__ == "__main__":
    main()
