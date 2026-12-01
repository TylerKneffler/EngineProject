"""A small scene for testing the road system on its own (.md/todo.md "Road
system"): every road type and junction kind side by side on a 640 m flat
terrain with a gentle slope (cells -2..2: x and z from -256 to 384 m), each
with a named camera.

Writes
  Engine/Core/Assets/TerrainData/RoadTest/world.heights, world.paint
  Engine/Core/Assets/Scenes/Roads/road_test.scene
The terrain manager, player, sun and overlay come from
Scenes/terrain/material_lineup.scene (retargeted to these archives).

Roads (Road components; lanes as RoadProfile.h writes them):
  Main street   two-way with parking, east-west through the middle
  Avenue        one-way, four lanes, north-south: the crossroads
  T street      two-way, ends on Main street from the south: a T junction
  Boulevard     bike lanes, sidewalks and a median, crossing Main street
  Curve         a curving road widening along its length (endLanes)
  Bend          one street drawn in two pieces meeting at an angle: no junction
  Worn street   Main street's lanes with heavy wear
  Y branch      leaves the Avenue at a sharp angle: an acute junction
  Park path     a plain trail (soil) crossing the Worn street: no junction

Usage: python tools/road_test_scene.py
Captures: GameBackendCapture --scene Engine/Core/Assets/Scenes/Roads/road_test.scene --viewpoint "Crossroads view"
"""

import hashlib
import struct
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path

import numpy as np

import city_streets
import woodland_assets as wa

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TEMPLATE = ASSETS / "Scenes" / "terrain" / "material_lineup.scene"
SCENE = ASSETS / "Scenes" / "Roads" / "road_test.scene"
DATA = ASSETS / "TerrainData" / "RoadTest"
NS = "urn:engine-components"

EXTENT, CELLS, SPACING = 2, 32, 4.0
SPAN = CELLS * SPACING
SIDE = (2 * EXTENT + 1) * CELLS + 1
FIRST = -EXTENT * SPAN
BASE = 2.0                      # m: ground height
SLOPE = 0.04                    # rise per metre north of SLOPE_FROM
SLOPE_FROM = 120.0
SCALE = 256.0
CONCRETE, RIVER_BED, ASPHALT, GRASS, SOIL = range(5)

TWO_WAY = "P2.4 T3.3< T3.3> P2.4"
ROADS = [
    # name, lanes, end lanes, points (x, z), extra Road settings
    ("Main street", TWO_WAY, "", [(-240, 0), (300, 0)], {}),
    ("Avenue", "P2.4 T3> T3> T3> T3> P2.4", "", [(0, -240), (0, 340)], {}),
    ("T street", TWO_WAY, "", [(120, -230), (120, 0)], {}),
    ("Boulevard", "W3 B1.5 T3.3> T3.3> M2 T3.3< T3.3< B1.5 W3", "", [(-150, -230), (-150, 110)], {}),
    ("Curve", "P2.4 T3< T3> P2.4", "P2.4 T4.5< T4.5> P2.4",
     [(-240, 200), (-200, 180), (-150, 190), (-110, 225), (-60, 240), (-10, 235)], {"interpolation": "1"}),
    ("Bend A", "T3.3< T3.3>", "", [(160, 120), (230, 160)], {}),
    ("Bend B", "T3.3< T3.3>", "", [(230, 160), (270, 250)], {}),
    ("Worn street", TWO_WAY, "", [(-240, -180), (100, -180)], {"wear": "0.7"}),
    ("Y branch", "T3.3< T3.3>", "", [(0, 60), (60, 140), (90, 260)], {}),
]
PATHS = [("Park path", [(-110, -225), (-90, -180), (-60, -140)], 1.0, SOIL)]
VIEWS = [
    # name, eye (x, height above ground, z), target (x, height, z)
    ("Overview", (-40, 220, -330), (0, 0, -20)),
    ("Crossroads", (3.5, 1.7, -45), (-1, 0.5, 2)),
    ("Crossroads aerial", (35, 28, -45), (0, 0, 0)),
    ("T junction", (140, 12, -40), (120, 0, 0)),
    ("Boulevard", (-140, 1.7, -60), (-150, 0.5, 0)),
    ("Curve", (-200, 18, 150), (-140, 0, 215)),
    ("Worn street", (-60, 1.7, -175), (40, 0.5, -181)),
    ("Bend", (190, 14, 100), (230, 0, 160)),
    ("Y branch", (-20, 20, 20), (40, 0, 110)),
]


def ground(x, z):
    return BASE + SLOPE * np.maximum(np.asarray(z, dtype=np.float64) - SLOPE_FROM, 0.0)


def cells():
    for cz in range(-EXTENT, EXTENT + 1):
        for cx in range(-EXTENT, EXTENT + 1):
            i, j = (cx + EXTENT) * CELLS, (cz + EXTENT) * CELLS
            yield slice(j, j + CELLS + 1), slice(i, i + CELLS + 1)


def write_archives():
    axis = FIRST + np.arange(SIDE) * SPACING
    gx, gz = np.meshgrid(axis, axis)
    heights = ground(gx, gz)
    DATA.mkdir(parents=True, exist_ok=True)
    quantized = np.clip(np.rint(heights * SCALE), -32768, 32767).astype("<i2")
    signature = int.from_bytes(hashlib.blake2b(quantized.tobytes(), digest_size=8).digest(), "little") | 1
    with open(DATA / "world.heights", "wb") as out:
        out.write(struct.pack("<QIQiiif", 0x31544748524E5254, 3, signature, EXTENT, CELLS, CELLS, SCALE))
        out.write(struct.pack("<ii", EXTENT, 1))
        for rows, cols in cells():
            out.write(quantized[rows, cols].tobytes())
            count = quantized[rows, cols].size
            out.write(bytes((count + 3) // 4))   # layer codes: all 0
    # Paint: grass, a concrete plaza in the north-east, soil along the park path.
    planes = np.zeros((len(city_streets.PAINT_LAYERS),) + heights.shape, dtype=np.float32)
    planes[GRASS] = 1.0
    plaza = (gx > 150) & (gz > 180)
    planes[GRASS][plaza] = 0.0
    planes[CONCRETE][plaza] = 1.0
    quantized = np.clip(np.rint(planes * 255.0), 0, 255).astype(np.uint8)
    lush = np.zeros(heights.shape, dtype=np.uint8)
    side = 2 * EXTENT + 1
    blocks = []
    for rows, cols in cells():
        raw = b"".join(quantized[layer][rows, cols].tobytes() for layer in range(len(planes))) + \
            lush[rows, cols].tobytes()
        blocks.append((zlib.compress(raw, 9), len(raw)))
    with open(DATA / "world.paint", "wb") as out:
        out.write(struct.pack("<QIiiiI", 0x41544E50524E5254, 1, EXTENT, CELLS, CELLS, len(planes)))
        offset = out.tell() + side * side * 16
        for block, raw in blocks:
            out.write(struct.pack("<QII", offset, len(block), raw))
            offset += len(block)
        for block, _ in blocks:
            out.write(block)


def vec(values):
    return " ".join(f"{v:.9g}" for v in values)


def transform(position, rotation=(0, 0, 0)):
    t = ET.Element("transform")
    for tag, value in (("position", position), ("rotation", rotation), ("scale", (1, 1, 1))):
        ET.SubElement(t, f"Transform.{tag}", _arrayEncoding="spaceSeparatedNumbers").text = vec(value)
    return t


def path_item(name, points, component, attributes, interpolation="0"):
    item = ET.Element("item", name=name, enabled="true")
    item.append(transform((0, 0, 0)))
    comps = ET.SubElement(item, "components")
    ET.SubElement(comps, f"{{{NS}}}SplinePath", {
        "SplinePath.interpolation": interpolation, "SplinePath.closed": "false", "SplinePath.tension": "0",
        "SplinePath.arcLengthSamplesPerSegment": "16", "SplinePath.includeDisabledPoints": "false"})
    ET.SubElement(comps, f"{{{NS}}}{component}", attributes)
    children = ET.SubElement(item, "children")
    for k, (x, z) in enumerate(points):
        point = ET.SubElement(children, "item", name=f"Point {k + 1}", enabled="true")
        point.append(transform((x, float(ground(x, z)), z)))
        ET.SubElement(point, "components")
        ET.SubElement(point, "children")
    return item


def road_item(name, lanes, end_lanes, points, extra):
    attributes = {"Road.terrainObjectName": "Road test terrain", "Road.lanes": lanes, "Road.endLanes": end_lanes,
                  "Road.softEdge": "0.6", "Road.strength": "1", "Road.carveDepth": "0.15",
                  "Road.layer": str(ASPHALT),
                  "Road.crossableLayers": str(sum(1 << l for l in (CONCRETE, ASPHALT, GRASS, SOIL))),
                  "Road.sampleSpacing": "1", "Road.simplifyTolerance": "0.03"}
    attributes |= {f"Road.{k}": v for k, v in extra.items() if k != "interpolation"}
    return path_item(name, points, "Road", attributes, extra.get("interpolation", "0"))


def camera_item(name, eye, target):
    """An inactive camera at eye looking at target (heights above the ground):
    a --viewpoint for captures and a view to switch to in the editor."""
    ex, eh, ez = eye
    tx, th, tz = target
    item = ET.Element("item", name=name, enabled="true")
    item.append(transform((ex, float(ground(ex, ez)) + eh, ez)))
    comps = ET.SubElement(item, "components")
    camera = ET.SubElement(comps, f"{{{NS}}}Camera", {
        "Camera.active": "false", "Camera.useTransformRotation": "false", "Camera.fov": "60",
        "Camera.near": "0.06", "Camera.far": "24192", "Camera.orthographic": "false",
        "Camera.orthographicSize": "5"})
    ET.SubElement(camera, "Camera.target", _arrayEncoding="spaceSeparatedNumbers").text =         vec((tx, float(ground(tx, tz)) + th, tz))
    ET.SubElement(camera, "Camera.up", _arrayEncoding="spaceSeparatedNumbers").text = "0 1 0"
    ET.SubElement(item, "children")
    return item


def main():
    write_archives()
    ET.register_namespace("components", NS)
    tree = ET.parse(TEMPLATE)
    objects = tree.getroot().find("objects")
    for item in list(objects):
        name = item.get("name")
        manager = item.find(f"components/{{{NS}}}TerrainManager")
        if manager is not None:
            item.set("name", "Road test terrain")
            manager.set("TerrainManager.heightArchive", "Assets/TerrainData/RoadTest/world.heights")
            manager.set("TerrainManager.paintArchive", "Assets/TerrainData/RoadTest/world.paint")
            manager.set("TerrainManager.cellDataDirectory", "Engine/Core/Assets/TerrainData/RoadTest")
            manager.set("TerrainManager.cacheDirectory", ".local/cache/road_test")
            manager.set("TerrainManager.defaultPaintLayer", str(GRASS))
            manager.set("TerrainManager.farRadius", "4")
            # Curbs along every road (RoadCurbs, phase 3), on the terrain object.
            ET.SubElement(item.find("components"), f"{{{NS}}}RoadCurbs", {
                "RoadCurbs.terrainObjectName": "", "RoadCurbs.cornerRadius": "3", "RoadCurbs.curbWidth": "0.15",
                "RoadCurbs.reveal": "0.02", "RoadCurbs.bury": "0.12", "RoadCurbs.colliders": "true",
                "RoadCurbs.material": "Engine/Core/Assets/City/Manhattan/Materials/blockout_concrete.material"})
            city_streets.set_layers(manager)
            for tag in ("objectLayerNames", "objectLayerSettings", "foliageFiles", "objectFiles",
                        "objectLayerCells", "volumeEdits", "cells", "proceduralRuns", "editedCells"):
                element = manager.find(f"TerrainManager.{tag}")
                if element is not None:
                    for child in list(element):
                        element.remove(child)
            # The cells that stream: every row of the archive.
            runs = manager.find("TerrainManager.proceduralRuns")
            for row in range(-EXTENT, EXTENT + 1):
                ET.SubElement(runs, "item", y=str(row), start=str(-EXTENT), end=str(EXTENT))
        elif name in ("Lineup", "LineupTour", "Lake water"):
            objects.remove(item)
        elif name == "Landscape Explorer":
            item.find("transform/Transform.position").text = vec((10, BASE + 1.8, -30))
            item.find(f"components/{{{NS}}}Camera/Camera.target").text = vec((0, BASE + 1, 0))
    group = ET.SubElement(objects, "item", name="Roads", enabled="true")
    group.append(transform((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    for name, lanes, end_lanes, points, extra in ROADS:
        children.append(road_item(name, lanes, end_lanes, points, extra))
    for name, points, half, layer in PATHS:
        children.append(path_item(name, points, "TerrainTrail", {
            "TerrainTrail.terrainObjectName": "Road test terrain", "TerrainTrail.halfWidth": f"{half:g}",
            "TerrainTrail.edgeHalfWidth": f"{half + 0.4:g}", "TerrainTrail.strength": "1",
            "TerrainTrail.carveDepth": "0.03", "TerrainTrail.layer": str(layer),
            "TerrainTrail.crossableLayers": str(sum(1 << l for l in (CONCRETE, GRASS, SOIL))),
            "TerrainTrail.sampleSpacing": "1", "TerrainTrail.simplifyTolerance": "0.03"}, "1"))
    views = ET.SubElement(objects, "item", name="Views", enabled="true")
    views.append(transform((0, 0, 0)))
    ET.SubElement(views, "components")
    view_children = ET.SubElement(views, "children")
    for name, eye, target in VIEWS:
        view_children.append(camera_item(f"{name} view", eye, target))   # names apart from the roads'
    ET.indent(tree.getroot(), "  ")
    SCENE.parent.mkdir(parents=True, exist_ok=True)
    SCENE.write_text('<?xml version="1.0"?>\n' + ET.tostring(tree.getroot(), encoding="unicode") + "\n",
                     encoding="utf-8", newline="\n")
    print(f"{SCENE.relative_to(ROOT)}: {len(ROADS)} roads, {len(PATHS)} path, {len(VIEWS)} views")


if __name__ == "__main__":
    main()
