"""Alleys of the abandoned city (.md/buildings_notes.md "Sides, alleys and back doors").

  python tools/apocalypse_alleys.py [--wires] [--dry-run]

The city's assembly marks a wall that faces another building across a narrow gap as an alley wall
(edge kind 3, tools/city_assembly.edge_spans); the engine gives it windows, a service door and the
first claim on a fire escape. This tool dresses the gaps themselves, from the setting's assembled
buildings (Assets/Apocalypse/Terrain/Manhattan/world.buildings), as three object layers in the
setting's object archive (world.objects), streamed with the cells like the street furniture:

  Alley gates    across each alley's mouth on a street (the end of an alley wall where its building's
                 street front begins): left open, an iron gate, a chain-link fence with a gate, or a
                 closed chain-link fence; a gate stands shut or open. Their colliders decide the way
                 in: a fence or a shut gate blocks it, an open gate lets one through.
  Alley wires    electrical and phone lines strung across the alley between its two walls, sagging,
                 a few at a time at stations along it (--wires writes their meshes and prefabs:
                 Assets/Apocalypse/Street/{Meshes,Materials,Prefabs}/AlleyWire_*).
  Alley clutter  dumpsters, wheeled bins and bags against the alley walls, power boxes on them.

Models: Poly Haven CC0 (tools/apocalypse_props.py: ChainlinkPanel, ChainlinkPost, ChainlinkGateFrame,
ChainlinkGateLeaf, IronGate_01-03, PowerBox, TrashBag), the street models' dumpsters and wheeled bins
(Assets/Apocalypse/Street/pieces.json) and the generated wires. Every placement is ordinary layer
data, edited like any object layer; a run replaces these three layers and nothing else. Choices are
seeded by the alley's place, so a rerun on the same buildings lays the same alleys.

Run after the setting's buildings are in place (tools/build_apocalypse_city.py calls apply() after
the ruins: a collapsed building has no walls to string wires to).
"""
import json
import math
import random
import sys
import zlib
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import building_archive as ba  # noqa: E402
import terrain_object_archive as toa  # noqa: E402
import woodland_assets as wa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TERRAIN = ASSETS / "Apocalypse" / "Terrain" / "Manhattan"
BUILDINGS = TERRAIN / "world.buildings"
ARCHIVE = TERRAIN / "world.objects"
SCENE = ASSETS / "Scenes" / "Apocalypse" / "manhattan_apocalypse.scene"
PIECES = ASSETS / "Apocalypse" / "Street" / "pieces.json"
STREET = ASSETS / "Apocalypse" / "Street"
PROPS = "Assets/Apocalypse/Props/Prefabs/"
PROP_MESHES = ASSETS / "Apocalypse" / "Props" / "Meshes"

GATES, WIRES, CLUTTER = "Alley gates", "Alley wires", "Alley clutter"

EDGE_STREET, EDGE_ALLEY = 0, 3      # BuildingEdgeKind
ALLEY_REACH = 8.5       # m: the building across an alley wall is looked for this far out
NARROWEST = 1.2         # m: a narrower gap is left alone (a slot, not an alley)
MOUTH_SETBACK = 0.45    # m: a mouth's gate or fence stands this far into the alley
MOUTH_MERGE = 3.0       # m: mouths nearer than this are one (both walls of an alley find it)
# How a mouth is closed (shares): open, an iron gate (only where it spans IRON_SPAN), a chain-link
# fence with a gate, a closed chain-link fence. A gate stands open with GATE_OPEN.
MOUTH_CHOICE = {"open": 0.35, "iron": 0.2, "gate": 0.27, "fence": 0.18}
IRON_SPAN = (2.2, 4.6)  # m: the iron gate's two leaves (2.95 m) stretched to the gap within this
GATE_OPEN = 0.45
OPEN_ANGLE = (75.0, 110.0)   # degrees an open leaf stands from shut, into the alley
PANEL = 1.91            # m: the chain-link panel's and the gate frame's width
LEAF_LIFT, LEAF_SHIFT = 0.1, 0.03   # m: the gate leaf in its frame (the source's: up, along)
IRON_LEAVES = ((PROPS + "IronGate_02.prefab", -1.415, 0.015), (PROPS + "IronGate_01.prefab", -0.035, 1.435))
IRON_BAR, IRON_BAR_Y, IRON_WIDTH = PROPS + "IronGate_03.prefab", 2.2, 2.95
# Wires: stations along each alley wall, a few lines each, between WIRE_LOW and a metre under the
# lower of the two walls' tops.
WIRE_SPACING = (5.0, 11.0)   # m between stations
WIRE_LINES = (1, 3)
WIRE_LOW = 3.8
WIRE_SAGS = (0.12, 0.3, 0.6, 1.1)    # m: the generated wires' sag at mid-span (the last a slack line)
WIRE_SAG_WEIGHTS = (0.3, 0.35, 0.25, 0.1)
WIRE_RADIUS = 0.009
WIRE_STATION_MERGE = 2.5   # m: a station this near one strung from the alley's other wall is that one
# Clutter along the alley walls, per metre of wall (kept MOUTH_CLEAR from the mouths).
MOUTH_CLEAR = 2.0
DUMPSTER_PER_M, BIN_PER_M, BAGS_PER_M, POWER_PER_M = 0.025, 0.04, 0.06, 0.03
POWER_BOX_Y = 1.45      # m: a power box's foot above the alley floor
PASSAGE = {"dumpster": 1.0, "wheeled bin": 0.8}   # m: left clear beside a dumpster or bin across the alley


def templates():
    common = {"type": "TerrainObjectLayer", "colliderCellSize": 128.0, "colliderCellRadius": 1, "farObjects": False,
              "farImpostors": False, "shadowLod": 1, "allowStretch": True}
    return {
        GATES: common | {"layerName": GATES, "viewDistance": 220.0, "lod1Distance": 25.0, "lod2Distance": 80.0,
                         "shadowDistance": 60.0, "shadowFadeWidth": 20.0},
        WIRES: common | {"layerName": WIRES, "viewDistance": 140.0, "lod1Distance": 25.0, "lod2Distance": 70.0,
                         "shadowDistance": 35.0, "shadowFadeWidth": 10.0},
        CLUTTER: common | {"layerName": CLUTTER, "viewDistance": 150.0, "lod1Distance": 20.0, "lod2Distance": 60.0,
                           "shadowDistance": 40.0, "shadowFadeWidth": 15.0},
    }


# --- wires ------------------------------------------------------------------------------------

def wire_name(sag):
    return f"AlleyWire_Sag{round(sag * 100):03d}"


def write_wires():
    """A wire per sag: a thin tube along x from 0 to 1 m (a placement stretches it to its span)
    hanging `sag` metres at mid-span (a parabola: stretching keeps the sag in metres and the
    tube's section round), its foot at the start. One level (480 triangles, under
    tools/lod_policy's one-level size); the layer's view distance hides it."""
    for folder in ("Meshes", "Materials", "Prefabs"):
        (STREET / folder).mkdir(parents=True, exist_ok=True)
    material = wa.write_material(STREET / "Materials" / "AlleyWire.material", baseColor=[0.035, 0.034, 0.033],
                                 roughness=0.55, metallic=0.0)
    sides, segments = 6, 40
    for sag in WIRE_SAGS:
        name = wire_name(sag)
        mb = wa.MeshBuilder()
        rings = []
        for i in range(segments + 1):
            x = i / segments
            y = -4.0 * sag * x * (1.0 - x)
            # The section turned square to the curve (its slope at a 1 m span; for a 1 cm line the
            # stretch's shear does not show).
            slope = -4.0 * sag * (1.0 - 2.0 * x)
            tangent = np.array([1.0, slope, 0.0]) / math.hypot(1.0, slope)
            up = np.array([-tangent[1], tangent[0], 0.0])
            side = np.array([0.0, 0.0, 1.0])
            ring = []
            for j in range(sides):
                a = 2.0 * math.pi * j / sides
                normal = up * math.cos(a) + side * math.sin(a)
                ring.append(mb.vertex(tuple(np.array([x, y, 0.0]) + WIRE_RADIUS * normal), tuple(normal),
                                      (x * 8.0, j / sides)))
            rings.append(ring)
        for i in range(segments):
            for j in range(sides):
                mb.quad(rings[i][j], rings[i][(j + 1) % sides], rings[i + 1][(j + 1) % sides], rings[i + 1][j])
        path = STREET / "Meshes" / f"{name}.mesh"
        mb.write_native(path)
        wa.write_prefab(STREET / "Prefabs" / f"{name}.prefab", name,
                        [dict(mesh=wa.asset_path(path), material=wa.engine_path(material))])
        print(f"{name}: sag {sag:g} m")


# --- the buildings ----------------------------------------------------------------------------

_KITS = {}


def kit_grid(path):
    """(ground, floor, crown) of a kit.json (assets path)."""
    if path not in _KITS:
        file = ASSETS / path.removeprefix("Assets/")
        kit = json.loads(file.read_text(encoding="utf-8")) if file.exists() else {}
        _KITS[path] = (float(kit.get("ground", 3.6)), float(kit.get("floor", 3.0)), float(kit.get("crown", 0.9)))
    return _KITS[path]


class Wall:
    """An alley wall in the city frame: from a to b, outward n, along d; its building's index;
    the kinds of the edges before and after it (a mouth where a street front begins)."""
    def __init__(self, a, b, building, before, after):
        self.a, self.b = np.array(a), np.array(b)
        self.length = float(np.linalg.norm(self.b - self.a))
        self.d = (self.b - self.a) / self.length
        self.n = np.array([-self.d[1], self.d[0]])
        self.building, self.before, self.after = building, before, after


def load_buildings(path=BUILDINGS):
    """(footprints, bases, tops, walls): every standing building's ground tier as a polygon (city
    frame), its ground height and wall top, and its alley walls."""
    from shapely.geometry import Polygon
    header, cells = ba.read(path)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    footprints, bases, tops, walls = [], [], [], []
    _GROUND.update(span=span_x, spacing=header["cell_width"])
    for (cx, cz), records in cells.items():
        for record in records:
            building = record["building"]
            tiers = building.get("tiers") or []
            if not tiers or int(building.get("ruin", 0)) >= 3:
                continue
            x, y, z = record["position"]
            origin = np.array([cx * span_x + x, cz * span_z + z])
            yaw = float(record["yaw"])
            e, n = np.array([math.cos(yaw), -math.sin(yaw)]), np.array([math.sin(yaw), math.cos(yaw)])
            flat = tiers[0]["outline"]
            outline = [origin + flat[i] * e + flat[i + 1] * n for i in range(0, len(flat) - 1, 2)]
            if len(outline) < 3:
                continue
            shape = Polygon(outline)
            if not shape.is_valid or shape.area < 1.0:
                continue
            index = len(footprints)
            ground, floor, crown = kit_grid(building.get("kit", "Assets/Buildings/Kits/BrickTenement/kit.json"))
            floors = int(building.get("floors", 5))
            footprints.append(shape)
            bases.append(float(y))
            tops.append(float(y) + ground + (floors - 1) * floor)
            kinds = list(tiers[0].get("edges") or [])
            kinds += [EDGE_STREET if not kinds else 1] * (len(outline) - len(kinds))
            for i, kind in enumerate(kinds[:len(outline)]):
                if kind == EDGE_ALLEY:
                    walls.append(Wall(outline[i], outline[(i + 1) % len(outline)], index,
                                      kinds[i - 1], kinds[(i + 1) % len(outline)]))
    return footprints, bases, tops, walls


def across(point, n, own, footprints, tree):
    """(distance, building) to the nearest other building out along n from a wall point, or None."""
    import shapely
    from shapely.geometry import LineString
    ray = LineString([point + n * 0.02, point + n * ALLEY_REACH])
    best = None
    for k in tree.query(ray, predicate="intersects"):
        if k == own:
            continue
        hit = ray.intersection(footprints[k].exterior)
        if hit.is_empty:
            continue
        distance = shapely.distance(shapely.Point(point), hit)
        if best is None or distance < best[0]:
            best = (float(distance), int(k))
    return best


# --- laying out -------------------------------------------------------------------------------

def yaw_of(direction):
    """The yaw that turns a model's +x onto the direction (x, z) (rotateY: x -> (cos, -sin))."""
    return math.degrees(math.atan2(-direction[1], direction[0]))


def facing(direction):
    """The yaw that turns a model's front (+z) onto the direction (rotateY: z -> (sin, cos))."""
    return math.degrees(math.atan2(direction[0], direction[1]))


_GROUND = {}   # the height archive and the cells' span and spacing (from the buildings' header)


def ground(point, fallback):
    """The setting's terrain height at a city point (apocalypse_ground_rule's height archive, as
    tools/apocalypse_overgrowth.settle puts plants on it); fallback where there is none."""
    if "heights" not in _GROUND:
        try:
            import apocalypse_ground_rule
            _GROUND["heights"] = apocalypse_ground_rule.heights()
        except (OSError, ValueError):
            _GROUND["heights"] = None
    if _GROUND["heights"] is None or "span" not in _GROUND:
        return fallback
    y = float(_GROUND["heights"].at(np.array([point[0]]), np.array([point[1]]), _GROUND["span"],
                                    _GROUND["spacing"])[0])
    return fallback if math.isnan(y) else y


class Points:
    """Points on a grid of `reach`-metre squares: whether one lies within `reach` of a point
    (the island has tens of thousands of mouths and stations; a list would be searched whole)."""
    def __init__(self, reach):
        self.reach, self.cells = reach, {}

    def near(self, point):
        cx, cz = math.floor(point[0] / self.reach), math.floor(point[1] / self.reach)
        return any(math.dist(point, other) < self.reach
                   for dx in (-1, 0, 1) for dz in (-1, 0, 1) for other in self.cells.get((cx + dx, cz + dz), ()))

    def add(self, point):
        key = (math.floor(point[0] / self.reach), math.floor(point[1] / self.reach))
        self.cells.setdefault(key, []).append((float(point[0]), float(point[1])))


def seeded(*key):
    return random.Random(zlib.crc32(repr(key).encode()))


class Layout:
    def __init__(self, pieces):
        self.pieces = pieces
        self.placements = []          # (layer, (asset, (x, y, z), yaw degrees, scale, stretch))
        self.counts = {}

    def add(self, layer, kind, asset, point, y, yaw, stretch=(1.0, 1.0, 1.0)):
        self.placements.append((layer, (asset, (float(point[0]), float(y), float(point[1])), float(yaw), 1.0,
                                        tuple(float(v) for v in stretch))))
        self.counts[kind] = self.counts.get(kind, 0) + 1


def leaf(layout, kind, asset, hinge, extent, sign, y, sx, into, rng):
    """A gate leaf hung at `hinge`, reaching `extent` metres along `sign` * the gate's line when
    shut (its model's +x along the line from the hinge for sign +1), swung into the alley when
    open. Returns whether it stands open."""
    line = into[0]
    alley = into[1]
    open_ = rng.random() < GATE_OPEN
    reach = line * sign
    if open_:
        angle = math.radians(rng.uniform(*OPEN_ANGLE))
        reach = reach * math.cos(angle) + alley * math.sin(angle)
    centre = hinge + reach * (extent / 2)
    layout.add(GATES, kind + (" (open)" if open_ else " (shut)"), asset, centre, y, yaw_of(reach * sign),
               (sx, 1.0, 1.0))
    return open_


def close_mouth(layout, start, line, width, alley, y, rng):
    """Lays a mouth's choice across it: from `start` along `line` for `width` metres; `alley` the
    way into the alley (an open leaf swings that way)."""
    choice = rng.choices(list(MOUTH_CHOICE), weights=list(MOUTH_CHOICE.values()))[0]
    if choice == "iron" and not IRON_SPAN[0] <= width <= IRON_SPAN[1]:
        choice = "gate"
    if choice == "open":
        layout.counts["mouth left open"] = layout.counts.get("mouth left open", 0) + 1
        return
    yaw = yaw_of(line)
    if choice == "iron":
        s = width / IRON_WIDTH
        middle = start + line * (width / 2)
        for asset, low, high in IRON_LEAVES:
            # The leaf hangs at its outer end: the left one at its low end, the right at its high end.
            outer = low if low < -0.5 else high
            hinge = middle + line * (outer * s)
            sign = 1.0 if outer < 0 else -1.0
            leaf(layout, "iron gate leaf", asset, hinge, (high - low) * s, sign, y, s, (line, alley), rng)
        layout.add(GATES, "iron gate bar", IRON_BAR, middle, y + IRON_BAR_Y, yaw, (s, 1.0, 1.0))
        return
    # As many panels as stretch least (a stretched panel's mesh shows it either way).
    panels = min((n for n in (math.floor(width / PANEL), math.ceil(width / PANEL)) if n >= 1),
                 key=lambda n: abs(math.log(width / (n * PANEL))))
    sx = width / (panels * PANEL)
    gate = rng.randrange(panels) if choice == "gate" else -1
    for k in range(panels):
        centre = start + line * ((k + 0.5) * PANEL * sx)
        if k == gate:
            layout.add(GATES, "chain-link gate frame", PROPS + "ChainlinkGateFrame.prefab", centre, y, yaw, (sx, 1, 1))
            hinge = centre + line * ((LEAF_SHIFT - 0.485) * sx)
            leaf(layout, "chain-link gate leaf", PROPS + "ChainlinkGateLeaf.prefab", hinge,
                 0.97 * sx, 1.0, y + LEAF_LIFT, sx, (line, alley), rng)
        else:
            layout.add(GATES, "chain-link panel", PROPS + "ChainlinkPanel.prefab", centre, y, yaw,
                       (sx, 1.0, 1.0))
    for k in range(panels + 1):
        layout.add(GATES, "chain-link post", PROPS + "ChainlinkPost.prefab", start + line * (k * PANEL * sx), y, 0.0)


def mouths(walls, footprints, bases, tree):
    """Each alley mouth on a street: (start on the wall, line across, width, way in, floor height),
    one per alley end (the two walls of an alley find the same mouth)."""
    found, seen = [], Points(MOUTH_MERGE)
    for wall in walls:
        for end, before_street in ((0, wall.before == EDGE_STREET), (1, wall.after == EDGE_STREET)):
            if not before_street or wall.length < MOUTH_SETBACK * 2:
                continue
            into = wall.d if end == 0 else -wall.d
            point = (wall.a if end == 0 else wall.b) + into * MOUTH_SETBACK
            hit = across(point, wall.n, wall.building, footprints, tree)
            if hit is None or hit[0] < NARROWEST:
                continue
            middle = point + wall.n * (hit[0] / 2)
            if seen.near(middle):
                continue
            seen.add(middle)
            y = ground(middle, min(bases[wall.building], bases[hit[1]]))
            found.append((middle, point, wall.n, hit[0], into, y))
    return found


def dress_walls(layout, walls, footprints, bases, tops, tree, mouth_points):
    mouths_near = Points(MOUTH_CLEAR)
    for point in mouth_points:
        mouths_near.add(point)
    """Wires across each alley wall's gap and clutter along it."""
    dumpsters = layout.pieces.get("dumpster", [])
    bins = layout.pieces.get("wheeled_bin", [])
    stations = Points(WIRE_STATION_MERGE)   # the middles of the gaps wires were strung across
    for wall in walls:
        rng = seeded("alley wall", round(float(wall.a[0]), 1), round(float(wall.a[1]), 1),
                     round(float(wall.b[0]), 1), round(float(wall.b[1]), 1))

        # Wires: a station every WIRE_SPACING, lines between WIRE_LOW and under the lower wall top.
        s = rng.uniform(1.0, WIRE_SPACING[1] / 2)
        while s < wall.length - 0.5:
            foot = wall.a + wall.d * s
            hit = across(foot, wall.n, wall.building, footprints, tree)
            middle = None if hit is None else foot + wall.n * (hit[0] / 2)
            if hit is not None and hit[0] >= NARROWEST and not stations.near(middle):
                stations.add(middle)
                base = ground(middle, bases[wall.building])
                top = min(tops[wall.building], tops[hit[1]]) - 1.0
                for _ in range(rng.randint(*WIRE_LINES)):
                    if top <= base + WIRE_LOW:
                        break
                    sag = rng.choices(WIRE_SAGS, weights=WIRE_SAG_WEIGHTS)[0]
                    sag = min(sag, max(WIRE_SAGS[0], hit[0] * 0.25))
                    y = rng.uniform(base + WIRE_LOW, top)
                    along = rng.uniform(-0.6, 0.6)
                    start = foot + wall.d * along
                    layout.add(WIRES, "wire", f"Assets/Apocalypse/Street/Prefabs/{wire_name(sag)}.prefab", start, y,
                               yaw_of(wall.n), (hit[0], 1.0, 1.0))
            s += rng.uniform(*WIRE_SPACING)
        # Clutter against the wall, facing out.
        out = facing(wall.n)
        for per_m, kind in ((DUMPSTER_PER_M, "dumpster"), (BIN_PER_M, "wheeled bin"), (BAGS_PER_M, "trash bags"),
                            (POWER_PER_M, "power box")):
            for _ in range(np.random.default_rng(rng.randrange(1 << 30)).poisson(per_m * wall.length)):
                s = rng.uniform(0.6, max(0.7, wall.length - 0.6))
                foot = wall.a + wall.d * s
                if mouths_near.near(foot):
                    continue
                base = ground(foot + wall.n * 0.5, bases[wall.building])
                choices = {"dumpster": dumpsters, "wheeled bin": bins}.get(kind)
                piece = rng.choice(choices) if choices else None
                if piece is not None:
                    gap = across(foot, wall.n, wall.building, footprints, tree)
                    if gap is not None and gap[0] < piece["depth"] + 0.15 + PASSAGE[kind]:
                        continue
                if kind in PASSAGE and piece is None:
                    continue
                if kind == "dumpster":
                    layout.add(CLUTTER, kind, piece["prefab"], foot + wall.n * (piece["depth"] / 2 + 0.15), base,
                               out + rng.uniform(-6, 6))
                elif kind == "wheeled bin":
                    layout.add(CLUTTER, kind, piece["prefab"], foot + wall.n * (piece["depth"] / 2 + 0.1), base,
                               out + rng.uniform(-25, 25))
                elif kind == "trash bags":
                    for _ in range(rng.randint(2, 5)):
                        spot = foot + wall.d * rng.uniform(-0.8, 0.8) + wall.n * rng.uniform(0.3, 0.9)
                        layout.add(CLUTTER, kind, PROPS + "TrashBag.prefab", spot, ground(spot, base),
                                   rng.uniform(0, 360))
                elif kind == "power box":
                    layout.add(CLUTTER, kind, PROPS + "PowerBox.prefab", foot + wall.n * 0.06, base + POWER_BOX_Y, out)


def lay_out(pieces, buildings=BUILDINGS):
    import shapely
    footprints, bases, tops, walls = load_buildings(buildings)
    tree = shapely.STRtree(footprints)
    layout = Layout(pieces)
    found = mouths(walls, footprints, bases, tree)
    for middle, start, line, width, into, y in found:
        rng = seeded("alley mouth", round(float(middle[0]), 1), round(float(middle[1]), 1))
        close_mouth(layout, start + line * 0.02, line, width - 0.04, into, y, rng)
    dress_walls(layout, walls, footprints, bases, tops, tree, [m[0] for m in found])
    layout.counts["alley walls"] = len(walls)
    layout.counts["alley mouths"] = len(found)
    return layout


# --- writing ----------------------------------------------------------------------------------

def layer_settings(text):
    """The scene's TerrainManager.objectLayerSettings with this tool's layers (replaced)."""
    import apocalypse_street_furniture as furniture
    saved = furniture.templates
    furniture.templates = templates
    try:
        return furniture.layer_settings(text)
    finally:
        furniture.templates = saved


def apply(text, archive=None, buildings=None, dry_run=False):
    """Writes the three layers into the archive; returns the scene text with their settings and
    the counts."""
    archive = Path(archive or ARCHIVE)
    if not all((STREET / "Prefabs" / f"{wire_name(sag)}.prefab").exists() for sag in WIRE_SAGS):
        write_wires()
    pieces = json.loads(PIECES.read_text(encoding="utf-8")) if PIECES.exists() else {}
    layout = lay_out(pieces, Path(buildings or BUILDINGS))
    if dry_run:
        return text, layout.counts
    header, existing, cells = toa.read(archive)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    ours = set(templates())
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
        kept.setdefault(cell, []).extend((layer, placements, True) for layer, placements in layers.items())
    layer_templates = [(n, t) for n, t in existing if n not in ours] + list(templates().items())
    toa.write(archive, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, kept)
    if outside:
        layout.counts["outside the terrain"] = outside
    return layer_settings(text), layout.counts


def summary(counts):
    return ", ".join(f"{count} {name}" for name, count in counts.items())


if __name__ == "__main__":
    if "--wires" in sys.argv:
        write_wires()
    else:
        dry = "--dry-run" in sys.argv
        scene_text, placed = apply(SCENE.read_text(encoding="utf-8"), dry_run=dry)
        if not dry:
            SCENE.write_text(scene_text, encoding="utf-8", newline="\n")
        print(summary(placed))
