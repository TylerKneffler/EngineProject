"""Writes and reads BuildingArchive files (the assembled buildings a TerrainManager streams
per cell, `TerrainManager.buildingArchive`), as
Engine/Core/Components/Buildings/BuildingArchive.cpp does, version 1.

Layout (see BuildingArchive.h):
  u64 "BLDGARCH", u32 version, i32 extent, i32 cellsX, i32 cellsY, f32 cellWidth, f32 cellDepth,
  (2 extent + 1)^2 cell entries (rows along +z from (-extent, -extent)): u64 offset, u32 stored, u32 raw,
  the cell blocks: zlib of compact JSON, a list of records
  {"name", "position": [x, y, z] (cell-local), "yaw" (radians), "building": {...}}.
"building" holds BuildingAssembly's serialized fields ("kit", "floors", "seed", "groundRole",
"groundFloorKit", "floorKit", "interior", "tiers": [{"from", "outline": [x, z, ...], "edges",
"courts": [{"outline"}]}], ...).
"""

import json
import math
import struct
import zlib
from pathlib import Path

MAGIC = 0x4843524147444C42   # "BLDGARCH"
VERSION = 1


def assembly_fields(building):
    """A city_assembly.buildings dict as BuildingAssembly fields."""
    def flat(ring):
        return [round(float(c), 3) for point in ring for c in point]
    fields = {"kit": building["kit"], "floors": int(building["floors"]), "seed": int(building["seed"])}
    for key in ("groundRole", "groundFloorKit", "floorKit"):
        if building.get(key):
            fields[key] = building[key]
    # Missing: the facade kit's default (kit.json "interior"); 0 is a building set to the shell.
    if building.get("interior") is not None:
        fields["interior"] = int(building["interior"])
    tiers = []
    for start, outline, edges, courts in building["tiers"]:
        tier = {"from": int(start), "outline": flat(outline)}
        if edges:
            tier["edges"] = [int(e) for e in edges]
        if courts:
            tier["courts"] = [{"outline": flat(court)} for court in courts]
        tiers.append(tier)
    fields["tiers"] = tiers
    return fields


def cell_of(x, z, span_x, span_z, extent=None):
    """The cell holding a point (clamped into the archive's cells when extent is given), and the
    point in that cell's frame."""
    cx, cz = math.floor(x / span_x), math.floor(z / span_z)
    if extent is not None:
        cx, cz = min(max(cx, -extent), extent), min(max(cz, -extent), extent)
    return (cx, cz), (x - cx * span_x, z - cz * span_z)


def footprint_centre(building, x, z):
    """A city_assembly building's footprint centre (its first tier's outline, mean of the
    points), with its origin moved to (x, z): the point that files it in a cell, so it loads
    with the cell under most of it rather than the one under its first corner."""
    outline = building["tiers"][0][1]
    lx = sum(p[0] for p in outline) / len(outline)
    lz = sum(p[1] for p in outline) / len(outline)
    # Building frame -> city frame: +x along e = (cos yaw, -sin yaw), +z along (sin yaw, cos yaw).
    yaw = building["yaw"]
    return (x + lx * math.cos(yaw) + lz * math.sin(yaw), z - lx * math.sin(yaw) + lz * math.cos(yaw))


def write(path, extent, cells_x, cells_y, cell_width, cell_depth, cells):
    """cells: {(cx, cz): [record dicts]} with cell-local positions. Returns the file size."""
    side = 2 * extent + 1
    outside = [cell for cell in cells if max(abs(cell[0]), abs(cell[1])) > extent]
    if outside:
        raise ValueError(f"buildings in cells outside the archive's extent {extent}: {sorted(outside)[:5]}")
    blocks = []
    for cz in range(-extent, extent + 1):
        for cx in range(-extent, extent + 1):
            records = cells.get((cx, cz))
            if not records:
                blocks.append((b"", 0))
                continue
            raw = json.dumps(records, separators=(",", ":")).encode("utf-8")
            blocks.append((zlib.compress(raw, 9), len(raw)))
    head = struct.pack("<QIiiiff", MAGIC, VERSION, extent, cells_x, cells_y, cell_width, cell_depth)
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
    """(header dict, {(cx, cz): [records]})."""
    data = Path(path).read_bytes()
    magic, version, extent, cells_x, cells_y, cell_width, cell_depth = struct.unpack_from("<QIiiiff", data, 0)
    if magic != MAGIC or version != VERSION:
        raise ValueError(f"{path}: not a building archive (version {VERSION})")
    at = struct.calcsize("<QIiiiff")
    side = 2 * extent + 1
    cells = {}
    for i in range(side * side):
        offset, stored, raw = struct.unpack_from("<QII", data, at + i * 16)
        if stored:
            text = zlib.decompress(data[offset:offset + stored])
            assert len(text) == raw
            cells[(i % side - extent, i // side - extent)] = json.loads(text)
    header = {"extent": extent, "cells_x": cells_x, "cells_y": cells_y,
              "cell_width": cell_width, "cell_depth": cell_depth}
    return header, cells
