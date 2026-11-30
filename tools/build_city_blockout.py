"""Builds the Manhattan blockout scene from NYC open data: every building
footprint extruded to its surveyed roof height, on a flat island over water.

Writes
  Engine/Core/Assets/City/Manhattan/Blockout/tile_<col>_<row>.mesh   buildings, 512 m tiles
  Engine/Core/Assets/City/Manhattan/Blockout/ground.mesh             island top + seawall
  Engine/Core/Assets/City/Manhattan/Materials/blockout.material      vertex-coloured, untextured
  Engine/Core/Assets/City/Manhattan/source.json                      data sources, counts, origin
  Engine/Core/Assets/Scenes/City/manhattan_blockout.scene

Data (cached in .local/city, fetched when missing; --refresh fetches again)
  NYC Open Data "Building Footprints" (5zhs-2jue): polygons with height_roof (ft).
    Manhattan = base_bbl starting with 1 (45,171 footprints on 2026-11-30).
  NYC Open Data "Borough Boundaries" (gthc-hcne, water-clipped): the shoreline.
  NYC Open Data "Centerline" (inkn-q76z): street centrelines for the camera routes.

Camera routes (ROUTES): a closed SplinePath along the named streets plus a
"Path camera <name>" (PathCamera, takes over the view on Play). Capture a drive:
  GameBackendCapture --backend vulkan --scene Engine/Core/Assets/Scenes/City/manhattan_blockout.scene \
    --route "Midtown loop" --route-speed 15 --capture-every 4 --capture-async ...

Blockout rules (see .md/todo.md, "City scene"):
  - Coordinates: local tangent plane at ORIGIN (Manhattan's reference point,
    Central Park), metres, +x east, +z north, +y up. Error under 0.1% over the
    island, below the footprint survey accuracy.
  - Ground is flat at y=0; buildings stand on it (no DEM yet), height = height_roof.
  - Footprints under MIN_AREA m2 or MIN_HEIGHT m are dropped; outlines are
    simplified to SIMPLIFY m; footprints of one tile in the same HEIGHT_BAND
    are unioned, which removes most party walls between row buildings.
  - Tiles are TILE m squares; each is one scene object with its mesh in tile-
    local coordinates, so the scene holds a few hundred objects, not 45,000.

Deterministic for a given data snapshot. Re-running replaces the outputs.
Usage: python tools/build_city_blockout.py [--refresh]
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
from shapely.geometry import shape

import scene_static
import woodland_assets as wa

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
ROUTE_HEIGHT = 2.5
ROUTE_SPEED = 12.0
ROUTE_STEP = 40.0              # control point spacing along a street, metres
PAGE = 5000

ORIGIN = (40.7831, -73.9712)   # lat, lon: Manhattan's reference point (Central Park)
FEET = 0.3048
TILE = 512.0
SIMPLIFY = 1.0
HEIGHT_BAND = 3.0
MIN_AREA = 15.0
MIN_HEIGHT = 2.0
SHORE_DEPTH = 3.0              # seawall drop from the island edge to below the water
WATER_LEVEL = -1.0

# Viewpoints: name, eye (lat, lon, height), target (lat, lon, height).
VIEWS = [
    ("Harbor", (40.6960, -74.0210, 90), (40.7150, -74.0080, 160)),
    # Times Square, 24 m from the nearest footprint, looking up the avenue grid (29 deg east of north).
    ("Times Square street", (40.75854, -73.98526, 1.7), (40.76645, -73.97951, 60)),
    ("Hudson overlook", (40.7560, -74.0260, 60), (40.7560, -73.9850, 150)),
    ("Uptown aerial", (40.8350, -73.9300, 700), (40.7400, -73.9900, 0)),
]
START = VIEWS[0]

KX = 111320.0 * math.cos(math.radians(ORIGIN[0]))
KY = 110574.0


def local(lon, lat):
    """Degrees to local metres (east, north)."""
    return (np.asarray(lon) - ORIGIN[1]) * KX, (np.asarray(lat) - ORIGIN[0]) * KY


def world(lat, lon, height):
    x, z = local(lon, lat)
    return float(x), float(height), float(z)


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
    return records, island


def project(geometry):
    return shapely.transform(geometry, lambda c: np.stack(local(c[:, 0], c[:, 1]), axis=1))


# --- geometry --------------------------------------------------------------------

def hash01(*values):
    h = 2166136261
    for v in values:
        for b in struct.pack("<d", float(v)):
            h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h / 0xFFFFFFFF


def facade_color(height, year, seed):
    """Concrete greys; older low-rise warmer (brick/brownstone), towers cooler."""
    t = hash01(seed)
    grey = 0.46 + 0.14 * t
    if year and year < 1940 and height < 40:
        c = np.array([grey * 1.08, grey * 0.92, grey * 0.82])
    elif height > 120:
        c = np.array([grey * 0.9, grey * 0.96, grey * 1.04])
    else:
        c = np.array([grey, grey * 0.99, grey * 0.96])
    return np.clip(c, 0, 1)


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
        data[:, 17] = 1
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

def build_tiles(records):
    groups, stats = {}, {"footprints": len(records), "dropped": 0}
    heights = []
    for r in records:
        if not r.get("the_geom"):
            stats["dropped"] += 1
            continue
        height = float(r.get("height_roof") or 0) * FEET
        geometry = shapely.make_valid(project(shape(r["the_geom"])))
        if height < MIN_HEIGHT or geometry.area < MIN_AREA:
            stats["dropped"] += 1
            continue
        heights.append(height)
        band = max(HEIGHT_BAND, round(height / HEIGHT_BAND) * HEIGHT_BAND)
        year = int(r.get("construction_year") or 0)
        c = geometry.centroid
        key = (math.floor(c.x / TILE), math.floor(c.y / TILE))
        groups.setdefault(key, {}).setdefault(band, []).append((geometry.simplify(SIMPLIFY), year))
    heights = np.array(heights)
    stats.update(kept=len(heights), height_median_m=round(float(np.median(heights)), 1),
                 height_max_m=round(float(heights.max()), 1),
                 over_60m=int((heights > 60).sum()), over_120m=int((heights > 120).sum()),
                 over_200m=int((heights > 200).sum()), over_300m=int((heights > 300).sum()))

    tiles, prisms, triangles, vertices = [], 0, 0, 0
    for (col, row), bands in sorted(groups.items()):
        cx, cz = (col + 0.5) * TILE, (row + 0.5) * TILE
        builder = Builder()
        for band, items in sorted(bands.items()):
            years = [y for _, y in items if y]
            year = int(np.median(years)) if years else 0
            merged = shapely.union_all([g for g, _ in items]).simplify(SIMPLIFY)
            for polygon in polygons(merged):
                if polygon.area < MIN_AREA:
                    continue
                polygon = shapely.orient_polygons(
                    shapely.transform(polygon, lambda c: c - np.array([cx, cz])))
                color = facade_color(band, year, polygon.centroid.x * 7.0 + polygon.centroid.y + band)
                for ring in [polygon.exterior, *polygon.interiors]:
                    add_walls(builder, ring.coords, 0.0, band, color)
                add_cap(builder, polygon, band, color * 0.78)
                prisms += 1
        if not builder.parts:
            continue
        path = BLOCKOUT / f"tile_{col}_{row}.mesh"
        v, t = builder.write(path)
        vertices += v
        triangles += t
        tiles.append((f"Blocks {col} {row}", wa.asset_path(path), (cx, 0.0, cz)))
    stats.update(prisms=prisms, tiles=len(tiles), triangles=triangles, vertices=vertices)
    return tiles, stats


def build_ground(island):
    builder = Builder()
    land = shapely.orient_polygons(island.simplify(2.0))
    parts = [p for p in polygons(land) if p.area > 500]
    for polygon in parts:
        add_cap(builder, polygon, 0.0, np.array([0.30, 0.30, 0.29]))
        add_walls(builder, polygon.exterior.coords, -SHORE_DEPTH, 0.0, np.array([0.36, 0.34, 0.31]), 0.6)
    path = BLOCKOUT / "ground.mesh"
    v, t = builder.write(path)
    area = sum(p.area for p in parts)
    return wa.asset_path(path), {"land_parts": len(parts), "land_km2": round(area / 1e6, 2),
                                 "ground_triangles": t}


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


def mesh_object(name, mesh, position, material):
    item = ET.Element("item", name=name, enabled="true")
    item.append(transform_xml(position))
    comps = ET.SubElement(item, "components")
    ET.SubElement(comps, f"{{{NS}}}Mesh", {"Mesh.file": mesh, "Mesh.useLightProbes": "false"})
    ET.SubElement(comps, f"{{{NS}}}Material", {"Material.materialAsset": material})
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
            points.append((p.x, ROUTE_HEIGHT, p.y))
    return points


def route_items(template_camera, name, points):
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
    follower.set("PathCamera.speed", f"{ROUTE_SPEED:g}")
    follower.set("PathCamera.groundHeight", "0")
    follower.set("PathCamera.takeOverOnPlay", "true")
    return path, camera


def build_scene(tiles, ground, routes):
    template = ET.parse(TEMPLATE).getroot()
    objects = {i.get("name"): i for i in template.find("objects").findall("item")}
    scene = ET.Element("Scene", version="1")
    settings = ET.fromstring(ET.tostring(template.find("settings")))
    # Dust haze for the setting; the world has no terrain to wait for.
    settings.set("waitForWorldBeforePlay", "false")
    settings.set("gradingSaturation", "0.8")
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
    objs.append(objects["Late afternoon sun"])
    for name, points in routes.items():
        path, camera = route_items(objects["Path camera ForestTrailWalk"], name, points)
        objs.append(camera)
        objs.append(path)

    material = wa.engine_path(MATERIAL)
    water = ET.fromstring(ET.tostring(objects["Lake water"]))
    water.set("name", "Harbor water")
    water.find("transform/Transform.position").text = vec((0, WATER_LEVEL, 0))
    water.find("transform/Transform.scale").text = vec((40000, 1, 40000))
    objs.append(water)
    objs.append(mesh_object("Island ground", ground, (0, 0, 0), material))
    for name, mesh, position in tiles:
        objs.append(mesh_object(name, mesh, position, material))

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

    records, island = fetch(args.refresh)
    island = project(island)
    for old in BLOCKOUT.glob("*.mesh"):
        old.unlink()
    tiles, stats = build_tiles(records)
    ground, ground_stats = build_ground(island)
    stats.update(ground_stats)
    wa.write_material(MATERIAL, baseColor=[1, 1, 1], useVertexColors=True, metallic=0, roughness=0.92)
    routes = {}
    for name, names in ROUTES.items():
        routes[name] = route_points(fetch_streets(names, args.refresh), names)
        length = sum(math.dist(a, b) for a, b in zip(routes[name], routes[name][1:] + routes[name][:1]))
        stats.setdefault("routes", {})[name] = {"streets": names, "points": len(routes[name]),
                                                "length_m": round(length)}
    build_scene(tiles, ground, routes)
    source = {
        "built": datetime.date.today().isoformat(),
        "origin_lat_lon": ORIGIN, "axes": "+x east, +y up, +z north (metres)",
        "sources": {
            "footprints": {"url": FOOTPRINTS, "dataset": "NYC Open Data Building Footprints (5zhs-2jue)",
                           "filter": "base_bbl starts with 1 (Manhattan)"},
            "shoreline": {"url": BOUNDARIES, "dataset": "NYC Open Data Borough Boundaries, water-clipped (gthc-hcne)"},
        },
        "rules": {"tile_m": TILE, "simplify_m": SIMPLIFY, "height_band_m": HEIGHT_BAND,
                  "min_area_m2": MIN_AREA, "min_height_m": MIN_HEIGHT},
        "stats": stats,
    }
    (CITY / "source.json").write_text(json.dumps(source, indent=2) + "\n", encoding="utf-8", newline="\n")
    size = sum(p.stat().st_size for p in BLOCKOUT.glob("*.mesh"))
    print(json.dumps(stats, indent=2))
    print(f"{SCENE.relative_to(ROOT)}: {len(tiles)} tiles; meshes {size / 2**20:.0f} MiB")


if __name__ == "__main__":
    main()
