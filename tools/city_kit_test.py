"""Kit buildings in the Manhattan city scene: a test of the facade kits on real lots
(.md/todo.md, city stage 6), before the engine-side assembler exists.

For the buildings in a box around a point (default: 1 km around the "Times Square
street" viewpoint), from Engine/Core/Assets/City/Manhattan/buildings.records:
  - fits a minimum-area rectangle to the footprint; the front is the side whose
    middle is nearest a street centreline (.local/city/streets.json);
  - maps the record's style kit to one of the existing kits (building_kit.py); kept
    as blockout boxes: institutional and industrial kits, special buildings (their
    own mesh), footprints of several parts or that fill less than MIN_FILL of their
    rectangle, and lots under MIN_SIDE;
  - assembles the building on the lot (building_kit.assemble / assemble_tower; a
    window, shop and cornice variant per building) and places every module as its
    own placement in a "Kit buildings" layer of a copy of the object archive
    (Terrain/world_kits.objects), so the layer draws them instanced (the way the
    engine-side assembler is meant to); drops the buildings' boxes there and in the
    scene's "Skyline buildings" layer.
Writes Scenes/City/manhattan_kits.scene (the city scene pointing at the copied
archive) and Buildings/CityKitTest/<module>.prefab (one per module mesh and per glass
part). The city scene and its archive are not changed. Floors come from the
record's height (so the silhouette matches the box), not MapPLUTO's floor count.
(A first version placed a whole-building prefab per (kit, bays, floors, depth):
419 prefabs of 141k module objects were still preparing after 8 minutes.)

Run: python tools/city_kit_test.py [--half 500] [--dry-run]
"""

import argparse
import hashlib
import json
import math
import re
import struct
import sys
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import LineString, MultiLineString, Polygon

sys.path.insert(0, str(Path(__file__).resolve().parent))
import building_kit                    # noqa: E402
import city_ground                     # noqa: E402
import terrain_object_archive as toa   # noqa: E402
import woodland_assets as wa           # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "Engine/Core/Assets"
CITY = ASSETS / "City/Manhattan"
RECORDS = CITY / "buildings.records"
ARCHIVE = CITY / "Terrain/world.objects"
ARCHIVE_OUT = CITY / "Terrain/world_kits.objects"
SCENE = ASSETS / "Scenes/City/manhattan_blockout.scene"
SCENE_OUT = ASSETS / "Scenes/City/manhattan_kits.scene"
TEMPLATES = ASSETS / "Buildings/CityKitTest"
STREETS = ROOT / ".local/city/streets.json"
CENTRE = (40.75854, -73.98526)     # Times Square street viewpoint (lat, lon)
LAYER = "Kit buildings"
BUILDINGS_LAYER, SKYLINE_LAYER = "Buildings", "Skyline buildings"
MIN_FILL = 0.8        # footprint area / rectangle area
MIN_SIDE = 4.0        # m
MIN_HEIGHT = 7.0      # m: lower buildings (kiosks, sheds) stay boxes
MIN_AREA = 50.0       # m2
MAX_COVERED = 0.3     # a building more than this share under taller ones is dropped
MIN_TRIM = 0.7        # trims to clear a neighbour go down to this share of the depth, then the width
OVERLAP_TOLERANCE = 0.5   # m2, or
OVERLAP_SHARE = 0.03      # of the lot (slivers along shared walls), at most
OVERLAP_CAP = 3.0         # m2
SIDE_GAP = 2.0        # m: a side is open when nothing is built this far out from it
SIDE_OPEN = 20.0      # m: ...or the ground is clear this far out (a plaza)
SIDE_STREET = 40.0    # m: ...and a street centreline is this close (plazas: Times Square)
BASE_SINK = 0.3       # build_city_blockout.BASE_SINK: record base is this far below the lowest ground

# Style kit (records) -> (kit folder, ground role or None for the kit's); None keeps the box.
KIT_FOR_STYLE = {
    "Brick tenement walk-up": ("BrickTenement", None),
    "Shopfront ground floors": ("BrickTenement", "ground.shop"),
    "Pre-war elevator apartment": ("BrickTenement", "ground.window"),
    "Post-war brick": ("BrickTenement", "ground.window"),
    "Brownstone / row house": ("Brownstone", None),
    "Cast-iron / loft": ("CastIronLoft", None),
    "Art deco tower": ("ArtDecoTower", None),   # limestone piers and strips (2026-12-08; was the loft kit)
    "Glass curtain wall": ("glass", None),
    "Institutional / religious": None,
    "Industrial / garage": None,
}
# The tower kits (a lobby, no shops; floors by tower rules). The first two: the glass offices.
TOWERS = ("GlassTowerModernist", "GlassTowerContemporary", "GlassResidential", "ArtDecoTower", "PrecastFinTower",
          "ConcreteGridTower")

# Optional hooks a setting's build sets (tools/apocalypse_ruin_rule.py); None leaves the city
# as it is. FLOORS_HOOK(record, folder, origin, e, width, depth, floors, y0) -> the floors to
# assemble, 0 to leave the building out (its box is dropped all the same).
# MODULES_HOOK(record, kit, mods, width, depth, floors) -> the module list to place (building frame).
FLOORS_HOOK = None
MODULES_HOOK = None
# The buildings the engine assembles (the city's BuildingArchive, Terrain/world.buildings,
# tools/city_building_archive.py) are left to it: their lots stay as they are (footprint kept,
# boxes untouched; they already stand in, in the archive's "Assembled buildings" layer).
# Before (2026-12-07), both drew: doubled facades, and module towers without far stand-ins.
# --with-assembled lays them out here too.
BUILDING_ARCHIVE = CITY / "Terrain/world.buildings"
STAND_IN_LAYER = "Assembled buildings"     # city_building_archive.STAND_IN_LAYER
FAR_SKYLINE_LAYER = "Far skyline"          # city_building_archive.FAR_SKYLINE_LAYER


def assembled_bins():
    """BINs of the buildings in BUILDING_ARCHIVE (empty when there is none)."""
    if "--with-assembled" in sys.argv or not BUILDING_ARCHIVE.exists():
        return set()
    import building_archive
    _, cells = building_archive.read(BUILDING_ARCHIVE)
    return {record["name"].removeprefix("Building ") for records in cells.values() for record in records
            if record.get("name", "").startswith("Building ")}


# --- engine binary asset (reader for engine_binary_asset.dumps) ---------------------

def ebin_loads(data):
    if data[:5] != b"EBIN\x01":
        raise ValueError("not an engine binary asset")
    at = 5

    def var():
        nonlocal at
        value, shift = 0, 0
        while True:
            byte = data[at]; at += 1
            value |= (byte & 127) << shift
            shift += 7
            if byte < 128:
                return value

    def string():
        nonlocal at
        n = var()
        text = data[at:at + n].decode("utf-8"); at += n
        return text
    keys = [string() for _ in range(var())]

    def value():
        nonlocal at
        tag = data[at]; at += 1
        if tag == 0: return None
        if tag == 1: return False
        if tag == 2: return True
        if tag == 3:
            v = var()
            return (v >> 1) ^ -(v & 1)
        if tag == 4:
            (v,) = struct.unpack_from("<f", data, at); at += 4
            return v
        if tag == 5:
            (v,) = struct.unpack_from("<d", data, at); at += 8
            return v
        if tag == 6: return string()
        if tag == 7: return [value() for _ in range(var())]
        if tag == 8:
            out = {}
            for _ in range(var()):
                k = keys[var()]
                out[k] = value()
            return out
        raise ValueError(f"tag {tag}")
    return value()


# --- packed scene layer placements (build_city_blockout.packed_placements) ----------

def unpack_placements(hex_text):
    data = bytes.fromhex(hex_text)
    magic, count, n_assets = struct.unpack_from("<III", data, 0)
    assert magic == 0x32504C54
    at, assets = 12, []
    for _ in range(n_assets):
        (n,) = struct.unpack_from("<I", data, at); at += 4
        assets.append(data[at:at + n].decode("utf-8")); at += n
    out = []
    for _ in range(count):
        pid, asset, *f = struct.unpack_from("<QI11f", data, at); at += struct.calcsize("<QI11f")
        out.append((assets[asset], tuple(f[0:3]), tuple(f[3:6]), f[6], f[7], tuple(f[8:11])))
    return out


def pack_placements(placements):
    assets = list(dict.fromkeys(p[0] for p in placements))
    index = {a: i for i, a in enumerate(assets)}
    out = bytearray(struct.pack("<III", 0x32504C54, len(placements), len(assets)))
    for asset in assets:
        data = asset.encode("utf-8")
        out += struct.pack("<I", len(data)) + data
    for i, (asset, position, normal, yaw, scale, stretch) in enumerate(placements):
        out += struct.pack("<QI11f", i + 1, index[asset], *position, *normal, yaw, scale, *stretch)
    return out.hex()


# --- kits ---------------------------------------------------------------------------

def load_kits():
    kits = {}
    for path in (ASSETS / "Buildings/Kits").glob("*/kit.json"):
        kits[path.parent.name] = json.loads(path.read_text(encoding="utf-8"))
    props = {p.stem: wa.asset_path(p) for p in (ASSETS / "Buildings/Props").glob("*/*.mesh")}
    return kits, props


def pick(seq, *key):
    h = int(hashlib.md5(repr(key).encode()).hexdigest()[:8], 16)
    return seq[h % len(seq)]


def module_prefab_text(mesh, material, lods=None):
    """A module (or its glass) as a prefab: one object, the mesh on the material. The glass
    is its own placement, not a child: a terrain layer drew no prefab children's glass."""
    ET = building_kit.ET
    ET.register_namespace("components", building_kit.NS)
    root = ET.Element("Prefab", {"version": "1", "type": "prefab"})
    item = ET.SubElement(root, "object", name=Path(mesh).stem, enabled="true")
    building_kit._transform(item)
    comps = ET.SubElement(item, "components")
    building_kit.mesh_element(comps, mesh, lods)   # with its distance levels (kit.json "lods")
    ET.SubElement(comps, f"{{{building_kit.NS}}}Material", {"Material.materialAsset": material})
    ET.SubElement(item, "children")
    ET.indent(root, "  ")
    return "<?xml version='1.0' encoding='utf-8'?>\n" + ET.tostring(root, encoding="unicode") + "\n"


def building_prefab_text(name, kit, mods, plain_glass):
    """A whole building as one prefab: an object per module, its glass as a child."""
    ET = building_kit.ET
    ET.register_namespace("components", building_kit.NS)
    root = ET.Element("Prefab", {"version": "1", "type": "prefab"})
    building = ET.SubElement(root, "object", name=name, enabled="true")
    building_kit._transform(building)
    ET.SubElement(building, "components")
    children = ET.SubElement(building, "children")
    glass_parts = kit.get("glassParts", {})
    glass_material = kit.get("glassMaterial", "")
    if plain_glass and glass_material:
        glass_material = wa.engine_path(TEMPLATES / f"{Path(glass_material).stem}_plain.material")
    for k, (mesh, position, yaw, scale) in enumerate(mods):
        item = building_kit._module_item(children, f"{Path(mesh).stem} {k + 1}", mesh, kit["material"],
                                         position, yaw, scale, kit.get("lods", {}).get(mesh))
        if mesh in glass_parts:
            building_kit._module_item(item.find("children"), "glass", glass_parts[mesh], glass_material)
    ET.indent(root, "  ")
    return "<?xml version='1.0' encoding='utf-8'?>\n" + ET.tostring(root, encoding="unicode") + "\n"


# Shadow proxies: a solid box inside each kit building, drawn into the shadow
# maps only (Material::shadowCasterOnly). The kit buildings are hollow shells of
# separate pieces: the sun crossed them through hairline seams (and windows) on
# both sides and lit dashed rows and dots inside their shadows (city,
# 2026-12-02). Inset behind the facade plane past any reveal or recess.
PROXY = ASSETS / "Buildings/ShadowProxy"
PROXY_INSET = 0.5          # m behind the facade plane, every side
PROXY_TOP_GAP = 0.2        # m under the top floor line (the roof slab's underside)


def write_shadow_proxy():
    """The unit box (pivot at its base centre, closed) as a shadow-only prefab."""
    mb = wa.MeshBuilder()
    building_kit.box(mb, -0.5, 0.5, 0.0, 1.0, -0.5, 0.5, (1.0, 1.0, 1.0))
    mesh = PROXY / "unit_box.mesh"
    mesh.parent.mkdir(parents=True, exist_ok=True)
    mb.write_native(mesh)
    material = wa.write_material(PROXY / "shadow_proxy.material", useVertexColors=False,
                                 shadowCasterOnly=True, doubleSided=True)
    return wa.asset_path(wa.write_prefab(PROXY / "ShadowProxy.prefab", "Shadow proxy",
                                         [{"mesh": wa.asset_path(mesh), "material": wa.engine_path(material)}]))


def proxy_box(kit, width, depth, floors, tower):
    """The proxy's centre-base point (building frame) and its size, or None for a
    lot too thin to hold one. A tower's fills its louvered crown screen too (the
    sun crossed the open roof through the slats; BuildingShadowProxyTriangles)."""
    w, d = width - 2 * PROXY_INSET, depth - 2 * PROXY_INSET
    top = kit["ground"] + (floors - 1) * kit["floor"] + (kit["crown"] if tower else 0.0) - PROXY_TOP_GAP
    if w < 0.5 or d < 0.5 or top < 1.0:
        return None
    return (width / 2, 0.0, -depth / 2), (w, top, d)


def module_prefab_name(mesh):
    path = Path(mesh)
    return f"{path.parent.parent.name}_{path.stem}" if path.parent.name == "Modules" else path.stem


def variant(kit, placements, key):
    """One option per interchangeable role (window sash, shop sign...), by key (the building)."""
    swap = {}
    for role, entries in kit.get("options", {}).items():
        swap[kit["modules"][role]] = pick([e["asset"] for e in entries], key, role)
    return [(swap.get(mesh, mesh), *rest) for mesh, *rest in placements]


# --- lots ---------------------------------------------------------------------------

def outline_polygons(record):
    polys = []
    for flat in record.get("footprint", []):
        pts = np.array(flat, dtype=np.float64).reshape(-1, 2) / 100.0
        if len(pts) >= 3:
            polys.append(shapely.make_valid(Polygon(pts)))
    return polys


def fit_lot(record, streets):
    """(origin (x, z), front direction e, width, depth) or a reason to keep the box."""
    polys = outline_polygons(record)
    if len(polys) != 1 or polys[0].geom_type != "Polygon":
        return "parts"
    poly = polys[0]
    rect = poly.minimum_rotated_rectangle
    if rect.geom_type != "Polygon" or poly.area / rect.area < MIN_FILL:
        return "irregular"
    pts = np.array(rect.exterior.coords)[:4]
    centre = pts.mean(axis=0)
    best = None
    for i in range(4):
        a, b = pts[i], pts[(i + 1) % 4]
        length = float(np.linalg.norm(b - a))
        if length < 1e-3:
            return "irregular"
        mid = (a + b) / 2
        distance = streets.distance(shapely.Point(mid))
        if best is None or distance < best[0]:
            best = (distance, a, b, length, float(np.linalg.norm(pts[(i + 2) % 4] - b)))
    _, a, b, width, depth = best
    if min(width, depth) < MIN_SIDE:
        return "small"
    # Local +x = e, local +z = (-e.z, e.x) must point out of the lot, away from its centre.
    e = (b - a) / width
    origin = a
    out = np.array([-e[1], e[0]])
    if np.dot(out, (a + b) / 2 - centre) < 0:
        e, origin = -e, b
    return origin, e, width, depth


def lot_rect(origin, e, width, depth):
    """The lot rectangle: the front from origin along e, the building behind it (away from
    the street side, -n with n = (-e.z, e.x))."""
    n = np.array([-e[1], e[0]])
    o = np.asarray(origin, dtype=np.float64)
    return Polygon([o, o + e * width, o + e * width - n * depth, o - n * depth])


def open_side(origin, e, width, depth, side, streets, footprints, built):
    """Whether a lot's side faces open ground and a street (a corner lot): nothing built
    within SIDE_GAP (and 3 SIDE_GAP) of it, a street centreline within SIDE_STREET."""
    n = np.array([-e[1], e[0]])
    o = np.asarray(origin, dtype=np.float64)
    out = -e if side == "left" else e
    base = o if side == "left" else o + e * width
    mid = base - n * depth / 2

    def clear(distance):
        point = shapely.Point(mid + out * distance)
        return not any(built[i].contains(point) for i in footprints.query(point))
    if not (clear(SIDE_GAP) and clear(SIDE_GAP * 3)):
        return False
    # A street crossing the way out of this side (around the corner; the front's street
    # runs alongside the ray and does not count), or open ground well out (a plaza).
    return LineString([mid, mid + out * SIDE_STREET]).intersects(streets) or clear(SIDE_OPEN)


def window_side(kit, mods, width, depth, floors, side):
    """Replaces a side's blind party wall (building_kit.assemble) with window bays."""
    W, G, F = kit["bay"], kit["ground"], kit["floor"]
    blind, win = kit["modules"]["floor.blind"], kit["modules"]["floor.window"]
    yaw = -math.pi / 2 if side == "left" else math.pi / 2
    x0 = 0.0 if side == "left" else width
    out = [m for m in mods if not (m[0] == blind and abs(m[2] - yaw) < 1e-6)]
    bays = max(1, round(depth / W))
    sx = depth / (bays * W)
    for b in range(bays):
        # Left side: +x of the module runs to +z (from the back); right side: to -z (from the front).
        z = -depth + b * W * sx if side == "left" else -b * W * sx
        for f in range(floors):
            y = 0.0 if f == 0 else G + (f - 1) * F
            out.append((win, (x0, y, z), yaw, (sx, G / F if f == 0 else 1.0, 1.0)))
    return out


def load_streets(box):
    """Every street's centreline near the box (.local/city/streets.json, city_streets.py:
    the city frame, x, y, z points)."""
    lines = []
    for street in json.loads(STREETS.read_text(encoding="utf-8")):
        pts = np.array(street["points"], dtype=np.float64)
        if len(pts) < 2:
            continue
        line = LineString(pts[:, [0, 2]])
        if line.intersects(box):
            lines.append(line)
    return MultiLineString(lines)


# --- main ---------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--half", type=float, default=500.0, help="half the box's side, m (default 500)")
    parser.add_argument("--dry-run", action="store_true", help="print the counts, write nothing")
    parser.add_argument("--whole-prefabs", action="store_true",
                        help="a prefab per building (its modules as child objects) placed once, instead of "
                             "every module placed on its own (profiling the prefab path)")
    parser.add_argument("--with-assembled", action="store_true",
                        help="also lay out the buildings the engine assembles (BUILDING_ARCHIVE)")
    parser.add_argument("--plain-glass", action="store_true",
                        help="glass on copies of the glass materials without the interior shader (A/B)")
    args = parser.parse_args()

    cx, cz = (float(v) for v in city_ground.local(CENTRE[1], CENTRE[0]))
    box = shapely.box(cx - args.half, cz - args.half, cx + args.half, cz + args.half)
    pad = shapely.box(cx - args.half - 200, cz - args.half - 200, cx + args.half + 200, cz + args.half + 200)
    streets = load_streets(pad)
    records = ebin_loads(RECORDS.read_bytes())["buildings"]
    kits, props = load_kits()
    all_lods = {mesh: chain for kit in kits.values() for mesh, chain in kit.get("lods", {}).items()}

    stats, kit_counts = {}, {}
    module_kits, placements, buildings, removed, whole = {}, [], [], set(), []
    proxies = []   # (position, yaw, size) per kit building (write_shadow_proxy)   # removed: box centres (cm) of replaced buildings

    def count(key):
        stats[key] = stats.get(key, 0) + 1

    def drop_boxes(record):
        boxes = record["boxes"]
        for i in range(0, len(boxes), 2):
            removed.add((boxes[i], boxes[i + 1]))

    # 1. Lots: which buildings become kit buildings, on which rectangle.
    candidates, kept = [], []     # kept: footprints of buildings that stay (boxes, special meshes)
    engine_bins = assembled_bins()
    for record in records:
        polys = outline_polygons(record)
        if not polys:
            continue
        footprint = shapely.unary_union(polys)
        if not box.contains(footprint.centroid):
            continue
        count("in box")
        mapping = KIT_FOR_STYLE.get(record.get("styleKit", ""))
        if "object" in record or "boxes" not in record:
            count("kept: special mesh"); kept.append(footprint)
            continue
        if mapping is None:
            count("kept: institutional/industrial"); kept.append(footprint)
            continue
        height = float(record["roof"]) - float(record["base"]) - BASE_SINK
        if height < MIN_HEIGHT or footprint.area < MIN_AREA:
            count("kept: small (kiosk, shed)"); kept.append(footprint)
            continue
        lot = fit_lot(record, streets)
        if isinstance(lot, str):
            count(f"kept: {lot}"); kept.append(footprint)
            continue
        candidates.append((record, lot, height, mapping))

    # 2. Overlaps (the footprint data overlaps in places, and a rectangle can
    # reach past an irregular footprint): tallest first; a building mostly
    # under a taller one is dropped (box and all: its footprint is usually
    # stale), smaller overlaps trim its depth, then its width.
    candidates.sort(key=lambda c: -c[2])
    placed = list(kept)
    resolved = []
    for record, (origin, e, width, depth), height, mapping in candidates:
        rect = lot_rect(origin, e, width, depth)
        others = [placed[i] for i in np.nonzero(shapely.intersects(np.array(placed, dtype=object), rect))[0]]             if placed else []

        def overlap(r):
            return sum(r.intersection(o).area for o in others)
        tolerance = min(OVERLAP_CAP, max(OVERLAP_TOLERANCE, OVERLAP_SHARE * rect.area))
        if overlap(rect) > MAX_COVERED * rect.area:
            count("dropped: under a taller building"); drop_boxes(record)
            continue
        fitted = None
        for k in np.arange(1.0, MIN_TRIM - 1e-6, -0.05):          # depth from the back
            if overlap(lot_rect(origin, e, width, depth * k)) <= tolerance:
                fitted = (origin, width, depth * k); break
        if fitted is None:
            d = depth * MIN_TRIM
            for k in np.arange(0.95, MIN_TRIM - 1e-6, -0.05):     # then the width, about the front's middle
                o = origin + e * width * (1 - k) / 2
                if overlap(lot_rect(o, e, width * k, d)) <= tolerance:
                    fitted = (o, width * k, d); break
        if fitted is None:
            count("kept: overlaps a neighbour"); placed.append(rect)
            continue
        if fitted[1] < width - 1e-6 or fitted[2] < depth - 1e-6:
            count("trimmed to clear a neighbour")
        o, w, d = fitted
        placed.append(lot_rect(o, e, w, d))
        resolved.append((record, o, e, w, d, height, mapping))
    footprints = shapely.STRtree(placed)
    all_built = placed

    # 3. Assembly.
    for record, origin, e, width, depth, height, mapping in resolved:
        folder, ground_role = mapping
        tower = folder == "glass" or folder in TOWERS
        if folder == "glass":
            land = record.get("landUse", "")
            folder = "GlassResidential" if land in ("2", "3", "4") else pick(TOWERS[:2], record["bin"])
        kit = kits[folder]
        G, F, C = kit["ground"], kit["floor"], kit["crown"]
        floors = max(2, int(round((height - G - (C if tower else C * 0.6)) / F)) + 1)
        if FLOORS_HOOK:
            floors = FLOORS_HOOK(record, folder, origin, e, width, depth, floors,
                                 float(record["base"]) + BASE_SINK)
            if floors <= 0:
                count("left out by the floors hook"); drop_boxes(record)
                continue
        # After the hooks (a setting's ruin state and storey heights are chosen on this lot as
        # before), nothing laid.
        if str(record["bin"]) in engine_bins:
            if MODULES_HOOK:
                MODULES_HOOK(record, kit, [], width, depth, floors)
            count("left to the engine (assembled)")
            continue
        if tower:
            mods = building_kit.assemble_tower(kit, props, width, depth, floors)
        else:
            mods = building_kit.assemble(kit, props, width, depth, floors, seed=record["bin"],
                                         ground=ground_role)
            # Corner lots: a side with nothing built against it and a street beside it
            # gets windows instead of the blind party wall.
            for side in ("left", "right"):
                if open_side(origin, e, width, depth, side, streets, footprints, all_built):
                    mods = window_side(kit, mods, width, depth, floors, side)
                    count(f"windowed {side} side (corner lot)")
        mods = variant(kit, mods, record["bin"])
        if MODULES_HOOK:
            mods = MODULES_HOOK(record, kit, mods, width, depth, floors)
        whole.append((record["bin"], kit, mods))
        # Building frame -> city frame: +x to e, +z to (-e.z, e.x), origin at the front's left end.
        yaw_b = math.atan2(-e[1], e[0])
        c, s_ = math.cos(yaw_b), math.sin(yaw_b)
        y0 = float(record["base"]) + BASE_SINK
        for mesh, (px, py, pz), yaw_m, scale in mods:
            x = origin[0] + px * c + pz * s_
            z = origin[1] - px * s_ + pz * c
            where = ((float(x), y0 + py, float(z)), math.degrees(yaw_b + yaw_m), tuple(scale))
            module_kits.setdefault(mesh, kit["material"])
            placements.append((mesh, *where))
            glass = kit.get("glassParts", {}).get(mesh)
            if glass:
                module_kits.setdefault(glass, kit["glassMaterial"])
                placements.append((glass, *where))
        box = proxy_box(kit, width, depth, floors, tower)
        if box:
            (px, py, pz), size = box
            x = origin[0] + px * c + pz * s_
            z = origin[1] - px * s_ + pz * c
            proxies.append(((float(x), y0 + py, float(z)), math.degrees(yaw_b), tuple(float(v) for v in size)))
        buildings.append({"bin": record["bin"], "kit": folder, "origin": [float(origin[0]), y0, float(origin[1])],
                          "yaw": math.degrees(yaw_b), "width": width, "depth": depth, "floors": floors})
        drop_boxes(record)
        kit_counts[folder] = kit_counts.get(folder, 0) + 1
    stats["kit buildings"] = len(buildings)
    stats["module placements"] = len(placements)
    stats["module prefabs"] = len(module_kits)
    stats["shadow proxies"] = len(proxies)
    print(json.dumps({"stats": stats, "kits": kit_counts}, indent=2))
    if args.dry_run:
        return

    # Module prefabs.
    TEMPLATES.mkdir(parents=True, exist_ok=True)
    for old in [*TEMPLATES.glob("*.prefab"), *TEMPLATES.glob("*.material")]:
        old.unlink()
    prefab_of = {}
    if args.plain_glass:
        for mesh, material in list(module_kits.items()):
            if "glass_" not in material:
                continue
            source = ROOT / material
            data = json.loads(source.read_text(encoding="utf-8"))
            data = {k: v for k, v in data.items() if k != "shader" and not k.startswith("interior")}
            plain = TEMPLATES / f"{source.stem}_plain.material"
            plain.write_text(json.dumps(data, indent=4) + "\n", encoding="utf-8", newline="\n")
            module_kits[mesh] = wa.engine_path(plain)
    for mesh, material in module_kits.items():
        path = TEMPLATES / f"{module_prefab_name(mesh)}.prefab"
        path.write_text(module_prefab_text(mesh, material, all_lods.get(mesh)), encoding="utf-8", newline="\n")
        prefab_of[mesh] = wa.asset_path(path)
    placements = [(prefab_of[mesh], *rest) for mesh, *rest in placements]
    proxy_prefab = write_shadow_proxy()
    placements += [(proxy_prefab, *proxy) for proxy in proxies]
    if args.whole_prefabs:
        folder = TEMPLATES / "Buildings"
        folder.mkdir(exist_ok=True)
        for old in folder.glob("*.prefab"):
            old.unlink()
        placements = []
        for (bin_, kit, mods), b in zip(whole, buildings):
            path = folder / f"{bin_}.prefab"
            path.write_text(building_prefab_text(bin_, kit, mods, args.plain_glass), encoding="utf-8", newline="\n")
            x, y, z = b["origin"]
            placements.append((wa.asset_path(path), (x, y, z), b["yaw"], (1.0, 1.0, 1.0)))

    def replaced(x, z):
        return (int(round(x * 100)), int(round(z * 100))) in removed or any(
            (int(round(x * 100)) + dx, int(round(z * 100)) + dz) in removed
            for dx in (-2, -1, 0, 1, 2) for dz in (-2, -1, 0, 1, 2))

    # Archive copy: boxes out of the drawn layer, kit layer in. With a stand-in layer (drawn by
    # the far blocks only, city_building_archive.py) the replaced boxes move there, so the kit
    # buildings have a far form instead of appearing with their cells; else they go.
    header, layer_templates, cells = toa.read(ARCHIVE)
    span = header["cells_x"] * header["cell_width"]
    stand_in = any(n == STAND_IN_LAYER for n, _ in layer_templates)
    dropped = 0

    def add_stand_ins(layers, items):
        entry = next((l for l in layers if l[0] == STAND_IN_LAYER), None)
        if entry is None:
            entry = (STAND_IN_LAYER, [], True)
            layers.append(entry)
        entry[1].extend(items)
    for (gx, gz), layers in cells.items():
        for i, (name, items, exact) in enumerate(list(layers)):
            if name != BUILDINGS_LAYER:
                continue
            keep = [p for p in items if not replaced(gx * span + p[1][0], gz * span + p[1][2])]
            out = [p for p in items if replaced(gx * span + p[1][0], gz * span + p[1][2])]
            dropped += len(out)
            layers[i] = (name, keep, exact)
            if stand_in and out:
                add_stand_ins(layers, out)
    kit_template = dict(next(t for n, t in layer_templates if n == BUILDINGS_LAYER))
    kit_template["layerName"] = LAYER
    kit_template["shadowDistance"] = 1000.0
    # The modules' distance levels (building_kit.LOD_DISTANCES): thin trims go first.
    kit_template["lod1Distance"], kit_template["lod2Distance"] = building_kit.LOD_DISTANCES
    # Not in the far blocks: they drew the modules' last level beyond the loaded
    # cells as see-through brick and floating railings. Far kit buildings belong
    # to city stage 5 (merged shells per block).
    kit_template["farObjects"] = False
    layer_templates.append((LAYER, kit_template))
    for asset, (x, y, z), yaw, stretch in placements:
        gx, gz = math.floor(x / span), math.floor(z / span)
        layers = cells.setdefault((gx, gz), [])
        entry = next((l for l in layers if l[0] == LAYER), None)
        if entry is None:
            entry = (LAYER, [], True)
            layers.append(entry)
        entry[1].append((asset, (x - gx * span, y, z - gz * span), yaw, 1.0, stretch))

    # Scene copy: the archive copy, skyline boxes out.
    text = SCENE.read_text(encoding="utf-8")
    text = text.replace('objectArchive="Assets/City/Manhattan/Terrain/world.objects"',
                        'objectArchive="Assets/City/Manhattan/Terrain/world_kits.objects"')
    at = text.index('TerrainObjectLayer.layerName="Skyline buildings"')
    match = re.compile(r'placementsPacked="([0-9a-f]+)"').search(text, at)
    sky = unpack_placements(match.group(1))
    sky_keep = [p for p in sky if not replaced(p[1][0], p[1][2])]
    text = text[:match.start(1)] + pack_placements(sky_keep) + text[match.end(1):]
    # Replaced skyline boxes stand in like the assembled towers' (city_building_archive.py):
    # the archive's stand-ins near, the scene's far skyline past its minimum distance.
    sky_out = [p for p in sky if replaced(p[1][0], p[1][2])]
    far = text.find(f'TerrainObjectLayer.layerName="{FAR_SKYLINE_LAYER}"')
    if stand_in and far >= 0 and sky_out:
        snapped = []
        for asset, (x, y, z), normal, yaw, scale, stretch in sky_out:
            yaw, y = (round(yaw / 360.0 * 256) % 256) * 360.0 / 256, round(y * 16) / 16
            snapped.append((asset, (x, y, z), normal, yaw, scale, stretch))
        far_match = re.compile(r'placementsPacked="([0-9a-f]+)"').search(text, far)
        far_items = unpack_placements(far_match.group(1)) + snapped
        text = text[:far_match.start(1)] + pack_placements(far_items) + text[far_match.end(1):]
        for asset, (x, y, z), normal, yaw, scale, stretch in snapped:
            gx, gz = math.floor(x / span), math.floor(z / span)
            add_stand_ins(cells.setdefault((gx, gz), []),
                          [(asset, (x - gx * span, y, z - gz * span), yaw, 1.0,
                            tuple(c * scale for c in stretch))])
    size = toa.write(ARCHIVE_OUT, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                     header["cell_depth"], layer_templates, cells)
    SCENE_OUT.write_text(text, encoding="utf-8", newline="")
    # For captures: each building's kit, front-left corner, front direction (yaw) and size.
    (ROOT / ".local/city/kit_test_buildings.json").write_text(json.dumps(buildings), encoding="utf-8")
    print(json.dumps({"boxes replaced": dropped, "skyline boxes replaced": len(sky) - len(sky_keep),
                      "replaced boxes": "stand in (far blocks, far skyline)" if stand_in else "dropped",
                      "archive_mib": round(size / 2**20, 2), "scene": str(SCENE_OUT.relative_to(ROOT)),
                      "module prefabs": str(TEMPLATES.relative_to(ROOT))}, indent=2))


if __name__ == "__main__":
    main()
