"""How the setting's assembled buildings meet the ground (.md/apocalypse_notes.md "Buildings on
the ground").

The ground inside a Manhattan footprint rises above the building's base (its record's y: the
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
archive in place (a building already raised stays where it is):
  python tools/apocalypse_ground_rule.py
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


def lowest_around(record, cell, header):
    """The lowest ground along the building's outline and along a ring OUTSIDE m out from it
    (m, the archive's frame; None: no ground)."""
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
    for ring in (polygon.exterior, polygon.buffer(OUTSIDE, join_style=2).exterior):
        for d in np.arange(0.0, ring.length, 1.0):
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


def ground_settings(record, cell, header):
    """A record raised onto the highest ground inside its footprint (a new dict), its foundation
    reaching the ground where the kit's plinth would not. A raised record stays put on a rerun."""
    building = {k: v for k, v in record["building"].items() if k != "groundCut"}
    record = dict(record, building=building)
    if int(building.get("ruin", 0)) >= 3:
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


def add_plinth_to_kits():
    names = []
    for path in sorted(KITS.glob("*/kit.json")):
        kit = json.loads(path.read_text(encoding="utf-8"))
        plinth = plinth_for(kit)
        if kit.get("plinth") != plinth:
            kit["plinth"] = plinth
            path.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
        names.append(path.parent.name)
    return names


def main():
    import building_archive as ba
    write_plinth()
    print(f"plinth: {PLINTH_MESH.relative_to(ROOT)}, {PLINTH_MATERIAL.relative_to(ROOT)}")
    print("kits with the plinth:", ", ".join(add_plinth_to_kits()))
    header, cells = ba.read(ARCHIVE)
    raised = deep = steps = pads = 0
    for cell, records in cells.items():
        for i, record in enumerate(records):
            before = record["position"][1]
            records[i] = ground_settings(record, cell, header)
            raised += records[i]["position"][1] != before
            deep += "foundation" in records[i]["building"]
            steps += "entranceDrop" in records[i]["building"]
            pads += bool(records[i]["building"].get("stampGround"))
    size = ba.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"],
                    header["cell_width"], header["cell_depth"], cells)
    print(f"{ARCHIVE.relative_to(ROOT)}: {raised} buildings raised onto the ground, {deep} on a deeper foundation, "
          f"{steps} with entrance steps, {pads} on a ground pad, {size} bytes")


if __name__ == "__main__":
    main()
