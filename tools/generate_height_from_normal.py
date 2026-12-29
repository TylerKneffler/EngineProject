"""Makes a height map from a normal map, for relief (parallax) materials whose scan came without one.

The normals are read as slopes and integrated over the whole picture (Frankot-Chellappa, in the
frequency domain), which wraps around: a tiling normal map gives a tiling height map. White is raised.
The printed height scale is the true depth of the relief as a share of the texture's repeat: the
material's Height Scale for a surface as deep as the normals say.

  python tools/generate_height_from_normal.py rock_normal.jpg                 writes rock_height.png beside it
  python tools/generate_height_from_normal.py rock_normal.jpg --material rock.material   also sets it in the material
  --directx       the normal map's green points down (OpenGL, green up, is the default)
  --widest 0.08   keeps only forms narrower than about this share of the picture (default 1: all). Use it
                  where the mesh already has the large forms, as a cliff does.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def integrate(normal, widest=1.0):
    """Heights in picture widths, from unit normals (x right, y up, z out)."""
    height, width = normal.shape[:2]
    z = np.maximum(normal[..., 2], 0.15)
    slope_x, slope_down = -normal[..., 0] / z, normal[..., 1] / z
    u = np.fft.fftfreq(width)[None, :] * width
    v = np.fft.fftfreq(height)[:, None] * width
    square = u * u + v * v
    square[0, 0] = 1.0
    spectrum = (-1j * u * np.fft.fft2(slope_x) - 1j * v * np.fft.fft2(slope_down)) / (2 * np.pi * square)
    spectrum[0, 0] = 0.0
    if widest < 1.0:
        spectrum *= 1.0 - np.exp(-square * widest * widest)
    return np.fft.ifft2(spectrum).real


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("normal", type=Path)
    parser.add_argument("--output", type=Path, help="default: <name>_height.png beside the normal map")
    parser.add_argument("--material", type=Path, help="a .material to give the height map and its scale")
    parser.add_argument("--directx", action="store_true")
    parser.add_argument("--widest", type=float, default=1.0, metavar="SHARE")
    options = parser.parse_args()
    texels = np.asarray(Image.open(options.normal).convert("RGB"), np.float64) / 127.5 - 1.0
    texels /= np.maximum(np.linalg.norm(texels, axis=-1, keepdims=True), 1e-6)
    if options.directx:
        texels[..., 1] *= -1.0
    relief = integrate(texels, options.widest)
    # The few extreme texels would waste the 8 bits.
    low, high = np.percentile(relief, [0.2, 99.8])
    scale = float(high - low)
    name = options.normal.stem
    name = (name[:-7] if name.lower().endswith("_normal") else name) + "_height.png"
    output = options.output or options.normal.with_name(name)
    Image.fromarray((np.clip((relief - low) / max(scale, 1e-9), 0, 1) * 255 + 0.5).astype(np.uint8)).save(output)
    print(f"{output}: height scale {scale:.4f} of the repeat")
    if options.material:
        material = json.loads(options.material.read_text(encoding="utf-8"))
        # Named as the material names its normal map, in the same folder form.
        folder = material.get("normalTexture", "").rpartition("/")[0]
        material["heightTexture"] = f"{folder}/{output.name}" if folder else output.name
        material["heightScale"] = round(min(scale, 0.2), 4)
        options.material.write_text(json.dumps(material, indent=4) + "\n", encoding="utf-8")
        print(f"{options.material}: heightTexture and heightScale set")


if __name__ == "__main__":
    main()
