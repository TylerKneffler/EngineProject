"""Street and roof furniture of the abandoned city (.md/apocalypse_notes.md), placed where
New York's open survey data puts it: four object layers in the setting's own object
archive (Assets/Apocalypse/Terrain/Manhattan/world.objects), streamed and drawn instanced
with the terrain's cells like the overgrowth:

  Street furniture    small sidewalk items: litter baskets, phone kiosks, benches, bicycle
                      racks, parking meters, mailboxes, newspaper boxes, bollards, cones,
                      barriers
  Street structures   subway entrances, bus shelters, newsstands, sidewalk sheds, food
                      carts, dumpsters
  Roof furniture      water tanks
  Roof units          cooling towers and air conditioning units

The models come from Assets/Apocalypse/Street/pieces.json ({category: [{prefab, width,
height, depth, triangles}]}, each model's front along +z, its base at y = 0), read on
every run: a category without a prefab is skipped and reported. Street lights, traffic
signals, stop and name signs and hydrants are the roads' RoadKit rows, not placed here.

Surveyed placements (SURVEYED, sheds(), roof()): each surveyed point is taken to the city
frame (tools/city_ground.py), moved by its dataset's DATUM_SHIFT, and snapped to the
sidewalk of the nearest road of the scene (apocalypse_overgrowth.roads): on its side of
the road, at its place along it, at the category's distance from the curb (SIDEWALK),
facing the road, the sidewalk or along it. A spot inside a building footprint
(City/Manhattan/buildings.records), on a roadbed or on another item is moved along the
street (NUDGES), else the point is dropped (counted). Sheds are laid along the street
fronts of the buildings with an active shed permit; water tanks stand on the buildings
with a tank inspection on record, cooling towers where the planimetric survey drew them.

Fill (fill_*(), roof()): what has no survey, seeded by place so a rebuild lays it out the
same, and sparse: mailboxes and food carts at corners, newspaper boxes beside subway
entrances, dumpsters in side streets, barriers and cones at the ends of sheds, water
tanks on older tall buildings without an inspection record, small roof units.

Data (cached in .local/city/street_furniture, fetched when missing; --refresh fetches
again; sources.json there records id, name, URL, terms and rows of each):
  MTA Subway Entrances and Exits: 2024           data.ny.gov i9wp-a4ja
  Bus Stop Shelters (NYC DOT)                    data.cityofnewyork.us t4f2-8md7
  DSNY Litter Basket Inventory                   8znf-7b2c
  LinkNYC Kiosk Locations (OTI)                  s4kf-3yrf
  Seating Locations (NYC DOT CityBench)          esmy-s8q5
  Bicycle Parking (NYC DOT CityRacks)            592z-n7dk
  Newsstands (NYC DOT)                           w9zq-xm8b
  Parking Meters Locations and Status (NYC DOT)  693u-uax6
  DOB NOW: Build - Approved Permits              rbx6-tga4 (sidewalk sheds in force on SHEDS_ON)
  Self-Reported Drinking Water Tank Inspection Results (DOHMH)   gjm4-k24g
  NYC Planimetric Database: Cooling Towers (OTI) x748-37q7
  OpenStreetMap (Overpass API): post boxes, newspaper boxes, bollards.
NYC Open Data and the State's open data are public under their terms of use (no licence
restriction); OpenStreetMap is (c) OpenStreetMap contributors, ODbL: attribution is due
where the game credits its data (.md/ATTRIBUTION.md).

Called by tools/build_apocalypse_city.py (apply(scene text)); on its own it reads the
built scene: python tools/apocalypse_street_furniture.py [--refresh] [--fetch | --check]
  --fetch   only fetch the data            --check   measure each dataset against the roads
"""

import datetime
import json
import math
import random
import re
import subprocess
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_overgrowth as overgrowth  # noqa: E402
import terrain_object_archive as toa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
ARCHIVE = overgrowth.ARCHIVE
SCENE = overgrowth.SCENE
PIECES = ASSETS / "Apocalypse" / "Street" / "pieces.json"       # the street model import writes it
RECORDS = ASSETS / "City" / "Manhattan" / "buildings.records"
CACHE = ROOT / ".local" / "city" / "street_furniture"
USER_AGENT = "asset-fetch/1.0"
PAGE = 20000
PAUSE = 2.0                     # seconds between requests (the portals throttle clients without a token)
SHEDS_ON = "2026-12-04"         # shed permits issued and not expired on this day
TANKS_YEAR = "2025"             # the tank inspections' reporting year (the last complete one)

FURNITURE, STRUCTURES, ROOF_TANKS, ROOF_UNITS = ("Street furniture", "Street structures", "Roof furniture",
                                                 "Roof units")
LAYER_OF = {"subway_entrance": STRUCTURES, "bus_shelter": STRUCTURES, "newsstand": STRUCTURES,
            "sidewalk_shed": STRUCTURES, "food_cart": STRUCTURES, "dumpster": STRUCTURES,
            "water_tower": ROOF_TANKS, "roof_ac": ROOF_UNITS}       # every other category: FURNITURE
# Categories of pieces.json this tool never places: the roads' RoadKit has them (or nothing surveys them).
ROAD_KIT = ("street_light", "traffic_signal", "pedestrian_signal", "sign_one_way", "sign_stop", "sign_street_name",
            "sign_parking")
UNUSED = ("planter",)

NYC_TERMS = "NYC Open Data terms of use (public data, no licence restriction): https://opendata.cityofnewyork.us/overview/#termsofuse"
NYS_TERMS = "New York State Open Data terms of use (public data; MTA open data): https://data.ny.gov/download/77gx-ii52/application/pdf"
NYC = "data.cityofnewyork.us"
# name: Socrata dataset (domain, id, title, rows wanted, columns wanted, longitude and latitude columns).
DATASETS = {
    "subway": dict(domain="data.ny.gov", id="i9wp-a4ja", title="MTA Subway Entrances and Exits: 2024",
                   where="borough='M'", terms=NYS_TERMS, lon="entrance_longitude", lat="entrance_latitude",
                   select="station_id,stop_name,entrance_type,entrance_latitude,entrance_longitude"),
    "bus_shelters": dict(domain=NYC, id="t4f2-8md7", title="Bus Stop Shelters", where="boro_name='MANHATTAN'",
                         select="shelter_id,on_street,corner,latitude,longitude"),
    "litter_baskets": dict(domain=NYC, id="8znf-7b2c", title="DSNY Litter Basket Inventory",
                           where="borough='MANHATTAN'", select="basketid,baskettype,latitude,longitude"),
    "link_kiosks": dict(domain=NYC, id="s4kf-3yrf", title="LinkNYC Kiosk Locations",
                        where="boro='Manhattan' AND link_installation_status='Live'",
                        select="link_site_id,planned_kiosk_type,latitude,longitude"),
    "seating": dict(domain=NYC, id="esmy-s8q5", title="Seating Locations", where="boroname='Manhattan'",
                    select="siteid,asset_subtype,latitude,longitude"),
    "bike_parking": dict(domain=NYC, id="592z-n7dk", title="Bicycle Parking", where="boroname='Manhattan'",
                         select="site_id,racktype,latitude,longitude"),
    "newsstands": dict(domain=NYC, id="w9zq-xm8b", title="Newsstands", where="boro_name='Manhattan'",
                       select="news_stand_,latitude,longitude"),
    "parking_meters": dict(domain=NYC, id="693u-uax6", title="Parking Meters Locations and Status",
                           where="borough='Manhattan' AND status='Active'", lon="long", lat="lat",
                           select="meter_number,facility,side_of_street,lat,long"),
    "sidewalk_sheds": dict(domain=NYC, id="rbx6-tga4", title="DOB NOW: Build - Approved Permits",
                           where=f"borough='Manhattan' AND work_type='Sidewalk Shed' AND "
                                 f"permit_status='Permit Issued' AND expired_date > '{SHEDS_ON}T00:00:00'",
                           select="bin,house_no,street_name,expired_date,latitude,longitude"),
    "water_tanks": dict(domain=NYC, id="gjm4-k24g", title="Self-Reported Drinking Water Tank Inspection Results",
                        where=f"borough='MANHATTAN' AND reporting_year='{TANKS_YEAR}'", select="bin,tank_num"),
    "cooling_towers": dict(domain=NYC, id="x748-37q7", title="NYC Planimetric Database: Cooling Towers",
                           where="bin >= 1000000 AND bin < 2000000", select="bin,the_geom"),
}
OVERPASS = "https://overpass-api.de/api/interpreter"
OSM_QUERY = ('[out:json][timeout:180];area["wikidata"="Q11299"]["boundary"="administrative"]->.a;'
             '(node["amenity"="post_box"](area.a);node["barrier"="bollard"](area.a);'
             'node["amenity"="vending_machine"]["vending"="newspapers"](area.a););out body qt;')
OSM_TERMS = "(c) OpenStreetMap contributors, Open Database License (ODbL) 1.0: https://www.openstreetmap.org/copyright"

# Metres east, north added to a dataset's points before snapping: the survey's offset from
# the frame of the building footprints and road centre lines, as measured by --check (the
# fit of each point's distance from its curb against the side of the street it is on; the
# Street Tree Census needed 1.8 m north, city_streets.TREE_DATUM_SHIFT). Datasets not
# named get none. Measured 2026-12-04 (offset east, north of the data; spread of the fit):
# parking meters 0.08, -0.86 (0.8 m); bicycle racks -0.03, -0.74 (1.7); Link kiosks -0.11,
# -0.69 (1.1); seating -0.09, -0.42 (2.3): the same way as the trees (-0.02, -1.66 by this
# fit), shifted. Not shifted, their fits being looser than their offsets: subway entrances
# -0.89, 0.25 (2.8); bus shelters -0.18, -0.15 (2.0; coordinates rounded to 11 m); newsstands
# 0.59, -0.25 (5.2); litter baskets 0.50, -0.44 (3.6; two in three lie in the corner lot, 8 m
# behind the curb: located by corner, not surveyed); OpenStreetMap post boxes 0.42, 0.22 (1.9).
DATUM_SHIFT = {"parking_meters": (-0.08, 0.86), "bike_parking": (0.03, 0.74), "link_kiosks": (0.11, 0.69),
               "seating": (0.09, 0.42)}

# --- surveyed sidewalk items -------------------------------------------------------

# category: (dataset, the rows that count). Laid out in this order: the larger first.
SURVEYED = [
    ("subway_entrance", "subway", lambda r: r.get("entrance_type") in ("Stair", "Stair/Escalator", "Escalator")),
    ("bus_shelter", "bus_shelters", None),
    ("newsstand", "newsstands", None),
    ("phone_booth", "link_kiosks", None),
    ("bench", "seating", lambda r: "LEANING" not in (r.get("asset_subtype") or "")),
    ("mailbox", "osm", lambda r: r["tags"].get("amenity") == "post_box"),
    ("newspaper_box", "osm", lambda r: r["tags"].get("amenity") == "vending_machine"),
    ("parking_meter", "parking_meters", lambda r: (r.get("facility") or "on street").lower() == "on street"),
    ("bike_rack", "bike_parking", lambda r: r.get("racktype") != "Bike Corral"),      # corrals stand in the roadbed
    ("litter_basket", "litter_baskets", lambda r: r.get("baskettype") != "Parks Basket"),
    ("bollard", "osm", lambda r: r["tags"].get("barrier") == "bollard"),
]
# category: (what its front (+z) faces: the road, the sidewalk ("walk") or along the street; metres
# between the curb and its near edge, None: its back against the building line).
SIDEWALK = {
    "subway_entrance": ("along", 0.6), "bus_shelter": ("road", 0.6), "newsstand": ("walk", 0.5),
    "phone_booth": ("road", 0.5), "bench": ("road", None), "mailbox": ("walk", 0.5),
    "newspaper_box": ("walk", 0.45), "parking_meter": ("walk", 0.45), "bike_rack": ("road", 0.6),
    "litter_basket": ("road", 0.45), "bollard": ("road", 0.3), "food_cart": ("walk", 0.5),
    "dumpster": ("road", None), "barrier": ("road", 0.25), "cone": ("road", 0.3),
}
SNAP_REACH = 25.0               # m: a point farther than this from every sidewalk's curb is dropped
MIN_SIDEWALK = 1.5              # m: narrower sidewalks take nothing
ROADBED_MARGIN = 0.2            # m kept between an item and a roadbed's edge
NUDGES = (0.0, 1.5, -1.5, 3.0, -3.0, 4.5, -4.5, 6.0, -6.0, 8.0, -8.0, 10.0, -10.0, 13.0, -13.0, 16.0, -16.0)
WALL_GAP = 0.25                 # m between the building line and an item set against it
NEEDS_WALL = ("dumpster",)      # set against a building or not at all
TREE_CLEAR = 0.7                # m kept around a street tree's trunk

# --- sidewalk sheds ----------------------------------------------------------------

SHED_EDGE = 3.0                 # m: shorter footprint edges take no shed
SHED_STREET = 3.0               # m past the sidewalk's width a street front may stand back from the curb
SHED_FIT = (0.8, 1.25)          # a piece is stretched along the wall within this range to fill it
SHED_SQUEEZE = 0.6              # ...and across the sidewalk down to this share of its depth
SHED_ALIGNED = 0.8              # |cos| between a street front and its road at least

# --- fill ---------------------------------------------------------------------------

CORNER_FILL = {"mailbox": 0.12, "food_cart": 0.04}      # share of roads with one at a corner
MAILBOX_SPACING = 180.0         # m: no fill mailbox this near a surveyed one
FOOD_CART_SIDEWALK = 4.0        # m of sidewalk a food cart needs
CORNER_SETBACK = (11.0, 18.0)   # m from a road's end to its corner items
NEWSPAPER_CHANCE, NEWSPAPER_ROW = 0.5, (1, 3)           # per subway entrance: a row of boxes beside it
SIDE_STREET, DUMPSTER_CHANCE, DUMPSTER_BLOCK = 6.0, 0.15, 80.0   # roadbed half width at most; share; road length
SHED_END_BARRIER, SHED_END_CONES = 0.35, 0.3            # per building with a shed, at one end of it
TANK_FILL = dict(before=1960, floors=(6, 30), chance=0.12)       # buildings without an inspection record
UNIT_FILL = dict(floors=3, area=150.0, chance=0.15, count=(1, 3))
TANKS_MOST = 3                  # tanks per building at most
ROOF_EDGE = 1.0                # m kept from the roof's edge (plus half the item)
ROOF_MOST_HEIGHT = 200.0        # taller buildings are the scene's special meshes: nothing on them
UNIT_SCALE = (0.6, 2.5)         # a cooling tower's model scaled to its surveyed outline within this


def templates():
    common = {"type": "TerrainObjectLayer", "colliderCellSize": 128.0, "colliderCellRadius": 1, "farObjects": False,
              "farImpostors": False, "shadowLod": 1}
    return {
        FURNITURE: common | {"layerName": FURNITURE, "allowStretch": False, "viewDistance": 150.0,
                             "lod1Distance": 20.0, "lod2Distance": 60.0, "shadowDistance": 40.0,
                             "shadowFadeWidth": 15.0},
        STRUCTURES: common | {"layerName": STRUCTURES, "allowStretch": True, "viewDistance": 400.0,
                              "lod1Distance": 40.0, "lod2Distance": 140.0, "shadowDistance": 120.0,
                              "shadowFadeWidth": 30.0},
        ROOF_TANKS: common | {"layerName": ROOF_TANKS, "allowStretch": False, "viewDistance": 900.0,
                              "lod1Distance": 80.0, "lod2Distance": 300.0, "lodReferenceHeight": 8.0,
                              "shadowDistance": 150.0, "shadowFadeWidth": 40.0},
        ROOF_UNITS: common | {"layerName": ROOF_UNITS, "allowStretch": False, "viewDistance": 400.0,
                              "lod1Distance": 50.0, "lod2Distance": 150.0, "shadowDistance": 60.0,
                              "shadowFadeWidth": 20.0},
    }


# --- data ---------------------------------------------------------------------------

def curl(arguments, out):
    out.parent.mkdir(parents=True, exist_ok=True)
    temporary = out.with_name(out.name + ".part")
    subprocess.run(["curl", "-sS", "-f", "-A", USER_AGENT, "--retry", "6", "--retry-delay", "20", "-m", "600",
                    *arguments, "-o", str(temporary)], check=True)
    temporary.replace(out)
    time.sleep(PAUSE)


def note_source(name, entry):
    path = CACHE / "sources.json"
    sources = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    sources[name] = entry | {"fetched": datetime.date.today().isoformat()}
    path.write_text(json.dumps(sources, indent=1), encoding="utf-8")


def rows(name, refresh=False):
    """A dataset's rows: its cached pages, fetched when missing."""
    if name == "osm":
        return osm(refresh)
    spec, folder = DATASETS[name], CACHE / name
    url = f"https://{spec['domain']}/resource/{spec['id']}.json"
    out, page, fetched = [], 0, False
    while True:
        path = folder / f"p{page}.json"
        if refresh or not path.exists():
            curl(["-G", url] + [x for key, value in (("$where", spec["where"]), ("$select", spec["select"]),
                                                     ("$order", ":id"), ("$limit", PAGE), ("$offset", page * PAGE))
                                for x in ("--data-urlencode", f"{key}={value}")], path)
            fetched = True
        batch = json.loads(path.read_text(encoding="utf-8"))
        out += batch
        if len(batch) < PAGE:
            break
        page += 1
    if fetched:
        note_source(name, {"id": spec["id"], "name": spec["title"], "url": f"https://{spec['domain']}/d/{spec['id']}",
                           "query": spec["where"], "terms": spec.get("terms", NYC_TERMS), "rows": len(out)})
    return out


def osm(refresh=False):
    """OpenStreetMap nodes in Manhattan (post boxes, newspaper boxes, bollards) as rows with lon, lat, tags."""
    path = CACHE / "osm" / "nodes.json"
    if refresh or not path.exists():
        curl(["--data-urlencode", f"data={OSM_QUERY}", OVERPASS], path)
        count = len(json.loads(path.read_text(encoding="utf-8"))["elements"])
        note_source("osm", {"id": "overpass", "name": "OpenStreetMap nodes: post boxes, newspaper boxes, bollards",
                            "url": OVERPASS, "query": OSM_QUERY, "terms": OSM_TERMS, "rows": count})
    return [{"id": e["id"], "longitude": e["lon"], "latitude": e["lat"], "tags": e.get("tags", {})}
            for e in json.loads(path.read_text(encoding="utf-8"))["elements"] if e.get("type") == "node"]


def points(name, keep=None, shift=True):
    """(x, z, row) in the city frame of a dataset's rows with coordinates, moved by its datum shift."""
    import city_ground
    spec = DATASETS.get(name, {})
    lon_key, lat_key = spec.get("lon", "longitude"), spec.get("lat", "latitude")
    east, north = DATUM_SHIFT.get(name, (0.0, 0.0)) if shift else (0.0, 0.0)
    shift_x, shift_z = (float(v) for v in city_ground.rotate(east, north))
    out = []
    for row in rows(name):
        if keep and not keep(row):
            continue
        try:
            lon, lat = float(row[lon_key]), float(row[lat_key])
        except (KeyError, TypeError, ValueError):
            continue
        if not (40.6 < lat < 40.95 and -74.1 < lon < -73.85):
            continue
        x, z = (float(v) for v in city_ground.local(lon, lat))
        out.append((x + shift_x, z + shift_z, row))
    return out


def seeded(*key):
    return random.Random(zlib.crc32(":".join(str(k) for k in key).encode("utf-8")))


# --- the scene's roads and buildings ------------------------------------------------

class Streets:
    """The scene's roads (apocalypse_overgrowth.roads) for nearest-road queries: every
    segment filed in the squares of a grid it passes."""
    SQUARE = 32.0

    def __init__(self, scene_roads):
        self.roads, self.segments, self.grid, self.widest = [], [], {}, 0.0
        for lanes, pts in scene_roads:
            half, left, right = overgrowth.cross_section(lanes)
            starts, total = [], 0.0
            for i, (a, b) in enumerate(zip(pts, pts[1:])):
                length = math.dist((a[0], a[2]), (b[0], b[2]))
                starts.append(total)
                if length > 1e-6:
                    index = len(self.segments)
                    self.segments.append((len(self.roads), i, a[0], a[2], (b[0] - a[0]) / length,
                                          (b[2] - a[2]) / length, length))
                    for gx in range(math.floor(min(a[0], b[0]) / self.SQUARE), math.floor(max(a[0], b[0]) / self.SQUARE) + 1):
                        for gz in range(math.floor(min(a[2], b[2]) / self.SQUARE),
                                        math.floor(max(a[2], b[2]) / self.SQUARE) + 1):
                            self.grid.setdefault((gx, gz), []).append(index)
                total += length
            self.roads.append(dict(half=half, left=left, right=right, points=pts, starts=starts, total=total))
            self.widest = max(self.widest, half)

    def near(self, x, z, reach):
        """(distance from the centre line, road index, metres along it, side (+1 right of the
        road's direction, -1 left)) of every road segment within reach."""
        g, seen = self.SQUARE, set()
        for gx in range(math.floor((x - reach) / g), math.floor((x + reach) / g) + 1):
            for gz in range(math.floor((z - reach) / g), math.floor((z + reach) / g) + 1):
                for index in self.grid.get((gx, gz), ()):
                    if index in seen:
                        continue
                    seen.add(index)
                    road, i, ax, az, dx, dz, length = self.segments[index]
                    t = min(max((x - ax) * dx + (z - az) * dz, 0.0), length)
                    ox, oz = x - (ax + dx * t), z - (az + dz * t)
                    distance = math.hypot(ox, oz)
                    if distance <= reach:
                        # +across is the right-hand side looking along the road (TerrainTrails.cpp Across).
                        yield distance, road, self.roads[road]["starts"][i] + t, 1 if ox * dz - oz * dx >= 0 else -1

    def on_roadbed(self, x, z, margin=ROADBED_MARGIN):
        return any(distance < self.roads[road]["half"] + margin
                   for distance, road, _, _ in self.near(x, z, self.widest + margin))

    def snap(self, x, z, reach=SNAP_REACH, sidewalk=MIN_SIDEWALK):
        """(road index, metres along, side) of the sidewalk whose curb is nearest, or None."""
        best = None
        for distance, road, s, side in self.near(x, z, reach + self.widest):
            r = self.roads[road]
            if (r["left"] if side < 0 else r["right"]) >= sidewalk and distance - r["half"] <= reach:
                key = abs(distance - r["half"])
                if best is None or key < best[0]:
                    best = (key, road, s, side)
        return best and best[1:]

    def at(self, road, s, across):
        """((x, y, z), (dx, dz)): the point s metres along a road and across metres to its right
        (the roadbed's height there), and the road's direction."""
        r = self.roads[road]
        pts = r["points"]
        i = max(k for k, start in enumerate(r["starts"]) if start <= s or k == 0)
        a, b = pts[i], pts[i + 1]
        length = max(math.dist((a[0], a[2]), (b[0], b[2])), 1e-6)
        t = min(max((s - r["starts"][i]) / length, 0.0), 1.0)
        dx, dz = (b[0] - a[0]) / length, (b[2] - a[2]) / length
        return (a[0] + (b[0] - a[0]) * t + dz * across, a[1] + (b[1] - a[1]) * t,
                a[2] + (b[2] - a[2]) * t - dx * across), (dx, dz)


class Buildings:
    """The building records' footprints (city frame) and what stands where."""

    def __init__(self):
        import city_kit_test
        import shapely
        self.shapely = shapely
        self.records, self.shapes, self.by_bin = [], [], {}
        for record in city_kit_test.ebin_loads(RECORDS.read_bytes())["buildings"]:
            polygons = city_kit_test.outline_polygons(record)
            if polygons:
                self.by_bin.setdefault(str(record.get("bin", "")), []).append(len(self.records))
                self.records.append(record)
                self.shapes.append(polygons[0] if len(polygons) == 1 else shapely.unary_union(polygons))
        self.tree = shapely.STRtree(self.shapes)
        # The kit buildings' own roof heights (their floors on the kit's grid), where the layout wrote them.
        self.kit_roofs = {}
        if overgrowth.KIT_BUILDINGS.exists():
            kits = {}
            for building in json.loads(overgrowth.KIT_BUILDINGS.read_text(encoding="utf-8")):
                kit = kits.setdefault(building["kit"], json.loads(
                    (overgrowth.KITS / building["kit"] / "kit.json").read_text(encoding="utf-8")))
                self.kit_roofs[str(building["bin"])] = (building["origin"][1] + kit["ground"] + kit.get(
                    "firstFloorRaise", 0.0) + (building["floors"] - 1) * kit["floor"])

    def at(self, x, z):
        """The indices of the buildings whose footprint holds the point."""
        return self.tree.query(self.shapely.Point(x, z), predicate="intersects")

    def inside(self, x, z):
        return len(self.at(x, z)) > 0

    def roof(self, index):
        record = self.records[index]
        return self.kit_roofs.get(str(record.get("bin", "")), float(record["roof"]))


class Occupied:
    """Circles on the ground that items keep off: placed items and street trees."""
    SQUARE = 6.0

    def __init__(self):
        self.grid = {}

    def add(self, x, z, radius):
        self.grid.setdefault((math.floor(x / self.SQUARE), math.floor(z / self.SQUARE)), []).append((x, z, radius))

    def free(self, x, z, radius):
        gx, gz = math.floor(x / self.SQUARE), math.floor(z / self.SQUARE)
        return not any(math.hypot(x - ox, z - oz) < radius + other
                       for i in (-1, 0, 1) for j in (-1, 0, 1) for ox, oz, other in self.grid.get((gx + i, gz + j), ()))


class Layout:
    """One run's state: the scene's streets and buildings, the models, what is placed."""

    def __init__(self, text, pieces, trees=()):
        self.streets = Streets(overgrowth.roads(text))
        self.buildings = Buildings()
        self.pieces = {category: models for category, models in pieces.items() if models}
        self.occupied = Occupied()
        for x, z in trees:
            self.occupied.add(x, z, TREE_CLEAR)
        self.placements = []    # (layer, (asset, (x, y, z), yaw, scale, stretch)), city frame
        self.counts = {}        # category: {"surveyed": n, "fill": n}
        self.dropped = {}       # category: {reason: n}
        self.moved = {}         # category: n placed off their first spot

    def has(self, category):
        return category in self.pieces

    def piece(self, category, rng):
        return rng.choice(self.pieces[category])

    def add(self, category, kind, piece, position, yaw, scale=1.0, stretch=(1.0, 1.0, 1.0)):
        self.placements.append((LAYER_OF.get(category, FURNITURE), (piece["prefab"], position, yaw, scale, stretch)))
        self.counts.setdefault(category, {"surveyed": 0, "fill": 0})[kind] += 1

    def drop(self, category, reason):
        reasons = self.dropped.setdefault(category, {})
        reasons[reason] = reasons.get(reason, 0) + 1

    def clear(self, x, z, yaw, width, depth):
        """Whether a model's base (width along its +x, depth along its +z) at a spot is off
        every roadbed, outside every footprint and off the items already placed."""
        radius = max(min(width, depth) / 2, 0.2)
        if not self.occupied.free(x, z, radius):
            return False
        cos, sin = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        spots = [(0.0, 0.0)]
        if max(width, depth) > 1.2:
            spots += [(i * width / 2, j * depth / 2) for i in (-1, 1) for j in (-1, 1)]
        for u, v in spots:      # local +x is (cos, -sin), local +z is (sin, cos)
            px, pz = x + u * cos + v * sin, z - u * sin + v * cos
            if self.streets.on_roadbed(px, pz) or self.buildings.inside(px, pz):
                return False
        return True

    def building_line(self, road, s, side):
        """Metres from the curb to the first footprint on a side of a road, or None where
        nothing is built within reach of its sidewalk (a median, a park's edge, a plaza)."""
        r = self.streets.roads[road]
        walk = r["left"] if side < 0 else r["right"]
        out = 0.5
        while out < walk + 4.0:
            (x, _, z), _ = self.streets.at(road, s, side * (r["half"] + out))
            if self.buildings.inside(x, z):
                return out - 0.4
            out += 0.4
        return None

    def settle(self, category, kind, piece, road, s, side, rng, turn=None):
        """Places a model on a road's sidewalk s metres along it: at its category's distance
        from the curb and facing, moved along the road until its base is clear. Fill and
        dumpsters only go where a building lines the sidewalk. The placement's (x, z) and
        place along the road, or None when no spot is clear."""
        facing, offset = SIDEWALK[category]
        r = self.streets.roads[road]
        across_size = piece["width"] if facing == "along" else piece["depth"]
        along_size = piece["depth"] if facing == "along" else piece["width"]
        if turn is None:
            turn = rng.random() < 0.5
        for nudge in NUDGES:
            at = s + nudge
            if not 0.0 <= at <= r["total"]:
                continue
            wall = self.building_line(road, at, side) if offset is None or kind == "fill" else None
            if wall is None and (kind == "fill" or category in NEEDS_WALL):
                continue
            if offset is not None:
                out = offset + across_size / 2
            else:
                out = max((wall if wall is not None else r["left"] if side < 0 else r["right"])
                          - WALL_GAP - across_size / 2, across_size / 2 + 0.3)
            (x, y, z), (dx, dz) = self.streets.at(road, at, side * (r["half"] + out))
            away_x, away_z = dz * side, -dx * side          # from the road toward the buildings
            front_x, front_z = {"road": (-away_x, -away_z), "walk": (away_x, away_z),
                                "along": (-dx, -dz) if turn else (dx, dz)}[facing]
            yaw = math.degrees(math.atan2(front_x, front_z))
            if self.clear(x, z, yaw, piece["width"], piece["depth"]):
                self.occupied.add(x, z, max(min(across_size, along_size) / 2, 0.25))
                if along_size > 2.0:        # a long item: its ends too
                    for end in (-1, 1):
                        self.occupied.add(x + dx * end * along_size / 3, z + dz * end * along_size / 3,
                                          max(across_size / 2, 0.25))
                self.add(category, kind, piece, (x, y + overgrowth.SIDEWALK_RAISE, z), yaw)
                if nudge:
                    self.moved[category] = self.moved.get(category, 0) + 1
                return x, z, at
        self.drop(category, "no clear spot" if kind == "surveyed" else "fill: no clear spot")
        return None


# --- surveyed -----------------------------------------------------------------------

def surveyed(layout):
    """The surveyed sidewalk items, snapped. Returns the subway entrances placed (road, s,
    side, length along the road) and the mailboxes' places, for the fill."""
    entrances, mailboxes = [], []
    for category, dataset, keep in SURVEYED:
        if not layout.has(category):
            continue
        for x, z, row in points(dataset, keep):
            hit = layout.streets.snap(x, z)
            if hit is None:
                layout.drop(category, "no sidewalk near")
                continue
            rng = seeded(category, round(x, 1), round(z, 1))
            piece = layout.piece(category, rng)
            placed = layout.settle(category, "surveyed", piece, *hit, rng)
            if placed and category == "subway_entrance":
                entrances.append((hit[0], placed[2], hit[2], piece["depth"]))
            if placed and category == "mailbox":
                mailboxes.append(placed[:2])
    return entrances, mailboxes


def street_fronts(layout, index):
    """(mid x, mid z, along x, along z, out x, out z, length, road, s, gap to the curb) of each
    footprint edge of a building that runs along a road's sidewalk."""
    shapely = layout.buildings.shapely
    shape = layout.buildings.shapes[index]
    parts = shape.geoms if hasattr(shape, "geoms") else [shape]
    for part in parts:
        if part.geom_type != "Polygon" or part.is_empty:
            continue
        ring = shapely.get_coordinates(shapely.geometry.polygon.orient(part, 1.0).exterior)
        for (ax, az), (bx, bz) in zip(ring, ring[1:]):
            length = math.hypot(bx - ax, bz - az)
            if length < SHED_EDGE:
                continue
            ex, ez = (bx - ax) / length, (bz - az) / length
            ox, oz = ez, -ex                                    # outward of a counter-clockwise ring
            mx, mz = (ax + bx) / 2, (az + bz) / 2
            best = None
            for distance, road, s, side in layout.streets.near(mx, mz, 40.0):
                r = layout.streets.roads[road]
                walk = r["left"] if side < 0 else r["right"]
                gap = distance - r["half"]
                if walk < MIN_SIDEWALK or not 0.5 <= gap <= walk + SHED_STREET:
                    continue
                (px, _, pz), (dx, dz) = layout.streets.at(road, s, 0.0)
                if (px - mx) * ox + (pz - mz) * oz <= 0 or abs(dx * ex + dz * ez) < SHED_ALIGNED:
                    continue
                if best is None or gap < best[-1]:
                    best = (road, s, gap)
            if best and not layout.buildings.inside(mx + ox * 0.6, mz + oz * 0.6):
                yield (mx, mz, ex, ez, ox, oz, length, *best)


def sheds(layout):
    """Sidewalk sheds along the street fronts of the buildings with a shed permit in force.
    Returns one end of a shed (road, s, side) per building, for the fill."""
    ends = []
    if not layout.has("sidewalk_shed"):
        return ends
    bins = sorted({str(row.get("bin", "")) for row in rows("sidewalk_sheds")})
    for number in bins:
        indices = layout.buildings.by_bin.get(number)
        if not indices:
            layout.drop("sidewalk_shed", "building not in the records")
            continue
        rng = seeded("shed", number)
        piece = layout.piece("sidewalk_shed", rng)
        fronts = [front for index in indices for front in street_fronts(layout, index)]
        if not fronts:
            layout.drop("sidewalk_shed", "no street front")
        run_ends = []
        for mx, mz, ex, ez, ox, oz, length, road, s, gap in fronts:
            squeeze = min(1.0, (gap - ROADBED_MARGIN) / piece["depth"])
            count = max(1, round(length / piece["width"]))
            fit = length / (count * piece["width"])
            if squeeze < SHED_SQUEEZE or not SHED_FIT[0] <= fit <= SHED_FIT[1]:
                layout.drop("sidewalk_shed", "front too short or sidewalk too narrow")
                continue
            depth = piece["depth"] * squeeze
            yaw = math.degrees(math.atan2(ox, oz))              # the piece's front (+z) faces the street
            (_, y, _), (dx, dz) = layout.streets.at(road, s, 0.0)
            placed = 0
            for k in range(count):
                u = (k + 0.5) / count * length - length / 2
                x, z = mx + ex * u + ox * depth / 2, mz + ez * u + oz * depth / 2
                # Its outer posts must stand on the sidewalk; its inner edge is the wall.
                outer = [(x, z)] + [(x + ex * e * length / count / 2 + ox * depth / 2,
                                     z + ez * e * length / count / 2 + oz * depth / 2) for e in (-1, 1)]
                if any(layout.streets.on_roadbed(px, pz, 0.0) or layout.buildings.inside(px, pz) for px, pz in outer):
                    layout.drop("sidewalk_shed", "piece on a roadbed or in a neighbour")
                    continue
                (_, y, _), _ = layout.streets.at(road, s + (ex * dx + ez * dz) * u, 0.0)
                layout.add("sidewalk_shed", "surveyed", piece, (x, y + overgrowth.SIDEWALK_RAISE, z), yaw,
                           stretch=(round(fit, 4), 1.0, round(squeeze, 4)))
                placed += 1
            if placed:
                side = 1 if ((mx - layout.streets.at(road, s, 0.0)[0][0]) * dz
                             - (mz - layout.streets.at(road, s, 0.0)[0][2]) * dx) >= 0 else -1
                along = (ex * dx + ez * dz) * length / 2
                run_ends += [(road, s - along, side), (road, s + along, side)]
        if run_ends:
            ends.append(rng.choice(run_ends))
    return ends


def roof_spot(layout, index, size, rng, taken):
    """A spot (x, z) on a building's roof for an item size metres across: near the middle,
    off the edge, clear of the items already on it."""
    shape = layout.buildings.shapes[index]
    inner = shape.buffer(-(ROOF_EDGE + size / 2))
    if inner.is_empty:
        return None
    centre = inner.representative_point() if not inner.contains(shape.centroid) else shape.centroid
    reach = max(math.sqrt(inner.area) / 3, 0.5)
    for _ in range(12):
        x, z = centre.x + rng.uniform(-reach, reach), centre.y + rng.uniform(-reach, reach)
        if inner.contains(layout.buildings.shapely.Point(x, z)) and all(
                math.hypot(x - tx, z - tz) >= (size + other) / 2 + 0.5 for tx, tz, other in taken):
            taken.append((x, z, size))
            return x, z
    return None


def roof(layout):
    """Water tanks on the buildings with a tank inspection on record (the spot on the roof
    is not surveyed) and on a share of the older tall buildings without one; cooling towers
    where the planimetric survey outlines them, small units on a share of the other roofs."""
    buildings, shapely = layout.buildings, layout.buildings.shapely
    taken = {}      # building index: [(x, z, size)]

    def usable(index):
        record = buildings.records[index]
        return "object" not in record and float(record.get("height", 0)) <= ROOF_MOST_HEIGHT

    def yaw_of(index, rng):
        """Along the building's longest wall, a quarter turn either way."""
        ring = shapely.get_coordinates(buildings.shapes[index].minimum_rotated_rectangle)
        (ax, az), (bx, bz) = max(zip(ring, ring[1:]), key=lambda e: math.dist(*e)) if len(ring) > 2 else ((0, 0), (1, 0))
        return math.degrees(math.atan2(bx - ax, bz - az)) + rng.choice((0, 90, 180, 270))

    def tank(index, kind, rng):
        piece = layout.piece("water_tower", rng)
        spot = roof_spot(layout, index, max(piece["width"], piece["depth"]), rng, taken.setdefault(index, []))
        if spot is None:
            layout.drop("water_tower", "roof too small")
            return
        layout.add("water_tower", kind, piece, (spot[0], buildings.roof(index), spot[1]), yaw_of(index, rng))

    surveyed_bins = set()
    if layout.has("water_tower"):
        tanks = {}
        for row in rows("water_tanks"):
            tanks.setdefault(str(row.get("bin", "")), set()).add(row.get("tank_num", "1"))
        for number in sorted(tanks):
            indices = [i for i in buildings.by_bin.get(number, []) if usable(i)]
            if not indices:
                layout.drop("water_tower", "building not in the records")
                continue
            surveyed_bins.add(number)
            index = max(indices, key=lambda i: buildings.shapes[i].area)
            rng = seeded("tank", number)
            for _ in range(min(len(tanks[number]), TANKS_MOST)):
                tank(index, "surveyed", rng)
        low, high = TANK_FILL["floors"]
        for index, record in enumerate(buildings.records):
            number = str(record.get("bin", ""))
            if (number not in surveyed_bins and usable(index) and 0 < int(record.get("year", 0)) < TANK_FILL["before"]
                    and low <= float(record.get("floors", 0)) <= high):
                rng = seeded("tank fill", number, index)
                if rng.random() < TANK_FILL["chance"]:
                    tank(index, "fill", rng)

    if layout.has("roof_ac"):
        cooled = set()
        for row in rows("cooling_towers"):
            try:
                outline = shapely.geometry.shape(row["the_geom"])
            except (KeyError, TypeError, ValueError):
                continue
            import city_ground
            ring = shapely.get_coordinates(outline.minimum_rotated_rectangle)
            xs, zs = city_ground.local(ring[:, 0], ring[:, 1])
            corners = list(zip((float(v) for v in xs), (float(v) for v in zs)))
            if len(corners) < 4:
                continue
            x, z = sum(c[0] for c in corners[:4]) / 4, sum(c[1] for c in corners[:4]) / 4
            holds = [i for i in buildings.at(x, z) if usable(i)]
            if not holds:
                layout.drop("roof_ac", "not on a building of the records")
                continue
            index = max(holds, key=buildings.roof)
            cooled.add(index)
            rng = seeded("cooling", round(x, 1), round(z, 1))
            piece = layout.piece("roof_ac", rng)
            (ax, az), (bx, bz) = max(zip(corners, corners[1:]), key=lambda e: math.dist(*e))
            area = math.dist(corners[0], corners[1]) * math.dist(corners[1], corners[2])
            scale = min(max(math.sqrt(area / max(piece["width"] * piece["depth"], 0.01)), UNIT_SCALE[0]), UNIT_SCALE[1])
            # The model's longer side along the outline's.
            yaw = math.degrees(math.atan2(bx - ax, bz - az)) + (90 if piece["width"] >= piece["depth"] else 0)
            layout.add("roof_ac", "surveyed", piece, (x, buildings.roof(index), z), yaw, round(scale * 40) / 40)
            taken.setdefault(index, []).append((x, z, max(piece["width"], piece["depth"]) * scale))
        low, high = UNIT_FILL["count"]
        for index, record in enumerate(buildings.records):
            if (index not in cooled and usable(index) and float(record.get("floors", 0)) >= UNIT_FILL["floors"]
                    and buildings.shapes[index].area >= UNIT_FILL["area"]):
                rng = seeded("unit fill", record.get("bin", ""), index)
                if rng.random() < UNIT_FILL["chance"]:
                    for _ in range(rng.randint(low, high)):
                        piece = layout.piece("roof_ac", rng)
                        spot = roof_spot(layout, index, max(piece["width"], piece["depth"]), rng,
                                         taken.setdefault(index, []))
                        if spot:
                            layout.add("roof_ac", "fill", piece, (spot[0], buildings.roof(index), spot[1]),
                                       yaw_of(index, rng))


# --- fill ---------------------------------------------------------------------------

def fill_streets(layout, entrances, mailboxes, shed_ends):
    """What no survey places: corner mailboxes and food carts, newspaper boxes beside subway
    entrances, dumpsters in side streets, barriers and cones at shed ends."""
    streets = layout.streets
    surveyed_mail = Occupied()
    surveyed_mail.SQUARE = MAILBOX_SPACING
    for x, z in mailboxes:
        surveyed_mail.add(x, z, MAILBOX_SPACING / 2)
    for index, r in enumerate(streets.roads):
        start = r["points"][0]
        rng = seeded("road fill", round(start[0], 1), round(start[2], 1), index)
        sides = [side for side, walk in ((-1, r["left"]), (1, r["right"])) if walk >= MIN_SIDEWALK]
        if not sides or r["total"] < 2 * CORNER_SETBACK[1] + 10:
            continue
        for category, chance in CORNER_FILL.items():
            roll, side, end, setback = rng.random(), rng.choice(sides), rng.random() < 0.5, rng.uniform(*CORNER_SETBACK)
            if roll >= chance or not layout.has(category):
                continue
            if category == "food_cart" and (r["left"] if side < 0 else r["right"]) < FOOD_CART_SIDEWALK:
                continue
            s = setback if end else r["total"] - setback
            if category == "mailbox":
                (x, _, z), _ = streets.at(index, s, side * r["half"])
                if not surveyed_mail.free(x, z, MAILBOX_SPACING / 2):
                    continue
            layout.settle(category, "fill", layout.piece(category, rng), index, s, side, rng)
        if layout.has("dumpster") and r["half"] <= SIDE_STREET and r["total"] >= DUMPSTER_BLOCK:
            if rng.random() < DUMPSTER_CHANCE:
                layout.settle("dumpster", "fill", layout.piece("dumpster", rng), index,
                              rng.uniform(25.0, r["total"] - 25.0), rng.choice(sides), rng)
    if layout.has("newspaper_box"):
        for road, s, side, length in entrances:
            rng = seeded("newspapers", road, round(s, 1), side)
            if rng.random() < NEWSPAPER_CHANCE:
                way, at = rng.choice((-1, 1)), length / 2 + rng.uniform(1.0, 2.5)
                for _ in range(rng.randint(*NEWSPAPER_ROW)):
                    piece = layout.piece("newspaper_box", rng)
                    layout.settle("newspaper_box", "fill", piece, road, s + way * (at + piece["width"] / 2), side, rng)
                    at += piece["width"] + 0.08
    for road, s, side in shed_ends:
        rng = seeded("shed end", road, round(s, 1), side)
        if layout.has("barrier") and rng.random() < SHED_END_BARRIER:
            layout.settle("barrier", "fill", layout.piece("barrier", rng), road, s + rng.uniform(-1.5, 1.5), side, rng)
        if layout.has("cone") and rng.random() < SHED_END_CONES:
            at = s + rng.uniform(-2.0, 2.0)
            for _ in range(rng.randint(1, 3)):
                layout.settle("cone", "fill", layout.piece("cone", rng), road, at, side, rng)
                at += rng.uniform(0.8, 1.6)


# --- alignment ----------------------------------------------------------------------

def alignment(text):
    """Measures each point dataset against the scene's roads and the footprints, before its
    datum shift: the share of points inside a footprint and on a roadbed, the median
    distance from the nearest curb, and a least-squares fit of that distance against the
    side of the street the point is on (distance = d0 + direction from the road . offset),
    whose offset is the dataset's displacement from the roads' frame: DATUM_SHIFT is minus
    that offset where it is large and the fit is good."""
    import city_ground
    import numpy as np
    streets, buildings = Streets(overgrowth.roads(text)), Buildings()
    out = {}
    for category, dataset, keep in SURVEYED:
        located = points(dataset, keep, shift=False)
        built = roadbed = 0
        samples = []
        for x, z, _ in located:
            built += buildings.inside(x, z)
            roadbed += streets.on_roadbed(x, z, 0.0)
            hits = sorted((abs(d - streets.roads[r]["half"]), d, r, s) for d, r, s, _ in streets.near(x, z, 30.0))
            if hits:
                _, distance, road, s = hits[0]
                (px, _, pz), _ = streets.at(road, s, 0.0)
                if distance > 0.5:
                    samples.append(((x - px) / distance, (z - pz) / distance, distance - streets.roads[road]["half"]))
        entry = {"points": len(located), "in footprint": built, "on roadbed": roadbed}
        if len(samples) >= 30:
            data = np.array(samples)
            design = np.column_stack([np.ones(len(data)), data[:, 0], data[:, 1]])
            (d0, off_x, off_z), *_ = np.linalg.lstsq(design, data[:, 2], rcond=None)
            east, north = (float(v) for v in city_ground.unrotate(off_x, off_z))
            residual = data[:, 2] - design @ np.array([d0, off_x, off_z])
            entry |= {"near a road": len(data), "median from curb": round(float(np.median(data[:, 2])), 2),
                      "fit from curb": round(float(d0), 2), "offset east": round(east, 2),
                      "offset north": round(north, 2), "spread": round(float(residual.std()), 2)}
        out[f"{category} ({dataset})"] = entry
    return out


# --- the archive --------------------------------------------------------------------

def layer_settings(text):
    """The scene's TerrainManager.objectLayerSettings with this tool's layers (replaced)."""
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
            f'keepLodDetail="false" snapToGround="0" conformToGround="0" detailLayer="Props">\n'
            f'{indent}    <components _arrayEncoding="spaceSeparatedNumbers"></components>\n'
            f'{indent}  </settings>\n{indent}</item>')
    return text[:start] + block + "\n          " + text[end:]


REPORT = {}     # the last apply()'s details: skipped categories, dropped and moved points


def apply(text, archive=None, pieces=None):
    """Writes the layers into the archive from the scene's roads, the building records and
    the surveys; returns the scene text with their settings and the counts, {category:
    {"surveyed": n, "fill": n}}. archive and pieces default to the setting's (ARCHIVE,
    PIECES); details of the run are left in REPORT."""
    archive, pieces = Path(archive or ARCHIVE), Path(pieces or PIECES)
    models = json.loads(pieces.read_text(encoding="utf-8")) if pieces.exists() else {}
    header, existing, cells = toa.read(archive)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    ours = set(templates())
    trees = [(cx * span_x + x, cz * span_z + z) for (cx, cz), entries in cells.items()
             for layer, placements, _ in entries if layer == "Street trees" for _, (x, _, z), *_ in placements]
    layout = Layout(text, models, trees)
    entrances, mailboxes = surveyed(layout)
    shed_ends = sheds(layout)
    roof(layout)
    fill_streets(layout, entrances, mailboxes, shed_ends)

    kept = {cell: [entry for entry in entries if entry[0] not in ours] for cell, entries in cells.items()}
    per_cell, outside = {}, 0
    for layer, (asset, (x, y, z), yaw, scale, stretch) in layout.placements:
        cx, cz = math.floor(x / span_x), math.floor(z / span_z)
        if max(abs(cx), abs(cz)) > header["extent"]:
            outside += 1
            continue
        per_cell.setdefault((cx, cz), {}).setdefault(layer, []).append(
            (asset, (x - cx * span_x, y, z - cz * span_z), yaw, scale, stretch))
    for cell, layers in per_cell.items():
        # Exact: a quantized yaw would turn a shed off its wall.
        kept.setdefault(cell, []).extend((layer, placements, True) for layer, placements in layers.items())
    layer_templates = [(n, t) for n, t in existing if n not in ours] + list(templates().items())
    toa.write(archive, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, kept)
    placeable = [c for c in models if c not in ROAD_KIT and c not in UNUSED]
    REPORT.clear()
    REPORT.update({"skipped: no prefab": sorted(c for c in set(SIDEWALK) | set(LAYER_OF) if c not in layout.pieces),
                   "left to the road kit": sorted(c for c in models if c in ROAD_KIT),
                   "not placed": sorted(c for c in placeable if c not in layout.counts),
                   "dropped": layout.dropped, "moved along the street": layout.moved,
                   "outside the terrain": outside})
    return layer_settings(text), dict(sorted(layout.counts.items()))


def summary(counts):
    return ", ".join(f"{c['surveyed'] + c['fill']} {name}" + (f" ({c['fill']} fill)" if c["fill"] else "")
                     for name, c in counts.items())


if __name__ == "__main__":
    refresh = "--refresh" in sys.argv
    if refresh or "--fetch" in sys.argv:
        for name in [*DATASETS, "osm"]:
            print(f"{name}: {len(rows(name, refresh))} rows", flush=True)
    if "--check" in sys.argv:
        for name, entry in alignment(SCENE.read_text(encoding="utf-8")).items():
            print(name, json.dumps(entry))
    elif "--fetch" not in sys.argv:
        scene_text, placed = apply(SCENE.read_text(encoding="utf-8"))
        SCENE.write_text(scene_text, encoding="utf-8", newline="\n")
        print(summary(placed))
        print(json.dumps(REPORT, indent=1))
