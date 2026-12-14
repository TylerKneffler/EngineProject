"""A small scene for how assembled buildings meet sloping ground (.md/buildings_notes.md "Seated
buildings"): Scenes/Apocalypse/building_ground_test.scene.

The apocalypse test scene's sun, player and terrain manager (tools/apocalypse_test_scene.py; run
it first) on a hillside of its own (Assets/Apocalypse/Terrain/GroundTest: the ground rises away
from the street, steeper and with more cross fall towards the east end of each row), with the
same row of buildings twice:

  Seated   the new rule: each building sunk to the lowest ground along its outline, no concrete
           base course (BuildingAssembly.baseCourse off); the terrain is cut along the outline at
           its own height (stampGround, groundFollow) and dug out SEAT under the ground floor
           inside it (groundDepth)
  Raised   the old rule (tools/apocalypse_ground_rule.py): raised onto the highest ground inside
           its footprint, on the base course down to the lowest ground round it, entrance steps
           and a level pad at the street

Views: "<row> <building> front" (downhill, from the street), "<row> <building> side" (along the
slope), "<row> <building> rear" (uphill), "<row> overview".

Usage: python tools/apocalypse_ground_test_scene.py
"""

import hashlib
import math
import struct
import sys
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_ground_rule as ground_rule   # noqa: E402
import apocalypse_test_scene as ats   # noqa: E402
import city_streets   # noqa: E402
import road_test_scene as rt   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SCENE = ats.SCENE.parent / "building_ground_test.scene"
DATA = ats.ASSETS / "Apocalypse" / "Terrain" / "GroundTest"
DATA_REF = "Assets/Apocalypse/Terrain/GroundTest"
NS = rt.NS
KITS = "Assets/Apocalypse/Kits/{}/kit.json"

Z = 20.0              # the buildings' fronts (facing +z, downhill, towards the street)
ROWS = {"Seated": -110.0, "Raised": 70.0}   # row name -> x of its first building
GAP = 5.0
SEAT = ground_rule.SEAT          # m: the ground dug out under the ground floor of a seated building
BAND = ground_rule.GROUND_BAND   # m: a seated building's stitch band (the ground keeps its height)
# The old rule's constants (tools/apocalypse_ground_rule.py).
CLEARANCE, BURIED, PLINTH_DEPTH, MAX_STEPS, OUTSIDE = 0.02, 0.3, 1.5, 3.0, 1.0

# name, kit, width, depth, floors, seed
BUILDINGS = [
    ("Tenement", "BrickTenement", 9.5, 22.0, 5, 21),
    ("Brownstone", "Brownstone", 6.3, 15.0, 4, 24),
    ("Cast iron", "CastIronLoft", 15.0, 30.0, 6, 25),
    ("Glass", "GlassResidential", 22.0, 20.0, 8, 26),
    ("Tenement steep", "BrickTenement", 9.5, 22.0, 5, 27),
]
ROW_LENGTH = sum(b[2] for b in BUILDINGS) + GAP * (len(BUILDINGS) - 1)


def ground(x, z):
    """The hillside: rising away from the street (-z) behind the row's fronts, by RISE at the
    row's west end to 3 x RISE at its east end, with a cross fall along the row as well."""
    x = np.asarray(x, dtype=np.float64)
    z = np.asarray(z, dtype=np.float64)
    u = np.zeros_like(x)
    for x0 in ROWS.values():
        inside = (x >= x0 - 20.0) & (x <= x0 + ROW_LENGTH + 20.0)
        u = np.where(inside, np.clip((x - x0) / ROW_LENGTH, 0.0, 1.0), u)
    rise = 3.0 + 6.0 * u                                   # m from the street to the hill
    up = ats.smootherstep(Z + 6.0, Z - 34.0, z)
    height = ats.BASE + rise * up + 2.5 * u * (1.0 - 0.5 * up)
    return height if np.ndim(height) else float(height)


def write_archives():
    axis = ats.FIRST + np.arange(ats.SIDE) * ats.SPACING
    gx, gz = np.meshgrid(axis, axis)
    heights = ground(gx, gz)
    DATA.mkdir(parents=True, exist_ok=True)
    quantized = np.clip(np.rint(heights * ats.SCALE), -32768, 32767).astype("<i2")
    signature = int.from_bytes(hashlib.blake2b(quantized.tobytes(), digest_size=8).digest(), "little") | 1
    cells = ats.CELLS
    extent = ats.EXTENT

    def blocks():
        for cz in range(-extent, extent + 1):
            for cx in range(-extent, extent + 1):
                i, j = (cx + extent) * cells, (cz + extent) * cells
                yield slice(j, j + cells + 1), slice(i, i + cells + 1)

    with open(DATA / "world.heights", "wb") as out:
        out.write(struct.pack("<QIQiiif", 0x31544748524E5254, 3, signature, extent, cells, cells, ats.SCALE))
        out.write(struct.pack("<ii", extent, 1))
        for rows, cols in blocks():
            out.write(quantized[rows, cols].tobytes())
            out.write(bytes((quantized[rows, cols].size + 3) // 4))
    planes = np.zeros((len(city_streets.PAINT_LAYERS),) + heights.shape, dtype=np.float32)
    planes[rt.GRASS] = 1.0
    weights = np.clip(np.rint(planes * 255.0), 0, 255).astype(np.uint8)
    lush = np.full(heights.shape, 120, dtype=np.uint8)
    packed = []
    for rows, cols in blocks():
        raw = b"".join(weights[layer][rows, cols].tobytes() for layer in range(len(planes))) + lush[rows, cols].tobytes()
        packed.append((zlib.compress(raw, 9), len(raw)))
    side = 2 * extent + 1
    with open(DATA / "world.paint", "wb") as out:
        out.write(struct.pack("<QIiiiI", 0x41544E50524E5254, 1, extent, cells, cells, len(planes)))
        offset = out.tell() + side * side * 16
        for block, raw in packed:
            out.write(struct.pack("<QII", offset, len(block), raw))
            offset += len(block)
        for block, _ in packed:
            out.write(block)


def outline_points(x, width, depth, out=0.0, step=0.5):
    """Points along the footprint's outline (fronts at Z, facing +z), `out` metres outside it."""
    x0, x1, z0, z1 = x - out, x + width + out, Z - depth - out, Z + out
    xs, zs = [], []
    for a, b in (((x0, z1), (x1, z1)), ((x1, z1), (x1, z0)), ((x1, z0), (x0, z0)), ((x0, z0), (x0, z1))):
        n = max(int(math.hypot(b[0] - a[0], b[1] - a[1]) / step), 1)
        for k in range(n):
            t = k / n
            xs.append(a[0] + (b[0] - a[0]) * t)
            zs.append(a[1] + (b[1] - a[1]) * t)
    return np.array(xs), np.array(zs)


def seated(x, width, depth):
    """The new rule: the ground floor at the lowest ground along the outline."""
    y = float(ground(*outline_points(x, width, depth)).min())
    attributes = {"BuildingAssembly.baseCourse": "false", "BuildingAssembly.stampGround": "true",
                  "BuildingAssembly.groundFollow": "true", "BuildingAssembly.groundBand": f"{BAND:g}",
                  "BuildingAssembly.groundDepth": f"{SEAT:g}"}
    # The ground against the walls (plain wall where it covers a bay; the building frame's z runs
    # out of the front, the front at Z).
    line = ground_rule.ground_line({"width": width, "depth": depth}, lambda bx, bz: (x + bx, Z + bz), ground, y)
    return y, attributes, line


def raised(x, width, depth):
    """The old rule (apocalypse_ground_rule.ground_settings)."""
    gx, gz = np.meshgrid(np.arange(x, x + width + 1e-6, 1.0), np.arange(Z - depth, Z + 1e-6, 1.0))
    y = float(ground(gx, gz).max()) + CLEARANCE
    low = float(min(ground(*outline_points(x, width, depth)).min(), ground(*outline_points(x, width, depth, OUTSIDE)).min()))
    attributes = {}
    foundation = round(y - low + BURIED, 2)
    if foundation > PLINTH_DEPTH:
        attributes["BuildingAssembly.foundation"] = f"{foundation:g}"
    drop = round(y - float(ground(np.linspace(x + 0.5, x + width - 0.5, 9), np.full(9, Z + OUTSIDE)).min()), 2)
    if 0.05 < drop <= MAX_STEPS:
        attributes["BuildingAssembly.entranceDrop"] = f"{drop:g}"
    if drop <= MAX_STEPS:
        attributes["BuildingAssembly.stampGround"] = "true"
    return y, attributes, None


def building_item(name, kit, width, depth, floors, seed, x, y, extra, line=None):
    item = ET.Element("item", name=name, enabled="true")
    item.append(rt.transform((x, y, Z)))
    comps = ET.SubElement(item, "components")
    attributes = {"BuildingAssembly.kit": KITS.format(kit), "BuildingAssembly.width": f"{width:g}",
                  "BuildingAssembly.depth": f"{depth:g}", "BuildingAssembly.floors": str(floors),
                  "BuildingAssembly.seed": str(seed), "BuildingAssembly.interior": "3"}
    attributes.update(extra)
    component = ET.SubElement(comps, f"{{{NS}}}BuildingAssembly", attributes)
    if line:
        # A number list, as the scene file writes one (x z height triples).
        listed = ET.SubElement(component, "BuildingAssembly.groundLine", _arrayEncoding="spaceSeparatedNumbers")
        listed.text = " ".join(f"{value:g}" for value in line)
    ET.SubElement(item, "children")
    return item


def views(label, x, y, width, depth):
    middle = x + width / 2
    eye = 1.7
    front = float(ground(middle - 6.0, Z + 12.0))
    out = GAP / 2                                          # in the gap to the next building
    side = float(ground(x + width + out, Z + 4.0))
    rear = float(ground(middle + 5.0, Z - depth - 9.0))
    return [
        (f"{label} front", (middle - 6.0, front + eye, Z + 12.0), (middle, y + 1.0, Z)),
        (f"{label} side", (x + width + out, side + eye, Z + 4.0), (x + width, y + 0.5, Z - depth * 0.7)),
        (f"{label} rear", (middle + 5.0, rear + eye, Z - depth - 9.0), (middle, y + 1.0, Z - depth)),
    ]


def main():
    write_archives()
    ET.register_namespace("components", NS)
    tree = ET.parse(ats.SCENE)
    root = tree.getroot()
    objects = root.find("objects")
    keep = {"Landscape Explorer", "Performance overlay", "Late afternoon sun", ats.TERRAIN}
    for item in list(objects):
        if item.get("name") not in keep:
            objects.remove(item)
    terrain = next(item for item in objects if item.get("name") == ats.TERRAIN)
    manager = terrain.find(f"components/{{{NS}}}TerrainManager")
    manager.set("TerrainManager.cellDataDirectory", "Engine/Core/" + DATA_REF)
    manager.set("TerrainManager.heightArchive", DATA_REF + "/world.heights")
    manager.set("TerrainManager.paintArchive", DATA_REF + "/world.paint")
    camera_list = []
    count = 0
    for row, x0 in ROWS.items():
        group = ET.SubElement(objects, "item", name=f"{row} buildings", enabled="true")
        group.append(rt.transform((0.0, 0.0, 0.0)))
        ET.SubElement(group, "components")
        children = ET.SubElement(group, "children")
        rule = seated if row == "Seated" else raised
        x = x0
        for name, kit, width, depth, floors, seed in BUILDINGS:
            y, extra, line = rule(x, width, depth)
            children.append(building_item(f"{row} {name}", kit, width, depth, floors, seed, x, y, extra, line))
            camera_list += views(f"{row} {name}", x, y, width, depth)
            covered = f"  ground up to {max(line[2::3]):.1f} m over the floor" if line else ""
            print(f"{row:7} {name:15} y {y:6.2f}  " + "  ".join(f"{k.split('.')[1]}={v}" for k, v in extra.items()) + covered)
            x += width + GAP
            count += 1
        middle = x0 + ROW_LENGTH / 2
        camera_list.append((f"{row} overview", (middle - 25.0, ats.BASE + 22.0, Z + 45.0), (middle, ats.BASE + 6.0, Z - 10.0)))
    view_group = ET.SubElement(objects, "item", name="Views", enabled="true")
    view_group.append(rt.transform((0.0, 0.0, 0.0)))
    ET.SubElement(view_group, "components")
    view_children = ET.SubElement(view_group, "children")
    for name, eye, target in camera_list:
        view_children.append(rt.camera_item(f"{name} view", eye, target))
    explorer = next(item for item in objects if item.get("name") == "Landscape Explorer")
    start = ROWS["Seated"] + 10.0
    explorer.find("transform/Transform.position").text = rt.vec((start, float(ground(start, Z + 14.0)) + 1.8, Z + 14.0))
    explorer.find(f"components/{{{NS}}}Camera/Camera.target").text = rt.vec((start, ats.BASE + 3.0, Z))
    ET.indent(root, "  ")
    SCENE.write_text('<?xml version="1.0"?>\n' + ET.tostring(root, encoding="unicode") + "\n",
                     encoding="utf-8", newline="\n")
    print(f"{SCENE.relative_to(ROOT)}: {count} buildings, {len(camera_list)} views; terrain {DATA.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
