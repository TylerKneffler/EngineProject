"""Ruins for the abandoned city, inside Blender (.claude/rules/modelling-assets.md): the
pieces a collapsed building breaks into, and the scans of real rubble that go with them.
Driven by tools/apocalypse_ruins.py, which holds the tables, cooks the textures and
writes materials, prefabs and pieces.json.

Run: blender --background --python tools/blender/ruins.py -- <job.json>
job["mode"]:
  "build"   models the pieces of PIECES (job["only"]: a list of names, default all) and
            writes <out>/<name>_<Part>_LOD<k>.mesh for every part (material) and level,
            <work>/build.json (sizes, bounds, triangles) and <work>/ruins.blend (level 0
            of every piece, the source of record).
  "scan"    a photogrammetry scan (job: source glb, name, size: the longest horizontal
            side in metres, or height; cut: the share of its height removed above the
            ground it stands on, or null for a loose object; crop; objects; levels;
            texture; rough) cleaned, reduced and re-baked onto a new atlas, as
            tools/blender/import_vehicle.py does for scanned vehicles: <name>_LOD<k>.mesh,
            <work>/<name>_{color,normal,ao}.png, <work>/<name>.json.
  "keep"    a textured model kept on its own UV map and textures (job: source, name,
            object, size, deform: bend / twist in degrees; levels): the corrugated
            sheets, bent here.
  "render"  job["items"]: [{out (absolute png), parts: [{mesh, position, yaw, material}]}]
            exported engine meshes read back and rendered with their textures beside a
            1.8 m figure: what is checked is what the engine loads.

Frames. Blender: x right, y forward, z up; the engine: x right, y up, z forward, left
handed (write_part maps (x, y, z) -> (x, z, y) and reverses the winding, as
import_vehicle.write_mesh does). Wall pieces follow the facade kits' module frame
(tools/building_kit.py): x across the wall from 0, up from the floor line, the facade
plane at engine z = 0 (Blender y = 0) with the wall body behind it to -0.35.

Parts are materials shared by every modelled piece (apocalypse_ruins.MATERIALS):
  Concrete  formed concrete faces, world-space projection
  Break     broken faces with the aggregate showing, world-space projection
  Brick     brickwork on the mesh's UV map (courses of 1.5 m / 19), so the toothed
            breaks follow the courses; loose bricks show mortar-free patches of it
  Plaster   the inside face of walls, UV map (shifted per wall)
  Steel     rusted steel sections and pipes, world-space projection; vertex alpha 0
            leaves the plain vertex colour: the paint remnants
  Rubble    the fines of a pile's core (grit, dust), world-space projection
  Glass     shards (blended)
  Rebar     reinforcing bars and ties, the ribbed bar texture on their own UV map
  Galv      galvanised sheet (ducts), world-space projection
Detail levels: build() makes level 0, asks tools/lod_policy.py how many levels and at
what distances, and makes the reduced ones again with less detail or by decimation.
Vertex colours carry dust, soot and tone (linear, multiplied into the texture).
"""

import json
import math
import random
import sys
from pathlib import Path

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector, noise

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import lod_policy  # noqa: E402
import woodland_assets as wa  # noqa: E402

PARTS = ["Concrete", "Break", "Brick", "Plaster", "Steel", "Rubble", "Glass", "Rebar", "Galv"]
CONCRETE, BREAK, BRICK, PLASTER, STEEL, RUBBLE, GLASS, REBAR, GALV = range(9)
BAY, FLOOR, WALL = 1.9, 3.3, 0.35
COURSE = 1.5 / 19           # one brick course of the brick texture at 1.5 m a repeat
HALF_BRICK = 0.105
BRICK_REPEAT = 1.5
# Linear albedo the vertex colours give each part (the concrete textures are divided by
# their mean colour in the material, so this is the tone seen).
TONE = {CONCRETE: (0.23, 0.22, 0.2), BREAK: (0.25, 0.235, 0.21), BRICK: (0.85, 0.82, 0.8),
        PLASTER: (0.72, 0.7, 0.66), STEEL: (0.065, 0.017, 0.006), RUBBLE: (0.6, 0.55, 0.48), GLASS: (1, 1, 1),
        REBAR: (1, 1, 1), GALV: (1, 1, 1)}
RIB_REPEAT = 0.06           # metres of bar one repeat of the ribbed rebar texture covers (7 ribs)
# Mortar-free brick faces of the brick texture, (u0, v0, u1, v1) on the UV map
# (apocalypse_ruins.brick_rects): a loose brick's faces each show one, so no face
# shows a mortar joint.
BRICK_RECTS = []
DUST = (0.3, 0.28, 0.245)            # concrete dust: rubble photographs mid grey-brown
RUST = (0.17, 0.075, 0.04)


# --- mesh helpers -----------------------------------------------------------------

def new_bm():
    bm = bmesh.new()
    bm.loops.layers.float_color.new("Col")
    bm.loops.layers.uv.new("UV")
    bm.faces.layers.int.new("bar")
    return bm


def layers(bm):
    return bm.loops.layers.float_color["Col"], bm.loops.layers.uv["UV"], bm.faces.layers.int["bar"]


def face(bm, verts, mat, want=None):
    try:
        f = bm.faces.new(verts)
    except ValueError:
        return None
    f.material_index = mat
    f.smooth = True
    if want is not None:
        f.normal_update()
        if f.normal.dot(want) < 0:
            f.normal_flip()
    return f


def append(bm, other, matrix=None):
    """other's geometry added to bm (other is freed)."""
    mesh = bpy.data.meshes.new("tmp")
    other.to_mesh(mesh)
    other.free()
    if matrix is not None:
        mesh.transform(matrix)
        if matrix.determinant() < 0:
            mesh.flip_normals()
    bm.from_mesh(mesh)
    bpy.data.meshes.remove(mesh)


def transform(bm, matrix, bars=()):
    bmesh.ops.transform(bm, matrix=matrix, verts=bm.verts)
    for bar in bars:
        bar["path"] = [matrix @ Vector(p) for p in bar["path"]]


def to_ground(bm, bars=(), sink=0.0):
    low = min(v.co.z for v in bm.verts)
    transform(bm, Matrix.Translation((0, 0, -low - sink)), bars)


def fnoise(p, frequency=1.0, seed=0.0, octaves=3):
    return noise.fractal(Vector(p) * frequency + Vector((seed * 13.7, seed * 7.3, seed * 3.1)), 1.0, 2.0, octaves)


def block(size, centre=(0, 0, 0), mat=CONCRETE, formed=None):
    """A box; `formed`: the faces (by outward axis sign, e.g. {"+z", "-z"}) that stay
    formed concrete, the others are broken faces (default all formed)."""
    bm = new_bm()
    bmesh.ops.create_cube(bm, size=1.0, matrix=Matrix.Translation(centre) @ Matrix.Diagonal((*size, 1.0)))
    for f in bm.faces:
        f.normal_update()
        axis = max(range(3), key=lambda k: abs(f.normal[k]))
        tag = ("+" if f.normal[axis] > 0 else "-") + "xyz"[axis]
        f.material_index = mat if formed is None or tag in formed else BREAK
        f.smooth = True
    return bm


def cut(bm, co, no, mat=BREAK):
    """Cuts away what lies on the normal's side of the plane and caps the cut."""
    result = bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], dist=1e-5,
                                    plane_co=Vector(co), plane_no=Vector(no).normalized(), clear_outer=True)
    edges = [e for e in result["geom_cut"] if isinstance(e, bmesh.types.BMEdge)]
    if edges:
        filled = bmesh.ops.edgeloop_fill(bm, edges=edges, mat_nr=mat, use_smooth=True)
        for f in filled["faces"]:
            f.normal_update()
            if f.normal.dot(Vector(no)) < 0:
                f.normal_flip()


def refine(bm, mat, edge):
    """The faces of a material cut into triangles no longer than `edge`."""
    mats = {mat} if isinstance(mat, int) else set(mat)
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if f.material_index in mats])
    for _ in range(9):
        edges = {e for f in bm.faces if f.material_index in mats for e in f.edges if e.calc_length() > edge}
        if not edges:
            break
        bmesh.ops.subdivide_edges(bm, edges=list(edges), cuts=1)
        bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])


def roughen(bm, mat, amplitude, frequency, seed):
    """Broken faces: their vertices pushed along the surface by fractal noise; vertices
    shared with a formed face move less (a chipped edge, not a torn one)."""
    bm.normal_update()
    moves = []
    for v in bm.verts:
        faces = v.link_faces
        mine = [f for f in faces if f.material_index == mat]
        if not mine:
            continue
        weight = 1.0 if len(mine) == len(faces) else 0.3
        normal = sum((f.normal for f in mine), Vector()).normalized()
        d = fnoise(v.co, frequency, seed) + 0.45 * fnoise(v.co, frequency * 3.1, seed + 5)
        moves.append((v, normal * (d * amplitude * weight)))
    for v, move in moves:
        v.co += move
    bm.normal_update()


def box_uv(bm, mats, scale=BRICK_REPEAT, offset=(0.0, 0.0)):
    """Object-space box projection onto the UV map, `scale` metres a repeat (plaster
    twice that), plaster shifted by `offset` repeats (no two walls show the same
    patch at the same place)."""
    _, uv, _ = layers(bm)
    bm.normal_update()
    for f in bm.faces:
        if f.material_index not in mats:
            continue
        axis = max(range(3), key=lambda k: abs(f.normal[k]))
        for loop in f.loops:
            p = loop.vert.co
            loop[uv].uv = ((p.x, p.z) if axis == 1 else (p.y, p.z) if axis == 0 else (p.x, p.y))
            loop[uv].uv = loop[uv].uv / (scale * (2.0 if f.material_index == PLASTER else 1.0))
            if f.material_index == PLASTER:
                loop[uv].uv = loop[uv].uv + Vector(offset)


def paint(bm, seed=0, dust=0.5, soot=None, tone=None, skip=(), multiply=False, grime=0.0, cavity=0.0):
    """Vertex colours: each part's tone, mottled; dust lightens what faces up; `soot`
    (a function of the position giving 0..1) blackens; grime: a broad blotchy
    darkening (old plaster, weathered concrete); cavity: faces turned sideways or down
    darkened (in a pile they face into the gaps, where dirt and shadow collect). multiply: the colour already on the
    loops (a fragment's own shade) is kept as a factor."""
    col, _, bar = layers(bm)
    bm.normal_update()
    tones = dict(TONE)
    tones.update(tone or {})
    for f in bm.faces:
        if f[bar] or f.material_index in skip:
            continue
        base = Vector(tones[f.material_index])
        up = max(f.normal.z, 0.0)
        for loop in f.loops:
            p = loop.vert.co
            c = base * (1.0 + 0.16 * fnoise(p, 0.9, seed) + 0.08 * fnoise(p, 4.0, seed + 3))
            if grime:
                c = c * (1.0 - grime * min(max(0.5 + fnoise(p, 0.45, seed + 21) + 0.5 * fnoise(p, 2.2, seed + 22),
                                                0.0), 1.0))
            if f.material_index not in (GLASS, REBAR):
                k = min(max(dust * up * (0.65 + 0.5 * fnoise(p, 1.7, seed + 9)), 0.0), 1.0)
                if f.material_index in (BRICK, PLASTER, STEEL, RUBBLE, GALV):
                    k *= 0.55          # these textures keep their colour; dust only greys them
                    c = c * (1 - k) + Vector((0.55, 0.51, 0.45)) * k
                else:
                    c = c * (1 - k) + Vector(DUST) * k
                if soot is not None:
                    c = c * (1.0 - 0.92 * min(max(soot(p), 0.0), 1.0))
            if cavity:
                c = c * (1.0 - cavity * (1.0 - max(f.normal.z, 0.0)) ** 1.5)
            alpha = 1.0
            if multiply:
                old = loop[col]
                if max(old) <= 0.0:         # not coloured yet (a part appended unpainted)
                    old = (1.0, 1.0, 1.0, 1.0)
                c = Vector((c.x * old[0], c.y * old[1], c.z * old[2]))
                alpha = old[3]
            loop[col] = (c.x, c.y, c.z, alpha)


def paint_remnants(bm, seed, colours, share=0.35, mats=(STEEL,)):
    """Paint left on rusted steel: patches where vertex alpha is 0 (the material's
    vertexAlphaMasksTextures shows the plain colour there, the rust texture elsewhere),
    flaking at their edges, more of it on faces turned down (out of the rain). The
    rust's vertex tone is the rust texture's own mean colour (the material divides the
    texture by it), as dark as the paint, so a triangle blending the two stays dark."""
    col, _, _ = layers(bm)
    rng = random.Random(seed)
    paint_colour = Vector(rng.choice(colours))
    threshold = 0.5 - share * 1.2
    for f in bm.faces:
        if f.material_index not in mats:
            continue
        for loop in f.loops:
            p = loop.vert.co
            n = fnoise(p, 1.3, seed + 40) + 0.45 * fnoise(p, 4.5, seed + 41) + 0.2 * fnoise(p, 13.0, seed + 42)                 - 0.25 * f.normal.z
            if n > threshold:
                c = paint_colour * (1.0 + 0.15 * fnoise(p, 5.0, seed + 43))
                loop[col] = (c.x, c.y, c.z, 0.0)


# --- bars, sections, pipes ----------------------------------------------------------

def loft(bm, rings, mat, caps=True, bar=False, colour=None):
    """Quads between successive closed rings of points (counter-clockwise about the
    direction of travel), capped at both ends."""
    col, _, bar_layer = layers(bm)
    rows = [[bm.verts.new(p) for p in ring] for ring in rings]
    sides = len(rows[0])
    made = []
    for a, b in zip(rows, rows[1:]):
        for k in range(sides):
            made.append(face(bm, (a[k], a[(k + 1) % sides], b[(k + 1) % sides], b[k]), mat))
    if caps:
        made.append(face(bm, rows[0][::-1], mat))
        made.append(face(bm, rows[-1], mat))
    for f in made:
        if f is None:
            continue
        f[bar_layer] = 1 if bar else 0
        if colour is not None:
            for loop in f.loops:
                loop[col] = colour
    return [f for f in made if f is not None]


def frames(path, twist=None):
    """(point, u, v) along a path: u, v span the section, carried without twisting
    (plus twist(i / (n - 1)) radians when given)."""
    pts = [Vector(p) for p in path]
    n = len(pts)
    tangents = [(pts[min(i + 1, n - 1)] - pts[max(i - 1, 0)]).normalized() for i in range(n)]
    u = Vector((0, 0, 1)) - tangents[0] * tangents[0].z
    u = u.normalized() if u.length > 0.05 else tangents[0].orthogonal().normalized()
    out = []
    for i in range(n):
        if i:
            u = tangents[i - 1].rotation_difference(tangents[i]) @ u
            u = (u - tangents[i] * u.dot(tangents[i])).normalized()
        v = tangents[i].cross(u)
        a = twist(i / max(n - 1, 1)) if twist else 0.0
        out.append((pts[i], u * math.cos(a) + v * math.sin(a), v * math.cos(a) - u * math.sin(a)))
    return out


def straighten(path, degrees):
    """The path without the points where it turns less than `degrees` since the last
    point kept (straight runs of a bar need no rings)."""
    kept = [path[0]]
    heading = None
    for a, b in zip(path[1:], path[2:]):
        if heading is None:
            heading = (a - kept[-1]).normalized()
        if heading.angle((b - a).normalized(), 0.0) > math.radians(degrees) or (a - kept[-1]).length > 0.6:
            kept.append(a)
            heading = None
    kept.append(path[-1])
    return kept


def add_bars(bm, bars, level):
    """Reinforcing bars as tubes on the ribbed rebar texture (u around the bar, v along
    it, RIB_REPEAT metres a repeat): 6 sides near, 4 at the middle level, and at the
    far level only bars marked "far", three-sided."""
    col, uv, bar_layer = layers(bm)
    for bar in bars:
        if level == 2 and not bar.get("far"):
            continue
        pts = straighten(bar["path"], (6.0, 14.0, 30.0)[level])
        if len(pts) < 2:
            continue
        sides = (5, 4, 3)[level]
        radius = bar["r"] * (1.0, 1.1, 1.5)[level]
        along = [0.0]
        for a, b in zip(pts, pts[1:]):
            along.append(along[-1] + (b - a).length)
        offset = random.Random(int(abs(pts[0].x * 1e4 + pts[0].y * 1e3))).random()
        rows = [[bm.verts.new(p + radius * (math.cos(2 * math.pi * k / sides) * u + math.sin(2 * math.pi * k / sides) * v))
                 for k in range(sides)] for p, u, v in frames(pts)]
        shade = bar.get("shade", 1.0)
        colour = (shade, shade * 0.97, shade * 0.95, 1.0)
        made = []
        for i, (a, b) in enumerate(zip(rows, rows[1:])):
            for k in range(sides):
                f = face(bm, (a[k], a[(k + 1) % sides], b[(k + 1) % sides], b[k]), REBAR)
                if f is None:
                    continue
                for loop, (kk, ii) in zip(f.loops, ((k, i), (k + 1, i), (k + 1, i + 1), (k, i + 1))):
                    loop[uv].uv = (kk / sides, offset + along[ii] / RIB_REPEAT)
                made.append(f)
        for ring in (rows[0][::-1], rows[-1]):
            f = face(bm, ring, REBAR)
            if f is not None:
                for loop in f.loops:
                    loop[uv].uv = (0.5, offset)
                made.append(f)
        for f in made:
            f[bar_layer] = 1
            for loop in f.loops:
                loop[col] = colour


def bar_path(start, direction, length, rng, droop=0.6, wander=0.5, ground=0.0, radius=0.008, step=0.04, bends=None):
    """A bar torn out of concrete: straight runs between a few sharp bends (a bar is
    bent, not wavy), the first bend usually close to the break, most bends turning it
    down (`droop`: the share of bends toward the ground); it sags a little under its
    own weight and lies along the ground where it reaches it. wander: how sharp the
    bends are."""
    p, d = Vector(start), Vector(direction).normalized()
    path = [p.copy()]
    count = bends if bends is not None else rng.choice((1, 1, 2, 2, 3)) if wander > 0.2 else rng.choice((0, 1))
    at = sorted([rng.uniform(0.03, 0.25) * min(length, 1.0)] + [rng.uniform(0.15, 0.95) * length
                                                                 for _ in range(max(count - 1, 0))])[:count]
    plan = []
    for position in at:
        down = rng.random() < droop
        plan.append((position, math.radians(rng.uniform(18, 50) + 45 * wander * rng.random()), down,
                     Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))).normalized()))
    turning = None
    for i in range(max(int(length / step), 2)):
        travelled = i * step
        if plan and travelled >= plan[0][0]:
            position, angle, down, axis = plan.pop(0)
            if down:
                towards = d.cross(Vector((0, 0, -1)))
                axis = (towards.normalized() if towards.length > 0.05 else axis) + axis * 0.35
            turning = [axis.normalized(), angle, angle / rng.choice((2, 3, 3, 4))]
        if turning is not None:
            turn = min(turning[1], turning[2])
            d = Matrix.Rotation(turn, 3, turning[0]) @ d
            turning[1] -= turn
            if turning[1] <= 1e-4:
                turning = None
        d = d + Vector((0, 0, -1)) * droop * 0.006 + Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))) * 0.004
        d.normalize()
        p = p + d * step
        if ground is not None and p.z < ground + radius:
            p.z = ground + radius
            d.z = max(d.z, 0.0)
            d.normalize()
        path.append(p.copy())
    return path


def i_section(depth, width, web, flange):
    h, w = depth / 2, width / 2
    return [(-w, -h), (0, -h), (w, -h), (w, -h + flange), (web / 2, -h + flange), (web / 2, 0), (web / 2, h - flange),
            (w, h - flange), (w, h), (0, h), (-w, h), (-w, h - flange), (-web / 2, h - flange), (-web / 2, 0),
            (-web / 2, -h + flange), (-w, -h + flange)]


def sweep(bm, section, path, mat, twist=None, scale=None):
    """A section (list of (a, b) about the path, counter-clockwise) swept along a path."""
    rings = []
    for i, (p, u, v) in enumerate(frames(path, twist)):
        s = scale(i / max(len(path) - 1, 1)) if scale else (1.0, 1.0)
        rings.append([p + v * (a * s[0]) + u * (b * s[1]) for a, b in section])
    return loft(bm, rings, mat)


def pipe(bm, path, radius, wall, sides, mat=STEEL, ragged=(0.0, 0.0), rng=None, hub=None):
    """A hollow pipe; ragged: how far (m) each end is broken back unevenly; hub: (length,
    extra radius) of a bell at the start."""
    fr = frames(path)
    n = len(fr)
    outer, inner = [], []
    for i, (p, u, v) in enumerate(fr):
        ro = radius + (hub[1] if hub and i * 1.0 / (n - 1) * 1.0 <= hub[0] else 0.0)
        ring_o, ring_i = [], []
        for k in range(sides):
            a = 2 * math.pi * k / sides
            q = math.cos(a) * u + math.sin(a) * v
            shift = Vector()
            if rng and i == 0 and ragged[0]:
                shift = (fr[1][0] - p).normalized() * rng.uniform(0, ragged[0])
            if rng and i == n - 1 and ragged[1]:
                shift = (fr[-2][0] - p).normalized() * rng.uniform(0, ragged[1])
            ring_o.append(p + shift + q * ro)
            ring_i.append(p + shift + q * (ro - wall))
        outer.append(ring_o)
        inner.append(ring_i)
    loft(bm, outer, mat, caps=False)
    loft(bm, [ring[::-1] for ring in inner], mat, caps=False)
    for end, flip in ((0, True), (n - 1, False)):
        for k in range(sides):
            a, b = outer[end][k], outer[end][(k + 1) % sides]
            c, d = inner[end][(k + 1) % sides], inner[end][k]
            verts = [bm.verts.new(x) for x in ((a, d, c, b) if flip else (a, b, c, d))]
            face(bm, verts, mat)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)


# --- plates: walls, slabs, panels ---------------------------------------------------

def brick_mask(width, height, keep, cw=HALF_BRICK, ch=COURSE):
    """Cells (half bricks across, courses up) kept where keep(x, z) holds at the brick's
    centre: whole bricks in running bond, so a break is toothed like brickwork."""
    nx, nz = int(round(width / cw)), int(round(height / ch))
    mask = np.zeros((nz, nx), bool)
    for j in range(nz):
        for b in range(-1, nx // 2 + 1):
            first = 2 * b + (j % 2)
            k = keep((first + 1) * cw, (j + 0.5) * ch)
            for i in (first, first + 1):
                if 0 <= i < nx:
                    mask[j, i] = k
    return mask, width / nx, height / nz


def grid_mask(width, height, keep, cell):
    nx, nz = int(round(width / cell)), int(round(height / cell))
    mask = np.zeros((nz, nx), bool)
    for j in range(nz):
        for i in range(nx):
            mask[j, i] = keep((i + 0.5) * width / nx, (j + 0.5) * height / nz)
    return mask, width / nx, height / nz


def plate(mask, cw, ch, thick, mats, smooth=0, seed=0, open_edges=""):
    """A plate in the x-z plane from a mask of cells: its front at y = 0 (normal +y), its
    back at y = -thick. mats: (front, back, formed rim, broken rim): the rim along the
    array's border is formed (the piece's clean joint with what it is fitted to), the rim
    inside it is a break. smooth > 0 rounds the stair-stepped breaks (concrete; brick
    keeps its teeth). open_edges: border sides ("l", "r", "b", "t") left without a rim."""
    nz, nx = mask.shape
    inside = lambda j, i: 0 <= j < nz and 0 <= i < nx and mask[j, i]
    points = {}
    for j in range(nz + 1):
        for i in range(nx + 1):
            around = [inside(j - 1, i - 1), inside(j - 1, i), inside(j, i - 1), inside(j, i)]
            if any(around):
                points[(j, i)] = [i * cw, j * ch, not all(around) and 0 < i < nx and 0 < j < nz]
    if smooth:
        rim = [key for key, value in points.items() if value[2]]
        for key in rim:
            x, z, _ = points[key]
            points[key][0] = x + 0.45 * cw * fnoise((x, z, 0.0), 2.3 / max(cw, ch) * 0.1, seed)
            points[key][1] = z + 0.45 * ch * fnoise((x, z, 5.0), 2.3 / max(cw, ch) * 0.1, seed + 1)
        for _ in range(smooth):
            moved = {}
            for j, i in rim:
                near = [points[q] for q in ((j - 1, i), (j + 1, i), (j, i - 1), (j, i + 1))
                        if q in points and points[q][2]]
                if near:
                    moved[(j, i)] = (0.5 * points[(j, i)][0] + 0.5 * sum(q[0] for q in near) / len(near),
                                     0.5 * points[(j, i)][1] + 0.5 * sum(q[1] for q in near) / len(near))
            for key, (x, z) in moved.items():
                points[key][0], points[key][1] = x, z
    bm = new_bm()
    front = {key: bm.verts.new((value[0], 0.0, value[1])) for key, value in points.items()}
    back = {key: bm.verts.new((value[0], -thick, value[1])) for key, value in points.items()}
    for j in range(nz):
        for i in range(nx):
            if not mask[j, i]:
                continue
            corners = [(j, i), (j, i + 1), (j + 1, i + 1), (j + 1, i)]
            face(bm, [front[c] for c in corners], mats[0], Vector((0, 1, 0)))
            face(bm, [back[c] for c in corners], mats[1], Vector((0, -1, 0)))
            for (dj, di), (a, b), want, side in (((0, -1), (corners[0], corners[3]), Vector((-1, 0, 0)), "l"),
                                                 ((0, 1), (corners[1], corners[2]), Vector((1, 0, 0)), "r"),
                                                 ((-1, 0), (corners[0], corners[1]), Vector((0, 0, -1)), "b"),
                                                 ((1, 0), (corners[3], corners[2]), Vector((0, 0, 1)), "t")):
                if inside(j + dj, i + di):
                    continue
                border = not (0 <= j + dj < nz and 0 <= i + di < nx)
                if border and side in open_edges:
                    continue
                face(bm, [front[a], front[b], back[b], back[a]], mats[2] if border else mats[3], want)
    bmesh.ops.dissolve_limit(bm, angle_limit=math.radians(0.5), verts=bm.verts, edges=bm.edges,
                             delimit={"MATERIAL"})
    return bm


def rim_starts(mask, cw, ch, spacing, rng, skip=0.25, border=""):
    """Where reinforcing bars leave a plate's broken rim: [(x, z, dx, dz)] for bars
    `spacing` apart both ways; border: the array sides that also count as broken."""
    nz, nx = mask.shape
    starts = []
    for x in np.arange(spacing * rng.uniform(0.3, 0.7), nx * cw, spacing):
        i = min(int(x / cw), nx - 1)
        for j in range(nz + 1):
            below = mask[j - 1, i] if j > 0 else False
            above = mask[j, i] if j < nz else False
            edge = (j == 0 and "b" not in border) or (j == nz and "t" not in border)
            if below != above and not edge and rng.random() > skip:
                starts.append((x, j * ch, 0.0, 1.0 if below else -1.0))
    for z in np.arange(spacing * rng.uniform(0.3, 0.7), nz * ch, spacing):
        j = min(int(z / ch), nz - 1)
        for i in range(nx + 1):
            left = mask[j, i - 1] if i > 0 else False
            right = mask[j, i] if i < nx else False
            edge = (i == 0 and "l" not in border) or (i == nx and "r" not in border)
            if left != right and not edge and rng.random() > skip:
                starts.append((i * cw, z, 1.0 if left else -1.0, 0.0))
    return starts


def plate_bars(mask, cw, ch, thick, matrix, rng, spacing=0.2, radius=0.007, length=(0.15, 0.8), push=(0, 0, 0),
               droop=0.7, wander=0.5, ground=0.0, skip=0.25, border="", layers_at=(0.2, 0.8), far=False,
               clump=0.4, stubs=0.25):
    """Bars out of a plate's breaks, in the world (matrix places the plate). A break
    does not shed bars evenly: where the concrete crumbled away the bars of both mats
    hang out in a clump, bent down (or along `push`, the way the blast went); along the
    rest of the break they snapped short or stayed inside. clump: the share of the
    break with bars out; stubs: the chance of a short stub elsewhere."""
    bars = []
    seed = rng.uniform(0, 100)
    starts = rim_starts(mask, cw, ch, spacing, rng, 0.0, border)
    for x, z, dx, dz in starts:
        field = fnoise((x, z, seed), 0.8, 0) + 0.4 * fnoise((x, z, seed + 3), 2.5, 0)
        in_clump = field > 0.75 - 1.5 * clump
        if not in_clump and rng.random() > stubs:
            continue
        if in_clump and rng.random() < skip * 0.5:
            continue
        for depth in (layers_at if in_clump else layers_at[:1] if rng.random() < 0.5 else layers_at[-1:]):
            start = matrix @ Vector((x - dx * 0.04, -thick * depth, z - dz * 0.04))
            outward = (matrix.to_3x3() @ Vector((dx, 0.0, dz))).normalized()
            if in_clump:
                size = rng.uniform(*length) * (0.6 + 0.6 * min(max(field, 0.0), 1.0))
                direction = outward + Vector(push) * rng.uniform(0.2, 1.0)
                path = bar_path(start, direction, size, rng, droop, wander, ground, radius)
            else:
                size = rng.uniform(0.03, 0.09)
                path = [start, start + outward * size]
            bars.append({"path": path, "r": radius * rng.choice((0.8, 1.0, 1.0, 1.25)), "far": far and in_clump,
                         "shade": rng.uniform(0.75, 1.2)})
    return bars


def ragged(width, height, seed, edge=0.3, corners=2, sides="lrbt"):
    """keep(x, z) of a plate broken along the named sides: a wavering edge and a few
    corners knocked off."""
    rng = random.Random(seed)
    cuts = []
    for _ in range(corners):
        cx, cz = rng.choice((0, width)), rng.choice((0, height))
        reach = rng.uniform(0.25, 0.6) * min(width, height)
        cuts.append((cx, cz, reach, rng.uniform(0.6, 1.6)))

    def keep(x, z):
        n = 0.5 + 0.5 * fnoise((x, z, 0.0), 1.3, seed) + 0.25 * fnoise((x, z, 3.0), 4.0, seed)
        d = min([x if "l" in sides else 9, width - x if "r" in sides else 9,
                 z if "b" in sides else 9, height - z if "t" in sides else 9])
        if d < edge * n:
            return False
        for cx, cz, reach, slant in cuts:
            if ("l" if cx == 0 else "r") in sides and ("b" if cz == 0 else "t") in sides:
                if abs(x - cx) * slant + abs(z - cz) / slant < reach * (0.7 + 0.5 * n):
                    return False
        return True
    return keep


SLAB = Matrix.Rotation(math.radians(90), 4, "X")      # a plate laid flat: its front faces up


# --- chunks --------------------------------------------------------------------------

def chip(bm, amount, seed):
    """Chipped arrises: the vertices where a formed face meets a break pushed into the
    piece by a noisy amount (a break never leaves a clean sharp corner)."""
    bm.normal_update()
    moves = []
    for v in bm.verts:
        mats = {f.material_index for f in v.link_faces}
        if BREAK in mats and len(mats) > 1:
            inward = -sum((f.normal for f in v.link_faces), Vector()).normalized()
            k = max(0.0, 0.35 + fnoise(v.co, 9.0, seed + 31) + 0.5 * fnoise(v.co, 23.0, seed + 32))
            moves.append((v, inward * amount * k))
    for v, move in moves:
        v.co += move
    bm.normal_update()


def warp(bm, amount, frequency, seed):
    """Every vertex moved by a smooth noise field: no face of a broken piece is flat."""
    for v in bm.verts:
        p = v.co
        v.co = p + Vector((fnoise(p, frequency, seed + 51), fnoise(p, frequency, seed + 52),
                           fnoise(p, frequency, seed + 53))) * amount
    bm.normal_update()


def chunk(seed, size, cuts=6, formed=("+z", "-z"), edge=0.05, rough=0.02, bars=0, bar_r=0.007, slabby=True):
    """A broken piece of concrete: a block (its `formed` faces are the slab's or wall's
    surfaces) with corners and sides broken off along random planes at different
    depths, the breaks rough at two scales (a conchoidal undulation and the aggregate),
    its arrises chipped and its formed faces not quite flat."""
    rng = random.Random(seed)
    bm = block(size, formed=set(formed))
    half = Vector(size) / 2
    for k in range(cuts + 3):
        if slabby:
            a = rng.uniform(0, 2 * math.pi)
            normal = Vector((math.cos(a), math.sin(a), rng.uniform(-0.45, 0.45))).normalized()
        else:
            normal = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))).normalized()
        reach = abs(normal.x) * half.x + abs(normal.y) * half.y + abs(normal.z) * half.z
        depth = rng.uniform(0.45, 0.85) if k < cuts else rng.uniform(0.75, 0.95)    # the last: small spalls
        cut(bm, normal * reach * depth, normal)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    out = []
    if bars:
        bm.normal_update()
        faces = sorted((f for f in bm.faces if f.material_index == BREAK and abs(f.normal.z) < 0.6),
                       key=lambda f: -f.calc_area())[:max(bars // 3, 1)]
        for k in range(bars if faces else 0):
            f = faces[(k // 2) % len(faces)]          # bars come out in pairs and clumps
            along = f.normal.cross(Vector((0, 0, 1))).normalized()
            start = f.calc_center_median() + along * rng.uniform(-0.25, 0.25) * math.sqrt(f.calc_area())                 + Vector((0, 0, rng.choice((-0.3, 0.3)) * size[2])) - f.normal * 0.05
            out.append({"path": bar_path(start, f.normal, rng.uniform(0.15, 0.7), rng, 0.8, 0.6, None, bar_r),
                        "r": bar_r, "shade": rng.uniform(0.8, 1.2)})
    refine(bm, BREAK, edge)
    refine(bm, CONCRETE, edge * 2.5)
    small = min(size)
    roughen(bm, BREAK, rough * 2.2, 0.1 / edge, seed + 7)
    roughen(bm, BREAK, rough, 0.35 / edge, seed)
    chip(bm, rough * 1.6, seed)
    warp(bm, small * 0.035, 1.2 / max(size), seed)
    return bm, out


def settle(bm, bars, rng, tilt=8.0):
    """Laid on the ground a little askew."""
    turn = Matrix.Rotation(math.radians(rng.uniform(-tilt, tilt)), 4, "X") @ \
        Matrix.Rotation(math.radians(rng.uniform(-tilt, tilt)), 4, "Y")
    transform(bm, turn, bars)
    to_ground(bm, bars, 0.01)
    for bar in bars:
        for p in bar["path"]:
            p.z = max(p.z, bar["r"])


def piece_chunk(seed, size, cuts, edge, rough, bars=0, bar_r=0.007, formed=("+z", "-z"), slabby=True):
    def make(level):
        rng = random.Random(seed + 77)
        bm, out = chunk(seed, size, cuts, formed, edge, rough, bars, bar_r, slabby)
        settle(bm, out, rng)
        paint(bm, seed, dust=0.55)
        return bm, out
    return make


# --- loose structural pieces ----------------------------------------------------------

def piece_slab(seed, width, depth, thick, tilt=4.0, edge=0.3):
    def make(level):
        rng = random.Random(seed)
        mask, cw, ch = grid_mask(width, depth, ragged(width, depth, seed, edge, 3), 0.07)
        bm = plate(mask, cw, ch, thick, (CONCRETE, CONCRETE, CONCRETE, BREAK), smooth=4, seed=seed)
        refine(bm, BREAK, 0.07)
        roughen(bm, BREAK, 0.025, 6.0, seed)
        refine(bm, CONCRETE, 0.5)
        place = Matrix.Rotation(math.radians(tilt), 4, "Y") @ Matrix.Translation((-width / 2, depth / 2, 0)) @ SLAB
        low = min((place @ Vector((x, -thick, z))).z for x in (0, width) for z in (0, depth))
        place = Matrix.Translation((0, 0, -low - 0.015)) @ place
        transform(bm, place)
        bars = plate_bars(mask, cw, ch, thick, place, rng, 0.18, 0.006, (0.12, 0.7), droop=0.9, ground=0.0)
        paint(bm, seed, dust=0.6)
        return bm, bars
    return make


def piece_column_stump(seed, side=0.5, height=1.3):
    """A column broken off above the floor: its concrete crushed off the top, the eight
    vertical bars standing out straight for a hand or two and then bent over, the ties
    (links) still wrapped round the bars where they stand straight."""
    def make(level):
        rng = random.Random(seed)
        bm = block((side, side, height + 0.6), (0, 0, (height + 0.6) / 2), formed={"+x", "-x", "+y", "-y", "-z"})
        for _ in range(4):
            a = rng.uniform(0, 2 * math.pi)
            normal = Vector((math.cos(a) * 0.8, math.sin(a) * 0.8, 1.0)).normalized()
            cut(bm, (rng.uniform(-0.1, 0.1), rng.uniform(-0.1, 0.1), height * rng.uniform(0.8, 1.05)), normal)
        cut(bm, (side * 0.3, 0, height * 0.55), (0.9, 0.2, 0.45))       # a spalled corner
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        refine(bm, BREAK, 0.05)
        refine(bm, CONCRETE, 0.15)
        roughen(bm, BREAK, 0.03, 3.0, seed + 7)
        roughen(bm, BREAK, 0.018, 8.0, seed)
        chip(bm, 0.025, seed)
        top = max(v.co.z for v in bm.verts)
        bars = []
        inset = side / 2 - 0.05
        bar_r, tie_r = 0.0125, 0.005
        straight = []
        for x, y in ((-1, -1), (0, -1), (1, -1), (1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0)):
            out = Vector((x, y, 0)).normalized()
            base = Vector((x * inset, y * inset, height * 0.5))
            rise = top - base.z + rng.uniform(0.18, 0.42)
            path = [base + Vector((0, 0, k * 0.05)) for k in range(int(rise / 0.05) + 1)]
            straight.append(path[-1].z)
            direction = (Vector((0, 0, 1)) + out * rng.uniform(0.6, 1.6)).normalized()
            path += bar_path(path[-1], direction, rng.uniform(0.3, 1.0), rng, 0.6, 0.6, 0.0, bar_r, bends=1)[1:]
            bars.append({"path": path, "r": bar_r, "far": True, "shade": rng.uniform(0.85, 1.15)})
        # Ties: a closed loop round the eight bars, touching their outsides, at heights
        # where every bar still stands straight; one has slipped and hangs askew.
        reach = inset + bar_r + tie_r
        for k, z in enumerate((top + 0.07, top + 0.17)):
            if z > min(straight) - 0.03:
                continue
            tilt = (rng.uniform(-0.05, 0.05), rng.uniform(-0.05, 0.05)) if k else (0.0, 0.0)
            ring = [Vector((x * reach, y * reach, 0)) for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1), (-1, -1))]
            path = []
            for a, b in zip(ring, ring[1:]):
                path += [a.lerp(b, t / 5) for t in range(5)]
            path.append(ring[0])
            bars.append({"path": [Vector((p.x, p.y, z + p.x * tilt[0] + p.y * tilt[1])) for p in path], "r": tie_r,
                         "shade": rng.uniform(0.8, 1.1)})
        paint(bm, seed, dust=0.5, grime=0.25)
        return bm, bars
    return make


def piece_long(seed, section, length, bar_r=0.011, per_side=3, axis_tilt=3.0):
    """A fallen column or broken beam: a long block lying down, both ends broken, the
    longitudinal bars sticking out of them."""
    def make(level):
        rng = random.Random(seed)
        w, h = section
        bm = block((length + 0.5, w, h), formed={"+y", "-y", "+z", "-z"})
        for end in (-1, 1):
            for _ in range(3):
                normal = Vector((end, rng.uniform(-0.5, 0.5), rng.uniform(-0.5, 0.5))).normalized()
                cut(bm, (end * length / 2 * rng.uniform(0.88, 1.02), 0, 0), normal)
        cut(bm, (rng.uniform(-0.3, 0.3) * length, w * 0.45, h * 0.35), (0.1, 0.7, 0.7))     # a spalled edge
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        refine(bm, BREAK, 0.055)
        roughen(bm, BREAK, 0.022, 7.0, seed)
        bars = []
        for end in (-1, 1):
            for y in np.linspace(-w / 2 + 0.05, w / 2 - 0.05, per_side):
                for z in (-h / 2 + 0.05, h / 2 - 0.05):
                    start = Vector((end * (length / 2 - 0.15), y, z))
                    direction = Vector((end, rng.uniform(-0.3, 0.3), rng.uniform(-0.2, 0.4)))
                    bars.append({"path": bar_path(start, direction, rng.uniform(0.3, 1.0), rng, 0.6, 0.6, None, bar_r),
                                 "r": bar_r, "far": True})
        settle(bm, bars, rng, axis_tilt)
        paint(bm, seed, dust=0.55)
        return bm, bars
    return make


def piece_rebar_bundle(seed, count=14, length=3.4):
    def make(level):
        rng = random.Random(seed)
        bm, bars = new_bm(), []
        for k in range(count):
            row, column = divmod(k, 5)
            radius = rng.choice((0.006, 0.008, 0.008, 0.01))
            y = (column - 2) * 0.03 + rng.uniform(-0.01, 0.01) + row * 0.012
            start = Vector((-length / 2 + rng.uniform(-0.25, 0.25), y, radius + row * 0.02))
            direction = Vector((1, rng.uniform(-0.06, 0.06), 0.02 * row))
            path = bar_path(start, direction, length * rng.uniform(0.8, 1.05), rng, 0.25, 0.09, 0.0, radius, 0.1)
            bars.append({"path": path, "r": radius, "far": k % 2 == 0, "shade": rng.uniform(0.75, 1.3)})
        return bm, bars
    return make


def piece_rebar_tangle(seed, count=11, spread=1.0, height=0.7):
    def make(level):
        rng = random.Random(seed)
        bm, bars = new_bm(), []
        for k in range(count):
            radius = rng.choice((0.006, 0.008, 0.008, 0.0125))
            a = rng.uniform(0, 2 * math.pi)
            start = Vector((math.cos(a) * spread * rng.uniform(0.2, 0.9), math.sin(a) * spread * rng.uniform(0.2, 0.9),
                            radius))
            direction = Vector((-math.cos(a) + rng.uniform(-0.6, 0.6), -math.sin(a) + rng.uniform(-0.6, 0.6),
                                rng.uniform(0.3, 1.4) * height))
            path = bar_path(start, direction, rng.uniform(1.4, 2.8), rng, 0.75, 1.15, 0.0, radius, 0.05)
            bars.append({"path": path, "r": radius, "far": k % 2 == 0, "shade": rng.uniform(0.75, 1.3)})
        return bm, bars
    return make


def piece_rebar_mat(seed, size=2.2, spacing=0.2):
    """A slab's mat of bars torn free and crumpled: a grid folded by a smooth field."""
    def make(level):
        rng = random.Random(seed)
        bm, bars = new_bm(), []

        def fold(x, y):
            z = 0.32 * (1 + fnoise((x, y, 0), 0.9, seed)) + 0.5 * max(0.0, x * 0.6 + y * 0.3) ** 1.5
            return Vector((x * (1 - 0.12 * z) + 0.12 * fnoise((x, y, 2), 1.4, seed),
                           y * (1 - 0.1 * z) + 0.12 * fnoise((x, y, 7), 1.4, seed), z))
        lines = np.arange(-size / 2, size / 2 + 1e-6, spacing)
        for k, c in enumerate(lines):
            for flip in (False, True):
                a, b = sorted((rng.uniform(-size / 2, -size / 4), rng.uniform(size / 4, size / 2)))
                path = [fold(*((t, c) if flip else (c, t))) + Vector((0, 0, 0.012 if flip else 0.0))
                        for t in np.arange(a, b, 0.07)]
                bars.append({"path": path, "r": 0.006, "far": k % 2 == 0, "shade": rng.uniform(0.75, 1.3)})
        low = min(p.z for bar in bars for p in bar["path"])
        for bar in bars:
            bar["path"] = [Vector((p.x, p.y, max(p.z - low * 1.6, bar["r"]))) for p in bar["path"]]
        return bm, bars
    return make


def piece_ibeam(seed, length=4.5, bend=0.0, twist=0.0, kink=0.0, lying=True):
    """A rolled steel beam about a W10x26 (262 mm deep, 147 mm flange): straight, or
    bent over its length, twisted, or kinked where it buckled; its ends torn off."""
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        n = max(int(length / (0.08, 0.25, 0.6)[level]), (40, 16, 6)[level] if (bend or twist or kink) else 2)
        path = []
        for i in range(n + 1):
            t = i / n
            x = (t - 0.5) * length
            y = bend * length * (t - 0.5) ** 2 * 1.2 + (kink * abs(t - 0.6) * length * 0.5 if kink else 0.0)
            z = 0.25 * bend * length * math.sin(t * math.pi) * 0.3
            path.append(Vector((x, y, z)))
        section = i_section(0.262, 0.147, 0.0066, 0.0112)
        turn = (lambda t: math.radians(twist) * (t - 0.5) + (math.pi / 2 if lying else 0.0))
        squash = (lambda t: (1.0 - 0.35 * math.exp(-((t - 0.6) / 0.06) ** 2), 1.0)) if kink else None
        sweep(bm, section, path, STEEL, turn, squash)
        for end in (-1, 1):                      # torn ends: an oblique cut each
            normal = Vector((end, rng.uniform(-0.6, 0.6), rng.uniform(-0.6, 0.6)))
            cut(bm, (end * length / 2 * 0.97, 0, 0), normal, STEEL)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        transform(bm, Matrix.Rotation(math.radians(rng.uniform(-3, 3)), 4, "X"))
        to_ground(bm, (), 0.005)
        shade = rng.choice((0.85, 1.0, 1.15))
        paint(bm, seed, dust=0.2, tone={STEEL: (0.065 * shade, 0.018 * shade, 0.007 * shade)})
        paint_remnants(bm, seed, [(0.11, 0.032, 0.022), (0.1, 0.105, 0.1), (0.075, 0.09, 0.08)], rng.uniform(0.3, 0.5))
        return bm, []
    return make


def rounded_rect(w, h, r, per_corner, per_side):
    """Points round a rectangle with rounded corners, counter-clockwise, from the
    middle of the bottom side."""
    pts = []
    corners = [(w / 2 - r, -h / 2 + r, -90), (w / 2 - r, h / 2 - r, 0), (-w / 2 + r, h / 2 - r, 90),
               (-w / 2 + r, -h / 2 + r, 180)]
    start = Vector((0, -h / 2))
    for cx, cy, a0 in corners:
        first = Vector((cx + r * math.cos(math.radians(a0)), cy + r * math.sin(math.radians(a0))))
        for k in range(per_side):
            pts.append(start.lerp(first, k / per_side))
        for k in range(per_corner):
            a = math.radians(a0 + 90 * k / per_corner)
            pts.append(Vector((cx + r * math.cos(a), cy + r * math.sin(a))))
        start = Vector((cx + r * math.cos(math.radians(a0 + 90)), cy + r * math.sin(math.radians(a0 + 90))))
    end = Vector((0, -h / 2))
    for k in range(per_side):
        pts.append(start.lerp(end, k / per_side))
    return [(p.x, p.y) for p in pts]


def piece_duct(seed, length=2.4, w=0.6, h=0.35):
    """A galvanised rectangular duct (600 x 350, 0.8 mm sheet) torn out of a ceiling:
    flattened where something fell across it, dented all over, a slip joint with its
    flange frame at one end, the other end torn ragged and flared, a longitudinal
    lock seam along one corner."""
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        section = rounded_rect(w, h, 0.012, (3, 2, 1)[level], (6, 3, 1)[level])
        steps = (60, 24, 10)[level]
        dents = [(rng.uniform(0.05, 0.95), rng.uniform(0, 1), rng.uniform(0.012, 0.045), rng.uniform(0.08, 0.25))
                 for _ in range(12)]
        crush_at, crush_width = 0.45, 0.14
        rings = []
        n = len(section)
        for i in range(steps + 1):
            t = i / steps
            x = (t - 0.5) * length
            crush = math.exp(-((t - crush_at) / crush_width) ** 2)
            ring = []
            for k, (a, b) in enumerate(section):
                around = k / n
                # Crushed: the top pressed down and the sides bulging out.
                ys = a * (1.0 + 0.3 * crush * (1 - abs(b) / (h / 2)) ** 0.5)
                zs = b * (1.0 - 0.62 * crush) - 0.05 * crush * (1 if b > 0 else 0)
                q = Vector((x, ys, zs))
                out = Vector((0, a, b)).normalized()
                depth = 0.0
                for dt, da, dd, dr in dents:
                    gap = math.hypot((t - dt) * length, min(abs(around - da), 1 - abs(around - da)) * (2 * (w + h)))
                    depth += dd * math.exp(-(gap / dr) ** 2)
                depth += 0.005 * fnoise((x, around * 3, 0), 4.0, seed) + 0.025 * crush * fnoise((x, around * 5, 2), 5.0, seed)
                if i == steps:          # the torn end: ragged and flared open
                    q.x -= rng.uniform(0.0, 0.16)
                    depth -= rng.uniform(0.0, 0.05)
                ring.append(q - out * depth)
            rings.append(ring)
        loft(bm, rings, GALV, caps=False)
        # The inside: the same sheet seen from within (double-sided material), so only
        # the flange frame at the joint end needs its own faces.
        p0 = [Vector((r.x - 0.002, r.y, r.z)) for r in rings[0]]
        frame = [[Vector((-length / 2 + dx, a * 1.12, b * 1.2)) for a, b in section] for dx in (-0.03, 0.0)]
        loft(bm, [p0, [Vector((-length / 2 - 0.03, q.y, q.z)) for q in p0]], GALV, caps=False)
        loft(bm, [frame[0], [Vector((-length / 2 - 0.03, a, b)) for a, b in section]], GALV, caps=False)
        loft(bm, frame, GALV, caps=False)
        # The lock seam: a narrow standing ridge along one corner.
        seam = [rings[i][n // 4 + (3, 2, 1)[level] // 2] for i in range(steps + 1)]
        ridge = [[p + Vector((0, 0.006, 0.006)) * s for s in (0.0, 1.0)] for p in seam]
        for a, b in zip(ridge, ridge[1:]):
            face(bm, [bm.verts.new(a[0]), bm.verts.new(b[0]), bm.verts.new(b[1]), bm.verts.new(a[1])], GALV)
        transform(bm, Matrix.Rotation(math.radians(rng.uniform(-6, 6)), 4, "Z") @
                  Matrix.Rotation(math.radians(rng.uniform(-3, 3)), 4, "X"))
        to_ground(bm, (), 0.004)
        paint(bm, seed, dust=0.6, grime=0.5)
        return bm, []
    return make


def piece_pipe(seed, kind):
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        sides = (16, 10, 6)[level]
        if kind == "cast":         # a 4 inch cast iron soil pipe with its hub, snapped
            path = [Vector((x, 0.0, 0.0)) for x in np.linspace(-1.2, 1.2, (24, 8, 3)[level])]
            pipe(bm, path, 0.057, 0.008, sides, ragged=(0.0, 0.12), rng=rng, hub=(0.09, 0.018))
            colours = [(0.025, 0.025, 0.025)]
        else:                      # a 2 inch steel pipe bent double where the floor fell on it
            path, p, d = [], Vector((-1.4, 0, 0)), Vector((1, 0, 0))
            steps = (48, 20, 10)[level]
            for i in range(steps + 1):
                t = i / steps
                turn = math.radians(115) * math.exp(-((t - 0.55) / 0.09) ** 2) / (0.2256 * steps)
                d = Matrix.Rotation(turn, 3, "Z") @ d
                d.z = 0.25 * math.sin(t * 6.0) * 0.3
                path.append(p.copy())
                p = p + d.normalized() * (3.2 / steps)
            pipe(bm, path, 0.03, 0.004, (12, 8, 5)[level], ragged=(0.03, 0.05), rng=rng)
            colours = [(0.1, 0.105, 0.1), (0.11, 0.032, 0.022)]
        transform(bm, Matrix.Rotation(math.radians(rng.uniform(-2, 2)), 4, "Y"))
        to_ground(bm, (), 0.004)
        paint(bm, seed, dust=0.2)
        paint_remnants(bm, seed, colours, 0.4)
        return bm, []
    return make


def brick(bm, matrix, rng, broken=False):
    """One brick (194 x 92 x 57 mm). Each face shows a mortar-free patch of a brick in
    the wall texture (BRICK_RECTS), so no face shows a joint; a broken brick's break
    is roughened and shows the brick's body too."""
    col, uv, _ = layers(bm)
    size = Vector((0.194 * (rng.uniform(0.4, 0.7) if broken else 1.0), 0.092, 0.057))
    shade = rng.uniform(0.7, 1.05)
    tint = (shade * rng.uniform(0.95, 1.05), shade, shade * rng.uniform(0.92, 1.0), 1.0)
    corners = [Vector((x, y, z)) for z in (-0.5, 0.5) for y in (-0.5, 0.5) for x in (-0.5, 0.5)]
    jitter = 0.08 if broken else 0.025
    verts = [bm.verts.new(matrix @ Vector((c.x * size.x * (1 + rng.uniform(-jitter, jitter) if c.x > 0 or not broken
                                                            else 1.0),
                                           c.y * size.y * (1 + rng.uniform(-0.02, 0.02)),
                                           c.z * size.z * (1 + rng.uniform(-0.02, 0.02))))) for c in corners]
    rects = BRICK_RECTS or [(0.0, 0.0, 0.1, 0.05)]
    for index, long_side in (((0, 1, 5, 4), True), ((1, 3, 7, 5), False), ((3, 2, 6, 7), True),
                             ((2, 0, 4, 6), False), ((4, 5, 7, 6), True), ((2, 3, 1, 0), True)):
        f = face(bm, [verts[i] for i in index], BRICK)
        if f is None:
            continue
        f.smooth = False
        u0, v0, u1, v1 = rng.choice(rects)
        if not long_side:            # an end: a square-ish part of a brick
            u1 = u0 + (u1 - u0) * 0.45
        if rng.random() < 0.5:
            u0, u1 = u1, u0
        for loop, (a, b) in zip(f.loops, ((0, 0), (1, 0), (1, 1), (0, 1))):
            loop[uv].uv = (u0 + a * (u1 - u0), v0 + b * (v1 - v0))
            loop[col] = tint


def piece_bricks(seed, count=45, spread=0.8):
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        for k in range(count if level == 0 else count // (2, 5)[level - 1]):
            r = spread * abs(rng.gauss(0, 0.5))
            a = rng.uniform(0, 2 * math.pi)
            height = max(0.0, 0.28 * (1 - r / spread)) * rng.uniform(0.3, 1.0)
            turn = Matrix.Rotation(rng.uniform(0, 6.3), 4, "Z") @ Matrix.Rotation(rng.gauss(0, 0.35), 4, "X") @ \
                Matrix.Rotation(rng.choice((0, 0, math.pi / 2)) + rng.gauss(0, 0.2), 4, "Y")
            brick(bm, Matrix.Translation((r * math.cos(a), r * math.sin(a), 0.035 + height)) @ turn, rng,
                  rng.random() < 0.3)
        return bm, []
    return make


def piece_glass(seed, count=60, spread=0.7, big=0.2):
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        col, _, _ = layers(bm)
        for k in range(count if level == 0 else count // (2, 6)[level - 1]):
            r = spread * abs(rng.gauss(0, 0.55))
            a = rng.uniform(0, 2 * math.pi)
            size = big * rng.uniform(0.15, 1.0) ** 1.6 + 0.03
            sides = rng.choice((3, 3, 4, 4, 5))
            angles = sorted(rng.uniform(0, 2 * math.pi) for _ in range(sides))
            flat = [Vector((math.cos(t) * size * rng.uniform(0.5, 1), math.sin(t) * size * rng.uniform(0.3, 1), 0))
                    for t in angles]
            # Shards lie at all slants on the grit and on each other: each catches the
            # sun at its own angle (the glitter of a broken pane on the ground).
            tilt = Matrix.Rotation(rng.gauss(0, 0.2) + (rng.uniform(0.25, 0.8) if rng.random() < 0.2 else 0), 4, "X")
            place = Matrix.Translation((r * math.cos(a), r * math.sin(a), 0.006 + 0.004 * k / count)) @ \
                Matrix.Rotation(rng.uniform(0, 6.3), 4, "Z") @ tilt
            pts = [place @ p for p in flat]
            lift = max(0.0, 0.004 - min(p.z for p in pts))
            f = face(bm, [bm.verts.new(p + Vector((0, 0, lift))) for p in pts], GLASS, Vector((0, 0, 1)))
            if f:
                f.smooth = False
                shade = rng.uniform(0.8, 1.15)
                for loop in f.loops:
                    loop[col] = (shade * 0.97, shade, shade * 0.98, 1.0)
        return bm, []
    return make


# --- damaged structure ----------------------------------------------------------------

def soot_above(openings, seed=0):
    """Soot from a fire inside: from every opening [(x0, x1, top z, reach)] a plume
    of streaks rises and widens up the wall (the smoke poured out of the window head
    and licked upward), densest just above the head, streaked vertically, fading by
    `reach` metres; the window head itself is black."""
    def soot(p):
        total = 0.0
        for k, (x0, x1, top, reach) in enumerate(openings):
            rise = p.z - top
            if rise < -0.25 or rise > reach:
                continue
            centre, half = (x0 + x1) / 2, (x1 - x0) / 2
            width = half * 1.05 + 0.4 * max(rise, 0.0) + 0.08
            across = abs(p.x - centre + 0.12 * fnoise((0, p.z, k), 0.8, seed) * max(rise, 0.0)) / width
            if across > 1.25:
                continue
            streak = 0.5 + 0.5 * fnoise((p.x * 9.0, p.z * 0.45, k * 3.0), 1.0, seed)                 + 0.25 * fnoise((p.x * 25.0, p.z * 1.2, k), 1.0, seed + 1)
            fade = max(0.0, 1.0 - max(rise, 0.0) / reach) ** 1.3
            edge = max(0.0, 1.0 - across ** 2.2)
            head = 1.0 if -0.25 < rise < 0.25 and across < 1.0 else 0.0
            total += max(head * 0.9, edge * fade ** 0.8 * (0.6 + 0.9 * streak))
        return total
    return soot


def brick_wall(mask, cw, ch, thick=WALL, open_edges="", edge=0.45, seed=0):
    """A brick wall from a brick mask: brick outside and in the breaks, plaster inside;
    `edge`: the longest triangle edge (finer where vertex colours carry soot)."""
    bm = plate(mask, cw, ch, thick, (BRICK, PLASTER, BRICK, BRICK), open_edges=open_edges)
    refine(bm, BRICK, edge)
    refine(bm, PLASTER, max(edge, 0.3))
    rng = random.Random(seed + 911)
    box_uv(bm, (BRICK, PLASTER), offset=(rng.random(), rng.random()))
    return bm


def hole_keep(cx, cz, radius, seed, lobes=0.4):
    def keep(x, z):
        d = math.hypot(x - cx, (z - cz) * 1.05)
        return d > radius * (1.0 + lobes * fnoise((x, z, 0), 1.1, seed) + 0.15 * fnoise((x, z, 2), 3.5, seed))
    return keep


def break_soot(mask, cw, ch, strength=0.35, reach=0.25):
    """Darkening toward the broken rim of a plate lying in the x-z plane (dirt, the dark
    core of a wall), from the mask's distance to a missing cell."""
    nz, nx = mask.shape
    distance = np.full(mask.shape, 99.0)
    distance[~mask] = 0.0
    for _ in range(int(reach / min(cw, ch)) + 1):
        padded = np.pad(distance, 1, constant_values=99.0)
        distance = np.minimum(distance, np.minimum.reduce([padded[:-2, 1:-1], padded[2:, 1:-1],
                                                           padded[1:-1, :-2], padded[1:-1, 2:]]) + min(cw, ch))

    def soot(p):
        i, j = min(max(int(p.x / cw), 0), nx - 1), min(max(int(p.z / ch), 0), nz - 1)
        return strength * max(0.0, 1.0 - distance[j, i] / reach)
    return soot


def piece_wall_hole_brick(seed, bays=3):
    width = bays * BAY

    def make(level):
        keep = hole_keep(width * 0.52, FLOOR * 0.5, 1.15, seed)
        mask, cw, ch = brick_mask(width, FLOOR, keep)
        bm = brick_wall(mask, cw, ch, seed=seed)
        rim = break_soot(mask, cw, ch)
        paint(bm, seed, dust=0.6, grime=0.2, soot=lambda p: rim(p) + 0.5 * max(0.0, 1 - math.hypot(p.x - width * 0.52,
                                                                                    p.z - FLOOR * 0.5) / 2.4) ** 2)
        return bm, []
    return make


def piece_wall_hole_concrete(seed, bays=3, thick=0.25):
    width = bays * BAY

    def make(level):
        rng = random.Random(seed)
        keep = hole_keep(width * 0.47, FLOOR * 0.52, 1.05, seed, 0.3)
        mask, cw, ch = grid_mask(width, FLOOR, keep, 0.07)
        bm = plate(mask, cw, ch, thick, (CONCRETE, CONCRETE, CONCRETE, BREAK), smooth=4, seed=seed)
        refine(bm, CONCRETE, 0.5)
        refine(bm, BREAK, 0.06)
        roughen(bm, BREAK, 0.03, 6.0, seed)
        bars = plate_bars(mask, cw, ch, thick, Matrix.Identity(4), rng, 0.2, 0.007, (0.25, 1.1), push=(0, -1.2, 0),
                          droop=0.5, wander=0.7, ground=None, skip=0.15)
        rim = break_soot(mask, cw, ch, 0.3, 0.3)
        paint(bm, seed, dust=0.4, soot=lambda p: rim(p) + 0.45 * max(0.0, 1 - math.hypot(p.x - width * 0.47,
                                                                                     p.z - FLOOR * 0.52) / 2.6) ** 2)
        return bm, bars
    return make


def piece_wall_end(seed, side, floors=1):
    """A wall cut short: one bay wide at its foot, its free edge ragged and toothed,
    stepping back as it rises (a wall torn away leaves more standing low down)."""
    height = floors * FLOOR

    def make(level):
        def keep(x, z):
            reach = BAY * (0.95 - 0.5 * (z / height) ** 0.8) + 0.3 * fnoise((0, z, 0), 0.9, seed) \
                + 0.12 * fnoise((0, z, 4), 3.0, seed)
            return (x if side == "r" else BAY - x) < reach
        mask, cw, ch = brick_mask(BAY, height, keep)
        bm = brick_wall(mask, cw, ch, seed=seed)
        rim = break_soot(mask, cw, ch)
        paint(bm, seed, dust=0.6, soot=rim, grime=0.2)
        return bm, []
    return make


def piece_wall_shell(seed, bays=3, floors=2):
    """A burnt shell wall: window openings, a ragged top, soot above every opening."""
    width, height = bays * BAY, floors * FLOOR

    def make(level):
        openings = []
        for floor in range(floors):
            for bay in range(bays):
                x0 = bay * BAY + (BAY - 0.95) / 2
                openings.append((x0, x0 + 0.95, floor * FLOOR + 0.9, floor * FLOOR + 2.65))

        def keep(x, z):
            top = height - 0.9 - 1.1 * (0.5 + 0.5 * fnoise((x, 0, 0), 0.45, seed)) - 0.25 * fnoise((x, 0, 3), 2.2, seed)
            if z > top:
                return False
            for x0, x1, z0, z1 in openings:
                grow = 0.12 * max(0.0, fnoise((x, z, 1), 2.0, seed))     # bricks lost around the opening
                if x0 - grow < x < x1 + grow and z0 - grow < z < z1 + grow * 2:
                    return False
            return True
        mask, cw, ch = brick_mask(width, height, keep)
        bm = brick_wall(mask, cw, ch, edge=(0.15, 0.3, 0.6)[level], seed=seed)
        rng = random.Random(seed)
        plumes = soot_above([(x0, x1, z1, rng.uniform(2.0, 3.6)) for x0, x1, z0, z1 in openings], seed)
        rim = break_soot(mask, cw, ch, 0.3)

        def soot(p):
            if p.y < -WALL * 0.5:       # the inside, where it burned: black above, patchy below
                return 0.35 + 0.5 * min(max(p.z / height, 0.0), 1.0) + 0.25 * fnoise(p, 1.2, seed + 5)
            return rim(p) + plumes(p) + 0.06
        paint(bm, seed, dust=0.35, soot=soot)
        return bm, []
    return make


def mound_shape(x, y, sx, sy, h, seed, wall=False):
    """(height, r) of a rubble pile at (x, y): a heap inside an uneven outline (against
    a wall at y = 0 when `wall`: its crest lies on the wall), lumpy with what it is
    made of; r is the distance from its middle, 1 at its toe."""
    u, v = x / (sx / 2), (y / sy if wall else y / (sy / 2))
    r = math.hypot(u, v) / (1.0 + 0.22 * fnoise((u, v, 0), 1.6, seed))
    f = min(max(1.0 - r, 0.0), 1.0)
    lumps = 0.16 * fnoise((x, y, 0), 0.9, seed + 2) + 0.07 * (1 - abs(fnoise((x, y, 5), 2.6, seed)))
    return h * (f ** 1.15) * (1.0 + 0.35 * fnoise((x, y, 9), 0.5, seed)) + lumps * math.sqrt(f) * min(h, 1.5) - 0.07, r


def mound_height(x, y, sx, sy, h, seed, wall=False):
    return mound_shape(x, y, sx, sy, h, seed, wall)[0]


def mound(bm, sx, sy, h, seed, cell, wall=False, centre=(0, 0), sink=0.06):
    """The core of a pile under its fragments: the fines (dust, grit, crushed mortar)
    that show only in the gaps, `sink` below the surface the fragments lie on."""
    col, _, _ = layers(bm)
    x0, x1 = -sx * 0.62, sx * 0.62
    y0, y1 = (0.0, sy * 1.25) if wall else (-sy * 0.62, sy * 0.62)
    nx, ny = max(int((x1 - x0) / cell), 2), max(int((y1 - y0) / cell), 2)
    verts = {}
    for j in range(ny + 1):
        for i in range(nx + 1):
            x, y = x0 + (x1 - x0) * i / nx, y0 + (y1 - y0) * j / ny
            z = mound_height(x, y, sx, sy, h, seed, wall)
            verts[(j, i)] = (x, y, z - sink * min(max((z + 0.07) / 0.2, 0.0), 1.0))
    made = {}
    for j in range(ny):
        for i in range(nx):
            corners = [(j, i), (j, i + 1), (j + 1, i + 1), (j + 1, i)]
            if max(verts[c][2] for c in corners) <= -0.065:
                continue
            for c in corners:
                if c not in made:
                    x, y, z = verts[c]
                    made[c] = bm.verts.new((x + centre[0], y + centre[1], z))
            f = face(bm, [made[c] for c in corners], RUBBLE, Vector((0, 0, 1)))
            if wall and j == 0 and min(verts[(0, i)][2], verts[(0, i + 1)][2]) > -0.03:
                a, b = made[(0, i)], made[(0, i + 1)]     # the pile's back, where the wall stood: closed
                f = face(bm, [a, b, bm.verts.new((b.co.x, b.co.y, -0.07)), bm.verts.new((a.co.x, a.co.y, -0.07))],
                         RUBBLE, Vector((0, -1, 0)))
    for f in bm.faces:
        if f.material_index == RUBBLE:
            for loop in f.loops:
                loop[col] = (1.0, 1.0, 1.0, 1.0)


LIBRARY = {}


def fragment(rng, slab, cuts, jitter):
    """A broken fragment about 1 m across (scaled when placed): a block with its sides
    broken off at random, its vertices jittered so no face is a clean plane. Slab
    fragments keep their two formed faces (a piece of floor), others one or none."""
    if slab:
        size = (1.0, rng.uniform(0.5, 0.9), rng.uniform(0.15, 0.28))
        formed = {"+z", "-z"}
    else:
        size = (1.0, rng.uniform(0.5, 0.85), rng.uniform(0.35, 0.75))
        formed = rng.choice(({"+z"}, {"+z"}, {"-y"}, set()))
    bm = block(size, formed=formed)
    half = Vector(size) / 2
    for _ in range(cuts):
        if slab:
            a = rng.uniform(0, 2 * math.pi)
            normal = Vector((math.cos(a), math.sin(a), rng.uniform(-0.3, 0.3))).normalized()
        else:
            normal = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 0.8))).normalized()
        reach = abs(normal.x) * half.x + abs(normal.y) * half.y + abs(normal.z) * half.z
        cut(bm, normal * reach * rng.uniform(0.4, 0.85), normal)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    for v in bm.verts:
        v.co += Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 0.6))) * jitter
    col, _, _ = layers(bm)
    for f in bm.faces:
        f.smooth = False
        for loop in f.loops:
            loop[col] = (1.0, 1.0, 1.0, 1.0)
    return bm


def library():
    """Fragments piles are made of, built once and placed by the hundred: concrete
    lumps (two levels of detail), slab pieces and bricks, whole and broken."""
    if LIBRARY:
        return LIBRARY
    rng = random.Random(5)
    for kind, count, slab, cuts, jitter in (("chunk", 14, False, 6, 0.035), ("chunk_s", 10, False, 3, 0.06),
                                            ("slab", 10, True, 6, 0.02)):
        for k in range(count):
            bm = fragment(rng, slab, cuts, jitter)
            mesh = bpy.data.meshes.new(f"lib_{kind}_{k}")
            bm.to_mesh(mesh)
            bm.free()
            LIBRARY.setdefault(kind, []).append(mesh)
    for k in range(8):           # the large lumps: the full broken-concrete treatment, about 1 m
        size = (1.0, rng.uniform(0.55, 0.85), rng.uniform(0.3, 0.6))
        bm, _ = chunk(100 + k, size, 5, formed=rng.choice((("+z", "-z"), ("+z",), ("-y",))), edge=0.28, rough=0.04,
                      slabby=rng.random() < 0.5)
        col, _, _ = layers(bm)
        for f in bm.faces:
            for loop in f.loops:
                loop[col] = (1.0, 1.0, 1.0, 1.0)
        mesh = bpy.data.meshes.new(f"lib_chunk_l_{k}")
        bm.to_mesh(mesh)
        bm.free()
        LIBRARY.setdefault("chunk_l", []).append(mesh)
    for k in range(10):
        bm = new_bm()
        brick(bm, Matrix.Identity(4), rng, k >= 6)
        mesh = bpy.data.meshes.new(f"lib_brick_{k}")
        bm.to_mesh(mesh)
        bm.free()
        LIBRARY.setdefault("brick" if k < 6 else "brick_broken", []).append(mesh)
    return LIBRARY


def stamp(bm, mesh, matrix, shade=None):
    """A copy of a library mesh placed by matrix, its vertex colours times `shade`."""
    copy = mesh.copy()
    copy.transform(matrix)
    if shade is not None and copy.color_attributes.get("Col") is not None:
        data = copy.color_attributes["Col"].data
        colours = np.zeros(len(data) * 4)
        data.foreach_get("color", colours)
        colours = colours.reshape(-1, 4) * np.array([*shade, 1.0])
        data.foreach_set("color", colours.reshape(-1))
    bm.from_mesh(copy)
    bpy.data.meshes.remove(copy)


# Fragment layers of a pile: (name, sizes (m), spacing (m)). Every layer covers the
# whole pile, so it is fragments all the way down, the big ones lying in a bed of
# smaller ones; the fines of the core show only in the gaps.
LAYERS = (("L", (0.5, 1.15), 1.1), ("M", (0.18, 0.45), 0.46), ("S", (0.09, 0.2), 0.42))


def cover(bm, shape, bounds, rng, level, mix, fringe=0.25, inner=0.0, density=1.0, scale=1.0, back=None):
    """Fragments over a pile: shape(x, y) -> (height, r) of the pile's surface (r: 1 at
    its toe), bounds (x0, x1, y0, y1). mix: weights of concrete lumps, slab pieces and
    bricks. Past the toe (r up to 1 + fringe) fragments thin out over the ground;
    inside r < inner nothing is placed (under a stack of slabs). The far levels leave
    out the small layer (level 1) and the smaller medium pieces (level 2): every
    random number is drawn either way, so the pieces kept are the same pieces."""
    lib = library()
    x0, x1, y0, y1 = bounds
    concrete, slab, bricks = mix
    for name, (small, big), spacing in LAYERS:
        small, big, spacing = small * scale, big * scale, spacing * scale / math.sqrt(density)
        for gx in np.arange(x0, x1, spacing):
            for gy in np.arange(y0, y1, spacing):
                x, y = gx + rng.uniform(0, spacing), gy + rng.uniform(0, spacing)
                pick, size, yaw, tilt, sink, tone, chance = (rng.random(), rng.random() ** 1.8, rng.uniform(0, 6.3),
                                                             (rng.gauss(0, 0.35), rng.gauss(0, 0.35)),
                                                             rng.uniform(-0.35, 0.1), rng.uniform(0.6, 1.15),
                                                             rng.random())
                z, r = shape(x, y)
                if r < inner or r > 1 + fringe:
                    continue
                if r > 1.0 or z < 0.0:
                    if name == "L" or chance > 0.3 * (1 + fringe - r) / fringe:
                        continue
                    z = 0.0
                size = small + (big - small) * size
                if (level >= 1 and name == "S") or (level >= 2 and name == "M" and size < 0.3):
                    continue
                if name == "L":
                    kind = "slab" if pick < slab / (concrete + slab) else "chunk_l" if level < 2 else "chunk"
                elif pick < bricks:
                    kind = "brick" if name == "M" else "brick_broken"
                else:
                    kind = "slab" if pick < bricks + slab else "chunk" if name == "M" else "chunk_s"
                e = 0.05
                dx = (shape(x + e, y)[0] - shape(x - e, y)[0]) / (2 * e)
                dy = (shape(x, y + e)[0] - shape(x, y - e)[0]) / (2 * e)
                normal = Vector((-dx, -dy, 1.0)).normalized() if r <= 1.0 else Vector((0, 0, 1))
                normal = normal.lerp(Vector((0, 0, 1)), 0.35).normalized()
                lie = Vector((0, 0, 1)).rotation_difference(normal).to_matrix().to_4x4()
                turn = lie @ Matrix.Rotation(yaw, 4, "Z") @ Matrix.Rotation(tilt[0], 4, "X") @ \
                    Matrix.Rotation(tilt[1], 4, "Y")
                stretch = 1.0 if kind == "brick" else (rng.uniform(0.6, 1.0) if kind == "brick_broken" else size)
                height = 0.06 if kind.startswith("brick") else size * 0.5
                meshes = lib[kind]
                shade = (tone * 1.02, tone, tone * 0.97) if kind.startswith("brick") else \
                    (tone, tone * rng.uniform(0.97, 1.01), tone * rng.uniform(0.93, 1.0))
                stamp(bm, meshes[int(pick * 997) % len(meshes)],
                      Matrix.Translation((x, y, z + height * sink)) @ turn @ Matrix.Scale(stretch, 4), shade)
        if back is None:
            continue
        # The pile's back, cut off where the wall stood (y = back): fragments over the
        # face too, lying against it, so it reads as rubble from behind as well.
        for gx in np.arange(x0, x1, spacing):
            for gz in np.arange(0.0, 4.0, spacing):
                x, zz = gx + rng.uniform(0, spacing), gz + rng.uniform(0, spacing)
                pick, size, yaw, tone = rng.random(), rng.random() ** 1.8, rng.uniform(0, 6.3), rng.uniform(0.78, 1.18)
                top, r = shape(x, back + 0.02)
                if r > 1.0 or zz > top - 0.05 * scale:
                    continue
                size = small + (big - small) * size
                if (level >= 1 and name == "S") or (level >= 2 and name == "M" and size < 0.3):
                    continue
                kind = ("chunk_l" if name == "L" else "brick" if pick < bricks and name == "M" else
                        "brick_broken" if pick < bricks else "chunk" if name == "M" else "chunk_s")
                stretch = 1.0 if kind.startswith("brick") else size
                turn = Matrix.Rotation(math.radians(90), 4, "X") @ Matrix.Rotation(yaw, 4, "Z")
                shade = (tone * 1.02, tone, tone * 0.97)
                meshes = lib[kind]
                stamp(bm, meshes[int(pick * 997) % len(meshes)],
                      Matrix.Translation((x, back - 0.05 * stretch, zz)) @ turn @ Matrix.Scale(stretch, 4), shade)


def piece_rubble(seed, sx, sy, h, wall=False, mix=(0.5, 0.2, 0.3), big=(), density=1.0, scale=1.0):
    """A modelled rubble pile, fragments all the way down: broken concrete, slab
    pieces and bricks in three sizes covering a core of fines. big: [(fn, x, y, yaw,
    pitch, sink)] larger pieces half buried in it (slabs, beams)."""
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        mound(bm, sx, sy, h, seed, (0.25, 0.5, 1.0)[level] * max(1.0, sx / 9), wall)
        shape = lambda x, y: mound_shape(x, y, sx, sy, h, seed, wall)
        bounds = (-sx * 0.72, sx * 0.72, 0.0, sy * 1.4) if wall else (-sx * 0.72, sx * 0.72, -sy * 0.72, sy * 0.72)
        cover(bm, shape, bounds, rng, level, mix, density=density, scale=scale, back=0.0 if wall else None)
        paint(bm, seed, dust=0.6, multiply=True, cavity=0.45)
        bars = []
        for fn, x, y, yaw, pitch, sink in big:
            part, part_bars = fn(level)
            place = Matrix.Translation((x, y, shape(x, y)[0] - sink)) @ Matrix.Rotation(math.radians(yaw), 4, "Z") @ \
                Matrix.Rotation(math.radians(pitch), 4, "Y")
            for bar in part_bars:
                bar["path"] = [place @ Vector(p) for p in bar["path"]]
            bars += part_bars
            append(bm, part, place)
        return bm, bars
    return make


def raw_slab(seed, width, depth, thick, edge=0.35, cell=0.12, bar_spacing=0.22):
    """A floor slab's broken panel as a flat plate (front up) about its centre, with the
    bars of its rim (bar_spacing apart), before it is placed."""
    def make(level):
        rng = random.Random(seed)
        size = cell * (1, 2, 4)[level]
        mask, cw, ch = grid_mask(width, depth, ragged(width, depth, seed, edge, 2), size)
        bm = plate(mask, cw, ch, thick, (CONCRETE, CONCRETE, CONCRETE, BREAK), smooth=3 if level < 2 else 1, seed=seed)
        if level == 0:
            refine(bm, BREAK, 0.16)
            roughen(bm, BREAK, 0.03, 5.0, seed)
        place = Matrix.Translation((-width / 2, depth / 2, thick / 2)) @ SLAB
        transform(bm, place)
        mask0, cw0, ch0 = grid_mask(width, depth, ragged(width, depth, seed, edge, 2), cell)
        bars = plate_bars(mask0, cw0, ch0, thick, place, rng, bar_spacing, 0.007, (0.15, 0.9), droop=0.9, ground=None,
                          skip=0.45)
        paint(bm, seed, dust=0.6, grime=0.15)
        return bm, bars
    return make


def piece_pancake(seed, width, depth, floors, gap=0.55, thick=0.22):
    """Floors fallen one on another: slabs lying askew on a little rubble, the upper ones
    sagging off the stack, bars out of every broken edge, a crushed column or two."""
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        bars = []
        mound(bm, width * 1.25, depth * 1.25, 0.7, seed, (0.25, 0.5, 1.0)[level])
        shape = lambda x, y: mound_shape(x, y, width * 1.25, depth * 1.25, 0.7, seed)
        cover(bm, shape, (-width * 0.9, width * 0.9, -depth * 0.9, depth * 0.9), rng, level, (0.55, 0.3, 0.15),
              inner=0.55)
        paint(bm, seed, dust=0.6, multiply=True, cavity=0.45)
        between = new_bm()
        z = 0.35
        for k in range(floors):
            part, part_bars = raw_slab(seed + k * 11, width * rng.uniform(0.82, 1.0), depth * rng.uniform(0.82, 1.0),
                                       thick, bar_spacing=0.34)(level)
            place = Matrix.Translation((rng.uniform(-0.5, 0.5) * (1 + k * 0.3), rng.uniform(-0.4, 0.4) * (1 + k * 0.3), z))                 @ Matrix.Rotation(math.radians(rng.uniform(-6, 6) * (1 + 0.5 * k)), 4, "X")                 @ Matrix.Rotation(math.radians(rng.uniform(-7, 7) * (1 + 0.5 * k)), 4, "Y")                 @ Matrix.Rotation(math.radians(rng.uniform(-8, 8)), 4, "Z")
            for bar in part_bars:
                path = [place @ Vector(p) for p in bar["path"]]
                bar["path"] = [Vector((p.x, p.y, max(p.z, 0.01))) for p in path]
            bars += part_bars
            append(bm, part, place)
            lib = library()
            for _ in range(40):         # rubble caught between this floor and the next
                x, y = rng.uniform(-0.38, 0.38) * width, rng.uniform(-0.38, 0.38) * depth
                scale = rng.uniform(0.2, 0.6)
                kind = rng.choice(("chunk", "chunk", "slab", "chunk_s"))
                tone = rng.uniform(0.8, 1.15)
                pick, yaw, roll = rng.random(), rng.uniform(0, 6), rng.gauss(0, 0.4)
                if level == 2 or (level == 1 and scale < 0.35):
                    continue
                stamp(between, lib[kind][int(pick * 997) % len(lib[kind])],
                      place @ Matrix.Translation((x, y, thick / 2 + 0.05 * scale)) @ Matrix.Rotation(yaw, 4, "Z") @
                      Matrix.Rotation(roll, 4, "X") @ Matrix.Scale(scale, 4), (tone, tone, tone * 0.97))
            z += thick + gap * rng.uniform(0.5, 1.1) * (0.8 ** k)
        paint(between, seed, dust=0.6, multiply=True, cavity=0.45)
        append(bm, between)
        return bm, bars
    return make


def piece_corner(seed, length=2 * BAY, height=FLOOR, skirt=True):
    """A collapsed corner: two wall stubs, tallest where they meet and stepping down to
    nothing, standing in a skirt of their own rubble. The front wall runs along +x in
    the facade plane, the side wall back from x = 0."""
    def make(level):
        rng = random.Random(seed)

        def stub(s):
            def keep(x, z):
                top = height * (1.0 - (max(x, 0.0) / length) ** 0.75) * 1.02 + 0.35 * fnoise((x, s, 0), 0.8, seed) \
                    + 0.12 * fnoise((x, s, 4), 3.0, seed) + 0.25
                return z < top
            mask, cw, ch = brick_mask(length, height, keep)
            part = brick_wall(mask, cw, ch, seed=seed + s)
            rim = break_soot(mask, cw, ch)
            paint(part, seed + s, dust=0.6, soot=rim, grime=0.2)
            return part
        bm = stub(0)
        side = stub(3)
        # The side wall: mirrored so its plaster faces the inside, turned to run back from x = 0.
        append(bm, side, Matrix(((0, -1, 0, 0), (-1, 0, 0, -WALL), (0, 0, 1, 0), (0, 0, 0, 1))))
        if not skirt:
            return bm, []
        pile = new_bm()
        sx, sy, h = length * 1.5, length * 1.5, 0.9
        centre = (length * 0.35, -length * 0.35)
        mound(pile, sx, sy, h, seed, (0.22, 0.45, 0.9)[level], centre=centre)
        shape = lambda x, y: mound_shape(x - centre[0], y - centre[1], sx, sy, h, seed)
        cover(pile, shape, (centre[0] - sx * 0.72, centre[0] + sx * 0.72, centre[1] - sy * 0.72, centre[1] + sy * 0.72),
              rng, level, (0.2, 0.05, 0.75))
        paint(pile, seed, dust=0.6, multiply=True, cavity=0.45)
        append(bm, pile)
        return bm, []
    return make


def piece_slab_edge(seed, bays=2, reach=1.5, thick=0.22):
    """The broken edge of a floor left hanging: fitted to a cut floor's open edge (x
    along it from 0, the floor's top at z = 0, the slab reaching out to +y), ragged,
    sagging toward its lip, its bars hanging down, one still holding a lump."""
    width = bays * BAY

    def make(level):
        rng = random.Random(seed)
        keep = ragged(width, reach, seed, 0.5, 2, sides="t")
        mask, cw, ch = grid_mask(width, reach, keep, 0.07 * (1, 2, 3)[level])
        bm = plate(mask, cw, ch, thick, (CONCRETE, CONCRETE, CONCRETE, BREAK), smooth=3, seed=seed)
        if level == 0:
            refine(bm, CONCRETE, 0.3)
            refine(bm, BREAK, 0.07)
            roughen(bm, BREAK, 0.03, 6.0, seed)
        # plate (x, y, z) -> (x, z, y): front (y = 0) is the floor's top, z runs out to +y.
        place = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
        transform(bm, place)
        bmesh.ops.reverse_faces(bm, faces=bm.faces)
        sag = lambda p: Vector((p.x, p.y, p.z - 0.16 * (p.y / reach) ** 2 * (1 + 0.5 * fnoise((p.x, 0, 0), 0.7, seed))))
        for v in bm.verts:
            v.co = sag(v.co)
        mask0, cw0, ch0 = grid_mask(width, reach, keep, 0.07)
        # Bars hang from the lip in clumps where the concrete fell away, bent down
        # over the edge; elsewhere they snapped short.
        bars = []
        field_seed = seed * 0.37
        for x, z, dx, dz in rim_starts(mask0, cw0, ch0, 0.19, rng, 0.0):
            field = fnoise((x, z, field_seed), 0.9, 0) + 0.4 * fnoise((x, z, field_seed + 2), 2.6, 0)
            clump = field > 0.3
            if not clump and rng.random() > 0.3:
                continue
            for depth in ((0.2, 0.8) if clump else (rng.choice((0.2, 0.8)),)):
                start = sag(Vector((x - dx * 0.04, z - dz * 0.04, -thick * depth)))
                out = Vector((dx, dz, -0.1)).normalized()
                if clump:
                    path = bar_path(start, out, rng.uniform(0.35, 1.4), rng, 1.0, 0.7, None, 0.007,
                                    bends=rng.choice((1, 2, 2)))
                else:
                    path = [start, start + out * rng.uniform(0.03, 0.08)]
                bars.append({"path": path, "r": 0.007 * rng.choice((0.85, 1.0, 1.2)), "far": clump and len(bars) % 2 == 0,
                             "shade": rng.uniform(0.8, 1.2)})
        paint(bm, seed, dust=0.3, grime=0.15, soot=lambda p: 0.2 * min(max(-p.z / 0.4, 0.0), 1.0))
        # A lump of the slab still caught on two bars of a clump.
        hanging = sorted((b for b in bars if len(b["path"]) > 12), key=lambda b: -len(b["path"]))
        if hanging:
            first = hanging[0]
            end = first["path"][-1]
            lump, _ = chunk(seed + 3, (0.32, 0.24, 0.16), 5, edge=0.04, rough=0.012)
            paint(lump, seed + 3, dust=0.4)
            centre = end - Vector((0, 0, 0.06))
            append(bm, lump, Matrix.Translation(centre) @ Matrix.Rotation(math.radians(35), 4, "X") @
                   Matrix.Translation((0, 0, -0.08)))
            partner = min((b for b in bars if b is not first and len(b["path"]) > 4),
                          key=lambda b: (b["path"][0] - first["path"][0]).length, default=None)
            if partner is not None:      # the second bar bent across into the lump
                p0 = partner["path"][0]
                partner["path"] = [p0.lerp(centre, t / 12) + Vector((0, 0, -0.12 * math.sin(math.pi * t / 12)))
                                   for t in range(13)]
        return bm, bars
    return make


def piece_panel_leaning(seed, bays=2, lean=24.0):
    """A facade panel torn off and leaning against the wall it fell from: brick, one
    window opening, ragged all round. Its foot stands on the ground at +y, its head
    rests on the facade plane (y = 0)."""
    width, height = bays * BAY, FLOOR

    def make(level):
        x0 = BAY * 0.45
        outline = ragged(width, height, seed, 0.28, 3)

        def keep(x, z):
            if x0 < x < x0 + 0.95 and 0.95 < z < 2.6:
                return False
            return outline(x, z)
        mask, cw, ch = brick_mask(width, height, keep)
        bm = brick_wall(mask, cw, ch, seed=seed)
        rim = break_soot(mask, cw, ch)
        paint(bm, seed, dust=0.5, soot=rim, grime=0.2)
        base = height * math.sin(math.radians(lean))
        transform(bm, Matrix.Translation((0, base + WALL, 0)) @ Matrix.Rotation(math.radians(lean), 4, "X"))
        to_ground(bm, (), 0.03)
        return bm, []
    return make


def piece_panel_fallen(seed, width=2 * BAY, height=3.0, thick=0.18):
    """A precast concrete panel fallen flat and broken in three across its cracks, the
    bars still tying the pieces."""
    def make(level):
        rng = random.Random(seed)
        lines = [(rng.uniform(0.25, 0.4) * width, rng.uniform(-0.35, 0.35)),
                 (rng.uniform(0.6, 0.78) * width, rng.uniform(-0.35, 0.35))]
        bm, bars = new_bm(), []
        for k in range(3):
            def keep(x, z, k=k):
                edges = [x - (line[0] + line[1] * (z - height / 2) + 0.06 * fnoise((0, z, i), 2.5, seed))
                         for i, line in enumerate(lines)]
                index = sum(e > 0 for e in edges)
                gap = min(abs(e) for e in edges)
                return index == k and gap > 0.035 and ragged(width, height, seed, 0.12, 1)(x, z)
            cell = 0.07 * (1, 2, 4)[level]
            mask, cw, ch = grid_mask(width, height, keep, cell)
            part = plate(mask, cw, ch, thick, (CONCRETE, CONCRETE, CONCRETE, BREAK), smooth=3, seed=seed + k)
            if level == 0:
                refine(part, BREAK, 0.07)
                roughen(part, BREAK, 0.02, 6.0, seed + k)
            pivot = Vector(((k + 0.5) * width / 3, 0, 0))
            place = Matrix.Translation((-width / 2, height / 2, thick + 0.05 * k)) @ Matrix.Translation(pivot) @ \
                Matrix.Rotation(math.radians(rng.uniform(-5, 5)), 4, "Z") @ \
                Matrix.Rotation(math.radians(rng.uniform(-4, 4)), 4, "X") @ Matrix.Translation(-pivot) @ SLAB
            mask0, cw0, ch0 = grid_mask(width, height, keep, 0.07)
            bars += plate_bars(mask0, cw0, ch0, thick, place, rng, 0.25, 0.006, (0.08, 0.35), droop=0.6, wander=0.4,
                               ground=0.0, skip=0.35, layers_at=(0.5,))
            append(bm, part, place)
        to_ground(bm, bars, 0.01)
        paint(bm, seed, dust=0.7)
        return bm, bars
    return make


def piece_skirt(seed, bays=3, reach=1.6, h=0.75, mix=(0.2, 0.05, 0.75)):
    """Rubble banked against the foot of a wall (the wall at y = 0, x from 0): mostly
    the wall's own bricks, with lumps of concrete and plaster."""
    width = bays * BAY

    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        mound(bm, width, reach, h, seed, (0.2, 0.4, 0.8)[level], wall=True, centre=(width / 2, 0))
        shape = lambda x, y: mound_shape(x - width / 2, y, width, reach, h, seed, True)
        cover(bm, shape, (-0.15 * width, width * 1.15, 0.0, reach * 1.4), rng, level, mix, back=0.0)
        paint(bm, seed, dust=0.6, multiply=True, cavity=0.45)
        return bm, []
    return make


# name -> (maker, how its far levels are made: "regen" calls the maker per level,
# (ratio, ratio) decimates level 0).
BIG_A = [(raw_slab(41, 3.4, 2.6, 0.2), -2.2, 2.2, 20, -24, 0.1), (raw_slab(42, 2.6, 2.2, 0.2), 2.6, 1.4, -35, 16, 0.2),
         (piece_long(43, (0.3, 0.5), 3.4), 0.4, 3.6, 70, 12, 0.1), (piece_ibeam(44, 4.2, bend=0.12, twist=25), -0.6, 2.4, -15, -10, 0.35)]
BIG_B = [(raw_slab(51, 4.0, 3.0, 0.22), -3.0, 0.5, 10, 22, 0.1), (raw_slab(52, 3.0, 2.4, 0.22), 2.8, -0.8, 60, -18, 0.2),
         (raw_slab(53, 2.4, 2.0, 0.2), 0.3, 1.8, -40, 30, 0.0), (piece_long(54, (0.45, 0.45), 3.0), -0.8, -2.0, 25, -10, 0.1),
         (piece_ibeam(55, 5.0, bend=0.2, twist=50), 1.5, 0.3, 100, 12, 0.3),
         (piece_ibeam(56, 3.6, kink=0.5), -4.0, -1.5, -30, -6, 0.15)]
PIECES = {
    "Chunk_Concrete_S_A": (piece_chunk(1, (0.5, 0.36, 0.2), 6, 0.035, 0.014), (0.4, 0.12)),
    "Chunk_Concrete_S_B": (piece_chunk(2, (0.4, 0.34, 0.3), 7, 0.035, 0.014, slabby=False, formed=("+z",)), (0.4, 0.12)),
    "Chunk_Concrete_S_C": (piece_chunk(3, (0.7, 0.45, 0.16), 6, 0.04, 0.014, bars=2, bar_r=0.005), (0.4, 0.12)),
    "Chunk_Concrete_M_A": (piece_chunk(4, (1.2, 0.85, 0.42), 7, 0.055, 0.02, bars=4), (0.35, 0.1)),
    "Chunk_Concrete_M_B": (piece_chunk(5, (1.5, 0.9, 0.22), 7, 0.055, 0.02, bars=5, bar_r=0.006), (0.35, 0.1)),
    "Chunk_Concrete_L_A": (piece_chunk(6, (2.4, 1.6, 0.6), 8, 0.08, 0.03, bars=8, bar_r=0.008), (0.3, 0.08)),
    "Chunk_Concrete_L_B": (piece_chunk(7, (2.0, 1.7, 1.0), 9, 0.08, 0.03, bars=6, bar_r=0.01, slabby=False,
                                       formed=("+z", "-y")), (0.3, 0.08)),
    "Slab_Broken_A": (piece_slab(11, 3.4, 2.5, 0.2, 4.0), (0.35, 0.1)),
    "Slab_Broken_B": (piece_slab(12, 2.2, 1.8, 0.18, 11.0, 0.25), (0.35, 0.1)),
    "Column_Stump_A": (piece_column_stump(13), (0.35, 0.1)),
    "Column_Fallen_A": (piece_long(14, (0.45, 0.45), 3.2, 0.0125, 3), (0.35, 0.1)),
    "Beam_Broken_A": (piece_long(15, (0.3, 0.55), 3.8, 0.011, 2), (0.35, 0.1)),
    "Rebar_Bundle_A": (piece_rebar_bundle(16), "regen"),
    "Rebar_Tangle_A": (piece_rebar_tangle(17), "regen"),
    "Rebar_Tangle_B": (piece_rebar_tangle(18, 7, 0.7, 1.1), "regen"),
    "Rebar_Mat_A": (piece_rebar_mat(19), "regen"),
    "IBeam_Straight_A": (piece_ibeam(21, 4.6), "regen"),
    "IBeam_Bent_A": (piece_ibeam(22, 4.2, bend=0.22), "regen"),
    "IBeam_Twisted_A": (piece_ibeam(23, 5.0, bend=0.1, twist=95), "regen"),
    "IBeam_Buckled_A": (piece_ibeam(24, 3.6, kink=0.55, twist=20), "regen"),
    "Pipe_CastIron_Broken_A": (piece_pipe(25, "cast"), "regen"),
    "Pipe_Steel_Bent_A": (piece_pipe(26, "bent"), "regen"),
    "Duct_Crushed_A": (piece_duct(27), "regen"),
    "Bricks_Loose_A": (piece_bricks(28), "regen"),
    "Bricks_Loose_B": (piece_bricks(29, 90, 1.3), "regen"),
    "Glass_Shards_A": (piece_glass(31), "regen"),
    "Glass_Shards_B": (piece_glass(32, 110, 1.4, 0.32), "regen"),
    "WallHole_Brick_A": (piece_wall_hole_brick(33), (0.4, 0.12)),
    "WallHole_Concrete_A": (piece_wall_hole_concrete(34), (0.35, 0.1)),
    "WallEnd_Brick_L": (piece_wall_end(35, "l"), (0.4, 0.12)),
    "WallEnd_Brick_R": (piece_wall_end(36, "r"), (0.4, 0.12)),
    "WallEnd_Brick_Tall_L": (piece_wall_end(37, "l", 2), (0.4, 0.12)),
    "WallEnd_Brick_Tall_R": (piece_wall_end(38, "r", 2), (0.4, 0.12)),
    "Wall_Burnt_Shell_A": (piece_wall_shell(39), "regen"),
    "Corner_Collapsed_Brick_A": (piece_corner(40), "regen"),
    "Corner_Stub_Brick_A": (piece_corner(40, skirt=False), (0.4, 0.12)),
    "SlabEdge_Hanging_A": (piece_slab_edge(45), "regen"),
    "SlabEdge_Hanging_B": (piece_slab_edge(46, 3, 1.1), "regen"),
    "Panel_Leaning_Brick_A": (piece_panel_leaning(47), (0.4, 0.12)),
    "Panel_Fallen_Concrete_A": (piece_panel_fallen(48), "regen"),
    "Rubble_Skirt_A": (piece_skirt(49), "regen"),
    "Rubble_Skirt_B": (piece_skirt(50, 2, 2.2, 1.1, (0.4, 0.1, 0.5)), "regen"),
    "Rubble_Mixed_S_A": (piece_rubble(63, 1.9, 1.6, 0.5, mix=(0.3, 0.05, 0.65), scale=0.6), "regen"),
    "Rubble_Mixed_S_B": (piece_rubble(64, 1.4, 1.3, 0.4, mix=(0.55, 0.15, 0.3), scale=0.55), "regen"),
    "Rubble_Mixed_M_C": (piece_rubble(57, 4.6, 3.8, 1.3, mix=(0.4, 0.15, 0.45), scale=0.85), "regen"),
    "Rubble_Large_A": (piece_rubble(58, 10.5, 6.5, 2.6, wall=True, mix=(0.5, 0.25, 0.25), big=BIG_A), "regen"),
    "Rubble_Large_B": (piece_rubble(59, 12.0, 8.5, 3.0, mix=(0.55, 0.3, 0.15), big=BIG_B), "regen"),
    "Pancake_Stack_M_A": (piece_pancake(60, 3.8, 3.2, 3, 0.4, 0.2), "regen"),
    "Pancake_Stack_L_A": (piece_pancake(61, 7.6, 5.7, 4), "regen"),
    "Pancake_Stack_L_B": (piece_pancake(62, 9.5, 5.7, 5, 0.45), "regen"),
}


# --- export ---------------------------------------------------------------------------

def to_object(bm, name):
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    for part in PARTS:
        material = bpy.data.materials.get(part) or bpy.data.materials.new(part)
        mesh.materials.append(material)
    mesh.set_sharp_from_angle(angle=math.radians(38))
    return obj


def activate(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def triangle_count(obj):
    obj.data.calc_loop_triangles()
    return len(obj.data.loop_triangles)


def write_part(mesh, path, material=None):
    """The mesh's triangles of one material slot (all when None) as a native .mesh in the
    engine's frame, with vertex colours. Returns (triangles, low, high) or None."""
    mesh.calc_loop_triangles()
    count = len(mesh.loops)
    triangles = np.zeros(len(mesh.loop_triangles) * 3, dtype=np.int64)
    mesh.loop_triangles.foreach_get("loops", triangles)
    triangles = triangles.reshape(-1, 3)
    if material is not None:
        index = np.zeros(len(mesh.loop_triangles), dtype=np.int64)
        mesh.loop_triangles.foreach_get("material_index", index)
        triangles = triangles[index == material]
    if not len(triangles):
        return None
    positions = np.zeros(len(mesh.vertices) * 3)
    mesh.vertices.foreach_get("co", positions)
    loop_vertex = np.zeros(count, dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_vertex)
    normals = np.zeros(count * 3)
    mesh.corner_normals.foreach_get("vector", normals)
    uvs = np.zeros(count * 2)
    if mesh.uv_layers.active:
        mesh.uv_layers.active.data.foreach_get("uv", uvs)
    colours = np.ones(count * 4)
    attribute = mesh.color_attributes.get("Col")
    if attribute is not None and attribute.domain == "CORNER":
        attribute.data.foreach_get("color", colours)
    p = positions.reshape(-1, 3)[loop_vertex]
    n = wa.normalize(normals.reshape(-1, 3))
    # Blender (x, y, z) -> engine (x, z, y); left-handed, so the winding is reversed.
    rows = np.concatenate([p[:, [0, 2, 1]], n[:, [0, 2, 1]],
                           np.stack([uvs[0::2], 1.0 - uvs[1::2]], axis=1), colours.reshape(-1, 4)], axis=1)
    used = np.unique(triangles.reshape(-1))
    rows = np.round(rows[used], 5)
    unique, inverse = np.unique(rows, axis=0, return_inverse=True)
    remap = np.zeros(count, dtype=np.int64)
    remap[used] = inverse.reshape(-1)
    mb = wa.MeshBuilder()
    mb.p = [tuple(r) for r in unique[:, 0:3].tolist()]
    mb.n = [tuple(r) for r in unique[:, 3:6].tolist()]
    mb.uv = [tuple(r) for r in unique[:, 6:8].tolist()]
    mb.c = [tuple(r) for r in unique[:, 8:12].tolist()]
    mb.t = [None] * len(unique)
    mb.idx = [tuple(r) for r in remap[triangles][:, ::-1].tolist()]
    mb.write_native(Path(path))
    return len(mb.idx), unique[:, 0:3].min(axis=0).tolist(), unique[:, 0:3].max(axis=0).tolist()


def decimated(obj, target=None, ratio=None):
    have = triangle_count(obj)
    copy = obj.copy()
    copy.data = obj.data.copy()
    bpy.context.scene.collection.objects.link(copy)
    ratio = ratio if ratio is not None else target / max(have, 1)
    if ratio < 0.97:
        modifier = copy.modifiers.new("Decimate", "DECIMATE")
        modifier.ratio = ratio
        modifier.use_collapse_triangulate = True
        activate(copy)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    return copy


def bake_level(name, solid, bars, level, out):
    """One level of a piece: the solid with its bars, written per part. Returns
    (mesh, {part: triangles}, total, low, high)."""
    bm = bmesh.new()
    bm.from_mesh(solid.data)
    add_bars(bm, bars, level)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(f"{name}_LOD{level}")
    bm.to_mesh(mesh)
    bm.free()
    for part in PARTS:
        mesh.materials.append(bpy.data.materials[part])
    mesh.set_sharp_from_angle(angle=math.radians(38))
    parts, total = {}, 0
    low, high = np.full(3, 1e9), np.full(3, -1e9)
    for index, part in enumerate(PARTS):
        path = out / f"{name}_{part}_LOD{level}.mesh"
        written = write_part(mesh, path, index)
        if written is None:
            path.unlink(missing_ok=True)
            continue
        parts[part] = written[0]
        total += written[0]
        low, high = np.minimum(low, written[1]), np.maximum(high, written[2])
    return mesh, parts, total, low, high


def build(job):
    """Every piece's level 0, then the reduced levels lod_policy asks for: made again
    with less detail ("regen") or decimated from level 0; a reduced level that keeps
    less than lod_policy.MIN_KEEP of the level before it is replaced by decimating
    that level (it would pop)."""
    out, work = Path(job["out"]), Path(job["work"])
    out.mkdir(parents=True, exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    BRICK_RECTS[:] = [tuple(r) for r in job.get("brick_rects", [])]
    for part in PARTS:
        bpy.data.materials.get(part) or bpy.data.materials.new(part)
    report_path = work / "build.json"
    report = json.loads(report_path.read_text(encoding="utf-8")) if report_path.exists() else {}
    only = job.get("only")
    column = 0
    for name, (maker, far) in PIECES.items():
        if only and name not in only:
            continue
        for stale in out.glob(f"{name}_*_LOD*.mesh"):
            stale.unlink()
        bm, bars = maker(0)
        base = to_object(bm, f"{name}_solid0")
        mesh, parts, total, low, high = bake_level(name, base, bars, 0, out)
        size = float(max(high - low))
        plan = lod_policy.plan(total, size)
        entry = {"parts": {part: [count] for part, count in parts.items()}, "triangles": [total],
                 "low": low.tolist(), "high": high.tolist(), "distances": list(plan.distances)}
        keep = bpy.data.objects.new(name, mesh)          # the .blend keeps level 0, bars and all
        bpy.context.scene.collection.objects.link(keep)
        keep.location = (column * 14.0, 0, 0)
        column += 1
        previous, previous_bars = base, bars
        for level in range(1, plan.levels):
            aim = entry["triangles"][-1]
            made = None
            if far == "regen":
                bm, level_bars = maker(level)
                solid = to_object(bm, f"{name}_solid{level}")
                made = (solid, level_bars) + bake_level(name, solid, level_bars, level, out)
                if not lod_policy.MIN_KEEP * aim <= made[4] < 0.9 * aim:
                    bpy.data.meshes.remove(made[2])
                    bpy.data.objects.remove(solid, do_unlink=True)
                    made = None
            if made is None:             # decimated from the level before; less when the far
                ratio = lod_policy.TARGET_KEEP[level - 1] / (lod_policy.TARGET_KEEP[level - 2] if level > 1 else 1.0)
                for ratio in (ratio, 0.6, 0.8):          # level's bars drop it below MIN_KEEP
                    if made is not None:
                        bpy.data.meshes.remove(made[2])
                        bpy.data.objects.remove(made[0], do_unlink=True)
                    solid = decimated(previous, ratio=ratio)
                    solid.data.set_sharp_from_angle(angle=math.radians(38))
                    made = (solid, previous_bars) + bake_level(name, solid, previous_bars, level, out)
                    if made[4] >= lod_policy.MIN_KEEP * aim:
                        break
            solid, level_bars, mesh, parts, total = made[:5]
            if not lod_policy.MIN_KEEP * aim <= total < aim:
                for part in parts:
                    (out / f"{name}_{part}_LOD{level}.mesh").unlink(missing_ok=True)
                bpy.data.meshes.remove(mesh)
                bpy.data.objects.remove(solid, do_unlink=True)
                break
            for part, count in parts.items():
                entry["parts"].setdefault(part, [0] * level)
            for part in entry["parts"]:
                entry["parts"][part].append(parts.get(part, 0))
            entry["triangles"].append(total)
            bpy.data.meshes.remove(mesh)
            if previous is not base:
                bpy.data.objects.remove(previous, do_unlink=True)
            previous, previous_bars = solid, level_bars
        if previous is not base:
            bpy.data.objects.remove(previous, do_unlink=True)
        # One coarse mesh of the solid (no bars), for a mesh collider.
        coarse = decimated(base, target=min(2500, triangle_count(base)))
        write_part(coarse.data, out / f"{name}_Collision.mesh")
        bpy.data.objects.remove(coarse, do_unlink=True)
        bpy.data.objects.remove(base, do_unlink=True)
        report[name] = entry
        print("BUILT", name, entry["triangles"], [round(h - l, 2) for l, h in zip(low, high)], flush=True)
        report_path.write_text(json.dumps(report, indent=1), encoding="utf-8")
    if not only:
        bpy.ops.wm.save_as_mainfile(filepath=str(work / "ruins.blend"))
    print("DONE build")


# --- scans ----------------------------------------------------------------------------

def cycles_scene(samples=1):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        preferences.compute_device_type = "OPTIX"
        preferences.get_devices()
        for device in preferences.devices:
            device.use = True
        scene.cycles.device = "GPU"
    except Exception as failure:
        print("Cycles on the CPU:", failure)
    scene.cycles.samples = samples
    return scene


def principled(material):
    if not material or not material.use_nodes:
        return None
    return next((n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)


def import_joined(job):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=job["source"])
    meshes = sorted((o for o in bpy.context.scene.objects if o.type == "MESH"), key=lambda o: o.name)
    if job.get("objects") is not None:
        keep = [meshes[i] for i in job["objects"]]
        for obj in meshes:
            if obj not in keep:
                bpy.data.objects.remove(obj, do_unlink=True)
        meshes = keep
    activate(meshes[0])
    for obj in meshes:
        obj.select_set(True)
    if len(meshes) > 1:
        bpy.ops.object.join()
    body = bpy.context.active_object
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    if job.get("rotate"):
        turn = Matrix.Identity(4)
        for angle, axis in zip(job["rotate"], "XYZ"):
            turn = Matrix.Rotation(math.radians(angle), 4, axis) @ turn
        body.data.transform(turn)
    return body


def coordinates(mesh):
    co = np.zeros(len(mesh.vertices) * 3)
    mesh.vertices.foreach_get("co", co)
    return co.reshape(-1, 3)


def delete_vertices(obj, mask):
    activate(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_mode(type="VERT")
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
    obj.data.vertices.foreach_set("select", mask)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.delete(type="VERT")
    bpy.ops.object.mode_set(mode="OBJECT")


def ground_of(mesh):
    """(ground height, top, the ground plane's slopes) of a scan standing on its ground:
    the low tenth of its up-facing area is ground (import_vehicle.ground_of)."""
    count = len(mesh.polygons)
    centre, normal, area = np.zeros(count * 3), np.zeros(count * 3), np.zeros(count)
    mesh.polygons.foreach_get("center", centre)
    mesh.polygons.foreach_get("normal", normal)
    mesh.polygons.foreach_get("area", area)
    centre, normal = centre.reshape(-1, 3), normal.reshape(-1, 3)
    up = normal[:, 2] > 0.8
    order = np.argsort(centre[up, 2])
    total = np.cumsum(area[up][order])
    ground = centre[up, 2][order][np.searchsorted(total, 0.1 * total[-1])]
    top = np.percentile(coordinates(mesh)[:, 2], 99.5)
    band = up & (np.abs(centre[:, 2] - ground) < 0.04 * (top - ground))
    weight = np.sqrt(area[band])
    system = np.column_stack([centre[band, 0], centre[band, 1], np.ones(band.sum())]) * weight[:, None]
    (a, b, _), *_ = np.linalg.lstsq(system, centre[band, 2] * weight, rcond=None)
    return ground, top, (a, b)


def largest_piece(obj, also=0.02):
    """Keeps the largest connected piece and sizeable pieces within its footprint."""
    mesh = obj.data
    count = len(mesh.vertices)
    edges = np.zeros(len(mesh.edges) * 2, dtype=np.int64)
    mesh.edges.foreach_get("vertices", edges)
    e0, e1 = edges[0::2], edges[1::2]
    label = np.arange(count)
    while True:
        low = np.minimum(label[e0], label[e1])
        spread = label.copy()
        np.minimum.at(spread, e0, low)
        np.minimum.at(spread, e1, low)
        for _ in range(6):
            spread = spread[spread]
        if np.array_equal(spread, label):
            break
        label = spread
    co = coordinates(mesh)
    sizes = np.bincount(label, minlength=count)
    largest = sizes.argmax()
    inside = co[label == largest]
    low, high = inside.min(axis=0), inside.max(axis=0)
    keep = label == largest
    for piece in np.nonzero(sizes >= also * sizes[largest])[0]:
        centre = co[label == piece].mean(axis=0)
        if piece != largest and np.all(centre[:2] > low[:2]) and np.all(centre[:2] < high[:2]):
            keep |= label == piece
    if not keep.all():
        delete_vertices(obj, ~keep)


def write_levels(obj, name, out, report):
    """Level 0 (the object as it is) and the reduced levels lod_policy gives it, by
    decimation to lod_policy.TARGET_KEEP of level 0; their counts and distances into
    the report."""
    for stale in out.glob(f"{name}_LOD*.mesh"):
        stale.unlink()
    written = write_part(obj.data, out / f"{name}_LOD0.mesh")
    report["triangles"] = [written[0]]
    report["low"], report["high"] = written[1], written[2]
    size = max(h - l for l, h in zip(written[1], written[2]))
    plan = lod_policy.plan(written[0], size)
    report["distances"] = list(plan.distances)
    for level in range(1, plan.levels):
        piece = decimated(obj, target=written[0] * lod_policy.TARGET_KEEP[level - 1])
        count = write_part(piece.data, out / f"{name}_LOD{level}.mesh")[0]
        bpy.data.objects.remove(piece, do_unlink=True)
        if not lod_policy.MIN_KEEP * report["triangles"][-1] <= count < report["triangles"][-1]:
            (out / f"{name}_LOD{level}.mesh").unlink()
            break
        report["triangles"].append(count)


def trim_outline(obj, spec):
    """A patch of scanned ground cut to an irregular outline (spec: radius, the share of
    the half extents kept; noise, how much the outline wavers) and its new edge
    feathered down into the ground (spec: feather, metres in from the edge; depth),
    so it ends in the ground it lies on instead of a flat ragged sheet."""
    co = coordinates(obj.data)
    low, high = co.min(axis=0), co.max(axis=0)
    centre, half = (low + high) / 2, (high - low) / 2
    radius, wobble = spec.get("radius", 0.85), spec.get("noise", 0.25)
    u, v = (co[:, 0] - centre[0]) / half[0], (co[:, 1] - centre[1]) / half[1]
    angle = np.arctan2(v, u)
    reach = radius * (1.0 + wobble * np.array([noise.noise(Vector((math.cos(a) * 1.7, math.sin(a) * 1.7, 4.0)))
                                               for a in angle]))
    delete_vertices(obj, np.hypot(u, v) > reach)
    mesh = obj.data
    bm = bmesh.new()
    bm.from_mesh(mesh)
    edge = [v.co.copy() for v in bm.verts if any(e.is_boundary for e in v.link_edges)]
    if edge:
        from mathutils.kdtree import KDTree
        tree = KDTree(len(edge))
        for k, p in enumerate(edge):
            tree.insert(Vector((p.x, p.y, 0.0)), k)
        tree.balance()
        width, depth = spec.get("feather", 0.5), spec.get("depth", 0.06)
        for vert in bm.verts:
            _, _, distance = tree.find(Vector((vert.co.x, vert.co.y, 0.0)))
            if distance < width:
                vert.co.z -= depth * (1.0 - distance / width) ** 1.5
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()


def scan(job):
    name, work, out = job["name"], Path(job["work"]), Path(job["out"])
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    body = import_joined(job)
    activate(body)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.remove_doubles(threshold=1e-6 * max(body.dimensions))
    bpy.ops.object.mode_set(mode="OBJECT")
    if job.get("crop"):
        co = coordinates(body.data)
        low, high = co.min(axis=0), co.max(axis=0)
        crop_low = low + np.array(job["crop"]["low"]) * (high - low)
        crop_high = low + np.array(job["crop"]["high"]) * (high - low)
        delete_vertices(body, np.any((co < crop_low) | (co > crop_high), axis=1))
    cut_share = job.get("cut")
    if cut_share is not None:
        ground, top, (a, b) = ground_of(body.data)
        normal = Vector((-a, -b, 1.0)).normalized()
        if normal.angle(Vector((0, 0, 1))) < math.radians(15):
            body.data.transform(normal.rotation_difference(Vector((0, 0, 1))).to_matrix().to_4x4())
            body.data.update()
            ground, top, _ = ground_of(body.data)
        activate(body)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_mode(type="VERT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.mesh.bisect(plane_co=(0, 0, ground + cut_share * (top - ground)), plane_no=(0, 0, 1), clear_inner=True)
        bpy.ops.mesh.select_all(action="DESELECT")
        bpy.ops.object.mode_set(mode="OBJECT")
    if job.get("largest", True):
        largest_piece(body, job.get("also", 0.02))
    co = coordinates(body.data)
    low, high = co.min(axis=0), co.max(axis=0)
    if job.get("height"):
        scale = job["height"] / (high[2] - low[2])
    else:
        scale = job["size"] / max(high[0] - low[0], high[1] - low[1])
    centre = (low + high) / 2
    body.data.transform(Matrix.Scale(scale, 4) @ Matrix.Translation((-centre[0], -centre[1], -low[2])))
    body.data.transform(Matrix.Translation((0, 0, -job.get("sink", 0.0))))
    body.data.update()
    if job.get("trim"):
        trim_outline(body, job["trim"])
    source_triangles = triangle_count(body)

    # The dense scan reduced to level 0 and its look baked onto the reduced mesh's atlas.
    scene = cycles_scene()
    low_obj = decimated(body, target=job["triangles"])
    low_obj.name = name
    for layer in [layer.name for layer in low_obj.data.uv_layers]:
        low_obj.data.uv_layers.remove(low_obj.data.uv_layers[layer])
    for obj in (body, low_obj):
        obj.data.polygons.foreach_set("use_smooth", [True] * len(obj.data.polygons))
    low_obj.data.uv_layers.new(name="Atlas")
    activate(low_obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.003)
    bpy.ops.object.mode_set(mode="OBJECT")
    surfaces = []
    for slot in body.material_slots:
        tree = slot.material.node_tree
        output = next(n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output)
        emission = tree.nodes.new("ShaderNodeEmission")
        colour = principled(slot.material).inputs["Base Color"] if principled(slot.material) else None
        if colour is not None and colour.is_linked:
            tree.links.new(colour.links[0].from_socket, emission.inputs["Color"])
        elif colour is not None:
            emission.inputs["Color"].default_value = colour.default_value
        else:
            image = next((n for n in tree.nodes if n.type == "TEX_IMAGE"), None)
            if image:
                tree.links.new(image.outputs[0], emission.inputs["Color"])
        lit = output.inputs["Surface"].links[0].from_socket if output.inputs["Surface"].is_linked else None
        surfaces.append((tree, output, emission.outputs[0], lit))
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    node = material.node_tree.nodes.new("ShaderNodeTexImage")
    material.node_tree.nodes.active = node
    low_obj.data.materials.clear()
    low_obj.data.materials.append(material)
    reach = job.get("reach", 0.012) * max(body.dimensions)
    size = job.get("texture", 2048)
    maps = {}
    for kind, tag, space, samples, from_scan in (("EMIT", "color", "sRGB", 1, True),
                                                 ("NORMAL", "normal", "Non-Color", 1, True),
                                                 ("AO", "ao", "Non-Color", 32, False)):
        image = bpy.data.images.new(f"{name}_{tag}", size, size, alpha=False)
        image.colorspace_settings.name = space
        node.image = image
        scene.cycles.samples = samples
        body.hide_render = not from_scan
        for tree, output, unlit, lit in surfaces:      # colour as scanned; normals with the source's normal map
            tree.links.new(unlit if kind == "EMIT" or lit is None else lit, output.inputs["Surface"])
        activate(low_obj)
        body.select_set(from_scan)
        if from_scan:
            bpy.ops.object.bake(type=kind, margin=8, use_clear=True, use_selected_to_active=True,
                                cage_extrusion=reach, max_ray_distance=reach * 2.5)
        else:
            bpy.ops.object.bake(type=kind, margin=8, use_clear=True)
        image.filepath_raw = str(work / f"{name}_{tag}.png")
        image.file_format = "PNG"
        image.save()
        maps[tag] = str(work / f"{name}_{tag}.png")
    bpy.data.objects.remove(body, do_unlink=True)
    report = {"name": name, "maps": maps, "triangles": [], "source_triangles": source_triangles}
    write_levels(low_obj, name, out, report)
    bpy.ops.wm.save_as_mainfile(filepath=str(work / f"{name}.blend"))
    (work / f"{name}.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    print("SCANNED", json.dumps(report))


def keep_model(job):
    """A textured model kept on its own UV map: one object taken, laid flat, scaled, bent."""
    name, work, out = job["name"], Path(job["work"]), Path(job["out"])
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    body = import_joined(job)
    co = coordinates(body.data)
    low, high = co.min(axis=0), co.max(axis=0)
    span = high - low
    thin = int(np.argmin(span))
    centre = (low + high) / 2
    # The sheet's thin axis to z, its long side to x, centred.
    order = [k for k in sorted(range(3), key=lambda k: -span[k]) if k != thin] + [thin]
    basis = Matrix([[1.0 if order[r] == c else 0.0 for c in range(3)] for r in range(3)])
    if basis.determinant() < 0:
        basis[1] = -basis[1]
    body.data.transform(basis.to_4x4() @ Matrix.Translation(-Vector(centre)))
    scale = job["size"] / span[order[0]]
    body.data.transform(Matrix.Scale(scale, 4))
    activate(body)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    if job.get("cuts", 0):
        bpy.ops.mesh.subdivide(number_cuts=job["cuts"])
    bpy.ops.object.mode_set(mode="OBJECT")
    co = coordinates(body.data)
    half = (co.max(axis=0) - co.min(axis=0)) / 2
    seed = job.get("seed", 1)
    bend, twist, crumple = (math.radians(job.get(k, 0.0)) for k in ("bend", "twist", "crumple"))
    fold_at = job.get("fold_at", 0.2)
    for v in body.data.vertices:
        p = v.co.copy()
        t = p.x / half[0]                       # -1 .. 1 along the sheet
        # A fold across the sheet at fold_at, the far part turned up by `bend`.
        k = max(0.0, t - fold_at) * half[0]
        if bend and k > 0:
            radius = 0.12
            angle = min(k / radius, bend)
            rest = k - angle * radius
            x0 = fold_at * half[0]
            p = Vector((x0 + radius * math.sin(angle) + rest * math.cos(angle) - p.z * math.sin(angle), p.y,
                        radius * (1 - math.cos(angle)) + rest * math.sin(angle) + p.z * math.cos(angle)))
        if twist:
            a = twist * t
            p = Vector((p.x, p.y * math.cos(a) - p.z * math.sin(a), p.y * math.sin(a) + p.z * math.cos(a)))
        if crumple:
            p.z += crumple * 0.12 * (fnoise((v.co.x, v.co.y, 0), 1.4, seed) + 0.5 * fnoise((v.co.x, v.co.y, 3), 3.5, seed))
        v.co = p
    if job.get("lean"):
        body.data.transform(Matrix.Rotation(math.radians(job["lean"]), 4, "Y"))
    co = coordinates(body.data)
    body.data.transform(Matrix.Translation((-(co[:, 0].min() + co[:, 0].max()) / 2, -(co[:, 1].min() + co[:, 1].max()) / 2,
                                            -co[:, 2].min() + 0.004)))
    body.data.update()
    body.data.polygons.foreach_set("use_smooth", [True] * len(body.data.polygons))
    maps = {}
    shader = principled(body.material_slots[0].material)
    for tag, socket in (("color", "Base Color"), ("orm", "Roughness"), ("normal", "Normal")):
        node = shader.inputs[socket].links[0].from_node if shader.inputs[socket].is_linked else None
        while node is not None and node.type != "TEX_IMAGE":
            linked = [i for i in node.inputs if i.is_linked]
            node = linked[0].links[0].from_node if linked else None
        if node is not None:
            node.image.filepath_raw = str(work / f"{name}_{tag}.png")
            node.image.file_format = "PNG"
            node.image.save()
            maps[tag] = str(work / f"{name}_{tag}.png")
    report = {"name": name, "maps": maps, "triangles": []}
    write_levels(body, name, out, report)
    bpy.ops.wm.save_as_mainfile(filepath=str(work / f"{name}.blend"))
    (work / f"{name}.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    print("KEPT", json.dumps(report))


# --- rendering what was exported ---------------------------------------------------------

def engine_mesh(path, position, yaw, name):
    """A native .mesh read back as a Blender object, placed as the engine would place it
    (position in the engine's frame, yaw about its y axis, radians)."""
    p, n, uv, c, idx = wa.read_native_mesh(path)
    cos, sin = math.cos(yaw), math.sin(yaw)
    turn = np.array([[cos, 0, sin], [0, 1, 0], [-sin, 0, cos]])        # glm::rotate about y
    p = p @ turn.T + np.array(position)
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(p[:, [0, 2, 1]].tolist(), [], idx[:, ::-1].tolist())
    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
    loops = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loops)
    layer = mesh.uv_layers.new(name="UV")
    layer.data.foreach_set("uv", np.stack([uv[loops, 0], 1.0 - uv[loops, 1]], axis=1).reshape(-1))
    # Alpha apart (Cycles reads a colour attribute as premultiplied: alpha 0 would
    # blow the colour up to white), as the "Mask" attribute the material mixes by.
    corner = c[loops].copy()
    mask = np.repeat(corner[:, 3:4], 4, axis=1)
    mask[:, 3] = 1.0
    mesh.color_attributes.new("Mask", "FLOAT_COLOR", "CORNER").data.foreach_set("color", mask.reshape(-1))
    corner[:, 3] = 1.0
    colour = mesh.color_attributes.new("Col", "FLOAT_COLOR", "CORNER")
    colour.data.foreach_set("color", corner.reshape(-1))
    mesh.color_attributes.active_color = colour
    mesh.color_attributes.render_color_index = mesh.color_attributes.find("Col")
    normals = (n @ turn.T)[:, [0, 2, 1]]
    normals[np.linalg.norm(normals, axis=1) < 0.5] = (0.0, 0.0, 1.0)
    mesh.normals_split_custom_set_from_vertices(wa.normalize(normals).tolist())
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


RENDER_MATERIALS = {}


def render_material(spec):
    """The engine material approximated with nodes: texture (world-space box projection
    when triplanar, else the UV map) x tint x vertex colour; vertex alpha masking the
    texture when the material says so."""
    key = json.dumps(spec, sort_keys=True)
    if key in RENDER_MATERIALS:
        return RENDER_MATERIALS[key]
    material = bpy.data.materials.new("m")
    material.use_nodes = True
    nodes, links = material.node_tree.nodes, material.node_tree.links
    shader = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
    shader.inputs["Roughness"].default_value = spec.get("roughness", 0.85)
    shader.inputs["Metallic"].default_value = spec.get("metallic_look", 0.0)
    base = spec.get("baseColor", [1, 1, 1])
    colour = None
    if spec.get("color"):
        image = nodes.new("ShaderNodeTexImage")
        image.image = bpy.data.images.load(spec["color"], check_existing=True)
        if spec.get("triplanar"):
            image.projection = "BOX"
            image.projection_blend = 0.25
            geometry = nodes.new("ShaderNodeNewGeometry")
            mapping = nodes.new("ShaderNodeMapping")
            mapping.inputs["Scale"].default_value = (1.0 / spec["triplanar"],) * 3
            links.new(geometry.outputs["Position"], mapping.inputs["Vector"])
            links.new(mapping.outputs[0], image.inputs["Vector"])
        tint = nodes.new("ShaderNodeMix")
        tint.data_type = "RGBA"
        tint.blend_type = "MULTIPLY"
        tint.inputs[0].default_value = 1.0
        links.new(image.outputs["Color"], tint.inputs[6])
        t = spec.get("tint", [1, 1, 1])
        tint.inputs[7].default_value = (t[0] * base[0], t[1] * base[1], t[2] * base[2], 1.0)
        colour = tint.outputs[2]
        bump = nodes.new("ShaderNodeBump")
        bump.inputs["Strength"].default_value = 0.35
        bump.inputs["Distance"].default_value = 0.02
        links.new(image.outputs["Color"], bump.inputs["Height"])
        links.new(bump.outputs[0], shader.inputs["Normal"])
    if spec.get("vertex"):
        attribute = nodes.new("ShaderNodeVertexColor")
        attribute.layer_name = "Col"
        plain = nodes.new("ShaderNodeMix")
        plain.data_type = "RGBA"
        plain.blend_type = "MULTIPLY"
        plain.inputs[0].default_value = 1.0
        plain.inputs[7].default_value = (base[0], base[1], base[2], 1.0)
        links.new(attribute.outputs["Color"], plain.inputs[6])
        if colour is not None:
            textured = nodes.new("ShaderNodeMix")
            textured.data_type = "RGBA"
            textured.blend_type = "MULTIPLY"
            textured.inputs[0].default_value = 1.0
            links.new(colour, textured.inputs[6])
            links.new(attribute.outputs["Color"], textured.inputs[7])
            colour = textured.outputs[2]
            if spec.get("mask"):
                mix = nodes.new("ShaderNodeMix")
                mix.data_type = "RGBA"
                mask = nodes.new("ShaderNodeVertexColor")
                mask.layer_name = "Mask"
                links.new(mask.outputs["Color"], mix.inputs[0])
                links.new(plain.outputs[2], mix.inputs[6])
                links.new(colour, mix.inputs[7])
                colour = mix.outputs[2]
        else:
            colour = plain.outputs[2]
    if colour is not None:
        links.new(colour, shader.inputs["Base Color"])
    else:
        shader.inputs["Base Color"].default_value = (base[0], base[1], base[2], 1.0)
    if spec.get("alpha") is not None:          # a blended material (glass)
        shader.inputs["Alpha"].default_value = spec["alpha"]
        if hasattr(material, "blend_method"):
            material.blend_method = "BLEND"
    material.use_backface_culling = False
    RENDER_MATERIALS[key] = material
    return material


def figure(x, y):
    """A 1.8 m figure for scale."""
    bm = bmesh.new()
    for centre, size in (((0, 0, 0.45), (0.14, 0.14, 0.9)), ((0.0, 0, 0.45), (0.3, 0.16, 0.9)),
                         ((0, 0, 1.2), (0.42, 0.22, 0.62)), ((0, 0, 1.66), (0.2, 0.22, 0.26))):
        bmesh.ops.create_cube(bm, size=1.0, matrix=Matrix.Translation((x + centre[0], y + centre[1], centre[2])) @
                              Matrix.Diagonal((*size, 1.0)))
    for arm in (-0.27, 0.27):
        bmesh.ops.create_cube(bm, size=1.0, matrix=Matrix.Translation((x + arm, y, 1.15)) @ Matrix.Diagonal((0.1, 0.12, 0.7, 1.0)))
    mesh = bpy.data.meshes.new("figure")
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new("figure", mesh)
    material = bpy.data.materials.new("figure")
    material.use_nodes = True
    principled(material).inputs["Base Color"].default_value = (0.9, 0.35, 0.05, 1)
    mesh.materials.append(material)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def render(job):
    for item in job["items"]:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        RENDER_MATERIALS.clear()
        scene = cycles_scene(job.get("samples", 48))
        scene.render.resolution_x, scene.render.resolution_y = job.get("resolution", (1280, 800))
        scene.view_settings.view_transform = "Standard"
        low, high = Vector((1e9,) * 3), Vector((-1e9,) * 3)
        for k, part in enumerate(item["parts"]):
            position = list(part.get("position", (0, 0, 0)))
            position[1] += item.get("lift", 0.0)
            obj = engine_mesh(part["mesh"], position, part.get("yaw", 0.0), f"part{k}")
            obj.data.materials.append(render_material(part["material"]))
            for corner in obj.bound_box:
                low, high = Vector(map(min, low, corner)), Vector(map(max, high, corner))
        size, centre = high - low, (low + high) / 2
        figure(low.x - 0.7, centre.y + min(size.y * 0.25, 1.0))
        low.x -= 1.1
        high.z = max(high.z, 1.8)
        size, centre = high - low, (low + high) / 2
        ground = bpy.data.meshes.new("ground")
        ground.from_pydata([(-200, -200, 0), (200, -200, 0), (200, 200, 0), (-200, 200, 0)], [], [(0, 1, 2, 3)])
        ground_obj = bpy.data.objects.new("ground", ground)
        ground.materials.append(render_material(job.get("ground", {"baseColor": [0.22, 0.21, 0.2]})))
        scene.collection.objects.link(ground_obj)
        world = bpy.data.worlds.new("Sky")
        world.use_nodes = True
        world.node_tree.nodes["Background"].inputs[0].default_value = (0.75, 0.8, 0.9, 1)
        world.node_tree.nodes["Background"].inputs[1].default_value = 0.9
        scene.world = world
        sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
        sun.data.energy = 3.2
        sun.data.angle = math.radians(3)
        sun.rotation_euler = (math.radians(52), 0, math.radians(item.get("sun", 35)))
        scene.collection.objects.link(sun)
        camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
        scene.collection.objects.link(camera)
        scene.camera = camera
        camera.data.lens = 40
        reach = max(size.x, size.y, size.z * 1.4, 1.2) * 1.25 + 0.6
        views = item.get("views", [(-62, 0.38)])
        for index, (angle, rise) in enumerate(views):
            eye = centre + Vector((math.cos(math.radians(angle)) * reach, math.sin(math.radians(angle)) * reach,
                                   reach * rise))
            camera.location = eye
            camera.rotation_euler = (centre - eye).to_track_quat("-Z", "Y").to_euler()
            camera.data.clip_end = reach * 20
            scene.render.filepath = item["out"] if index == 0 else item["out"].replace(".png", f"_{index}.png")
            bpy.ops.render.render(write_still=True)
        print("RENDERED", item["out"], flush=True)


def main():
    job = json.loads(Path(sys.argv[sys.argv.index("--") + 1]).read_text(encoding="utf-8"))
    {"build": build, "scan": scan, "keep": keep_model, "render": render}[job["mode"]](job)


if __name__ == "__main__":
    main()
