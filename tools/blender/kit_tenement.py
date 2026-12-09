"""The modelled brick tenement kit (run by tools/apocalypse_kit_tenement.py).

Run: blender --background --python tools/blender/kit_tenement.py -- <job.json>

job "mode":
  "model"   builds every module of the kit as Blender objects (three detail levels, wall / trim /
            glass parts), saves the .blend, exports the engine meshes and writes the manifest.
  "verify"  assembles sample buildings from exported meshes (this kit's, or the generated kit's
            for the before picture) and renders them.

Module frame (the generated kit's, tools/building_kit.py): x across the facade from 0 to the bay
width, y up from the floor line, z out of the wall (facade plane z = 0, wall body to -0.35),
pivot bottom left of the facade plane. Everything below is written in that frame; a Blender
object holds it as (x, -z, y) (Blender is z up, the facade looks down -Y), a rotation, so
triangles keep their winding, and the exporter turns it back.

Parts (each one draw in the engine):
  wall   the wall body: brick (vertex alpha 1: the kit material's world-space brick) and the
         plaster inside faces (alpha 0, plain colour). At the last level also the flat trims.
  trim   everything else, UV-mapped onto the kit's trim sheet (strips that tile along u:
         stone, painted wood, painted metal, iron, planks); the vertex colour is the tone
         (the sheet is neutral), vertex alpha 0.
  glass  the vision panes, white, uv in rooms (x / bay, y / module height) for the
         fake-interior shader (Assets/Shaders/BuildingInterior.hlsl).

Doors are not in the modules: a module keeps its opening and frame, and records each door leaf
(door(): type, hinge point, size) in the manifest's "doors"; the leaves are their own prefabs
(tools/blender/kit_doors.py, Assets/Apocalypse/Kits/Doors), so scripts can open them.

Detail levels: every module is built at three levels; which are kept and where they switch
comes from tools/lod_policy.py (mass=True: kit modules are placed by the hundred thousand).

The other modelled kits (tools/blender/kit_brownstone.py and its kind) import this file as
their library (the primitives, the trim sheet, model()) and pass their own KitSpec.
"""

import json
import math
import random
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import lod_policy  # noqa: E402
import woodland_assets as wa  # noqa: E402

JOB = json.loads(Path(sys.argv[sys.argv.index("--") + 1]).read_text(encoding="utf-8")) if "--" in sys.argv else {}

# The kit's grid (Engine/Core/Assets/Buildings/Kits/BrickTenement/kit.json).
W, G, F, C = 1.9, 3.6, 3.0, 0.9
WALL = 0.35
RAISE = 0.54
CROWN_DEPTH = 0.55
PIER_HALF = 0.22
REVEAL = 0.105          # brick reveal in front of a window frame

# Trim sheet layout (the host tool's; pixels from the top).
SHEET = JOB.get("sheet", {"size": 2048, "pixelsPerMetre": 800, "margin": 6, "strips": {
    "stone": [0, 512], "wood": [512, 448], "metal": [960, 448], "iron": [1408, 256], "planks": [1664, 384]}})
SHEET_PX = SHEET["size"]
SHEET_PPM = SHEET["pixelsPerMetre"]
SHEET_M = SHEET_PX / SHEET_PPM
MARGIN = SHEET["margin"]

# Colours (linear vertex colours; the trim sheet is neutral and takes them as its tone).
BRICK = (0.34, 0.115, 0.075)
BRICK_BROWN = (0.30, 0.13, 0.085)
PLASTER = (0.80, 0.78, 0.73)
BROWNSTONE = (0.27, 0.145, 0.10)
STEP_STONE = (0.30, 0.285, 0.26)
IRON = (0.050, 0.048, 0.050)
CORNICE = (0.060, 0.042, 0.034)
CORNICE_GREEN = (0.07, 0.13, 0.095)
FRAME_GREEN = (0.08, 0.16, 0.11)
FRAME_WHITE = (0.78, 0.78, 0.73)
FRAME_BROWN = (0.11, 0.065, 0.05)
DOOR_RED = (0.26, 0.055, 0.045)
SHOP_PAINT = (0.07, 0.13, 0.10)
SIGN_GREEN = (0.10, 0.26, 0.18)
SIGN_RED = (0.40, 0.08, 0.06)
SIGN_BLUE = (0.08, 0.13, 0.30)
GATE = (0.30, 0.31, 0.32)
TANK_WOOD = (0.36, 0.27, 0.19)
TANK_ROOF = (0.22, 0.21, 0.20)
TAR = (0.10, 0.10, 0.11)
TERRACOTTA = (0.45, 0.20, 0.12)
FLOOR_FINISH = (0.50, 0.44, 0.36)
CORE_WALL = (0.74, 0.73, 0.70)
STAIR = (0.52, 0.52, 0.50)
VISION = (1.0, 1.0, 1.0)
FAR_GLASS = (0.16, 0.18, 0.20)

LOD = 0                 # the level being built (0 full, 1 simplified, 2 flat)
ROOM = (W, F)           # the glass uv's room: bay width and the module's height
RNG = random.Random(1)
SMOOTH_ANGLE = math.radians(50.0)
DOORS = []              # the doors of the module being built (door()), at LOD 0
FACE = BRICK            # the wall's face colour where a shared builder lays it (shop_front): a kit's own


def configure(grid):
    """Sets the kit's grid (another kit using this file as its library)."""
    global W, G, F, C, WALL, RAISE, CROWN_DEPTH, PIER_HALF
    W, G, F, C = grid["bay"], grid["ground"], grid["floor"], grid["crown"]
    WALL, RAISE = grid["wall"], grid["firstFloorRaise"]
    CROWN_DEPTH, PIER_HALF = grid["crownDepth"], grid["pierHalf"]


DOOR_FOLDER = "Assets/Apocalypse/Kits/Doors/"


def door_name(kind, width, height, hinge):
    """A door prefab's name: its type and size in cm, the hinge side (L / R) for a leaf."""
    side = {"left": "_L", "right": "_R"}.get(hinge, "")
    return f"{kind}_{round(width * 100)}x{round(height * 100)}{side}"


def door(kind, x, y, z, width, height, hinge, yaw=0.0):
    """A door leaf in the module (its own object, not in the module's meshes): `kind` its type
    (tools/blender/kit_doors.py), its pivot (x, y, z) in the module frame on the hinge axis at
    the bottom of the leaf in its outside face, closed. A left-hinged leaf runs from the pivot
    along +x, a right-hinged one along -x; hinge "up" is a roll-down gate (pivot bottom left),
    "centre" a revolving door's wings (pivot on the drum's axis)."""
    if LOD == 0:
        DOORS.append({"prefab": DOOR_FOLDER + door_name(kind, width, height, hinge) + ".prefab",
                      "position": [round(x, 4), round(y, 4), round(z, 4)], "yaw": yaw, "hinge": hinge,
                      "size": [round(width, 4), round(height, 4)], "type": kind})


# --- geometry ------------------------------------------------------------------------------

class Part:
    def __init__(self, kind):
        self.kind = kind          # wall, trim, glass
        self.verts, self.faces = [], []
        self.uv, self.colour, self.normal = [], [], []   # per face: per corner uv, rgba, per corner normal


def newell(points):
    n = Vector((0.0, 0.0, 0.0))
    for i, p in enumerate(points):
        q = points[(i + 1) % len(points)]
        n += Vector(((p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y)))
    return n


def bevelled(verts, faces, radius):
    """The primitive with its inner edges chamfered (one segment)."""
    import bmesh
    bm = bmesh.new()
    bv = [bm.verts.new(v) for v in verts]
    for face in faces:
        try:
            bm.faces.new([bv[i] for i in face])
        except ValueError:
            pass
    bm.normal_update()
    edges = [e for e in bm.edges if len(e.link_faces) == 2 and e.calc_face_angle(0.0) > math.radians(30)]
    if edges:
        bmesh.ops.bevel(bm, geom=edges, offset=radius, offset_type="OFFSET", segments=1, profile=0.5,
                        affect="EDGES", clamp_overlap=True)
    bm.verts.index_update()
    out_verts = [v.co.copy() for v in bm.verts]
    out_faces = [[v.index for v in f.verts] for f in bm.faces]
    bm.free()
    return out_verts, out_faces


def face_uv(part, points, normal, strip, udir, uoff, voff, vspan=None):
    if part.kind == "glass":
        return [(p.x / ROOM[0], p.y / ROOM[1]) for p in points]
    if part.kind == "wall" or strip is None:
        # Metres on the face (the generated kit's): the wall material projects in world space.
        return [(p.x if abs(normal.x) < 0.5 else p.z, p.y if abs(normal.y) < 0.5 else p.z) for p in points]
    if udir is None:
        d = max(range(3), key=lambda a: abs(normal[a]))
        axes = [a for a in range(3) if a != d]
        extent = [max(p[a] for p in points) - min(p[a] for p in points) for a in axes]
        u = Vector((0.0, 0.0, 0.0))
        u[axes[0] if extent[0] >= extent[1] else axes[1]] = 1.0
    else:
        u = Vector(udir) - normal * normal.dot(Vector(udir))
        if u.length < 1e-6:
            u = normal.orthogonal()
        u.normalize()
    v = normal.cross(u).normalized()
    vs = [p.dot(v) for p in points]
    low, extent = min(vs), max(vs) - min(vs)
    top, height = SHEET["strips"][strip]
    usable = (height - 2 * MARGIN) / SHEET_PPM
    if vspan is not None:
        # One mapping over the whole primitive: `vspan` (direction, from, to) across the strip.
        direction, start, end = vspan
        vs = [p.dot(Vector(direction)) for p in points]
        low, extent, voff = start, end - start, 0.0
    scale = 1.0 if extent <= usable else usable / extent
    offset = voff * (usable - extent * scale)
    return [(p.dot(u) / SHEET_M + uoff, (top + MARGIN + (offset + (vv - low) * scale) * SHEET_PPM) / SHEET_PX)
            for p, vv in zip(points, vs)]


def add(part, verts, faces, colour, strip=None, alpha=0.0, udir=None, bevel=0.0, smooth=True, vspan=None):
    """A primitive into a part: its faces' uvs, colour and shading normals (area-weighted over the
    primitive's faces within SMOOTH_ANGLE of each other, so chamfers shade round and flats stay flat)."""
    verts = [Vector(v) for v in verts]
    if bevel and LOD == 0:
        verts, faces = bevelled(verts, faces, bevel)
    normals, areas, keep = [], [], []
    for face in faces:
        n = newell([verts[i] for i in face])
        if n.length < 1e-10:
            continue
        keep.append(face)
        areas.append(n.length * 0.5)
        normals.append(n.normalized())
    around = {}
    for k, face in enumerate(keep):
        for i in face:
            around.setdefault(i, []).append(k)
    uoff, voff = RNG.random(), RNG.random()
    base = len(part.verts)
    part.verts += verts
    limit = math.cos(SMOOTH_ANGLE)
    for k, face in enumerate(keep):
        points = [verts[i] for i in face]
        part.faces.append([base + i for i in face])
        # Trim and glass parts are drawn whole by their own materials (alpha 1); in the wall part
        # alpha says where the brick shows (Material::vertexAlphaMasksTextures).
        part.colour.append((colour[0], colour[1], colour[2], alpha if part.kind == "wall" else 1.0))
        part.uv.append(face_uv(part, points, normals[k], strip, udir, uoff, voff, vspan))
        corner = []
        for i in face:
            n = Vector((0.0, 0.0, 0.0))
            if smooth:
                for other in around[i]:
                    if normals[other].dot(normals[k]) >= limit:
                        n += normals[other] * areas[other]
            corner.append(n.normalized() if n.length > 1e-12 else normals[k])
        part.normal.append(corner)


BOX_FACES = {
    "+z": ((0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1)), "-z": ((1, 0, 0), (0, 0, 0), (0, 1, 0), (1, 1, 0)),
    "+x": ((1, 0, 1), (1, 0, 0), (1, 1, 0), (1, 1, 1)), "-x": ((0, 0, 0), (0, 0, 1), (0, 1, 1), (0, 1, 0)),
    "+y": ((0, 1, 1), (1, 1, 1), (1, 1, 0), (0, 1, 0)), "-y": ((0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)),
}


def box(part, x0, x1, y0, y1, z0, z1, colour, strip=None, skip=(), only=None, **kw):
    """An axis-aligned box; `skip` names faces left out (hidden), `only` the ones kept."""
    if x1 - x0 <= 1e-6 or y1 - y0 <= 1e-6 or z1 - z0 <= 1e-6:
        return
    lo, hi = (x0, y0, z0), (x1, y1, z1)
    index, verts, faces = {}, [], []
    for name, corners in BOX_FACES.items():
        if name in skip or (only is not None and name not in only):
            continue
        face = []
        for c in corners:
            if c not in index:
                index[c] = len(verts)
                verts.append(tuple(lo[a] + (hi[a] - lo[a]) * c[a] for a in range(3)))
            face.append(index[c])
        faces.append(face)
    add(part, verts, faces, colour, strip, **kw)


def lift(point, a, axis):
    """A 2D profile point at `a` along the extrusion axis: x: (z, y), y: (x, z), z: (x, y)."""
    if axis == "x":
        return (a, point[1], point[0])
    if axis == "y":
        return (point[0], a, point[1])
    return (point[0], point[1], a)


def prism(part, poly, a0, a1, axis, colour, strip=None, caps=(True, True), skip_edges=(), **kw):
    """A polygon extruded along an axis, faces wound outward whatever the polygon's order.
    skip_edges: edges (index of their first point) left out; caps: at a0, at a1."""
    count = len(poly)
    verts = [lift(p, a0, axis) for p in poly] + [lift(p, a1, axis) for p in poly]
    area = 0.0
    for i in range(count):
        p, q = poly[i], poly[(i + 1) % count]
        area += p[0] * q[1] - q[0] * p[1]
    faces = []
    direction = Vector(lift((0.0, 0.0), 1.0, axis))
    for i in range(count):
        if i in skip_edges:
            continue
        j = (i + 1) % count
        edge = Vector(poly[j]) - Vector(poly[i])
        out2 = Vector((edge.y, -edge.x)) * (1.0 if area > 0 else -1.0)
        out3 = Vector(lift(out2, 0.0, axis))
        face = [i, j, count + j, count + i]
        if newell([Vector(verts[k]) for k in face]).dot(out3) < 0:
            face.reverse()
        faces.append(face)
    for cap, offset, sign in ((caps[0], 0, -1.0), (caps[1], count, 1.0)):
        if not cap:
            continue
        face = [offset + i for i in range(count)]
        if newell([Vector(verts[k]) for k in face]).dot(direction * sign) < 0:
            face.reverse()
        faces.append(face)
    add(part, verts, faces, colour, strip, **kw)


def cylinder(part, base, axis, radius, height, sides, colour, strip=None, caps=(False, True), radius_top=None,
             **kw):
    """A prism round an axis from `base` (a point), radius_top for a cone or frustum."""
    radius_top = radius if radius_top is None else radius_top
    a = {"x": 0, "y": 1, "z": 2}[axis]
    b, c = [(1, 2), (2, 0), (0, 1)][a]
    verts = []
    for ring, r in ((0.0, radius), (height, radius_top)):
        for i in range(sides):
            angle = 2 * math.pi * i / sides
            p = [0.0, 0.0, 0.0]
            p[a] = base[a] + ring
            p[b] = base[b] + r * math.cos(angle)
            p[c] = base[c] + r * math.sin(angle)
            verts.append(tuple(p))
    faces = [[i, (i + 1) % sides, sides + (i + 1) % sides, sides + i] for i in range(sides)]
    if caps[0]:
        faces.append(list(range(sides - 1, -1, -1)))
    if caps[1] and radius_top > 1e-6:
        faces.append([sides + i for i in range(sides)])
    kw.setdefault("udir", tuple(1.0 if k == a else 0.0 for k in range(3)))
    add(part, verts, faces, colour, strip, **kw)


def beam(part, p0, p1, width, height, colour, strip=None, up=(0, 1, 0), ends=False, **kw):
    """A box along p0 -> p1, `width` across and `height` along `up` (rails, stringers, braces)."""
    p0, p1 = Vector(p0), Vector(p1)
    f = p1 - p0
    length = f.length
    if length < 1e-6:
        return
    f.normalize()
    side = f.cross(Vector(up))
    if side.length < 1e-6:
        side = f.cross(Vector((1, 0, 0)))
    side.normalize()
    u = side.cross(f)
    verts = []
    for along in (0.0, length):
        for s, h in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            verts.append(p0 + f * along + side * (s * width / 2) + u * (h * height / 2))
    faces = [[i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i] for i in range(4)]
    if ends:
        faces += [[3, 2, 1, 0], [4, 5, 6, 7]]
    centre = (p0 + p1) / 2
    fixed = []
    for face in faces:
        points = [verts[i] for i in face]
        middle = sum(points, Vector((0, 0, 0))) / len(points)
        if newell(points).dot(middle - centre) < 0:
            face = face[::-1]
        fixed.append(face)
    add(part, verts, fixed, colour, strip, udir=tuple(f), **kw)


# --- shared pieces ---------------------------------------------------------------------------

def wall_body(wall, width, height, openings, colour=BRICK, sides=False, reveal=REVEAL, brick_reveal=True,
              skin=None):
    """The wall body: its brick face with rectangular openings (x0, x1, y0, y1), the openings'
    reveals (brick to `reveal` deep, plaster behind) and the plaster inside face. The module's own
    sides, top and bottom are left out: neighbours and floors hide them. skin: (part, strip) to
    lay the face and its reveals in instead (a painted cast-iron front on the trim sheet)."""
    face_part, face_strip, face_alpha = (skin[0], skin[1], 0.0) if skin else (wall, None, 1.0)
    xs = sorted({0.0, width} | {o[0] for o in openings} | {o[1] for o in openings})
    ys = sorted({0.0, height} | {o[2] for o in openings} | {o[3] for o in openings})
    for i in range(len(xs) - 1):
        for j in range(len(ys) - 1):
            x0, x1, y0, y1 = xs[i], xs[i + 1], ys[j], ys[j + 1]
            cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
            if any(o[0] <= cx <= o[1] and o[2] <= cy <= o[3] for o in openings):
                continue
            box(face_part, x0, x1, y0, y1, -WALL, 0.0, colour, face_strip, only=("+z",), alpha=face_alpha)
            if LOD < 2:
                box(wall, x0, x1, y0, y1, -WALL, 0.0, PLASTER, only=("-z",))
    if sides:
        box(wall, 0.0, width, 0.0, height, -WALL, 0.0, colour, only=("-x", "+x"), alpha=1.0)
    if LOD == 2:
        return
    for opening in openings:
        # An opening may carry its own (reveal, brick_reveal) as a fifth item.
        x0, x1, y0, y1 = opening[:4]
        own_reveal, own_brick = opening[4] if len(opening) > 4 else (reveal, brick_reveal)
        for z0, z1, tone, alpha in ((-own_reveal, 0.0, colour, 1.0), (-WALL, -own_reveal, PLASTER, 0.0)):
            if z1 - z0 < 1e-6 or (alpha > 0.5 and not own_brick):
                continue
            # The opening's faces look into it: a box of the opening turned inside out.
            verts = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                     (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
            quads = [([0, 4, 7, 3], (1, 0, 0)), ([1, 2, 6, 5], (-1, 0, 0)), ([2, 3, 7, 6], (0, -1, 0))]
            if y0 > 1e-6:
                quads.append(([0, 1, 5, 4], (0, 1, 0)))
            faces = []
            for face, toward in quads:
                if newell([Vector(verts[i]) for i in face]).dot(Vector(toward)) < 0:
                    face = face[::-1]
                faces.append(face)
            if alpha > 0.5:
                add(face_part, verts, faces, tone, face_strip, alpha=face_alpha, smooth=False)
            else:
                add(wall, verts, faces, tone, alpha=alpha, smooth=False)


def sash(trim, glass, x0, x1, y0, y1, z, colour, bottom, top, muntins=(0, 0), under=False, over=False):
    """One sash of a double-hung window: stiles and rails round a pane, its face at z."""
    stile, depth = 0.045, 0.035
    if LOD == 0:
        box(trim, x0, x0 + stile, y0, y1, z - depth, z, colour, "wood", only=("+z", "+x"))
        box(trim, x1 - stile, x1, y0, y1, z - depth, z, colour, "wood", only=("+z", "-x"))
        box(trim, x0 + stile, x1 - stile, y0, y0 + bottom, z - depth, z, colour, "wood",
            only=("+z", "+y") + (("-y",) if under else ()))
        box(trim, x0 + stile, x1 - stile, y1 - top, y1, z - depth, z, colour, "wood",
            only=("+z", "-y") + (("+y",) if over else ()))
    else:
        box(trim, x0, x0 + stile, y0, y1, z - depth, z, colour, "wood", only=("+z",))
        box(trim, x1 - stile, x1, y0, y1, z - depth, z, colour, "wood", only=("+z",))
        box(trim, x0 + stile, x1 - stile, y0, y0 + bottom, z - depth, z, colour, "wood", only=("+z",))
        box(trim, x0 + stile, x1 - stile, y1 - top, y1, z - depth, z, colour, "wood", only=("+z",))
    px0, px1, py0, py1 = x0 + stile, x1 - stile, y0 + bottom, y1 - top
    if glass is not None:
        box(glass, px0, px1, py0, py1, z - 0.02, z - 0.015, VISION, only=("+z",))
    columns, rows = muntins
    bar = 0.022
    for c in range(1, columns):
        x = px0 + (px1 - px0) * c / columns
        box(trim, x - bar / 2, x + bar / 2, py0, py1, z - 0.02, z - 0.004, colour, "wood",
            only=("+z", "-x", "+x") if LOD == 0 else ("+z",))
    for r in range(1, rows):
        y = py0 + (py1 - py0) * r / rows
        box(trim, px0, px1, y - bar / 2, y + bar / 2, z - 0.02, z - 0.004, colour, "wood",
            only=("+z", "-y", "+y") if LOD == 0 else ("+z",))


def window(wall, trim, glass, x0, x1, y0, y1, frame=FRAME_GREEN, muntins=(0, 0), stone=BROWNSTONE,
           corbels=True):
    """A double-hung wooden window in a brick opening: stone sill and lintel, the box frame set
    back behind a brick reveal, the upper sash in front of the lower one."""
    if LOD == 2:
        box(wall, x0, x1, y0, y1, -0.03, -0.015, FAR_GLASS, only=("+z",))
        box(wall, x0 - 0.07, x1 + 0.07, y0 - 0.08, y0, 0.0, 0.05, stone, skip=("-z",))
        box(wall, x0 - 0.07, x1 + 0.07, y1, y1 + 0.26, 0.0, 0.045, stone, skip=("-z",))
        return
    # Sill: a sloped slab with a drip, its ears past the opening; the part in the reveal.
    prism(trim, [(0.0, y0 - 0.08), (0.055, y0 - 0.08), (0.07, y0 - 0.065), (0.07, y0 - 0.02), (0.0, y0 - 0.002)],
          x0 - 0.07, x1 + 0.07, "x", stone, "stone", skip_edges=(4,))
    box(trim, x0, x1, y0 - 0.03, y0 + 0.002, -REVEAL, 0.0, stone, "stone", only=("+y",))
    if corbels and LOD == 0:
        for x in (x0 - 0.05, x1 - 0.04):
            box(trim, x, x + 0.09, y0 - 0.17, y0 - 0.08, 0.0, 0.04, stone, "stone", skip=("-z", "+y"), bevel=0.008)
    # Lintel: a slab proud of the brick under a small cap moulding.
    box(trim, x0 - 0.07, x1 + 0.07, y1, y1 + 0.23, 0.0, 0.045, stone, "stone", skip=("-z",), bevel=0.008)
    if LOD == 0:
        prism(trim, [(0.0, y1 + 0.23), (0.05, y1 + 0.23), (0.07, y1 + 0.255), (0.07, y1 + 0.285), (0.0, y1 + 0.30)],
              x0 - 0.09, x1 + 0.09, "x", stone, "stone", skip_edges=(4,))
    else:
        box(trim, x0 - 0.09, x1 + 0.09, y1 + 0.23, y1 + 0.29, 0.0, 0.07, stone, "stone", skip=("-z", "-y"))
    # The box frame.
    zf, fw = -REVEAL, 0.05
    box(trim, x0, x0 + fw, y0, y1, zf - 0.09, zf, frame, "wood", only=("+z", "+x"))
    box(trim, x1 - fw, x1, y0, y1, zf - 0.09, zf, frame, "wood", only=("+z", "-x"))
    box(trim, x0 + fw, x1 - fw, y1 - fw, y1, zf - 0.09, zf, frame, "wood", only=("+z", "-y"))
    box(trim, x0 + fw, x1 - fw, y0, y0 + 0.04, zf - 0.09, zf + 0.02, frame, "wood", only=("+z", "+y", "-x", "+x"))
    ix0, ix1, iy0, iy1 = x0 + fw, x1 - fw, y0 + 0.04, y1 - fw
    middle = (iy0 + iy1) / 2
    sash(trim, glass, ix0, ix1, middle - 0.0175, iy1, zf - 0.02, frame, 0.035, 0.05, muntins, under=True)
    sash(trim, glass, ix0, ix1, iy0, middle + 0.0175, zf - 0.055, frame, 0.075, 0.035, muntins, over=True)


# The cornice's section, (z out, y up) from the wall's face at the crown's floor line: an architrave
# bead, the frieze, a bed moulding, the corona's soffit and fascia, a cyma and the cap back over the wall.
def cornice_profile():
    if LOD == 2:
        return [(0.0, 0.0), (0.03, 0.0), (0.03, 0.56), (0.48, 0.64), (0.55, 0.80), (0.55, 0.90), (-WALL, 0.90),
                (-WALL, 0.84)]
    if LOD == 1:
        return [(0.0, 0.0), (0.05, 0.0), (0.05, 0.05), (0.03, 0.06), (0.03, 0.50), (0.10, 0.60), (0.48, 0.62),
                (0.48, 0.74), (0.55, 0.82), (0.55, 0.90), (-WALL, 0.90), (-WALL, 0.84)]
    return [(0.0, 0.0), (0.05, 0.0), (0.05, 0.04), (0.03, 0.06), (0.03, 0.50), (0.06, 0.52), (0.06, 0.56),
            (0.10, 0.60), (0.10, 0.62), (0.48, 0.62), (0.48, 0.74), (0.50, 0.75), (0.51, 0.78), (0.55, 0.83),
            (0.55, 0.88), (0.53, 0.90), (-WALL, 0.90), (-WALL, 0.84)]


def railing_run(trim, start, end, base0, base1, height=0.90, spacing=0.11, colour=IRON):
    """An iron railing in the plane x = start[0] from start to end (x, z): posts, a top and a
    bottom rail following the base line (base0 -> base1 heights), pickets between them."""
    x = start[0]
    z0, z1 = start[1], end[1]
    low0, low1 = Vector((x, base0 + 0.08, z0)), Vector((x, base1 + 0.08, z1))
    top0, top1 = Vector((x, base0 + height, z0)), Vector((x, base1 + height, z1))
    beam(trim, top0, top1, 0.045, 0.03, colour, "iron")
    if LOD == 2:
        return
    beam(trim, low0, low1, 0.03, 0.02, colour, "iron")
    if LOD == 0:
        count = max(1, round(abs(z1 - z0) / spacing))
        for i in range(1, count):
            t = i / count
            beam(trim, low0.lerp(low1, t), top0.lerp(top1, t), 0.014, 0.014, colour, "iron", up=(1, 0, 0))


# --- modules -------------------------------------------------------------------------------

def floor_window(frame=FRAME_GREEN, muntins=(0, 0)):
    def build(wall, trim, glass):
        wall_body(wall, W, F, [(0.45, 1.45, 0.85, 2.55)])
        window(wall, trim, glass, 0.45, 1.45, 0.85, 2.55, frame, muntins)
    return build


def floor_blind(wall, trim, glass):
    wall_body(wall, W, F, [])


def ground_window(wall, trim, glass):
    """Residential ground floor: a taller window over a brownstone base, iron guard bars."""
    wall_body(wall, W, G, [(0.45, 1.45, 1.10, 2.95)])
    window(wall, trim, glass, 0.45, 1.45, 1.10, 2.95, FRAME_GREEN, corbels=False)
    if LOD == 2:
        box(wall, 0.0, W, 0.0, 0.90, 0.0, 0.04, BROWNSTONE, only=("+z", "+y"))
        return
    # The base: a plinth, two rusticated courses and a water table (continuous across bays).
    box(trim, 0.0, W, 0.0, 0.26, 0.0, 0.045, BROWNSTONE, "stone", only=("+z", "+y"), bevel=0.012)
    if LOD == 0:
        box(trim, 0.0, W, 0.275, 0.535, 0.0, 0.03, BROWNSTONE, "stone", only=("+z", "+y", "-y"), bevel=0.012)
        box(trim, 0.0, W, 0.55, 0.81, 0.0, 0.03, BROWNSTONE, "stone", only=("+z", "+y", "-y"), bevel=0.012)
        box(trim, 0.0, W, 0.26, 0.82, 0.0, 0.012, BROWNSTONE, "stone", only=("+z",))
        prism(trim, [(0.0, 0.82), (0.03, 0.82), (0.045, 0.84), (0.045, 0.88), (0.0, 0.90)], 0.0, W, "x",
              BROWNSTONE, "stone", caps=(False, False), skip_edges=(4,))
    else:
        box(trim, 0.0, W, 0.26, 0.82, 0.0, 0.03, BROWNSTONE, "stone", only=("+z",))
        box(trim, 0.0, W, 0.82, 0.90, 0.0, 0.045, BROWNSTONE, "stone", only=("+z", "+y", "-y"))
    if LOD == 0:   # window guard: bars over the lower sash
        for i in range(7):
            x = 0.52 + i * (0.86 / 6)
            box(trim, x - 0.008, x + 0.008, 1.10, 2.02, -0.058, -0.042, IRON, "iron", skip=("-y", "+y"))
        for y in (1.22, 1.96):
            box(trim, 0.45, 1.45, y - 0.015, y + 0.015, -0.062, -0.054, IRON, "iron", skip=("-x", "+x"))


def ground_service(colour=BRICK, sill=None):
    """A service door (rear yards, alleys, a corner's side street): a steel door (a door object,
    SteelGrey, hinged on the left) in a steel frame set into the wall, a steel lintel over it,
    concrete steps up to its sill (default the ground floor's raise; a brownstone's garden door
    stands at grade) and at LOD 0 a caged lamp over the door. Plain wall round it."""
    def build(wall, trim, glass):
        y0 = RAISE if sill is None else sill
        width, height, z = 0.88, 2.03, -0.12
        x0 = (W - width) / 2
        x1 = x0 + width
        top = y0 + height + 0.03
        wall_body(wall, W, G, [(x0 - 0.05, x1 + 0.05, y0, top + 0.05)], colour, reveal=0.12)
        risers = max(0, math.ceil(y0 / 0.18 - 0.2))
        rise, run = (y0 / risers, 0.28) if risers else (0.0, 0.0)
        if LOD == 2:
            box(wall, x0, x1, y0, top, z, z + 0.01, IRON, only=("+z",))
            if risers:
                box(wall, x0 - 0.2, x1 + 0.2, 0.0, y0, 0.0, risers * run, STEP_STONE, skip=("-y", "-z"))
            return
        # The frame in the reveal, the leaf behind its front; the sill a concrete threshold.
        for a, b in ((x0 - 0.05, x0), (x1, x1 + 0.05)):
            box(trim, a, b, y0, top + 0.05, z - 0.04, z + 0.03, IRON, "metal", skip=("-z", "-y"))
        box(trim, x0, x1, top, top + 0.05, z - 0.04, z + 0.03, IRON, "metal", skip=("-z", "-x", "+x"))
        box(trim, x0 - 0.05, x1 + 0.05, y0 - 0.03, y0, z - 0.04, 0.0, STEP_STONE, "stone", only=("+y", "+z"))
        door("SteelGrey", x0, y0, z, width, height, "left")
        # The lintel: a steel angle bearing on the brick either side.
        box(trim, x0 - 0.20, x1 + 0.20, top + 0.05, top + 0.17, 0.0, 0.02, IRON, "metal", skip=("-z",))
        # Concrete steps up to the sill, a cheek of plain concrete each side.
        for k in range(risers):
            box(trim, x0 - 0.20, x1 + 0.20, 0.0, y0 - k * rise, k * run, (k + 1) * run, STEP_STONE, "stone",
                skip=("-y", "-z"), bevel=0.006 if LOD == 0 else 0.0)
        if LOD == 0:
            # A caged lamp over the door: its back plate, the globe's cage.
            box(trim, W / 2 - 0.07, W / 2 + 0.07, top + 0.30, top + 0.50, 0.0, 0.03, IRON, "metal", skip=("-z",))
            box(trim, W / 2 - 0.06, W / 2 + 0.06, top + 0.32, top + 0.46, 0.03, 0.15, IRON, "iron", skip=("-z",))
    return build


def crown_cornice(colour=CORNICE):
    def build(wall, trim, glass):
        # The parapet behind the cornice: its roof side shows from the roofs.
        box(wall, 0.0, W, 0.0, 0.84, -WALL, 0.0, BRICK, only=("-z",), alpha=1.0)
        profile = cornice_profile()
        prism(trim, profile, 0.0, W, "x", colour, "metal", caps=(False, False), skip_edges=(len(profile) - 1,))
        # A console under the corona beside each bay line (over the piers between the windows).
        if LOD == 2:
            box(trim, 0.03, 0.21, 0.06, 0.64, 0.03, 0.40, colour, "metal", skip=("-z", "+y"))
            return
        console = [(0.03, 0.06), (0.11, 0.06), (0.13, 0.10), (0.13, 0.30), (0.20, 0.42), (0.40, 0.52), (0.44, 0.56),
                   (0.44, 0.62), (0.03, 0.62)]
        prism(trim, console, 0.04, 0.20, "x", colour, "metal", skip_edges=(7, 8))
        if LOD == 0:
            box(trim, 0.02, 0.22, 0.02, 0.06, 0.03, 0.14, colour, "metal", skip=("-z",))       # its foot
            box(trim, 0.085, 0.155, 0.12, 0.40, 0.13, 0.145, colour, "metal", skip=("-z",))    # a rib down its face
        # Modillions under the corona.
        for i in range(8):
            x = 0.36 + i * 0.19
            box(trim, x, x + 0.07, 0.555, 0.62, 0.10, 0.42, colour, "metal", skip=("+y", "-z"))
        if LOD == 0:
            # Dentils along the top of the frieze, a panel moulding and a rosette on it.
            for i in range(20):
                x = 0.30 + i * 0.0792
                box(trim, x, x + 0.045, 0.455, 0.50, 0.03, 0.06, colour, "metal", skip=("-z", "+y"))
            for x0, x1, y0, y1 in ((0.36, 1.78, 0.385, 0.41), (0.36, 1.78, 0.13, 0.155), (0.36, 0.385, 0.155, 0.385),
                                   (1.755, 1.78, 0.155, 0.385)):
                box(trim, x0, x1, y0, y1, 0.03, 0.048, colour, "metal", skip=("-z",))
            cylinder(trim, (1.07, 0.27, 0.03), "z", 0.085, 0.022, 12, colour, "metal")
            cylinder(trim, (1.07, 0.27, 0.052), "z", 0.035, 0.02, 8, colour, "metal")
    return build


def make_crown_corner(profile_of=None, colour=None, strip="metal"):
    def build(wall, trim, glass):
        crown_corner_of((profile_of or cornice_profile)(), colour or CORNICE, strip, trim)
    return build


def crown_corner_of(section, colour, strip, trim):
    """The cornice's corner cap on the unit square x 0..1, z 0..1 (the assembler scales it by the
    crown's depth along both facades): the cornice's section turned round the corner."""
    profile = [(z, y) for z, y in section if z >= 0.0]
    scale = 1.0 / CROWN_DEPTH
    count = len(profile)
    area = sum(profile[i][0] * profile[(i + 1) % count][1] - profile[(i + 1) % count][0] * profile[i][1]
               for i in range(count))
    verts, faces = [], []
    for z, y in profile:
        p = z * scale
        verts += [(0.0, y, p), (p, y, p), (p, y, 0.0)]
    for i in range(count - 1):
        a, b = 3 * i, 3 * (i + 1)
        edge = Vector(profile[i + 1]) - Vector(profile[i])
        out = Vector((edge.y, -edge.x)) * (1.0 if area > 0 else -1.0)      # (z, y) out of the section
        for face, toward in (([a, a + 1, b + 1, b], Vector((0.0, out.y, out.x))),
                             ([a + 1, a + 2, b + 2, b + 1], Vector((out.x, out.y, 0.0)))):
            n = newell([Vector(verts[k]) for k in face])
            if n.length < 1e-12:
                continue
            faces.append(face[::-1] if n.dot(toward) < 0 else face)
    last = 3 * (count - 1)
    verts.append((0.0, profile[-1][1], 0.0))
    cap = [last, last + 1, last + 2, len(verts) - 1]
    faces.append(cap[::-1] if newell([Vector(verts[k]) for k in cap]).y < 0 else cap)
    add(trim, verts, faces, colour, strip)


crown_corner = make_crown_corner()


def corner_outer(wall, trim, glass):
    """A pier centred on the corner, unit height (scaled to the wall's): brick, in world space."""
    box(wall, -PIER_HALF, PIER_HALF, 0.0, 1.0, -PIER_HALF, PIER_HALF, BRICK, skip=("-y",), alpha=1.0)


def corner_inner(wall, trim, glass):
    box(wall, 0.0, 1.0, 0.0, 1.0, -1.0, 0.0, PLASTER)


def shop_front(wall, trim, sign, paint, openings=()):
    """What every shop bay shares: the wall over the opening, iron half-pilasters at the bay
    lines, the fascia (sign band) and the shopfront's cornice. openings: more in the wall above."""
    right = W - 0.12
    # The pilasters line the shop's opening; the openings above have a brick reveal.
    wall_body(wall, W, G, [(0.12, right, 0.0, 3.3), *[(*o, (REVEAL, True)) for o in openings]], colour=FACE,
              reveal=0.24, brick_reveal=False)
    if LOD == 2:
        box(wall, 0.0, 0.12, 0.0, 3.0, 0.0, 0.08, IRON, skip=("-z", "-y"))
        box(wall, right, W, 0.0, 3.0, 0.0, 0.08, IRON, skip=("-z", "-y"))
        box(wall, 0.0, W, 2.98, 3.24, 0.0, 0.09, sign, skip=("-z", "-x", "+x"))
        box(wall, 0.0, W, 3.24, 3.33, 0.0, 0.18, CORNICE, skip=("-z", "-x", "+x"))
        return
    for x0, x1, inner in ((0.0, 0.12, "+x"), (right, W, "-x")):
        box(trim, x0, x1, 0.0, 2.98, -0.24, 0.08, IRON, "metal", skip=("-z", "-y", "+y"))
        if LOD == 0:
            box(trim, x0, x1, 0.0, 0.34, 0.08, 0.105, IRON, "metal", skip=("-z", "-y"), bevel=0.008)     # base
            box(trim, x0, x1, 2.72, 2.80, 0.08, 0.10, IRON, "metal", skip=("-z",))                       # necking
            box(trim, x0, x1, 2.88, 2.98, 0.08, 0.12, IRON, "metal", skip=("-z", "+y"), bevel=0.008)     # capital
            a, b = (x0 + 0.035, x1) if inner == "+x" else (x0, x1 - 0.035)
            box(trim, a, b, 0.44, 2.62, 0.08, 0.092, IRON, "metal", skip=("-z", inner))                  # shaft panel
    # Fascia between two beads, the soffit behind it, the cornice over it.
    box(trim, 0.0, W, 2.98, 3.24, 0.0, 0.09, sign, "wood", only=("+z",))
    box(trim, 0.12, right, 2.98, 3.3, -0.24, 0.09, paint, "wood", only=("-y",))
    if LOD == 0:
        box(trim, 0.0, W, 2.98, 3.01, 0.09, 0.105, paint, "wood", only=("+z", "+y", "-y"))
        box(trim, 0.0, W, 3.21, 3.24, 0.09, 0.105, paint, "wood", only=("+z", "+y", "-y"))
    cornice = ([(0.0, 3.24), (0.10, 3.24), (0.12, 3.26), (0.16, 3.27), (0.18, 3.30), (0.18, 3.32), (0.0, 3.34)]
               if LOD == 0 else [(0.0, 3.24), (0.10, 3.24), (0.18, 3.29), (0.18, 3.32), (0.0, 3.34)])
    prism(trim, cornice, 0.0, W, "x", CORNICE, "metal", caps=(False, False), skip_edges=(len(cornice) - 1,))


def panel(trim, x0, x1, y0, y1, z, colour, strip="wood", rail=0.07, proud=0.02):
    """A framed panel facing +z: stiles and rails proud of a field at z."""
    box(trim, x0, x1, y0, y1, z - 0.02, z, colour, strip, only=("+z",))
    if LOD > 0:
        return
    box(trim, x0, x0 + rail, y0, y1, z, z + proud, colour, strip, only=("+z", "+x"))
    box(trim, x1 - rail, x1, y0, y1, z, z + proud, colour, strip, only=("+z", "-x"))
    box(trim, x0 + rail, x1 - rail, y0, y0 + rail, z, z + proud, colour, strip, only=("+z", "+y"))
    box(trim, x0 + rail, x1 - rail, y1 - rail, y1, z, z + proud, colour, strip, only=("+z", "-y"))


def ground_shop(sign=SIGN_GREEN, paint=SHOP_PAINT, kind="window", door_type="ShopDoorGreen", upper=None):
    """A shopfront bay. kind: window (display glazing over a panelled bulkhead, transom lights),
    door (the shop's door between sidelights) or gate (a roll-down gate, closed). upper: a window
    (x0, x1, y0, y1, frame colour) in the wall over the shopfront (a taller ground floor)."""
    def build(wall, trim, glass):
        shop_front(wall, trim, sign, paint, [upper[:4]] if upper else ())
        if upper:
            window(wall, trim, glass, *upper[:4], upper[4], (2, 1), stone=upper[5] if len(upper) > 5 else BROWNSTONE)
        x0, x1, zg = 0.12, W - 0.12, -0.20
        if kind == "gate":
            # The roll-down curtain is a door object (RollGate): the module keeps its guides and hood.
            top = 2.72
            door("RollGate", x0 + 0.04, 0.0, -0.02, x1 - x0 - 0.08, top, "up")
            if LOD == 2:
                return
            for a, b, inner in ((x0, x0 + 0.05, "+x"), (x1 - 0.05, x1, "-x")):                           # guides
                box(trim, a, b, 0.0, top, -0.07, -0.015, GATE, "metal", only=("+z", inner))
            box(trim, x0, x1, top, 2.98, -0.16, 0.06, GATE, "metal", only=("+z", "-y"), bevel=0.01)      # hood
            return
        if LOD == 2:
            box(wall, x0, x1, 0.0, 0.55, zg - 0.01, zg, paint, only=("+z",))
            box(wall, x0, x1, 0.55, 2.98, zg - 0.01, zg, FAR_GLASS, only=("+z",))
            return
        frame = 0.05
        if kind == "door":
            # Sidelights over panels each side of a glazed door set further back.
            dx0, dx1, zd = W / 2 - 0.45, W / 2 + 0.45, -0.30
            for a, b in ((x0, dx0), (dx1, x1)):
                panel(trim, a, b, 0.0, 0.55, zg, paint)
                box(trim, a, b, 0.55, 0.60, zg - 0.02, zg + 0.04, paint, "wood", only=("+z", "+y", "-y"))
                box(trim, a, a + frame, 0.60, 2.60, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "+x", "-x"))
                box(trim, b - frame, b, 0.60, 2.60, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "+x", "-x"))
                box(glass, a + frame, b - frame, 0.60, 2.60, zg - 0.02, zg - 0.01, VISION, only=("+z",))
            for x, face in ((dx0, "+x"), (dx1, "-x")):                                    # the recess's cheeks
                box(trim, x - 0.01, x + 0.01, 0.0, 2.60, zd, zg, paint, "wood", only=(face,))
            box(trim, dx0, dx1, 2.15, 2.21, zd - 0.03, zd + 0.02, paint, "wood", only=("+z", "-y", "+y"))
            box(glass, dx0, dx1, 2.21, 2.60, zd - 0.02, zd - 0.01, VISION, only=("+z",))
            box(trim, dx0, dx1, 2.21, 2.60, zd - 0.02, zg, paint, "wood", only=("-y",))   # the recess's head
            box(trim, dx0, dx1, -0.02, 0.0, zd, zg, STEP_STONE, "stone", only=("+y",))
            # The jambs; the glazed leaf is a door object (ShopDoorGreen), hinged on the left.
            lx0, lx1 = dx0 + 0.03, dx1 - 0.03
            box(trim, dx0, lx0, 0.0, 2.15, zd - 0.03, zd + 0.02, paint, "wood", only=("+z", "+x"))
            box(trim, lx1, dx1, 0.0, 2.15, zd - 0.03, zd + 0.02, paint, "wood", only=("+z", "-x"))
            door(door_type, lx0, 0.0, zd, lx1 - lx0, 2.15, "left")
        else:
            # Bulkhead: a base board and two framed panels; the window's ledge on it.
            box(trim, x0, x1, 0.0, 0.10, zg, zg + 0.03, paint, "wood", only=("+z", "+y"))
            middle = (x0 + x1) / 2
            panel(trim, x0, middle, 0.10, 0.50, zg, paint)
            panel(trim, middle, x1, 0.10, 0.50, zg, paint)
            box(trim, x0, x1, 0.50, 0.56, zg - 0.02, zg + 0.06, paint, "wood", only=("+z", "+y", "-y"), bevel=0.008)
            box(trim, x0, x0 + frame, 0.56, 2.60, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "+x"))
            box(trim, x1 - frame, x1, 0.56, 2.60, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "-x"))
            box(trim, x0 + frame, x1 - frame, 2.55, 2.60, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "-y"))
            box(glass, x0 + frame, x1 - frame, 0.56, 2.55, zg - 0.02, zg - 0.01, VISION, only=("+z",))
        # Transom bar and lights.
        box(trim, x0, x1, 2.60, 2.68, zg - 0.03, zg + 0.07, paint, "wood", only=("+z", "+y", "-y"), bevel=0.01)
        box(trim, x0, x1, 2.94, 2.98, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "-y"))
        lights = 3
        for i in range(lights + 1):
            x = x0 + (x1 - x0) * i / lights
            a, b = max(x0, x - 0.02), min(x1, x + 0.02)
            box(trim, a, b, 2.68, 2.94, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "-x", "+x"))
        for i in range(lights):
            a = x0 + (x1 - x0) * i / lights + 0.02
            b = x0 + (x1 - x0) * (i + 1) / lights - 0.02
            box(glass, a, b, 2.68, 2.94, zg - 0.02, zg - 0.01, VISION, only=("+z",))
    return build


def ground_entrance(wall, trim, glass):
    """The residential entrance: a stoop of three steps between low cheek walls with iron
    railings, a brownstone surround with a hood, a pair of glazed doors under a transom."""
    x0, x1 = 0.45, 1.45
    wall_body(wall, W, G, [(x0, x1, 0.0, 3.0)], reveal=0.22)
    rise, run = RAISE / 3, 0.30
    if LOD == 2:
        for k in range(3):
            box(wall, 0.40, 1.50, 0.0, rise * (3 - k), k * run, (k + 1) * run, STEP_STONE, skip=("-y", "-z"))
        box(wall, x0, x1, 0.0, RAISE, -0.26, 0.0, STEP_STONE, only=("+y",))
        box(wall, 0.31, x0, RAISE, 3.0, 0.0, 0.08, BROWNSTONE, skip=("-z", "-y"))
        box(wall, x1, 1.59, RAISE, 3.0, 0.0, 0.08, BROWNSTONE, skip=("-z", "-y"))
        box(wall, 0.27, 1.63, 3.0, 3.24, 0.0, 0.14, BROWNSTONE, skip=("-z",))
        for a, b in ((0.27, 0.40), (1.50, 1.63)):
            box(wall, a, b, 0.0, 0.60, 0.0, 0.90, BROWNSTONE, skip=("-y", "-z"))
        return
    # The stoop: treads with nosings, cut as one section.
    section = [(0.0, 0.0), (0.90, 0.0)]
    for k in range(3):
        z = 0.90 - k * run
        y = rise * (k + 1)
        if LOD == 0:
            section += [(z - 0.02, y - 0.045), (z, y - 0.045), (z, y)]
        else:
            section += [(z - 0.02, y)]
    section += [(0.0, RAISE)]
    prism(trim, section, 0.40, 1.50, "x", STEP_STONE, "stone", caps=(False, False),
          skip_edges=(0, len(section) - 1))
    box(trim, x0, x1, 0.0, RAISE, -0.30, 0.0, STEP_STONE, "stone", only=("+y",))            # the threshold
    # Cheek walls, their tops sloping with the steps.
    cheek = [(0.0, 0.0), (0.90, 0.0), (0.90, 0.30), (0.30, 0.72), (0.0, 0.72)]
    for a, b in ((0.27, 0.40), (1.50, 1.63)):
        prism(trim, cheek, a, b, "x", BROWNSTONE, "stone", skip_edges=(0, 4), bevel=0.012)
        centre = (a + b) / 2
        railing_run(trim, (centre, 0.84), (centre, 0.30), 0.30 + 0.06 * 0.7, 0.72)
        railing_run(trim, (centre, 0.30), (centre, 0.03), 0.72, 0.72)
        if LOD < 2:   # newel post with a cap
            box(trim, centre - 0.03, centre + 0.03, 0.30, 1.30, 0.81, 0.87, IRON, "iron", skip=("-y",), bevel=0.006)
            if LOD == 0:
                box(trim, centre - 0.045, centre + 0.045, 1.30, 1.34, 0.795, 0.885, IRON, "iron", bevel=0.01)
                cylinder(trim, (centre, 1.34, 0.84), "y", 0.035, 0.07, 8, IRON, "iron", radius_top=0.0)
    # The surround: pilasters on plinths, an entablature with a hood.
    for a, b in ((0.31, x0), (x1, 1.59)):
        box(trim, a, b, RAISE, 3.0, 0.0, 0.08, BROWNSTONE, "stone", skip=("-z", "-y", "+y"), bevel=0.01)
        if LOD == 0:
            box(trim, a - 0.015, b + 0.015, RAISE, 0.95, 0.0, 0.10, BROWNSTONE, "stone", skip=("-z", "-y"), bevel=0.01)
            box(trim, a - 0.015, b + 0.015, 2.86, 3.0, 0.0, 0.10, BROWNSTONE, "stone", skip=("-z", "+y"), bevel=0.01)
    hood = ([(0.0, 3.0), (0.09, 3.0), (0.09, 3.12), (0.11, 3.14), (0.11, 3.16), (0.17, 3.18), (0.18, 3.21),
             (0.18, 3.24), (0.0, 3.27)] if LOD == 0 else [(0.0, 3.0), (0.09, 3.0), (0.09, 3.14), (0.18, 3.19),
                                                          (0.18, 3.24), (0.0, 3.27)])
    prism(trim, hood, 0.27, 1.63, "x", BROWNSTONE, "stone", skip_edges=(len(hood) - 1,))
    # The doorway: a frame and a transom; its two leaves (a light over a raised panel) are door
    # objects (PanelGlazedRed), hinged at the jambs.
    zd, frame = -0.25, 0.05
    box(trim, x0, x0 + frame, RAISE, 3.0, zd - 0.05, zd + 0.03, SHOP_PAINT, "wood", only=("+z", "+x"))
    box(trim, x1 - frame, x1, RAISE, 3.0, zd - 0.05, zd + 0.03, SHOP_PAINT, "wood", only=("+z", "-x"))
    box(trim, x0 + frame, x1 - frame, 2.95, 3.0, zd - 0.05, zd + 0.03, SHOP_PAINT, "wood", only=("+z", "-y"))
    box(trim, x0 + frame, x1 - frame, 2.60, 2.66, zd - 0.05, zd + 0.05, SHOP_PAINT, "wood", only=("+z", "+y", "-y"))
    box(glass, x0 + frame, x1 - frame, 2.66, 2.95, zd - 0.03, zd - 0.02, VISION, only=("+z",))
    leaf = (x1 - x0) / 2 - frame - 0.004
    door("PanelGlazedRed", x0 + frame, RAISE + 0.02, zd, leaf, 2.60 - RAISE - 0.02, "left")
    door("PanelGlazedRed", x1 - frame, RAISE + 0.02, zd, leaf, 2.60 - RAISE - 0.02, "right")


def fire_escape(ladder=False):
    """A fire-escape balcony over two bays at a floor line: a slatted platform on brackets, a
    picket railing, and the stair down to the balcony below (ladder: a drop ladder instead,
    for the lowest balcony)."""
    def build(wall, trim, glass):
        w = 2 * W
        a, b = 0.25, w - 0.25
        hatch = (2.15, 3.12, 0.34, 0.88)
        if LOD > 0:
            box(trim, a, b, -0.04, 0.02, 0.0, 1.0, IRON, "iron")
        else:
            for z0, z1 in ((0.96, 1.0), (0.0, 0.04)):
                box(trim, a, b, -0.05, 0.02, z0, z1, IRON, "iron", skip=("-x", "+x"))
            for x0, x1 in ((a, a + 0.04), (b - 0.04, b)):
                box(trim, x0, x1, -0.05, 0.02, 0.04, 0.96, IRON, "iron", skip=("-z", "+z"))
            x = a + 0.085
            while x < b - 0.06:
                cut = hatch[0] - 0.03 < x < hatch[1] + 0.03
                for z0, z1 in (((0.04, hatch[2]), (hatch[3], 0.96)) if cut else ((0.04, 0.96),)):
                    box(trim, x - 0.022, x + 0.022, 0.0, 0.012, z0, z1, IRON, "iron", skip=("-z", "+z"))
                x += 0.075
            for z in (hatch[2], hatch[3]):                                    # the hatch's trimmers
                box(trim, hatch[0] - 0.05, hatch[1] + 0.05, -0.03, 0.012, z - 0.015, z + 0.015, IRON, "iron")
        if LOD < 2:
            for x in (a + 0.02, w / 2, b - 0.02):                              # brackets back to the wall
                beam(trim, (x, -0.05, 0.94), (x, -0.78, 0.02), 0.03, 0.03, IRON, "iron", up=(1, 0, 0))
        # Railing: posts, top and bottom rails, pickets.
        runs = [((a + 0.015, 0.98), (b - 0.015, 0.98)), ((a + 0.015, 0.0), (a + 0.015, 0.98)),
                ((b - 0.015, 0.0), (b - 0.015, 0.98))]
        for (xa, za), (xb, zb) in runs:
            for y, size in ((0.935, 0.03), (0.11, 0.022)):
                if LOD == 2 and y < 0.5:
                    continue
                beam(trim, (xa, y, za), (xb, y, zb), size, size * 0.8, IRON, "iron")
            if LOD < 2:     # pickets (every other one at the reduced level: it keeps a quarter of the first)
                length = math.hypot(xb - xa, zb - za)
                count = max(1, round(length / (0.11 if LOD == 0 else 0.22)))
                for i in range(1, count):
                    t = i / count
                    x, z = xa + (xb - xa) * t, za + (zb - za) * t
                    box(trim, x - 0.006, x + 0.006, 0.12, 0.92, z - 0.006, z + 0.006, IRON, "iron", skip=("-y", "+y"))
        if LOD < 2:
            posts = [(a + 0.015, 0.98), (a + 0.84, 0.98), (w / 2, 0.98), (b - 0.84, 0.98), (b - 0.015, 0.98),
                     (a + 0.015, 0.02), (b - 0.015, 0.02)]
            for x, z in posts:
                box(trim, x - 0.015, x + 0.015, 0.0, 0.95, z - 0.015, z + 0.015, IRON, "iron", skip=("-y",))
        if ladder:
            # Drop ladder through the hatch: rails from above the balcony down, rungs every 30 cm.
            x, low, high = 2.62, -2.30, 0.95
            for z in (0.42, 0.80):
                box(trim, x - 0.006, x + 0.006, low, high, z - 0.025, z + 0.025, IRON, "iron")
            if LOD < 2:
                y = low + 0.15
                while y < high - 0.05:
                    beam(trim, (x, y, 0.42), (x, y, 0.80), 0.016, 0.016, IRON, "iron")
                    y += 0.30
            return
        # The stair down to the balcony below.
        top, bottom = Vector((2.95, -0.02, 0.0)), Vector((0.98, -F + 0.11, 0.0))
        if LOD == 2:
            beam(trim, top + Vector((0, 0, 0.61)), bottom + Vector((0, 0, 0.61)), 0.48, 0.05, IRON, "iron")
            return
        for z in (0.38, 0.84):
            offset = Vector((0, 0, z))
            beam(trim, top + offset, bottom + offset, 0.016, 0.15, IRON, "iron", ends=True)
            beam(trim, top + offset + Vector((0, 0.82, 0)), bottom + offset + Vector((0, 0.82, 0)), 0.025, 0.025,
                 IRON, "iron")
            for t in (0.06, 0.5, 0.94):
                foot = top.lerp(bottom, t) + offset
                beam(trim, foot, foot + Vector((0, 0.82, 0)), 0.016, 0.016, IRON, "iron", up=(1, 0, 0))
        treads = 13
        if LOD == 0:
            for k in range(treads):
                p = top.lerp(bottom, (k + 0.5) / treads)
                box(trim, p.x - 0.085, p.x + 0.085, p.y - 0.008, p.y + 0.008, 0.388, 0.832, IRON, "iron",
                    skip=("-z", "+z"))
        else:
            beam(trim, top + Vector((0, -0.04, 0.61)), bottom + Vector((0, -0.04, 0.61)), 0.44, 0.02, IRON, "iron")
    return build


def water_tank(wall, trim, glass):
    """A wooden water tank on a steel stand: staves, iron hoops, a conical roof, a ladder."""
    radius, base, top = 1.36, 2.42, 5.40
    sides = (24, 16, 10)[LOD]
    for x, z in ((-1.1, -1.1), (1.1, -1.1), (1.1, 1.1), (-1.1, 1.1)):
        box(trim, x - 0.08, x + 0.08, 0.0, 2.16, z - 0.08, z + 0.08, IRON, "iron", skip=("-y", "+y"))
        if LOD == 0:
            box(trim, x - 0.14, x + 0.14, 0.0, 0.03, z - 0.14, z + 0.14, IRON, "iron", skip=("-y",))
    if LOD < 2:
        for s in (-1.1, 1.1):                                    # cross bracing on the four sides
            for p, q in (((-1.1, 0.2, s), (1.1, 2.0, s)), ((1.1, 0.2, s), (-1.1, 2.0, s)),
                         ((s, 0.2, -1.1), (s, 2.0, 1.1)), ((s, 0.2, 1.1), (s, 2.0, -1.1))):
                beam(trim, p, q, 0.035, 0.035, IRON, "iron")
        for s in (-1.1, 1.1):                                    # the stand's beams
            box(trim, -1.45, 1.45, 2.16, 2.32, s - 0.07, s + 0.07, IRON, "iron")
        for x in (-1.2, -0.6, 0.0, 0.6, 1.2):                    # joists under the tank
            box(trim, x - 0.05, x + 0.05, 2.32, 2.42, -1.42, 1.42, TANK_WOOD, "planks")
    else:
        box(trim, -1.45, 1.45, 2.16, 2.42, -1.45, 1.45, IRON, "iron")
    cylinder(trim, (0, base, 0), "y", radius, top - base, sides, TANK_WOOD, "planks", caps=(True, False))
    hoops = {0: 8, 1: 4, 2: 0}[LOD]
    for i in range(hoops):
        y = base + 0.12 + (top - base - 0.3) * (i / max(1, hoops - 1)) ** 1.25
        cylinder(trim, (0, y, 0), "y", radius + 0.012, 0.035, sides, IRON, "iron", caps=(False, False), udir=None)
    cylinder(trim, (0, top, 0), "y", radius + 0.10, 0.74, sides, TANK_ROOF, "metal", caps=(True, False),
             radius_top=0.0)
    if LOD == 0:
        cylinder(trim, (0, top + 0.70, 0), "y", 0.05, 0.10, 8, IRON, "iron")
        for x in (-0.2, 0.2):                                    # ladder up the side
            box(trim, x - 0.015, x + 0.015, 2.42, 5.55, radius + 0.06, radius + 0.085, IRON, "iron")
        y = 2.6
        while y < 5.5:
            beam(trim, (-0.2, y, radius + 0.072), (0.2, y, radius + 0.072), 0.016, 0.016, IRON, "iron")
            y += 0.3


def bulkhead(wall, trim, glass):
    """The stair bulkhead: a brick box with a roof sloping to the back over the stair, a steel door."""
    section = [(-1.6, 0.0), (1.6, 0.0), (1.6, 2.58), (-1.6, 1.50)]
    prism(wall, section, -1.3, 1.3, "x", BRICK_BROWN, skip_edges=(0, 1, 2), alpha=1.0)
    # The front (z 1.6) round the doorway.
    for x0, x1, y0 in ((-1.3, -0.44, 0.0), (0.44, 1.3, 0.0), (-0.44, 0.44, 2.06)):
        box(wall, x0, x1, y0, 2.58, 1.3, 1.6, BRICK_BROWN, only=("+z",), alpha=1.0)
    roof = [(1.67, 2.60), (1.67, 2.74), (-1.70, 1.60), (-1.70, 1.46)]
    prism(trim, roof, -1.4, 1.4, "x", TAR, "metal")
    if LOD == 2:
        box(trim, -0.45, 0.45, 0.0, 2.05, 1.6, 1.62, IRON, "metal", only=("+z",))
        return
    # The frame round the doorway; the steel leaf is a door object (SteelGrey), hinged on the left.
    for x0, x1 in ((-0.52, -0.44), (0.44, 0.52)):
        box(trim, x0, x1, 0.0, 2.14, 1.6, 1.64, IRON, "metal", skip=("-z", "-y"))
    box(trim, -0.44, 0.44, 2.06, 2.14, 1.6, 1.64, IRON, "metal", skip=("-z", "-x", "+x"))
    dark = (0.06, 0.06, 0.06)                                                    # the stair head inside
    box(trim, -0.44, 0.44, 0.0, 2.06, 1.0, 1.1, dark, "stone", only=("+z",))
    box(trim, -0.52, -0.44, 0.0, 2.06, 1.1, 1.6, dark, "stone", only=("+x",))
    box(trim, 0.44, 0.52, 0.0, 2.06, 1.1, 1.6, dark, "stone", only=("-x",))
    box(trim, -0.44, 0.44, 2.06, 2.14, 1.1, 1.6, dark, "stone", only=("-y",))
    door("SteelGrey", -0.44, 0.03, 1.645, 0.88, 2.03, "left")
    if LOD == 0:
        box(trim, -1.40, 1.40, 2.56, 2.62, 1.67, 1.70, IRON, "metal")       # the roof's edge flashing


def chimney(wall, trim, glass):
    """A brick chimney stack with a corbelled head, a stone cap and two clay pots (new in this kit)."""
    box(wall, -0.30, 0.30, 0.0, 1.90, -0.45, 0.45, BRICK_BROWN, skip=("-y", "+y"), alpha=1.0)
    if LOD < 2:
        box(wall, -0.34, 0.34, 1.90, 2.00, -0.49, 0.49, BRICK_BROWN, skip=("+y",), alpha=1.0)
        box(wall, -0.38, 0.38, 2.00, 2.10, -0.53, 0.53, BRICK_BROWN, skip=("+y",), alpha=1.0)
    else:
        box(wall, -0.36, 0.36, 1.90, 2.10, -0.51, 0.51, BRICK_BROWN, skip=("+y",), alpha=1.0)
    box(trim, -0.41, 0.41, 2.10, 2.18, -0.56, 0.56, STEP_STONE, "stone", bevel=0.012)
    if LOD < 2:
        for z in (-0.22, 0.22):
            cylinder(trim, (0, 2.18, z), "y", 0.12, 0.38, 10 if LOD == 0 else 6, TERRACOTTA, "stone",
                     radius_top=0.10)


def core(top=False, w=2.6, d=5.6):
    """core.stair / core.top (interior): the generated kit's stair core (w wide, d deep), as it
    is (plain colours)."""
    def build(wall, trim, glass):
        T, L, door = 0.15, 1.2, 0.55
        box(wall, 0.0, w / 2 - door, 0.0, F, -T, 0.0, CORE_WALL)
        box(wall, w / 2 + door, w, 0.0, F, -T, 0.0, CORE_WALL)
        box(wall, w / 2 - door, w / 2 + door, 2.1, F, -T, 0.0, CORE_WALL)
        box(wall, 0.0, w, 0.0, F, -d, -d + T, CORE_WALL)
        box(wall, 0.0, T, 0.0, F, -d + T, -T, CORE_WALL)
        box(wall, w - T, w, 0.0, F, -d + T, -T, CORE_WALL)
        if top:
            box(wall, T, w - T, -0.2, 0.0, -d + T, -T, STAIR)
            return
        box(wall, T, w - T, -0.2, 0.0, -T - L, -T, STAIR)
        box(wall, T, w - T, F / 2 - 0.2, F / 2, -d + T, -d + T + L, STAIR)
        front, back = -T - L, -d + T + L
        steps = max(4, round(F / 2 / 0.18))
        rise, run = F / 2 / steps, (front - back) / steps
        for k in range(steps):
            box(wall, T, w / 2, k * rise, (k + 1) * rise, front - (k + 1) * run, front - k * run, STAIR, skip=("-y",))
            box(wall, w / 2, w - T, F / 2 + k * rise, F / 2 + (k + 1) * rise, back + k * run, back + (k + 1) * run,
                STAIR, skip=("-y",))
    return build


GENERATED_MODULES = "Assets/Buildings/Kits/BrickTenement/Modules/"
GENERATED_ROOF = "Assets/Buildings/Props/Roof/"

# stem: (builder, role, the module's height (glass rooms), the generated mesh it replaces, folder, levels)
MODULES = {
    "floor_window": (floor_window(FRAME_GREEN), "floor.window", F, GENERATED_MODULES, "Modules"),
    "floor_window__white_sash": (floor_window(FRAME_WHITE), "floor.window", F, GENERATED_MODULES, "Modules"),
    "floor_window__six_over_six": (floor_window(FRAME_WHITE, (3, 2)), "floor.window", F, GENERATED_MODULES,
                                   "Modules"),
    "floor_window__two_over_two": (floor_window(FRAME_BROWN, (2, 1)), "floor.window", F, None, "Modules"),
    "floor_blind": (floor_blind, "floor.blind", F, GENERATED_MODULES, "Modules"),
    "ground_shop": (ground_shop(SIGN_GREEN, SHOP_PAINT), "ground.shop", G, GENERATED_MODULES, "Modules"),
    "ground_shop__red_sign": (ground_shop(SIGN_RED, (0.20, 0.07, 0.05)), "ground.shop", G, GENERATED_MODULES,
                              "Modules"),
    "ground_shop__blue_sign": (ground_shop(SIGN_BLUE, (0.07, 0.09, 0.16)), "ground.shop", G, GENERATED_MODULES,
                               "Modules"),
    "ground_shop__door": (ground_shop(SIGN_GREEN, SHOP_PAINT, "door"), "ground.shop", G, None, "Modules"),
    "ground_shop__gate": (ground_shop(SIGN_RED, (0.20, 0.07, 0.05), "gate"), "ground.shop", G, None, "Modules"),
    "ground_entrance": (ground_entrance, "ground.entrance", G, GENERATED_MODULES, "Modules"),
    "ground_window": (ground_window, "ground.window", G, GENERATED_MODULES, "Modules"),
    "ground_service": (ground_service(BRICK), "ground.service", G, None, "Modules"),
    "crown_cornice": (crown_cornice(CORNICE), "crown.cornice", C, GENERATED_MODULES, "Modules"),
    "crown_cornice__painted_green": (crown_cornice(CORNICE_GREEN), "crown.cornice", C, GENERATED_MODULES,
                                     "Modules"),
    "crown_corner": (crown_corner, "crown.corner", C, GENERATED_MODULES, "Modules"),
    "corner_outer": (corner_outer, "corner.outer", 1.0, GENERATED_MODULES, "Modules"),
    "corner_inner": (corner_inner, "corner.inner", 1.0, GENERATED_MODULES, "Modules"),
    "overlay_fire_escape": (fire_escape(), "overlay.fire_escape", F, GENERATED_MODULES, "Modules"),
    "overlay_fire_escape__ladder": (fire_escape(True), "overlay.fire_escape", F, None, "Modules"),
    "core_stair": (core(), "core.stair", F, GENERATED_MODULES, "Modules"),
    "core_top": (core(True), "core.top", F, GENERATED_MODULES, "Modules"),
    "water_tank": (water_tank, "roof.water_tank", 1.0, GENERATED_ROOF, "Props/Roof"),
    "bulkhead": (bulkhead, "roof.bulkhead", 1.0, GENERATED_ROOF, "Props/Roof"),
    "chimney": (chimney, "roof.chimney", 1.0, None, "Props/Roof"),
}
# Modules whose flat last level keeps a trim part (they have no wall body to carry it).
TRIM_ONLY = {"overlay_fire_escape", "overlay_fire_escape__ladder", "water_tank", "crown_corner"}
# Modules with one level whatever their triangles (plain boxes, the interior's stair core).
SINGLE_LEVEL = {"floor_blind", "corner_outer", "corner_inner", "core_stair", "core_top"}


class KitSpec:
    """What model() builds: a kit's name, grid, module table (stem: (builder, role, height of
    its glass rooms, the generated folder its mesh replaces or None, output folder)), the
    modules without a wall body and those kept at one level."""
    def __init__(self, name, replaces, grid, modules, trim_only, single_level, blend):
        self.name, self.replaces, self.grid, self.modules = name, replaces, grid, modules
        self.trim_only, self.single_level, self.blend = set(trim_only), set(single_level), blend


TENEMENT = KitSpec("Brick tenement walk-up (modelled)", "Assets/Buildings/Kits/BrickTenement/kit.json",
                   {"bay": W, "ground": G, "floor": F, "crown": C, "firstFloorRaise": RAISE, "wall": WALL,
                    "crownDepth": CROWN_DEPTH, "pierHalf": PIER_HALF},
                   MODULES, TRIM_ONLY, SINGLE_LEVEL, "kit_tenement.blend")
SPEC = TENEMENT


def build_module(stem, level):
    global LOD, ROOM, RNG
    builder, _, height, _, _ = SPEC.modules[stem]
    LOD = level
    ROOM = (W * SPEC.grid.get("roomBays", 1), height)       # a tower's rooms span two bays
    RNG = random.Random(stem.split("__")[0])
    DOORS.clear()
    wall, trim, glass = Part("wall"), Part("trim"), Part("glass")
    builder(wall, wall if level == 2 and stem not in SPEC.trim_only else trim, glass)
    if stem in SPEC.trim_only:
        # No wall body: the trim is the module's own mesh. Vertex alpha 0, so it draws right on
        # the kit's wall material too (which textures alpha-1 faces); the trim material ignores it.
        trim.colour = [(c[0], c[1], c[2], 0.0) for c in trim.colour]
    return wall, trim, glass


def triangles_of(part):
    return sum(len(face) - 2 for face in part.faces)


# --- Blender objects and export --------------------------------------------------------------

def to_blender(p):
    return (p[0], -p[2], p[1])


def make_object(name, part, collection):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([to_blender(v) for v in part.verts], [], part.faces)
    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
    # Both layers looked up after both exist: adding an attribute can move the others' storage
    # (Blender 4.5), leaving an earlier handle writing into the wrong layer.
    mesh.uv_layers.new(name="UVMap")
    mesh.color_attributes.new("Col", "FLOAT_COLOR", "CORNER")
    uv, colour = mesh.uv_layers["UVMap"], mesh.color_attributes["Col"]
    normals = []
    for polygon in mesh.polygons:
        face = polygon.index
        for k, loop in enumerate(polygon.loop_indices):
            u, v = part.uv[face][k]
            uv.data[loop].uv = (u, 1.0 - v)
            colour.data[loop].color = part.colour[face]
            normals.append(to_blender(part.normal[face][k]))
    mesh.normals_split_custom_set(normals)
    mesh["kit_part"] = part.kind
    obj = bpy.data.objects.new(name, mesh)
    collection.objects.link(obj)
    return obj


def export_object(obj, path):
    """The object as a native .mesh in the module frame; returns triangles and bounds."""
    mesh = obj.data
    mesh.calc_loop_triangles()
    count = len(mesh.loops)
    co = np.zeros(len(mesh.vertices) * 3)
    mesh.vertices.foreach_get("co", co)
    co = co.reshape(-1, 3)
    loop_vertex = np.zeros(count, dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_vertex)
    normals = np.zeros(count * 3)
    mesh.corner_normals.foreach_get("vector", normals)
    normals = normals.reshape(-1, 3)
    uvs = np.zeros(count * 2)
    mesh.uv_layers.active.data.foreach_get("uv", uvs)
    uvs = uvs.reshape(-1, 2)
    colours = np.zeros(count * 4)
    mesh.color_attributes["Col"].data.foreach_get("color", colours)
    colours = colours.reshape(-1, 4)
    triangles = np.zeros(len(mesh.loop_triangles) * 3, dtype=np.int64)
    mesh.loop_triangles.foreach_get("loops", triangles)
    p, n = co[loop_vertex], wa.normalize(normals)
    # Blender (x, y, z) -> module frame (x, z, -y): a rotation, the winding stays.
    p = np.stack([p[:, 0], p[:, 2], -p[:, 1]], axis=1)
    n = np.stack([n[:, 0], n[:, 2], -n[:, 1]], axis=1)
    uv = np.stack([uvs[:, 0], 1.0 - uvs[:, 1]], axis=1)
    rows = np.round(np.concatenate([p, n, uv, colours], axis=1), 5)
    unique, inverse = np.unique(rows, axis=0, return_inverse=True)
    inverse = inverse.reshape(-1)
    tris = inverse[triangles].reshape(-1, 3)
    tris = tris[(tris[:, 0] != tris[:, 1]) & (tris[:, 1] != tris[:, 2]) & (tris[:, 0] != tris[:, 2])]
    mb = wa.MeshBuilder()
    mb.p = [tuple(r) for r in unique[:, 0:3].tolist()]
    mb.n = [tuple(r) for r in unique[:, 3:6].tolist()]
    mb.uv = [tuple(r) for r in unique[:, 6:8].tolist()]
    mb.c = [tuple(r) for r in unique[:, 8:12].tolist()]
    mb.t = [None] * len(unique)
    mb.idx = [tuple(r) for r in tris.tolist()]
    mb.write_native(Path(path))
    return len(mb.idx), unique[:, 0:3].min(axis=0), unique[:, 0:3].max(axis=0)


def check_mesh(path):
    """Read a written mesh back: triangles wound with their normals. Returns the count that are not."""
    p, n, _, _, idx = wa.read_native_mesh(path)
    if not len(idx):
        return 0
    face = np.cross(p[idx[:, 1]] - p[idx[:, 0]], p[idx[:, 2]] - p[idx[:, 0]])
    mean = n[idx[:, 0]] + n[idx[:, 1]] + n[idx[:, 2]]
    return int(np.sum(np.sum(face * mean, axis=1) < -1e-9))


def level_plan(stem, counts, size):
    """Which built level each of the engine's two reduced slots shows (lod1, lod2), from the
    policy (tools/lod_policy.py, mass=True): one level -> (0, 0); two -> the reduced level at
    the far switch for a model the policy would give one level, at the near switch otherwise;
    three -> (1, 2)."""
    if stem in SPEC.single_level or counts[1] == counts[0]:
        return (0, 0)
    keep = lod_policy.keep_levels(counts, size, mass=True)
    if len(keep) == 1:
        return (0, 0)
    if len(keep) == 2:
        return (0, 1) if lod_policy.plan(counts[0], size).levels == 1 else (1, 1)
    return (1, 2)


def model(spec=None):
    global SPEC
    SPEC = spec or SPEC
    configure(SPEC.grid)
    out, work = Path(JOB["out"]), Path(JOB["work"])
    materials = JOB["materials"]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    grid = SPEC.grid
    manifest = {"kit": SPEC.name, "replaces": SPEC.replaces, "grid": grid,
                "frame": "x 0..bay across the facade, y up from the floor line, z out of the wall "
                         "(facade plane z = 0, wall body to -wall); pivot bottom left of the facade plane",
                "doorFrame": "doors: prefab, position (its pivot in the module frame: on the hinge axis at the "
                             "bottom of the leaf, in its outside face, closed), yaw (degrees about +y), hinge "
                             "(left: the leaf runs from the pivot along +x; right: along -x; up: a roll-down "
                             "gate, pivot bottom left; centre: revolving door wings, pivot on the drum's axis), "
                             "size (width, height)",
                "lodPolicy": "tools/lod_policy.py, mass=True: per module lodDistances (near, far); its parts' lods "
                             "are the meshes shown past each",
                "lodDistances": [round(v, 1) for v in lod_policy.distances(max(grid["bay"], grid["floor"]))],
                "materials": materials, "trimSheet": SHEET, "modules": {}}
    column = 0
    bad = 0
    written_files = set()
    # JOB "only": just these modules, merged into the kit's manifest as it stands; nothing else
    # is rewritten or removed (new modules beside a kit whose other meshes were reworked since).
    only = set(JOB.get("only") or [])
    for stem, (_, role, height, replaces, folder) in SPEC.modules.items():
        if only and stem not in only:
            continue
        collection = bpy.data.collections.new(stem)
        bpy.context.scene.collection.children.link(collection)
        entry = {"role": role, "replaces": (replaces + stem + ".mesh") if replaces else None, "parts": []}
        built = []
        doors = []
        for level in (0, 1, 2):
            built.append(build_module(stem, level))
            if level == 0:
                doors = [dict(d) for d in DOORS]
        glass_triangles = triangles_of(built[0][2])
        counts = [triangles_of(w) + triangles_of(t) + glass_triangles for w, t, _ in built]
        points = [v for part in built[0] for v in part.verts]
        low = np.array([min(p[a] for p in points) for a in range(3)]) if points else np.zeros(3)
        high = np.array([max(p[a] for p in points) for a in range(3)]) if points else np.zeros(3)
        size = float(max(high - low)) if points else 1.0
        slots = level_plan(stem, counts, size)
        for kind, index in (("wall", 0), ("trim", 1), ("glass", 2)):
            meshes = {}
            for level in sorted({0, *slots}):
                if kind == "glass" and level > 0:
                    continue
                part = built[level][index]
                if not part.faces:
                    meshes[level] = ""
                    continue
                suffix = {"wall": "", "trim": "_trim", "glass": "_glass"}[kind]
                if kind == "trim" and stem in SPEC.trim_only:
                    suffix = ""                      # the module's own mesh (<stem>.mesh)
                name = stem + suffix + (f"_lod{level}" if level else "")
                obj = make_object(name, part, collection)
                obj.location = (column * 5.0, level * 6.0, 0.0)
                path = out / folder / f"{name}.mesh"
                export_object(obj, path)
                bad += check_mesh(path)
                written_files.add(path.resolve())
                meshes[level] = wa.asset_path(path)
            if not meshes.get(0):
                continue
            entry["parts"].append({
                "part": kind, "material": materials[kind], "mesh": meshes[0],
                "lods": [meshes[level] for level in slots] if kind != "glass" else [],
                "triangles": [triangles_of(built[level][index]) if kind != "glass" else glass_triangles
                              for level in (0, *slots)]})
        entry["bounds"] = {"min": [round(float(v), 4) for v in low], "max": [round(float(v), 4) for v in high]}
        entry["trianglesPerLevel"] = [counts[0]] + [counts[level] for level in slots]
        entry["lodDistances"] = [round(v, 1) for v in lod_policy.distances(size)]
        if doors:
            entry["doors"] = doors
        manifest["modules"][stem] = entry
        print("MODULE", stem, entry["trianglesPerLevel"], "levels", slots, entry["bounds"],
              f"doors {len(doors)}" if doors else "")
        column += 1
    if only:
        known = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
        known["modules"].update(manifest["modules"])
        (out / "manifest.json").write_text(json.dumps(known, indent=1) + "\n", encoding="utf-8", newline="\n")
        print("BAD_WINDING", bad)
        return
    # Meshes an earlier run wrote and this one did not (levels the policy dropped).
    for folder in {folder for *_, folder in SPEC.modules.values()}:
        for old in (out / folder).glob("*.mesh"):
            if old.resolve() not in written_files:
                print("STALE removed", old.name)
                old.unlink()
    work.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(work / SPEC.blend))
    (out / "manifest.json").write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8", newline="\n")
    print("BAD_WINDING", bad)


# --- verification: sample buildings from the exported meshes, rendered ---------------------------

def load_mesh(path, cache={}):
    key = str(path)
    if key in cache:
        return cache[key]
    p, n, uv, c, idx = wa.read_native_mesh(path)
    mesh = bpy.data.meshes.new(Path(path).stem)
    mesh.from_pydata([to_blender(v) for v in p.tolist()], [], idx.tolist())
    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
    mesh.uv_layers.new(name="UVMap")
    mesh.color_attributes.new("Col", "FLOAT_COLOR", "CORNER")
    layer, colour = mesh.uv_layers["UVMap"], mesh.color_attributes["Col"]   # see make_object
    loop_vertex = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_vertex)
    flipped = np.stack([uv[:, 0], 1.0 - uv[:, 1]], axis=1)
    layer.data.foreach_set("uv", flipped[loop_vertex].reshape(-1))
    colour.data.foreach_set("color", c[loop_vertex].reshape(-1))
    normals = np.stack([n[:, 0], -n[:, 2], n[:, 1]], axis=1)
    mesh.normals_split_custom_set_from_vertices(normals.tolist())
    cache[key] = mesh
    return mesh


def node(tree, kind, **values):
    item = tree.nodes.new(kind)
    for key, value in values.items():
        setattr(item, key, value)
    return item


def grime(tree, links, colour_socket):
    """A stand-in for the engine's weathering (Material::weathering): world-space blotches and
    vertical streaks darkening the surface."""
    geometry = node(tree, "ShaderNodeNewGeometry")
    streak_map = node(tree, "ShaderNodeMapping")
    streak_map.inputs["Scale"].default_value = (2.2, 2.2, 0.09)
    links.new(geometry.outputs["Position"], streak_map.inputs["Vector"])
    streaks = node(tree, "ShaderNodeTexNoise")
    streaks.inputs["Scale"].default_value = 1.0
    streaks.inputs["Detail"].default_value = 3.0
    links.new(streak_map.outputs["Vector"], streaks.inputs["Vector"])
    blotch = node(tree, "ShaderNodeTexNoise")
    blotch.inputs["Scale"].default_value = 0.35
    blotch.inputs["Detail"].default_value = 5.0
    links.new(geometry.outputs["Position"], blotch.inputs["Vector"])
    total = node(tree, "ShaderNodeMath", operation="MULTIPLY")
    links.new(streaks.outputs[0], total.inputs[0])
    links.new(blotch.outputs[0], total.inputs[1])
    ramp = node(tree, "ShaderNodeMapRange")
    ramp.inputs["From Min"].default_value = 0.16
    ramp.inputs["From Max"].default_value = 0.36
    ramp.inputs["To Min"].default_value = 0.50
    ramp.inputs["To Max"].default_value = 1.0
    links.new(total.outputs[0], ramp.inputs["Value"])
    out = node(tree, "ShaderNodeVectorMath", operation="SCALE")
    links.new(colour_socket, out.inputs[0])
    links.new(ramp.outputs[0], out.inputs["Scale"])
    return out.outputs[0]


def wall_material(brick, tint, metres):
    """The kit material: the vertex colour, and where vertex alpha is 1 the brick projected in
    world space over it (the engine's triplanarScale 1.5 m, baseColorTextureTint)."""
    material = bpy.data.materials.new("kit_wall")
    material.use_nodes = True
    tree, links = material.node_tree, material.node_tree.links
    shader = tree.nodes["Principled BSDF"]
    attribute = node(tree, "ShaderNodeAttribute", attribute_name="Col")
    geometry = node(tree, "ShaderNodeNewGeometry")
    mapping = node(tree, "ShaderNodeMapping")
    mapping.inputs["Scale"].default_value = (1 / metres, 1 / metres, 1 / metres)
    links.new(geometry.outputs["Position"], mapping.inputs["Vector"])
    image = node(tree, "ShaderNodeTexImage", projection="BOX")
    image.projection_blend = 0.15
    image.image = bpy.data.images.load(brick)
    links.new(mapping.outputs["Vector"], image.inputs["Vector"])
    tinted = node(tree, "ShaderNodeVectorMath", operation="MULTIPLY")
    links.new(image.outputs["Color"], tinted.inputs[0])
    tinted.inputs[1].default_value = tint
    textured = node(tree, "ShaderNodeVectorMath", operation="MULTIPLY")
    links.new(tinted.outputs[0], textured.inputs[0])
    links.new(attribute.outputs["Color"], textured.inputs[1])
    mix = node(tree, "ShaderNodeMix", data_type="RGBA")
    links.new(attribute.outputs["Alpha"], mix.inputs[0])
    links.new(attribute.outputs["Color"], mix.inputs[6])
    links.new(textured.outputs[0], mix.inputs[7])
    links.new(grime(tree, links, mix.outputs[2]), shader.inputs["Base Color"])
    shader.inputs["Roughness"].default_value = 0.9
    bump = node(tree, "ShaderNodeBump")
    bump.inputs["Distance"].default_value = 0.012
    strength = node(tree, "ShaderNodeMath", operation="MULTIPLY")
    links.new(attribute.outputs["Alpha"], strength.inputs[0])
    strength.inputs[1].default_value = 0.6
    links.new(strength.outputs[0], bump.inputs["Strength"])
    links.new(image.outputs["Color"], bump.inputs["Height"])
    links.new(bump.outputs["Normal"], shader.inputs["Normal"])
    return material


def trim_material(sheet, scale=2.0):
    """The trim sheet: colour x vertex colour x scale (2: the sheet is neutral at 0.5; the engine
    material's texture tint times its base colour), normal, roughness."""
    material = bpy.data.materials.new("kit_trim")
    material.use_nodes = True
    tree, links = material.node_tree, material.node_tree.links
    shader = tree.nodes["Principled BSDF"]
    attribute = node(tree, "ShaderNodeAttribute", attribute_name="Col")
    image = node(tree, "ShaderNodeTexImage")
    image.image = bpy.data.images.load(sheet["color"])
    tinted = node(tree, "ShaderNodeVectorMath", operation="MULTIPLY")
    links.new(image.outputs["Color"], tinted.inputs[0])
    links.new(attribute.outputs["Color"], tinted.inputs[1])
    doubled = node(tree, "ShaderNodeVectorMath", operation="SCALE")
    links.new(tinted.outputs[0], doubled.inputs[0])
    doubled.inputs["Scale"].default_value = scale
    links.new(grime(tree, links, doubled.outputs[0]), shader.inputs["Base Color"])
    rough = node(tree, "ShaderNodeTexImage")
    rough.image = bpy.data.images.load(sheet["roughness"])
    rough.image.colorspace_settings.name = "Non-Color"
    links.new(rough.outputs["Color"], shader.inputs["Roughness"])
    normal = node(tree, "ShaderNodeTexImage")
    normal.image = bpy.data.images.load(sheet["normal"])
    normal.image.colorspace_settings.name = "Non-Color"
    normal_map = node(tree, "ShaderNodeNormalMap")
    links.new(normal.outputs["Color"], normal_map.inputs["Color"])
    links.new(normal_map.outputs["Normal"], shader.inputs["Normal"])
    return material


def glass_material():
    material = bpy.data.materials.new("kit_glass")
    material.use_nodes = True
    shader = material.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (0.012, 0.014, 0.016, 1)
    shader.inputs["Roughness"].default_value = 0.05
    return material


def plain_material(name, colour, roughness=0.9):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    shader = material.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (*colour, 1)
    shader.inputs["Roughness"].default_value = roughness
    return material


def verify():
    assets = Path(JOB["assets"])
    work = Path(JOB["work"])
    kind = JOB["kit"]                       # "modelled" or "generated"
    level = JOB.get("level", 0)             # the detail level shown (modelled kit)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    mats = {"wall": wall_material(JOB["brick"], tuple(JOB["brickTint"]), JOB["brickMetres"]), "glass": glass_material()}
    if kind == "modelled":
        mats["trim"] = trim_material(JOB["sheetImages"])
        manifest = json.loads((Path(JOB["out"]) / "manifest.json").read_text(encoding="utf-8"))
    generated = assets / "Buildings" / "Kits" / "BrickTenement" / "Modules"
    roof_props = assets / "Buildings" / "Props" / "Roof"

    def parts_of(stem):
        """(mesh path, material) of a module's parts at the first level."""
        if kind == "modelled":
            entry = manifest["modules"][stem]
            found = []
            for part in entry["parts"]:
                mesh = part["mesh"] if level == 0 or part["part"] == "glass" else part["lods"][level - 1]
                if mesh:
                    found.append((assets / mesh[len("Assets/"):], mats[part["part"]]))
            return found
        fallback = {"ground_shop__door": "ground_shop", "ground_shop__gate": "ground_shop__red_sign",
                    "floor_window__two_over_two": "floor_window__white_sash",
                    "overlay_fire_escape__ladder": "overlay_fire_escape", "chimney": None}
        stem = fallback.get(stem, stem)
        if stem is None:
            return []
        folder = roof_props if stem in ("water_tank", "bulkhead") else generated
        found = [(folder / f"{stem}.mesh", mats["wall"])]
        if (folder / f"{stem}_glass.mesh").exists():
            found.append((folder / f"{stem}_glass.mesh", mats["glass"]))
        return found

    def put(stem, x, y, level, yaw=0.0, scale=(1.0, 1.0, 1.0)):
        """A module at (x along the street, y back from the front, level up), turned by yaw."""
        for path, material in parts_of(stem):
            obj = bpy.data.objects.new(Path(path).stem, load_mesh(path))
            scene.collection.objects.link(obj)
            if not obj.data.materials:
                obj.data.materials.append(material)
            obj.location = (x, y, level)
            obj.rotation_euler = (0.0, 0.0, yaw)
            obj.scale = (scale[0], scale[2], scale[1])

    def building(x0, ground, floors, depth=11.0, windows="floor_window", cornice="crown_cornice"):
        columns = len(ground)
        width = columns * W
        top = G + (floors - 1) * F
        for c, stem in enumerate(ground):
            put(stem, x0 + c * W, 0.0, 0.0)
        for f in range(1, floors):
            for c in range(columns):
                put(windows[(c + f) % len(windows)] if isinstance(windows, list) else windows, x0 + c * W, 0.0,
                    G + (f - 1) * F)
        for c in range(columns):
            put(cornice, x0 + c * W, 0.0, top)
        entrance = ground.index("ground_entrance")
        start = 0 if entrance >= 2 else columns - 2
        for f in range(1, floors):
            put("overlay_fire_escape__ladder" if f == 1 else "overlay_fire_escape", x0 + start * W, 0.0,
                G + (f - 1) * F)
        height = top + C
        put("floor_blind", x0 + width, 0.0, 0.0, math.radians(90), (depth / W, height / F, 1.0))
        put("floor_blind", x0, depth, 0.0, math.radians(-90), (depth / W, height / F, 1.0))
        put("floor_blind", x0 + width, depth, 0.0, math.radians(180), (width / W, height / F, 1.0))
        for x in (x0, x0 + width):
            put("corner_outer", x, 0.0, 0.0, 0.0, (1.0, height, 1.0))
        put("crown_corner", x0 + width, 0.0, top, 0.0, (CROWN_DEPTH, 1.0, CROWN_DEPTH))
        put("crown_corner", x0, 0.0, top, 0.0, (-CROWN_DEPTH, 1.0, CROWN_DEPTH))
        roof = bpy.data.meshes.new("roof")
        roof.from_pydata([(x0, 0.0, top), (x0 + width, 0.0, top), (x0 + width, depth, top), (x0, depth, top)], [],
                         [[0, 1, 2, 3]])
        roof.materials.append(mats.setdefault("roof", plain_material("roof", TAR)))
        scene.collection.objects.link(bpy.data.objects.new("roof", roof))
        put("water_tank", x0 + width * 0.68, depth * 0.62, top, math.radians(20))
        put("bulkhead", x0 + width * 0.28, depth * 0.55, top, math.radians(180))
        put("chimney", x0 + 0.6, depth * 0.25, top)
        return width, top

    shops = ["ground_shop", "ground_shop__gate", "ground_entrance", "ground_shop__door", "ground_shop__blue_sign"]
    homes = ["ground_window", "ground_window", "ground_entrance", "ground_window"]
    width_a, top_a = building(0.0, shops, 5, windows="floor_window")
    width_b, top_b = building(width_a + 2.4, homes, 5,
                              windows="floor_window__two_over_two", cornice="crown_cornice__painted_green")
    xb = width_a + 2.4

    ground = bpy.data.meshes.new("ground")
    ground.from_pydata([(-60, -40, 0), (80, -40, 0), (80, 40, 0), (-60, 40, 0)], [], [[0, 1, 2, 3]])
    ground.materials.append(plain_material("sidewalk", (0.33, 0.32, 0.30)))
    scene.collection.objects.link(bpy.data.objects.new("ground", ground))

    scene.render.engine = "CYCLES"
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        preferences.compute_device_type = "OPTIX"
        preferences.get_devices()
        for device in preferences.devices:
            device.use = True
        scene.cycles.device = "GPU"
    except Exception:
        pass
    scene.cycles.samples = JOB.get("samples", 48)
    scene.cycles.use_denoising = True
    scene.view_settings.view_transform = "Standard"
    world = bpy.data.worlds.new("Sky")
    world.use_nodes = True
    background = world.node_tree.nodes["Background"]
    background.inputs[0].default_value = (0.62, 0.70, 0.82, 1)
    background.inputs[1].default_value = 1.1
    try:
        # A sky that pales to the horizon and a dark ground, so the glass has something to reflect.
        tree, links = world.node_tree, world.node_tree.links
        coordinate = node(tree, "ShaderNodeTexCoord")
        split = node(tree, "ShaderNodeSeparateXYZ")
        links.new(coordinate.outputs["Generated"], split.inputs[0])
        ramp = node(tree, "ShaderNodeValToRGB")
        ramp.color_ramp.elements[0].position = 0.47
        ramp.color_ramp.elements[0].color = (0.16, 0.15, 0.14, 1)
        ramp.color_ramp.elements[1].position = 0.50
        ramp.color_ramp.elements[1].color = (0.80, 0.84, 0.88, 1)
        top = ramp.color_ramp.elements.new(0.95)
        top.color = (0.33, 0.50, 0.82, 1)
        scaled = node(tree, "ShaderNodeMapRange")
        scaled.inputs["From Min"].default_value = -1.0
        scaled.inputs["From Max"].default_value = 1.0
        links.new(split.outputs["Z"], scaled.inputs["Value"])
        links.new(scaled.outputs[0], ramp.inputs[0])
        links.new(ramp.outputs[0], background.inputs[0])
    except Exception as error:
        print("plain sky:", error)
    scene.world = world
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 3.6
    sun.data.angle = math.radians(1.5)
    sun.rotation_euler = (math.radians(52), 0.0, math.radians(-38))   # from the street, left of the front
    scene.collection.objects.link(sun)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.clip_end = 500

    def shot(name, eye, target, lens, size=(1280, 1280)):
        camera.location = eye
        camera.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler()
        camera.data.lens = lens
        scene.render.resolution_x, scene.render.resolution_y = size
        scene.render.filepath = str(work / "renders" / (f"{kind}_{name}" + (f"_lod{level}" if level else "") + ".png"))
        bpy.ops.render.render(write_still=True)
        print("RENDER", scene.render.filepath)

    wanted = JOB.get("shots")
    middle_a, middle_b = width_a / 2, xb + width_b / 2
    height = top_a + C
    views = {
        "a_front": ((middle_a, -70.0, height * 0.5), (middle_a, 0.0, height * 0.5), 115, (1000, 1500)),
        "a_three_quarter": ((-9.0, -17.0, 1.7), (middle_a + 2.0, 0.0, height * 0.52), 24, (1400, 1100)),
        "a_window": ((3.5 * W + 1.3, -3.6, G + F + 1.3), (3.5 * W, 0.0, G + F + 1.75), 50, (1100, 1100)),
        "a_entrance": ((2.5 * W - 1.6, -5.2, 1.65), (2.5 * W, 0.0, 1.75), 35, (1100, 1100)),
        "a_shopfront": ((0.9 * W + 4.2, -6.2, 1.65), (1.0 * W, 0.0, 1.8), 30, (1300, 1000)),
        "a_cornice": ((middle_a - 4.0, -7.5, top_a - 5.5), (middle_a + 0.5, 0.0, top_a + 0.35), 50, (1300, 900)),
        "a_fire_escape": ((W - 4.2, -6.5, G + 0.2), (W + 0.4, 0.0, G + F * 1.2), 32, (1100, 1300)),
        "b_front": ((middle_b, -70.0, height * 0.5), (middle_b, 0.0, height * 0.5), 115, (900, 1500)),
        "b_entrance": ((xb + 2.5 * W + 2.4, -5.6, 1.65), (xb + 2.3 * W, 0.0, 1.9), 30, (1200, 1100)),
        "both_street": ((middle_a + 3.0, -26.0, 1.7), ((middle_a + middle_b) / 2, 0.0, height * 0.47), 26,
                        (1500, 1100)),
        "roof": ((middle_a + 9.0, -12.0, top_a + 9.0), (middle_a, 5.0, top_a + 1.5), 35, (1300, 900)),
    }
    for name, (eye, target, lens, size) in views.items():
        if wanted and name not in wanted:
            continue
        shot(name, eye, target, lens, size)
    if JOB.get("save"):
        bpy.ops.wm.save_as_mainfile(filepath=str(work / f"verify_{kind}.blend"))


def cards():
    """The far window cards (the kit's last distance level of its window and ground modules): each
    module's level 0 parts rendered straight on through an orthographic camera as their surface
    colour without light (Cycles' diffuse colour pass), alpha 0 where its glass is and where it
    is open (a doorway: its leaf is a door object of its own), one RGBA PNG a module. job "cards":
    {module stem: {"width", "height" (m: the card's x 0..width, up 0..height), "parts" (the parts
    rendered: wall, trim, glass)}}; "pixelsPerMetre": the render's scale (the tool stretches it to
    the atlas cell)."""
    assets, work = Path(JOB["assets"]), Path(JOB["work"])
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    holdout = bpy.data.materials.new("card_glass")
    holdout.use_nodes = True
    nodes = holdout.node_tree.nodes
    for item in list(nodes):
        nodes.remove(item)
    holdout.node_tree.links.new(nodes.new("ShaderNodeHoldout").outputs[0],
                                nodes.new("ShaderNodeOutputMaterial").inputs["Surface"])
    mats = {"wall": wall_material(JOB["brick"], tuple(JOB["brickTint"]), JOB["brickMetres"]),
            "trim": trim_material(JOB["sheetImages"], JOB.get("sheetScale", 2.0)),
            "glass": holdout}
    manifest = json.loads((Path(JOB["out"]) / "manifest.json").read_text(encoding="utf-8"))
    scene.render.engine = "CYCLES"
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        preferences.compute_device_type = "OPTIX"
        preferences.get_devices()
        for device in preferences.devices:
            device.use = True
        scene.cycles.device = "GPU"
    except Exception:
        pass
    scene.cycles.samples = JOB.get("samples", 32)
    scene.view_settings.view_transform = "Standard"
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_layers[0].use_pass_diffuse_color = True
    # The diffuse colour with the render's alpha (0 through the glass and the openings).
    if hasattr(scene, "compositing_node_group"):
        # Blender 5: the compositor is a node group with a group output.
        tree = bpy.data.node_groups.new("FarCards", "CompositorNodeTree")
        tree.interface.new_socket("Image", in_out="OUTPUT", socket_type="NodeSocketColor")
        scene.compositing_node_group = tree
        output = tree.nodes.new("NodeGroupOutput").inputs[0]
    else:
        scene.use_nodes = True
        tree = scene.node_tree
        for item in list(tree.nodes):
            tree.nodes.remove(item)
        output = tree.nodes.new("CompositorNodeComposite").inputs["Image"]
    layers = tree.nodes.new("CompositorNodeRLayers")
    alpha = tree.nodes.new("CompositorNodeSetAlpha")
    if hasattr(alpha, "mode"):
        alpha.mode = "REPLACE_ALPHA"
    elif "Type" in alpha.inputs:
        alpha.inputs["Type"].default_value = "Replace Alpha"
    # The pass's socket: "DiffCol" up to Blender 4, "Diffuse Color" in 5.2.
    diffuse = next((layers.outputs[name] for name in ("DiffCol", "Diffuse Color") if name in layers.outputs), None)
    if diffuse is None:
        raise SystemExit("no diffuse colour pass among " + ", ".join(s.name for s in layers.outputs))
    tree.links.new(diffuse, alpha.inputs["Image"])
    tree.links.new(layers.outputs["Alpha"], alpha.inputs["Alpha"])
    tree.links.new(alpha.outputs[0], output)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = "ORTHO"
    camera.data.clip_end = 100
    (work / "far_cards").mkdir(parents=True, exist_ok=True)
    objects = []
    for stem, card in JOB["cards"].items():
        width, height = card["width"], card["height"]
        for obj in objects:
            bpy.data.objects.remove(obj)
        objects = []
        for part in manifest["modules"][stem]["parts"]:
            if part["part"] not in card["parts"]:
                continue
            path = assets / part["mesh"][len("Assets/"):]
            obj = bpy.data.objects.new(f"{stem}_{part['part']}", load_mesh(path))
            scene.collection.objects.link(obj)
            obj.data.materials.clear()
            obj.data.materials.append(mats[part["part"]])
            objects.append(obj)
        # Straight on from the street (the facade looks down -Y), framing the module exactly:
        # x 0..width, up 0..height.
        camera.location = (width / 2, -20.0, height / 2)
        camera.rotation_euler = (math.radians(90), 0.0, 0.0)
        camera.data.ortho_scale = max(width, height)
        pixels = JOB.get("pixelsPerMetre", 160)
        scene.render.resolution_x, scene.render.resolution_y = round(width * pixels), round(height * pixels)
        scene.render.filepath = str(work / "far_cards" / f"{stem}.png")
        bpy.ops.render.render(write_still=True)
        print("RENDER", scene.render.filepath)

if __name__ == "__main__":
    if JOB["mode"] == "model":
        model()
    elif JOB["mode"] == "cards":
        cards()
    else:
        verify()
