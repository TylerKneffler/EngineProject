"""Builds a terrain material lineup scene: one long strip per paint layer, so
every material's near-to-far transition (loaded cells -> distant tiles, the
distant paint, macro colour and lighting) can be checked side by side.

Writes
  Engine/Core/Assets/TerrainData/MaterialLineup/world.heights  height archive (v3)
  Engine/Core/Assets/TerrainData/MaterialLineup/world.paint    paint archive (v1)
  Engine/Core/Assets/Scenes/terrain/material_lineup.scene

The map is flat at 1.3 m, 49 x 49 cells of 128 m (6.3 km), meadow grass
around. Seven strips 48 m wide run along +z from z = -300 m to 3 km, side by
side along x (128 m apart): sand, gravel, grass, forest soil, rock (painted,
flat), snow, and a steep strip of 45 degree ridges (the steep layer and the
loaded cells' scanned rock). The scene is landscape_demo.scene (lighting,
layers, grass fields and terrain settings carried over) pointed at these
archives, without baked trees, trails or path cameras. The explorer and the
"Lineup" viewpoint stand 30 m up at z = -260 m looking down the strips, so
each strip crosses from the loaded cells (~400 m) to the distant tiles in one
frame. Past them, at z = 1.45-1.55 km, a band of 64 m tiles, each half one
paint layer and half another, so every pair of layers meets:

  build/RelWithDebInfo/GameBackendCapture.exe --backend dx12 \
    --scene Engine/Core/Assets/Scenes/terrain/material_lineup.scene \
    --width 1920 --height 1080 --warmup 400 --frames 30 --viewpoint Lineup --out .local/lineup

A flight round the LineupTour loop (about 6 km):

  python .local/routes/fly.py --scene Engine/Core/Assets/Scenes/terrain/material_lineup.scene     --route LineupTour --speed 25 --km 6

Usage: python tools/build_material_lineup.py
Re-running replaces the files. Requires numpy.
"""

import hashlib
import struct
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
DATA = ASSETS / "TerrainData" / "MaterialLineup"
SOURCE_SCENE = ASSETS / "Scenes" / "terrain" / "landscape_demo.scene"
SCENE = ASSETS / "Scenes" / "terrain" / "material_lineup.scene"
NAMESPACE = "urn:engine-components"

EXTENT = 24            # half extent in cells
CELLS = 32             # quads per cell edge
SPACING = 4.0          # metres per quad
SCALE = 16.0           # stored height units per metre
COARSE = 4
WATER_LEVEL = -40.0
HEIGHT_MAGIC = 0x31544748524E5254           # TRNRHGT1
PAINT_MAGIC = int.from_bytes(b"TRNRPNTA", "little")

# Paint layers (landscape_demo's TerrainManager terrainLayers order).
SAND, GRAVEL, GRASS, SOIL, ROCK, SNOW = range(6)
LAYER_COUNT = 6
# Strips: (name, layer, steep ridges).
STRIPS = [("sand", SAND, False), ("gravel", GRAVEL, False), ("grass", GRASS, False),
          ("forest soil", SOIL, False), ("rock (painted)", ROCK, False), ("snow", SNOW, False),
          ("rock (steep ridges)", ROCK, True)]
STRIP_WIDTH = 48.0
STRIP_PITCH = 48.0   # edge to edge: neighbours blend over 4 m
STRIP_Z = (-300.0, 1400.0)
# Pair band past the strips: one 64 m tile per pair of paint layers, half
# one layer and half the other, so every pair meets once.
PAIR_Z = (1450.0, 1550.0)
PAIR_WIDTH = 64.0
PAIRS = [(a, b) for a in range(6) for b in range(a + 1, 6)]
LAYER_NAMES = ["sand", "gravel", "grass", "forest soil", "rock", "snow"]
RIDGE_PERIOD = 24.0    # metres between ridge crests (45 degree faces)
# Ground height: off the volume's 2 m sample planes (a surface exactly on
# them meshes to nothing, and the water showed through).
BASE_HEIGHT = 1.3
EYE = (0.0, 30.0, -260.0)
TARGET = (0.0, 5.0, 600.0)


def strip_centres():
    first = -STRIP_PITCH * (len(STRIPS) - 1) / 2
    return [first + i * STRIP_PITCH for i in range(len(STRIPS))]


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def strip_masks(x, z):
    """Per strip: 1 inside it, falling to 0 over 4 m at its edges."""
    inside_z = smoothstep(STRIP_Z[0] - 4, STRIP_Z[0], z) * (1 - smoothstep(STRIP_Z[1], STRIP_Z[1] + 4, z))
    masks = []
    for centre in strip_centres():
        across = np.abs(x - centre)
        masks.append((1 - smoothstep(STRIP_WIDTH / 2, STRIP_WIDTH / 2 + 4, across)) * inside_z)
    return masks


def heights(x, z):
    h = np.full_like(x, BASE_HEIGHT)
    for (name, layer, steep), mask in zip(STRIPS, strip_masks(x, z)):
        if steep:
            # Triangle wave across z: 45 degree faces toward and away from the eye.
            phase = np.mod(z, RIDGE_PERIOD) / RIDGE_PERIOD
            ridge = (0.5 - np.abs(phase - 0.5)) * RIDGE_PERIOD
            h += ridge * mask
    return h


def rock_class(height, spacing):
    gz, gx = np.gradient(height, spacing)
    slope = 1.0 - 1.0 / np.sqrt(1.0 + gx * gx + gz * gz)
    cls = np.zeros(height.shape, np.uint8)
    cls[slope > 0.13] = 1
    cls[slope > 0.19] = 2
    cls[slope > 0.26] = 3
    cls[height < WATER_LEVEL + 1.0] = 0
    return cls


def pack_codes(codes):
    flat = codes.reshape(-1)
    padded = np.zeros((flat.size + 3) // 4 * 4, np.uint8)
    padded[:flat.size] = flat
    quads = padded.reshape(-1, 4)
    return (quads[:, 0] | (quads[:, 1] << 2) | (quads[:, 2] << 4) | (quads[:, 3] << 6)).astype(np.uint8).tobytes()


def grid():
    side = (2 * EXTENT + 1) * CELLS + 1
    origin = -EXTENT * CELLS * SPACING
    coords = origin + np.arange(side) * SPACING
    x, z = np.meshgrid(coords, coords)   # rows along +z
    return x, z


def write_heights(x, z):
    h = heights(x, z)
    q = np.clip(np.rint(h * SCALE), -32768, 32767).astype(np.int64)
    codes = rock_class(q / SCALE, SPACING)
    blocks = []
    for cz in range(-EXTENT, EXTENT + 1):
        for cx in range(-EXTENT, EXTENT + 1):
            r0 = (cz + EXTENT) * CELLS
            c0 = (cx + EXTENT) * CELLS
            block = q[r0:r0 + CELLS + 1, c0:c0 + CELLS + 1]
            code = codes[r0:r0 + CELLS + 1, c0:c0 + CELLS + 1]
            blocks.append(block.astype("<i2").tobytes() + pack_codes(code))
    body = b"".join(blocks)
    signature = int.from_bytes(hashlib.blake2b(body, digest_size=8).digest(), "little") or 1
    with open(DATA / "world.heights", "wb") as file:
        file.write(struct.pack("<QIQiiifii", HEIGHT_MAGIC, 3, signature, EXTENT, CELLS, CELLS, SCALE,
                               EXTENT, COARSE))
        file.write(body)
    return h


def write_paint(x, z):
    weights = np.zeros((LAYER_COUNT,) + x.shape)
    covered = np.zeros(x.shape)
    for (name, layer, steep), mask in zip(STRIPS, strip_masks(x, z)):
        weights[layer] += mask
        covered += mask
    # The pair band: each tile half one layer, half the other.
    in_band = smoothstep(PAIR_Z[0] - 4, PAIR_Z[0], z) * (1 - smoothstep(PAIR_Z[1], PAIR_Z[1] + 4, z))
    first = -PAIR_WIDTH * len(PAIRS) / 2
    for k, (a, b) in enumerate(PAIRS):
        x0 = first + k * PAIR_WIDTH
        mid = x0 + PAIR_WIDTH / 2
        tile = smoothstep(x0 - 2, x0 + 2, x) * (1 - smoothstep(x0 + PAIR_WIDTH - 2, x0 + PAIR_WIDTH + 2, x)) * in_band
        left = 1 - smoothstep(mid - 2, mid + 2, x)
        weights[a] += tile * left
        weights[b] += tile * (1 - left)
        covered += tile
    weights[GRASS] += np.clip(1 - covered, 0, 1)   # meadow around the strips
    total = np.maximum(weights.sum(axis=0), 1e-6)
    weights /= total
    side = 2 * EXTENT + 1
    vertices = (CELLS + 1) * (CELLS + 1)
    raw_size = vertices * (LAYER_COUNT + 1)
    header = struct.pack("<QIiiiI", PAINT_MAGIC, 1, EXTENT, CELLS, CELLS, LAYER_COUNT)
    table_size = side * side * 16
    offset = len(header) + table_size
    entries, blocks = [], []
    for cz in range(-EXTENT, EXTENT + 1):
        for cx in range(-EXTENT, EXTENT + 1):
            r0 = (cz + EXTENT) * CELLS
            c0 = (cx + EXTENT) * CELLS
            planes = [np.rint(weights[layer, r0:r0 + CELLS + 1, c0:c0 + CELLS + 1] * 255).astype(np.uint8)
                      for layer in range(LAYER_COUNT)]
            planes.append(np.zeros((CELLS + 1, CELLS + 1), np.uint8))   # lushness
            raw = b"".join(p.tobytes() for p in planes)
            assert len(raw) == raw_size
            stored = zlib.compress(raw, 6)
            entries.append(struct.pack("<QII", offset, len(stored), raw_size))
            blocks.append(stored)
            offset += len(stored)
    with open(DATA / "world.paint", "wb") as file:
        file.write(header)
        file.write(b"".join(entries))
        file.write(b"".join(blocks))


def numbers(values):
    return " ".join(f"{v:g}" for v in values)


def write_scene():
    ET.register_namespace("components", NAMESPACE)
    tree = ET.parse(SOURCE_SCENE)
    root = tree.getroot()
    c = "{%s}" % NAMESPACE
    objects = root.find("objects")
    # No path cameras (they take over the game camera), no trails (the
    # demo's tracks), no route splines.
    for item in list(objects):
        name = item.get("name", "")
        if name.startswith("Path camera") or name in ("Trails", "FlightTourLow", "FlightTour",
                                                      "ForestTrailWalk", "MeadowTrailWalk"):
            objects.remove(item)
    # Viewpoints of the demo do not apply; one for the lineup.
    for item in list(objects):
        camera = item.find("components/" + c + "Camera")
        if camera is not None and item.get("name") not in ("Landscape Explorer",):
            objects.remove(item)
    explorer = next(item for item in objects if item.get("name") == "Landscape Explorer")
    explorer.find("transform/Transform.position").text = numbers(EYE)
    explorer.find("components/" + c + "Camera/Camera.target").text = numbers(TARGET)
    # The game camera (the demo's was a path camera's).
    explorer.find("components/" + c + "Camera").set("Camera.active", "true")
    viewpoint = ET.Element("item", {"name": "Lineup", "enabled": "true", "static": "true"})
    transform = ET.SubElement(viewpoint, "transform")
    for tag, values in (("Transform.position", EYE), ("Transform.rotation", (0, 0, 0)),
                        ("Transform.scale", (1, 1, 1))):
        ET.SubElement(transform, tag, {"_arrayEncoding": "spaceSeparatedNumbers"}).text = numbers(values)
    components = ET.SubElement(viewpoint, "components")
    camera = ET.SubElement(components, c + "Camera", {
        "Camera.active": "false", "Camera.useTransformRotation": "false", "Camera.fov": "67",
        "Camera.near": "0.06", "Camera.far": "24192", "Camera.orthographic": "false",
        "Camera.orthographicSize": "5"})
    ET.SubElement(camera, "Camera.target", {"_arrayEncoding": "spaceSeparatedNumbers"}).text = numbers(TARGET)
    ET.SubElement(camera, "Camera.up", {"_arrayEncoding": "spaceSeparatedNumbers"}).text = "0 1 0"
    ET.SubElement(viewpoint, "children", {"_arrayEncoding": "spaceSeparatedNumbers"})
    objects.insert(1, viewpoint)

    # LineupTour: a loop for flights (.local/routes/fly.py --scene ... --route
    # LineupTour): out over the strips at 25 m, a wide turn, back at 45 m on
    # the far side, so every strip passes from the loaded cells to the
    # distant tiles and back while the camera moves.
    tour = ET.Element("item", {"name": "LineupTour", "enabled": "true", "static": "true"})
    transform = ET.SubElement(tour, "transform")
    for tag, values in (("Transform.position", (0, 0, 0)), ("Transform.rotation", (0, 0, 0)),
                        ("Transform.scale", (1, 1, 1))):
        ET.SubElement(transform, tag, {"_arrayEncoding": "spaceSeparatedNumbers"}).text = numbers(values)
    tour_components = ET.SubElement(tour, "components")
    ET.SubElement(tour_components, c + "SplinePath", {
        "SplinePath.interpolation": "1", "SplinePath.closed": "true", "SplinePath.tension": "0",
        "SplinePath.arcLengthSamplesPerSegment": "16", "SplinePath.includeDisabledPoints": "false"})
    children = ET.SubElement(tour, "children")
    points = [(-60.0, 25.0, z) for z in range(-260, 2401, 100)]
    points += [(-60 + 260 * (1 - np.cos(a)) / 2, 25 + 20 * (1 - np.cos(a)) / 2, 2400 + 260 * np.sin(a))
               for a in np.linspace(0.3, np.pi - 0.3, 6)]
    points += [(200.0, 45.0, z) for z in range(2400, -261, -100)]
    points += [(200 - 260 * (1 - np.cos(a)) / 2, 45 - 20 * (1 - np.cos(a)) / 2, -260 - 200 * np.sin(a))
               for a in np.linspace(0.3, np.pi - 0.3, 6)]
    for i, point in enumerate(points):
        item = ET.SubElement(children, "item", {"name": f"Point {i + 1}", "enabled": "true"})
        point_transform = ET.SubElement(item, "transform")
        for tag, values in (("Transform.position", point), ("Transform.rotation", (0, 0, 0)),
                            ("Transform.scale", (1, 1, 1))):
            ET.SubElement(point_transform, tag, {"_arrayEncoding": "spaceSeparatedNumbers"}).text = numbers(values)
        ET.SubElement(item, "components", {"_arrayEncoding": "spaceSeparatedNumbers"})
        ET.SubElement(item, "children", {"_arrayEncoding": "spaceSeparatedNumbers"})
    objects.insert(2, tour)

    landscape = next(item for item in objects if item.get("name") == "Landscape")
    manager = landscape.find("components/" + c + "TerrainManager")
    for key, value in {
            "heightArchive": "Assets/TerrainData/MaterialLineup/world.heights",
            "paintArchive": "Assets/TerrainData/MaterialLineup/world.paint",
            "objectArchive": "",
            "cellDataDirectory": "Engine/Core/Assets/TerrainData/MaterialLineup",
            "cacheDirectory": ".local/cache/material_lineup",
            "runtimeBakeDirectory": "", "requireRuntimeBake": "false",
            "farRadius": str(min(EXTENT, 32)), "farObjectRadius": "0"}.items():
        manager.set("TerrainManager." + key, value)
    # Cell data of the demo map: none here.
    for tag in ("TerrainManager.foliageFiles", "TerrainManager.objectFiles", "TerrainManager.objectLayerCells",
                "TerrainManager.volumeEdits", "TerrainManager.cells", "TerrainManager.editedCells"):
        element = manager.find(tag)
        if element is not None:
            for child in list(element):
                element.remove(child)
            element.text = None
    runs = manager.find("TerrainManager.proceduralRuns")
    for child in list(runs):
        runs.remove(child)
    for y in range(-EXTENT, EXTENT + 1):
        ET.SubElement(runs, "item", {"y": str(y), "start": str(-EXTENT), "end": str(EXTENT)})

    ET.indent(root, space="  ")
    strips = ", ".join(f"{name} at x {centre:+.0f}" for (name, _, _), centre in zip(STRIPS, strip_centres()))
    first = -PAIR_WIDTH * len(PAIRS) / 2
    strips += (f"; pair band z {PAIR_Z[0]:.0f}-{PAIR_Z[1]:.0f}: " + ", ".join(
        f"{LAYER_NAMES[a]}|{LAYER_NAMES[b]} at x {first + k * PAIR_WIDTH:+.0f}" for k, (a, b) in enumerate(PAIRS)))
    header = ("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!--\n"
              "  Terrain material lineup: one strip per paint layer from the loaded cells\n"
              f"  out to the distant tiles ({strips}).\n"
              "  Generated by tools/build_material_lineup.py; re-running replaces this file.\n-->\n")
    SCENE.write_text(header + ET.tostring(root, encoding="unicode") + "\n", encoding="utf-8")


def main():
    DATA.mkdir(parents=True, exist_ok=True)
    x, z = grid()
    write_heights(x, z)
    write_paint(x, z)
    write_scene()
    for (name, _, steep), centre in zip(STRIPS, strip_centres()):
        print(f"{name:20s} x {centre:+6.0f} m{'  (45 degree ridges)' if steep else ''}")
    first = -PAIR_WIDTH * len(PAIRS) / 2
    print(f"pair band z {PAIR_Z[0]:.0f}-{PAIR_Z[1]:.0f} m:")
    for k, (a, b) in enumerate(PAIRS):
        print(f"  x {first + k * PAIR_WIDTH:+6.0f}..{first + (k + 1) * PAIR_WIDTH:+6.0f}: "
              f"{LAYER_NAMES[a]} | {LAYER_NAMES[b]}")
    print(f"wrote {SCENE.relative_to(ROOT)} and {DATA.relative_to(ROOT)}/world.heights, world.paint")


if __name__ == "__main__":
    main()
