"""A small scene for looking at the abandoned-city content on its own before it goes into
the city (.md/todo.md "Later: the setting"): a 384 m flat terrain (cells -1..1: x and z
from -128 to 256 m), one worn street with sidewalks and curbs, and

  Prop lineup   every prefab of Assets/Apocalypse/Props (tools/apocalypse_props.py) on a
                concrete pad north of the street, a row per size class, largest first,
                and behind them every vehicle (tools/apocalypse_vehicle_models.py)
  Vignette      a blocked stretch of the street dressed by hand with those props
  Views         a named camera per row and for the vignette ("<name> view"), and one
                90 m off to check the far detail levels

under the abandoned city's atmosphere (ENVIRONMENT: dust haze, heavier cloud, muted
grading), which the city scene's setting pass will share.

Writes
  Engine/Core/Assets/Apocalypse/Terrain/Test/world.heights, world.paint
  Engine/Core/Assets/Scenes/Apocalypse/apocalypse_test.scene
The terrain manager, player, sun and overlay come from Scenes/terrain/material_lineup.scene.

Usage: python tools/apocalypse_test_scene.py
Captures: GameBackendCapture --scene Engine/Core/Assets/Scenes/Apocalypse/apocalypse_test.scene --viewpoint "Vignette street view"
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

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_props   # noqa: E402
import apocalypse_road_kit   # noqa: E402
import apocalypse_vehicle_models   # noqa: E402
import city_streets   # noqa: E402
import road_test_scene as rt   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
SCENE = ASSETS / "Scenes" / "Apocalypse" / "apocalypse_test.scene"
DATA = ASSETS / "Apocalypse" / "Terrain" / "Test"
NS = rt.NS
TERRAIN = "Apocalypse test terrain"
EXTENT, CELLS, SPACING, SCALE, BASE = 1, 32, 4.0, 256.0, 2.0
SPAN = CELLS * SPACING
SIDE = (2 * EXTENT + 1) * CELLS + 1
FIRST = -EXTENT * SPAN
PROPS = "Assets/Apocalypse/Props/Prefabs/"
VEHICLES = "Assets/Apocalypse/Vehicles/Prefabs/"

STREET_Z = 40.0
STREET = ("Dead street", "W3 P2.4 T3.3< T3.3> P2.4 W3", [(-110, STREET_Z), (240, STREET_Z)], {"wear": "0.8", "sidewalkLayer": str(rt.CONCRETE)})
# A second street, dressed by the setting's road kit alone (tools/apocalypse_road_kit.py):
# the rows every city road gets. An avenue (four lanes one way) crosses it.
KIT_STREET_Z = -60.0
KIT_ROADS = [
    ("Kit street", "W3 P2.4 T3.3< T3.3> P2.4 W3", [(-110, KIT_STREET_Z), (240, KIT_STREET_Z)]),
    ("Kit avenue", "W4 P2.4 T3> T3> T3> T3> P2.4 W4", [(150, -124), (150, 10)]),
]
PAD = (0.0, 54.0, 130.0, 112.0)   # the lineup's concrete pad: x0, z0, x1, z1
# The lineup's rows: size class, z, spacing between neighbours' boxes.
ROWS = [(("large", "barrier"), 62.0, 2.0), (("medium",), 74.0, 1.2), (("small",), 84.0, 0.9)]

VEHICLE_ROW = 100.0   # z of the vehicles' row

# The setting's atmosphere: scene settings changed from the template's. Dust haze that
# closes a street canyon within about a kilometre, light shafts, warm grey inscatter, more cloud, muted colour.
ENVIRONMENT = {
    "settings": {"gradingSaturation": "0.78", "gradingContrast": "1.05", "bloomIntensity": "0.06"},
    "atmosphereFog": {"density": "0.003", "heightFalloff": "0.0022", "sunGlowStrength": "0.6", "lightShafts": "true",
                      "lightShaftStrength": "1.2"},
    "inscatterColor": "0.74 0.66 0.5",
    "volumetricClouds": {"coverage": "0.8", "density": "0.04"},
    # aerialPerspective off: the atmosphere's own haze replaces the height fog while it is
    # on, and the dust haze and its light shafts are the fog's.
    "physicalSky": {"rayleighScale": "0.55", "mieScale": "14", "mieScaleHeight": "2200", "aerialPerspective": "false"},
    "gradingShadowTint": "0.94 1.0 1.0",
    "gradingHighlightTint": "1.08 1.0 0.88",
}

# The vignette: prefab, x, z, yaw (degrees), height above the ground.
VIGNETTE = [
    # A barrier line across the roadway, one knocked aside.
    ("RoadBarrier_A", 70.0, 34.6, 90, 0), ("RoadBarrier_B", 70.2, 36.4, 90, 0), ("RoadBarrier_A", 70.0, 38.2, 90, 0),
    ("RoadBarrier_A", 70.1, 40.0, 90, 0), ("RoadBarrier_B", 70.0, 41.8, 90, 0), ("RoadBarrier_A", 71.6, 44.3, 62, 0),
    # Abandoned at the curb.
    ("CoveredCar", 82.0, 33.0, 92, 0), ("Tyre_Old", 79.2, 34.9, 20, 0), ("WheelRim_Rusted", 79.9, 35.4, 0, 0),
    # A checkpoint's leftovers.
    ("Barrel_Rusted", 68.6, 35.2, 10, 0), ("Barrel_Dented", 68.4, 36.2, 140, 0), ("Barrel_Rusted", 68.7, 44.9, 75, 0),
    ("Crate_Military", 67.2, 37.6, 12, 0), ("Crate_Military", 67.25, 37.62, -6, 0.27), ("Crate_Wood", 67.0, 38.7, 80, 0),
    ("Jerrycan", 66.6, 36.4, 30, 0), ("Jerrycan", 66.3, 36.6, -50, 0), ("PropaneTank", 68.9, 43.9, 0, 0),
    ("CementBag", 66.9, 41.5, 15, 0), ("CementBag", 66.95, 41.55, 100, 0.18), ("HandTruck", 65.8, 42.6, 200, 0),
    # The sidewalk: rubbish and things left behind.
    ("TrashCan_Rusted", 74.0, 30.2, 0, 0), ("TrashBag", 74.8, 30.0, 40, 0), ("TrashBag", 75.3, 30.5, 190, 0),
    ("TrashBag", 74.9, 30.9, 300, 0), ("CardboardBox", 76.0, 30.1, 25, 0), ("Can_Rusted", 75.8, 31.2, 0, 0),
    ("Hydrant_Aged", 78.0, 31.1, 0, 0), ("UtilityBox_B", 86.0, 29.0, 180, 0), ("UtilityBox_A", 87.2, 29.0, 180, 0),
    ("Sofa_Dumped", 90.5, 29.4, 170, 0), ("Television_Old", 92.2, 29.6, 150, 0), ("PlasticChair", 93.2, 30.3, 220, 0),
    ("Wheelchair", 62.0, 50.2, 110, 0), ("BedFrame_Old", 95.5, 50.6, 85, 0), ("ManholeCover", 77.0, 41.6, 0, 0),
]

# Vehicles in the vignette: prefab, x, z, yaw (degrees; 90 heads east along the street).
VIGNETTE_VEHICLES = [
    ("Taxi_CrownVic", 58.0, 38.2, 78), ("Taxi_CrownVic", 51.5, 41.9, 276), ("Sedan_Rusty", 45.0, 38.4, 90),
    ("Wreck_Burnt_A", 76.5, 38.6, 300), ("SUV_Dusty", 96.0, 46.6, 270), ("Van_92", 104.0, 33.3, 90),
    ("Hatch_95", 38.0, 46.7, 270), ("Bus_Town", 122.0, 41.9, 262), ("Wreck_Burnt_B", 30.0, 37.6, 110),
    ("Wreck_Sedan_Red", 88.5, 41.0, 20), ("Pickup_Survivor", 110.0, 44.0, 250), ("Wreck_Sedan_Modern", 24.0, 43.5, 285),
    ("Truck_Box_95", 134.0, 37.0, 95),
]

VIEWS = [
    # name, eye (x, height above ground, z), target (x, height, z)
    ("Lineup overview", (15, 9, 52), (15, 0, 72)),
    ("Lineup large", (10.5, 1.7, 54.5), (10.5, 0.5, 62)),
    ("Lineup medium", (14.5, 1.6, 67.5), (14.5, 0.3, 74)),
    ("Lineup medium close", (9.5, 1.2, 71.2), (9.5, 0.4, 74)),
    ("Lineup small", (11, 1.3, 79.5), (11, 0.1, 84)),
    ("Lineup small close", (8, 0.7, 82.2), (8, 0.2, 84)),
    ("Lineup far", (20, 1.7, -30), (20, 0.5, 62)),
    ("Vehicles", (22, 3.2, 84), (30, 0.8, 100)),
    ("Vehicles row", (30, 9, 82), (30, 0.8, 100)),
    ("Vehicles close", (9, 1.6, 90.5), (13, 0.8, 99)),
    ("Vehicles side", (3.5, 1.5, 96), (12, 0.8, 100)),
    ("Vehicles far", (40, 1.7, 20), (40, 1.0, 100)),
    ("Kit street", (20, 1.7, -58), (80, 1.0, -60.5)),
    ("Kit street sidewalk", (60, 1.7, -67.5), (100, 0.8, -66.5)),
    ("Kit street aerial", (90, 22, -95), (130, 0, -60)),
    ("Kit avenue", (151, 1.7, -120), (150, 1.0, -70)),
    ("Kit street far", (-100, 1.7, -59), (100, 1.0, -60)),
    ("Traffic", (40, 1.7, 43.5), (58, 0.9, 39.5)),
    ("Taxi close", (54.2, 1.55, 34.4), (58.0, 0.85, 38.2)),
    ("Taxi interior", (56.6, 1.45, 36.6), (58.3, 1.0, 38.3)),
    ("Taxi rear", (62.5, 1.5, 41.5), (58.0, 0.8, 38.2)),
    ("Wreck close", (73.0, 1.5, 35.6), (76.5, 0.6, 38.6)),
    ("Bus close", (114.0, 2.0, 36.5), (122.0, 1.4, 41.9)),
    ("Traffic aerial", (48, 9, 28), (62, 0, 40)),
    ("Vignette street", (61.5, 1.6, 42.5), (70, 0.6, 38.5)),
    ("Vignette sidewalk", (71, 1.7, 28.6), (84, 0.6, 31)),
    ("Vignette aerial", (62, 14, 22), (76, 0, 38)),
    ("Street far", (-40, 1.7, 41), (70, 1.0, 39)),
]


def ground(x, z):
    return np.full(np.shape(x), BASE, dtype=np.float64) if np.ndim(x) else BASE


def write_archives():
    """Flat ground; paint: grass (lush: overgrown), the lineup's pad concrete."""
    axis = FIRST + np.arange(SIDE) * SPACING
    gx, gz = np.meshgrid(axis, axis)
    heights = np.full(gx.shape, BASE)
    DATA.mkdir(parents=True, exist_ok=True)
    quantized = np.clip(np.rint(heights * SCALE), -32768, 32767).astype("<i2")
    signature = int.from_bytes(hashlib.blake2b(quantized.tobytes(), digest_size=8).digest(), "little") | 1

    def cells():
        for cz in range(-EXTENT, EXTENT + 1):
            for cx in range(-EXTENT, EXTENT + 1):
                i, j = (cx + EXTENT) * CELLS, (cz + EXTENT) * CELLS
                yield slice(j, j + CELLS + 1), slice(i, i + CELLS + 1)

    with open(DATA / "world.heights", "wb") as out:
        out.write(struct.pack("<QIQiiif", 0x31544748524E5254, 3, signature, EXTENT, CELLS, CELLS, SCALE))
        out.write(struct.pack("<ii", EXTENT, 1))
        for rows, cols in cells():
            out.write(quantized[rows, cols].tobytes())
            out.write(bytes((quantized[rows, cols].size + 3) // 4))   # layer codes: all 0
    planes = np.zeros((len(city_streets.PAINT_LAYERS),) + heights.shape, dtype=np.float32)
    pad = (gx >= PAD[0]) & (gx <= PAD[2]) & (gz >= PAD[1]) & (gz <= PAD[3])
    # The street's sidewalks, painted here: Road.sidewalkLayer did not paint them in this
    # scene (2026-12-03, not looked into; the city's roads paint theirs).
    pad |= np.abs(gz - STREET_Z) <= 8.0
    pad |= (np.abs(gz - KIT_STREET_Z) <= 8.0) | ((np.abs(gx - 150.0) <= 12.0) & (gz <= 10.0))
    planes[rt.GRASS] = 1.0
    planes[rt.GRASS][pad] = 0.0
    planes[rt.CONCRETE][pad] = 1.0
    weights = np.clip(np.rint(planes * 255.0), 0, 255).astype(np.uint8)
    # Lush (overgrown) grass off the paving.
    lush = np.where(pad, 0, 190).astype(np.uint8)
    blocks = []
    for rows, cols in cells():
        raw = b"".join(weights[layer][rows, cols].tobytes() for layer in range(len(planes))) + \
            lush[rows, cols].tobytes()
        blocks.append((zlib.compress(raw, 9), len(raw)))
    side = 2 * EXTENT + 1
    with open(DATA / "world.paint", "wb") as out:
        out.write(struct.pack("<QIiiiI", 0x41544E50524E5254, 1, EXTENT, CELLS, CELLS, len(planes)))
        offset = out.tell() + side * side * 16
        for block, raw in blocks:
            out.write(struct.pack("<QII", offset, len(block), raw))
            offset += len(block)
        for block, _ in blocks:
            out.write(block)


def apply_environment(settings):
    """The setting's atmosphere on a scene's <settings> element."""
    for key, value in ENVIRONMENT["settings"].items():
        settings.set(key, value)
    for tag in ("atmosphereFog", "volumetricClouds", "physicalSky"):
        element = settings.find(tag)
        for key, value in ENVIRONMENT[tag].items():
            element.set(key, value)
    settings.find("atmosphereFog/inscatterColor").text = ENVIRONMENT["inscatterColor"]
    for tag in ("gradingShadowTint", "gradingHighlightTint"):
        settings.find(tag).text = ENVIRONMENT[tag]


def group(parent, name):
    item = ET.SubElement(parent, "item", name=name, enabled="true")
    item.append(rt.transform((0, 0, 0)))
    ET.SubElement(item, "components")
    return ET.SubElement(item, "children")


def prop_item(children, name, x, z, yaw=0.0, lift=0.0, folder=PROPS):
    item = ET.SubElement(children, "item", prefab=f"{folder}{name}.prefab", enabled="true")
    item.append(rt.transform((x, BASE + lift, z), (0, math.radians(yaw), 0)))
    return item


def lineup(children):
    """Every prop on the pad, a row per size class, by width."""
    by_class = {}
    for name, size_class, *_ in apocalypse_props.PROPS.values():
        by_class.setdefault(size_class, []).append(name)
    placed = 0
    for classes, z, gap in ROWS:
        x = PAD[0] + 6.0
        names = [name for size_class in classes for name in by_class.get(size_class, [])]
        for name in names:
            mesh = apocalypse_props.MESHES / f"{name}_LOD0.mesh"
            if not mesh.exists():
                continue
            positions = apocalypse_props.wa.read_native_mesh(mesh)[0]
            width = float(positions[:, 0].max() - positions[:, 0].min())
            prop_item(children, name, x + width / 2, z)
            x += width + gap
            placed += 1
    # The vehicles, nose to the street.
    x = PAD[0] + 6.0
    for prefab in sorted((apocalypse_vehicle_models.PREFABS).glob("*.prefab")):
        report = apocalypse_vehicle_models.WORK / f"{prefab.stem}.json"
        width = json.loads(report.read_text(encoding="utf-8"))["size"][0] if report.exists() else 2.5
        prop_item(children, prefab.stem, x + width / 2, VEHICLE_ROW, 180, 0, VEHICLES)
        x += width + 1.6
        placed += 1
    return placed


def main():
    write_archives()
    rt.ground = ground   # the road points and cameras stand on this scene's ground
    ET.register_namespace("components", NS)
    tree = ET.parse(rt.TEMPLATE)
    root = tree.getroot()
    apply_environment(root.find("settings"))
    objects = root.find("objects")
    for item in list(objects):
        name = item.get("name")
        manager = item.find(f"components/{{{NS}}}TerrainManager")
        if manager is not None:
            item.set("name", TERRAIN)
            manager.set("TerrainManager.heightArchive", "Assets/Apocalypse/Terrain/Test/world.heights")
            manager.set("TerrainManager.paintArchive", "Assets/Apocalypse/Terrain/Test/world.paint")
            manager.set("TerrainManager.cellDataDirectory", "Engine/Core/Assets/Apocalypse/Terrain/Test")
            manager.set("TerrainManager.objectArchive", "")
            manager.set("TerrainManager.buildingArchive", "")
            manager.set("TerrainManager.farObjectRadius", "0")
            manager.set("TerrainManager.cacheDirectory", ".local/cache/apocalypse_test")
            manager.set("TerrainManager.defaultPaintLayer", str(rt.GRASS))
            manager.set("TerrainManager.farRadius", "2")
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
            runs = manager.find("TerrainManager.proceduralRuns")
            for row in range(-EXTENT, EXTENT + 1):
                ET.SubElement(runs, "item", y=str(row), start=str(-EXTENT), end=str(EXTENT))
        elif name in ("Lineup", "LineupTour", "Lake water", "Atmosphere"):
            objects.remove(item)
        elif name == "Landscape Explorer":
            item.find("transform/Transform.position").text = rt.vec((57, BASE + 1.8, 41.5))
            item.find(f"components/{{{NS}}}Camera/Camera.target").text = rt.vec((72, BASE + 0.8, 38.5))
    name, lanes, points, extra = STREET
    road = rt.road_item(name, lanes, "", points, extra)
    road.find(f"components/{{{NS}}}Road").set("Road.terrainObjectName", TERRAIN)
    roads = group(objects, "Roads")
    roads.append(road)
    apocalypse_road_kit.write()
    for name, lanes, points in KIT_ROADS:
        road = rt.road_item(name, lanes, "", points, {"wear": "0.8", "sidewalkLayer": str(rt.CONCRETE)})
        road.find(f"components/{{{NS}}}Road").set("Road.terrainObjectName", TERRAIN)
        kit = ET.SubElement(road.find("components"), f"{{{NS}}}RoadKit",
                            {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET, "RoadKit.junctions": "Signalized"})
        kit_rows = ET.SubElement(kit, "RoadKit.rows")
        ET.SubElement(kit_rows, "item", {"item": "Street light", "from": "0", "to": "-1", "side": "0",
                                         "spacing": "30", "offset": "-1"})
        for row in apocalypse_road_kit.rows(lanes):
            ET.SubElement(kit_rows, "item", row)
        roads.append(road)
    placed = lineup(group(objects, "Prop lineup"))
    vignette = group(objects, "Vignette")
    for name, x, z, yaw, lift in VIGNETTE:
        prop_item(vignette, name, x, z, yaw, lift)
    for name, x, z, yaw in VIGNETTE_VEHICLES:
        prop_item(vignette, name, x, z, yaw, 0, VEHICLES)
    views = group(objects, "Views")
    for name, eye, target in VIEWS:
        views.append(rt.camera_item(f"{name} view", eye, target))
    ET.indent(root, "  ")
    SCENE.write_text('<?xml version="1.0"?>\n' + ET.tostring(root, encoding="unicode") + "\n",
                     encoding="utf-8", newline="\n")
    print(f"{SCENE.relative_to(ROOT)}: {placed} props in the lineup, {len(VIGNETTE)} in the vignette, "
          f"{len(VIEWS)} views")


if __name__ == "__main__":
    main()
