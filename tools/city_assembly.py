"""Real buildings on real footprints (.md/todo.md city stage 6 and "Buildings:
pieces, outlines and hollow shells" step 4): the city's building records
(City/Manhattan/buildings.records) as BuildingAssembly settings, each building
assembled by the engine from its kit on its own outline.

For the buildings whose footprint centre lies in a box of the city frame:
  - the kit from the record's style (city_kit_test.KIT_FOR_STYLE; glass towers:
    residential for residential lots, else modernist or contemporary by BIN);
    institutional, industrial, special (their own mesh) and tiny or degenerate
    parts (under MIN_AREA, thinner than MIN_SIDE) stay boxes;
  - the outline: each part of the footprint, tallest buildings first, less what
    taller ones already cover (a building mostly under a taller one is dropped),
    simplified (jogs under JOG merged, straight-through points dropped, light
    wells under MIN_COURT dropped; the rest are courts);
  - edge kinds, each edge split into straight runs (edge_spans): party where
    another building stands against it (within PARTY_GAP), alley where one stands
    across a narrow gap (within ALLEY_GAP, no street between), street where a
    street centreline lies out in front of it (STREET_REACH), else rear; runs under
    MIN_SPAN join their neighbour; edge 0 (the front, the entrance) the longest
    street run, else the one nearest a street;
  - floors from the record's height (so the silhouette matches the box);
  - the floor kits of its use (floor_kits: MapPLUTO building class, else land use),
    written only where they differ from the facade kit's own (kit.json "floorKits").
Buildings that stay boxes keep the object archive's blockout boxes.

Used by road_test_scene.py for the City excerpt (Times Square) and by
city_building_archive.py for the whole city (its buildings stream with the terrain's
cells, TerrainManager.buildingArchive). The records, footprints, streets and boxes are
read once per process (_cache), so a city run over many tiles pays for them once.
"""

import math
import sys
import zlib
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import LineString, MultiLineString

sys.path.insert(0, str(Path(__file__).resolve().parent))
import city_kit_test as legacy   # noqa: E402   (the lot rules, the records reader)
import city_sidewalks   # noqa: E402
import terrain_object_archive as toa   # noqa: E402

KITS = "Assets/Buildings/Kits/{}/kit.json"
TOWER_KITS = legacy.TOWERS


_CACHE = {}
STAYS = __import__("collections").Counter()   # why buildings stayed boxes (a run's report)


def _cache(name, make):
    """A value read once per process (the inputs a city run reads for every tile)."""
    if name not in _CACHE:
        _CACHE[name] = make()
    return _CACHE[name]


def _scene_lines():
    import xml.etree.ElementTree as ET
    lines = [LineString(points) for _, points, _ in city_sidewalks.scene_roads(ET.parse(city_sidewalks.SCENE).getroot())]
    return lines, shapely.STRtree(lines)


def scene_streets(box):
    """The city scene's road centrelines near a box (shapely box, city frame x, z)."""
    lines, tree = _cache("scene lines", _scene_lines)
    return MultiLineString([lines[i] for i in tree.query(box, predicate="intersects")])


def _records():
    """The building records with their footprints (union of the outline polygons) and centres."""
    records = legacy.ebin_loads(legacy.RECORDS.read_bytes())["buildings"]
    shaped = []
    for record in records:
        polys = legacy.outline_polygons(record)
        footprint = shapely.unary_union(polys) if polys else None
        shaped.append((record, footprint, footprint.centroid if footprint is not None else None))
    return records, shaped


def record_centres():
    """[(x, z)] of every record's footprint centre (city frame), for tiling a city run."""
    _, shaped = _cache("records", _records)
    return [(c.x, c.y) for _, f, c in shaped if c is not None]


# m: a building taller than this whose style names no tower kit (post-war brick, a pre-war
# elevator building) is a tower all the same: built before 1945 the art deco tower (limestone
# piers; the Woolworth Building), after it concrete (the 1960s-70s office and apartment
# towers: precast panels for offices, the cast concrete grid for the rest).
TALL = 120.0
# The art deco towers' setbacks (the 1916 zoning's wedding cake): over SETBACK_HEIGHT m, the
# outline steps in SETBACK m at each share of the floors (the last tier at least
# SETBACK_MIN_SIDE m across and SETBACK_MIN_AREA of the footprint, else fewer steps).
SETBACK_HEIGHT = 120.0
SETBACKS = ((0.55, 3.0), (0.8, 6.0))
SETBACK_MIN_SIDE = 12.0
SETBACK_MIN_AREA = 0.3


# Styles the kit test leaves boxes (city_kit_test.KIT_FOR_STYLE None) and the kit they get here
# (user, 2026-12-08: "assemble real buildings on those lots... all lots"), by the year built:
# (before 1945, from 1945). Schools, churches and hospitals before the war: brick with windows
# on the ground floor; warehouses and garages: the cast-iron loft; after the war both are
# concrete frame mid-rises. Taller than TALL they are towers as any other style (kit_folder).
OLD_YEAR = 1945
STYLE_FALLBACK = {
    "Institutional / religious": (("BrickTenement", "ground.window"), ("ConcreteFrameMidrise", None)),
    "Industrial / garage": (("CastIronLoft", None), ("ConcreteFrameMidrise", None)),
}


def style_mapping(record):
    """(kit folder or "glass", ground role or None) for a record's style, or None (stays a box)."""
    style = record.get("styleKit", "")
    mapping = legacy.KIT_FOR_STYLE.get(style)
    if mapping is None and style in STYLE_FALLBACK:
        old, new = STYLE_FALLBACK[style]
        mapping = old if 0 < int(record.get("year") or 0) < OLD_YEAR else new
    return mapping


def kit_folder(record, mapping):
    folder, _ = mapping
    if folder not in ("glass", *TOWER_KITS) and             float(record["roof"]) - float(record["base"]) - legacy.BASE_SINK > TALL:
        if 0 < int(record.get("year") or 0) < 1945:
            return "ArtDecoTower"
        return "PrecastFinTower" if record.get("landUse") == "5" else "ConcreteGridTower"
    if folder != "glass":
        return folder
    if record.get("landUse", "") in ("2", "3", "4"):
        return "GlassResidential"
    return legacy.pick(TOWER_KITS[:2], record["bin"])


# Floor kits (building_kit.FLOOR_KITS) by MapPLUTO building class, first letter (and the
# classes "with stores"): (ground floor, floors above). Classes not listed go by land use.
FLOOR_KITS_BY_CLASS = {
    "A": ("Apartments", "Apartments"),     # one-family houses
    "B": ("Apartments", "Apartments"),     # two-family houses
    "C": ("Apartments", "Apartments"),     # walk-ups
    "D": ("Lobby", "Apartments"),          # elevator apartments
    "H": ("Lobby", "Apartments"),          # hotels (rooms off corridors)
    "K": ("Shop", "Shop"),                 # store buildings, department stores
    "L": ("Shop", "OpenOffice"),           # lofts
    "O": ("Lobby", "Offices"),             # offices
    "S": ("Shop", "Apartments"),           # residence, multiple use (stores below)
}
WITH_STORES = {"C7", "D6", "D7", "O8"}     # walk-ups / elevator apartments / offices with stores
# Land use (MapPLUTO: 1 one- and two-family, 2 walk-ups, 3 elevator buildings, 4 mixed
# residential and commercial, 5 commercial and office): the rest keep the kit's.
FLOOR_KITS_BY_LAND_USE = {
    "1": ("Apartments", "Apartments"),
    "2": ("Apartments", "Apartments"),
    "3": ("Lobby", "Apartments"),
    "4": ("Shop", "Apartments"),
    "5": ("Shop", "Offices"),
}
SMALL_OFFICE_FLOORS = 6    # office buildings lower than this: no lobby, offices from the street


def floor_kits(record, floors):
    """(ground, upper) floor kit folders for a record's use, or None (the facade kit's)."""
    building_class = record.get("buildingClass", "")
    kits = FLOOR_KITS_BY_CLASS.get(building_class[:1]) or FLOOR_KITS_BY_LAND_USE.get(record.get("landUse", ""))
    if kits is None:
        return None
    ground, upper = kits
    if building_class in WITH_STORES or (building_class[:1] in "CD" and record.get("landUse") == "4"):
        ground = "Shop"
    if building_class[:1] == "O" and floors < SMALL_OFFICE_FLOORS and ground == "Lobby":
        ground = "Offices"
    return ground, upper


def floor_kit_settings(record, floors, kit):
    """BuildingAssembly groundFloorKit, floorKit for a record: "" where the facade kit's own fits."""
    import building_kit
    kits = floor_kits(record, floors)
    if kits is None:
        return "", ""
    own = kit.get("floorKits", {})
    if kit.get("blockBays"):   # a tower's offices and lobby are its high-rise floor kits
        kits = tuple(building_kit.TOWER_FLOOR_KITS.get(folder, folder) for folder in kits)
    ground, upper = (building_kit.floor_kit_path(folder) for folder in kits)
    return ("" if ground == own.get("ground") else ground), ("" if upper == own.get("upper") else upper)


def floors_for(kit, height, tower):
    G, F, C = kit["ground"], kit["floor"], kit["crown"]
    return max(1 if height < G + F else 2, int(round((height - G - (C if tower else C * 0.6)) / F)) + 1)


JOG = 1.0            # m: shorter edges are merged into their neighbours
STRAIGHT = 4.0       # degrees: points turning less are dropped
MIN_COURT = 15.0     # m2: smaller light wells are left out (roofed over)
MIN_AREA = 20.0      # m2 (the kit test's legacy.MIN_AREA, 50, left small buildings boxes; 2026-12-08)
# m: lower records stay boxes (walls, platforms). The kit test keeps everything under
# legacy.MIN_HEIGHT (7 m) a box; here one-storey buildings (garages, shops, sheds) are
# assembled as a ground floor and crown (floors 1; user, 2026-12-08: "all lots").
MIN_HEIGHT = 2.5
MIN_SIDE = 3.0       # m: two bays (legacy.MIN_SIDE 4)
COVERED = 0.3        # a part more than this share under taller buildings is dropped
KEEP = 0.7           # a part cut by taller ones keeps its largest piece if that is this share of it
PARTY_GAP = 1.5      # m: the strip out from an edge checked for a neighbour
STREET_REACH = 45.0  # m: a street centreline this far out in front of an edge: a street edge
ALLEY_GAP = 8.0      # m: another building within this across open ground (past PARTY_GAP): an alley wall
SPAN_SAMPLE = 1.0    # m: an edge is classified at points this far apart...
MIN_SPAN = 3.0       # m: ...and split into runs no shorter than this


def ring_area(points):
    return 0.5 * sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))


def simplify_ring(points):
    """Jogs under JOG merged (the point whose removal changes the area least goes),
    straight-through points dropped."""
    pts = [tuple(map(float, p)) for p in points]
    if len(pts) > 1 and math.dist(pts[0], pts[-1]) < 1e-6:
        pts = pts[:-1]

    def corner_area(i):
        a, b, c = pts[i - 1], pts[i], pts[(i + 1) % len(pts)]
        return abs((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])) * 0.5

    changed = True
    while changed and len(pts) > 3:
        changed = False
        n = len(pts)
        for i in range(n):
            a, b, c = pts[i - 1], pts[i], pts[(i + 1) % n]
            u, v = (b[0] - a[0], b[1] - a[1]), (c[0] - b[0], c[1] - b[1])
            lu, lv = math.hypot(*u), math.hypot(*v)
            if lu < 1e-6 or lv < 1e-6:
                del pts[i]
                changed = True
                break
            turn = math.degrees(math.asin(max(-1.0, min(1.0, (u[0] * v[1] - u[1] * v[0]) / (lu * lv)))))
            if abs(turn) < STRAIGHT and u[0] * v[0] + u[1] * v[1] > 0:
                del pts[i]
                changed = True
                break
        if changed:
            continue
        lengths = [math.dist(pts[i], pts[(i + 1) % n]) for i in range(n)]
        i = min(range(n), key=lengths.__getitem__)
        if lengths[i] < JOG:
            j = (i + 1) % n
            del pts[i if corner_area(i) <= corner_area(j) else j]
            changed = True
    return pts


def simplify_outline(poly):
    """(exterior, courts) of a polygon simplified, or None when it degenerates."""
    from shapely.geometry import Polygon
    from shapely.geometry.polygon import orient
    poly = orient(poly.simplify(0.25, preserve_topology=True), sign=-1.0)
    outer = simplify_ring(list(poly.exterior.coords))
    courts = []
    for hole in poly.interiors:
        ring = Polygon(hole)
        if ring.area < MIN_COURT or min_side(ring) < 2.0:
            continue
        courts.append(simplify_ring(list(hole.coords)))
    if len(outer) < 3:
        return None
    result = Polygon(outer, [c for c in courts if len(c) >= 3])
    if not result.is_valid or abs(result.area - poly.area) > 0.12 * poly.area:
        # Simplifying broke it (a thin spur, a court touching the wall): fall back to the
        # plain simplified polygon without courts.
        result = Polygon(simplify_ring(list(poly.simplify(0.6).exterior.coords)))
        if not result.is_valid or abs(result.area - poly.area) > 0.2 * poly.area:
            return None
        courts = []
        outer = list(result.exterior.coords)[:-1]
    # The building on the right of every edge (negative area in x, z); courts the other way.
    if ring_area(outer) > 0:
        outer.reverse()
    courts = [c if ring_area(c) > 0 else c[::-1] for c in courts if len(c) >= 3]
    return outer, courts


def setback_tiers(outer, floors, height):
    """The upper tiers of an art deco tower (local frame, the outline as the first tier's):
    [(from floor, outline, edges, courts)], each the footprint stepped in, every edge a street
    front (they stand clear of the neighbours)."""
    from shapely.geometry import Polygon
    if height <= SETBACK_HEIGHT:
        return []
    base = Polygon(outer)
    tiers = []
    for share, inset in SETBACKS:
        shape = base.buffer(-inset, join_style="mitre")
        if shape.geom_type != "Polygon" or shape.is_empty or shape.area < SETBACK_MIN_AREA * base.area or                 min_side(shape) < SETBACK_MIN_SIDE:
            break
        ring = simplify_ring(list(shape.exterior.coords))
        if len(ring) < 3:
            break
        if (ring_area(ring) > 0) != (ring_area(outer) > 0):
            ring.reverse()
        start = int(round(share * floors))
        if start < 2 or start >= floors - 1 or (tiers and start <= tiers[-1][0]):
            break
        tiers.append((start, [(round(x, 3), round(z, 3)) for x, z in ring], [0] * len(ring), []))
    return tiers


def min_side(poly):
    rect = poly.minimum_rotated_rectangle
    if rect.geom_type != "Polygon":
        return 0.0
    pts = np.array(rect.exterior.coords)[:3]
    return float(min(np.linalg.norm(pts[1] - pts[0]), np.linalg.norm(pts[2] - pts[1])))


def faces_street(mid, n, own, streets, placed, tree):
    """Whether a street centreline lies out in front of an edge (within STREET_REACH)
    with nothing built between them."""
    from shapely.geometry import LineString
    ray = LineString([mid + n * 0.5, mid + n * STREET_REACH])
    hit = ray.intersection(streets)
    if hit.is_empty:
        return False
    reach = min(shapely.Point(mid).distance(g) for g in getattr(hit, "geoms", [hit]))
    way = LineString([mid + n * 0.5, mid + n * max(reach - 3.0, 0.6)])
    return not any(placed[k] is not own and placed[k].intersects(way) for k in tree.query(way))


def edge_spans(outer, own, streets, placed, tree, own_index):
    """The outline split into straight runs by what stands out in front of each: the points
    (collinear ones added where a run ends), each edge's kind (0 street, 1 rear, 2 party, 3 alley)
    and the front edge's index. Each edge is sampled every SPAN_SAMPLE m: party where another
    building lies within PARTY_GAP of it, alley where one stands within ALLEY_GAP across open
    ground (no street centreline between), else street or rear by faces_street. Runs shorter
    than MIN_SPAN go to the longer run beside them, so a wall is split only where a whole run of
    bays changes (a wall half against its neighbour, the rest across an alley)."""
    from shapely.geometry import LineString
    points, kinds, scores = [], [], []
    for i, a in enumerate(outer):
        b = np.array(outer[(i + 1) % len(outer)])
        a = np.array(a)
        length = float(np.linalg.norm(b - a))
        d = (b - a) / length
        n = np.array([-d[1], d[0]])                 # outward
        inset = min(0.1 * length, 0.5)
        count = max(1, int(round((length - 2 * inset) / SPAN_SAMPLE)))
        along = inset + (np.arange(count) + 0.5) * (length - 2 * inset) / count
        feet = a[None, :] + along[:, None] * d[None, :]

        def hit(near, far):
            rays = shapely.linestrings(np.stack([feet + n * near, feet + n * far], axis=1))
            pairs = tree.query(rays, predicate="intersects")
            found = np.zeros(count, bool)
            found[pairs[0][pairs[1] != own_index]] = True
            return found, rays
        party, _ = hit(0.05, PARTY_GAP)
        across, rays = hit(PARTY_GAP, ALLEY_GAP)
        # Across a street (a centreline in the gap) it is the street's side, not an alley.
        across &= ~shapely.intersects(rays, streets)
        labels = np.where(party, 2, np.where(across, 3, 0))
        # Runs, the short ones given to the longer neighbour.
        runs = []
        for label in labels:
            if runs and runs[-1][0] == label:
                runs[-1][1] += 1
            else:
                runs.append([int(label), 1])
        step = (length - 2 * inset) / count
        while len(runs) > 1:
            short = min(range(len(runs)), key=lambda k: runs[k][1])
            if runs[short][1] * step >= MIN_SPAN:
                break
            left = runs[short - 1][1] if short > 0 else -1
            right = runs[short + 1][1] if short + 1 < len(runs) else -1
            into = short - 1 if left >= right else short + 1
            runs[into][1] += runs[short][1]
            del runs[short]
            merged = [runs[0]]
            for run in runs[1:]:
                if run[0] == merged[-1][0]:
                    merged[-1][1] += run[1]
                else:
                    merged.append(run)
            runs = merged
        start = 0
        for k, (label, size) in enumerate(runs):
            s0 = 0.0 if k == 0 else inset + start * step
            s1 = length if k == len(runs) - 1 else inset + (start + size) * step
            start += size
            p0 = a + d * s0
            mid = a + d * (s0 + s1) / 2
            if label == 0:
                label = 0 if faces_street(mid, n, own, streets, placed, tree) else 1
            points.append((float(p0[0]), float(p0[1])))
            kinds.append(label)
            scores.append(s1 - s0 if label == 0 else -1e9 if label == 2
                          else -1.0 - streets.distance(shapely.Point(mid)) / 1000.0)
    front = max(range(len(points)), key=lambda i: (kinds[i] == 0, scores[i]))
    return points, kinds, front


def buildings(box, pad=200.0, keep=None):
    """(assembled, boxes, specials, stand_ins) for the buildings in `box` (shapely, city frame):
    assembled: dicts (bin, kit, folder, origin (x, z), yaw radians, floors, base, groundRole,
    seed, tiers [(from floor, outline, edges, courts)] in the building frame); boxes: (prefab,
    (x, y, z), yaw degrees, scale (x, y, z)) of the boxes for buildings that stay boxes (the
    archive's and the scene's skyline layer's); specials: the scene object names of the
    towers that stay their own meshes; stand_ins: the boxes of the assembled buildings, as boxes
    are, for what draws them beyond the loaded cells (a TerrainObjectLayer with drawNear off)
    and their colliders. keep(record): True leaves a building as its boxes (the city run's
    skyline towers)."""
    import json
    low_x, low_z, high_x, high_z = box.bounds
    streets = scene_streets(shapely.box(low_x - pad, low_z - pad, high_x + pad, high_z + pad))
    records, shaped = _cache("records", _records)
    kits = _cache("kits", lambda: {
        folder: json.loads((legacy.ASSETS / "Buildings" / "Kits" / folder / "kit.json").read_text(encoding="utf-8"))
        for folder in ("BrickTenement", "Brownstone", "CastIronLoft", "ConcreteFrameMidrise", *TOWER_KITS)})
    candidates, kept, specials = [], [], []
    for record, footprint, centre in shaped:
        if footprint is None or not box.contains(centre):
            continue
        mapping = style_mapping(record)
        height = float(record["roof"]) - float(record["base"]) - legacy.BASE_SINK
        if "object" in record:
            specials.append(record["object"])
        if "object" in record or "boxes" not in record or mapping is None or height < MIN_HEIGHT or                 (keep is not None and keep(record)):
            STAYS["special" if "object" in record else "no boxes" if "boxes" not in record else
                  "no kit" if mapping is None else "low" if height < MIN_HEIGHT else "kept"] += 1
            kept.append(footprint)
            continue
        candidates.append((record, footprint, height, mapping))
    # Tallest first: each part less what taller buildings (and the kept boxes) already cover.
    candidates.sort(key=lambda c: -c[2])
    placed, resolved, replaced = list(kept), [], set()
    stays = set()
    for record, footprint, height, mapping in candidates:
        parts = list(footprint.geoms) if footprint.geom_type != "Polygon" else [footprint]
        parts = [part for part in parts if part.geom_type == "Polygon"]
        outlines = []
        for part in parts:
            if part.area < MIN_AREA:
                continue
            others = [placed[i] for i in np.nonzero(shapely.intersects(np.array(placed, dtype=object), part))[0]] \
                if placed else []
            piece = part
            if others:
                cover = shapely.unary_union(others)
                if part.intersection(cover).area > COVERED * part.area:
                    continue   # under a taller building: neither box nor kit
                piece = part.difference(cover)
                if piece.geom_type != "Polygon":
                    piece = max(getattr(piece, "geoms", [piece]), key=lambda g: g.area)
                if piece.geom_type != "Polygon" or piece.area < KEEP * part.area:
                    piece = part   # a sliver cut: keep the part whole
            if piece.area < MIN_AREA or min_side(piece) < MIN_SIDE:
                STAYS["small or thin"] += 1
                stays.add(record["bin"])
                continue
            simple = simplify_outline(piece)
            if simple is None:
                STAYS["outline degenerate"] += 1
                stays.add(record["bin"])
                continue
            outlines.append(simple)
        if record["bin"] in stays or not outlines:
            if record["bin"] in stays:
                placed.append(footprint)
            else:
                replaced.add(record["bin"])   # all of it under taller buildings
            continue
        from shapely.geometry import Polygon
        for outer, courts in outlines:
            shape = Polygon(outer, courts)
            placed.append(shape)
            resolved.append((record, outer, courts, shape, height, mapping, len(outlines)))
    tree = shapely.STRtree(placed)
    index_of = {id(geometry): k for k, geometry in enumerate(placed)}
    assembled = []
    for record, outer, courts, shape, height, mapping, count in resolved:
        folder = kit_folder(record, mapping)
        tower = folder in TOWER_KITS
        kit = kits[folder]
        outer, kinds, front = edge_spans(outer, shape, streets, placed, tree, index_of[id(shape)])
        outer = outer[front:] + outer[:front]
        kinds = kinds[front:] + kinds[:front]
        origin = np.array(outer[0])
        e = (np.array(outer[1]) - origin) / np.linalg.norm(np.array(outer[1]) - origin)
        n = np.array([-e[1], e[0]])

        def local(p):
            q = np.array(p) - origin
            return (round(float(q @ e), 3), round(float(q @ n), 3))
        part = sum(1 for a in assembled if a["bin"] == record["bin"])
        floors = floors_for(kit, height, tower)
        ground_kit, upper_kit = floor_kit_settings(record, floors, kit)
        assembled.append({
            "bin": record["bin"] + (f"-{part + 1}" if count > 1 else ""), "kit": KITS.format(folder), "folder": folder,
            "origin": (float(origin[0]), float(origin[1])),
            # Building frame -> city frame: +x to e, +z (out of the front) to (-e.z, e.x).
            "yaw": math.atan2(-e[1], e[0]),
            "floors": floors,
            "groundFloorKit": ground_kit, "floorKit": upper_kit,
            "use": floor_kits(record, floors),
            "base": float(record["base"]) + legacy.BASE_SINK,
            "groundRole": "" if tower else (mapping[1] or ""),
            # The BIN (some records' are placeholders such as "1000000-2": their text hashed).
            "seed": (int(record["bin"]) if record["bin"].isdigit() else zlib.crc32(record["bin"].encode())) % 2147483647,
            "tiers": [(0, [local(p) for p in outer], kinds, [[local(p) for p in court] for court in courts])]})
        if folder == "ArtDecoTower":
            assembled[-1]["tiers"] += setback_tiers([local(p) for p in outer], floors, height)
        replaced.add(record["bin"])
    # The archive's boxes of the buildings that stay boxes (box centres in cm, as the records keep them).
    replaced_centres = set()
    for record in records:
        if record["bin"] in replaced and record["bin"] not in stays and "boxes" in record:
            b = record["boxes"]
            replaced_centres.update((b[i], b[i + 1]) for i in range(0, len(b), 2))
    header, _, cells = _cache("archive", lambda: toa.read(legacy.ARCHIVE))
    span = header["cells_x"] * header["cell_width"]
    boxes, stand_ins = [], []
    for (cx, cz), layers in cells.items():
        if cx * span > high_x or (cx + 1) * span < low_x or cz * span > high_z or (cz + 1) * span < low_z:
            continue   # no part of the box (boxes stay in their centre's cell)
        for name, placement_list, _ in layers:
            if name != "Buildings":
                continue
            for asset, (x, y, z), yaw, scale, stretch, *_ in placement_list:
                wx, wz = cx * span + x, cz * span + z
                if not (low_x <= wx <= high_x and low_z <= wz <= high_z):
                    continue
                key = (int(round(wx * 100)), int(round(wz * 100)))
                replaced_box = any((key[0] + dx, key[1] + dz) in replaced_centres for dx in (-2, -1, 0, 1, 2)
                                   for dz in (-2, -1, 0, 1, 2))
                (stand_ins if replaced_box else boxes).append(
                    (asset, (wx, y, wz), yaw, tuple(s * scale for s in stretch)))
    # The skyline layer's boxes (buildings over 60 m), packed in the scene.
    def skyline():
        import re
        text = city_sidewalks.SCENE.read_text(encoding="utf-8")
        at = text.index('TerrainObjectLayer.layerName="Skyline buildings"')
        return legacy.unpack_placements(re.compile(r'placementsPacked="([0-9a-f]+)"').search(text, at).group(1))
    for asset, (x, y, z), _normal, yaw, scale, stretch in _cache("skyline", skyline):
        if not (low_x <= x <= high_x and low_z <= z <= high_z):
            continue
        key = (int(round(x * 100)), int(round(z * 100)))
        replaced_box = any((key[0] + dx, key[1] + dz) in replaced_centres
                           for dx in (-2, -1, 0, 1, 2) for dz in (-2, -1, 0, 1, 2))
        (stand_ins if replaced_box else boxes).append((asset, (x, y, z), yaw, tuple(s * scale for s in stretch)))
    return assembled, boxes, specials, stand_ins


if __name__ == "__main__":
    from road_test_scene import CITY_BOX
    built, kept, specials, stand_ins = buildings(shapely.box(*CITY_BOX))
    from collections import Counter
    edges = Counter(k for b in built for k in b["tiers"][0][2])
    print(len(built), "assembled", Counter(b["folder"] for b in built), len(kept), "boxes kept",
          len(specials), "special towers;", len(stand_ins), "stand-in boxes;", "edges street/rear/party", edges[0], edges[1], edges[2],
          "points", sum(len(b["tiers"][0][1]) for b in built), "courts", sum(len(b["tiers"][0][3]) for b in built),
          "non-rectangles", sum(1 for b in built if len(b["tiers"][0][1]) != 4))
    print("floor kits (ground, upper):", Counter(b["use"] for b in built).most_common(),
          "; own kits written:", sum(1 for b in built if b["groundFloorKit"] or b["floorKit"]))
