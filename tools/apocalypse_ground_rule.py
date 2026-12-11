"""How the setting's assembled buildings meet the ground (.md/apocalypse_notes.md "Buildings on
the ground", .md/buildings_notes.md "Seated buildings").

Seated (user, 2026-12-11: no concrete foundations; the default, ground_settings): each building
sinks to the lowest ground along its outline and stands without a base course
(BuildingAssembly.baseCourse off). The terrain is cut along its outline at the terrain's own height
(stampGround, groundFollow, a GROUND_BAND strip) and dug out SEAT under the ground floor inside it
(groundDepth), so the ground meets the walls as it lies and rises against the uphill ones. Entrance
steps where the street in front still lies lower. Leaning and toppled buildings
(apocalypse_ruin_rule.tilt_buildings) keep the raised rule below: their lifted backs stand on the
base course.

Raised (the rule before, ground_settings(..., seated=False)): the ground inside a Manhattan footprint rises above the building's base (its record's y: the
lowest ground along its outline) by 1.2 m in the median, 5.5 m at the 99th percentile
(2026-12-05), so the terrain covered the ground floors. The terrain is left as authored; each
building is raised instead: its record's y goes up to the highest ground inside its footprint,
plus CLEARANCE. It stands on a concrete base course (kit.json "plinth":
BuildingKitDefinition::Plinth, a unit box on PLINTH_MATERIAL laid under the outside walls)
reaching the kit's plinth depth below the ground floor, or further (BuildingAssembly.foundation)
down to the lowest ground along its walls and OUTSIDE metres out from them, so no building
stands in the air (at the waterfront the base is a retaining wall, up to some 27 m).
An entrance standing above the street gets concrete steps down to it
(BuildingAssembly.entranceDrop: the ground floor over the lowest ground just out from the
front), under and on from the entrance module's own steps (kit.json plinth "stoop"); where
that is more than MAX_STEPS the door opens over the base, without steps. Within MAX_STEPS the
building also gets a ground pad (BuildingAssembly.stampGround): the terrain is cut flush along its
outline at the street's level and ramps back to the old ground (.md/buildings_notes.md "Ground pads").

apocalypse_ruin_rule.building_archive() calls ground_settings() for each record when it writes
the archive (from the city's, so a rerun gives the same), and
apocalypse_kit_tenement.write_kit_json() adds PLINTH to the kits. Standalone, this writes the
plinth mesh and material, adds the plinth to the setting's kit.json files and updates the
archive in place (a building already settled stays where it is), and moves what stands on a
building that moved with it in the setting's object archive (settle_objects: roof items onto
its roof, ruin pieces and ivy by its move, the stand-in boxes to its roof):
  python tools/apocalypse_ground_rule.py
Then lay the alleys again (wire heights follow the buildings' tops):
  python tools/apocalypse_alleys.py
and rebake the far meshes (tools/build_apocalypse_city.py prints the BuildingFarMeshBake command).
"""

import json
import math
import struct
import sys
from functools import lru_cache
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TERRAIN = ASSETS / "Apocalypse" / "Terrain" / "Manhattan"
ARCHIVE = TERRAIN / "world.buildings"
HEIGHTS = TERRAIN / "world.heights"
KITS = ASSETS / "Apocalypse" / "Kits"

SEAT = 0.3             # m: a seated building's ground dug out under its ground floor (groundDepth)
GROUND_BAND = 0.25     # m: a seated building's stitch strip (groundBand; the ground keeps its height)
LINE_STEP = 4.0        # m: at most between a ground line's points along a wall (and at every corner)
LINE_FROM = 0.4        # m: a building gets a ground line only where the ground rises this far over its
                       # ground floor somewhere along its walls (BuildingAssembly.groundBlind is 0.8)
CLEARANCE = 0.02       # m: the ground floor's slab over the highest ground inside, once raised
SAMPLE = 2.0           # m between ground samples inside a footprint
BURIED = 0.3           # m: the base course's foot below the lowest ground along the outline

PLINTH_MESH = KITS / "Modules" / "plinth_box.mesh"
PLINTH_MATERIAL = KITS / "Materials" / "plinth_concrete.material"
PLINTH = {"mesh": "Assets/Apocalypse/Kits/Modules/plinth_box.mesh",
          "material": "Assets/Apocalypse/Kits/Materials/plinth_concrete.material",
          "height": 0.05, "depth": 1.5, "proud": 0.06}


# --- the ground ---------------------------------------------------------------------------

class Heights:
    """The setting's height archive (TerrainHeightArchive v3, every cell at full resolution)."""

    def __init__(self, path=HEIGHTS):
        self.data = Path(path).read_bytes()
        head = "<QIQiiif"
        _, version, _, self.extent, self.cells_x, self.cells_y, self.scale = struct.unpack_from(head, self.data, 0)
        if version != 3:
            raise ValueError(f"{path}: height archive version {version}, expected 3")
        self.first = struct.calcsize(head) + 8
        self.points = (self.cells_x + 1) * (self.cells_y + 1)
        self.cell_bytes = self.points * 2 + (self.points + 3) // 4
        self.cache = {}

    def cell(self, cx, cz):
        key = (cx, cz)
        if key not in self.cache:
            if max(abs(cx), abs(cz)) > self.extent:
                self.cache[key] = None
            else:
                i = (cz + self.extent) * (2 * self.extent + 1) + (cx + self.extent)
                grid = np.frombuffer(self.data, "<i2", self.points, self.first + i * self.cell_bytes)
                self.cache[key] = grid.reshape(self.cells_y + 1, self.cells_x + 1).astype(np.float32) / self.scale
        return self.cache[key]

    def at(self, x, z, span, spacing):
        """Bilinear heights at city points (arrays), as the engine samples the seed."""
        x, z = np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)
        out = np.full(x.shape, np.nan)
        cx, cz = np.floor(x / span).astype(int), np.floor(z / span).astype(int)
        for key in set(zip(cx.tolist(), cz.tolist())):
            grid = self.cell(*key)
            if grid is None:
                continue
            mask = (cx == key[0]) & (cz == key[1])
            u = (x[mask] - key[0] * span) / spacing
            v = (z[mask] - key[1] * span) / spacing
            i = np.clip(np.floor(u).astype(int), 0, self.cells_x - 1)
            j = np.clip(np.floor(v).astype(int), 0, self.cells_y - 1)
            fu, fv = u - i, v - j
            out[mask] = (grid[j, i] * (1 - fu) * (1 - fv) + grid[j, i + 1] * fu * (1 - fv) +
                         grid[j + 1, i] * (1 - fu) * fv + grid[j + 1, i + 1] * fu * fv)
        return out


@lru_cache(maxsize=1)
def heights():
    return Heights()


TIGHT_GAIN = 0.5      # m: a flatter ground bay must stand out this much less to replace the kit's
FRONT_SEARCH = 9.0    # m: a roadbed is looked for this far out from the front (the longest steps: 7.8 m)
SIDE_SEARCH = 4.0     # m: and this far out from the other walls (a stoop: 3.2 m)
FRONT_STEP = 0.25     # m: in steps of this
MAX_STEPS = 3.0   # m: entrance steps reach at most this far down (waterfront drops run to 27 m)
OUTSIDE = 1.0     # m: the base course reaches the lowest ground this far out from the walls too


def front_drop(record, cell, header, floor):
    """How far the ground just out from the building's front (its outline's first edge, 1 m out)
    lies below `floor` at its lowest (m)."""
    span_x = header["cells_x"] * header["cell_width"]
    ring = ground_outline(record["building"])
    (ax, az), (bx, bz) = ring[0], ring[1]
    length = math.hypot(bx - ax, bz - az)
    if length < 0.5:
        return 0.0
    dx, dz = (bx - ax) / length, (bz - az) / length
    nx, nz = -dz, dx                                   # out of the front (BuildingAssembler: edge.n)
    ox, oz = cell[0] * span_x + record["position"][0], cell[1] * span_x + record["position"][2]
    yaw = float(record.get("yaw", 0.0))
    c, s = math.cos(yaw), math.sin(yaw)
    along = np.arange(0.5, length, 1.0)
    lx, lz = ax + dx * along + nx * 1.0, az + dz * along + nz * 1.0
    ground = heights().at(ox + c * lx + s * lz, oz - s * lx + c * lz, span_x, header["cell_width"])
    ground = ground[~np.isnan(ground)]
    return max(0.0, floor - float(ground.min())) if ground.size else 0.0


def lowest_around(record, cell, header, outside=OUTSIDE, step=1.0):
    """The lowest ground along the building's outline and along a ring `outside` m out from it
    (0: the outline alone; m, the archive's frame; None: no ground)."""
    import shapely
    span_x = header["cells_x"] * header["cell_width"]
    ox, oz = cell[0] * span_x + record["position"][0], cell[1] * span_x + record["position"][2]
    yaw = float(record.get("yaw", 0.0))
    c, s = math.cos(yaw), math.sin(yaw)
    polygon = shapely.Polygon([(ox + c * x + s * z, oz - s * x + c * z) for x, z in ground_outline(record["building"])])
    if not polygon.is_valid:
        polygon = polygon.buffer(0)
    if polygon.is_empty:
        return None
    xs, zs = [], []
    rings = [polygon.exterior] + ([polygon.buffer(outside, join_style=2).exterior] if outside > 0 else [])
    for ring in rings:
        for d in np.arange(0.0, ring.length, step):
            p = ring.interpolate(d)
            xs.append(p.x)
            zs.append(p.y)
    ground = heights().at(np.array(xs), np.array(zs), span_x, header["cell_width"])
    ground = ground[~np.isnan(ground)]
    return float(ground.min()) if ground.size else None


def ground_outline(building):
    """The lowest tier's outline (building frame), as BuildingAssembly::GroundFootprint takes it."""
    tiers = [t for t in building.get("tiers") or [] if len(t.get("outline") or []) >= 6]
    if tiers:
        flat = min(tiers, key=lambda t: t.get("from", 0))["outline"]
        return [(flat[k], flat[k + 1]) for k in range(0, len(flat) - 1, 2)]
    w, d = float(building.get("width", 7.6)), float(building.get("depth", 22.0))
    return [(0.0, 0.0), (w, 0.0), (w, -d), (0.0, -d)]


def rise(record, cell, header):
    """How far the ground inside the building's footprint rises over its base (m; None: no ground)."""
    import shapely
    span_x = header["cells_x"] * header["cell_width"]
    spacing = header["cell_width"]
    ox, oz = cell[0] * span_x + record["position"][0], cell[1] * span_x + record["position"][2]
    yaw = float(record.get("yaw", 0.0))
    c, s = math.cos(yaw), math.sin(yaw)
    ring = [(ox + c * x + s * z, oz - s * x + c * z) for x, z in ground_outline(record["building"])]
    polygon = shapely.Polygon(ring)
    if not polygon.is_valid:
        polygon = polygon.buffer(0)
    if polygon.is_empty:
        return None
    # A grid inside, and the outline pulled 0.3 m in (the wall's inside: where the floor starts).
    minx, minz, maxx, maxz = polygon.bounds
    gx, gz = np.meshgrid(np.arange(minx + SAMPLE / 2, maxx, SAMPLE), np.arange(minz + SAMPLE / 2, maxz, SAMPLE))
    gx, gz = gx.ravel(), gz.ravel()
    inside = shapely.contains_xy(polygon, gx, gz)
    xs, zs = list(gx[inside]), list(gz[inside])
    inner = polygon.buffer(-0.3)
    if not inner.is_empty:
        boundary = inner.boundary
        for d in np.arange(0.0, boundary.length, 1.0):
            p = boundary.interpolate(d)
            xs.append(p.x)
            zs.append(p.y)
    if not xs:
        p = polygon.representative_point()
        xs, zs = [p.x], [p.y]
    ground = heights().at(np.array(xs), np.array(zs), span_x, spacing)
    ground = ground[~np.isnan(ground)]
    return float(ground.max() - record["position"][1]) if ground.size else None


SEATED_KEYS = ("baseCourse", "groundFollow", "groundBand", "groundDepth", "groundLine")


def ground_line(building, to_world, ground_at, floor):
    """BuildingAssembly.groundLine: the ground along the ground-floor outline over the ground
    floor, as flat x, z, height triples in the building frame (every corner and at most
    LINE_STEP m apart along each wall); None where it nowhere rises LINE_FROM over the floor.
    to_world maps building-frame (x, z) arrays to city (x, z); ground_at gives the heights there."""
    ring = ground_outline(building)
    xs, zs = [], []
    for k, (ax, az) in enumerate(ring):
        bx, bz = ring[(k + 1) % len(ring)]
        n = max(1, math.ceil(math.hypot(bx - ax, bz - az) / LINE_STEP))
        for i in range(n):
            xs.append(ax + (bx - ax) * i / n)
            zs.append(az + (bz - az) * i / n)
    xs, zs = np.array(xs), np.array(zs)
    wx, wz = to_world(xs, zs)
    heights_over = np.asarray(ground_at(wx, wz), dtype=np.float64) - floor
    if not np.any(heights_over >= LINE_FROM):
        return None
    heights_over = np.nan_to_num(heights_over, nan=0.0)
    out = []
    for x, z, h in zip(xs, zs, heights_over):
        out += [round(float(x), 2), round(float(z), 2), round(float(h), 2)]
    return out


def ground_settings(record, cell, header, seated=True):
    """A record on the ground (a new dict). Seated: sunk to the lowest ground along its outline,
    no base course, the terrain cut to the outline at its own height and dug out SEAT under the
    floor. seated False: raised onto the highest ground inside its footprint, its foundation
    reaching the ground where the kit's plinth would not (a raised record stays put on a rerun).
    Either way the same on a rerun."""
    building = {k: v for k, v in record["building"].items() if k != "groundCut" and k not in SEATED_KEYS}
    record = dict(record, building=building)
    if int(building.get("ruin", 0)) >= 3:
        return record
    if seated:
        low = lowest_around(record, cell, header, outside=0.0, step=0.5)
        position = list(record["position"])
        if low is not None:
            position[1] = round(low, 3)
        record = dict(record, position=position, building=building)
        building.pop("foundation", None)
        building.pop("groundDrop", None)
        building["baseCourse"] = False
        building["stampGround"] = True
        building["groundFollow"] = True
        building["groundBand"] = GROUND_BAND
        building["groundDepth"] = SEAT
        span_x = header["cells_x"] * header["cell_width"]
        ox, oz = cell[0] * span_x + position[0], cell[1] * span_x + position[2]
        c, s = math.cos(float(record.get("yaw", 0.0))), math.sin(float(record.get("yaw", 0.0)))
        line = ground_line(building, lambda x, z: (ox + c * x + s * z, oz - s * x + c * z),
                           lambda x, z: heights().at(x, z, span_x, header["cell_width"]), position[1])
        if line:
            building["groundLine"] = line
        drop = round(front_drop(record, cell, header, position[1]), 2)
        if 0.05 < drop <= MAX_STEPS:
            building["entranceDrop"] = drop
        else:
            building.pop("entranceDrop", None)
        room = front_room(record, cell, header)
        if room is not None:
            building["frontRoom"] = room
        else:
            building.pop("frontRoom", None)
        return record
    up = rise(record, cell, header)
    position = list(record["position"])
    if up is not None and up > -CLEARANCE / 2:
        position[1] = round(position[1] + up + CLEARANCE, 3)
    record = dict(record, position=position, building=building)
    # The base course reaches the lowest ground along the walls and just out from them (where
    # the ground falls away from a wall, at the waterfront, it stands as a retaining wall).
    low = lowest_around(record, cell, header)
    foundation = round(position[1] - low + BURIED, 2) if low is not None else 0.0
    if foundation > PLINTH["depth"]:
        building["foundation"] = foundation
    else:
        building.pop("foundation", None)
    # Entrance steps where a flight reaches the street; deeper, the door opens over the base.
    drop = round(front_drop(record, cell, header, position[1]), 2)
    if 0.05 < drop <= MAX_STEPS:
        building["entranceDrop"] = drop
    else:
        building.pop("entranceDrop", None)
    # Room in front, to the roadbed (user, 2026-12-11: stoops and areaway railings stood in the
    # road among the parked cars where a lot fronts the roadbed): the assembler lays flush
    # ground bays and turns or leaves out the entrance steps where they would not fit.
    room = front_room(record, cell, header)
    if room is not None:
        building["frontRoom"] = room
    else:
        building.pop("frontRoom", None)
    # The ground cut to the outline and laid as a level pad at the street in front (user,
    # 2026-12-08: entrance steps floated over the terrain): the steps land on it, the base
    # course covers the wall down to it, the terrain ramps to it over groundBand. Deeper than
    # a flight of steps (the waterfront's retaining walls, to 27 m) the ground is left as it is:
    # a pad that far down would dig a pit round the building.
    building.pop("groundDrop", None)
    if drop <= MAX_STEPS:
        building["stampGround"] = True
    else:
        building.pop("stampGround", None)
    return record


# --- the plinth ---------------------------------------------------------------------------

def write_plinth():
    """The unit box (x 0..1, y 0..1, z -1..0) and its concrete (triplanar: the box is stretched)."""
    import woodland_assets as wa
    builder = wa.MeshBuilder()
    for axis in range(3):
        for side in (0, 1):
            normal = [0.0, 0.0, 0.0]
            normal[axis] = 1.0 if side else -1.0
            u_axis, v_axis = [a for a in range(3) if a != axis]
            corners = []
            for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
                p = [0.0, 0.0, 0.0]
                p[axis], p[u_axis], p[v_axis] = float(side), float(u), float(v)
                p[2] -= 1.0          # z -1..0
                corners.append((p, (u, v)))
            # Counter-clockwise seen from outside.
            a, b, c = (np.array(corners[k][0]) for k in range(3))
            if np.dot(np.cross(b - a, c - a), normal) < 0:
                corners.reverse()
            ids = [builder.vertex(p, normal, uv) for p, uv in corners]
            builder.quad(*ids)
    PLINTH_MESH.parent.mkdir(parents=True, exist_ok=True)
    builder.write_native(PLINTH_MESH)
    material = {
        "version": 1, "baseColor": [0.62, 0.6, 0.56], "specularModel": "MetallicRoughness",
        "metallic": 0, "roughness": 1.0, "castsShadows": True, "doubleSided": False, "normalScale": 1,
        "useVertexColors": False,
        "baseColorTexture": "Assets/Textures/Buildings/PBR/Concrete031/Concrete031_Color.ktx2",
        "normalTexture": "Assets/Textures/Buildings/PBR/Concrete031/Concrete031_Normal.ktx2",
        "metallicRoughnessTexture": "Assets/Textures/Buildings/PBR/Concrete031/Concrete031_ORM.ktx2",
        "occlusionTexture": "Assets/Textures/Buildings/PBR/Concrete031/Concrete031_ORM.ktx2",
        "triplanarScale": 1.2, "weathering": 1.8}
    PLINTH_MATERIAL.write_text(json.dumps(material, indent=4) + "\n", encoding="utf-8", newline="\n")


def plinth_for(kit):
    """PLINTH with the kit's stoop: the span along the bay and the reach out of its entrance
    module's own steps (the trim part's points below 0.25 m in front of the facade)."""
    import woodland_assets as wa
    plinth = dict(PLINTH)
    module = (kit.get("modules") or {}).get("ground.entrance")
    trim = (kit.get("trimParts") or {}).get(module) if module else None
    if trim and (ASSETS / trim.removeprefix("Assets/")).exists():
        data = wa.read_native_mesh(ASSETS / trim.removeprefix("Assets/"))
        points = np.asarray(data[0] if isinstance(data, tuple) else data["positions"])[:, :3]
        steps = points[(points[:, 2] > 0.05) & (points[:, 1] < 0.25)]
        if len(steps):
            plinth["stoop"] = [round(float(steps[:, 0].min()), 3), round(float(steps[:, 0].max()), 3),
                               round(float(steps[:, 2].max()), 3)]
    return plinth


def front_room_for(kit):
    """kit.json "frontRoom" (BuildingKitDefinition::FrontRoom) of a masonry kit: how far its
    plain ground bay and its entrance stand out from the facade (a brownstone's areaway railing
    1.8 m, its stoop 3.2 m), and the ground role laid instead where a building has less room
    in front: the role that stands out least, if that wins TIGHT_GAIN; for the entrance one
    with a door. None: nothing of the kit stands out, or it has no flatter bay."""
    import woodland_assets as wa
    modules = kit.get("modules") or {}
    if kit.get("blockBays") or "ground.entrance" not in modules:
        return None

    def reach(role):
        out = 0.0
        mesh = modules[role]
        for part in (mesh, (kit.get("trimParts") or {}).get(mesh), (kit.get("glassParts") or {}).get(mesh)):
            if part and (ASSETS / part.removeprefix("Assets/")).exists():
                data = wa.read_native_mesh(ASSETS / part.removeprefix("Assets/"))
                points = np.asarray(data[0] if isinstance(data, tuple) else data["positions"])[:, :3]
                out = max(out, float(points[:, 2].max()))
        return round(out, 2)

    others = {role: reach(role) for role in modules
              if role.startswith("ground.") and role not in ("ground.entrance", "ground.railingEnd")}
    out = {}
    default = kit.get("groundDefault")
    if default in others:
        role = min(others, key=others.get)
        out["ground"] = [others[default], role if others[default] - others[role] >= TIGHT_GAIN else ""]
    doors = kit.get("doors") or {}
    with_door = {role: r for role, r in others.items() if doors.get(modules[role])}
    entrance = reach("ground.entrance")
    role = min(with_door, key=with_door.get) if with_door else ""
    out["entrance"] = [entrance, role if role and entrance - with_door[role] >= TIGHT_GAIN else ""]
    return out if any(value[1] for value in out.values()) else None


@lru_cache(maxsize=None)
def streets():
    import apocalypse_overgrowth as overgrowth
    import apocalypse_street_furniture as furniture
    return furniture.Streets(overgrowth.roads(overgrowth.SCENE.read_text(encoding="utf-8")))


def front_room(record, cell, header):
    """Clear ground in front of the building's walls, out to the nearest roadbed (m; None: no
    roadbed within FRONT_SEARCH of its front or SIDE_SEARCH of another wall). The least over its
    walls: a corner lot's side wall has ground bays too."""
    span_x = header["cells_x"] * header["cell_width"]
    ring = ground_outline(record["building"])
    ox, oz = cell[0] * span_x + record["position"][0], cell[1] * span_x + record["position"][2]
    yaw = float(record.get("yaw", 0.0))
    c, s = math.cos(yaw), math.sin(yaw)
    roads = streets()
    least = None
    for k in range(len(ring)):
        (ax, az), (bx, bz) = ring[k], ring[(k + 1) % len(ring)]
        length = math.hypot(bx - ax, bz - az)
        if length < 1.5:
            continue
        dx, dz = (bx - ax) / length, (bz - az) / length
        nx, nz = -dz, dx
        search = FRONT_SEARCH if k == 0 else SIDE_SEARCH
        for share in (0.2, 0.5, 0.8):
            out = FRONT_STEP
            while out <= (search if least is None else min(search, least)):
                lx, lz = ax + dx * length * share + nx * out, az + dz * length * share + nz * out
                if roads.on_roadbed(ox + c * lx + s * lz, oz - s * lx + c * lz, 0.0):
                    least = out if least is None else min(least, out)
                    break
                out += FRONT_STEP
    return None if least is None else round(max(least - FRONT_STEP, 0.1), 2)


def add_plinth_to_kits():
    names = []
    for path in sorted(KITS.glob("*/kit.json")):
        kit = json.loads(path.read_text(encoding="utf-8"))
        plinth = plinth_for(kit)
        room = front_room_for(kit)
        if kit.get("frontRoom") != room:
            kit.pop("frontRoom", None)
            if room:
                kit["frontRoom"] = room
            path.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
        if kit.get("plinth") != plinth:
            kit["plinth"] = plinth
            path.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
        names.append(path.parent.name)
    return names


def ivy_on_ground(cells, span_x, span_z):
    """Ivy grown up from the ground (pieces.json attach "ground") stands on the terrain at its wall,
    at the lowest ground across its width (no end in the air), not on the building's base: a seated
    building's base lies under the ground on its uphill side. Returns how many moved."""
    import apocalypse_overgrowth as overgrowth
    pieces = json.loads(overgrowth.IVY_PIECES.read_text(encoding="utf-8"))
    ground = {piece["prefab"]: piece["width"] for piece in pieces.values() if piece.get("attach") == "ground"}
    spacing = span_x / heights().cells_x
    moved = 0
    for (cx, cz), entries in cells.items():
        for i, (name, placements, exact) in enumerate(entries):
            if name != overgrowth.IVY:
                continue
            out = []
            for p in placements:
                width = ground.get(p[0])
                if width is None:
                    out.append(p)
                    continue
                x, z = cx * span_x + p[1][0], cz * span_z + p[1][2]
                facing = math.radians(p[2])                    # yaw in degrees; the piece's +x along the wall
                c, s = math.cos(facing), math.sin(facing)
                half = width / 2 * np.array([-1.0, 0.0, 1.0])
                g = heights().at(x + c * half, z - s * half, span_x, spacing)
                g = g[~np.isnan(g)]
                if g.size and abs(float(g.min()) - p[1][1]) > 0.01:
                    p = (p[0], (p[1][0], round(float(g.min()), 3), p[1][2]), *p[2:])
                    moved += 1
                out.append(p)
            entries[i] = (name, out, exact)
    return {"ground ivy put on the terrain": moved}


def settle_objects(moved):
    """What stands on the buildings in the setting's object archive follows them: `moved` is
    building name -> how far it moved (m, up +). Returns the counts."""
    import shapely
    import apocalypse_overgrowth as overgrowth
    import apocalypse_ruin_rule as ruin_rule
    import terrain_object_archive as toa
    header, layer_templates, cells = toa.read(overgrowth.ARCHIVE)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    counts = ruin_rule.seat_roof_items(cells, span_x, span_z, shapely)
    counts |= ruin_rule.raise_ruin_pieces(cells, span_x, span_z, shapely, moved,
                                          ruin_rule.RAISED_LAYERS + (overgrowth.IVY,))
    counts |= ruin_rule.fit_stand_ins(cells, span_x, span_z, shapely)
    counts |= ivy_on_ground(cells, span_x, span_z)
    toa.write(overgrowth.ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
              header["cell_depth"], layer_templates, cells)
    return counts


def main():
    import building_archive as ba
    write_plinth()
    print(f"plinth: {PLINTH_MESH.relative_to(ROOT)}, {PLINTH_MATERIAL.relative_to(ROOT)}")
    print("kits with the plinth:", ", ".join(add_plinth_to_kits()))
    header, cells = ba.read(ARCHIVE)
    raised = deep = steps = pads = tight = seated = lined = 0
    moved = {}
    for cell, records in cells.items():
        for i, record in enumerate(records):
            before = record["position"][1]
            if record.get("pitch") or record.get("roll"):
                # A tilted building (apocalypse_ruin_rule.tilt_buildings) was seated, then sunk and
                # turned: only its front room is measured again.
                room = front_room(record, cell, header)
                building = {k: v for k, v in record["building"].items() if k != "frontRoom"}
                if room is not None:
                    building["frontRoom"] = room
                records[i] = dict(record, building=building)
            else:
                records[i] = ground_settings(record, cell, header)
            raised += records[i]["position"][1] != before
            if abs(records[i]["position"][1] - before) > 0.005:
                moved[record.get("name", "")] = records[i]["position"][1] - before
            deep += "foundation" in records[i]["building"]
            seated += records[i]["building"].get("baseCourse") is False
            lined += "groundLine" in records[i]["building"]
            steps += "entranceDrop" in records[i]["building"]
            pads += bool(records[i]["building"].get("stampGround"))
            tight += records[i]["building"].get("frontRoom", 99.0) < 3.5
    size = ba.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"],
                    header["cell_width"], header["cell_depth"], cells)
    print(f"{ARCHIVE.relative_to(ROOT)}: {seated} seated ({lined} with a ground line), {raised} moved, {deep} on a deeper foundation, "
          f"{steps} with entrance steps, {pads} on a ground pad, {tight} with less than 3.5 m in front, {size} bytes")
    if moved:
        drops = sorted(moved.values())
        print(f"moved: {len(drops)} buildings, median {drops[len(drops) // 2]:+.2f} m, from {drops[0]:+.2f} to {drops[-1]:+.2f} m")
        print("objects: " + ", ".join(f"{n} {k}" for k, n in settle_objects(moved).items()))


if __name__ == "__main__":
    main()
