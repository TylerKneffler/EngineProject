"""Manhattan streets and parks for the city scene (.md/todo.md, City stage 3):
terrain paint and terrain trails from the NYC map data, as ordinary terrain
data that stays editable by hand (a bake, not runtime generation).

Run after tools/city_ground.py (it reads .local/city/ground.npz). Writes
  Engine/Core/Assets/City/Manhattan/Terrain/world.paint     paint: concrete, river bed, asphalt, grass
  Engine/Core/Assets/City/Manhattan/Materials/terrain_*.material   concrete and asphalt (untextured for now)
  .local/city/streets.json                                  the street trails (build_city_blockout.py reads it)
and updates Engine/Core/Assets/Scenes/City/manhattan_blockout.scene in place:
its "Streets" group (one TerrainTrail per street run) and the TerrainManager's
paint layers. build_city_blockout.py adds the same when it rebuilds the scene.

Data (cached in .local/city/streets, fetched when missing; --refresh fetches again),
NYC Open Data, inside the island band (city_ground.FINE_HALF_WIDTH):
  Planimetric Database: Roadbed (i36f-5ih7), Sidewalk (52n9-sdep), Open Space (Parks) (y6ja-fw4f).
  Street Centerline (inkn-q76z): Manhattan, ground level (from/to level 13), roadway types
    street, highway, ramp, alley and U-turn (no bridges, tunnels, paths or ferries).

Paint (4 m vertex grid, coverage from 2 m samples): asphalt where the roadbed is,
grass in parks (not on their roads), sand on the river bed, concrete elsewhere
(sidewalks, plazas, lots; the backdrop shores too). Trails: each street's
centreline runs as a TerrainTrail of the asphalt layer, half the surveyed
street width wide with a short soft edge, sunk TRAIL_DEPTH m: sharp road edges
on every terrain level and grass and placements kept off them.

Usage: python tools/city_streets.py [--refresh]
"""

import argparse
import json
import math
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
import shapely
from PIL import Image, ImageDraw
from shapely.geometry import shape

import city_ground
import woodland_assets as wa

ROOT = Path(__file__).resolve().parents[1]
CITY = ROOT / "Engine" / "Core" / "Assets" / "City" / "Manhattan"
MATERIALS = CITY / "Materials"
SCENE = ROOT / "Engine" / "Core" / "Assets" / "Scenes" / "City" / "manhattan_blockout.scene"
CACHE = city_ground.CACHE / "streets"
TRAILS = city_ground.CACHE / "streets.json"
NS = "urn:engine-components"

SOURCES = {
    "roadbed": "https://data.cityofnewyork.us/resource/i36f-5ih7.json",
    "sidewalk": "https://data.cityofnewyork.us/resource/52n9-sdep.json",
    "parks": "https://data.cityofnewyork.us/resource/y6ja-fw4f.json",
}
CENTERLINES = "https://data.cityofnewyork.us/resource/inkn-q76z.json"
ROAD_TYPES = ("1", "2", "9", "10", "13")     # street, highway, ramp, alley, U-turn
GROUND_LEVEL = "13"
PAGE = 5000
FEET = 0.3048

# Paint layers (TerrainManager.terrainLayers, in this order).
CONCRETE, RIVER_BED, ASPHALT, GRASS = range(4)
PAINT_LAYERS = [
    "Assets/City/Manhattan/Materials/terrain_concrete.material",
    "Assets/Materials/Terrain/PBR/sand.material",
    "Assets/City/Manhattan/Materials/terrain_asphalt.material",
    "Assets/Materials/Terrain/PBR/grass.material",
]
SUPERSAMPLE = 2                 # coverage samples per vertex spacing and axis

STREETS_GROUP = "Streets"
TRAIL_EDGE = 0.6                # m of soft edge past the roadbed's half width
TRAIL_DEPTH = 0.15              # m the roadbed sinks into the cells
TRAIL_SIMPLIFY = 0.5            # m
MIN_WIDTH = 6.0                 # m: narrower (or unknown) widths
TERRAIN_NAME = "Manhattan terrain"


# --- data ------------------------------------------------------------------------

def curl(url, params, out):
    args = ["curl", "-sS", "-f", "--retry", "4", "--retry-delay", "5", "-m", "600", "-G", url, "-o", str(out)]
    for key, value in params.items():
        args += ["--data-urlencode", f"{key}={value}"]
    subprocess.run(args, check=True)


def fetch_pages(name, url, where, select, refresh):
    folder = CACHE / name
    folder.mkdir(parents=True, exist_ok=True)
    records, page = [], 0
    while True:
        path = folder / f"p{page}.json"
        if refresh or not path.exists():
            curl(url, {"$where": where, "$select": select, "$order": ":id", "$limit": PAGE,
                       "$offset": page * PAGE}, path)
        batch = json.loads(path.read_text(encoding="utf-8"))
        records += batch
        if len(batch) < PAGE:
            return records
        page += 1


def band_polygon():
    """The island band (|x| <= city_ground.FINE_HALF_WIDTH, the map's length)
    as WKT in lon/lat: the area with 4 m terrain, where the paint shows."""
    low = city_ground.FIRST
    high = low + (city_ground.SIDE - 1) * city_ground.SPACING
    half = city_ground.FINE_HALF_WIDTH
    xs = np.array([-half, half, half, -half, -half])
    zs = np.array([low, low, high, high, low])
    lon, lat = city_ground.lonlat(xs, zs)
    return "MULTIPOLYGON(((" + ", ".join(f"{a:.6f} {b:.6f}" for a, b in zip(lon, lat)) + ")))"


def fetch(refresh):
    band = f"within_polygon(the_geom, '{band_polygon()}')"
    layers = {name: fetch_pages(name, url, band, "the_geom", refresh) for name, url in SOURCES.items()}
    types = ",".join(f"'{t}'" for t in ROAD_TYPES)
    streets = fetch_pages("centerlines", CENTERLINES,
                          f"boroughcode='1' AND rw_type in ({types}) AND from_level_code='{GROUND_LEVEL}' "
                          f"AND to_level_code='{GROUND_LEVEL}'",
                          "the_geom,full_street_name,streetwidth,rw_type", refresh)
    return layers, streets


def project(geometry):
    return shapely.transform(geometry, lambda c: np.stack(city_ground.local(c[:, 0], c[:, 1]), axis=1))


# --- paint -----------------------------------------------------------------------

def coverage(records):
    """0..1 share of each vertex's 4 m square covered by the polygons."""
    side = (city_ground.SIDE - 1) * SUPERSAMPLE + SUPERSAMPLE
    step = city_ground.SPACING / SUPERSAMPLE
    # Sample pixel (i, j) covers the step-square whose corner is half a vertex
    # spacing before vertex 0, so SUPERSAMPLE x SUPERSAMPLE pixels centre on
    # each vertex.
    corner = city_ground.FIRST - city_ground.SPACING / 2
    image = Image.new("L", (side, side), 0)
    draw = ImageDraw.Draw(image)

    def pixels(ring):
        c = np.asarray(ring.coords)
        return [tuple(p) for p in (c - corner) / step]

    for r in records:
        if not r.get("the_geom"):
            continue
        geometry = project(shape(r["the_geom"]))
        for polygon in getattr(geometry, "geoms", [geometry]):
            if polygon.geom_type != "Polygon" or polygon.is_empty:
                continue
            draw.polygon(pixels(polygon.exterior), fill=255)
            for hole in polygon.interiors:
                draw.polygon(pixels(hole), fill=0)
    samples = np.asarray(image)
    n = city_ground.SIDE
    total = samples[:n * SUPERSAMPLE, :n * SUPERSAMPLE].reshape(n, SUPERSAMPLE, n, SUPERSAMPLE).sum(
        axis=(1, 3), dtype=np.uint16)
    return total.astype(np.float32) / (255.0 * SUPERSAMPLE * SUPERSAMPLE)


def paint(layers, heights):
    road = coverage(layers["roadbed"])
    park = coverage(layers["parks"]) * (1.0 - road)
    bed = city_ground.river_bed(heights)
    land = 1.0 - bed
    planes = np.zeros((len(PAINT_LAYERS),) + heights.shape, dtype=np.float32)
    planes[RIVER_BED] = bed
    planes[ASPHALT] = road * land
    planes[GRASS] = park * land
    planes[CONCRETE] = np.clip(land - planes[ASPHALT] - planes[GRASS], 0.0, 1.0)
    return planes, {"roadbed_km2": round(float(road.sum()) * city_ground.SPACING ** 2 / 1e6, 2),
                    "parks_km2": round(float(park.sum()) * city_ground.SPACING ** 2 / 1e6, 2)}


def write_materials():
    """Untextured concrete and asphalt (a measured mean colour each), no
    lushness (Material::lushStrength 0)."""
    for name, color, roughness in (("concrete", [0.34, 0.33, 0.31], 0.9), ("asphalt", [0.075, 0.075, 0.08], 0.85)):
        wa.write_material(MATERIALS / f"terrain_{name}.material", baseColor=color, terrainMacroColor=color,
                          metallic=0, roughness=roughness, lushStrength=0.0)


# --- trails ----------------------------------------------------------------------

def street_trails(streets, ground):
    """One trail per connected run of each street: centre line (x, z) and half width."""
    by_name = {}
    for r in streets:
        if not r.get("the_geom"):
            continue
        width = float(r.get("streetwidth") or 0) * FEET
        name = r.get("full_street_name") or "unnamed"
        by_name.setdefault(name, []).append((project(shape(r["the_geom"])), max(width, MIN_WIDTH)))
    trails = []
    for name, parts in sorted(by_name.items()):
        merged = shapely.line_merge(shapely.union_all([g for g, _ in parts]))
        widths = [(g, w) for g, w in parts]
        for line in getattr(merged, "geoms", [merged]):
            if line.geom_type != "LineString" or line.length < 2.0:
                continue
            line = line.simplify(TRAIL_SIMPLIFY)
            # The run's width: the widest segment along it (avenues widen at
            # some blocks; the run takes the full roadbed).
            near = [w for g, w in widths if g.distance(line) < 1.0]
            width = max(near) if near else MIN_WIDTH
            points = np.asarray(line.coords)
            y = ground.at(points[:, 0], points[:, 1])
            trails.append({"name": name, "half_width": round(width / 2, 2),
                           "points": [[round(float(x), 2), round(float(h), 2), round(float(z), 2)]
                                      for (x, z), h in zip(points, y)]})
    return trails


def vec(values):
    return " ".join(f"{v:.9g}" for v in values)


def transform_xml(position):
    t = ET.Element("transform")
    for tag, value in (("position", position), ("rotation", (0, 0, 0)), ("scale", (1, 1, 1))):
        e = ET.SubElement(t, f"Transform.{tag}", _arrayEncoding="spaceSeparatedNumbers")
        e.text = vec(value)
    return t


def scene_items():
    """The "Streets" group with one TerrainTrail per street run (empty without
    .local/city/streets.json)."""
    group = ET.Element("item", name=STREETS_GROUP, enabled="true")
    group.append(transform_xml((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    if not TRAILS.exists():
        print(f"no {TRAILS.relative_to(ROOT)}: run tools/city_streets.py for the street trails")
        return [group]
    crossable = sum(1 << layer for layer in (CONCRETE, ASPHALT, GRASS))
    for index, trail in enumerate(json.loads(TRAILS.read_text(encoding="utf-8"))):
        item = ET.SubElement(children, "item", name=f"{trail['name']} {index + 1}", enabled="true")
        item.append(transform_xml((0, 0, 0)))
        comps = ET.SubElement(item, "components")
        ET.SubElement(comps, f"{{{NS}}}SplinePath", {
            "SplinePath.interpolation": "0", "SplinePath.closed": "false", "SplinePath.tension": "0",
            "SplinePath.arcLengthSamplesPerSegment": "4", "SplinePath.includeDisabledPoints": "false"})
        ET.SubElement(comps, f"{{{NS}}}TerrainTrail", {
            "TerrainTrail.terrainObjectName": TERRAIN_NAME,
            "TerrainTrail.halfWidth": f"{trail['half_width']:g}",
            "TerrainTrail.edgeHalfWidth": f"{trail['half_width'] + TRAIL_EDGE:g}",
            "TerrainTrail.strength": "1", "TerrainTrail.carveDepth": f"{TRAIL_DEPTH:g}",
            "TerrainTrail.layer": str(ASPHALT), "TerrainTrail.crossableLayers": str(crossable),
            "TerrainTrail.sampleSpacing": "2", "TerrainTrail.simplifyTolerance": "0.05"})
        points = ET.SubElement(item, "children")
        for k, p in enumerate(trail["points"]):
            point = ET.SubElement(points, "item", name=f"Point {k + 1}", enabled="true")
            point.append(transform_xml(p))
            ET.SubElement(point, "components")
            ET.SubElement(point, "children")
    return [group]


def set_layers(manager):
    """The TerrainManager element's paint layers."""
    layers = manager.find("TerrainManager.terrainLayers")
    for child in list(layers):
        layers.remove(child)
    for material in PAINT_LAYERS:
        ET.SubElement(layers, "item", material=material)


def update_scene():
    """Replaces the scene's Streets group and paint layers in place."""
    ET.register_namespace("components", NS)
    tree = ET.parse(SCENE)
    objects = tree.getroot().find("objects")
    for item in list(objects):
        if item.get("name") == STREETS_GROUP:
            objects.remove(item)
        manager = item.find(f"components/{{{NS}}}TerrainManager")
        if manager is not None and item.get("name") == TERRAIN_NAME:
            set_layers(manager)
    for item in scene_items():
        objects.append(item)
    ET.indent(tree.getroot(), "  ")
    text = '<?xml version="1.0"?>\n' + ET.tostring(tree.getroot(), encoding="unicode") + "\n"
    SCENE.write_text(text, encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--refresh", action="store_true", help="fetch the map data again")
    args = parser.parse_args()
    if not city_ground.GRID_CACHE.exists():
        raise SystemExit("no ground grid: run tools/city_ground.py first")
    ground = city_ground.Ground()
    layers, streets = fetch(args.refresh)
    print({name: len(records) for name, records in layers.items()} | {"centerlines": len(streets)}, flush=True)
    write_materials()
    planes, stats = paint(layers, ground.heights)
    city_ground.write_paint(planes)
    trails = street_trails(streets, ground)
    TRAILS.write_text(json.dumps(trails), encoding="utf-8")
    points = sum(len(t["points"]) for t in trails)
    if SCENE.exists():
        update_scene()
    print(stats | {"trails": len(trails), "trail_points": points,
                   "paint_mib": round(city_ground.PAINT.stat().st_size / 2**20, 1)})


if __name__ == "__main__":
    main()
