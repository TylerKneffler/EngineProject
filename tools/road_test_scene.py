"""A small scene for testing the road system on its own (.md/todo.md "Road
system"): every road type and junction kind side by side on a 1,152 m flat
terrain with a gentle slope (cells -4..4: x and z from -512 to 640 m), each
with a named camera, and a piece of the city's own streets (Times Square,
Broadway and 7th Avenue from 41st to 49th Street) cut out of the city scene,
so city road data can be checked on a machine that cannot run the city.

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
  Seventh, Broadway, Cross street
                Broadway crosses Seventh 18 degrees off, 12 m north of Cross
                street: three stations a few metres apart, one junction (Times
                Square); every road end not on another road is a capped dead end
  Park path     a plain trail (soil) crossing the Worn street: no junction
  Kit row       a street with sample buildings from the facade kits (building_kit.py),
                one per kit and variant, on its north side; on its south side
                copies of one prefab, then the Assembled row (BuildingAssembly)
  City ...      the city scene's Roads inside CITY_BOX, clipped to it and moved
                to CITY_AT (their lanes, end lanes and wear as in the city);
                skipped when the city scene is missing

Usage: python tools/road_test_scene.py [--force-buildings]
  (Kit row's building prefabs edited by hand are kept unless --force-buildings)
Captures: GameBackendCapture --scene Engine/Core/Assets/Scenes/Roads/road_test.scene --viewpoint "Crossroads view"
"""

import hashlib
import json
import math
import struct
import sys
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path

import numpy as np

import building_kit
import city_streets
import woodland_assets as wa

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TEMPLATE = ASSETS / "Scenes" / "terrain" / "material_lineup.scene"
SCENE = ASSETS / "Scenes" / "Roads" / "road_test.scene"
DATA = ASSETS / "TerrainData" / "RoadTest"
NS = "urn:engine-components"

EXTENT, CELLS, SPACING = 4, 32, 4.0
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
    # Parking stalls on the right (south) from 20 to 140 m (RoadKit parking).
    ("Worn street", TWO_WAY, "", [(-240, -180), (100, -180)], {"wear": "0.7", "parking": [(20, 140, 1, 6.1)]}),
    ("Y branch", "T3.3< T3.3>", "", [(0, 60), (60, 140), (90, 260)], {}),
    ("Seventh", "P2.4 T3> T3> T3> T3> P2.4", "", [(260, -235), (260, -30)], {}),
    ("Broadway", "P2.4 T3> T3> T3> P2.4", "", [(260 - 0.3249 * 117, -235), (260 + 0.3249 * 88, -30)], {}),
    # Stalls on both sides the whole way (none inside its junctions).
    ("Cross street", TWO_WAY, "", [(165, -130), (370, -130)], {"parking": [(0, -1, 0, 6.1)]}),
    ("Kit row", TWO_WAY, "", [(395, -380), (635, -380)], {}),
]
# Sample buildings on Kit row's north side, west to east: kit folder, frontage,
# depth, floors (the ground floor counted; a row house's base is one), ground
# bays (None: the kit's), seed. Fronts face the street (south).
KIT_ROW_FRONT = -380 + 5.7 + 3.3      # z of the facades: the road's half-width and a 3.3 m sidewalk
KIT_ROW_START = 420.0
KIT_ROW = [
    ("BrickTenement", 7.6, 22.0, 5, None, 1),
    ("BrickTenement", 9.5, 22.0, 6, "ground.window", 2),
    ("Brownstone", 6.3, 15.0, 4, None, 3),
    ("Brownstone", 6.3, 15.0, 4, None, 4),
    ("Brownstone", 6.3, 15.0, 5, None, 5),
    ("CastIronLoft", 12.0, 30.0, 6, None, 6),
    ("CastIronLoft", 9.0, 30.0, 7, "ground.shop", 7),
]
# The south side: one tenement prefab placed again and again (facing north);
# its BuildingKit picks windows, shopfronts, cornice and colour by placement,
# so the copies differ without another prefab.
KIT_ROW_SOUTH_FRONT = -380 - 5.7 - 3.3
KIT_ROW_SOUTH = ("BrickTenement", 7.6, 22.0, 5, None, 1)
KIT_ROW_SOUTH_COUNT = 6
# Glass towers at the row's east end (north side, facing the street; .md/buildings_notes.md
# "Towers: references"): kit folder, x of the west end, frontage, depth, floors, podium
# floors, setback, plaza (metres the front stands back from the sidewalk).
KIT_ROW_TOWERS = [
    ("GlassTowerModernist", 488.0, 36.0, 24.0, 32, 0, 0.0, 10.0),      # a Seagram-like slab on its plaza
    ("GlassTowerContemporary", 532.0, 42.0, 40.0, 46, 6, 6.0, 0.0),   # podium and setback tower
    ("GlassResidential", 584.0, 24.0, 24.0, 36, 0, 0.0, 0.0),
]
# Assembled row: Kit row's south side east of the prefab copies, buildings made by
# the engine's assembler (BuildingAssembly: kit, size, floors, seed, options and bay
# overrides as component settings, drawn instanced). Facing north (the street).
# Kit folder, x of the west end, frontage, depth, floors, seed, settings.
ASSEMBLED_ROW = [
    ("BrickTenement", 472.0, 7.6, 22.0, 5, 11, {"extra": "Scaffolding", "choices": {"floor.window": 1}}),
    # Bay overlays: a sign board and awnings over the shopfronts.
    ("BrickTenement", 479.6, 9.5, 22.0, 6, 12, {"bayOverlays": [(0, 0, 0, "Sign board"), (0, 1, 0, "Awning"),
                                                               (0, 3, 0, "Awning"), (0, 4, 0, "Awning")]}),
    ("Brownstone", 489.1, 6.3, 15.0, 4, 13, {}),
    ("Brownstone", 495.4, 6.3, 15.0, 5, 14, {"choices": {"crown.cornice": 1}, "extra": "Wall lamps"}),
    # A loft with two bricked-up windows (bay overrides).
    ("CastIronLoft", 501.7, 12.0, 30.0, 6, 15, {"overrides": [(0, 1, 2, "floor_blind"), (0, 1, 3, "floor_blind")]}),
    ("GlassTowerModernist", 518.0, 30.0, 24.0, 32, 16, {"extra": "Antenna"}),
    ("GlassTowerContemporary", 552.0, 42.0, 40.0, 46, 17, {"podiumFloors": 6, "setback": 6.0}),
    ("GlassResidential", 600.0, 24.0, 24.0, 36, 18, {}),
]
# City excerpt: city scene x0, z0, x1, z1 (Times Square: Broadway and 7th
# Avenue, 41st to 49th Street), laid with its x0, z0 corner at CITY_AT (flat
# ground west of the cases above).
CITY_SCENE = ASSETS / "Scenes" / "City" / "manhattan_blockout.scene"
CITY_BOX = (130.0, -3200.0, 360.0, -2600.0)
CITY_AT = (-505.0, -500.0)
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
    ("Parking street", (185, 1.7, -127.5), (235, 0.3, -133)),
    ("Parking aerial", (205, 22, -150), (215, 0, -130)),
    ("Bend", (190, 14, 100), (230, 0, 160)),
    ("Y branch", (-20, 20, 20), (40, 0, 110)),
    ("Shallow crossing", (300, 30, -175), (255, 0, -125)),
    ("Dead end", (265, 12, -10), (260, 0, -35)),
    ("City street", (-347, 1.7, -420), (-342, 0.5, -200)),
    ("City aerial", (-300, 30, -250), (-370, 0, -165)),
    ("City buildings aerial", (-200, 220, -560), (-390, 20, -230)),
    ("Outline street", (630, 28, -428), (585, 5, -455)),
    ("Outline street south", (636, 22, -500), (585, 8, -455)),
    ("Outline L inside", (543, 2.2, -451), (548, 2.5, -443)),
    ("Outline L upstairs", (543, 5.6, -451), (550, 5.2, -441)),
    ("Outline L through windows", (546, 6, -434), (546, 5.6, -445)),
    ("Outline tower lobby", (559, 2.2, -480), (575, 2.5, -495)),
    ("Outline tower offices", (567, 8.7, -487.7), (590, 8.3, -487.7)),
    ("Outline tower office", (562, 8.7, -484), (557.5, 7.9, -479.5)),
    ("Outline L apartment", (551.2, 5.4, -443.1), (548.3, 4.2, -445.4)),
    ("Outline L corridor", (551.0, 5.3, -441.0), (546.5, 4.5, -443.5)),
    ("Outline wedge offices", (580.5, 6.2, -442), (586, 5.6, -452)),
    ("Outline courtyard", (616, 30, -446), (616, 4, -456)),
    ("Outline wedge tip", (566, 4, -475), (579, 8, -463)),
    ("Outline U", (565, 30, -470), (565, 6, -446)),
    ("Outline tower", (636, 45, -512), (576, 40, -493)),
    ("Kit row street", (447, 1.7, -389), (458, 7, -371)),
    ("Kit row aerial", (470, 30, -430), (472, 6, -365)),
    ("Kit row south", (468, 1.7, -372), (448, 7, -389)),
    ("Towers street", (497, 1.7, -388), (530, 50, -355)),
    ("Towers aerial", (430, 110, -500), (545, 70, -350)),
    ("Assembled row street", (474, 1.7, -372), (500, 9, -392)),
    ("Assembled row aerial", (500, 70, -300), (560, 20, -420)),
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
    # Kit row's sidewalks and lots: concrete (the road paints over it).
    plaza |= (gx > 393) & (gx < 637) & (gz > -394) & (gz < -340)
    # (The City excerpt's sidewalks come from its roads: Road.sidewalkLayer.)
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


def clip_polyline(points, box):
    """Pieces of a polyline inside an axis-aligned box (Liang-Barsky per segment)."""
    x0, z0, x1, z1 = box
    pieces, current = [], []
    for (ax, az), (bx, bz) in zip(points, points[1:]):
        dx, dz = bx - ax, bz - az
        low, high = 0.0, 1.0
        for p, q in ((-dx, ax - x0), (dx, x1 - ax), (-dz, az - z0), (dz, z1 - az)):
            if p == 0:
                if q < 0:
                    low, high = 1.0, 0.0
            else:
                t = q / p
                if p < 0:
                    low = max(low, t)
                else:
                    high = min(high, t)
        if low > high:
            if len(current) >= 2:
                pieces.append(current)
            current = []
            continue
        start = (ax + dx * low, az + dz * low)
        end = (ax + dx * high, az + dz * high)
        if current and (abs(current[-1][0] - start[0]) > 1e-6 or abs(current[-1][1] - start[1]) > 1e-6):
            if len(current) >= 2:
                pieces.append(current)
            current = []
        if not current:
            current.append(start)
        current.append(end)
        if high < 1.0:
            if len(current) >= 2:
                pieces.append(current)
            current = []
    if len(current) >= 2:
        pieces.append(current)
    return [piece for piece in pieces if sum(((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2) ** 0.5
                                             for a, b in zip(piece, piece[1:])) > 2.0]


def city_roads():
    """(name, lanes, end lanes, points, extra) for the city scene's Roads in CITY_BOX."""
    if not CITY_SCENE.exists():
        print(f"{CITY_SCENE.relative_to(ROOT)} missing: no city excerpt")
        return []
    roads = []
    for item in ET.parse(CITY_SCENE).getroot().iter("item"):
        road = item.find(f"components/{{{NS}}}Road")
        children = item.find("children")
        if road is None or children is None:
            continue
        points = []
        for child in children:
            position = child.find("transform/Transform.position")
            if child.get("name", "").startswith("Point") and position is not None:
                x, _, z = map(float, position.text.split())
                points.append((x, z))
        extra = {k: road.get(f"Road.{k}") for k in ("wear", "curbs", "sidewalkLayer") if road.get(f"Road.{k}")}
        # Its street furniture as the city gives it (city_road_kits.py): rows and junction rules
        # (distances along it do not survive the clip, so no sections or single items).
        kit = item.find(f"components/{{{NS}}}RoadKit")
        if kit is not None:
            extra["kit"] = (kit.get("RoadKit.junctions", ""),
                            [dict(row.attrib) for row in kit.findall("RoadKit.rows/item")])
        for k, piece in enumerate(clip_polyline(points, CITY_BOX)):
            moved = [(round(x - CITY_BOX[0] + CITY_AT[0], 3), round(z - CITY_BOX[1] + CITY_AT[1], 3))
                     for x, z in piece]
            name = f"City {item.get('name')}" + (f" {k + 1}" if k else "")
            roads.append((name, road.get("Road.lanes", ""), road.get("Road.endLanes", ""), moved, extra))
    return roads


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
    attributes |= {f"Road.{k}": v for k, v in extra.items() if k not in ("interpolation", "parking")}
    item = path_item(name, points, "Road", attributes, extra.get("interpolation", "0"))
    if extra.get("parking"):
        # Parking stalls marked on its P lanes: (from, to (-1: the end), side, stall length).
        kit = ET.SubElement(item.find("components"), f"{{{NS}}}RoadKit",
                            {"RoadKit.kit": "Assets/Roads/Kit/road_kit.json"})
        stretches = ET.SubElement(kit, "RoadKit.parking")
        for start, end, side, stall in extra["parking"]:
            ET.SubElement(stretches, "item", {"from": f"{start:g}", "to": f"{end:g}", "side": str(side),
                                              "stall": f"{stall:g}"})
    return item


def mesh_item(name, mesh, material, position, yaw, scale):
    item = ET.Element("item", name=name, enabled="true")
    item.append(transform(position, (0, yaw, 0)))
    item.find("transform/Transform.scale").text = vec(scale)
    comps = ET.SubElement(item, "components")
    ET.SubElement(comps, f"{{{NS}}}Mesh", {"Mesh.file": mesh, "Mesh.useLightProbes": "false"})
    ET.SubElement(comps, f"{{{NS}}}Material", {"Material.materialAsset": material})
    ET.SubElement(item, "children")
    return item


# Outline buildings (todo.md "Buildings: pieces, outlines and hollow shells", step 2):
# BuildingAssembly objects given outlines (tiers) instead of width and depth, the
# engine assembling walls, corners, crowns and roofs on any flat-faced outline.
# South of the Assembled row, fronts facing north. Outlines in the building frame
# (x along the front, the building toward -z), walked so each edge's outward
# normal is (-dz, dx); edge kinds: S street, R rear, P party.
S, R, P = 0, 1, 2
OUTLINE_STREET = [
    # name, kit folder, front's west end (x, z), floors, seed, interior (0 shell, 1 floors, 2 floors and
    # core, 3 modular: furnished from the kit's floor kits), tiers: (from floor, outline, edges, courts)
    ("L tenement", "BrickTenement", (540.0, -440.0), 4, 21, 3,
     [(0, [(0, 0), (12, 0), (12, -6), (6, -6), (6, -14), (0, -14)], [S, S, R, R, R, S], [])]),
    ("U brownstone", "Brownstone", (556.0, -440.0), 4, 22, 1,
     [(0, [(0, 0), (18, 0), (18, -16), (12, -16), (12, -6), (6, -6), (6, -16), (0, -16)], [S], [])]),
    ("Wedge loft", "CastIronLoft", (578.0, -440.0), 6, 23, 3,
     [(0, [(0, 0), (20, 0), (0, -30)], [S, S, S], [])]),
    ("Courtyard tenement", "BrickTenement", (604.0, -440.0), 6, 24, 0,
     [(0, [(0, 0), (24, 0), (24, -24), (0, -24)], [S, P, R, S], [[(8, -8), (16, -8), (16, -16), (8, -16)]])]),
    ("Setback tower", "GlassTowerModernist", (556.0, -478.0), 30, 25, 3,
     [(0, [(0, 0), (40, 0), (40, -30), (0, -30)], [S], []),
      (8, [(5, -5), (35, -5), (35, -25), (20, -25), (20, -15), (5, -15)], [], [])]),
]


def outline_street_items():
    group = ET.Element("item", name="Outline street", enabled="true")
    group.append(transform((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")

    for name, folder, (x, z), floors, seed, interior, tiers in OUTLINE_STREET:
        item = ET.SubElement(children, "item", name=name, enabled="true")
        item.append(transform((x, float(ground(x, z)), z)))
        comps = ET.SubElement(item, "components")
        component = ET.SubElement(comps, f"{{{NS}}}BuildingAssembly", {
            "BuildingAssembly.kit": f"Assets/Buildings/Kits/{folder}/kit.json",
            "BuildingAssembly.floors": str(floors), "BuildingAssembly.seed": str(seed),
            "BuildingAssembly.interior": str(interior)})
        write_tiers(component, tiers)
        ET.SubElement(item, "children")
    return group


def write_tiers(component, tiers):
    """BuildingAssembly tiers: (from floor, outline, edge kinds, courts), points (x, z) in the building frame."""
    def numbers(parent, tag, values):
        element = ET.SubElement(parent, tag, _arrayEncoding="spaceSeparatedNumbers")
        element.text = " ".join(f"{v:g}" for v in values)
    laid = ET.SubElement(component, "BuildingAssembly.tiers")
    for start, outline, edges, courts in tiers:
        tier = ET.SubElement(laid, "item", {"from": str(start)})
        numbers(tier, "outline", [c for point in outline for c in point])
        if edges:
            numbers(tier, "edges", edges)
        if courts:
            holder = ET.SubElement(tier, "courts")
            for court in courts:
                numbers(ET.SubElement(holder, "item"), "outline", [c for point in court for c in point])


def kit_row_items(force=False):
    """Kit row's buildings: each a prefab (building_kit.write_building_prefab, kept
    when edited by hand) placed at its front's left end, turned to face the street."""
    kits, props = building_kit.write_kits()
    group = ET.Element("item", name="Kit row buildings", enabled="true")
    group.append(transform((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    x = KIT_ROW_START
    for index, (folder, width, depth, floors, ground_role, seed) in enumerate(KIT_ROW):
        kit = kits[folder]
        # Facing south (yaw pi): the building's +x runs west, so its origin is the east end.
        origin = (x + width, float(ground(x, KIT_ROW_FRONT)), KIT_ROW_FRONT)
        name = f"{folder}_{round(width / kit['bay'])}bays_{floors}floors" + (
            f"_{ground_role.split('.')[1]}" if ground_role else "") + f"_s{seed}"
        prefab, status = building_kit.write_building_prefab(folder, name, kit, props, width, depth, floors,
                                                            seed, ground_role, force)
        if status == "kept":
            print(f"kept {prefab}: edited by hand (--force rewrites it)")
        building = ET.SubElement(children, "item", prefab=prefab, enabled="true")
        building.append(transform(origin, (0, math.pi, 0)))
        x += width
    # Glass towers.
    for folder, west, width, depth, floors, podium, setback, plaza in KIT_ROW_TOWERS:
        kit = kits[folder]
        name = f"{folder}_{floors}floors" + (f"_podium{podium}" if podium else "")
        prefab, status = building_kit.write_tower_prefab(folder, name, kit, props, width, depth, floors, podium,
                                                         setback, force)
        if status == "kept":
            print(f"kept {prefab}: edited by hand (--force-buildings rewrites it)")
        building = ET.SubElement(children, "item", prefab=prefab, enabled="true")
        building.append(transform((west + width, float(ground(west, KIT_ROW_FRONT)), KIT_ROW_FRONT + plaza),
                                  (0, math.pi, 0)))
    # South side: copies of one prefab, each its own version (BuildingKit by placement).
    folder, width, depth, floors, ground_role, seed = KIT_ROW_SOUTH
    kit = kits[folder]
    name = f"{folder}_{round(width / kit['bay'])}bays_{floors}floors_s{seed}"
    prefab, _ = building_kit.write_building_prefab(folder, name, kit, props, width, depth, floors, seed,
                                                   ground_role, force)
    for k in range(KIT_ROW_SOUTH_COUNT):
        x = KIT_ROW_START + k * width
        building = ET.SubElement(children, "item", prefab=prefab, enabled="true")
        building.append(transform((x, float(ground(x, KIT_ROW_SOUTH_FRONT)), KIT_ROW_SOUTH_FRONT)))
    return group


# The City excerpt's assembled buildings, streamed with the terrain's cells as the city's are
# (TerrainManager.buildingArchive), and the boxes they replace, drawn only beyond the loaded
# cells and kept for their colliders (TerrainManager.objectArchive, layer "Assembled buildings").
EXCERPT_BUILDINGS = "Assets/TerrainData/RoadTest/city_excerpt.buildings"
EXCERPT_OBJECTS = "Assets/TerrainData/RoadTest/city_excerpt.objects"
STAND_IN_LAYER = "Assembled buildings"


def stand_in_template(buildings_template):
    """The city's Buildings layer as the stand-in boxes' layer: drawn by the far blocks only."""
    template = dict(buildings_template)
    template["layerName"] = STAND_IN_LAYER
    template["drawNear"] = False
    return template


def city_building_items():
    """The City excerpt's buildings (city_assembly.py): the records' buildings in
    CITY_BOX on their real footprints, facing their streets, assembled by the engine
    from the excerpt's building archive as the terrain's cells load; the ones that
    stay boxes as the city's blockout boxes; the special towers as their own meshes.
    Moved as the excerpt's roads are, standing on this scene's ground."""
    import shapely
    import building_archive
    import city_assembly
    import terrain_object_archive as toa
    group = ET.Element("item", name="City excerpt buildings", enabled="true")
    group.append(transform((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    if not CITY_SCENE.exists():
        return group
    built, boxes, specials, stand_ins = city_assembly.buildings(shapely.box(*CITY_BOX))

    def moved(x, z):
        return x - CITY_BOX[0] + CITY_AT[0], z - CITY_BOX[1] + CITY_AT[1]

    def base(x, z):
        return float(ground(x, z)) - 0.3   # the boxes' sink: no gap where the ground slopes
    cells = {}
    for b in built:
        x, z = moved(*b["origin"])
        cell, _ = building_archive.cell_of(*building_archive.footprint_centre(b, x, z), SPAN, SPAN, EXTENT)
        lx, lz = x - cell[0] * SPAN, z - cell[1] * SPAN
        cells.setdefault(cell, []).append({
            "name": f"Building {b['bin']}", "position": [round(lx, 3), round(base(x, z), 3), round(lz, 3)],
            "yaw": b["yaw"], "building": building_archive.assembly_fields(b)})
    size = building_archive.write(ASSETS / EXCERPT_BUILDINGS.removeprefix("Assets/"), EXTENT, CELLS, CELLS,
                                  SPACING, SPACING, cells)
    filed = sum(len(records) for records in cells.values())
    assert filed == len(built), (filed, len(built))
    print(f"{EXCERPT_BUILDINGS}: {filed} buildings in {len(cells)} cells, {size} bytes")
    stand_in_cells = {}
    for prefab, (x, _, z), yaw, scale in stand_ins:
        x, z = moved(x, z)
        cell, (lx, lz) = building_archive.cell_of(x, z, SPAN, SPAN, EXTENT)
        stand_in_cells.setdefault(cell, []).append((prefab, (lx, base(x, z), lz), yaw, 1.0, tuple(scale)))
    _, templates, _ = toa.read(city_assembly.legacy.ARCHIVE)
    template = stand_in_template(dict(templates)["Buildings"])
    size = toa.write(ASSETS / EXCERPT_OBJECTS.removeprefix("Assets/"), EXTENT, CELLS, CELLS, SPACING, SPACING,
                     [(STAND_IN_LAYER, template)],
                     {cell: [(STAND_IN_LAYER, placements, True)] for cell, placements in stand_in_cells.items()})
    print(f"{EXCERPT_OBJECTS}: {len(stand_ins)} stand-in boxes, {size} bytes")
    for prefab, (x, _, z), yaw, scale in boxes:
        x, z = moved(x, z)
        item = ET.SubElement(children, "item", prefab=prefab, enabled="true")
        item.append(transform((x, base(x, z), z), (0, math.radians(yaw), 0)))
        item.find("transform/Transform.scale").text = vec(scale)
    # The special towers (their own meshes), copied from the city scene.
    import copy
    names = set(specials)
    for item in ET.parse(CITY_SCENE).getroot().iter("item"):
        if item.get("name") not in names:
            continue
        tower = copy.deepcopy(item)
        position = tower.find("transform/Transform.position")
        x, _, z = map(float, position.text.split())
        x, z = moved(x, z)
        position.text = vec((x, base(x, z), z))
        children.append(tower)
    print(f"City excerpt buildings: {len(built)} assembled (streamed), {len(boxes)} boxes, "
          f"{len(specials)} special towers")
    return group


def assembled_row_items():
    """Assembled row: an object per building with a BuildingAssembly component (its
    settings only; the engine lays out and draws the modules)."""
    group = ET.Element("item", name="Assembled row", enabled="true")
    group.append(transform((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    for folder, west, width, depth, floors, seed, extra in ASSEMBLED_ROW:
        item = ET.SubElement(children, "item", name=f"Assembled {folder} {seed}", enabled="true")
        # The front faces north: the building's frame unturned, its left end at the west.
        item.append(transform((west, float(ground(west, KIT_ROW_SOUTH_FRONT)), KIT_ROW_SOUTH_FRONT)))
        comps = ET.SubElement(item, "components")
        attributes = {"BuildingAssembly.kit": f"Assets/Buildings/Kits/{folder}/kit.json",
                      "BuildingAssembly.width": f"{width:g}", "BuildingAssembly.depth": f"{depth:g}",
                      "BuildingAssembly.floors": str(floors), "BuildingAssembly.seed": str(seed),
                      "BuildingAssembly.podiumFloors": str(extra.get("podiumFloors", 0)),
                      "BuildingAssembly.setback": f"{extra.get('setback', 0.0):g}"}
        for key in ("groundRole", "extra"):
            if key in extra:
                attributes[f"BuildingAssembly.{key}"] = extra[key]
        component = ET.SubElement(comps, f"{{{NS}}}BuildingAssembly", attributes)
        if extra.get("choices"):
            choices = ET.SubElement(component, "BuildingAssembly.choices")
            for role, option in extra["choices"].items():
                ET.SubElement(choices, "item", role=role, option=str(option))
        if extra.get("bayOverlays"):
            laid = ET.SubElement(component, "BuildingAssembly.bayOverlays")
            for face, column, floor, overlay in extra["bayOverlays"]:
                ET.SubElement(laid, "item", face=str(face), column=str(column), floor=str(floor), name=overlay)
        if extra.get("overrides"):
            overrides = ET.SubElement(component, "BuildingAssembly.overrides")
            for face, column, floor, module in extra["overrides"]:
                ET.SubElement(overrides, "item", face=str(face), column=str(column), floor=str(floor),
                              module=f"Assets/Buildings/Kits/{folder}/Modules/{module}.mesh")
        ET.SubElement(item, "children")
    return group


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
            manager.set("TerrainManager.objectArchive", EXCERPT_OBJECTS if CITY_SCENE.exists() else "")
            manager.set("TerrainManager.buildingArchive", EXCERPT_BUILDINGS if CITY_SCENE.exists() else "")
            # Far blocks beyond the loaded cells, as in the city: the stand-in boxes of the
            # excerpt's buildings in cells not loaded.
            manager.set("TerrainManager.farObjectRadius", str(EXTENT if CITY_SCENE.exists() else 0))
            manager.set("TerrainManager.cacheDirectory", ".local/cache/road_test")
            manager.set("TerrainManager.defaultPaintLayer", str(GRASS))
            manager.set("TerrainManager.farRadius", "4")
            # Curbs along every road (RoadCurbs, phase 3), on the terrain object.
            ET.SubElement(item.find("components"), f"{{{NS}}}RoadCurbs", {
                "RoadCurbs.terrainObjectName": "", "RoadCurbs.cornerRadius": "3", "RoadCurbs.curbWidth": "0.15",
                "RoadCurbs.reveal": "0.02", "RoadCurbs.bury": "0.12", "RoadCurbs.colliders": "true",
                "RoadCurbs.material": "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material"})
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
    city = city_roads()
    if city:
        city_group = ET.SubElement(children, "item", name="City excerpt", enabled="true")
        city_group.append(transform((0, 0, 0)))
        ET.SubElement(city_group, "components")
        city_children = ET.SubElement(city_group, "children")
        for name, lanes, end_lanes, points, extra in city:
            kit_settings = extra.pop("kit", None)
            item = road_item(name, lanes, end_lanes, points, extra)
            # Its street furniture as in the city (RoadKit rows and junction rules).
            if kit_settings:
                junctions, row_list = kit_settings
                attributes = {"RoadKit.kit": "Assets/Roads/Kit/road_kit.json"}
                if junctions:
                    attributes["RoadKit.junctions"] = junctions
                kit = ET.SubElement(item.find("components"), f"{{{NS}}}RoadKit", attributes)
                rows = ET.SubElement(kit, "RoadKit.rows")
                for row in row_list:
                    ET.SubElement(rows, "item", row)
            city_children.append(item)
    for name, points, half, layer in PATHS:
        children.append(path_item(name, points, "TerrainTrail", {
            "TerrainTrail.terrainObjectName": "Road test terrain", "TerrainTrail.halfWidth": f"{half:g}",
            "TerrainTrail.edgeHalfWidth": f"{half + 0.4:g}", "TerrainTrail.strength": "1",
            "TerrainTrail.carveDepth": "0.03", "TerrainTrail.layer": str(layer),
            "TerrainTrail.crossableLayers": str(sum(1 << l for l in (CONCRETE, GRASS, SOIL))),
            "TerrainTrail.sampleSpacing": "1", "TerrainTrail.simplifyTolerance": "0.03"}, "1"))
    objects.append(kit_row_items(force="--force-buildings" in sys.argv))
    objects.append(assembled_row_items())
    objects.append(city_building_items())
    objects.append(outline_street_items())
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
    print(f"{SCENE.relative_to(ROOT)}: {len(ROADS)} roads, {len(city)} city roads, {len(PATHS)} path, "
          f"{len(VIEWS)} views")


if __name__ == "__main__":
    main()
