"""Overgrowth along the abandoned city's streets (.md/apocalypse_notes.md, phase 4): four
object layers in the setting's own object archive (Assets/Apocalypse/Terrain/Manhattan/
world.objects), streamed and drawn instanced with the terrain's cells like the city's
street trees:

  Overgrowth trees    saplings to grown trees through the sidewalks (never in the
                      roadbed, where the road kit leaves its cars)
  Overgrowth bushes   along the building line and the curb, along the edge of roads
                      without sidewalks
  Overgrowth weeds    grass patches from the curb across the sidewalks (the shoulder of
                      roads without one), not in the roadbed: they grew up through the
                      road kit's parked and abandoned cars
  Overgrowth ivy      ivy sheets up from the foot of walls that face a street, hanging
                      from their roof edges and in curtains and clumps between
                      (tools/apocalypse_ivy.py makes the pieces)

Placements follow each road of the scene (its points and lane spec), seeded by the road,
so a rebuild lays them out the same. The amounts are the tables below; each layer's
distances are its TerrainObjectLayer settings (the archive's template, mirrored in the
scene's TerrainManager.objectLayerSettings, where the editor shows and edits them).
The layers are replaced on every run; the archive's other layers are kept.

Trees, bushes and weeds stand on the terrain under them (the height archive at each one's own
x, z): a road's sidewalks are terrain, not road (RoadProfile.h), and its points meet the
terrain only at themselves, so heights taken along the road floated patches up to metres over
the ground between points and across sloping streets (user, 2026-12-08: "floating grass").

Called by tools/build_apocalypse_city.py (apply(scene text)); on its own it reads the
built scene: python tools/apocalypse_overgrowth.py
Only settling the archive's existing trees, bushes and weeds on the ground (keeps everything
else, edits made in the editor too): python tools/apocalypse_overgrowth.py --settle
"""

import math
import random
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_footprints  # noqa: E402
import terrain_object_archive as toa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
ARCHIVE = ASSETS / "Apocalypse" / "Terrain" / "Manhattan" / "world.objects"
SCENE = ASSETS / "Scenes" / "Apocalypse" / "manhattan_apocalypse.scene"
WOODLAND = "Assets/Prefabs/Woodland/"
TREES, BUSHES, WEEDS, IVY = "Overgrowth trees", "Overgrowth bushes", "Overgrowth weeds", "Overgrowth ivy"
IVY_PIECES = ASSETS / "Apocalypse" / "Overgrowth" / "pieces.json"      # tools/apocalypse_ivy.py
KIT_BUILDINGS = ROOT / ".local" / "city" / "kit_test_buildings.json"   # tools/city_kit_test.py
KITS = ASSETS / "Buildings" / "Kits"
END_CLEAR = 7.0                 # metres at each end of a road left clear (its junctions)
SIDEWALK_RAISE = 0.13           # the sidewalk stands this far above the roadbed's points (layout only:
                                # settle() puts every placement on the terrain afterwards)

# Trees: prefab -> (weight, smallest scale, largest scale).
TREE_KINDS = {
    "Oaks/Sapling_oak_tree_001": (2, 1.2, 2.4), "Oaks/Sapling_oak_tree_002": (2, 1.2, 2.4),
    "Oaks/Small_oak_tree_001": (3, 0.9, 1.6), "Oaks/Small_oak_tree_002": (3, 0.9, 1.6),
    "Oaks/Small_oak_tree_003": (3, 0.9, 1.6), "Broadleaf/Broadleaf_upright_01": (4, 1.0, 1.8),
    "Broadleaf/Broadleaf_slender_01": (4, 1.0, 1.8), "Oaks/Medium_oak_tree_001": (3, 0.9, 1.5),
    "Oaks/Medium_oak_tree_002": (3, 0.9, 1.5), "Oaks/Medium_oak_tree_003": (3, 0.9, 1.5),
    "Oaks/Big_oak_tree_001": (0.7, 0.6, 0.9), "Oaks/Big_oak_tree_003": (0.7, 0.6, 0.9),
}
BUSH_KINDS = ["Bushes/Small_bush_1", "Bushes/Small_bush_2", "Bushes/Medium_bush_1", "Bushes/Medium_bush_2",
              "Bushes/Medium_bush_3", "Bushes/tall_bush_1", "Bushes/tall_bush_2", "Bushes/tall_bush_3",
              "Bushes/tall_bush_4"]
WEED_KINDS = [f"Grass/MeadowPatch_0{k}" for k in (1, 2, 3, 4)]
# Per layer: spacing of the slots along a side (m) and the share filled. Nothing grows in
# the roadbed (user, 2026-12-07): trees stand on the sidewalks only, and the road kit's
# parked cars and abandoned traffic fill the lanes.
TREE_SPACING, TREE_CHANCE = 12.0, 0.6
BUSH_SPACING, BUSH_CHANCE = 4.0, 0.6
WEED_SPACING, WEED_CHANCE = 2.0, 0.8
WEED_CURB_CLEAR = 0.3           # weed patches start this far past the curb line
# Ivy on the walls that face a street (a road's centre line within STREET_REACH of the
# wall): slots along the wall's foot, its roof edge (roofs up to IVY_ROOF_HEIGHT) and at
# heights between (ledges), each with its spacing and share filled.
STREET_REACH = 17.0
IVY_GROUND, IVY_ROOF, IVY_LEDGE = (7.0, 0.4), (9.0, 0.3), (6.0, 0.22)
IVY_ROOF_HEIGHT, IVY_LEDGE_HEIGHT = 40.0, 28.0
BOX_SINK = 0.3                  # a blockout box's base is this far below its lowest ground

ROAD = re.compile(r'<components:Road [^>]*?Road\.lanes="([^"]*)"')
POINT = re.compile(r'<item name="Point \d+"[^>]*>\s*<transform>\s*<Transform\.position[^>]*>([^<]*)<')


def templates():
    common = {"type": "TerrainObjectLayer", "colliderCellSize": 128.0, "colliderCellRadius": 1, "allowStretch": False}
    return {
        TREES: common | {"layerName": TREES, "farObjects": True, "viewDistance": 900.0, "lod1Distance": 60.0,
                         "lod2Distance": 300.0, "lodReferenceHeight": 20.0, "shadowDistance": 200.0,
                         "farShadowDistance": 900.0, "shadowFadeWidth": 100.0, "shadowLod": 1, "farImpostors": True,
                         "farImpostorDistance": 4000.0},
        BUSHES: common | {"layerName": BUSHES, "farObjects": False, "viewDistance": 320.0, "lod1Distance": 35.0,
                          "lod2Distance": 110.0, "shadowDistance": 90.0, "shadowFadeWidth": 30.0, "shadowLod": 1,
                          "farImpostors": False},
        WEEDS: common | {"layerName": WEEDS, "farObjects": False, "viewDistance": 110.0, "lod1Distance": 14.0,
                         "lod2Distance": 40.0, "shadowDistance": 0.0, "farImpostors": False, "snapToGround": True},
        IVY: common | {"layerName": IVY, "farObjects": False, "viewDistance": 450.0, "lod1Distance": 30.0,
                       "lod2Distance": 90.0, "shadowDistance": 60.0, "shadowFadeWidth": 20.0, "shadowLod": 1,
                       "farImpostors": False},
    }


def roads(text):
    """(lanes, [(x, y, z)]) of each road of a scene's text: the Point children of the
    road's own object (up to its closing tag, found by its indentation). The city's roads
    only: the outskirts' (tools/apocalypse_outskirts.py, its "Outskirts roads" group) grow
    no street overgrowth."""
    outskirts = re.search(r'\n(\s*)<item name="Outskirts roads"[^>]*>.*?\n\1</item>', text, re.S)
    if outskirts:
        text = text[:outskirts.start()] + text[outskirts.end():]
    out = []
    for match in ROAD.finditer(text):
        item = text.rfind("<item name=", 0, match.start())
        indent = text[text.rfind("\n", 0, item) + 1:item]
        end = text.find("\n" + indent + "</item>", match.end())
        points = [tuple(float(v) for v in p.split()) for p in POINT.findall(text, match.end(), end)]
        if len(points) >= 2:
            out.append((match.group(1).replace("&lt;", "<").replace("&gt;", ">"), points))
    return out


def cross_section(lanes):
    """Half width of the roadbed, the left and right sidewalks' widths."""
    tokens = [(t[0], float(t[1:].rstrip("<>"))) for t in lanes.split()]
    left = right = 0.0
    while tokens and tokens[0][0] == "W":
        left += tokens.pop(0)[1]
    while tokens and tokens[-1][0] == "W":
        right += tokens.pop()[1]
    return sum(width for _, width in tokens) / 2, left, right


def lay_out(lanes, points, rng):
    """{layer: [(asset, (x, y, z), yaw, scale, stretch)]} along one road."""
    half, left, right = cross_section(lanes)
    lengths = [math.dist((a[0], a[2]), (b[0], b[2])) for a, b in zip(points, points[1:])]
    total = sum(lengths)
    out = {TREES: [], BUSHES: [], WEEDS: []}
    if total < 2 * END_CLEAR + 4:
        return out

    def at(s, across, lift):
        for (a, b), length in zip(zip(points, points[1:]), lengths):
            if s <= length or (a, b) == (points[-2], points[-1]):
                t = min(max(s / max(length, 1e-6), 0.0), 1.0)
                dx, dz = (b[0] - a[0]) / max(length, 1e-6), (b[2] - a[2]) / max(length, 1e-6)
                # +across is the right-hand side looking along the road (TerrainTrails.cpp Across).
                return (a[0] + (b[0] - a[0]) * t + dz * across, a[1] + (b[1] - a[1]) * t + lift,
                        a[2] + (b[2] - a[2]) * t - dx * across)
            s -= length

    def add(layer, kind, s, across, scale):
        lift = SIDEWALK_RAISE if abs(across) > half else 0.0
        out[layer].append((f"{WOODLAND}{kind}.prefab", at(s, across, lift), rng.uniform(0, 360), round(scale, 2),
                           (1.0, 1.0, 1.0)))

    def slots(spacing):
        s = END_CLEAR + spacing / 2
        while s < total - END_CLEAR:
            yield s + rng.uniform(-0.4, 0.4) * spacing
            s += spacing

    tree_names, tree_weights = list(TREE_KINDS), [w for w, *_ in TREE_KINDS.values()]
    for sign, walk in ((-1, left), (1, right)):
        for s in slots(TREE_SPACING):
            if walk >= 1.5 and rng.random() < TREE_CHANCE:
                kind = rng.choices(tree_names, tree_weights)[0]
                _, low, high = TREE_KINDS[kind]
                add(TREES, kind, s, sign * (half + rng.uniform(0.6, min(walk - 0.4, 2.6))), rng.uniform(low, high))
        for s in slots(BUSH_SPACING):
            if rng.random() < BUSH_CHANCE:
                if walk >= 1.5:   # the building line mostly, else the curb
                    across = half + (walk - rng.uniform(0.3, 0.9) if rng.random() < 0.7 else rng.uniform(0.3, 0.9))
                else:
                    across = half + rng.uniform(0.6, 2.2)
                add(BUSHES, rng.choice(BUSH_KINDS), s, sign * across, rng.uniform(0.8, 1.7))
        for s in slots(WEED_SPACING):
            if rng.random() < WEED_CHANCE:
                # From the curb across the sidewalk (or the shoulder of a road without one).
                # Not in the roadbed: the road kit parks cars and leaves traffic in its
                # parking and travel lanes at slots of its own, and patches under them grew
                # up through the cars (user, 2026-12-07).
                across = rng.uniform(half + WEED_CURB_CLEAR, half + max(walk, 1.2))
                add(WEEDS, rng.choice(WEED_KINDS), s, sign * across, rng.uniform(0.9, 2.0))
    return out


def walls(cells, span, text, assembled=None):
    """(face centre x, base y, face centre z, yaw, length, height) of every building wall:
    the assembled buildings' tier walls (apocalypse_footprints), and where no building is
    assembled the blockout boxes of the archive's Buildings layer and of the scene's skyline
    layer, and the kit buildings. yaw (degrees) turns a piece's +z to the wall's outward side
    (its +x then runs along the wall)."""
    import json
    import city_kit_test
    if assembled is not None:
        yield from assembled.walls()
    # The old boxes and kit-test buildings of an assembled lot: the ivy hung on walls that
    # are no longer there, inside the building or in front of its facade.
    replaced = (lambda x, z: assembled is not None and bool(assembled.at(x, z)))
    solids = []     # centre x, base y, centre z, yaw, size x, height, size z
    for (cx, cz), entries in cells.items():
        for layer, placements, _ in entries:
            if layer == "Buildings":
                for _, (x, y, z), yaw, _, (sx, sy, sz), *_ in placements:
                    if replaced(cx * span + x, cz * span + z):
                        continue
                    solids.append((cx * span + x, y + BOX_SINK, cz * span + z, yaw, sx, sy - BOX_SINK, sz))
    at = text.index('TerrainObjectLayer.layerName="Skyline buildings"')
    packed = re.compile(r'placementsPacked="([0-9a-f]+)"').search(text, at)
    for _, (x, y, z), _, yaw, _, (sx, sy, sz) in city_kit_test.unpack_placements(packed.group(1)):
        solids.append((x, y + BOX_SINK, z, yaw, sx, sy - BOX_SINK, sz))
    if KIT_BUILDINGS.exists():
        kits = {}
        for building in json.loads(KIT_BUILDINGS.read_text(encoding="utf-8")):
            kit = kits.setdefault(building["kit"], json.loads((KITS / building["kit"] / "kit.json").read_text()))
            yaw, width, depth = math.radians(building["yaw"]), building["width"], building["depth"]
            height = kit["ground"] + kit.get("firstFloorRaise", 0.0) + (building["floors"] - 1) * kit["floor"]
            x, y, z = building["origin"]     # the front's left end; the building lies behind it (-z)
            x += math.cos(yaw) * width / 2 - math.sin(yaw) * depth / 2
            z += -math.sin(yaw) * width / 2 - math.cos(yaw) * depth / 2
            if replaced(x, z):
                continue
            solids.append((x, y, z, building["yaw"], width, height, depth))
    for x, y, z, yaw, sx, height, sz in solids:
        for turn, out, length in ((0, sz / 2, sx), (180, sz / 2, sx), (90, sx / 2, sz), (-90, sx / 2, sz)):
            facing = math.radians(yaw + turn)
            yield (x + math.sin(facing) * out, y, z + math.cos(facing) * out, yaw + turn, length, height)


def ivy(cells, span, text, street_roads, assembled=None):
    """Ivy placements (city frame) on the walls that face a street."""
    import json
    pieces = json.loads(IVY_PIECES.read_text(encoding="utf-8"))
    by_attach = {}
    for name, piece in pieces.items():
        by_attach.setdefault(piece["attach"], []).append((name, piece))
    # Road centre lines, sampled every 5 m into a grid of STREET_REACH squares.
    near = set()
    for _, points in street_roads:
        for a, b in zip(points, points[1:]):
            steps = max(int(math.dist((a[0], a[2]), (b[0], b[2])) / 5.0), 1)
            for k in range(steps + 1):
                t = k / steps
                near.add((math.floor((a[0] + (b[0] - a[0]) * t) / STREET_REACH),
                          math.floor((a[2] + (b[2] - a[2]) * t) / STREET_REACH)))
    out = []
    for x, y, z, yaw, length, height in walls(cells, span, text, assembled):
        if length < 3.0 or height < 3.0:
            continue
        facing = math.radians(yaw)
        ox, oz = math.sin(facing), math.cos(facing)            # outward
        ax, az = math.cos(facing), -math.sin(facing)           # along the wall (the piece's +x)
        gx, gz = math.floor((x + ox * 7.0) / STREET_REACH), math.floor((z + oz * 7.0) / STREET_REACH)
        if not any((gx + i, gz + j) in near for i in (-1, 0, 1) for j in (-1, 0, 1)):
            continue
        rng = random.Random(hash((round(x, 1), round(z, 1), round(yaw))) & 0xFFFFFFFF)

        def place(attach, spacing, chance, level, fits):
            u = -length / 2 + spacing / 2
            while u < length / 2:
                if rng.random() < chance:
                    choices = [(name, piece) for name, piece in by_attach.get(attach, []) if fits(piece)]
                    if choices:
                        name, piece = rng.choice(choices)
                        at = min(max(u + rng.uniform(-0.3, 0.3) * spacing, -length / 2 + piece["width"] / 2),
                                 length / 2 - piece["width"] / 2)
                        out.append((piece["prefab"], (x + ax * at, level(piece), z + az * at), yaw, 1.0,
                                    (1.0, 1.0, 1.0)))
                u += spacing

        fits = lambda piece: piece["width"] <= length and piece["height"] <= height * 0.9
        place("ground", *IVY_GROUND, lambda piece: y, fits)
        if height <= IVY_ROOF_HEIGHT:
            place("roof", *IVY_ROOF, lambda piece: y + height, fits)
        if height > 6.0:
            top = min(height - 0.5, IVY_LEDGE_HEIGHT)
            place("ledge", *IVY_LEDGE, lambda piece: y + rng.uniform(min(piece["height"] + 1.0, top), top), fits)
    return out


def layer_settings(text):
    """The scene's TerrainManager.objectLayerSettings with the three layers (replaced)."""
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
            f'detailLayer="{"Trees" if name in (TREES, IVY) else "Grass" if name == WEEDS else "Props"}">\n'
            f'{indent}    <components _arrayEncoding="spaceSeparatedNumbers"></components>\n'
            f'{indent}  </settings>\n{indent}</item>')
    return text[:start] + block + "\n          " + text[end:]


class RoadBeds:
    """The roadbeds of all roads (each segment widened by its half width), on a grid: a
    placement laid out along one road can still land in another's bed where roads cross,
    or in its own on the inside of a bend."""
    CELL = 32.0

    def __init__(self, scene_roads):
        self.grid = {}
        for lanes, points in scene_roads:
            half = cross_section(lanes)[0]
            for a, b in zip(points, points[1:]):
                low_x, high_x = min(a[0], b[0]) - half, max(a[0], b[0]) + half
                low_z, high_z = min(a[2], b[2]) - half, max(a[2], b[2]) + half
                for gx in range(math.floor(low_x / self.CELL), math.floor(high_x / self.CELL) + 1):
                    for gz in range(math.floor(low_z / self.CELL), math.floor(high_z / self.CELL) + 1):
                        self.grid.setdefault((gx, gz), []).append((a[0], a[2], b[0], b[2], half))

    def covers(self, x, z):
        for ax, az, bx, bz, half in self.grid.get((math.floor(x / self.CELL), math.floor(z / self.CELL)), ()):
            dx, dz = bx - ax, bz - az
            t = max(0.0, min(1.0, ((x - ax) * dx + (z - az) * dz) / (dx * dx + dz * dz or 1e-9)))
            if math.hypot(x - (ax + t * dx), z - (az + t * dz)) < half:
                return True
        return False


def settle(per_cell, span_x, span_z):
    """Puts the trees, bushes and weeds of {cell: {layer: [placement]}} (cell-local) on the
    terrain under each (ivy keeps its wall heights). Returns how far they moved, in metres."""
    import numpy as np
    import apocalypse_ground_rule
    heights = apocalypse_ground_rule.heights()
    spacing = span_x / heights.cells_x
    moved = []
    for (cx, cz), layers in per_cell.items():
        for layer, placements in layers.items():
            if layer not in (TREES, BUSHES, WEEDS) or not placements:
                continue
            xs = np.array([cx * span_x + p[1][0] for p in placements])
            zs = np.array([cz * span_z + p[1][2] for p in placements])
            ground = heights.at(xs, zs, span_x, spacing)
            for i, p in enumerate(placements):
                if not math.isnan(ground[i]):
                    moved.append(float(ground[i]) - p[1][1])
                    placements[i] = (p[0], (p[1][0], float(ground[i]), p[1][2])) + tuple(p[2:])
    return moved


def settle_archive():
    """settle() on the archive as it is: only the overgrowth's heights change."""
    header, layer_templates, cells = toa.read(ARCHIVE)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    per_cell = {cell: {name: placements for name, placements, _ in entries} for cell, entries in cells.items()}
    moved = settle(per_cell, span_x, span_z)
    toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, cells)
    return moved


def apply(text):
    """Writes the layers into the archive from the scene's roads; returns the scene text
    with their settings and the counts."""
    header, existing, cells = toa.read(ARCHIVE)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    ours = set(templates())
    kept = {cell: [entry for entry in entries if entry[0] not in ours] for cell, entries in cells.items()}
    counts = dict.fromkeys(ours, 0)
    counts["inside buildings (left out)"] = 0
    counts["in a roadbed (left out)"] = 0
    per_cell = {}
    scene_roads = roads(text)
    beds = RoadBeds(scene_roads)
    # The assembled buildings (the setting's building archive): ivy grows on their walls, and
    # nothing grows inside them (the roads' layout knows only the street, not the lots).
    assembled = None
    if apocalypse_footprints.SETTING_BUILDINGS.exists():
        import shapely
        assembled = apocalypse_footprints.Index(apocalypse_footprints.tiers(span_x, span_z, shapely), shapely)
    for asset, (x, y, z), yaw, scale, stretch in ivy(cells, span_x, text, scene_roads, assembled):
        cx, cz = math.floor(x / span_x), math.floor(z / span_z)
        if max(abs(cx), abs(cz)) <= header["extent"]:
            per_cell.setdefault((cx, cz), {}).setdefault(IVY, []).append(
                (asset, (x - cx * span_x, y, z - cz * span_z), yaw, scale, stretch))
            counts[IVY] += 1
    for index, (lanes, points) in enumerate(scene_roads):
        rng = random.Random(hash((round(points[0][0], 1), round(points[0][2], 1), index)) & 0xFFFFFFFF)
        for layer, placements in lay_out(lanes, points, rng).items():
            for asset, (x, y, z), yaw, scale, stretch in placements:
                cx, cz = math.floor(x / span_x), math.floor(z / span_z)
                if max(abs(cx), abs(cz)) > header["extent"]:
                    continue
                if assembled is not None and assembled.inside(x, z, y):
                    counts["inside buildings (left out)"] += 1
                    continue
                # Nothing in a roadbed: its lanes are the road kit's cars (user, 2026-12-07).
                if beds.covers(x, z):
                    counts["in a roadbed (left out)"] += 1
                    continue
                per_cell.setdefault((cx, cz), {}).setdefault(layer, []).append(
                    (asset, (x - cx * span_x, y, z - cz * span_z), yaw, scale, stretch))
                counts[layer] += 1
    settle(per_cell, span_x, span_z)
    for cell, layers in per_cell.items():
        # Ivy is written exact: a quantized yaw would lift a wide sheet's ends off its wall.
        kept.setdefault(cell, []).extend((layer, placements, layer == IVY) for layer, placements in layers.items())
    layer_templates = [(n, t) for n, t in existing if n not in ours] + list(templates().items())
    toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, kept)
    return layer_settings(text), counts


if __name__ == "__main__":
    if "--settle" in sys.argv[1:]:
        moved = sorted(abs(m) for m in settle_archive())
        if moved:
            print(f"{len(moved)} placements settled; moved median {moved[len(moved) // 2]:.2f} m, "
                  f"over 0.3 m: {sum(m > 0.3 for m in moved)}, largest {moved[-1]:.2f} m")
        sys.exit(0)
    scene_text, placed = apply(SCENE.read_text(encoding="utf-8"))
    SCENE.write_text(scene_text, encoding="utf-8", newline="\n")
    print(", ".join(f"{count} {name.lower()}" for name, count in placed.items()))
