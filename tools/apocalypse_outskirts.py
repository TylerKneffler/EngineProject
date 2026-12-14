"""The land outside the abandoned city (.md/apocalypse_notes.md "Outskirts"): the shores
across the rivers (New Jersey west of the Hudson, Brooklyn, Queens and the Bronx east and
north) grown over: forest, a few open grassy plains, no buildings, and only the real main
roads, mostly empty. Into the setting's own archives (Assets/Apocalypse/Terrain/Manhattan),
so the intact city keeps its ground.

  Outer land   land (the paint's river bed below a half) off Manhattan's islands
               (city_parks.island_mask) and farther than CITY_REACH from the city's roads
               (Marble Hill, on the Bronx shore, stays city).
  Paint        outer land becomes forest floor (grass and soil, varied by noise) or, on the
               plains, grass; the river bed's share is kept (shores blend as before), and
               the lushness plane is raised (the outer roads' asphalt greens over). Only
               outer vertices change: the city's paint (and edits to it) stay.
  Plains       PLAINS open grassy areas, blobs of PLAIN_RADIUS on the flattest outer land,
               PLAINS_IN_BELT of them in the belt (seen from the city), the rest beyond.
  Forest       object layers "Outskirts forest" (trees), "Outskirts undergrowth" (bushes,
               fallen logs, rocks) and "Outskirts meadow" (grass patches on the belt's plains,
               a lone tree now and then) in the belt: outer land within BELT of the city
               (across the rivers: what the city sees and the bridges will reach). Past it the
               ground is painted forest floor only. Trees keep off the plains and ROAD_CLEAR
               past the outer roads' edges; denser small trees and bushes along the edges.
               Densities as the "Oak stand (place)" brush (TREE_DENSITY a square metre).
  Roads        the "Outskirts roads" group: OpenStreetMap motorways, trunk and primary roads
               (ROAD_KINDS; secondary and smaller left out, as are links, tunnels and bridges
               over water: the bridges are .md/bridges_plan.md), clipped to outer land,
               joined where a road's ways meet, shorter than MIN_ROAD left out. Each a Road
               with its lanes from the tags and a RoadKit on the setting's kit with rows from
               OUTSKIRTS_DENSITY: most of them empty, a few wrecks.

Everything lands as ordinary scene data: object layer placements (editable with the editor's
place and erase brushes), paint, and Road objects. Seeded, so a run lays the same out again;
a run replaces its own layers, roads group and outer paint, and keeps the rest.

Data: OpenStreetMap (c) OpenStreetMap contributors, ODbL; one Overpass query over the map,
cached in .local/apocalypse/outskirts/osm_roads.json (--refresh fetches it again).

Called by tools/build_apocalypse_city.py (apply(scene text)) after the overgrowth (which
follows every road of the scene: the outer roads stay bare). On its own it works on the
committed scene and archives: python tools/apocalypse_outskirts.py [--refresh] [--dry]
(--dry: only report the outer land, plains and roads; nothing written)
"""

import json
import math
import re
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path

import numpy as np
from scipy import ndimage

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_ground_rule  # noqa: E402
import apocalypse_overgrowth  # noqa: E402
import apocalypse_road_kit  # noqa: E402
import city_ground  # noqa: E402
import city_parks  # noqa: E402
import terrain_object_archive as toa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TERRAIN = ASSETS / "Apocalypse" / "Terrain" / "Manhattan"
PAINT = TERRAIN / "world.paint"
ARCHIVE = TERRAIN / "world.objects"
SCENE = ASSETS / "Scenes" / "Apocalypse" / "manhattan_apocalypse.scene"
CACHE = ROOT / ".local" / "apocalypse" / "outskirts"
OSM = CACHE / "osm_roads.json"
WOODLAND = "Assets/Prefabs/Woodland/"
NS = "urn:engine-components"

FOREST, UNDERGROWTH, MEADOW = "Outskirts forest", "Outskirts undergrowth", "Outskirts meadow"
ROADS_GROUP = "Outskirts roads"
CONCRETE, RIVER_BED, ASPHALT, GRASS, SOIL = range(5)     # city_streets.PAINT_LAYERS

# Outer land and the belt.
CITY_REACH = 150.0          # m from a city road's point: still city (Marble Hill on the Bronx shore)
BELT = 3000.0               # m from the city (rivers 0.2-1.3 km wide, then ~2 km of forest)
SEED = 20261210

# Paint: forest floor's grass share (the rest soil) and its variation; plains' grass share.
FLOOR_GRASS, FLOOR_VARIATION, PLAIN_GRASS = 0.55, 0.2, 0.95
OUTER_LUSHNESS = 0.7        # 0..1 on outer land (roads' asphalt turning green)

# Plains: how many, how big (m, radius range), how many in the belt, and the slope they keep under.
PLAINS, PLAINS_IN_BELT = 7, 4
PLAIN_RADIUS = (320.0, 850.0)
PLAIN_SLOPE = 4.0           # degrees
PLAIN_EDGE_NOISE = 0.35     # share of the radius the edge wanders

# Forest (per square metre; "Oak stand (place)" places 0.004 at 7 m spacing).
TREE_GRID = 7.5             # m: one candidate per square, jittered by TREE_JITTER
TREE_JITTER = 1.6
TREE_DENSITY = 0.0045
EDGE = 25.0                 # m from a plain, road or the shore: the forest's edge
EDGE_TREE_DENSITY = 0.006
BUSH_DENSITY, EDGE_BUSH_DENSITY = 0.0012, 0.008
LITTER_DENSITY = 0.0004     # fallen logs and rocks in the forest
MEADOW_DENSITY = 0.03       # grass patches on the belt's plains
LONE_TREE_DENSITY = 0.0003  # trees standing alone on the plains
TREE_SLOPE = 38.0           # degrees: steeper (the Palisades' faces) stays bare rock and soil
ROAD_CLEAR = 4.0            # m past an outer road's edge
TREE_SINK = 0.3

BROADLEAF = {"Oaks/Big_oak_tree_001": (1.0, 0.8, 1.05), "Oaks/Big_oak_tree_002": (1.0, 0.8, 1.05),
             "Oaks/Big_oak_tree_003": (0.8, 0.8, 1.05), "Oaks/Big_oak_tree_004": (0.8, 0.8, 1.05),
             "Oaks/Large_oak_tree_001": (1.5, 0.8, 1.1), "Oaks/Large_oak_tree_002": (1.5, 0.8, 1.1),
             "Oaks/Large_oak_tree_003": (1.5, 0.8, 1.1), "Oaks/Large_oak_tree_004": (1.5, 0.8, 1.1),
             "Oaks/Medium_oak_tree_001": (3, 0.8, 1.15), "Oaks/Medium_oak_tree_002": (3, 0.8, 1.15),
             "Oaks/Medium_oak_tree_003": (3, 0.8, 1.15), "Broadleaf/Broadleaf_upright_01": (2.5, 0.85, 1.2),
             "Broadleaf/Broadleaf_slender_01": (2.5, 0.85, 1.2)}
EDGE_TREES = {"Oaks/Small_oak_tree_001": (3, 0.9, 1.4), "Oaks/Small_oak_tree_002": (3, 0.9, 1.4),
              "Oaks/Small_oak_tree_003": (3, 0.9, 1.4), "Oaks/Sapling_oak_tree_001": (2, 1.0, 2.0),
              "Oaks/Sapling_oak_tree_002": (2, 1.0, 2.0), "Oaks/Sapling_oak_tree_003": (2, 1.0, 2.0),
              "Broadleaf/Broadleaf_slender_01": (2, 0.7, 1.0)}
# Conifers take over on high ground (the Palisades' ridge) and steep slopes.
CONIFERS = {"Conifers/Pine_scots_01": (3, 0.8, 1.15), "Conifers/Spruce_tall_01": (1.5, 0.8, 1.1),
            "Conifers/Spruce_young_01": (1.5, 0.9, 1.3), "Conifers/Fir_subalpine_01": (1, 0.8, 1.1)}
CONIFER_HEIGHT = (35.0, 70.0)   # m: conifers' share rises from none to CONIFER_SHARE over these heights
CONIFER_SHARE = 0.55
BUSHES = {f"Bushes/{name}": (w, 0.8, 1.3) for name, w in (
    ("Small_bush_1", 2), ("Small_bush_2", 2), ("Medium_bush_1", 2), ("Medium_bush_2", 2), ("Medium_bush_3", 2),
    ("tall_bush_1", 1), ("tall_bush_2", 1), ("tall_bush_3", 1), ("tall_bush_4", 1))}
LITTER = {"Logs/FallenLog": (3, 0.8, 1.2), "Rocks/Rock_01": (1, 0.6, 1.4), "Rocks/Rock_02": (1, 0.6, 1.4),
          "Rocks/Rock_03": (1, 0.6, 1.4), "Boulders/Boulder_01": (0.4, 0.5, 1.0)}
MEADOW_PATCHES = {f"Grass/MeadowPatch_0{k}": (1, 0.8, 1.3) for k in (1, 2, 3, 4)}

# Roads: OpenStreetMap kinds kept, lane widths, default lanes each way (one-way: in total).
ROAD_KINDS = ("motorway", "trunk", "primary")
LANE_WIDTH = {"motorway": 3.6, "trunk": 3.5, "primary": 3.3}
DEFAULT_LANES = {"motorway": 3, "trunk": 2, "primary": 1}
BRIDGE_KEEP = 120.0         # m: a bridge way no longer than this, not over water, stays (an overpass)
MIN_ROAD = 150.0            # m: shorter outer runs are left out
ROAD_STEP = 8.0             # m: points along a road (before simplifying)
ROAD_SIMPLIFY = 1.5         # m
ROAD_WEAR = 0.95
ROAD_EDGE = 0.6
OUTSKIRTS_DENSITY = {"empty": (0.55, 0.0, 0.0), "sparse": (0.35, 0.35, 0.0), "some": (0.10, 0.8, 0.0)}


# --- the ground ---------------------------------------------------------------------

def heights():
    """The setting's heights on the vertex grid (city_ground's: rows z, columns x)."""
    archive = apocalypse_ground_rule.heights()
    out = np.zeros((city_ground.SIDE, city_ground.SIDE), dtype=np.float32)
    for cx, cz, rows, cols in city_ground.cells():
        out[rows, cols] = archive.cell(cx, cz)
    return out


def read_paint(path=PAINT):
    """(planes uint8 (layers, side, side), lushness uint8 (side, side)) of a paint archive."""
    data = Path(path).read_bytes()
    magic, version, extent, cells_x, cells_y, layers = struct.unpack_from("<QIiiiI", data, 0)
    assert version == 1 and extent == city_ground.EXTENT and cells_x == city_ground.CELLS, (version, extent, cells_x)
    planes = np.zeros((layers, city_ground.SIDE, city_ground.SIDE), dtype=np.uint8)
    lushness = np.zeros((city_ground.SIDE, city_ground.SIDE), dtype=np.uint8)
    n = cells_x + 1
    index = struct.calcsize("<QIiiiI")
    for k, (_, _, rows, cols) in enumerate(city_ground.cells()):
        offset, size, raw = struct.unpack_from("<QII", data, index + 16 * k)
        block = np.frombuffer(zlib.decompress(data[offset:offset + size]), dtype=np.uint8)
        assert block.size == raw == (layers + 1) * n * n
        block = block.reshape(layers + 1, n, n)
        planes[:, rows, cols] = block[:layers]
        lushness[rows, cols] = block[layers]
    return planes, lushness


def write_paint(planes, lushness, path=PAINT):
    """city_ground.write_paint's archive, from uint8 planes (no float copy of the map)."""
    layers = planes.shape[0]
    side = 2 * city_ground.EXTENT + 1
    blocks = []
    for _, _, rows, cols in city_ground.cells():
        raw = b"".join(planes[layer][rows, cols].tobytes() for layer in range(layers)) + lushness[rows, cols].tobytes()
        blocks.append((zlib.compress(raw, 9), len(raw)))
    temporary = Path(path).with_suffix(".paint.tmp")
    with open(temporary, "wb") as out:
        out.write(struct.pack("<QIiiiI", 0x41544E50524E5254, 1, city_ground.EXTENT, city_ground.CELLS,
                              city_ground.CELLS, layers))
        offset = out.tell() + side * side * 16
        for block, raw in blocks:
            out.write(struct.pack("<QII", offset, len(block), raw))
            offset += len(block)
        for block, _ in blocks:
            out.write(block)
    temporary.replace(path)


def grid_index(x, z):
    n = city_ground.SIDE
    col = np.clip(np.rint((np.asarray(x) - city_ground.FIRST) / city_ground.SPACING).astype(np.int64), 0, n - 1)
    row = np.clip(np.rint((np.asarray(z) - city_ground.FIRST) / city_ground.SPACING).astype(np.int64), 0, n - 1)
    return row, col


def bilinear(grid, x, z):
    col = (np.asarray(x, dtype=np.float64) - city_ground.FIRST) / city_ground.SPACING
    row = (np.asarray(z, dtype=np.float64) - city_ground.FIRST) / city_ground.SPACING
    return ndimage.map_coordinates(grid, [row, col], order=1, mode="nearest", prefilter=False)


def noise(shape, cell, rng):
    """Smooth value noise 0..1 on a grid of `shape`, features about `cell` vertices across."""
    coarse = rng.random((shape[0] // cell + 3, shape[1] // cell + 3)).astype(np.float32)
    fine = ndimage.zoom(coarse, cell, order=3, prefilter=False)[:shape[0], :shape[1]]
    return np.clip(fine, 0.0, 1.0)


def city_road_points(text):
    """Every city road's points (x, z), densified to every few metres."""
    out = []
    for _, points in apocalypse_overgrowth.roads(text):
        p = np.array([(x, z) for x, _, z in points], dtype=np.float64)
        for a, b in zip(p[:-1], p[1:]):
            steps = max(int(np.hypot(*(b - a)) / 8.0), 1)
            t = np.linspace(0.0, 1.0, steps + 1)[:, None]
            out.append(a + (b - a) * t)
    return np.concatenate(out) if out else np.zeros((0, 2))


class Ground:
    """The masks: outer land, the belt, plains, slope, on the vertex grid (and 16 m for distances)."""

    def __init__(self, text, planes):
        self.h = heights()
        n = city_ground.SIDE
        self.water = planes[RIVER_BED] >= 128
        islands = city_parks.island_mask(self.h)
        # The city's roads reach the Bronx shore at Marble Hill: land near them is city.
        near = np.zeros((n, n), dtype=bool)
        points = city_road_points(text)
        if len(points):
            rows, cols = grid_index(points[:, 0], points[:, 1])
            near[rows, cols] = True
        coarse = 4
        reach = (ndimage.distance_transform_edt(~near[::coarse, ::coarse]) * city_ground.SPACING * coarse).astype(np.float32)
        near_city = np.repeat(np.repeat(reach <= CITY_REACH, coarse, 0), coarse, 1)[:n, :n]
        self.city = islands | near_city
        self.outer = ~self.water & ~self.city
        # Distance from the city (16 m grid): the belt.
        city_coarse = self.city[::coarse, ::coarse]
        self.from_city = np.repeat(np.repeat((
            ndimage.distance_transform_edt(~city_coarse) * city_ground.SPACING * coarse).astype(np.float32), coarse, 0),
            coarse, 1)[:n, :n]
        self.belt = self.outer & (self.from_city <= BELT)
        # Slope (degrees) on an 8 m grid, looked up at points.
        h8 = self.h[::2, ::2]
        gz, gx = np.gradient(h8, city_ground.SPACING * 2)
        self.slope8 = np.degrees(np.arctan(np.hypot(gx, gz))).astype(np.float32)
        del gx, gz, h8

    def slope_at(self, x, z):
        row, col = grid_index(x, z)
        return self.slope8[np.minimum(row // 2, self.slope8.shape[0] - 1), np.minimum(col // 2, self.slope8.shape[1] - 1)]

    def plains(self, rng):
        """PLAINS blobs on the flattest outer land: a bool mask and their (x, z, radius)."""
        n = city_ground.SIDE
        coarse = 8                         # 32 m grid for choosing centres
        slope = self.slope8[::4, ::4]
        outer = self.outer[::coarse, ::coarse][:slope.shape[0], :slope.shape[1]]
        belt = self.belt[::coarse, ::coarse][:slope.shape[0], :slope.shape[1]]
        flat = outer & (ndimage.uniform_filter(slope, 9) < PLAIN_SLOPE * 0.7)
        # Room for a plain: flat land all round (distance to anything not flat).
        room = ndimage.distance_transform_edt(flat) * city_ground.SPACING * coarse
        mask = np.zeros((n, n), dtype=bool)
        chosen = []
        for want_belt, count in ((True, PLAINS_IN_BELT), (False, PLAINS - PLAINS_IN_BELT)):
            candidates = np.argwhere((room >= PLAIN_RADIUS[0]) & (belt if want_belt else ~belt))
            rng.shuffle(candidates)
            for r, c in candidates:
                x = city_ground.FIRST + c * coarse * city_ground.SPACING
                z = city_ground.FIRST + r * coarse * city_ground.SPACING
                if any(math.hypot(x - px, z - pz) < pr + PLAIN_RADIUS[1] + 400 for px, pz, pr in chosen):
                    continue
                radius = min(float(rng.uniform(*PLAIN_RADIUS)), float(room[r, c]))
                chosen.append((x, z, radius))
                if sum(1 for _ in chosen) >= (PLAINS_IN_BELT if want_belt else PLAINS):
                    break
        # Each blob: distance over radius, its edge wandering by noise, on outer land.
        wander = noise((n // 8 + 1, n // 8 + 1), 12, rng)
        for x, z, radius in chosen:
            r0, c0 = grid_index(x - radius * 1.5, z - radius * 1.5)
            r1, c1 = grid_index(x + radius * 1.5, z + radius * 1.5)
            rows = np.arange(min(r0, r1), max(r0, r1) + 1)
            cols = np.arange(min(c0, c1), max(c0, c1) + 1)
            zz = city_ground.FIRST + rows[:, None] * city_ground.SPACING
            xx = city_ground.FIRST + cols[None, :] * city_ground.SPACING
            edge = wander[np.minimum(rows // 8, wander.shape[0] - 1)][:, np.minimum(cols // 8, wander.shape[1] - 1)]
            inside = np.hypot(xx - x, zz - z) / radius + (edge - 0.5) * 2 * PLAIN_EDGE_NOISE < 1.0
            mask[rows[0]:rows[-1] + 1, cols[0]:cols[-1] + 1] |= inside
        return mask & self.outer, chosen


# --- roads ---------------------------------------------------------------------------

def fetch_roads(refresh):
    if OSM.exists() and not refresh:
        return json.loads(OSM.read_text(encoding="utf-8"))["elements"]
    CACHE.mkdir(parents=True, exist_ok=True)
    low = city_ground.FIRST
    high = low + (city_ground.SIDE - 1) * city_ground.SPACING
    lon, lat = city_ground.lonlat(np.array([low, high, high, low]), np.array([low, low, high, high]))
    poly = " ".join(f"{b:.6f} {a:.6f}" for a, b in zip(lon, lat))
    query = CACHE / "osm_roads.query"
    query.write_text(f'[out:json][timeout:900];\nway["highway"~"^({"|".join(ROAD_KINDS)}|secondary)$"]'
                     f'(poly:"{poly}");\nout geom tags;\n', encoding="utf-8")
    temporary = OSM.with_suffix(".tmp")
    for url in city_parks.OVERPASS:
        result = subprocess.run(["curl", "-sS", "-f", "-m", "900", "-A", "city-map-bake/1.0",
                                 "--data-urlencode", f"data@{query}", url, "-o", str(temporary)])
        if result.returncode == 0:
            temporary.replace(OSM)
            return json.loads(OSM.read_text(encoding="utf-8"))["elements"]
        print(f"overpass {url} failed ({result.returncode})", flush=True)
    raise SystemExit("no Overpass server answered: try again later")


def lanes_of(tags):
    """The Road lane spec of an OpenStreetMap way: travel lanes only (no parking, no
    sidewalks: out of town), widths by its kind; one-way ways all along (or against) it."""
    kind = tags["highway"]
    width = LANE_WIDTH[kind]
    oneway = tags.get("oneway", "no")
    if kind == "motorway" and oneway == "no":
        oneway = "yes"
    try:
        total = max(int(float(str(tags.get("lanes", "")).split(";")[0])), 1)
    except ValueError:
        total = DEFAULT_LANES[kind] * (1 if oneway in ("yes", "-1", "true", "1") else 2)
    if oneway in ("yes", "true", "1"):
        return " ".join([f"T{width:g}>"] * total)
    if oneway == "-1":
        return " ".join([f"T{width:g}<"] * total)
    back = max(total // 2, 1)
    ahead = max(total - back, 1)
    return " ".join([f"T{width:g}<"] * back + [f"T{width:g}>"] * ahead)


def outer_roads(elements, ground):
    """[(name, kind, lanes, [(x, z)...])] of the outer main roads, clipped and joined."""
    runs = []
    for e in elements:
        tags = e.get("tags", {})
        kind = tags.get("highway")
        if kind not in ROAD_KINDS or tags.get("tunnel", "no") not in ("no", "") or "geometry" not in e:
            continue
        lon = np.array([p["lon"] for p in e["geometry"]])
        lat = np.array([p["lat"] for p in e["geometry"]])
        x, z = city_ground.local(lon, lat)
        x, z = np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)
        length = float(np.hypot(np.diff(x), np.diff(z)).sum())
        # Bridges over water (and long viaducts) are the bridge plan's; a short overpass stays.
        if tags.get("bridge", "no") not in ("no", ""):
            row, col = grid_index(x, z)
            if length > BRIDGE_KEEP or ground.water[row, col].any():
                continue
        # Densify, keep the runs on outer land.
        pts = [np.array([x[0], z[0]])]
        for k in range(1, len(x)):
            a, b = np.array([x[k - 1], z[k - 1]]), np.array([x[k], z[k]])
            steps = max(int(np.hypot(*(b - a)) / ROAD_STEP), 1)
            for t in np.linspace(0, 1, steps + 1)[1:]:
                pts.append(a + (b - a) * t)
        pts = np.array(pts)
        row, col = grid_index(pts[:, 0], pts[:, 1])
        keep = ground.outer[row, col]
        start = None
        for k in range(len(pts) + 1):
            if k < len(pts) and keep[k]:
                start = k if start is None else start
            elif start is not None:
                if k - start >= 2:
                    runs.append((tags.get("name") or tags.get("ref") or kind, kind, lanes_of(tags), pts[start:k]))
                start = None
    # Join runs whose ends meet (same name, kind and lanes): one Road per stretch, not per way.
    key = lambda p: (round(float(p[0])), round(float(p[1])))
    joined = True
    while joined:
        joined = False
        ends = {}
        for i, (_, _, _, pts) in enumerate(runs):
            ends.setdefault(key(pts[0]), []).append((i, 0))
            ends.setdefault(key(pts[-1]), []).append((i, 1))
        used = set()
        merged = []
        for i, (name, kind, lanes, pts) in enumerate(runs):
            if i in used:
                continue
            for j, end in ends.get(key(pts[-1]), []):
                if j == i or j in used or end != 0:
                    continue
                other = runs[j]
                if (other[0], other[1], other[2]) == (name, kind, lanes):
                    pts = np.vstack([pts, other[3][1:]])
                    used.add(j)
                    joined = True
                    break
            used.add(i)
            merged.append((name, kind, lanes, pts))
        runs = merged
    out = []
    for name, kind, lanes, pts in runs:
        if float(np.hypot(*np.diff(pts, axis=0).T).sum()) < MIN_ROAD:
            continue
        from shapely.geometry import LineString
        line = LineString(pts).simplify(ROAD_SIMPLIFY)
        out.append((name, kind, lanes, np.array(line.coords)))
    return out


def road_half_width(lanes):
    return sum(float(t[1:].rstrip("<>")) for t in lanes.split()) / 2


def roads_group(roads, ground):
    """The "Outskirts roads" group: a static group of Roads, each with its RoadKit."""
    ET.register_namespace("components", NS)
    group = ET.Element("item", name=ROADS_GROUP, enabled="true", static="true")
    group.append(transform_xml((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    crossable = sum(1 << layer for layer in (CONCRETE, ASPHALT, GRASS, SOIL))
    for index, (name, kind, lanes, pts) in enumerate(roads):
        title = f"{name} {index + 1}"
        item = ET.SubElement(children, "item", name=title, enabled="true")
        item.append(transform_xml((0, 0, 0)))
        comps = ET.SubElement(item, "components")
        ET.SubElement(comps, f"{{{NS}}}SplinePath", {
            "SplinePath.interpolation": "0", "SplinePath.closed": "false", "SplinePath.tension": "0",
            "SplinePath.arcLengthSamplesPerSegment": "4", "SplinePath.includeDisabledPoints": "false"})
        half = road_half_width(lanes)
        ET.SubElement(comps, f"{{{NS}}}Road", {
            "Road.terrainObjectName": "Manhattan terrain", "Road.halfWidth": f"{half:g}",
            "Road.edgeHalfWidth": f"{half + ROAD_EDGE:g}", "Road.strength": "1", "Road.carveDepth": "0.12",
            "Road.layer": str(ASPHALT), "Road.crossableLayers": str(crossable), "Road.sampleSpacing": "2",
            "Road.simplifyTolerance": "0.05", "Road.lanes": lanes, "Road.softEdge": f"{ROAD_EDGE:g}",
            "Road.wear": f"{ROAD_WEAR:g}", "Road.curbs": "false"})
        kit = ET.SubElement(comps, f"{{{NS}}}RoadKit", {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET})
        rows = ET.SubElement(kit, "RoadKit.rows")
        for row in apocalypse_road_kit.rows(lanes, False, title, OUTSKIRTS_DENSITY):
            ET.SubElement(rows, "item", row)
        points = ET.SubElement(item, "children")
        ys = bilinear(ground.h, pts[:, 0], pts[:, 1])
        for k, ((x, z), y) in enumerate(zip(pts, ys)):
            point = ET.SubElement(points, "item", name=f"Point {k + 1}", enabled="true")
            point.append(transform_xml((round(float(x), 3), round(float(y), 3), round(float(z), 3))))
            ET.SubElement(point, "components")
            ET.SubElement(point, "children")
    return group


def transform_xml(position):
    t = ET.Element("transform")
    for name, value in (("position", position), ("rotation", (0, 0, 0)), ("scale", (1, 1, 1))):
        ET.SubElement(t, f"Transform.{name}", _arrayEncoding="spaceSeparatedNumbers").text = " ".join(
            f"{v:g}" for v in value)
    return t


def road_mask(roads):
    """Vertices within an outer road's half-width + ROAD_CLEAR of its centre line."""
    n = city_ground.SIDE
    mask = np.zeros((n, n), dtype=bool)
    for _, _, lanes, pts in roads:
        reach = road_half_width(lanes) + ROAD_CLEAR
        for a, b in zip(pts[:-1], pts[1:]):
            r0, c0 = grid_index(min(a[0], b[0]) - reach, min(a[1], b[1]) - reach)
            r1, c1 = grid_index(max(a[0], b[0]) + reach, max(a[1], b[1]) + reach)
            rows, cols = np.arange(r0, r1 + 1), np.arange(c0, c1 + 1)
            zz = (city_ground.FIRST + rows * city_ground.SPACING)[:, None]
            xx = (city_ground.FIRST + cols * city_ground.SPACING)[None, :]
            ab = b - a
            t = np.clip(((xx - a[0]) * ab[0] + (zz - a[1]) * ab[1]) / max(float(ab @ ab), 1e-9), 0.0, 1.0)
            near = np.hypot(xx - (a[0] + ab[0] * t), zz - (a[1] + ab[1] * t)) <= reach
            mask[r0:r1 + 1, c0:c1 + 1] |= near
    return mask


# --- paint ---------------------------------------------------------------------------

def repaint(planes, lushness, ground, plains, rng):
    """Outer vertices: forest floor or plain grass in the river bed's leftover share."""
    n = city_ground.SIDE
    vary = noise((n, n), 64, rng)
    for r0 in range(0, n, 512):
        s = slice(r0, min(r0 + 512, n))
        outer = ground.outer[s]
        bed = planes[RIVER_BED][s].astype(np.float32)
        rest = 255.0 - bed
        grass_share = np.where(plains[s], PLAIN_GRASS,
                               np.clip(FLOOR_GRASS + (vary[s] - 0.5) * 2 * FLOOR_VARIATION, 0.0, 1.0))
        grass = np.rint(rest * grass_share)
        soil = rest - grass
        for layer, value in ((GRASS, grass), (SOIL, soil), (CONCRETE, 0.0), (ASPHALT, 0.0)):
            plane = planes[layer][s]
            plane[outer] = np.broadcast_to(value, plane.shape)[outer].astype(np.uint8)
        lush = lushness[s]
        lush[outer] = np.maximum(lush[outer], np.uint8(round(OUTER_LUSHNESS * 255)))


# --- placements ----------------------------------------------------------------------

def pick(table, rng, count):
    names = list(table)
    weights = np.array([table[k][0] for k in names], dtype=np.float64)
    choice = rng.choice(len(names), size=count, p=weights / weights.sum())
    lo = np.array([table[k][1] for k in names])[choice]
    hi = np.array([table[k][2] for k in names])[choice]
    return [names[c] for c in choice], lo + (hi - lo) * rng.random(count)


def scatter(region, density, rng, grid=TREE_GRID, jitter=TREE_JITTER):
    """Points (x, z) on a jittered grid over a vertex mask, kept with probability density x cell
    area (density: a number, or an array over the mask's vertices)."""
    n = city_ground.SIDE
    step = grid / city_ground.SPACING
    rows = np.arange(0, n, step)
    cols = np.arange(0, n, step)
    rr, cc = np.meshgrid(rows, cols, indexing="ij")
    x = city_ground.FIRST + cc.ravel() * city_ground.SPACING + rng.uniform(-jitter, jitter, rr.size)
    z = city_ground.FIRST + rr.ravel() * city_ground.SPACING + rng.uniform(-jitter, jitter, rr.size)
    row, col = grid_index(x, z)
    inside = region[row, col]
    x, z, row, col = x[inside], z[inside], row[inside], col[inside]
    chance = (density[row, col] if isinstance(density, np.ndarray) else density) * grid * grid
    keep = rng.random(x.size) < chance
    return x[keep], z[keep]


def placements(ground, plains, roads_clear, rng):
    """{layer: [(asset, (x, y, z), yaw, scale, stretch)]} for the belt (world x, z)."""
    n = city_ground.SIDE
    open_ground = plains | roads_clear | ~ground.outer
    coarse = 4
    edge_dist = np.repeat(np.repeat((ndimage.distance_transform_edt(~open_ground[::coarse, ::coarse])
                                     * city_ground.SPACING * coarse).astype(np.float32), coarse, 0), coarse, 1)[:n, :n]
    woods = ground.belt & ~plains & ~roads_clear
    edge = woods & (edge_dist <= EDGE)
    inner = woods & ~edge
    clump = noise((n, n), 40, rng)          # clearings and thickets
    out = {FOREST: [], UNDERGROWTH: [], MEADOW: []}

    def add(layer, xs, zs, table, sink=0.0, steep=None):
        if not len(xs):
            return
        slope = ground.slope_at(xs, zs)
        ok = slope <= (steep if steep is not None else TREE_SLOPE)
        xs, zs = xs[ok], zs[ok]
        ys = bilinear(ground.h, xs, zs) - sink
        if isinstance(table, tuple):                      # (broadleaf, conifers) by height
            height = ys + sink
            share = np.clip((height - CONIFER_HEIGHT[0]) / (CONIFER_HEIGHT[1] - CONIFER_HEIGHT[0]), 0, 1) * CONIFER_SHARE
            conifer = rng.random(xs.size) < share
            names_b, scales_b = pick(table[0], rng, xs.size)
            names_c, scales_c = pick(table[1], rng, xs.size)
            names = [c if k else b for b, c, k in zip(names_b, names_c, conifer)]
            scales = np.where(conifer, scales_c, scales_b)
        else:
            names, scales = pick(table, rng, xs.size)
        yaws = rng.random(xs.size) * 360.0
        for name, x, y, z, yaw, scale in zip(names, xs, ys, zs, yaws, scales):
            out[layer].append((f"{WOODLAND}{name}.prefab", (float(x), float(y), float(z)), float(yaw),
                               round(float(scale), 3), (1.0, 1.0, 1.0)))

    density = (TREE_DENSITY * (0.45 + 1.1 * clump)).astype(np.float32)
    add(FOREST, *scatter(inner, density, rng), (BROADLEAF, CONIFERS), TREE_SINK)
    add(FOREST, *scatter(edge, EDGE_TREE_DENSITY, rng, 6.0, 1.4), (EDGE_TREES, CONIFERS), TREE_SINK)
    del density
    add(UNDERGROWTH, *scatter(inner, BUSH_DENSITY, rng, 12.0, 4.0), BUSHES, 0.05)
    add(UNDERGROWTH, *scatter(edge, EDGE_BUSH_DENSITY, rng, 5.0, 2.0), BUSHES, 0.05)
    add(UNDERGROWTH, *scatter(inner, LITTER_DENSITY, rng, 25.0, 9.0), LITTER, 0.1, steep=30.0)
    belt_plains = plains & ground.belt & ~roads_clear
    add(MEADOW, *scatter(belt_plains, MEADOW_DENSITY, rng, 4.0, 1.6), MEADOW_PATCHES, 0.0, steep=20.0)
    add(FOREST, *scatter(belt_plains, LONE_TREE_DENSITY, rng, 40.0, 15.0), BROADLEAF, TREE_SINK)
    return out


def templates():
    common = {"type": "TerrainObjectLayer", "colliderCellSize": 128.0, "colliderCellRadius": 1, "allowStretch": False}
    return {
        FOREST: common | {"layerName": FOREST, "farObjects": True, "viewDistance": 900.0, "lod1Distance": 60.0,
                          "lod2Distance": 300.0, "lodReferenceHeight": 20.0, "shadowDistance": 200.0,
                          "farShadowDistance": 900.0, "shadowFadeWidth": 100.0, "shadowLod": 1, "farImpostors": True,
                          "farImpostorDistance": 4000.0},
        UNDERGROWTH: common | {"layerName": UNDERGROWTH, "farObjects": False, "viewDistance": 260.0,
                               "lod1Distance": 35.0, "lod2Distance": 110.0, "shadowDistance": 80.0,
                               "shadowFadeWidth": 30.0, "shadowLod": 1, "farImpostors": False},
        MEADOW: common | {"layerName": MEADOW, "farObjects": False, "viewDistance": 110.0, "lod1Distance": 14.0,
                          "lod2Distance": 40.0, "shadowDistance": 0.0, "farImpostors": False, "snapToGround": True},
    }


def layer_settings(text):
    """The scene's TerrainManager.objectLayerSettings with this script's layers (replaced)."""
    end = text.index("</TerrainManager.objectLayerSettings>")
    start = text.index("<TerrainManager.objectLayerSettings")
    block = text[start:end]
    for name in templates():
        block = re.sub(rf'\s*<item name="{name}">.*?</item>', "", block, flags=re.S)
    indent = "            "
    for name, t in templates().items():
        flag = lambda key: "true" if t.get(key, False) else "false"
        block += (
            f'\n{indent}<item name="{name}">\n{indent}  <settings viewDistance="{t["viewDistance"]:g}" '
            f'lod1Distance="{t["lod1Distance"]:g}" lod2Distance="{t["lod2Distance"]:g}" lodHysteresis="0.75" '
            f'lodReferenceHeight="{t.get("lodReferenceHeight", 0):g}" screenLodSelection="false" '
            f'screenLod1Pixels="300" screenLod2Pixels="80" shadowDistance="{t["shadowDistance"]:g}" '
            f'farShadowDistance="{t.get("farShadowDistance", 0):g}" shadowFadeWidth="{t.get("shadowFadeWidth", 1):g}" '
            f'shadowLod="{t.get("shadowLod", -1):g}" farObjects="{flag("farObjects")}" '
            f'farImpostors="{flag("farImpostors")}" farImpostorDistance="{t.get("farImpostorDistance", 4000):g}" '
            f'keepLodDetail="false" snapToGround="{1 if t.get("snapToGround") else 0}" conformToGround="0" '
            f'detailLayer="{"Trees" if name == FOREST else "Grass" if name == MEADOW else "Props"}">\n'
            f'{indent}    <components _arrayEncoding="spaceSeparatedNumbers"></components>\n'
            f'{indent}  </settings>\n{indent}</item>')
    return text[:start] + block + "\n          " + text[end:]


def replace_roads_group(text, group):
    """The scene with its "Outskirts roads" group replaced (or added after the city's streets)."""
    ET.indent(group, "  ")
    existing = re.search(rf'\n(\s*)<item name="{ROADS_GROUP}"[^>]*>.*?\n\1</item>', text, re.S)
    if existing:
        indent = existing.group(1)
        start, end = existing.start(), existing.end()
    else:
        streets = re.search(r'\n(\s*)<item name="Streets"[^>]*>.*?\n\1</item>', text, re.S)
        assert streets, "no Streets group"
        indent = streets.group(1)
        start = end = streets.end()
    xml = ET.tostring(group, encoding="unicode").replace("ns0:", "components:").replace(
        'xmlns:components="urn:engine-components" ', "")
    xml = re.sub(r' xmlns:\w+="urn:engine-components"', "", xml)
    xml = "\n".join(indent + line for line in xml.split("\n"))
    return text[:start] + "\n" + xml + text[end:]


def apply(text, refresh=False, dry=False):
    """Paint, layers and roads for the outer land; returns (scene text, report). dry: only
    the report of the masks, plains and roads (nothing laid out or written)."""
    rng = np.random.default_rng(SEED)
    planes, lushness = read_paint()
    ground = Ground(text, planes)
    plains, chosen = ground.plains(rng)
    roads = outer_roads(fetch_roads(refresh), ground)
    km2 = lambda mask: round(float(mask.sum()) * city_ground.SPACING ** 2 / 1e6, 1)
    report = {"outer land km2": km2(ground.outer), "belt km2": km2(ground.belt), "plains km2": km2(plains),
              "plains": [(round(x), round(z), round(r)) for x, z, r in chosen], "roads": len(roads),
              "road km": round(sum(float(np.hypot(*np.diff(p, axis=0).T).sum()) for _, _, _, p in roads) / 1000, 1)}
    if dry:
        return text, report
    clear = road_mask(roads)
    repaint(planes, lushness, ground, plains, rng)
    write_paint(planes, lushness)
    del planes, lushness
    laid = placements(ground, plains, clear, rng)
    header, existing, cells = toa.read(ARCHIVE)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    ours = set(templates())
    kept = {cell: [entry for entry in entries if entry[0] not in ours] for cell, entries in cells.items()}
    per_cell = {}
    for layer, items in laid.items():
        for asset, (x, y, z), yaw, scale, stretch in items:
            cx, cz = math.floor(x / span_x), math.floor(z / span_z)
            if max(abs(cx), abs(cz)) > header["extent"]:
                continue
            per_cell.setdefault((cx, cz), {}).setdefault(layer, []).append(
                (asset, (x - cx * span_x, y, z - cz * span_z), yaw, scale, stretch))
    for cell, layers in per_cell.items():
        kept.setdefault(cell, []).extend((layer, items, False) for layer, items in layers.items())
    layer_templates = [(name, t) for name, t in existing if name not in ours] + list(templates().items())
    toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, kept)
    report |= {layer.lower(): len(items) for layer, items in laid.items()}
    text = layer_settings(text)
    text = replace_roads_group(text, roads_group(roads, ground))
    return text, report


if __name__ == "__main__":
    raw = SCENE.read_bytes().decode("utf-8")
    crlf = "\r\n" in raw
    dry = "--dry" in sys.argv[1:]
    scene_text, result = apply(raw.replace("\r\n", "\n"), "--refresh" in sys.argv[1:], dry)
    if not dry:
        SCENE.write_bytes((scene_text.replace("\n", "\r\n") if crlf else scene_text).encode("utf-8"))
    print(json.dumps(result, indent=1))
