"""Manhattan streets and parks for the city scene (.md/todo.md, City stage 3):
terrain paint and terrain trails from the NYC map data, as ordinary terrain
data that stays editable by hand (a bake, not runtime generation).

Run after tools/city_ground.py (it reads .local/city/ground.npz). Writes
  Engine/Core/Assets/City/Manhattan/Terrain/world.paint     paint: concrete, river bed, asphalt, grass, soil
  Engine/Core/Assets/City/Manhattan/Materials/terrain_*.material   concrete and asphalt (ambientCG textures)
  .local/city/streets.json                                  the street trails (build_city_blockout.py reads it)
  .local/city/park_paths.json                               park path trails (city_parks.py, OpenStreetMap)
  .local/city/streetscape.json                              street trees and park trees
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
(sidewalks, plazas, lots; the backdrop shores too), refined in and around
parks by OpenStreetMap areas (tools/city_parks.py: water, woods, lawns,
fields, playgrounds). Trails: each street's
centreline runs as a TerrainTrail of the asphalt layer, half the surveyed
street width wide with a short soft edge, sunk TRAIL_DEPTH m: sharp road edges
on every terrain level and grass and placements kept off them.

Usage: python tools/city_streets.py [--refresh]
"""

import argparse
import json
import math
import struct
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
import shapely
from PIL import Image, ImageDraw
from shapely.geometry import shape

import city_ground
import city_parks
import woodland_assets as wa

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
CITY = ASSETS / "City" / "Manhattan"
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
# Fields fetched per layer (default the_geom), and the cache folder that holds them: a
# layer fetched with more fields gets its own folder, so old geometry-only pages are not read.
LAYER_FIELDS = {"parks": ("the_geom,sub_code", "parks_features")}
# Parks feature codes (Planimetrics `sub_code`) painted as paving: hard ball fields, every
# court (4910xx: basketball, handball, tennis, ...), pools, running tracks and rinks.
# The park boundary (498000) and Greenstreets (498500) are green; so are football and
# soccer fields (often turf) and grassy ball fields. Measured 2026-12-10: the paint had
# 75-97 % grass on the paved ones (.local/city/plazas/measure.py).
PAVED_PARK_CODES = ("490010", "4910", "495000", "496000", "497000")   # codes or code prefixes
CENTERLINES = "https://data.cityofnewyork.us/resource/inkn-q76z.json"
ROAD_TYPES = ("1", "2", "9", "10", "13")     # street, highway, ramp, alley, U-turn
NO_CURB_TYPES = ("2", "9")                   # highways and ramps: barriers, not curbs (Road.curbs off)
GROUND_LEVEL = "13"
PAGE = 5000
FEET = 0.3048

# Paint layers (TerrainManager.terrainLayers, in this order).
CONCRETE, RIVER_BED, ASPHALT, GRASS, SOIL = range(5)
PAINT_LAYERS = [
    "Assets/City/Manhattan/Materials/terrain_concrete.material",
    "Assets/Materials/Terrain/PBR/sand.material",
    "Assets/City/Manhattan/Materials/terrain_asphalt.material",
    "Assets/Materials/Terrain/PBR/grass.material",
    "Assets/Materials/Terrain/PBR/forest_soil.material",
]
PATH_LAYERS = {"asphalt": ASPHALT, "concrete": CONCRETE, "soil": SOIL}
# Sidewalk paving (the concrete layer, write_materials): NYC sidewalks are 5 ft
# (1.52 m) concrete flags; the set shows five across, so one repeat is 7.6 m.
PAVING_SET = "PavingStones112"
PAVING_REPEAT = 7.6
PAVING_LAYER_REPEAT = 2.0   # the city's TerrainManager.layerRepeatMetres: what terrainUvScale divides
# Roadbed asphalt (the asphalt layer): smooth, intact, grey with darker tyre-worn bands
# (ambientCG CC0, 4.6 m across). No cracks or patches: the road paint and wear draw over
# it, and the setting has its own cracked layer (tools/apocalypse_ground.py). Its colour
# map is tinted so its mean is ASPHALT_COLOR, the roadbeds' measured mean, so the far
# look keeps the old flat colour.
ASPHALT_SET = "Asphalt020L"
ASPHALT_REPEAT = 4.6
ASPHALT_COLOR = (0.075, 0.075, 0.08)
SUPERSAMPLE = 2                 # coverage samples per vertex spacing and axis

# Weeds (part 7, the lushness plane; weeds()): colours at full lushness, and where.
WEED_COLOR = (0.11, 0.15, 0.055)    # asphalt grown over
MOSS_COLOR = (0.22, 0.27, 0.15)     # concrete
WEED_PARK_REACH = 30.0              # m: falloff from green ground
WEED_NEAR_PARK = 0.9
WEED_GUTTER = 0.45                  # along the curb lines
WEED_LAWN = 0.35                    # lawns and woods, lusher in patches
WEED_PATCH = (0.35, 0.75)           # noise range mapped to none..full

STREETS_GROUP = "Streets"
TRAIL_EDGE = 0.6                # m of soft edge past the roadbed's half width
TRAIL_DEPTH = 0.15              # m the roadbed sinks into the cells
TRAIL_SIMPLIFY = 0.5            # m
MIN_WIDTH = 6.0                 # m: narrower (or unknown) widths
PARK_LANE = 2.4                 # m: a parking lane (Road lanes)
MIN_LANE = 2.7                  # m: travel lanes keep at least this before parking fits
MAX_LANE = 3.6                  # m: wider travel lanes take parking or another lane (NYC lanes 3.0-3.6)
FIT_LANE = (2.9, 3.6)           # m: travel lane widths a refitted layout may have...
TARGET_LANE = 3.3               # ...the nearest this
ROAD_WEAR = 0.1                 # share of the road paint worn away (intact city; the setting raises it later)
TERRAIN_NAME = "Manhattan terrain"

# Streetscape placements (stage 3 parts 3 and 6), streamed with the
# TerrainManager's cells from its object archive (world.objects, shared with
# the Buildings layer: build_city_blockout.py writes the whole file).
CURBS = "https://data.cityofnewyork.us/resource/5xvt-8cbk.json"
TREES = "https://data.cityofnewyork.us/resource/uvpi-gqnh.json"
ARCHIVE = city_ground.TERRAIN / "world.objects"
STREETSCAPE = city_ground.CACHE / "streetscape.json"
CURB_LAYER = "Streetscape"
TREE_LAYER = "Street trees"
PARK_TREE_LAYER = "Park trees"          # city_parks.py (part 5)
STREETSCAPE_LAYERS = (TREE_LAYER, PARK_TREE_LAYER)
# Retired layers the archive and scene drop: the curb boxes (curbs are
# swept along the roads by RoadCurbs now, .md/todo.md "Road system" phase 3).
RETIRED_LAYERS = (CURB_LAYER,)
CURB_MATERIAL = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material"
PARK_PATHS_GROUP = "Park paths"
# Street trees by trunk diameter (inches at breast height): crown radius
# 1 m + TREE_CROWN_PER_INCH m, the prefab scaled to it from its measured
# crown (Prefabs/Woodland/tree_crowns.json), within TREE_SCALE.
TREE_PREFABS = {   # size class: prefabs (crown table keys), smallest trunk first
    "small": ["Broadleaf/Broadleaf_upright_01", "Oaks/Small_oak_tree_001", "Oaks/Small_oak_tree_002"],
    "medium": ["Broadleaf/Broadleaf_slender_01", "Oaks/Small_oak_tree_003", "Broadleaf/Broadleaf_upright_01"],
    "large": ["Oaks/Medium_oak_tree_001", "Oaks/Medium_oak_tree_002", "Oaks/Medium_oak_tree_003"],
}
TREE_CROWN_PER_INCH = 0.18
TREE_SCALE = (0.6, 1.6)
# The Street Tree Census's latitude/longitude are NAD83 (they equal its State Plane
# x_sp/y_sp exactly), while the footprints' and centrelines' geometry (and so the
# buildings and roads) sit 1.8 m north of them: measured 2026-12-02 from the trees'
# distances to both curbs of the streets they line (Upper West Side and Midtown,
# 3,800 trees; sidewalks against the buildings are even on both sides, the trees
# were 0.8 m inside one roadbed edge and 2.2 m behind the other). Metres east, north
# added to every tree.
TREE_DATUM_SHIFT = (-0.23, 1.82)
CROWNS = ROOT / "Engine" / "Core" / "Assets" / "Prefabs" / "Woodland" / "tree_crowns.json"


# --- data ------------------------------------------------------------------------

def curl(url, params, out):
    args = ["curl", "-sS", "-f", "--retry", "4", "--retry-delay", "5", "-m", "600", "-G", url, "-o", str(out)]
    for key, value in params.items():
        args += ["--data-urlencode", f"{key}={value}"]
    subprocess.run(args, check=True)


def fetch_pages(name, url, where, select, refresh, folder_name=None):
    folder = CACHE / (folder_name or name)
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
    layers = {name: fetch_pages(name, url, band, *LAYER_FIELDS.get(name, ("the_geom", None)), refresh=refresh)
              for name, url in SOURCES.items()}
    types = ",".join(f"'{t}'" for t in ROAD_TYPES)
    streets = fetch_pages("lanes", CENTERLINES,
                          f"boroughcode='1' AND rw_type in ({types}) AND from_level_code='{GROUND_LEVEL}' "
                          f"AND to_level_code='{GROUND_LEVEL}'",
                          "the_geom,full_street_name,streetwidth,rw_type,trafdir,number_travel_lanes,"
                          "number_park_lanes", refresh)
    return layers, streets


def fetch_streetscape(refresh):
    """Curb lines in the island band; Manhattan's living street trees."""
    band = f"within_polygon(the_geom, '{band_polygon()}')"
    curbs = fetch_pages("curbs", CURBS, band, "the_geom", refresh)
    trees = fetch_pages("trees", TREES, "boroname='Manhattan' AND status='Alive'",
                        "tree_id,latitude,longitude,tree_dbh,spc_common", refresh)
    return curbs, trees


def project(geometry):
    return shapely.transform(geometry, lambda c: np.stack(city_ground.local(c[:, 0], c[:, 1]), axis=1))


# --- paint -----------------------------------------------------------------------

def geometries(records):
    """The records' polygons in the city frame."""
    return [project(shape(r["the_geom"])) for r in records if r.get("the_geom")]


def paved_park_feature(record):
    """Whether a Parks record is a paved feature (PAVED_PARK_CODES)."""
    code = str(record.get("sub_code") or "")
    return any(code == c or (len(c) < 6 and code.startswith(c)) for c in PAVED_PARK_CODES)


def coverage(shapes):
    """0..1 share of each vertex's 4 m square covered by the polygons (city frame)."""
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

    for geometry in shapes:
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


def paint(roadbed, parks, osm, heights, paved_parks=()):
    """Weight planes from the roadbed and park polygons and the OpenStreetMap
    areas (city_parks.Parks): off the roadbed, water takes the bed layer, then
    paved areas (OpenStreetMap's and the parks' paved features, paved_parks)
    concrete, dirt soil, and green ground (parks, lawns, woods) grass, woods
    with a share of soil; concrete elsewhere."""
    road = coverage(roadbed)
    bed = city_ground.river_bed(heights)
    land = 1.0 - bed
    share = {kind: coverage(osm.area_geometries(kind)) for kind in osm.areas}
    free = land * (1.0 - road)
    water = np.minimum(share[city_parks.WATER], free)
    free = free - water
    paved = np.minimum(np.maximum(share[city_parks.PAVED], coverage(paved_parks)), free)
    free = free - paved
    soil = np.minimum(share[city_parks.SOIL], free)
    free = free - soil
    woods = np.minimum(share[city_parks.WOODS], free)
    green = np.minimum(np.maximum(np.maximum(coverage(parks), share[city_parks.GRASS]), woods), free)
    floor = city_parks.WOODS_SOIL * np.minimum(woods, green)
    planes = np.zeros((len(PAINT_LAYERS),) + heights.shape, dtype=np.float32)
    planes[RIVER_BED] = bed + water
    planes[ASPHALT] = road * land
    planes[GRASS] = green - floor
    planes[SOIL] = soil + floor
    planes[CONCRETE] = paved + np.clip(free - green, 0.0, 1.0)
    km2 = lambda plane: round(float(plane.sum()) * city_ground.SPACING ** 2 / 1e6, 2)
    return planes, {"roadbed_km2": km2(road), "green_km2": km2(green), "woods_km2": km2(woods),
                    "park_water_km2": km2(water), "park_paved_km2": km2(paved), "soil_km2": km2(soil)}


def write_materials():
    """The paved layers. Concrete is the sidewalks' (and plazas') paving: square
    concrete flags (PAVING_SET, ambientCG CC0), PAVING_REPEAT metres a repeat,
    tiled regularly on the city frame's axes (Material::terrainRegularTiling:
    the frame runs along the street grid, so the joints run with the streets).
    Asphalt is a smooth asphalt set (ASPHALT_SET, ambientCG CC0) tinted to the
    roadbeds' measured mean colour (ASPHALT_COLOR). Their lush tint is the
    weeds (part 7): where the lushness plane is painted, asphalt turns toward
    WEED_COLOR and concrete toward MOSS_COLOR (tints over 1 lighten the dark
    asphalt; Material::lushTint takes up to 4)."""
    import building_materials
    folder = building_materials.ensure_set(PAVING_SET, ASSETS / "Textures" / "Terrain" / "PBR",
                                           ("Color", "NormalGL", "AmbientOcclusion", "Displacement"))
    prefix = f"Assets/Textures/Terrain/PBR/{PAVING_SET}/{PAVING_SET}"
    mean = [round(float(c), 4) for c in building_materials.mean_linear_color(folder / f"{PAVING_SET}_Color.jpg")]
    tint = [round(min(t / c, 4.0), 3) for t, c in zip(MOSS_COLOR, mean)]
    wa.write_material(MATERIALS / "terrain_concrete.material", baseColor=[1.0, 1.0, 1.0], terrainMacroColor=mean,
                      metallic=0, roughness=0.9, lushTint=tint, lushStrength=1.0,
                      baseColorTexture=f"{prefix}_Color.jpg", normalTexture=f"{prefix}_NormalGL.jpg",
                      occlusionTexture=f"{prefix}_AmbientOcclusion.jpg", heightTexture=f"{prefix}_Displacement.jpg",
                      terrainHeightBlendStrength=0.3, heightScale=0.004,
                      terrainUvScale=round(PAVING_LAYER_REPEAT / PAVING_REPEAT, 4), terrainRegularTiling=True)
    # No occlusion map: its mean is 0.62 (the paving's 0.89), and it darkened the street
    # and the road paint drawn on it by about 40 % (road_test, 2026-12-10).
    folder = building_materials.ensure_set(ASPHALT_SET, ASSETS / "Textures" / "Terrain" / "PBR",
                                           ("Color", "NormalGL", "Displacement"))
    prefix = f"Assets/Textures/Terrain/PBR/{ASPHALT_SET}/{ASPHALT_SET}"
    mean = building_materials.mean_linear_color(folder / f"{ASPHALT_SET}_Color.jpg")
    # The terrain bakes baseColorTextureTint into the layer (baseColor is not used there).
    color = [round(c / m, 4) for c, m in zip(ASPHALT_COLOR, mean)]   # texture mean -> ASPHALT_COLOR
    tint = [round(min(t / c, 4.0), 3) for t, c in zip(WEED_COLOR, ASPHALT_COLOR)]
    wa.write_material(MATERIALS / "terrain_asphalt.material", baseColor=[1.0, 1.0, 1.0], baseColorTextureTint=color,
                      terrainMacroColor=list(ASPHALT_COLOR),
                      metallic=0, roughness=0.85, lushTint=tint, lushStrength=1.0,
                      baseColorTexture=f"{prefix}_Color.jpg", normalTexture=f"{prefix}_NormalGL.jpg",
                      heightTexture=f"{prefix}_Displacement.jpg", terrainHeightBlendStrength=0.3, heightScale=0.003,
                      terrainUvScale=round(PAVING_LAYER_REPEAT / ASPHALT_REPEAT, 4))


def weeds(planes, curbs):
    """The lushness plane (part 7): weeds in cracked paving near parks (within
    about WEED_PARK_REACH m of green ground) and along the curb lines, broken
    into patches by two octaves of value noise; lawns a little lusher in
    patches too. 0..1 on the vertex grid."""
    from scipy import ndimage
    n = city_ground.SIDE
    green = planes[GRASS] + planes[SOIL]
    distance = ndimage.distance_transform_edt(green < 0.5) * city_ground.SPACING
    near_park = np.exp(-distance / WEED_PARK_REACH)
    image = Image.new("L", (n, n), 0)
    draw = ImageDraw.Draw(image)
    for r in curbs:
        if not r.get("the_geom"):
            continue
        geometry = project(shape(r["the_geom"]))
        for line in getattr(geometry, "geoms", [geometry]):
            c = (np.asarray(line.coords) - city_ground.FIRST) / city_ground.SPACING
            draw.line([tuple(p) for p in c], fill=255, width=1)
    gutter = ndimage.uniform_filter(np.asarray(image, dtype=np.float32) / 255.0, size=2)
    rng = np.random.default_rng(1234)

    def noise(period):
        cells = n // max(int(period / city_ground.SPACING), 1) + 2
        return ndimage.zoom(rng.random((cells, cells), dtype=np.float32), n / (cells - 1), order=1)[:n, :n]

    patches = 0.65 * noise(48.0) + 0.35 * noise(12.0)
    patches = np.clip((patches - WEED_PATCH[0]) / (WEED_PATCH[1] - WEED_PATCH[0]), 0.0, 1.0)
    paved = planes[ASPHALT] + planes[CONCRETE]
    lush = paved * np.clip(WEED_NEAR_PARK * near_park + WEED_GUTTER * np.minimum(gutter * 2.0, 1.0), 0.0, 1.0)
    lush = lush * patches + green * WEED_LAWN * patches
    return np.clip(lush, 0.0, 1.0)


# --- trails ----------------------------------------------------------------------

def lane_layout(record):
    """(width, travel lanes, parking lanes, traffic) of a centreline segment:
    traffic 1 along its geometry (FT), -1 against (TF), 0 two-way (TW)."""
    width = max(float(record.get("streetwidth") or 0) * FEET, MIN_WIDTH)
    travel = max(int(float(record.get("number_travel_lanes") or 1)), 1)
    parking = max(int(float(record.get("number_park_lanes") or 0)), 0)
    traffic = {"FT": 1, "TF": -1}.get(record.get("trafdir"), 0)
    return round(width, 1), travel, parking, traffic


def fit_lanes(width, left_park, right_park, arrows):
    """The roadbed's lanes, left to right: parking on the sides asked (PARK_LANE each,
    never squeezing a travel lane under MIN_LANE), travel lanes (arrows: "<", ">" or ""
    each) sharing the rest. The survey's widths are curb to curb and its lane counts
    often short, so lanes came out up to 6.75 m, twice too wide (2026-12-03): travel lanes
    wider than MAX_LANE take parking on a side without it and/or more travel lanes (one-way:
    the same way; two-way: on the side with fewer), the layout with the fewest additions
    whose lanes come out FIT_LANE wide (nearest TARGET_LANE); none: as it was."""
    arrows = list(arrows) or [""]

    def more(lanes):
        if all(a == ">" for a in lanes) or all(a == "<" for a in lanes):
            return lanes + [lanes[0]]
        if lanes == [""]:
            return ["<", ">"]
        if lanes.count("<") <= lanes.count(">"):
            k = lanes.index(">") if ">" in lanes else len(lanes)
            return lanes[:k] + ["<"] + lanes[k:]
        return lanes[:lanes.index(">")] + [">"] + lanes[lanes.index(">"):]

    def layout(left, right, lanes):
        sides = int(left) + int(right)
        park = min(sides * PARK_LANE, max(width - len(lanes) * MIN_LANE, 0.0))
        return park, (width - park) / len(lanes)

    best = None
    if layout(left_park, right_park, arrows)[1] > MAX_LANE + 1e-6:
        for parks in ((left_park, right_park), (left_park, True), (True, True)):
            lanes = arrows
            for extra in range(7):
                park, lane = layout(*parks, lanes)
                added = extra + (parks[0] != left_park) + (parks[1] != right_park)
                full = park >= (int(parks[0]) + int(parks[1])) * PARK_LANE - 1e-6
                if full and FIT_LANE[0] - 1e-6 <= lane <= FIT_LANE[1] + 1e-6:
                    key = (added, abs(lane - TARGET_LANE))
                    if best is None or key < best[0]:
                        best = (key, parks, lanes)
                lanes = more(lanes)
    if best:
        (left_park, right_park), arrows = best[1], best[2]
    park, lane = layout(left_park, right_park, arrows)
    left = park / 2 if left_park and right_park else (park if left_park else 0.0)
    right = park - left
    tokens = ([f"P{left:.2f}"] if left > 0.05 else []) + [f"T{lane:.2f}{a}" for a in arrows] +         ([f"P{right:.2f}"] if right > 0.05 else [])
    return " ".join(t.replace(".00", "") for t in tokens)


def lanes_spec(width, travel, parking, traffic):
    """The Road lanes (RoadProfile.h) of a layout, left to right along the run
    (fit_lanes): parking split over both sides (one: the right), one-way runs
    all forward (traffic 1) or backward (-1), two-way runs backward on the
    left, forward on the right."""
    if traffic:
        arrows = [">" if traffic > 0 else "<"] * travel
    elif travel >= 2:
        arrows = ["<"] * (travel // 2) + [">"] * (travel - travel // 2)
    else:
        arrows = [""]
    return fit_lanes(width, parking >= 2, parking >= 1, arrows)


def street_trails(streets, ground):
    """One road per connected run of each street with one lane layout: centre
    line (x, z) and its lanes (lanes_spec). One-way runs take their traffic
    direction from the segments (line_merge may reverse a run)."""
    groups = {}
    for r in streets:
        if not r.get("the_geom"):
            continue
        width, travel, parking, traffic = lane_layout(r)
        name = r.get("full_street_name") or "unnamed"
        curbs = r.get("rw_type") not in NO_CURB_TYPES
        key = (name, width, travel, parking, traffic != 0, curbs)
        groups.setdefault(key, []).append((project(shape(r["the_geom"])), traffic))
    trails = []
    for (name, width, travel, parking, one_way, curbs), parts in sorted(groups.items()):
        merged = shapely.line_merge(shapely.union_all([g for g, _ in parts]))
        for line in getattr(merged, "geoms", [merged]):
            if line.geom_type != "LineString" or line.length < 2.0:
                continue
            traffic = 0
            if one_way:
                # Votes by length: each segment's traffic times whether it
                # runs the run's way.
                vote = 0.0
                for g, t in parts:
                    for piece in getattr(g, "geoms", [g]):
                        if piece.distance(line) > 0.5:
                            continue
                        c = np.asarray(piece.coords)
                        along = line.project(shapely.Point(c[-1])) - line.project(shapely.Point(c[0]))
                        vote += t * along
                traffic = 1 if vote >= 0 else -1
            line = line.simplify(TRAIL_SIMPLIFY)
            points = np.asarray(line.coords)
            y = ground.at(points[:, 0], points[:, 1])
            trails.append({"name": name, "half_width": round(width / 2, 2),
                           "lanes": lanes_spec(width, travel, parking, traffic),
                           **({} if curbs else {"curbs": False}),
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
    """The "Streets" group with one TerrainTrail per street run and the "Park
    paths" group (city_parks.py), each empty without its .local/city file."""
    items = []
    for name, path, edge, depth in ((STREETS_GROUP, TRAILS, TRAIL_EDGE, TRAIL_DEPTH),
                                    (PARK_PATHS_GROUP, city_parks.PATHS, city_parks.PATH_EDGE,
                                     city_parks.PATH_DEPTH)):
        if not path.exists():
            print(f"no {path.relative_to(ROOT)}: run tools/city_streets.py for the {name.lower()}")
        trails = json.loads(path.read_text(encoding="utf-8")) if path.exists() else []
        items.append(trail_group(name, trails, edge, depth))
    return items


def trail_group(name, trails, edge, depth):
    # Static: streets and paths never move in play, so their trails publish once
    # instead of checking every spline every frame (9,300 of them cost ~9 ms of
    # update). The editor still republishes a trail whose points are edited.
    group = ET.Element("item", name=name, enabled="true", static="true")
    group.append(transform_xml((0, 0, 0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    crossable = sum(1 << layer for layer in (CONCRETE, ASPHALT, GRASS, SOIL))
    for index, trail in enumerate(trails):
        layer = PATH_LAYERS[trail.get("layer", "asphalt")]
        item = ET.SubElement(children, "item", name=f"{trail['name']} {index + 1}", enabled="true")
        item.append(transform_xml((0, 0, 0)))
        comps = ET.SubElement(item, "components")
        ET.SubElement(comps, f"{{{NS}}}SplinePath", {
            "SplinePath.interpolation": "0", "SplinePath.closed": "false", "SplinePath.tension": "0",
            "SplinePath.arcLengthSamplesPerSegment": "4", "SplinePath.includeDisabledPoints": "false"})
        # Streets are Roads (lanes and markings, .md/todo.md "Road system");
        # park paths plain trails.
        kind = "Road" if trail.get("lanes") else "TerrainTrail"
        attributes = {
            f"{kind}.terrainObjectName": TERRAIN_NAME,
            f"{kind}.halfWidth": f"{trail['half_width']:g}",
            f"{kind}.edgeHalfWidth": f"{trail['half_width'] + edge:g}",
            f"{kind}.strength": "1", f"{kind}.carveDepth": f"{depth:g}",
            f"{kind}.layer": str(layer), f"{kind}.crossableLayers": str(crossable),
            f"{kind}.sampleSpacing": "2", f"{kind}.simplifyTolerance": "0.05"}
        if kind == "Road":
            attributes |= {"Road.lanes": trail["lanes"], "Road.softEdge": f"{edge:g}",
                           "Road.wear": f"{ROAD_WEAR:g}"}
            if trail.get("curbs") is False:
                attributes["Road.curbs"] = "false"
        ET.SubElement(comps, f"{{{NS}}}{kind}", attributes)
        points = ET.SubElement(item, "children")
        for k, p in enumerate(trail["points"]):
            point = ET.SubElement(points, "item", name=f"Point {k + 1}", enabled="true")
            point.append(transform_xml(p))
            ET.SubElement(point, "components")
            ET.SubElement(point, "children")
    return group


def set_layers(manager):
    """The TerrainManager element's paint layers."""
    layers = manager.find("TerrainManager.terrainLayers")
    for child in list(layers):
        layers.remove(child)
    for material in PAINT_LAYERS:
        ET.SubElement(layers, "item", material=material)


def hash01(*values):
    h = 2166136261
    for v in values:
        for byte in struct.pack("<d", float(v)):
            h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
    return h / 0xFFFFFFFF


def tree_placements(trees, ground):
    """A woodland tree per living street tree, its size class and scale from
    the trunk diameter. (asset, (x, y, z), yaw, scale, stretch)."""
    crowns = json.loads(CROWNS.read_text(encoding="utf-8"))["crowns"]
    placements = []
    for r in trees:
        try:
            lat, lon = float(r["latitude"]), float(r["longitude"])
        except (KeyError, TypeError, ValueError):
            continue
        dbh = float(r.get("tree_dbh") or 0)
        x, z = (float(v) for v in city_ground.local(lon, lat))
        shift_x, shift_z = city_ground.rotate(*TREE_DATUM_SHIFT)
        x, z = x + float(shift_x), z + float(shift_z)
        seed = float(r.get("tree_id") or (x * 7 + z))
        size = "small" if dbh < 6 else "medium" if dbh < 14 else "large"
        choices = TREE_PREFABS[size]
        key = choices[int(hash01(seed, 1.0) * len(choices)) % len(choices)]
        radius = 1.0 + TREE_CROWN_PER_INCH * max(dbh, 1.0)
        scale = min(max(radius / max(crowns[key]["radius"], 0.3), TREE_SCALE[0]), TREE_SCALE[1])
        asset = f"Assets/Prefabs/Woodland/{key}.prefab"
        placements.append((asset, (x, float(ground.at(x, z)), z), hash01(seed, 2.0) * 360.0, round(scale, 3),
                           (1.0, 1.0, 1.0)))
    return placements


def layer_templates():
    """Each streetscape layer's TerrainObjectLayer settings (the archive's
    template; the TerrainManager's objectLayerSettings mirror them)."""
    # Trees as the landscape demo's forest (user, 2026-12-03: "city LODs and
    # culling like landscape_demo"): near trees to 900 m, then far objects,
    # impostors past 4 km; shadows of LOD 1 to 200 m, far shadows to 900 m.
    common = {"type": "TerrainObjectLayer", "farObjects": True, "colliderCellSize": 128.0, "colliderCellRadius": 1,
              "viewDistance": 900.0, "lod1Distance": 60.0, "lod2Distance": 300.0, "lodReferenceHeight": 20.0,
              "shadowDistance": 200.0, "farShadowDistance": 900.0, "shadowFadeWidth": 100.0, "shadowLod": 1,
              "farImpostors": True, "farImpostorDistance": 4000.0, "allowStretch": False}
    return {
        TREE_LAYER: common | {"layerName": TREE_LAYER},
        PARK_TREE_LAYER: common | {"layerName": PARK_TREE_LAYER},
    }


def archive_layers():
    """[(layer name, template, placements in the city frame, exact)] from
    .local/city/streetscape.json (build_city_blockout.py writes them into the
    object archive with the buildings); empty without it."""
    if not STREETSCAPE.exists():
        print(f"no {STREETSCAPE.relative_to(ROOT)}: run tools/city_streets.py for the street and park trees")
        return []
    data = json.loads(STREETSCAPE.read_text(encoding="utf-8"))
    templates = layer_templates()
    return [(name, templates[name], [(p[0], tuple(p[1]), p[2], p[3], tuple(p[4])) for p in data[name]],
             name == CURB_LAYER) for name in STREETSCAPE_LAYERS if name in data]


def archive_cells(layers):
    """{(cx, cz): [(layer, cell-local placements, exact)]} for
    terrain_object_archive.write, each placement in the cell holding it."""
    span = city_ground.SPAN
    cells = {}
    for name, _, placements, exact in layers:
        per_cell = {}
        for asset, (x, y, z), yaw, scale, stretch in placements:
            cx, cz = math.floor(x / span), math.floor(z / span)
            if max(abs(cx), abs(cz)) > city_ground.EXTENT:
                continue
            per_cell.setdefault((cx, cz), []).append((asset, (x - cx * span, y, z - cz * span), yaw, scale, stretch))
        for cell, items in per_cell.items():
            cells.setdefault(cell, []).append((name, items, exact))
    return cells


def add_layer_settings(manager):
    """The TerrainManager's objectLayerSettings for the streetscape layers."""
    settings = manager.find("TerrainManager.objectLayerSettings")
    settings.attrib.pop("_arrayEncoding", None)
    for item in list(settings):
        if item.get("name") in STREETSCAPE_LAYERS + RETIRED_LAYERS:
            settings.remove(item)
    for name, template in layer_templates().items():
        flag = lambda key: "true" if template.get(key, False) else "false"
        entry = ET.SubElement(ET.SubElement(settings, "item", name=name), "settings", {
            "viewDistance": f"{template['viewDistance']:g}", "lod1Distance": f"{template['lod1Distance']:g}",
            "lod2Distance": f"{template['lod2Distance']:g}", "lodHysteresis": "0.75",
            "lodReferenceHeight": f"{template.get('lodReferenceHeight', 0):g}",
            "screenLodSelection": "false", "screenLod1Pixels": "300", "screenLod2Pixels": "80",
            "shadowDistance": f"{template['shadowDistance']:g}",
            "farShadowDistance": f"{template.get('farShadowDistance', 0):g}",
            "shadowFadeWidth": f"{template.get('shadowFadeWidth', 1):g}",
            "shadowLod": f"{template.get('shadowLod', -1):g}", "farObjects": flag("farObjects"),
            "farImpostors": flag("farImpostors"),
            "farImpostorDistance": f"{template.get('farImpostorDistance', 4000):g}",
            "snapToGround": "0", "conformToGround": "0",
            "detailLayer": "Trees" if name in (TREE_LAYER, PARK_TREE_LAYER) else "Props"})
        ET.SubElement(entry, "components", _arrayEncoding="spaceSeparatedNumbers")


def add_curbs(item):
    """The RoadCurbs component on the terrain object (replacing any): curbs
    swept along every Road, built per cell as the cells load."""
    components = item.find("components")
    for old in components.findall(f"{{{NS}}}RoadCurbs"):
        components.remove(old)
    ET.SubElement(components, f"{{{NS}}}RoadCurbs", {
        "RoadCurbs.terrainObjectName": "", "RoadCurbs.material": CURB_MATERIAL, "RoadCurbs.cornerRadius": "3",
        "RoadCurbs.curbWidth": "0.15", "RoadCurbs.reveal": "0.02", "RoadCurbs.bury": "0.12",
        "RoadCurbs.colliders": "true"})


def update_archive(layers):
    """Puts the streetscape layers into the object archive, keeping its other
    layers (the buildings) as they are."""
    import terrain_object_archive as toa
    if not ARCHIVE.exists():
        print(f"no {ARCHIVE.relative_to(ROOT)}: run tools/build_city_blockout.py (it writes the buildings and these)")
        return None
    header, templates, cells = toa.read(ARCHIVE)
    ours = {name for name, *_ in layers} | set(RETIRED_LAYERS)
    templates = [(n, t) for n, t in templates if n not in ours] + [(n, t) for n, t, *_ in layers]
    kept = {cell: [entry for entry in entries if entry[0] not in ours] for cell, entries in cells.items()}
    for cell, entries in archive_cells(layers).items():
        kept.setdefault(cell, []).extend(entries)
    return toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                     header["cell_depth"], templates, kept)


def update_scene():
    """Replaces the scene's Streets group and paint layers in place."""
    ET.register_namespace("components", NS)
    tree = ET.parse(SCENE)
    objects = tree.getroot().find("objects")
    for item in list(objects):
        if item.get("name") in (STREETS_GROUP, PARK_PATHS_GROUP):
            objects.remove(item)
        manager = item.find(f"components/{{{NS}}}TerrainManager")
        if manager is not None and item.get("name") == TERRAIN_NAME:
            set_layers(manager)
            add_layer_settings(manager)
            add_curbs(item)
    for item in scene_items():
        objects.append(item)
    ET.indent(tree.getroot(), "  ")
    text = '<?xml version="1.0"?>\n' + ET.tostring(tree.getroot(), encoding="unicode") + "\n"
    SCENE.write_text(text, encoding="utf-8", newline="\n")
    # Pieces of one street joined into continuous roads, then their sidewalks
    # (W lanes, measured to the building line), if the buildings' archive is
    # there to measure against (city_join_roads.py runs city_sidewalks.py).
    import city_join_roads
    import city_sidewalks
    if city_sidewalks.ARCHIVE.exists():
        print("joined roads", city_join_roads.apply())


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--refresh", action="store_true", help="fetch the map data again")
    parser.add_argument("--roads-only", action="store_true",
                        help="rebuild only the street runs and the scene's road groups (no paint, archive or trees)")
    args = parser.parse_args()
    if not city_ground.GRID_CACHE.exists():
        raise SystemExit("no ground grid: run tools/city_ground.py first")
    ground = city_ground.Ground()
    layers, streets = fetch(args.refresh)
    if args.roads_only:
        trails = street_trails(streets, ground)
        TRAILS.write_text(json.dumps(trails), encoding="utf-8")
        if SCENE.exists():
            update_scene()
        print({"trails": len(trails), "without_curbs": sum(1 for t in trails if t.get("curbs") is False)})
        return
    print({name: len(records) for name, records in layers.items()} | {"centerlines": len(streets)}, flush=True)
    write_materials()
    roadbed, parks = geometries(layers["roadbed"]), geometries(layers["parks"])
    green_parks = geometries([r for r in layers["parks"] if not paved_park_feature(r)])
    paved_parks = geometries([r for r in layers["parks"] if paved_park_feature(r)])
    osm = city_parks.Parks(parks, roadbed, ground.heights, args.refresh)
    planes, stats = paint(roadbed, green_parks, osm, ground.heights, paved_parks)
    curbs, trees = fetch_streetscape(args.refresh)
    lushness = weeds(planes, curbs)
    stats["weedy_paving_km2"] = round(float((lushness * (planes[ASPHALT] + planes[CONCRETE])).sum())
                                      * city_ground.SPACING ** 2 / 1e6, 2)
    city_ground.write_paint(planes, lushness)
    trails = street_trails(streets, ground)
    TRAILS.write_text(json.dumps(trails), encoding="utf-8")
    points = sum(len(t["points"]) for t in trails)
    paths = osm.path_trails(ground)
    city_parks.PATHS.write_text(json.dumps(paths), encoding="utf-8")
    crowns = json.loads(CROWNS.read_text(encoding="utf-8"))["crowns"]
    streetscape = {
                   TREE_LAYER: tree_placements(trees, ground),
                   PARK_TREE_LAYER: osm.tree_placements(ground, crowns, hash01)}
    STREETSCAPE.write_text(json.dumps({name: [[p[0], list(p[1]), p[2], p[3], list(p[4])] for p in items]
                                       for name, items in streetscape.items()}), encoding="utf-8")
    archive_size = update_archive(archive_layers())
    if SCENE.exists():
        update_scene()
    print(stats | {"trails": len(trails), "trail_points": points,
                   "paint_mib": round(city_ground.PAINT.stat().st_size / 2**20, 1),
                   "curb_lines": len(curbs),
                   "street_trees": len(streetscape[TREE_LAYER]), "park_paths": len(paths),
                   "park_path_points": sum(len(t["points"]) for t in paths)} | osm.counts | {
                   "object_archive_mib": round((archive_size or 0) / 2**20, 2)})


if __name__ == "__main__":
    main()
