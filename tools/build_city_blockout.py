"""Builds the Manhattan blockout scene from NYC open data: every building as
boxes at its surveyed roof height, on the DEM terrain from tools/city_ground.py.

Writes
  Engine/Core/Assets/City/Manhattan/Blockout/box_<tone>.mesh         unit box, pivot at its base centre
  Engine/Core/Assets/City/Manhattan/Prefabs/BlockoutBox_<Tone>.prefab the box per facade tone
  Engine/Core/Assets/City/Manhattan/Blockout/Special/<bin>.mesh      special buildings, true footprint
  Engine/Core/Assets/City/Manhattan/Materials/blockout*.material     untextured, vertex-coloured
  Engine/Core/Assets/City/Manhattan/source.json                      data sources, counts, origin
  Engine/Core/Assets/City/Manhattan/buildings.records                one record per building (binary asset)
  Engine/Core/Assets/City/Manhattan/Terrain/world.objects            the streamed Buildings layer per cell
  Engine/Core/Assets/Scenes/City/manhattan_blockout.scene

Data (cached in .local/city, fetched when missing; --refresh fetches again)
  NYC Open Data "Building Footprints" (5zhs-2jue): polygons with height_roof (ft).
    Manhattan = base_bbl starting with 1 (45,171 footprints on 2026-11-30).
  NYC Open Data "Borough Boundaries" (gthc-hcne, water-clipped): the shoreline.
  NYC Open Data "Centerline" (inkn-q76z): street centrelines for the camera routes.
  The footprints' tax lots (bin -> mappluto_bbl, same dataset) and MapPLUTO
    (64uk-42ks, NYC Department of City Planning): land use, building class,
    floors, year built, historic district per lot, joined on BBL.

Buildings (see .md/todo.md, "Buildings: layers, LOD and kits"):
  - Ordinary buildings are placements of one box prefab per tone, each
    stretched (Placement::stretch) to the footprint's rotated box and the roof
    height. A footprint that fills less than ONE_BOX_FILL of its rotated box
    is split into up to MAX_BOXES non-overlapping boxes covering it. Every
    placement is selectable and movable in the editor (the layers allow
    stretching); layers draw them instanced.
  - Streaming (stage 4): buildings up to SKYLINE_HEIGHT are the "Buildings"
    layer of the TerrainManager's cells, read from its object archive
    (world.objects, exact positions) as cells load, with streamed colliders;
    beyond the loaded cells its far blocks draw them out to FAR_BUILDING_CELLS.
    Taller buildings (and the few beyond the terrain's cells) are the
    "Skyline buildings" scene layer, always loaded and drawn to the far clip.
  - Records (stage 4): buildings.records holds one record per building (BIN,
    BBL, footprint, heights, MapPLUTO class, land use, year, floors, style
    kit, damage state, its boxes and layer or its special object). The scene's
    "Building records" object (CityBuildingRecords) reads it and keeps the
    editor's per-building edits, which a rebuild carries over.
  - Special buildings (containing a point in LANDMARKS, up to SPECIAL_HEIGHT m:
    the Flatiron Building, Grand Central) are separate objects with their true
    extruded footprint, to be replaced by detailed models later. Taller ones
    (every tower over 200 m, landmark or not) were special too until 2026-12-08;
    they are skyline boxes now, assembled from the tower kits like the others
    (tools/city_building_archive.py).
  - Later stages replace the boxes with repeatable kit building prefabs.

Camera routes (ROUTES): a closed SplinePath along the named streets plus a
"Path camera <name>" (PathCamera, takes over the view on Play). Capture a drive:
  GameBackendCapture --backend vulkan --scene Engine/Core/Assets/Scenes/City/manhattan_blockout.scene     --route "Midtown loop" --route-speed 15 --capture-every 4 --capture-async ...

Coordinates: city_ground.py's frame: a local tangent plane at ORIGIN
(Manhattan's reference point, Central Park), metres, turned 28.9 degrees so
+z runs up the avenues and +x across them, +y up (NAVD88 metres); under 0.1%
error over the island. The ground is the TerrainManager's terrain from
city_ground.py (run it first): each building stands on the lowest ground
along its footprint, its roof at the surveyed ground elevation plus roof
height; viewpoint and route heights are above the ground there.

Deterministic for a given data snapshot. Re-running replaces the outputs.
Usage: python tools/build_city_blockout.py [--refresh]
Order: tools/city_ground.py (terrain heights), tools/city_streets.py (paint,
street trails), then this script (it adds the Streets group and paint layers
city_streets.py made).
"""

import argparse
import datetime
import json
import math
import struct
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
import shapely

import city_ground
import city_streets
from shapely.geometry import shape

import scene_static
import woodland_assets as wa
import building_materials

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
CITY = ASSETS / "City" / "Manhattan"
BLOCKOUT = CITY / "Blockout"
MATERIAL = CITY / "Materials" / "blockout.material"
SCENE = ASSETS / "Scenes" / "City" / "manhattan_blockout.scene"
TEMPLATE = ASSETS / "Scenes" / "terrain" / "landscape_demo.scene"
CACHE = ROOT / ".local" / "city"

FOOTPRINTS = "https://data.cityofnewyork.us/resource/5zhs-2jue.json"
BOUNDARIES = "https://data.cityofnewyork.us/resource/gthc-hcne.geojson"
CENTERLINES = "https://data.cityofnewyork.us/resource/inkn-q76z.json"

# Camera routes along street centrelines (NYC Street Centerline, CSCL), as
# name: closed loop of street names, each crossing the next (names as the
# dataset spells them). Eye ROUTE_HEIGHT m above the road, ROUTE_SPEED m/s.
ROUTES = {
    "Midtown loop": ["7 AVE", "CENTRAL PARK S", "5 AVE", "W  42 ST"],
}
ROUTE_HEIGHT = 1.7             # an average adult's eye height
# Copies of a route flown at a fixed height (m above datum), for far-LOD checks and benches
# (GameBackendCapture --route "Midtown high loop" --route-speed 40). Their path cameras do not
# take over on Play. name: (route, height, speed m/s).
ROUTE_VARIANTS = {
    "Midtown high loop": ("Midtown loop", 200.0, 40.0),
}
ROUTE_SPEED = 5.0              # a running pace (walking is some 1.4)
ROUTE_STEP = 40.0              # control point spacing along a street, metres
PAGE = 5000

ORIGIN = city_ground.ORIGIN    # lat, lon: Manhattan's reference point (Central Park)
FEET = 0.3048
SIMPLIFY = 0.5                 # footprint outline tolerance, metres
MIN_AREA = 15.0
MIN_HEIGHT = 2.0
ONE_BOX_FILL = 0.85            # footprint share of its rotated box drawn as one box
MAX_BOXES = 8                  # boxes per footprint at most
BOX_COVER = 0.92               # stop splitting once this share of the footprint is covered
MIN_BOX_AREA = 6.0             # m2; smaller leftover pieces are dropped
GRID_CELLS = 48                # split grid resolution along the footprint's longer side
ROOF_JITTER = 0.3              # m; per-building roof offset against coplanar overlaps
SPECIAL_HEIGHT = 200.0         # landmarks up to this height become separate objects (taller: boxes, assembled)
# Separate objects whatever their height: name, a point inside (lat, lon).
LANDMARKS = [
    ("Empire State Building", (40.74844, -73.98566)),
    ("Chrysler Building", (40.75162, -73.97545)),
    ("One World Trade Center", (40.71274, -74.01338)),
    ("30 Rockefeller Plaza", (40.75926, -73.97933)),
    ("Flatiron Building", (40.74111, -73.98972)),
    ("Grand Central Terminal", (40.75273, -73.97723)),
]
BUILDINGS_LAYER = "Buildings"   # streamed on the terrain cells (object archive)
SKYLINE_LAYER = "Skyline buildings"   # a scene object: always loaded, drawn to the far clip
SKYLINE_HEIGHT = 60.0          # m; taller ordinary buildings are in the skyline layer
COLLIDER_CELL = 128.0          # m; box colliders exist in the camera's square and the 8 around it
COLLIDER_RADIUS = 1
FAR_BUILDING_CELLS = 48        # TerrainManager.farObjectRadius: far blocks draw the streamed boxes to 6.1 km
OBJECT_ARCHIVE = city_ground.TERRAIN / "world.objects"
RECORDS = CITY / "buildings.records"
RECORDS_NAME = "Building records"
REFERENCE = CACHE / "buildings_reference.json"   # the unsplit placements, for .local/tests/CityBuildingsTests
MAPPLUTO = "https://data.cityofnewyork.us/resource/64uk-42ks.json"
FLOOR_HEIGHT = 3.5             # m; floors estimated from the roof height where MapPLUTO has none
# Style kits (todo.md "Buildings: layers, LOD and kits") and damage states
# (stage 10), as the records and the editor's building inspector name them.
STYLE_KITS = ["Brick tenement walk-up", "Brownstone / row house", "Pre-war elevator apartment",
              "Cast-iron / loft", "Shopfront ground floors", "Art deco tower", "Post-war brick",
              "Glass curtain wall", "Institutional / religious", "Industrial / garage"]
DAMAGE_STATES = ["Intact", "Damaged", "Gutted", "Partly collapsed", "Collapsed"]
WATER_LEVEL = city_ground.WATER_LEVEL
BASE_SINK = 0.3                # m: building walls reach this far below the lowest ground of their footprint
PIER_DEPTH = 1.0               # m below the water at most (buildings on piers)
TERRAIN_NAME = "Manhattan terrain"

# Viewpoints: name, eye (lat, lon, height), target (lat, lon, height).
VIEWS = [
    ("Harbor", (40.6960, -74.0210, 90), (40.7150, -74.0080, 160)),
    # Times Square, 24 m from the nearest footprint, looking up the avenue grid (29 deg east of north).
    ("Times Square street", (40.75854, -73.98526, 1.7), (40.76645, -73.97951, 60)),
    ("Hudson overlook", (40.7560, -74.0260, 60), (40.7560, -73.9850, 150)),
    ("Uptown aerial", (40.8350, -73.9300, 700), (40.7400, -73.9900, 0)),
]
START = VIEWS[0]

def local(lon, lat):
    """Degrees to city-frame metres (x across the avenues, z up them; city_ground.py)."""
    return city_ground.local(lon, lat)


GROUND = None   # city_ground.Ground, loaded in main


def surface(x, z):
    """The ground, or the water where the ground is below it."""
    return max(float(GROUND.at(x, z)), city_ground.WATER_LEVEL)


def world(lat, lon, height):
    """A point `height` m above the ground (or the water) there."""
    x, z = local(lon, lat)
    return float(x), surface(x, z) + float(height), float(z)


# --- data ------------------------------------------------------------------------

def curl(url, params, out):
    args = ["curl", "-sS", "-f", "-m", "600", "-G", url, "-o", str(out)]
    for key, value in params.items():
        args += ["--data-urlencode", f"{key}={value}"]
    subprocess.run(args, check=True)


def fetch(refresh):
    CACHE.mkdir(parents=True, exist_ok=True)
    pages = CACHE / "pages"
    pages.mkdir(exist_ok=True)
    boundary = CACHE / "manhattan_boundary.geojson"
    if refresh or not boundary.exists():
        curl(BOUNDARIES, {"$where": "boroname='Manhattan'"}, boundary)
    records, page = [], 0
    while True:
        path = pages / f"p{page}.json"
        if refresh or not path.exists():
            curl(FOOTPRINTS, {
                "$where": "starts_with(base_bbl,'1')", "$order": "objectid",
                "$limit": PAGE, "$offset": page * PAGE,
                "$select": "the_geom,bin,height_roof,ground_elevation,construction_year,feature_code",
            }, path)
        batch = json.loads(path.read_text(encoding="utf-8"))
        records += batch
        if len(batch) < PAGE:
            break
        page += 1
    island = shape(json.loads(boundary.read_text(encoding="utf-8"))["features"][0]["geometry"])
    join_mappluto(records, refresh)
    return records, island


def fetch_pages(url, params, folder, refresh):
    """Every row of a Socrata query, PAGE rows a file, cached in `folder`."""
    folder.mkdir(parents=True, exist_ok=True)
    rows, page = [], 0
    while True:
        path = folder / f"p{page}.json"
        if refresh or not path.exists():
            curl(url, {**params, "$limit": PAGE, "$offset": page * PAGE}, path)
        batch = json.loads(path.read_text(encoding="utf-8"))
        rows += batch
        if len(batch) < PAGE:
            return rows
        page += 1


def join_mappluto(records, refresh):
    """Adds each footprint's tax lot (BBL) and its MapPLUTO lot data (land use,
    building class, floors, year built, historic district, landmark, address)
    as r["bbl"] and r["pluto"]. The footprints' BBLs come from a separate small
    query (bin -> mappluto_bbl), so the cached footprint pages stay as they are."""
    lots = fetch_pages(FOOTPRINTS, {"$where": "starts_with(base_bbl,'1')", "$order": "objectid",
                                    "$select": "bin,base_bbl,mappluto_bbl"}, CACHE / "bbl", refresh)
    bbl_of = {}
    for row in lots:
        bbl = row.get("mappluto_bbl") or row.get("base_bbl")
        if row.get("bin") and bbl:
            bbl_of.setdefault(str(row["bin"]), str(int(float(bbl))))
    pluto = {}
    for row in fetch_pages(MAPPLUTO, {"$where": "borough='MN'", "$order": "bbl",
                                      "$select": "bbl,landuse,bldgclass,numfloors,yearbuilt,histdist,landmark,address"},
                           CACHE / "mappluto", refresh):
        if row.get("bbl"):
            pluto[str(int(float(row["bbl"])))] = row
    for r in records:
        r["bbl"] = bbl_of.get(str(r.get("bin") or ""), "")
        r["pluto"] = pluto.get(r["bbl"])


def project(geometry):
    return shapely.transform(geometry, lambda c: np.stack(local(c[:, 0], c[:, 1]), axis=1))


# --- geometry --------------------------------------------------------------------

def hash01(*values):
    h = 2166136261
    for v in values:
        for b in struct.pack("<d", float(v)):
            h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h / 0xFFFFFFFF


# Facade tones of the box prefabs (material base colours; the box's vertex
# colours add a darker base and roof).
TONES = {
    "Brick": (0.58, 0.45, 0.38),
    "Stone": (0.64, 0.61, 0.55),
    "Concrete": (0.52, 0.52, 0.50),
    "Glass": (0.43, 0.48, 0.53),
}


def tone_for(height, year, seed):
    """Older low-rise brick or stone, towers and recent high-rise glass,
    the rest concrete or stone."""
    t = hash01(seed)
    if year and year < 1940 and height < 40:
        return "Brick" if t < 0.65 else "Stone"
    if height > 120 or (year >= 1980 and height > 60):
        return "Glass" if t < 0.75 else "Concrete"
    return "Concrete" if t < 0.6 else "Stone"


class Builder:
    """Indexed triangle lists in numpy chunks; writes the native .mesh format."""

    def __init__(self):
        self.parts = []   # (positions, normals, tangents, colors, indices)
        self.count = 0

    def add(self, p, n, t, c, idx):
        self.parts.append((p, n, t, c, idx + self.count))
        self.count += len(p)

    @property
    def triangles(self):
        return sum(len(part[4]) for part in self.parts)

    def write(self, path):
        p = np.concatenate([x[0] for x in self.parts])
        n = np.concatenate([x[1] for x in self.parts])
        t = np.concatenate([x[2] for x in self.parts])
        c = np.concatenate([x[3] for x in self.parts])
        idx = np.concatenate([x[4] for x in self.parts]).astype(np.uint32)
        # Every triangle faces along its vertices' normal (front faces are the
        # ones whose (b-a)x(c-a) points out, as in Assets/Mesh/cube.obj).
        a, b, cc = p[idx[:, 0]], p[idx[:, 1]], p[idx[:, 2]]
        facing = np.einsum("ij,ij->i", np.cross(b - a, cc - a), n[idx[:, 0]])
        if np.any(facing < -1e-6):
            raise ValueError(f"{path}: {np.sum(facing < -1e-6)} triangles wound inward")
        uv = np.stack([p[:, 0] + p[:, 2], p[:, 1]], axis=1) / 4.0   # world-scale, for later facades
        data = np.zeros((len(p), wa.VERTEX_FLOATS), dtype=np.float32)
        data[:, 0:3] = p
        data[:, 3:6] = n
        data[:, 6:8] = uv
        data[:, 8:12] = t
        data[:, 12:14] = uv
        data[:, 14:17] = c
        # Alpha: walls 1, roofs 0 (Material::vertexAlphaMasksTextures: the
        # facade texture on the walls only).
        data[:, 17] = (np.abs(n[:, 1]) < 0.5).astype(np.float32)
        data[:, 34:36] = uv        # uvChannels[0]
        data[:, 38:40] = uv        # uvChannels[1]
        if not np.all(np.isfinite(data)):
            raise ValueError(f"non-finite vertex data in {path}")
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "wb") as f:
            f.write(struct.pack("<4I", wa.NATIVE_MESH_MAGIC, wa.NATIVE_MESH_VERSION, len(p), idx.size))
            f.write(data.tobytes())
            f.write(idx.reshape(-1).tobytes())
        return len(p), len(idx)


def add_walls(builder, ring, bottom, top, color, shade_base=0.72):
    """Vertical quads along a ring oriented with the solid on its left
    (shapely sign=1 orientation), facing out."""
    q = np.asarray(ring)[:, :2]
    p0, p1 = q[:-1], q[1:]
    d = p1 - p0
    length = np.linalg.norm(d, axis=1)
    keep = length > 1e-3
    p0, p1, d, length = p0[keep], p1[keep], d[keep], length[keep]
    if not len(p0):
        return
    m = len(p0)
    normal = np.stack([d[:, 1], np.zeros(m), -d[:, 0]], axis=1) / length[:, None]
    tangent = np.concatenate([np.stack([d[:, 0], np.zeros(m), d[:, 1]], axis=1) / length[:, None],
                              np.ones((m, 1))], axis=1)
    A = np.stack([p0[:, 0], np.full(m, bottom), p0[:, 1]], axis=1)
    B = np.stack([p1[:, 0], np.full(m, bottom), p1[:, 1]], axis=1)
    C = np.stack([p1[:, 0], np.full(m, top), p1[:, 1]], axis=1)
    D = np.stack([p0[:, 0], np.full(m, top), p0[:, 1]], axis=1)
    positions = np.stack([A, B, C, D], axis=1).reshape(-1, 3)
    normals = np.repeat(normal, 4, axis=0)
    tangents = np.repeat(tangent, 4, axis=0)
    colors = np.tile(np.array(color), (4 * m, 1))
    colors[0::4] *= shade_base
    colors[1::4] *= shade_base
    base = np.arange(m) * 4
    idx = np.concatenate([np.stack([base, base + 2, base + 1], axis=1),
                          np.stack([base, base + 3, base + 2], axis=1)])
    builder.add(positions, normals, tangents, colors, idx)


def add_cap(builder, polygon, y, color):
    """Flat, upward-facing triangulation of a polygon (holes kept)."""
    tris = shapely.get_parts(shapely.constrained_delaunay_triangles(polygon))
    if not len(tris):
        return
    coords = shapely.get_coordinates(shapely.get_exterior_ring(tris)).reshape(-1, 4, 2)[:, :3]
    a, b, c = coords[:, 0], coords[:, 1], coords[:, 2]
    # Upward in (east, up, north): (b-a)x(c-a) has y = dz1*dx2 - dx1*dz2.
    up = (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0]) - (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1])
    flip = up < 0
    b2 = np.where(flip[:, None], c, b)
    c2 = np.where(flip[:, None], b, c)
    corners = np.stack([a, b2, c2], axis=1).reshape(-1, 2)
    # The triangulation reuses the outline's points: share them.
    points, idx = np.unique(corners, axis=0, return_inverse=True)
    m = len(points)
    positions = np.stack([points[:, 0], np.full(m, y), points[:, 1]], axis=1)
    normals = np.tile([0.0, 1.0, 0.0], (m, 1))
    tangents = np.tile([1.0, 0.0, 0.0, 1.0], (m, 1))
    colors = np.tile(np.array(color), (m, 1))
    builder.add(positions, normals, tangents, colors, idx.reshape(-1, 3))


def polygons(geometry):
    return [g for g in shapely.get_parts(geometry) if isinstance(g, shapely.Polygon) and not g.is_empty]


# --- buildings -------------------------------------------------------------------

def largest_rectangle(grid):
    """(row0, row1, col0, col1) of the largest all-True rectangle, inclusive."""
    rows, cols = grid.shape
    heights = np.zeros(cols, dtype=np.int32)
    best, found = 0, None
    for r in range(rows):
        heights = np.where(grid[r], heights + 1, 0)
        row = heights.tolist() + [0]
        stack = []
        for c, h in enumerate(row):
            start = c
            while stack and stack[-1][1] >= h:
                start, top = stack.pop()
                area = top * (c - start)
                if area > best:
                    best, found = area, (r - top + 1, r, start, c - 1)
            stack.append((start, h))
    return found


def footprint_boxes(geometry):
    """Boxes (centre x, centre z, width, depth, unit width axis) covering a
    footprint: its rotated bounding box when the footprint fills enough of it,
    else up to MAX_BOXES non-overlapping boxes on a grid in that box's frame."""
    corners = shapely.get_coordinates(geometry.minimum_rotated_rectangle)[:4]
    edge_u, edge_v = corners[1] - corners[0], corners[2] - corners[1]
    width, depth = float(np.linalg.norm(edge_u)), float(np.linalg.norm(edge_v))
    if width < 1e-3 or depth < 1e-3:
        return []
    axis_u, axis_v = edge_u / width, edge_v / depth
    centre = corners.mean(axis=0)
    if geometry.area >= ONE_BOX_FILL * width * depth:
        return [(centre[0], centre[1], width, depth, axis_u)]
    step = max(0.5, max(width, depth) / GRID_CELLS)
    nu, nv = max(1, math.ceil(width / step)), max(1, math.ceil(depth / step))
    u = (np.arange(nu) - (nu - 1) / 2) * step
    v = (np.arange(nv) - (nv - 1) / 2) * step
    uu, vv = np.meshgrid(u, v)
    px = centre[0] + uu * axis_u[0] + vv * axis_v[0]
    pz = centre[1] + uu * axis_u[1] + vv * axis_v[1]
    occupied = shapely.contains_xy(geometry, px, pz)
    total = int(occupied.sum())
    boxes, covered = [], 0
    while total and len(boxes) < MAX_BOXES and covered < BOX_COVER * total:
        found = largest_rectangle(occupied)
        if not found:
            break
        r0, r1, c0, c1 = found
        cells = (r1 - r0 + 1) * (c1 - c0 + 1)
        if cells * step * step < MIN_BOX_AREA:
            break
        occupied[r0:r1 + 1, c0:c1 + 1] = False
        covered += cells
        cu = (-(nu - 1) / 2 + (c0 + c1) / 2) * step
        cv = (-(nv - 1) / 2 + (r0 + r1) / 2) * step
        point = centre + cu * axis_u + cv * axis_v
        boxes.append((point[0], point[1], (c1 - c0 + 1) * step, (r1 - r0 + 1) * step, axis_u))
    return boxes


def yaw_degrees(axis_u):
    """Placement yaw that turns the prefab's +x onto axis_u (east, north):
    the engine turns +x to (cos a, 0, -sin a) (glm::angleAxis about +y)."""
    return math.degrees(math.atan2(-axis_u[1], axis_u[0]))


BOX_COLLIDER = (
    '      <components:PrimitiveObjectCollider PrimitiveObjectCollider.collisionEnabled="true" '
    'PrimitiveObjectCollider.shape="Box" PrimitiveObjectCollider.bendGrass="false">\n'
    '        <PrimitiveObjectCollider.center _arrayEncoding="spaceSeparatedNumbers">0 0.5 0</PrimitiveObjectCollider.center>\n'
    '        <PrimitiveObjectCollider.size _arrayEncoding="spaceSeparatedNumbers">1 1 1</PrimitiveObjectCollider.size>\n'
    '      </components:PrimitiveObjectCollider>\n'
    '      <components:RigidBody RigidBody.bodyType="Static" RigidBody.mass="1" RigidBody.useGravity="false" '
    'RigidBody.friction="0.85" RigidBody.restitution="0" />')


# Facade texture per tone (building_materials.py: CC0 facades with windows,
# mapped in world space at their real storey height) and the flat roofs' gravel.
TONE_FACADES = {"Brick": "Facade020A", "Stone": "Facade019A", "Concrete": "Facade006", "Glass": "Facade001"}
# Bays and storeys in one repeat of each facade (counted on the textures): the
# boxes lay them out in their own frame (Material::facadeBays), whole bays
# across each wall from its corner and storeys up from the ground, each
# building starting at its own bay and storey and FACADE_TINT brighter or darker.
FACADE_GRIDS = {"Facade020A": (6, 6), "Facade019A": (6, 6), "Facade006": (14, 8), "Facade001": (16, 10)}
FACADE_TINT = 0.12
ROOF_COLOUR = (0.42, 0.41, 0.40)


def write_special_material():
    """The special buildings' material: the white-framed glass facade on their
    walls (vertex alpha 1; roofs 0, plain), lightened against their tone's
    vertex colour."""
    wa.write_material(MATERIAL, baseColor=[1.6, 1.6, 1.6], useVertexColors=True,
                      **building_materials.material_fields("Facade006", detail=False),
                      vertexAlphaMasksTextures=True)


def write_box_assets():
    """The unit box (pivot at its base centre, no bottom face) as walls and a
    roof cap, and one prefab and facade material per tone (the roof material
    shared). Returns {tone: prefab asset path}."""
    walls = Builder()
    square = shapely.orient_polygons(shapely.box(-0.5, -0.5, 0.5, 0.5))
    add_walls(walls, square.exterior.coords, 0.0, 1.0, np.ones(3))
    walls_mesh = BLOCKOUT / "box.mesh"
    walls.write(walls_mesh)
    cap = Builder()
    add_cap(cap, square, 1.0, np.ones(3))
    cap_mesh = BLOCKOUT / "box_roof.mesh"
    cap.write(cap_mesh)
    roof = wa.write_material(CITY / "Materials" / "blockout_roof.material", baseColor=list(ROOF_COLOUR),
                             useVertexColors=True, **building_materials.material_fields("Gravel022", detail=True,
                                                                                       weathering=0.3))
    prefabs = {}
    for tone, colour in TONES.items():
        bays, storeys = FACADE_GRIDS[TONE_FACADES[tone]]
        material = wa.write_material(CITY / "Materials" / f"blockout_{tone.lower()}.material",
                                     baseColor=[1.0, 1.0, 1.0], useVertexColors=True,
                                     **building_materials.material_fields(TONE_FACADES[tone], detail=False),
                                     facadeBays=bays, facadeStoreys=storeys, facadeTintVariation=FACADE_TINT)
        path = wa.write_prefab(CITY / "Prefabs" / f"BlockoutBox_{tone}.prefab", f"Blockout box ({tone})",
                               [dict(mesh=wa.asset_path(walls_mesh), material=wa.engine_path(material)),
                                dict(mesh=wa.asset_path(cap_mesh), material=wa.engine_path(roof))],
                               extra_root_components=BOX_COLLIDER)
        prefabs[tone] = wa.asset_path(path)
    return prefabs


def landmark_points():
    return [(name, shapely.Point(*local(lon, lat))) for name, (lat, lon) in LANDMARKS]


def build_buildings(records):
    """Box placements for ordinary buildings, meshes for special ones."""
    prefabs = write_box_assets()
    landmarks = landmark_points()
    stats = {"footprints": len(records), "dropped": 0}
    placements, specials, heights, bases, split = [], [], [], [], 0
    buildings, keys = [], set()   # one record per building (write_records)
    for r in records:
        if not r.get("the_geom"):
            stats["dropped"] += 1
            continue
        height = float(r.get("height_roof") or 0) * FEET
        geometry = shapely.make_valid(project(shape(r["the_geom"])))
        if height < MIN_HEIGHT or geometry.area < MIN_AREA:
            stats["dropped"] += 1
            continue
        # The roof at the surveyed ground plus roof height; the walls reach
        # down to the lowest terrain along the footprint (BASE_SINK below
        # it), so no building floats where the ground slopes.
        # Over water (105 pier buildings) the walls stop PIER_DEPTH below the
        # water instead of reaching the river bed.
        hull = geometry if geometry.geom_type == "Polygon" else geometry.convex_hull
        base = max(GROUND.lowest(hull), WATER_LEVEL - PIER_DEPTH) - BASE_SINK
        surveyed = r.get("ground_elevation")
        top = (float(surveyed) * FEET if surveyed not in (None, "") else base + BASE_SINK) + height
        top = max(top, base + MIN_HEIGHT)
        bases.append(base)
        heights.append(height)
        year = int(r.get("construction_year") or 0)
        bin_ = str(r.get("bin") or len(heights))
        tone = tone_for(height, year, int(bin_) if bin_.isdigit() else len(heights))
        name = next((n for n, p in landmarks if geometry.contains(p)), None)
        key, copy = bin_, 1
        while key in keys:   # BINs are unique but for a placeholder or two
            copy += 1
            key = f"{bin_}-{copy}"
        keys.add(key)
        record = building_record(r, key, geometry, base, top, height, year)
        buildings.append(record)
        if name and height <= SPECIAL_HEIGHT:
            specials.append((name or f"Tower {bin_} ({height:.0f} m)", bin_, geometry, base, top, tone))
            record["object"] = specials[-1][0]
            continue
        boxes = footprint_boxes(geometry.simplify(SIMPLIFY))
        split += len(boxes) > 1
        # Neighbours' rotated boxes can overlap a little; a per-building
        # offset keeps equal roofs from sharing a plane (flicker).
        roof = top - base + ROOF_JITTER * hash01(float(bin_) if bin_.isdigit() else len(heights), 7.0)
        # Tall ones, and the few beyond the terrain's cells (the island's
        # tips: Battery Park, Inwood), stay in the always-loaded scene layer.
        layer = SKYLINE_LAYER if height > SKYLINE_HEIGHT or not on_terrain_cells(boxes) else BUILDINGS_LAYER
        record["layer"] = layer
        record["boxes"] = centimetres([(x, z) for x, z, *_ in boxes])
        for x, z, width, depth, axis_u in boxes:
            placements.append((prefabs[tone], (x, base, z), yaw_degrees(axis_u), (width, roof, depth), layer))
    heights = np.array(heights)
    bases = np.array(bases) + BASE_SINK
    stats.update(base_min_m=round(float(bases.min()), 1), base_median_m=round(float(np.median(bases)), 1),
                 base_max_m=round(float(bases.max()), 1))
    stats.update(kept=len(heights), height_median_m=round(float(np.median(heights)), 1),
                 height_max_m=round(float(heights.max()), 1),
                 over_60m=int((heights > 60).sum()), over_120m=int((heights > 120).sum()),
                 over_200m=int((heights > 200).sum()), over_300m=int((heights > 300).sum()))

    # Special buildings: their true footprint, one mesh each, local to its centroid.
    special_dir = BLOCKOUT / "Special"
    special_dir.mkdir(parents=True, exist_ok=True)
    for old in special_dir.glob("*.mesh"):
        old.unlink()
    objects, special_triangles = [], 0
    for name, bin_, geometry, base, top, tone in specials:
        centre = geometry.centroid
        builder = Builder()
        colour = np.array(TONES[tone])
        for polygon in polygons(geometry.simplify(SIMPLIFY)):
            polygon = shapely.orient_polygons(
                shapely.transform(polygon, lambda c: c - np.array([centre.x, centre.y])))
            for ring in [polygon.exterior, *polygon.interiors]:
                add_walls(builder, ring.coords, 0.0, top - base, colour)
            add_cap(builder, polygon, top - base, colour * 0.8)
        path = special_dir / f"{bin_}.mesh"
        special_triangles += builder.write(path)[1]
        objects.append((name, wa.asset_path(path), (centre.x, base, centre.y)))
        for record in buildings:
            if record.get("object") == name and record["bin"].split("-")[0] == bin_:
                record["mesh"] = wa.asset_path(path)
    stats.update(boxes=len(placements), buildings_split=int(split), special_buildings=len(objects),
                 special_triangles=special_triangles,
                 box_tones={t: sum(1 for p in placements if p[0] == prefabs[t]) for t in TONES})
    stats.update(write_streamed_buildings(placements))
    stats.update(write_records(buildings))
    return placements, objects, stats


# --- building records and streaming (stage 4) ------------------------------------

CAST_IRON_DISTRICTS = ("cast iron", "tribeca", "ladies' mile", "noho")


def style_kit(pluto_class, land_use, year, floors, district=""):
    """The facade kit for a building (todo.md "Buildings: layers, LOD and
    kits"), from its MapPLUTO building class (first letter: A/B houses, C
    walk-ups, D elevator apartments, E/F/G/T/U industry, garages, transport
    and utilities, I/M/N/P/W/Y institutions, K/S stores and mixed use, L lofts,
    O offices, R condominiums), year built, floors and historic district
    (MapPLUTO has no loft class L in Manhattan any more: lofts are pre-war
    buildings of 4-12 floors in the cast-iron districts). A first pass: the
    record's styleKit is editable per building."""
    letter = (pluto_class or " ")[0]
    if letter in "IMNPWY":
        return "Institutional / religious"
    if letter in "EFGTU":
        return "Industrial / garage"
    if letter == "L" or (0 < year < 1930 and 4 <= floors <= 12 and
                         any(name in district.lower() for name in CAST_IRON_DISTRICTS)):
        return "Cast-iron / loft"
    if year >= 1980 and (floors >= 8 or letter in "ORH"):
        return "Glass curtain wall"
    if 1920 <= year < 1940 and floors >= 15:
        return "Art deco tower"
    if 1940 <= year < 1980 and floors >= 6:
        return "Post-war brick"
    if letter in "AB" or (0 < year < 1900 and floors <= 5):
        return "Brownstone / row house"
    if letter in "KS" or (letter == "C" and land_use == "4"):
        return "Shopfront ground floors"
    if floors <= 6:
        return "Brick tenement walk-up"
    if year >= 1980:
        return "Glass curtain wall"
    return "Pre-war elevator apartment" if year < 1940 else "Post-war brick"


def building_record(r, key, geometry, base, top, height, year):
    """One building's record (CityBuildingRecords in the engine): footprint
    outlines (city frame, cm), heights, lot data and the editable style kit and
    damage state. Boxes, layer, special object and mesh are added by the caller."""
    pluto = r.get("pluto") or {}
    floors = float(pluto.get("numfloors") or 0)
    estimated = floors <= 0
    if estimated:
        floors = max(1.0, float(round(height / FLOOR_HEIGHT)))
    year = int(float(pluto.get("yearbuilt") or 0)) or year
    surveyed = r.get("ground_elevation")
    outlines = [centimetres(shapely.get_coordinates(p.exterior)[:-1]) for p in polygons(geometry.simplify(SIMPLIFY))]
    record = {"bin": key, "bbl": r.get("bbl", ""), "footprint": outlines,
              "base": round(base, 2), "roof": round(top, 2), "height": round(height, 2),
              "ground": round(float(surveyed) * FEET, 2) if surveyed not in (None, "") else None,
              "floors": floors, "floorsEstimated": estimated, "year": year,
              "landUse": pluto.get("landuse", ""), "buildingClass": pluto.get("bldgclass", ""),
              "address": pluto.get("address", ""), "historicDistrict": pluto.get("histdist", ""),
              "landmark": pluto.get("landmark", ""),
              "styleKit": style_kit(pluto.get("bldgclass", ""), pluto.get("landuse", ""), year, floors,
                                    pluto.get("histdist", "")),
              "damage": DAMAGE_STATES[0]}
    return {k: v for k, v in record.items() if v not in ("", None)}


def centimetres(points):
    """x, z pairs as one flat list of whole centimetres (compact in the records)."""
    return [int(round(float(v) * 100)) for point in points for v in point[:2]]


def write_records(buildings):
    """The records asset beside the city data, keyed by BIN: the engine's
    binary asset format (tools/engine_binary_asset.py; a third of the JSON)."""
    import engine_binary_asset
    data = {"format": "CityBuildingRecords", "version": 1,
            "frame": "city frame (tools/city_ground.py): metres, x across the avenues, z up them, y NAVD88; "
                     "footprint (one flat x, z list per outline) and boxes (centres) in centimetres",
            "layers": {"streamed": BUILDINGS_LAYER, "skyline": SKYLINE_LAYER},
            "styleKits": STYLE_KITS, "damageStates": DAMAGE_STATES,
            "sources": {"footprints": "NYC Open Data Building Footprints (5zhs-2jue)",
                        "lots": "MapPLUTO (NYC Department of City Planning, 64uk-42ks), joined on BBL"},
            "buildings": buildings}
    blob = engine_binary_asset.dumps(data)
    RECORDS.write_bytes(blob)
    kits = {}
    for b in buildings:
        kits[b["styleKit"]] = kits.get(b["styleKit"], 0) + 1
    return {"records": len(buildings), "records_with_mappluto": sum(1 for b in buildings if "buildingClass" in b),
            "records_mib": round(len(blob) / 2**20, 1), "style_kits": kits}


def on_terrain_cells(boxes):
    """Whether every box centre lies in one of the TerrainManager's cells."""
    span, extent = city_ground.SPAN, city_ground.EXTENT
    return all(max(abs(math.floor(x / span)), abs(math.floor(z / span))) <= extent for x, z, *_ in boxes)


def box_prefabs():
    return [wa.asset_path(CITY / "Prefabs" / f"BlockoutBox_{tone}.prefab") for tone in TONES]


def layer_template(name, skyline):
    """The Buildings layers' settings (TerrainObjectLayer JSON without
    placements): the archive's template and, for the skyline, the scene layer."""
    template = {"type": "TerrainObjectLayer", "layerName": name,
                "viewDistance": 30000.0, "lod1Distance": 30000.0, "lod2Distance": 30000.0,
                "shadowDistance": 2500.0, "farObjects": not skyline, "allowStretch": True,
                "colliderCellSize": COLLIDER_CELL, "colliderCellRadius": COLLIDER_RADIUS}
    if not skyline:
        # Far blocks draw the boxes as they are out to the far object radius.
        reach = FAR_BUILDING_CELLS * city_ground.SPAN
        template["objectLods"] = [{"asset": asset, "meshes": [], "shadowMeshes": [], "distances": [],
                                   "cullDistance": reach} for asset in box_prefabs()]
    return template


def write_streamed_buildings(placements):
    """The Buildings layer's boxes into the TerrainManager's object archive,
    each in the 128 m cell holding its centre (cell-local, exact positions),
    and the unsplit placement list for the round-trip test."""
    import terrain_object_archive as toa
    span = city_ground.SPAN
    cells = {}
    for asset, (x, y, z), yaw, stretch, layer in placements:
        if layer != BUILDINGS_LAYER:
            continue
        cx, cz = math.floor(x / span), math.floor(z / span)
        cells.setdefault((cx, cz), []).append((asset, (x - cx * span, y, z - cz * span), yaw, 1.0, stretch))
    archive_cells = {cell: [(BUILDINGS_LAYER, items, True)] for cell, items in cells.items()}
    streetscape = city_streets.archive_layers()   # city_streets: curbs and street trees in the same archive
    for cell, entries in city_streets.archive_cells(streetscape).items():
        archive_cells.setdefault(cell, []).extend(entries)
    size = toa.write(OBJECT_ARCHIVE, city_ground.EXTENT, city_ground.CELLS, city_ground.CELLS,
                     city_ground.SPACING, city_ground.SPACING,
                     [(BUILDINGS_LAYER, layer_template(BUILDINGS_LAYER, False))] +
                     [(name, template) for name, template, *_ in streetscape],
                     archive_cells)
    REFERENCE.write_text(json.dumps({"cell": span, "placements": [
        [p[0], *map(float, p[1]), float(p[2]), *map(float, p[3]), p[4]] for p in placements]}), encoding="utf-8")
    counts = [len(v) for v in cells.values()]
    return {"streamed_boxes": sum(counts), "streamed_cells": len(cells), "boxes_per_cell_max": max(counts),
            "skyline_boxes": sum(1 for p in placements if p[4] == SKYLINE_LAYER),
            "object_archive_mib": round(size / 2**20, 2)}


def packed_placements(placements):
    """TerrainObjectLayer placementsPacked: "TLP2", count, asset table, then
    per placement u64 id, u32 asset, f32 position, normal, yaw, scale and
    stretch (TerrainObjectLayer.cpp EncodePackedPlacements)."""
    assets = list(dict.fromkeys(p[0] for p in placements))
    index = {a: i for i, a in enumerate(assets)}
    out = bytearray(struct.pack("<III", 0x32504C54, len(placements), len(assets)))
    for asset in assets:
        data = asset.encode("utf-8")
        out += struct.pack("<I", len(data)) + data
    for i, (asset, position, yaw, stretch, *_) in enumerate(placements):
        out += struct.pack("<QI11f", i + 1, index[asset], *position, 0.0, 1.0, 0.0, yaw, 1.0, *stretch)
    return out.hex()


def ground_stats(island):
    parts = [p for p in polygons(island) if p.area > 500]
    return {"land_parts": len(parts), "land_km2": round(sum(p.area for p in parts) / 1e6, 2)}


def terrain_item(template):
    """The TerrainManager streaming city_ground.py's archives: the landscape
    demo's manager with the city's archives, layers and cells, and none of
    the landscape's object layers."""
    item = ET.fromstring(ET.tostring(template))
    item.set("name", TERRAIN_NAME)
    manager = item.find(f"components/{{{NS}}}TerrainManager")
    asset = wa.asset_path(city_ground.TERRAIN)
    extent = city_ground.EXTENT
    manager.attrib.update({
        "TerrainManager.cellsX": str(city_ground.CELLS), "TerrainManager.cellsY": str(city_ground.CELLS),
        "TerrainManager.cellWidth": f"{city_ground.SPACING:g}", "TerrainManager.cellDepth": f"{city_ground.SPACING:g}",
        "TerrainManager.heightArchive": f"{asset}/world.heights",
        "TerrainManager.paintArchive": f"{asset}/world.paint",
        "TerrainManager.objectArchive": "",
        "TerrainManager.cellDataDirectory": wa.engine_path(city_ground.TERRAIN),
        "TerrainManager.cacheDirectory": ".local/cache/manhattan",
        "TerrainManager.defaultPaintLayer": "0",
        "TerrainManager.viewerObjectName": "City Explorer",
        "TerrainManager.canopyCrownTable": "",
        "TerrainManager.distantGrass": "false",
        "TerrainManager.farObjectRadius": "0",
        "TerrainManager.cellDataGeneration": "0",
    })
    for tag in ("objectLayerNames", "objectLayerSettings", "foliageFiles", "objectFiles", "objectLayerCells",
                "volumeEdits", "cells", "editedCells", "terrainLayers", "proceduralRuns"):
        element = manager.find(f"TerrainManager.{tag}")
        if element is not None:
            for child in list(element):
                element.remove(child)
    layers = manager.find("TerrainManager.terrainLayers")
    for material in city_streets.PAINT_LAYERS:   # city_streets: the paint layers of world.paint
        ET.SubElement(layers, "item", material=material)
    runs = manager.find("TerrainManager.proceduralRuns")
    for y in range(-extent, extent + 1):
        ET.SubElement(runs, "item", y=str(y), start=str(-extent), end=str(extent))
    buildings_streaming(manager)   # stage 4: the Buildings layer streams on the cells
    city_streets.add_curbs(item)   # city_streets: curbs swept along the roads (RoadCurbs)
    return item


# --- scene -----------------------------------------------------------------------

NS = "urn:engine-components"


def vec(values):
    return " ".join(f"{v:.9g}" for v in values)


def transform_xml(position, scale=(1, 1, 1)):
    t = ET.Element("transform")
    for tag, value in (("position", position), ("rotation", (0, 0, 0)), ("scale", scale)):
        e = ET.SubElement(t, f"Transform.{tag}", _arrayEncoding="spaceSeparatedNumbers")
        e.text = vec(value)
    return t


def mesh_object(name, mesh, position, material, collider=False):
    item = ET.Element("item", name=name, enabled="true")
    item.append(transform_xml(position))
    comps = ET.SubElement(item, "components")
    ET.SubElement(comps, f"{{{NS}}}Mesh", {"Mesh.file": mesh, "Mesh.useLightProbes": "false"})
    ET.SubElement(comps, f"{{{NS}}}Material", {"Material.materialAsset": material})
    if collider:
        ET.SubElement(comps, f"{{{NS}}}MeshObjectCollider", {
            "MeshObjectCollider.collisionEnabled": "true", "MeshObjectCollider.convex": "false",
            "MeshObjectCollider.meshPath": ""})   # empty: the object's own Mesh
        ET.SubElement(comps, f"{{{NS}}}RigidBody", {
            "RigidBody.bodyType": "Static", "RigidBody.mass": "1", "RigidBody.useGravity": "false",
            "RigidBody.friction": "0.85", "RigidBody.restitution": "0"})
    ET.SubElement(item, "children", _arrayEncoding="spaceSeparatedNumbers")
    return item


def camera_item(template, name, eye, target, active):
    item = ET.fromstring(ET.tostring(template))
    item.set("name", name)
    item.find("transform/Transform.position").text = vec(eye)
    camera = item.find(f"components/{{{NS}}}Camera")
    camera.set("Camera.active", "true" if active else "false")
    camera.set("Camera.far", "30000")
    camera.find("Camera.target").text = vec(target)
    return item


def fetch_streets(names, refresh):
    """Centreline segments of the named Manhattan streets, merged per street."""
    path = CACHE / "centerlines.json"
    cached = json.loads(path.read_text(encoding="utf-8")) if path.exists() and not refresh else {}
    missing = [n for n in names if n not in cached]
    if missing:
        quoted = ",".join("'" + n.replace("'", "''") + "'" for n in missing)
        out = CACHE / "centerlines_fetch.json"
        curl(CENTERLINES, {"$where": f"boroughcode='1' AND full_street_name in ({quoted})",
                           "$select": "full_street_name,the_geom", "$limit": 5000}, out)
        for r in json.loads(out.read_text(encoding="utf-8")):
            cached.setdefault(r["full_street_name"], []).append(r["the_geom"])
        out.unlink()
        path.write_text(json.dumps(cached), encoding="utf-8")
    streets = {}
    for name in names:
        if name not in cached:
            raise SystemExit(f"street not found in the centreline data: {name!r}")
        lines = [project(shape(g)) for g in cached[name]]
        streets[name] = shapely.line_merge(shapely.union_all(lines))
    return streets


def route_points(streets, names):
    """Closed loop: along each street from where the previous one crosses it
    to where the next one does, a point every ROUTE_STEP metres."""
    count = len(names)
    corners = []
    for i in range(count):
        a, b = streets[names[i]], streets[names[(i + 1) % count]]
        crossing = a.intersection(b)
        if crossing.is_empty:
            # Streets that end at each other may miss by a little: nearest points.
            crossing = shapely.shortest_line(a, b).centroid
        corners.append(shapely.get_parts(crossing)[0] if crossing.geom_type.startswith("Multi") else crossing)
    points = []
    for i in range(count):
        street = streets[names[i]]
        start, end = corners[i - 1], corners[i]
        line = min(shapely.get_parts(street), key=lambda part: part.distance(start) + part.distance(end))
        s0, s1 = line.project(start), line.project(end)
        steps = max(1, int(abs(s1 - s0) // ROUTE_STEP))
        for k in range(steps):
            p = line.interpolate(s0 + (s1 - s0) * k / steps)
            points.append((p.x, surface(p.x, p.y) + ROUTE_HEIGHT, p.y))
    return points


def route_items(template_camera, name, points, speed=None, take_over=True):
    path = ET.Element("item", name=name, enabled="true")
    path.append(transform_xml((0, 0, 0)))
    comps = ET.SubElement(path, "components")
    ET.SubElement(comps, f"{{{NS}}}SplinePath", {
        "SplinePath.interpolation": "1", "SplinePath.closed": "true", "SplinePath.tension": "0",
        "SplinePath.arcLengthSamplesPerSegment": "16", "SplinePath.includeDisabledPoints": "false"})
    children = ET.SubElement(path, "children")
    for index, point in enumerate(points):
        child = ET.SubElement(children, "item", name=f"Point {index + 1}", enabled="true")
        child.append(transform_xml(tuple(round(v, 3) for v in point)))
        ET.SubElement(child, "components")
        ET.SubElement(child, "children")
    camera = camera_item(template_camera, f"Path camera {name}", points[0], points[1], False)
    follower = camera.find(f"components/{{{NS}}}PathCamera")
    follower.set("PathCamera.pathObjectName", name)
    follower.set("PathCamera.speed", f"{speed or ROUTE_SPEED:g}")
    follower.set("PathCamera.groundHeight", "0")
    follower.set("PathCamera.takeOverOnPlay", "true" if take_over else "false")
    return path, camera


def buildings_layer(placements):
    """The scene object holding the skyline layer's box placements (world
    space: the object stays at the origin). The other boxes stream with the
    terrain cells (write_streamed_buildings, buildings_streaming)."""
    skyline = [p for p in placements if p[4] == SKYLINE_LAYER]
    template = layer_template(SKYLINE_LAYER, True)
    item = ET.Element("item", name="Skyline buildings", enabled="true")
    item.append(transform_xml((0, 0, 0)))
    comps = ET.SubElement(item, "components")
    attributes = {f"TerrainObjectLayer.{k}": json_attribute(v) for k, v in template.items() if k != "type"}
    attributes["TerrainObjectLayer.placementsPacked"] = packed_placements(skyline)
    ET.SubElement(comps, f"{{{NS}}}TerrainObjectLayer", attributes)
    ET.SubElement(item, "children", _arrayEncoding="spaceSeparatedNumbers")
    return item


def json_attribute(value):
    if isinstance(value, bool):
        return "true" if value else "false"
    return f"{value:g}" if isinstance(value, float) else str(value)


def records_item():
    """The scene object with CityBuildingRecords: the records asset and the
    per-building edits made in the editor (style kit, damage state), which a
    rebuild keeps (read from the scene it replaces)."""
    overrides = []
    if SCENE.exists():
        old = ET.parse(SCENE).getroot()
        for component in old.iter(f"{{{NS}}}CityBuildingRecords"):
            element = component.find("CityBuildingRecords.overrides")
            if element is not None:
                overrides += [dict(entry.attrib) for entry in element.findall("item")]
    item = ET.Element("item", name=RECORDS_NAME, enabled="true")
    item.append(transform_xml((0, 0, 0)))
    comps = ET.SubElement(item, "components")
    component = ET.SubElement(comps, f"{{{NS}}}CityBuildingRecords", {
        "CityBuildingRecords.recordsAsset": wa.asset_path(RECORDS),
        "CityBuildingRecords.terrainObjectName": TERRAIN_NAME,
    })
    element = ET.SubElement(component, "CityBuildingRecords.overrides")
    if not overrides:
        element.set("_arrayEncoding", "spaceSeparatedNumbers")
    for entry in overrides:
        ET.SubElement(element, "item", entry)
    ET.SubElement(item, "children", _arrayEncoding="spaceSeparatedNumbers")
    return item


def buildings_streaming(manager):
    """The TerrainManager streams the Buildings layer from the object archive
    (each loaded cell's boxes, with their colliders) and draws it beyond the
    loaded cells as far blocks out to FAR_BUILDING_CELLS."""
    template = layer_template(BUILDINGS_LAYER, False)
    manager.attrib.update({
        "TerrainManager.objectArchive": wa.asset_path(OBJECT_ARCHIVE),
        "TerrainManager.farObjectRadius": str(FAR_BUILDING_CELLS),
        "TerrainManager.farCanopyDistance": "0",          # far blocks to their whole radius
        "TerrainManager.farObjectProjectLayer": "Props",  # as the cells' own layers
    })
    settings = manager.find("TerrainManager.objectLayerSettings")
    settings.attrib.pop("_arrayEncoding", None)
    entry = ET.SubElement(ET.SubElement(settings, "item", name=BUILDINGS_LAYER), "settings", {
        "viewDistance": json_attribute(template["viewDistance"]),
        "lod1Distance": json_attribute(template["lod1Distance"]),
        "lod2Distance": json_attribute(template["lod2Distance"]),
        "lodHysteresis": "0.75", "lodReferenceHeight": "0", "screenLodSelection": "false",
        "screenLod1Pixels": "300", "screenLod2Pixels": "80",
        "shadowDistance": json_attribute(template["shadowDistance"]), "farShadowDistance": "0",
        "shadowFadeWidth": "1", "shadowLod": "-1", "farObjects": "true",
        "snapToGround": "0", "conformToGround": "0", "detailLayer": "Props"})
    ET.SubElement(entry, "components", _arrayEncoding="spaceSeparatedNumbers")
    city_streets.add_layer_settings(manager)   # city_streets: the curb and street tree layers' settings


def build_scene(placements, specials, routes):
    template = ET.parse(TEMPLATE).getroot()
    objects = {i.get("name"): i for i in template.find("objects").findall("item")}
    scene = ET.Element("Scene", version="1")
    settings = ET.fromstring(ET.tostring(template.find("settings")))
    # Dust haze for the setting. Play waits for the terrain around the start.
    settings.set("waitForWorldBeforePlay", "true")
    settings.set("gradingSaturation", "0.8")
    # No canopy sky shade: it reads building shadows as tree cover
    # (SceneSettings::canopySkyShade), which left shaded streets nearly black.
    settings.set("canopySkyShade", "0")
    fog = settings.find("atmosphereFog")
    fog.set("density", "0.00035")
    fog.find("inscatterColor").text = "0.62 0.6 0.55"
    scene.append(settings)
    objs = ET.SubElement(scene, "objects")

    explorer = camera_item(objects["Landscape Explorer"], "City Explorer",
                           world(*START[1]), world(*START[2]), True)
    controller = explorer.find(f"components/{{{NS}}}FirstPersonController")
    controller.set("FirstPersonController.flightMinimumHeight", "1.5")
    objs.append(explorer)
    for name, eye, target in VIEWS:
        objs.append(camera_item(objects["Vista"], name, world(*eye), world(*target), False))
    objs.append(objects["Performance overlay"])
    sun = objects["Late afternoon sun"]
    # Twice the project's shadow resolution: building shadows reach 2 km, and
    # the far cascade's texels were ~4 m (blocky, shifting as it stepped).
    for light in sun.iter(f"{{{NS}}}Light"):
        light.set("Light.shadowResolutionScale", "2")
    objs.append(sun)
    for name, points in routes.items():
        path, camera = route_items(objects["Path camera ForestTrailWalk"], name, points)
        objs.append(camera)
        objs.append(path)
    for name, (route, height, speed) in ROUTE_VARIANTS.items():
        if route not in routes:
            continue
        points = [(x, height, z) for x, _, z in routes[route]]
        path, camera = route_items(objects["Path camera ForestTrailWalk"], name, points, speed, False)
        objs.append(camera)
        objs.append(path)

    material = wa.engine_path(MATERIAL)
    water = ET.fromstring(ET.tostring(objects["Lake water"]))
    water.set("name", "Harbor water")
    water.find("transform/Transform.position").text = vec((0, WATER_LEVEL, 0))
    water.find("transform/Transform.scale").text = vec((40000, 1, 40000))
    objs.append(water)
    objs.append(terrain_item(objects["Landscape"]))
    objs.extend(city_streets.scene_items())   # city_streets: the Streets group (street trails)
    objs.append(buildings_layer(placements))
    objs.append(records_item())
    for name, mesh, position in specials:
        objs.append(mesh_object(name, mesh, position, material, collider=True))

    scene_static.mark_static(objs)
    ET.register_namespace("components", NS)
    ET.indent(scene, "  ")
    SCENE.parent.mkdir(parents=True, exist_ok=True)
    text = '<?xml version="1.0"?>\n' + ET.tostring(scene, encoding="unicode") + "\n"
    SCENE.write_text(text, encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--refresh", action="store_true", help="fetch the open data again")
    args = parser.parse_args()

    global GROUND
    if not city_ground.GRID_CACHE.exists():
        raise SystemExit("no ground grid: run tools/city_ground.py first")
    GROUND = city_ground.Ground()
    records, island = fetch(args.refresh)
    island = project(island)
    for old in BLOCKOUT.glob("*.mesh"):
        old.unlink()
    placements, specials, stats = build_buildings(records)
    stats.update(ground_stats(island))
    write_special_material()
    routes = {}
    for name, names in ROUTES.items():
        routes[name] = route_points(fetch_streets(names, args.refresh), names)
        length = sum(math.dist(a, b) for a, b in zip(routes[name], routes[name][1:] + routes[name][:1]))
        stats.setdefault("routes", {})[name] = {"streets": names, "points": len(routes[name]),
                                                "length_m": round(length)}
    build_scene(placements, specials, routes)
    source = {
        "built": datetime.date.today().isoformat(),
        "origin_lat_lon": ORIGIN,
        "axes": f"+x across the avenues, +z up them ({city_ground.GRID_ROTATION:g} deg east of true north), "
                "+y up (NAVD88 metres)",
        "terrain": {"heights": wa.asset_path(city_ground.HEIGHTS), "paint": wa.asset_path(city_ground.PAINT),
                    "extent_cells": city_ground.EXTENT, "cell_m": city_ground.SPAN,
                    "spacing_m": city_ground.SPACING, "water_level_m": WATER_LEVEL,
                    "dem": {"url": city_ground.DEM_SERVICE, "dataset": "USGS 3DEP (public domain)",
                            "fine_m": city_ground.FINE_RES, "coarse_m": city_ground.COARSE_RES}},
        "sources": {
            "footprints": {"url": FOOTPRINTS, "dataset": "NYC Open Data Building Footprints (5zhs-2jue)",
                           "filter": "base_bbl starts with 1 (Manhattan)"},
            "shoreline": {"url": BOUNDARIES, "dataset": "NYC Open Data Borough Boundaries, water-clipped (gthc-hcne)"},
        },
        "rules": {"simplify_m": SIMPLIFY, "min_area_m2": MIN_AREA, "min_height_m": MIN_HEIGHT,
                  "one_box_fill": ONE_BOX_FILL, "max_boxes": MAX_BOXES, "box_cover": BOX_COVER,
                  "min_box_area_m2": MIN_BOX_AREA, "special_height_m": SPECIAL_HEIGHT,
                  "landmarks": [name for name, _ in LANDMARKS]},
        "stats": stats,
    }
    (CITY / "source.json").write_text(json.dumps(source, indent=2) + "\n", encoding="utf-8", newline="\n")
    size = sum(p.stat().st_size for p in BLOCKOUT.rglob("*.mesh"))
    print(json.dumps(stats, indent=2))
    print(f"{SCENE.relative_to(ROOT)}: {len(placements)} box placements ({stats['streamed_boxes']} streamed), "
          f"{len(specials)} special buildings; meshes {size / 2**20:.1f} MiB; scene {SCENE.stat().st_size / 2**20:.1f} MiB")


if __name__ == "__main__":
    main()
