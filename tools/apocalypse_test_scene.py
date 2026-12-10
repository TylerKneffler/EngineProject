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
  Engine/Core/Assets/Apocalypse/Terrain/Test/world.heights, world.paint, <cell>.volumeedit (the tunnel's bore)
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
import road_tunnel_bore   # noqa: E402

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
# A bridge (.md/bridges_plan.md phase 1): an overpass east along z = -20 over the kit
# avenue: a level deck 6 m up over the avenue, ramps of ~6 % from the ground west of it
# and down to the scene's east edge, rounded where the grade changes (vertical curves).
# Its deck (Road.decks) is a viaduct the length of both ramps; RoadDecks on the terrain
# builds it, on girders.
OVERPASS_Z, OVERPASS_X = -20.0, (-40.0, 250.0)
OVERPASS_PROFILE = [(30.0, 0.0), (130.0, 6.0), (170.0, 6.0), (250.0, 0.0)]   # (x, rise over the ground)
OVERPASS_CURVE = 8.0          # metres either side of a grade change it is rounded over
OVERPASS_DECK_FROM = 20.0     # x where the deck begins (the ground road before it)
OVERPASS = ("Overpass", "W1.5 S1 T3.5< T3.5> S1 W1.5")
CARVE = 0.15                  # the roads' carve (road_test_scene.road_item): the deck meets the roadbed


def overpass_rise(x):
    """The deck's rise over the ground at x: the profile's straight grades, averaged over
    OVERPASS_CURVE either side (a parabolic rounding at each break)."""
    xs, rises = zip(*OVERPASS_PROFILE)
    window = np.linspace(x - OVERPASS_CURVE, x + OVERPASS_CURVE, 33)
    return float(np.interp(window, xs, rises).mean())


def overpass_points():
    """(x, z, height above the ground) every 4 m, the deck's top on the roadbed's level."""
    return [(x, OVERPASS_Z, overpass_rise(x) - CARVE) for x in np.arange(OVERPASS_X[0], OVERPASS_X[1] + 1e-6, 4.0)]


def overpass_item():
    name, lanes = OVERPASS
    points = overpass_points()
    road = rt.road_item(name, lanes, "", [(x, z) for x, z, _ in points],
                        {"wear": "0.6", "curbs": "false", "sidewalkLayer": str(rt.CONCRETE),
                         "decks": f"{OVERPASS_DECK_FROM - OVERPASS_X[0]:g}-end"})
    road.find(f"components/{{{NS}}}Road").set("Road.terrainObjectName", TERRAIN)
    for item, (x, z, rise) in zip(road.find("children"), points):
        item.find("transform/Transform.position").text = rt.vec((x, BASE + rise, z))
    # The setting's kit on the deck (phase 2): it stands on the deck, not the ground under it.
    kit = ET.SubElement(road.find("components"), f"{{{NS}}}RoadKit", {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET})
    kit_rows = ET.SubElement(kit, "RoadKit.rows")
    ET.SubElement(kit_rows, "item", {"item": "Street light", "from": "0", "to": "-1", "side": "0",
                                     "spacing": "30", "offset": "-1"})
    for row in apocalypse_road_kit.rows(lanes, classes={"packed": apocalypse_road_kit.DENSITY["packed"]}):
        ET.SubElement(kit_rows, "item", row)
    return road


OVERPASS_PIER_SPACING = 24.0   # metres between piers along the deck
OVERPASS_PIER_CLEAR = 15.0     # metres either side of the avenue's centre kept free (its roadway and sidewalks)
OVERPASS_PIER_MIN_RISE = 1.6   # no pier where the deck is lower than this over the ground


def overpass_piers():
    """The overpass's piers (.md/bridges_plan.md phase 2): ordinary objects with a BridgePier, a
    first set every OVERPASS_PIER_SPACING along the deck, one each side of the avenue; moved
    by hand from here. Each fits itself to the deck above."""
    group = ET.Element("item", name="Overpass piers", enabled="true")
    group.append(rt.transform((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    avenue = 150.0
    xs = [avenue - OVERPASS_PIER_CLEAR, avenue + OVERPASS_PIER_CLEAR]
    for direction in (-1, 1):
        x = xs[0 if direction < 0 else 1] + direction * OVERPASS_PIER_SPACING
        while OVERPASS_X[0] < x < OVERPASS_X[1] and overpass_rise(x) >= OVERPASS_PIER_MIN_RISE:
            xs.append(x)
            x += direction * OVERPASS_PIER_SPACING
    for k, x in enumerate(sorted(xs)):
        item = ET.SubElement(children, "item", name=f"Pier {k + 1}", enabled="true")
        item.append(rt.transform((x, BASE, OVERPASS_Z)))
        comps = ET.SubElement(item, "components")
        ET.SubElement(comps, f"{{{NS}}}BridgePier", {
            "BridgePier.style": "Hammerhead", "BridgePier.terrainObjectName": "",
            "BridgePier.material": "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material",
            "BridgePier.columnWidth": "1.6", "BridgePier.columnDepth": "1.2", "BridgePier.capDepth": "1.4",
            "BridgePier.capInset": "0.5", "BridgePier.bury": "1", "BridgePier.alignToRoad": "true",
            "BridgePier.colliders": "true"})
        ET.SubElement(item, "children")
    return group


# A tunnel (.md/bridges_plan.md "Tunnels", phase 4): a ridge in the scene's south-west
# corner and a road east along z = TUNNEL_Z through it to the kit avenue, level with the
# ground. Where the ridge stands RIDGE_COVER or more over the road the road runs in a tunnel
# (Road.tunnels; RoadTunnels on the terrain lines it); either side of it an open cut down to
# the road. The bore is volume terrain: the cut and the tube saved as the cells' volume
# edits (write_bore), as the editor's volume brush saves them.
RIDGE_X, RIDGE_HEIGHT = 10.0, 16.0
RIDGE_TOP, RIDGE_FOOT = 14.0, 52.0     # half widths across the ridge (x): its flat top, its foot
RIDGE_END = (-92.0, -74.0)             # z where it starts to fall off to the north, and where it ends
RIDGE_COVER = 7.5                      # metres of ridge over the road where the tunnel's roof begins
TRENCH_START = 1.0                     # metres of ridge where the open trench down to it begins
TUNNEL_Z, TUNNEL_X = -104.0, (-120.0, 150.0)
TUNNEL = ("Tunnel", "S0.6 T3.5< T3.5> S0.6")
TUNNEL_CLEARANCE = 4.8                 # RoadTunnels.clearance
BORE_MARGIN = 1.6                      # RoadTunnels.boreMargin


def smootherstep(edge0, edge1, x):
    t = np.clip((np.asarray(x, dtype=np.float64) - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * t * (t * (t * 6 - 15) + 10)


def ridge(x, z):
    """The ridge's height over the flat ground: a flat top RIDGE_TOP either side of RIDGE_X
    falling to nothing at RIDGE_FOOT, from the scene's south edge to RIDGE_END."""
    across = smootherstep(RIDGE_FOOT, RIDGE_TOP, np.abs(np.asarray(x, dtype=np.float64) - RIDGE_X))
    along = smootherstep(RIDGE_END[1], RIDGE_END[0], z)
    return RIDGE_HEIGHT * across * along


def entrances(cover=RIDGE_COVER):
    """x of the west and east entrances: where the ridge over the road reaches `cover` (the
    roof's; TRENCH_START: the open trench's ends)."""
    xs = np.arange(RIDGE_X - RIDGE_FOOT, RIDGE_X + 1e-6, 0.05)
    west = float(xs[np.argmax(ridge(xs, TUNNEL_Z) >= cover)])
    return west, 2 * RIDGE_X - west


def tunnel_item():
    name, lanes = TUNNEL
    west, east = entrances()
    open_west, open_east = entrances(TRENCH_START)
    xs = list(np.arange(TUNNEL_X[0], TUNNEL_X[1] + 1e-6, 10.0))
    road = rt.road_item(name, lanes, "", [(x, TUNNEL_Z) for x in xs],
                        {"wear": "0.5", "curbs": "false",
                         "tunnels": f"{open_west - TUNNEL_X[0]:g}-{open_east - TUNNEL_X[0]:g}",
                         "tunnelRoofs": f"{west - TUNNEL_X[0]:g}-{east - TUNNEL_X[0]:g}"})
    road.find(f"components/{{{NS}}}Road").set("Road.terrainObjectName", TERRAIN)
    for item, x in zip(road.find("children"), xs):
        item.find("transform/Transform.position").text = rt.vec((x, BASE - CARVE, TUNNEL_Z))
    # A jammed tube: the setting's packed traffic, standing on the road's own heights in the tunnel.
    kit = ET.SubElement(road.find("components"), f"{{{NS}}}RoadKit", {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET})
    kit_rows = ET.SubElement(kit, "RoadKit.rows")
    for row in apocalypse_road_kit.rows(lanes, classes={"packed": apocalypse_road_kit.DENSITY["packed"]}):
        ET.SubElement(kit_rows, "item", row)
    return road


def road_tunnels():
    return ET.Element(f"{{{NS}}}RoadTunnels", {
        "RoadTunnels.terrainObjectName": "", "RoadTunnels.clearance": f"{TUNNEL_CLEARANCE:g}",
        "RoadTunnels.catwalkSide": "1", "RoadTunnels.catwalkWidth": "0.9", "RoadTunnels.catwalkHeight": "0.8",
        "RoadTunnels.curbWidth": "0.3", "RoadTunnels.curbHeight": "0.25", "RoadTunnels.lightHeight": "0.15",
        "RoadTunnels.lightDrop": "0.35", "RoadTunnels.entranceFrame": "1.2", "RoadTunnels.step": "4",
        "RoadTunnels.colliders": "true",
        "RoadTunnels.surfaceMaterial": "Engine/Core/Assets/Roads/Materials/deck_asphalt.material",
        "RoadTunnels.wallMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_tile.material",
        "RoadTunnels.ceilingMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_tile.material",
        "RoadTunnels.structureMaterial": "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material",
        "RoadTunnels.lightMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_light.material"})


def bore_edits():
    """The bore as the editor's "Bore tunnels" makes it (road_tunnel_bore, RoadTunnels'
    defaults) for the Tunnel road: its points at the road's level, the open cuts out to where
    the ridge meets it."""
    west, east = entrances()
    open_west, open_east = entrances(TRENCH_START)
    points = [(x, TUNNEL_Z) for x in np.arange(TUNNEL_X[0], TUNNEL_X[1] + 1e-6, 10.0)]
    half = 0.6 + 3.5                       # the lanes' half width (S0.6 T3.5 either side)
    return road_tunnel_bore.bore_edits(points, [BASE - CARVE] * len(points), half,
                                       (open_west - TUNNEL_X[0], open_east - TUNNEL_X[0]), lambda x, z: ground(x, z),
                                       roof=(west - TUNNEL_X[0], east - TUNNEL_X[0]),
                                       clearance=TUNNEL_CLEARANCE, bore_margin=BORE_MARGIN)


def write_bore():
    """The bore as the cells' volume edit files (<cell>.volumeedit beside the archives, cell
    space, each edit in the cell holding the centre of its bounds), as TerrainManager::AddVolumeEdit
    saves them; the scene lists none, so loading it keeps the files."""
    cells = road_tunnel_bore.to_cells(bore_edits(), SPAN)
    for old in DATA.glob("*.volumeedit"):
        old.unlink()
    for (cx, cz), edits in cells.items():
        (DATA / f"{cx}_{cz}.volumeedit").write_text(
            "# Volume terrain edits (TerrainVolumeEdit), cell space, applied in order.\n"
            "# The tunnel's bore (tools/apocalypse_test_scene.py write_bore, as RoadTunnels::BoreEdits).\n"
            + "\n".join(road_tunnel_bore.file_line(e) for e in edits) + "\n", encoding="utf-8", newline="\n")
    return sum(len(edits) for edits in cells.values())


# Views into the tunnel: eye and target at absolute heights (the ground over them is the ridge).
TUNNEL_VIEWS = [
    ("Tunnel west entrance", (-60, BASE + 2.2, -101.5), (0, BASE + 1.5, -104)),
    ("Tunnel inside", (-6, BASE + 1.6, -102.5), (40, BASE + 1.2, -104)),
    ("Tunnel catwalk", (2, BASE + 2.4, -108.6), (30, BASE + 1.6, -106)),
]


def road_decks():
    return ET.Element(f"{{{NS}}}RoadDecks", {
        "RoadDecks.terrainObjectName": "", "RoadDecks.thickness": "0.35", "RoadDecks.parapetHeight": "1.05",
        "RoadDecks.parapetWidth": "0.4", "RoadDecks.sidewalkRaise": "0.18", "RoadDecks.step": "4",
        "RoadDecks.girders": "5", "RoadDecks.girderDepth": "1.3", "RoadDecks.girderWidth": "0.45",
        "RoadDecks.colliders": "true",
        "RoadDecks.surfaceMaterial": "Engine/Core/Assets/Roads/Materials/deck_asphalt.material",
        "RoadDecks.structureMaterial": "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material"})


PAD = (0.0, 54.0, 130.0, 112.0)   # the lineup's concrete pad: x0, z0, x1, z1
# The lineup's rows: size class, z, spacing between neighbours' boxes.
ROWS = [(("large", "barrier"), 62.0, 2.0), (("medium",), 74.0, 1.2), (("small",), 84.0, 0.9)]

VEHICLE_ROW = 100.0   # z of the vehicles' row

# The setting's atmosphere: scene settings changed from the template's. Dust haze that
# closes a street canyon within about a kilometre, light shafts, warm grey inscatter, more cloud, muted colour.
ENVIRONMENT = {
    # cpuOcclusionCulling: buildings occlude by their boxes (BuildingAssembly occluder), so the
    # CPU buffer pays in streets; the template turned it off when it held terrain only.
    "settings": {"gradingSaturation": "0.78", "gradingContrast": "1.05", "bloomIntensity": "0.06",
                 "cpuOcclusionCulling": "true"},
    # Fog off (user, 2026-12-08); the haze values stay for turning it back on.
    "atmosphereFog": {"enabled": "false", "density": "0.003", "heightFalloff": "0.0022", "sunGlowStrength": "0.6", "lightShafts": "true",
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
    ("Street models", (-40, 14, 44), (-30, 0, 6)),
    ("Street models west", (-96, 3.0, 30), (-80, 1.5, 12)),
    ("Street models mid", (-40, 3.0, 30), (-25, 1.5, 12)),
    ("Street models east", (30, 3.0, 30), (45, 1.5, 12)),
    ("Kit junction", (135, 4, -75), (150, 2.5, -60)),
    ("Kit junction aerial", (128, 24, -82), (150, 0, -60)),
    ("Overpass", (115, 3, -52), (150, 5, -20)),
    ("Overpass under", (146, 1.7, -42), (150, 4.5, -5)),
    ("Overpass ramp", (-10, 1.7, -24), (80, 3, -20)),
    ("Overpass deck", (100, 5.8, -21), (170, 6.5, -20)),
    ("Tunnel ridge", (-70, 30, -40), (10, 0, -104)),
    ("Ruins overview", (-56, 26, 150), (-56, 0, 100)),
    ("Ruins collapsed corner", (-88, 6, 134), (-98, 5, 114)),
    ("Ruins pancaked", (-76, 5, 130), (-84, 3.5, 114)),
    ("Ruins street blocked", (-60, 4, 134), (-65, 3, 114)),
    ("Ruins burnt wall", (-12, 4.5, 146), (-17, 5, 130)),
    ("Room studio", (87, 2.6, 69.5), (87, 0.8, 61.5)),
    ("Room office", (97.5, 2.6, 69.5), (97.5, 0.8, 61.5)),
    ("Room grocery", (110, 3.2, 73), (110, 0.8, 63)),
    ("Room grocery aisle", (106.5, 1.6, 67), (112, 1.0, 62)),
    ("Tenement front", (64.75, 6.5, 146), (64.75, 8.5, 124)),
    ("Tenement street", (56, 1.7, 138), (64, 6, 124)),
    ("Tenement window", (64.2, 6.2, 128.5), (64.6, 6.2, 124)),
    ("Tenement entrance", (64.5, 1.7, 130), (64.75, 1.9, 124)),
    ("Tenement cornice", (60, 12.5, 132), (64.5, 16, 124)),
    ("Tenement far", (64.75, 1.7, 240), (64.75, 8, 124)),
    ("Brownstone front", (83.45, 8.0, 158), (83.45, 8.0, 124)),
    ("Brownstone street", (70.5, 1.7, 133.5), (80, 4.5, 124)),
    ("Brownstone stoop", (76.0, 1.7, 129.8), (75.3, 3.4, 124)),
    ("Brownstone doorway", (75.05, 3.3, 128.6), (75.05, 3.6, 124)),
    ("Brownstone cornice", (79.0, 11.5, 130.5), (82.0, 15.5, 124)),
    ("Brownstone shops", (89.0, 1.7, 131.5), (89.3, 3.0, 124)),
    ("Cast iron front", (106.0, 13.0, 168), (106.0, 13.0, 124)),
    ("Cast iron street", (93.0, 1.7, 134.0), (104, 8.0, 124)),
    ("Cast iron ground", (101.5, 1.7, 132.0), (101.5, 2.8, 124)),
    ("Cast iron bay", (104.5, 8.0, 131.0), (104.5, 7.5, 124)),
    ("Cast iron cornice", (100.0, 24.0, 133.0), (103.0, 27.0, 124)),
    ("Glass towers", (143.0, 20.0, 205), (143.0, 22.0, 124)),
    ("Glass modernist", (118.0, 1.7, 140.0), (126.0, 14.0, 124)),
    ("Glass modernist entrance", (125.3, 1.7, 133.5), (125.3, 3.2, 124)),
    ("Glass contemporary", (135.0, 1.7, 140.0), (143.0, 16.0, 124)),
    ("Glass contemporary entrance", (142.3, 1.7, 133.5), (142.3, 3.5, 124)),
    ("Glass residential", (152.0, 1.7, 140.0), (160.0, 12.0, 124)),
    ("Glass residential entrance", (159.3, 1.7, 133.5), (159.3, 3.2, 124)),
    ("Concrete grid", (166.0, 1.7, 146.0), (177.0, 22.0, 124)),
    ("Concrete grid close", (174.0, 9.0, 131.0), (177.5, 10.5, 124)),
    ("Concrete grid entrance", (175.3, 1.7, 134.0), (175.3, 3.2, 124)),
    ("Towers row", (158.0, 30.0, 230), (158.0, 28.0, 124)),
    ("Precast fins", (186.0, 1.7, 146.0), (194.5, 24.0, 124)),
    ("Precast fins close", (191.0, 10.0, 132.0), (194.5, 11.5, 124)),
    ("Precast fins entrance", (194.4, 1.7, 134.0), (194.4, 3.2, 124)),
    ("Diagrid", (206.0, 1.7, 152.0), (214.0, 30.0, 124)),
    ("Diagrid close", (210.0, 9.0, 135.0), (214.0, 13.0, 124)),
    ("Diagrid entrance", (214.1, 1.7, 136.0), (214.1, 3.5, 124)),
    ("Concrete frame", (229.0, 1.7, 146.0), (235.6, 14.0, 124)),
    ("Concrete frame entrance", (235.6, 1.7, 134.0), (235.6, 3.0, 124)),
    ("Art deco", (246.0, 1.7, 158.0), (257.5, 30.0, 124)),
    ("Art deco entrance", (256.25, 1.7, 133.0), (256.25, 3.5, 124)),
    ("Towers row east", (205.0, 30.0, 236), (205.0, 26.0, 124)),
]


def ground(x, z):
    """The flat ground and the ridge the tunnel runs through."""
    height = BASE + ridge(x, z)
    return height if np.ndim(x) else float(height)


def write_archives():
    """Flat ground and the ridge; paint: grass (lush: overgrown), the lineup's pad concrete."""
    axis = FIRST + np.arange(SIDE) * SPACING
    gx, gz = np.meshgrid(axis, axis)
    heights = ground(gx, gz)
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


MODULES = "Assets/Apocalypse/Kits/Modules/"
# The modelled brick tenement (tools/apocalypse_kit_tenement.py), assembled by hand on the
# kit's grid north of the pad, its front to the north: ground bays, then each floor's bays.
TENEMENT_AT = (60.0, 124.0)        # x of the front's left end (seen from the north: its right), z of the front
TENEMENT_GROUND = ["ground_shop", "ground_shop__gate", "ground_entrance", "ground_shop__door",
                   "ground_shop__blue_sign"]
TENEMENT_FLOORS = [["floor_window", "floor_window", "floor_window__white_sash", "floor_window", "floor_window"],
                   ["floor_window__six_over_six"] * 5, ["floor_window"] * 5,
                   ["floor_window__two_over_two", "floor_window", "floor_window", "floor_window__white_sash",
                    "floor_window"]]
TENEMENT_DEPTH_BAYS = 4


def tenement(children):
    """The sample tenement: the front from the kit's modules (each with its glass part),
    blind side walls, the cornice, a fire escape over two bays, a roof tank."""
    grid = json.loads((ASSETS / "Apocalypse" / "Kits" / "BrickTenement" / "manifest.json").read_text())["grid"]
    bay, ground_height, floor_height = grid["bay"], grid["ground"], grid["floor"]
    bay *= grid.get("blockBays", 1)     # a module's width (a block of bays)
    x0, z0 = TENEMENT_AT
    folder = ASSETS / "Apocalypse" / "Kits" / "Modules"
    count = 0

    manifest = json.loads((ASSETS / "Apocalypse" / "Kits" / "BrickTenement" / "manifest.json").read_text())

    def module(name, x, y, z, yaw=0.0, scale=(1, 1, 1)):
        nonlocal count
        for stem in (f"BrickTenement_{name}", f"BrickTenement_{name}_glass"):
            if (folder / f"{stem}.prefab").exists():
                item = ET.SubElement(children, "item", prefab=f"{MODULES}{stem}.prefab", enabled="true")
                item.append(rt.transform((x, BASE + y, z), (0, math.radians(yaw), 0)))
                item.find("transform/Transform.scale").text = rt.vec(scale)
                count += 1
        count += place_doors(children, manifest["modules"].get(name, {}), x, y, z, yaw)

    width = bay * len(TENEMENT_GROUND)
    depth = bay * TENEMENT_DEPTH_BAYS
    rows = [(0.0, ground_height, TENEMENT_GROUND)] + [
        (ground_height + k * floor_height, floor_height, names) for k, names in enumerate(TENEMENT_FLOORS)]
    top = rows[-1][0] + floor_height
    for y, height, names in rows:
        for k, name in enumerate(names):
            module(name, x0 + k * bay, y, z0)
        # Side and back walls: blind bays (3.0 m modules, stretched for the ground floor).
        tall = (1, height / floor_height, 1)
        for k in range(TENEMENT_DEPTH_BAYS):
            module("floor_blind", x0 + width, y, z0 - k * bay, 90, tall)                 # east side
            module("floor_blind", x0, y, z0 - depth + k * bay, -90, tall)               # west side
        for k in range(len(names)):
            module("floor_blind", x0 + width - k * bay, y, z0 - depth, 180, tall)       # back
    for k in range(len(TENEMENT_GROUND)):
        module("crown_cornice", x0 + k * bay, top, z0)
    for floor in range(1, len(TENEMENT_FLOORS) + 1):
        module("overlay_fire_escape__ladder" if floor == 1 else "overlay_fire_escape", x0,
               ground_height + (floor - 1) * floor_height, z0)
    for stem in ("water_tank",):
        if (folder / f"{stem}.prefab").exists():
            item = ET.SubElement(children, "item", prefab=f"{MODULES}{stem}.prefab", enabled="true")
            item.append(rt.transform((x0 + width * 0.6, BASE + top, z0 - depth * 0.55)))
            count += 1
    return count


def place_doors(children, entry, x, y, z, yaw=0.0):
    """A module's door leaves (its manifest entry's "doors": their own objects, pivot on the
    hinge) at the module placed at (x, y, z) turned by yaw (degrees)."""
    turn = math.radians(yaw)
    placed = 0
    for door in entry.get("doors", []):
        px, py, pz = door["position"]
        item = ET.SubElement(children, "item", prefab=door["prefab"], enabled="true")
        item.append(rt.transform((x + px * math.cos(turn) + pz * math.sin(turn), BASE + y + py,
                                  z - px * math.sin(turn) + pz * math.cos(turn)),
                                 (0, math.radians(yaw + door["yaw"]), 0)))
        placed += 1
    return placed


# The other modelled kits (tools/apocalypse_kits.py), each a sample row assembled by hand east of
# the tenement, fronts to the north: kit -> (x of the row's left end, z of the front, bays deep,
# buildings: (ground bays, upper floors' bays (one list per floor), crown module)).
KIT_SAMPLES = {
    "Brownstone": (74.0, 124.0, 3, [
        (["ground_entrance", "ground_window", "ground_window"],
         [["floor_window"] * 3] * 3, "crown_cornice"),
        (["ground_entrance", "ground_window", "ground_window"],
         [["floor_window__plain_lintel"] * 3, ["floor_window__plain_lintel", "floor_window__white_sash",
                                                "floor_window__plain_lintel"], ["floor_window__plain_lintel"] * 3],
         "crown_cornice__black"),
        (["ground_shop", "ground_shop__door", "ground_shop__gate"],
         [["floor_window"] * 3] * 3, "crown_cornice"),
    ]),
    "CastIronLoft": (97.0, 124.0, 3, [
        (["ground_shop", "ground_shop__gate", "ground_entrance"],
         [["floor_window"] * 3] * 5, "crown_cornice"),
        (["ground_shop__door", "ground_shop__grey", "ground_shop"],
         [["floor_window__three_lights"] * 3] * 2 + [["floor_window__grey"] * 3] * 3, "crown_cornice__grey"),
    ]),
    # The towers: a slab 8 bays (12.2 m) wide and 6 deep, its entrance in the middle, two
    # four-storey blocks and a storey, the crown.
    "GlassTowerModernist": (120.0, 124.0, 6, [
        (["ground_lobby"] * 3 + ["ground_entrance"] + ["ground_lobby"] * 4,
         [["floor_block4"] * 8] * 2 + [["floor_block1"] * 8], "crown_screen"),
    ]),
    "GlassTowerContemporary": (137.0, 124.0, 6, [
        (["ground_lobby"] * 3 + ["ground_entrance"] + ["ground_lobby"] * 4,
         [["floor_block4"] * 8] * 2 + [["floor_block1"] * 8], "crown_screen__glass_parapet"),
    ]),
    "GlassResidential": (154.0, 124.0, 6, [
        (["ground_lobby"] * 3 + ["ground_entrance"] + ["ground_lobby"] * 4,
         [["floor_block4"] * 8] * 2 + [["floor_block1"] * 8], "crown_screen"),
    ]),    # The concrete grid (2026-12-08): taller, four blocks and a storey.
    "ConcreteGridTower": (171.0, 124.0, 6, [
        (["ground_lobby"] * 3 + ["ground_entrance"] + ["ground_lobby"] * 4,
         [["floor_block4"] * 8] * 4 + [["floor_block1"] * 8], "crown_screen"),
    ]),
    # The precast fins: 1.829 m bays, seven wide.
    "PrecastFinTower": (188.0, 124.0, 6, [
        (["ground_lobby"] * 3 + ["ground_entrance"] + ["ground_lobby"] * 3,
         [["floor_block4"] * 7] * 4 + [["floor_block1"] * 7], "crown_screen"),
    ]),
    # The diagrid's modules are four-bay blocks (6.1 m): three wide, two deep.
    "SteelDiagridTower": (205.0, 124.0, 2, [
        (["ground_lobby", "ground_entrance", "ground_lobby"],
         [["floor_block4"] * 3] * 4 + [["floor_block1"] * 3], "crown_screen"),
    ]),
    # The concrete frame's modules are two-bay blocks (3.05 m): five wide, three deep.
    "ConcreteFrameMidrise": (228.0, 124.0, 3, [
        (["ground_lobby"] * 2 + ["ground_entrance"] + ["ground_lobby"] * 2,
         [["floor_block4"] * 5] * 2 + [["floor_block1"] * 5], "crown_screen"),
    ]),
    # The art deco tower: 2.5 m bays, six wide, four deep.
    "ArtDecoTower": (250.0, 124.0, 4, [
        (["ground_lobby"] * 2 + ["ground_entrance"] + ["ground_lobby"] * 3,
         [["floor_block4"] * 6] * 4 + [["floor_block1"] * 6], "crown_screen"),
    ]),
}


def kit_sample(children, kit):
    """A kit's sample row: each building's front from the kit's module prefabs, its doors, the
    row's blind ends and back, the crown."""
    manifest_path = ASSETS / "Apocalypse" / "Kits" / kit / "manifest.json"
    if kit not in KIT_SAMPLES or not manifest_path.exists():
        return 0
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    grid = manifest["grid"]
    bay, ground_height, floor_height = grid["bay"], grid["ground"], grid["floor"]
    bay *= grid.get("blockBays", 1)     # a module's width (a block of bays)
    x0, z0, depth_bays, buildings = KIT_SAMPLES[kit]
    folder = ASSETS / "Apocalypse" / "Kits" / "Modules"
    count = 0

    def module(name, x, y, z, yaw=0.0, scale=(1, 1, 1)):
        nonlocal count
        for stem in (f"{kit}_{name}", f"{kit}_{name}_glass"):
            if (folder / f"{stem}.prefab").exists():
                item = ET.SubElement(children, "item", prefab=f"{MODULES}{stem}.prefab", enabled="true")
                item.append(rt.transform((x, BASE + y, z), (0, math.radians(yaw), 0)))
                item.find("transform/Transform.scale").text = rt.vec(scale)
                count += 1
        count += place_doors(children, manifest["modules"].get(name, {}), x, y, z, yaw)

    depth = bay * depth_bays
    # A kit without a blind wall (the glass towers) wraps its sides and back in the row's own
    # curtain wall (the lobby at the ground), corner piers at the four edges; a block module
    # (floor_block4) is four storeys.
    blind = "floor_blind" in manifest["modules"]
    x = x0
    for ground, floors, crown in buildings:
        rows, y = [(0.0, ground_height, ground)], ground_height
        for names in floors:
            storeys = 4 if any("block4" in name for name in names) else 1
            rows.append((y, floor_height * storeys, names))
            y += floor_height * storeys
        top = y
        width = bay * len(ground)
        for y, height, names in rows:
            for k, name in enumerate(names):
                module(name, x + k * bay, y, z0)
            side, tall = ("floor_blind", (1, height / floor_height, 1)) if blind else (
                "ground_lobby" if y == 0.0 else names[0], (1, 1, 1))
            for k in range(len(names)):
                module(side, x + width - k * bay, y, z0 - depth, 180, tall)
            if x == x0:
                for k in range(depth_bays):
                    module(side, x, y, z0 - depth + k * bay, -90, tall)
            if (ground, floors, crown) == buildings[-1]:
                for k in range(depth_bays):
                    module(side, x + width, y, z0 - k * bay, 90, tall)
        for k in range(len(ground)):
            module(crown, x + k * bay, top, z0)
        if not blind:
            for k in range(len(ground)):
                module(crown, x + width - k * bay, top, z0 - depth, 180)
            for k in range(depth_bays):
                module(crown, x, top, z0 - depth + k * bay, -90)
                module(crown, x + width, top, z0 - k * bay, 90)
            crown_height = grid["crown"]
            for cx, cz in ((x, z0), (x + width, z0), (x, z0 - depth), (x + width, z0 - depth)):
                module("corner_outer", cx, 0.0, cz, 0.0, (1, top + crown_height, 1))
        x += width
    return count


# Rows of everything a set's pieces.json lists (tools/apocalypse_street_models.py and its
# kind: {category: [{prefab, width, height, depth}]}): set folder -> (x, z of the row's
# start, the row's length before it wraps, metres between rows).
# Ruins: on the grass west of the pad (the examples are up to 20 m wide and 15 m deep).
SET_ROWS = {"Street": (-100.0, 14.0, 200.0, 9.0), "Ruins": (-108.0, 130.0, 104.0, 16.0)}


def set_lineup(children, name):
    """A set's prefabs in rows by category, fronts to the north."""
    pieces = ASSETS / "Apocalypse" / name / "pieces.json"
    if not pieces.exists():
        return 0
    x0, z, length, step = SET_ROWS[name]
    x, deepest, count = x0, 0.0, 0
    table = json.loads(pieces.read_text(encoding="utf-8"))
    if all(isinstance(entry, dict) for entry in table.values()):
        table = {"": list(table.values())}       # one entry per piece (Ruins), not lists by category
    for entries in table.values():
        for entry in entries:
            width, depth = entry.get("width", 2.0), entry.get("depth", 2.0)
            if x + width > x0 + length:
                x, z, deepest = x0, z - max(step, deepest + 2.0), 0.0
            item = ET.SubElement(children, "item", prefab=entry["prefab"], enabled="true")
            item.append(rt.transform((x + width / 2, BASE, z)))
            x += width + 1.5
            deepest = max(deepest, depth)
            count += 1
    return count


# The interior sets' sample rooms (tools/apocalypse_interiors.py ROOMS: a studio flat, an
# office bay, a grocery aisle with checkout) laid out on the pad without walls, each at
# its origin (x, z of the room's back left corner).
ROOM_AT = {"studio": (84.0, 60.0), "office": (94.0, 60.0), "grocery": (105.0, 60.0)}


def interior_rooms(children):
    """The sample rooms' props as prefab instances; a group (desk with chair and computer)
    is laid part by part."""
    import apocalypse_interiors as interiors
    pieces = json.loads((ASSETS / "Apocalypse" / "Interiors" / "pieces.json").read_text(encoding="utf-8"))["pieces"]
    count = 0

    def put(name, x, z, yaw, lift=0.0):
        nonlocal count
        if name in interiors.GROUPS:
            turn = math.radians(yaw)
            for part, dx, dz, part_yaw, *on in interiors.GROUPS[name]:
                # A part's offset is in the group's frame; `on` names the piece it stands on.
                up = pieces[on[0]]["size"][1] if on and on[0] in pieces else 0.0
                put(part, x + dx * math.cos(turn) + dz * math.sin(turn),
                    z - dx * math.sin(turn) + dz * math.cos(turn), yaw + part_yaw, lift + up)
        elif name in pieces:
            item = ET.SubElement(children, "item", prefab=pieces[name]["prefab"], enabled="true")
            item.append(rt.transform((x, BASE + lift, z), (0, math.radians(yaw), 0)))
            count += 1

    for room, (x0, z0) in ROOM_AT.items():
        for name, x, z, yaw, *lift in interiors.ROOMS[room]["props"]:
            put(name, x0 + x, z0 + z, yaw, lift[0] if lift else 0.0)
    return count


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
            item.find("components").append(road_decks())
            item.find("components").append(road_tunnels())
            city_streets.set_layers(manager)
            for tag in ("objectLayerNames", "objectLayerSettings", "foliageFiles", "objectFiles",
                        "objectLayerCells", "cells", "proceduralRuns", "editedCells"):
                element = manager.find(f"TerrainManager.{tag}")
                if element is not None:
                    for child in list(element):
                        element.remove(child)
            # No volume edit list: the scene then keeps the cells' .volumeedit files (the bore,
            # write_bore); one saved from the editor lists them.
            if (edits := manager.find("TerrainManager.volumeEdits")) is not None:
                manager.remove(edits)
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
        # The crossing always filled (chance 1), so its views show a junction fill.
        fill = {f"RoadKit.{key}": value for key, value in apocalypse_road_kit.junction_fill(True, None, 1.0).items()}
        kit = ET.SubElement(road.find("components"), f"{{{NS}}}RoadKit",
                            {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET, "RoadKit.junctions": "Signalized"} | fill)
        kit_rows = ET.SubElement(kit, "RoadKit.rows")
        ET.SubElement(kit_rows, "item", {"item": "Street light", "from": "0", "to": "-1", "side": "0",
                                         "spacing": "30", "offset": "-1"})
        for row in apocalypse_road_kit.rows(lanes):
            ET.SubElement(kit_rows, "item", row)
        roads.append(road)
    roads.append(overpass_item())
    roads.append(overpass_piers())
    roads.append(tunnel_item())
    bored = write_bore()
    placed = lineup(group(objects, "Prop lineup"))
    vignette = group(objects, "Vignette")
    for name, x, z, yaw, lift in VIGNETTE:
        prop_item(vignette, name, x, z, yaw, lift)
    for name, x, z, yaw in VIGNETTE_VEHICLES:
        prop_item(vignette, name, x, z, yaw, 0, VEHICLES)
    if (ASSETS / "Apocalypse" / "Kits" / "BrickTenement" / "manifest.json").exists():
        import apocalypse_buildings
        apocalypse_buildings.write_copies()      # the module prefabs, from the modelled kit's manifest
        placed += tenement(group(objects, "Tenement sample"))
        for kit in KIT_SAMPLES:
            placed += kit_sample(group(objects, f"{kit} sample"), kit)
    for name in SET_ROWS:
        placed += set_lineup(group(objects, f"{name} lineup"), name)
    if (ASSETS / "Apocalypse" / "Interiors" / "pieces.json").exists():
        placed += interior_rooms(group(objects, "Interior rooms"))
    views = group(objects, "Views")
    for name, eye, target in VIEWS:
        views.append(rt.camera_item(f"{name} view", eye, target))
    for name, eye, target in TUNNEL_VIEWS:
        view = rt.camera_item(f"{name} view", eye, target)
        view.find("transform/Transform.position").text = rt.vec(eye)
        view.find(f"components/{{{NS}}}Camera/Camera.target").text = rt.vec(target)
        views.append(view)
    ET.indent(root, "  ")
    SCENE.write_text('<?xml version="1.0"?>\n' + ET.tostring(root, encoding="unicode") + "\n",
                     encoding="utf-8", newline="\n")
    print(f"{SCENE.relative_to(ROOT)}: {placed} props in the lineup, {len(VIGNETTE)} in the vignette, "
          f"{len(VIEWS) + len(TUNNEL_VIEWS)} views, {bored} bore edits")


if __name__ == "__main__":
    main()
