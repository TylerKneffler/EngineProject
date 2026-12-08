"""Decodes a cooked KTX2 texture (TextureCook: BC7 / BC5 / BC4 blocks, zstd supercompression) back to
an image, for tools that need the shipped pixels when the source images are not on this machine.

  python tools/ktx2_decode.py <in.ktx2> <out.png> [level]

Needs the `zstandard` package (python -m pip install --user zstandard) and Pillow (its DDS reader
decodes the blocks).
"""

import io
import struct
import sys
from pathlib import Path

# Vulkan format -> (DXGI format, block bytes) for the DDS header Pillow reads.
FORMATS = {145: (98, 16), 146: (99, 16),   # BC7 unorm / srgb
           141: (83, 16), 142: (84, 16),   # BC5 unorm / snorm
           139: (80, 8), 140: (81, 8)}     # BC4 unorm / snorm


def decode(path, level=0):
    """The level as a PIL image (RGBA for BC7, RGB for BC5, L for BC4)."""
    import zstandard
    from PIL import Image
    raw = Path(path).read_bytes()
    vk_format, _, width, height, _, _, _, levels, supercompression = struct.unpack("<9I", raw[12:48])
    if vk_format not in FORMATS:
        raise ValueError(f"{path}: Vulkan format {vk_format} not handled")
    level = min(level, levels - 1)
    offset, length, size = struct.unpack("<QQQ", raw[80 + level * 24: 104 + level * 24])
    data = raw[offset:offset + length]
    if supercompression == 2:
        data = zstandard.ZstdDecompressor().decompress(data, max_output_size=size)
    elif supercompression != 0:
        raise ValueError(f"{path}: supercompression {supercompression} not handled")
    w, h = max(1, width >> level), max(1, height >> level)
    dxgi, _ = FORMATS[vk_format]
    header = bytearray(128)
    struct.pack_into("<4sIIIIIII", header, 0, b"DDS ", 124, 0x1007 | 0x80000, h, w, len(data), 0, 1)
    struct.pack_into("<II4s", header, 76, 32, 0x4, b"DX10")
    struct.pack_into("<I", header, 108, 0x1000)
    dds = bytes(header) + struct.pack("<IIIII", dxgi, 3, 0, 1, 0) + data
    return Image.open(io.BytesIO(dds)).copy()


if __name__ == "__main__":
    decode(sys.argv[1], int(sys.argv[3]) if len(sys.argv) > 3 else 0).save(sys.argv[2])
