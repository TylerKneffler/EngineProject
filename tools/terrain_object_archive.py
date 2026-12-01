"""Writes and reads TerrainObjectArchive files (the baked object placements a
TerrainManager streams per cell, `TerrainManager.objectArchive`), as
Engine/Core/Components/Terrain/TerrainObjectArchive.cpp does, version 4.

Layout (see TerrainObjectArchive.h):
  u64 "TRNROBJA", u32 version, i32 extent, i32 cellsX, i32 cellsY, f32 cellWidth, f32 cellDepth,
  u32 layer count, per layer: u32 name length, name, u32 template length, template,
  u32 asset count, per asset: u32 length, path,
  (2 extent + 1)^2 cell entries (rows along +z from (-extent, -extent)): u64 offset, u32 stored, u32 raw,
  the zlib cell blocks.
Templates are TerrainObjectLayer JSON without placements (the engine's
AssetParse also reads plain JSON). Placements here are cell-local.

A placement is a tuple (asset, (x, y, z), yaw_degrees, scale, (sx, sy, sz))
with an optional sixth item, the normal (default (0, 1, 0)). Layers are
written exact (flag 2: f32 positions and yaws) when `exact` is set or any
placement is stretched, as the engine does.
"""

import json
import math
import struct
import zlib
from pathlib import Path

MAGIC = 0x414A424F524E5254       # "TRNROBJA"
VERSION = 4
STRETCH, EXACT = 1, 2


def _quantize(value, span):
    return min(max(int(round(value / span * 65535.0)), 0), 65535)


def _cell_block(layers, layer_index, assets, asset_index, span_x, span_z):
    raw = bytearray(struct.pack("<H", 0))
    written = 0
    for name, placements, exact in layers:
        if not placements:
            continue
        records = []
        for p in placements:
            asset, (x, y, z), yaw, scale, stretch = p[:5]
            normal = p[5] if len(p) > 5 else (0.0, 1.0, 0.0)
            if asset not in asset_index:
                asset_index[asset] = len(assets)
                assets.append(asset)
            length = math.sqrt(sum(c * c for c in normal)) or 1.0
            nx, nz = normal[0] / length, normal[2] / length
            wrapped = math.fmod(yaw, 360.0)
            if wrapped < 0:
                wrapped += 360.0
            records.append((asset_index[asset], _quantize(x, span_x), _quantize(z, span_z),
                            min(max(int(round(y * 16)), -32768), 32767),
                            min(max(int(round(nx * 127)), -127), 127), min(max(int(round(nz * 127)), -127), 127),
                            int(round(wrapped / 360.0 * 256)) & 255, min(max(int(round(scale * 40)), 1), 255),
                            tuple(stretch), (x, y, z), yaw))
        records.sort(key=lambda r: (r[0], r[1]))   # stable, as std::stable_sort
        n = len(records)
        raw += struct.pack("<HI", layer_index[name], n)
        raw += struct.pack(f"<{n}H", *(r[0] for r in records))
        previous, deltas = 0, []
        for r in records:
            deltas.append((r[1] - previous) & 0xFFFF)
            previous = r[1]
        raw += struct.pack(f"<{n}H", *deltas)
        raw += struct.pack(f"<{n}H", *(r[2] for r in records))
        raw += struct.pack(f"<{n}h", *(r[3] for r in records))
        raw += struct.pack(f"<{n}b", *(r[4] for r in records))
        raw += struct.pack(f"<{n}b", *(r[5] for r in records))
        raw += struct.pack(f"<{n}B", *(r[6] for r in records))
        raw += struct.pack(f"<{n}B", *(r[7] for r in records))
        stretched = any(r[8] != (1.0, 1.0, 1.0) for r in records)
        exact = exact or stretched
        raw += struct.pack("<B", (STRETCH if stretched else 0) | (EXACT if exact else 0))
        if stretched:
            for axis in range(3):
                raw += struct.pack(f"<{n}f", *(r[8][axis] for r in records))
        if exact:
            for axis in range(3):
                raw += struct.pack(f"<{n}f", *(r[9][axis] for r in records))
            raw += struct.pack(f"<{n}f", *(r[10] for r in records))
        written += 1
    if not written:
        return b"", 0
    struct.pack_into("<H", raw, 0, written)
    return zlib.compress(bytes(raw), 9), len(raw)


def write(path, extent, cells_x, cells_y, cell_width, cell_depth, templates, cells):
    """templates: [(layer name, template dict)]; cells: {(cx, cz): [(layer name,
    placements, exact)]} with cell-local placements. Returns the file size."""
    layer_index = {name: i for i, (name, _) in enumerate(templates)}
    span_x, span_z = cells_x * cell_width, cells_y * cell_depth
    side = 2 * extent + 1
    assets, asset_index, blocks = [], {}, []
    for cz in range(-extent, extent + 1):
        for cx in range(-extent, extent + 1):
            layers = [entry for entry in cells.get((cx, cz), []) if entry[0] in layer_index]
            blocks.append(_cell_block(layers, layer_index, assets, asset_index, span_x, span_z)
                          if layers else (b"", 0))
    head = bytearray(struct.pack("<QIiiiffI", MAGIC, VERSION, extent, cells_x, cells_y,
                                 cell_width, cell_depth, len(templates)))
    for name, template in templates:
        name_bytes = name.encode("utf-8")
        data = json.dumps(template, separators=(",", ":")).encode("utf-8")
        head += struct.pack("<I", len(name_bytes)) + name_bytes + struct.pack("<I", len(data)) + data
    head += struct.pack("<I", len(assets))
    for asset in assets:
        data = asset.encode("utf-8")
        head += struct.pack("<I", len(data)) + data
    offset = len(head) + side * side * 16
    table = bytearray()
    for stored, raw in blocks:
        table += struct.pack("<QII", offset if stored else 0, len(stored), raw)
        offset += len(stored)
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    with open(temporary, "wb") as out:
        out.write(head)
        out.write(table)
        for stored, _ in blocks:
            out.write(stored)
    temporary.replace(path)
    return path.stat().st_size


def read(path):
    """(header dict, templates [(name, dict)], {(cx, cz): [(layer name, placements, exact)]}),
    version 4 files with exact or quantized layers (the round trip check)."""
    data = Path(path).read_bytes()
    magic, version, extent, cells_x, cells_y, width, depth, count = struct.unpack_from("<QIiiiffI", data, 0)
    if magic != MAGIC or version not in (2, 3, 4):
        raise ValueError(f"{path}: not an object archive")
    at = struct.calcsize("<QIiiiffI")
    templates = []
    for _ in range(count):
        (length,) = struct.unpack_from("<I", data, at); at += 4
        name = data[at:at + length].decode("utf-8"); at += length
        (length,) = struct.unpack_from("<I", data, at); at += 4
        templates.append((name, json.loads(data[at:at + length].decode("utf-8")))); at += length
    (count,) = struct.unpack_from("<I", data, at); at += 4
    assets = []
    for _ in range(count):
        (length,) = struct.unpack_from("<I", data, at); at += 4
        assets.append(data[at:at + length].decode("utf-8")); at += length
    side = 2 * extent + 1
    span_x, span_z = cells_x * width, cells_y * depth
    cells = {}
    for index in range(side * side):
        offset, stored, raw_size = struct.unpack_from("<QII", data, at + index * 16)
        if not stored:
            continue
        raw = zlib.decompress(data[offset:offset + stored])
        assert len(raw) == raw_size
        cx, cz = index % side - extent, index // side - extent
        pos = 0
        (layer_count,) = struct.unpack_from("<H", raw, pos); pos += 2
        layers = []
        for _ in range(layer_count):
            layer, n = struct.unpack_from("<HI", raw, pos); pos += 6
            col = lambda fmt, size: (struct.unpack_from(f"<{n}{fmt}", raw, pos), size * n)
            asset_ids, step = col("H", 2); pos += step
            deltas, step = col("H", 2); pos += step
            zs, step = col("H", 2); pos += step
            ys, step = col("h", 2); pos += step
            nxs, step = col("b", 1); pos += step
            nzs, step = col("b", 1); pos += step
            yaws, step = col("B", 1); pos += step
            scales, step = col("B", 1); pos += step
            flags = 0
            if version >= 3:
                (flags,) = struct.unpack_from("<B", raw, pos); pos += 1
            stretch = [(1.0, 1.0, 1.0)] * n
            if flags & STRETCH:
                axes = [struct.unpack_from(f"<{n}f", raw, pos + a * 4 * n) for a in range(3)]
                pos += 12 * n
                stretch = list(zip(*axes))
            x, positions = 0, []
            for i in range(n):
                x = (x + deltas[i]) & 0xFFFF
                positions.append((x / 65535 * span_x, ys[i] / 16, zs[i] / 65535 * span_z))
            yaw = [y / 256 * 360 - (360 if y / 256 * 360 > 180 else 0) for y in yaws]
            if flags & EXACT:
                axes = [struct.unpack_from(f"<{n}f", raw, pos + a * 4 * n) for a in range(4)]
                pos += 16 * n
                positions = list(zip(axes[0], axes[1], axes[2]))
                yaw = list(axes[3])
            placements = []
            for i in range(n):
                fx, fz = nxs[i] / 127, nzs[i] / 127
                normal = (fx, math.sqrt(max(0.0, 1 - fx * fx - fz * fz)), fz)
                placements.append((assets[asset_ids[i]], positions[i], yaw[i], scales[i] / 40, stretch[i], normal))
            layers.append((templates[layer][0], placements, bool(flags & EXACT)))
        cells[(cx, cz)] = layers
    header = dict(extent=extent, cells_x=cells_x, cells_y=cells_y, cell_width=width, cell_depth=depth)
    return header, templates, cells
