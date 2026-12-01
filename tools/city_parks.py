"""Manhattan park interiors for the city scene (.md/todo.md, City stage 3 part 5)
from OpenStreetMap: paths, lawns, woods, water, ball fields and park trees.

tools/city_streets.py calls this (paint shares, path trails, park trees); it
is not run on its own. Data: one Overpass query over the island band
(city_ground.FINE_HALF_WIDTH), cached in .local/city/parks/osm.json
(--refresh in city_streets.py fetches it again). OpenStreetMap data is
(c) OpenStreetMap contributors, ODbL.

  Areas (anywhere in the band, never over the roadbed): water (lakes, the
  reservoir) paints the bed layer; woods and scrub a forest floor (soil and
  grass); lawns and gardens grass; dirt fields, dog runs and wetland soil;
  playgrounds, courts, running tracks, plazas and bare rock concrete.
  Paths and trees stay on Manhattan's islands (island_mask).
  Paths (inside the NYC park polygons only; sidewalks, crossings and traffic
  islands are the street's): footways, paths, cycleways, bridleways, steps,
  tracks and pedestrian streets as terrain trails, asphalt, concrete (paving
  stones) or soil (unpaved) by their surface, widths from the tag or a
  default per kind.
  Trees: each mapped tree inside a park, plus a scatter in woods away from
  the mapped ones and the paths: woodland prefabs (conifers where the tree
  is needle-leaved).
"""

import json
import math
import subprocess

import numpy as np
import shapely
from shapely.geometry import LineString, Polygon

import city_ground

CACHE = city_ground.CACHE / "parks"
OSM = CACHE / "osm.json"
PATHS = city_ground.CACHE / "park_paths.json"
OVERPASS = ("https://overpass-api.de/api/interpreter", "https://overpass.kumi.systems/api/interpreter",
            "https://overpass.private.coffee/api/interpreter")
QUERY = """[out:json][timeout:900];
(
  way["highway"~"^(footway|path|cycleway|bridleway|pedestrian|steps|track)$"](poly:"{poly}");
  way["natural"~"^(wood|water|scrub|bare_rock|sand|beach|wetland)$"](poly:"{poly}");
  relation["natural"~"^(wood|water|scrub)$"](poly:"{poly}");
  way["landuse"~"^(forest|grass|reservoir|basin)$"](poly:"{poly}");
  relation["landuse"~"^(forest|reservoir)$"](poly:"{poly}");
  way["leisure"~"^(pitch|playground|track|garden|dog_park)$"](poly:"{poly}");
  node["natural"="tree"](poly:"{poly}");
);
out geom;
"""

# Paint classes of the areas (city_streets.paint mixes them).
WATER, WOODS, SOIL, PAVED, GRASS = "water", "woods", "soil", "paved", "grass"
UNPAVED = {"dirt", "earth", "ground", "unpaved", "compacted", "gravel", "fine_gravel", "pebblestone", "sand",
           "mud", "woodchips", "grass", "clay", "rock"}
STONE = {"paving_stones", "sett", "cobblestone", "concrete", "concrete:plates", "concrete:lanes", "paved",
         "unhewn_cobblestone", "bricks", "stone", "wood", "metal", "tartan", "acrylic", "rubber"}
PATH_WIDTHS = {"footway": 2.4, "path": 1.6, "cycleway": 3.0, "bridleway": 3.0, "steps": 2.4, "track": 3.0,
               "pedestrian": 5.0}
PATH_EDGE = 0.3                 # m of soft edge
PATH_DEPTH = 0.03               # m the path sinks
PATH_SIMPLIFY = 0.5             # m
PATH_MIN_LENGTH = 10.0          # m: shorter runs are dropped
PARK_MARGIN = 6.0               # m past the park polygons a path may run (entrances)
WOODS_SOIL = 0.45               # share of soil on the woods floor (the rest grass)

# Park trees: woodland prefabs (crown table keys) by kind, with weights.
PARK_TREES = [("Oaks/Medium_oak_tree_001", 3), ("Oaks/Medium_oak_tree_002", 3), ("Oaks/Medium_oak_tree_003", 3),
              ("Oaks/Big_oak_tree_001", 2), ("Oaks/Big_oak_tree_002", 2), ("Oaks/Big_oak_tree_003", 1),
              ("Broadleaf/Broadleaf_slender_01", 2), ("Broadleaf/Broadleaf_upright_01", 1)]
PARK_CONIFERS = [("Conifers/Pine_scots_01", 2), ("Conifers/Spruce_tall_01", 1), ("Conifers/Spruce_young_01", 1)]
TREE_CROWN = (3.0, 6.5)         # m: the crown radius a park tree is scaled to (random within)
TREE_SCALE = (0.5, 1.6)
WOODS_SPACING = 7.0             # m: scatter grid in woods
WOODS_CLEAR = 3.5               # m from a mapped tree
PATH_CLEAR = 1.5                # m past a path's half width
ISLAND_MIN_CELLS = 2000         # grid vertices: smaller land pieces are dropped
ISLAND_REACH = 4000.0           # m from the avenue axis: farther islands are the Bronx's
ISLAND_GROW = 4                 # vertices (16 m) of reach into the water: piers and seawalls


def island_mask(heights):
    """Manhattan's islands on the vertex grid (Manhattan, Randall's and Wards,
    Roosevelt, Governors, Liberty, Ellis): land pieces that touch neither the
    map's long sides nor its ends. Paths and park trees stay on them (the
    facing shores are backdrop)."""
    from scipy import ndimage
    labels, count = ndimage.label(heights > city_ground.WATER_BELOW)
    n = labels.shape[0]
    side = int(city_ground.FINE_HALF_WIDTH / city_ground.SPACING) - 10
    lo, hi = n // 2 - side, n // 2 + side
    edge = set(np.unique(labels[:, :lo])) | set(np.unique(labels[:, hi:])) |         set(np.unique(labels[0])) | set(np.unique(labels[-1]))
    sizes = ndimage.sum(np.ones_like(labels), labels, range(1, count + 1))
    centres = ndimage.center_of_mass(np.ones_like(labels), labels, range(1, count + 1))
    keep = np.zeros(count + 1, dtype=bool)
    for label in range(1, count + 1):
        x = city_ground.FIRST + centres[label - 1][1] * city_ground.SPACING
        keep[label] = (label not in edge and sizes[label - 1] >= ISLAND_MIN_CELLS and abs(x) < ISLAND_REACH)
    return ndimage.binary_dilation(keep[labels], iterations=ISLAND_GROW)


def on_mask(mask, xs, zs):
    n = mask.shape[0]
    col = np.clip(np.rint((np.asarray(xs) - city_ground.FIRST) / city_ground.SPACING).astype(int), 0, n - 1)
    row = np.clip(np.rint((np.asarray(zs) - city_ground.FIRST) / city_ground.SPACING).astype(int), 0, n - 1)
    return mask[row, col]


def poly_string():
    low = city_ground.FIRST
    high = low + (city_ground.SIDE - 1) * city_ground.SPACING
    half = city_ground.FINE_HALF_WIDTH
    lon, lat = city_ground.lonlat(np.array([-half, half, half, -half]), np.array([low, low, high, high]))
    return " ".join(f"{b:.6f} {a:.6f}" for a, b in zip(lon, lat))


def fetch(refresh):
    if OSM.exists() and not refresh:
        return json.loads(OSM.read_text(encoding="utf-8"))["elements"]
    CACHE.mkdir(parents=True, exist_ok=True)
    query = CACHE / "query.txt"
    query.write_text(QUERY.format(poly=poly_string()), encoding="utf-8")
    temporary = OSM.with_suffix(".tmp")
    for url in OVERPASS:
        result = subprocess.run(["curl", "-sS", "-f", "-m", "1200", "-A", "city-map-bake/1.0",
                                 "--data-urlencode", f"data@{query}", url, "-o", str(temporary)])
        if result.returncode == 0:
            temporary.replace(OSM)
            return json.loads(OSM.read_text(encoding="utf-8"))["elements"]
        print(f"overpass {url} failed ({result.returncode})", flush=True)
    raise SystemExit("no Overpass server answered: try again later")


def coords(geometry):
    lon = np.array([p["lon"] for p in geometry])
    lat = np.array([p["lat"] for p in geometry])
    x, z = city_ground.local(lon, lat)
    return np.stack([x, z], axis=1)


def area_class(tags):
    natural, landuse, leisure = tags.get("natural"), tags.get("landuse"), tags.get("leisure")
    surface = tags.get("surface")
    if natural == "water" or landuse in ("reservoir", "basin"):
        return WATER
    if natural in ("wood", "scrub", "shrubbery") or landuse == "forest":
        return WOODS
    if natural in ("sand", "beach", "wetland") or leisure == "dog_park":
        return SOIL
    if natural == "bare_rock" or leisure in ("playground", "track"):
        return PAVED
    if leisure == "pitch":
        if surface in UNPAVED - {"grass"}:
            return SOIL
        if surface in STONE or surface == "asphalt":
            return PAVED
        return GRASS
    if landuse == "grass" or leisure == "garden":
        return GRASS
    if tags.get("highway") == "pedestrian" and tags.get("area") == "yes":
        return PAVED
    return None


def polygon_of(element):
    """A way's closed ring or a multipolygon relation's outers minus inners (projected)."""
    if element["type"] == "way":
        points = element.get("geometry") or []
        if len(points) < 4 or points[0] != points[-1]:
            return None
        polygon = shapely.make_valid(Polygon(coords(points)))
        return polygon if not polygon.is_empty else None
    rings = {"outer": [], "inner": []}
    for member in element.get("members", []):
        if member.get("type") == "way" and member.get("geometry") and len(member["geometry"]) >= 2:
            rings["inner" if member.get("role") == "inner" else "outer"].append(LineString(coords(member["geometry"])))
    if not rings["outer"]:
        return None
    outer = shapely.union_all(list(shapely.polygonize(rings["outer"]).geoms))
    if rings["inner"]:
        outer = outer.difference(shapely.union_all(list(shapely.polygonize(rings["inner"]).geoms)))
    outer = shapely.make_valid(outer)
    return outer if not outer.is_empty else None


def path_style(tags):
    """(half width, paint layer key) of a park path, or None for the street's ways."""
    kind = tags.get("highway")
    if kind not in PATH_WIDTHS or tags.get("footway") in ("sidewalk", "crossing", "traffic_island"):
        return None
    if tags.get("area") == "yes" or tags.get("indoor") == "yes" or tags.get("tunnel") or tags.get("layer", "0") not in ("0",):
        return None
    try:
        width = float(tags.get("width", "").replace("m", "").strip())
    except ValueError:
        width = PATH_WIDTHS[kind]
    width = min(max(width, 1.0), 12.0)
    surface = tags.get("surface")
    if kind == "bridleway" and surface is None:
        surface = "fine_gravel"
    layer = "soil" if surface in UNPAVED else "concrete" if surface in STONE or kind == "steps" else "asphalt"
    return width / 2, layer


class Parks:
    """The OSM features of the band, sorted for paint, trails and trees."""

    def __init__(self, parks, roadbed, heights, refresh=False):
        """parks, roadbed: projected shapely geometries (the NYC park and roadbed
        polygons); heights: the ground grid (island_mask)."""
        self.islands = island_mask(heights)
        elements = fetch(refresh)
        self.areas = {WATER: [], WOODS: [], SOIL: [], PAVED: [], GRASS: []}
        self.paths, self.trees = [], []
        for e in elements:
            tags = e.get("tags", {})
            if e["type"] == "node":
                self.trees.append((float(e["lon"]), float(e["lat"]), tags))
                continue
            kind = area_class(tags)
            if kind is not None:
                polygon = polygon_of(e)
                if polygon is not None:
                    self.areas[kind].append(polygon)
                continue
            style = path_style(tags) if e["type"] == "way" else None
            if style and len(e.get("geometry") or []) >= 2:
                self.paths.append((LineString(coords(e["geometry"])), *style))
        self.parks = shapely.make_valid(shapely.union_all(parks))
        self.park_reach = self.parks.buffer(PARK_MARGIN)
        self.roadbed = roadbed

    def area_geometries(self, kind):
        return self.areas[kind]

    def path_trails(self, ground):
        """Trails for the paths in parks, merged into runs per (layer, half width)."""
        groups = {}
        for line, half, layer in self.paths:
            if not self.park_reach.intersects(line):
                continue
            middle = line.interpolate(0.5, normalized=True)
            if not on_mask(self.islands, middle.x, middle.y):
                continue
            clipped = line.intersection(self.park_reach)
            groups.setdefault((layer, half), []).append(clipped)
        trails = []
        for (layer, half), lines in sorted(groups.items()):
            merged = shapely.line_merge(shapely.union_all(lines))
            for part in getattr(merged, "geoms", [merged]):
                if part.geom_type != "LineString" or part.length < PATH_MIN_LENGTH:
                    continue
                points = np.asarray(part.simplify(PATH_SIMPLIFY).coords)
                y = ground.at(points[:, 0], points[:, 1])
                trails.append({"name": f"Park path ({layer})", "half_width": round(half, 2), "layer": layer,
                               "points": [[round(float(x), 2), round(float(h), 2), round(float(z), 2)]
                                          for (x, z), h in zip(points, y)]})
        return trails

    def tree_placements(self, ground, crowns, hash01):
        """Mapped trees inside the parks and a scatter in woods:
        (asset, (x, y, z), yaw, scale, stretch)."""
        inside = self.parks.buffer(-0.5)
        shapely.prepare(inside)
        mapped = []
        if self.trees:
            xs, zs = city_ground.local(np.array([t[0] for t in self.trees]), np.array([t[1] for t in self.trees]))
            keep = shapely.contains_xy(inside, xs, zs) & on_mask(self.islands, xs, zs)
            mapped = [(float(x), float(z), t[2].get("leaf_type") == "needleleaved")
                      for x, z, t, k in zip(xs, zs, self.trees, keep) if k]
        woods = shapely.make_valid(shapely.union_all(self.areas[WOODS])) if self.areas[WOODS] else None
        blocked = shapely.union_all([line.buffer(half + PATH_CLEAR) for line, half, _ in self.paths
                                     if self.park_reach.intersects(line)] + self.areas[WATER])
        scattered = []
        if woods is not None:
            woods = woods.intersection(self.park_reach).difference(blocked)
            shapely.prepare(woods)
            minx, minz, maxx, maxz = woods.bounds
            xs = np.arange(minx, maxx, WOODS_SPACING)
            zs = np.arange(minz, maxz, WOODS_SPACING)
            gx, gz = np.meshgrid(xs, zs)
            gx, gz = gx.ravel(), gz.ravel()
            jx = np.array([hash01(a, b, 3.0) for a, b in zip(gx, gz)]) - 0.5
            jz = np.array([hash01(a, b, 4.0) for a, b in zip(gx, gz)]) - 0.5
            gx, gz = gx + jx * WOODS_SPACING * 0.8, gz + jz * WOODS_SPACING * 0.8
            keep = shapely.contains_xy(woods, gx, gz) & on_mask(self.islands, gx, gz)
            gx, gz = gx[keep], gz[keep]
            if mapped:
                tree_points = shapely.points(np.array([(x, z) for x, z, _ in mapped]))
                index = shapely.STRtree(tree_points)
                near = index.query(shapely.points(np.stack([gx, gz], axis=1)), predicate="dwithin",
                                   distance=WOODS_CLEAR)
                crowded = np.zeros(len(gx), dtype=bool)
                crowded[near[0]] = True
                gx, gz = gx[~crowded], gz[~crowded]
            scattered = [(float(x), float(z), False) for x, z in zip(gx, gz)]

        def pick(table, seed):
            total = sum(w for _, w in table)
            at = hash01(seed, 5.0) * total
            for key, weight in table:
                at -= weight
                if at <= 0:
                    return key
            return table[-1][0]

        placements = []
        for x, z, conifer in mapped + scattered:
            seed = x * 7.13 + z * 3.71
            key = pick(PARK_CONIFERS if conifer else PARK_TREES, seed)
            radius = TREE_CROWN[0] + (TREE_CROWN[1] - TREE_CROWN[0]) * hash01(seed, 6.0)
            scale = min(max(radius / max(crowns[key]["radius"], 0.3), TREE_SCALE[0]), TREE_SCALE[1])
            placements.append((f"Assets/Prefabs/Woodland/{key}.prefab", (x, float(ground.at(x, z)), z),
                               hash01(seed, 7.0) * 360.0, round(scale, 3), (1.0, 1.0, 1.0)))
        self.counts = {"park_trees_mapped": len(mapped), "park_trees_scattered": len(scattered)}
        return placements
