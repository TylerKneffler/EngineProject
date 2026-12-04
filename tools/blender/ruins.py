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
  Break     broken faces with the aggregate showing, world-space projection; reinforcing
            bars ride in this part with vertex alpha 0 (Material::vertexAlphaMasksTextures:
            plain rust colour, no texture)
  Brick     brickwork on the mesh's UV map (courses of 1.5 m / 19), so the toothed
            breaks follow the courses
  Plaster   the inside face of walls, UV map
  Steel     rusted steel sections, pipes and ducts, world-space projection
  Rubble    the fine rubble of piles (brick and mortar fragments), world-space projection
  Glass     shards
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
import woodland_assets as wa  # noqa: E402

PARTS = ["Concrete", "Break", "Brick", "Plaster", "Steel", "Rubble", "Glass"]
CONCRETE, BREAK, BRICK, PLASTER, STEEL, RUBBLE, GLASS = range(7)
BAY, FLOOR, WALL = 1.9, 3.3, 0.35
COURSE = 1.5 / 19           # one brick course of the brick texture at 1.5 m a repeat
HALF_BRICK = 0.105
BRICK_REPEAT = 1.5
# Linear albedo the vertex colours give each part (the concrete textures are divided by
# their mean colour in the material, so this is the tone seen).
TONE = {CONCRETE: (0.30, 0.29, 0.27), BREAK: (0.34, 0.32, 0.29), BRICK: (0.92, 0.9, 0.88),
        PLASTER: (0.8, 0.78, 0.74), STEEL: (0.9, 0.85, 0.8), RUBBLE: (0.62, 0.62, 0.64), GLASS: (1, 1, 1)}
DUST = (0.40, 0.38, 0.34)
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


def stamp(bm, mesh, matrix):
    """A copy of a library mesh placed by matrix."""
    copy = mesh.copy()
    copy.transform(matrix)
    bm.from_mesh(copy)
    bpy.data.meshes.remove(copy)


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


def box_uv(bm, mats, scale=BRICK_REPEAT):
    """Object-space box projection onto the UV map, `scale` metres a repeat."""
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


def paint(bm, seed=0, dust=0.5, soot=None, tone=None, skip=()):
    """Vertex colours: each part's tone, mottled; dust lightens what faces up; `soot`
    (a function of the position giving 0..1) blackens."""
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
            if f.material_index != GLASS:
                k = min(max(dust * up * (0.65 + 0.5 * fnoise(p, 1.7, seed + 9)), 0.0), 1.0)
                if f.material_index in (BRICK, PLASTER, STEEL, RUBBLE):
                    k *= 0.55          # these textures keep their colour; dust only greys them
                    c = c * (1 - k) + Vector((0.78, 0.74, 0.68)) * k
                else:
                    c = c * (1 - k) + Vector(DUST) * k
                if soot is not None:
                    c = c * (1.0 - 0.9 * min(max(soot(p), 0.0), 1.0))
            loop[col] = (c.x, c.y, c.z, 1.0)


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
    """Reinforcing bars as tubes: 6 sides near, 4 at the middle level with half the
    points, and at the far level only bars marked "far", three-sided."""
    for bar in bars:
        if level == 2 and not bar.get("far"):
            continue
        pts = straighten(bar["path"], (9.0, 20.0, 40.0)[level])
        if len(pts) < 2:
            continue
        sides = (5, 4, 3)[level]
        radius = bar["r"] * (1.0, 1.1, 1.6)[level]
        rings = [[p + radius * (math.cos(2 * math.pi * k / sides) * u + math.sin(2 * math.pi * k / sides) * v)
                  for k in range(sides)] for p, u, v in frames(pts)]
        shade = bar.get("shade", 1.0)
        loft(bm, rings, BREAK, bar=True, colour=(RUST[0] * shade, RUST[1] * shade, RUST[2] * shade, 0.0))


def bar_path(start, direction, length, rng, droop=0.6, wander=0.5, ground=0.0, radius=0.008, step=0.05):
    """A bent bar: it leaves `start` along `direction`, sags under its weight and
    wanders (bars torn out of concrete are never straight), and lies on the ground
    where it reaches it."""
    p, d = Vector(start), Vector(direction).normalized()
    path = [p.copy()]
    bend_axis, bend_left, until = None, 0.0, rng.uniform(0.05, 0.3)
    for i in range(max(int(length / step), 2)):
        travelled = i * step
        if bend_axis is None and travelled >= until:       # a kink: a sharp bend over a hand's width
            bend_axis = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 0.6))).normalized()
            bend_left = math.radians(rng.uniform(12, 75)) * min(wander * 1.6, 1.5)
            until = travelled + rng.uniform(0.2, 0.7)
        if bend_axis is not None:
            turn = min(bend_left, math.radians(22))
            d = Matrix.Rotation(turn, 3, bend_axis) @ d
            bend_left -= turn
            if bend_left <= 1e-4:
                bend_axis = None
        d = d + Vector((0, 0, -1)) * droop * (0.15 + travelled) * step * 1.2             + Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))) * wander * 0.03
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
    return [(-w, -h), (w, -h), (w, -h + flange), (web / 2, -h + flange), (web / 2, h - flange), (w, h - flange),
            (w, h), (-w, h), (-w, h - flange), (-web / 2, h - flange), (-web / 2, -h + flange), (-w, -h + flange)]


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
               droop=0.7, wander=0.5, ground=0.0, skip=0.25, border="", layers_at=(0.2, 0.8), far=False):
    """Bars out of a plate's breaks, in the world (matrix places the plate): two mats of
    bars at `layers_at` of the thickness; push: a world direction the blast bent them."""
    bars = []
    for depth in layers_at:
        for x, z, dx, dz in rim_starts(mask, cw, ch, spacing, rng, skip, border):
            start = matrix @ Vector((x - dx * 0.05, -thick * depth, z - dz * 0.05))
            direction = (matrix.to_3x3() @ Vector((dx, 0.0, dz))).normalized() + Vector(push) * rng.uniform(0.2, 1.0)
            bars.append({"path": bar_path(start, direction, rng.uniform(*length) ** 1.0, rng, droop, wander, ground,
                                          radius), "r": radius * rng.choice((0.8, 1.0, 1.0, 1.25)), "far": far})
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

def chunk(seed, size, cuts=6, formed=("+z", "-z"), edge=0.05, rough=0.02, bars=0, bar_r=0.007, slabby=True):
    """A broken piece of concrete: a block (its `formed` faces are the slab's or wall's
    surfaces) with corners and sides broken off along random planes, the breaks rough."""
    rng = random.Random(seed)
    bm = block(size, formed=set(formed))
    half = Vector(size) / 2
    for _ in range(cuts):
        if slabby:
            a = rng.uniform(0, 2 * math.pi)
            normal = Vector((math.cos(a), math.sin(a), rng.uniform(-0.45, 0.45))).normalized()
        else:
            normal = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))).normalized()
        reach = abs(normal.x) * half.x + abs(normal.y) * half.y + abs(normal.z) * half.z
        cut(bm, normal * reach * rng.uniform(0.45, 0.85), normal)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    out = []
    if bars:
        bm.normal_update()
        faces = sorted((f for f in bm.faces if f.material_index == BREAK and abs(f.normal.z) < 0.6),
                       key=lambda f: -f.calc_area())[:max(bars // 2, 1)]
        for k in range(bars if faces else 0):
            f = faces[k % len(faces)]
            along = f.normal.cross(Vector((0, 0, 1))).normalized()
            start = f.calc_center_median() + along * rng.uniform(-0.3, 0.3) * math.sqrt(f.calc_area())                 + Vector((0, 0, rng.choice((-0.3, 0.3)) * size[2])) - f.normal * 0.05
            out.append({"path": bar_path(start, f.normal, rng.uniform(0.15, 0.7), rng, 0.8, 0.6, None, bar_r),
                        "r": bar_r})
    refine(bm, BREAK, edge)
    roughen(bm, BREAK, rough, 0.35 / edge, seed)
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
        roughen(bm, BREAK, 0.022, 7.0, seed)
        bars = []
        inset = side / 2 - 0.05
        for x, y in ((-1, -1), (0, -1), (1, -1), (1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0)):
            out = Vector((x, y, 0)).normalized()
            start = Vector((x * inset, y * inset, height * 0.5))
            path = [start + Vector((0, 0, k * 0.05)) for k in range(int(height * 0.5 / 0.05))]
            direction = (Vector((0, 0, 1)) + out * rng.uniform(0.0, 0.5)).normalized()
            path += bar_path(path[-1], direction, rng.uniform(0.35, 1.25), rng, 0.55, 0.55, 0.0, 0.0125)[1:]
            bars.append({"path": path, "r": 0.0125, "far": True})
        for z in (height * 0.72, height * 0.98, height * 1.18):      # ties, pulled askew
            ring = [Vector((x * inset * 1.08, y * inset * 1.08, z + rng.uniform(-0.04, 0.04)))
                    for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1), (-1, -1))]
            path = []
            for a, b in zip(ring, ring[1:]):
                path += [a.lerp(b, k / 6) for k in range(6)]
            lean = Vector((rng.uniform(-0.06, 0.06), rng.uniform(-0.06, 0.06), 0))
            bars.append({"path": [p + lean * (p.z - height * 0.6) * 4 for p in path + [ring[0]]], "r": 0.005})
        paint(bm, seed, dust=0.5)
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
        n = (40, 16, 6)[level] if (bend or twist or kink) else (8, 4, 2)[level]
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
        paint(bm, seed, dust=0.35)
        return bm, []
    return make


def piece_pipe(seed, kind):
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        sides = (16, 10, 6)[level]
        if kind == "cast":         # a 4 inch cast iron soil pipe with its hub, snapped
            path = [Vector((x, 0.0, 0.0)) for x in np.linspace(-1.2, 1.2, (12, 6, 3)[level])]
            pipe(bm, path, 0.057, 0.008, sides, ragged=(0.0, 0.12), rng=rng, hub=(0.09, 0.018))
        elif kind == "bent":       # a 2 inch steel pipe bent double where the floor fell on it
            path, p, d = [], Vector((-1.4, 0, 0)), Vector((1, 0, 0))
            steps = (40, 20, 10)[level]
            for i in range(steps + 1):
                t = i / steps
                turn = math.radians(115) * math.exp(-((t - 0.55) / 0.09) ** 2) / (0.2256 * steps)
                d = Matrix.Rotation(turn, 3, "Z") @ d
                d.z = 0.25 * math.sin(t * 6.0) * 0.3
                path.append(p.copy())
                p = p + d.normalized() * (3.2 / steps)
            pipe(bm, path, 0.03, 0.004, (12, 8, 5)[level], ragged=(0.03, 0.05), rng=rng)
        else:                       # a galvanised duct, 600 x 350, crushed in the middle
            w, h = 0.6, 0.35
            section = [(-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2)]
            steps = (20, 10, 4)[level]
            path = [Vector(((i / steps - 0.5) * 2.4, 0.05 * math.sin(i / steps * 3), 0)) for i in range(steps + 1)]
            crush = lambda t: (1.0 + 0.25 * math.exp(-((t - 0.45) / 0.14) ** 2),
                               1.0 - 0.7 * math.exp(-((t - 0.45) / 0.14) ** 2))
            rings = []
            for i, (p, u, v) in enumerate(frames(path, lambda t: 0.25 * math.exp(-((t - 0.45) / 0.2) ** 2))):
                s = crush(i / steps)
                rings.append([p + v * (a * s[0]) + u * (b * s[1]) + Vector((0, 0, 0.02 * fnoise(p + u * b, 3.0, seed)))
                              for a, b in section])
            loft(bm, rings, STEEL, caps=False)
            for end in (0, steps):   # a flange frame at each end
                p, u, v = frames(path)[end]
                flange = [[p + v * (a * 1.08) + u * (b * 1.14) + (path[1] - path[0]).normalized() * dx
                           for a, b in section] for dx in (-0.012, 0.012)]
                loft(bm, flange, STEEL, caps=False)
        transform(bm, Matrix.Rotation(math.radians(rng.uniform(-2, 2)), 4, "Y"))
        to_ground(bm, (), 0.004)
        paint(bm, seed, dust=0.35, tone={STEEL: (0.95, 0.9, 0.85) if kind != "duct" else (1.5, 1.55, 1.6)})
        return bm, []
    return make


def brick(bm, matrix, rng, broken=False):
    """One brick (194 x 92 x 57 mm) with a brick's worth of the wall texture on each face."""
    col, uv, _ = layers(bm)
    size = Vector((0.194 * (rng.uniform(0.4, 0.7) if broken else 1.0), 0.092, 0.057))
    u0 = (rng.randrange(0, 6) * 0.21 + 0.012) / BRICK_REPEAT
    v0 = (rng.randrange(0, 19) + 0.12) * COURSE / BRICK_REPEAT
    shade = rng.uniform(0.7, 1.05)
    corners = [Vector((x, y, z)) for z in (-0.5, 0.5) for y in (-0.5, 0.5) for x in (-0.5, 0.5)]
    verts = [bm.verts.new(matrix @ Vector((c.x * size.x, c.y * size.y, c.z * size.z))) for c in corners]
    for index, across in (((0, 1, 5, 4), size.x), ((1, 3, 7, 5), size.y), ((3, 2, 6, 7), size.x),
                          ((2, 0, 4, 6), size.y), ((4, 5, 7, 6), size.x), ((2, 3, 1, 0), size.x)):
        f = face(bm, [verts[i] for i in index], BRICK)
        f.smooth = False
        for loop, (a, b) in zip(f.loops, ((0, 0), (1, 0), (1, 1), (0, 1))):
            loop[uv].uv = (u0 + a * across * 0.95 / BRICK_REPEAT, v0 + b * 0.76 * COURSE / BRICK_REPEAT)
            loop[col] = (shade, shade, shade, 1.0)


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
            tilt = Matrix.Rotation(rng.gauss(0, 0.1) + (rng.uniform(0.3, 1.0) if rng.random() < 0.08 else 0), 4, "X")
            place = Matrix.Translation((r * math.cos(a), r * math.sin(a), 0.006 + 0.004 * k / count)) @ \
                Matrix.Rotation(rng.uniform(0, 6.3), 4, "Z") @ tilt
            pts = [place @ p for p in flat]
            lift = max(0.0, 0.004 - min(p.z for p in pts))
            f = face(bm, [bm.verts.new(p + Vector((0, 0, lift))) for p in pts], GLASS, Vector((0, 0, 1)))
            if f:
                f.smooth = False
                shade = rng.uniform(0.75, 1.1)
                for loop in f.loops:
                    loop[col] = (shade, shade, shade, 1.0)
        return bm, []
    return make


# --- damaged structure ----------------------------------------------------------------

def soot_above(openings, reach=1.6):
    """Soot licking up the wall above openings [(x0, x1, top z)]."""
    def soot(p):
        total = 0.0
        for x0, x1, top in openings:
            if p.z > top - 0.3:
                across = max(0.0, 1.0 - max(x0 - p.x, p.x - x1, 0.0) / 0.5)
                total += across * max(0.0, 1.0 - (p.z - top) / reach) * (0.75 + 0.4 * fnoise(p, 1.5, 4))
        return total
    return soot


def brick_wall(mask, cw, ch, thick=WALL, open_edges=""):
    bm = plate(mask, cw, ch, thick, (BRICK, PLASTER, BRICK, BRICK), open_edges=open_edges)
    refine(bm, (BRICK, PLASTER), 0.45)
    box_uv(bm, (BRICK, PLASTER))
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
        bm = brick_wall(mask, cw, ch)
        rim = break_soot(mask, cw, ch)
        paint(bm, seed, dust=0.6, soot=lambda p: rim(p) + 0.5 * max(0.0, 1 - math.hypot(p.x - width * 0.52,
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
        bm = brick_wall(mask, cw, ch)
        rim = break_soot(mask, cw, ch)
        paint(bm, seed, dust=0.6, soot=rim)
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
        bm = brick_wall(mask, cw, ch)
        soot = soot_above([(x0, x1, z1) for x0, x1, z0, z1 in openings], 1.5)
        rim = break_soot(mask, cw, ch, 0.3)
        paint(bm, seed, dust=0.4, soot=lambda p: rim(p) + soot(p) + 0.18)
        return bm, []
    return make


def mound_height(x, y, sx, sy, h, seed, wall=False):
    """Height of a rubble pile at (x, y): a heap inside an uneven outline (against a wall
    at y = 0 when `wall`: its crest lies on the wall), lumpy with what it is made of."""
    u, v = x / (sx / 2), (y / sy if wall else y / (sy / 2))
    r = math.hypot(u, v) / (1.0 + 0.22 * fnoise((u, v, 0), 1.6, seed))
    f = min(max(1.0 - r, 0.0), 1.0)
    lumps = 0.16 * fnoise((x, y, 0), 0.9, seed + 2) + 0.07 * (1 - abs(fnoise((x, y, 5), 2.6, seed)))
    return h * (f ** 1.15) * (1.0 + 0.35 * fnoise((x, y, 9), 0.5, seed)) + lumps * math.sqrt(f) * min(h, 1.5) - 0.07


def mound(bm, sx, sy, h, seed, cell, wall=False, centre=(0, 0)):
    x0, x1 = -sx * 0.62, sx * 0.62
    y0, y1 = (0.0, sy * 1.25) if wall else (-sy * 0.62, sy * 0.62)
    nx, ny = max(int((x1 - x0) / cell), 2), max(int((y1 - y0) / cell), 2)
    verts = {}
    for j in range(ny + 1):
        for i in range(nx + 1):
            x, y = x0 + (x1 - x0) * i / nx, y0 + (y1 - y0) * j / ny
            verts[(j, i)] = (x, y, mound_height(x, y, sx, sy, h, seed, wall))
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
            face(bm, [made[c] for c in corners], RUBBLE, Vector((0, 0, 1)))
            if wall and j == 0 and min(verts[(0, i)][2], verts[(0, i + 1)][2]) > -0.03:
                a, b = made[(0, i)], made[(0, i + 1)]     # the pile's back, where the wall stood: closed
                face(bm, [a, b, bm.verts.new((b.co.x, b.co.y, -0.07)), bm.verts.new((a.co.x, a.co.y, -0.07))],
                     RUBBLE, Vector((0, -1, 0)))


LIBRARY = {}


def library():
    """Small pieces a pile is strewn with, built once: concrete chunks and slab
    fragments (few triangles: there are hundreds in a pile) and bricks."""
    if LIBRARY:
        return LIBRARY
    rng = random.Random(5)
    for k in range(8):
        slab = k >= 5
        size = (rng.uniform(0.5, 0.9), rng.uniform(0.4, 0.7), rng.uniform(0.1, 0.16)) if slab else \
            (rng.uniform(0.3, 0.55), rng.uniform(0.25, 0.42), rng.uniform(0.16, 0.3))
        bm = block(size, formed={"+z", "-z"} if slab else {"+z"})
        half = Vector(size) / 2
        for _ in range(5 if slab else 6):
            a = rng.uniform(0, 2 * math.pi)
            normal = Vector((math.cos(a), math.sin(a), rng.uniform(-0.3, 0.3) if slab else rng.uniform(-1, 1))).normalized()
            reach = abs(normal.x) * half.x + abs(normal.y) * half.y + abs(normal.z) * half.z
            cut(bm, normal * reach * rng.uniform(0.5, 0.85), normal)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bmesh.ops.triangulate(bm, faces=bm.faces)
        for f in bm.faces:
            f.smooth = False
        mesh = bpy.data.meshes.new(f"lib_chunk_{k}")
        bm.to_mesh(mesh)
        bm.free()
        LIBRARY.setdefault("slab" if slab else "chunk", []).append(mesh)
    for k in range(6):
        bm = new_bm()
        brick(bm, Matrix.Identity(4), rng, k >= 4)
        mesh = bpy.data.meshes.new(f"lib_brick_{k}")
        bm.to_mesh(mesh)
        bm.free()
        LIBRARY.setdefault("brick", []).append(mesh)
    return LIBRARY


def strew(bm, height, area, rng, level, chunks=0, bricks=0, slabs=0, sizes=(0.25, 1.0), brick_bias=0.0):
    """Pieces strewn over a pile: height(x, y) is its surface, area() gives a random
    (x, y). The far levels keep only the larger pieces (the same ones)."""
    lib = library()
    plan = []
    for kind, count in (("chunk", chunks), ("slab", slabs), ("brick", bricks)):
        for _ in range(count):
            x, y = area()
            scale = 1.0 if kind == "brick" else sizes[0] + (sizes[1] - sizes[0]) * rng.random() ** 2.2
            turn = Matrix.Rotation(rng.uniform(0, 6.3), 4, "Z") @ Matrix.Rotation(rng.gauss(0, 0.45), 4, "X") @ \
                Matrix.Rotation(rng.gauss(0, 0.45), 4, "Y")
            plan.append((kind, rng.randrange(0, 99), x, y, scale, turn, rng.uniform(-0.1, 0.25)))
    for kind, pick, x, y, scale, turn, lift in plan:
        z = height(x, y)
        if z < -0.05:
            continue
        if level == 1 and (kind == "brick" or scale < 0.6):
            continue
        if level == 2 and (kind == "brick" or scale < 1.1):
            continue
        meshes = lib[kind]
        size = scale * (0.35 if kind != "brick" else 1.0)
        stamp(bm, meshes[pick % len(meshes)],
              Matrix.Translation((x, y, z + lift * size + (0.03 if kind == "brick" else 0.0))) @ turn
              @ Matrix.Scale(scale, 4))


def piece_rubble(seed, sx, sy, h, wall=False, chunks=300, bricks=300, slabs=20, sizes=(0.25, 1.0), big=()):
    """A modelled rubble pile: a heap of fines strewn with chunks, slab fragments and
    bricks. big: [(fn, x, y, yaw, pitch, sink)] larger pieces half buried in it."""
    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        mound(bm, sx, sy, h, seed, (0.22, 0.45, 0.9)[level] * max(1.0, sx / 9), wall)
        height = lambda x, y: mound_height(x, y, sx, sy, h, seed, wall)

        def area():
            while True:
                x = rng.uniform(-sx * 0.6, sx * 0.6)
                y = rng.uniform(0.15, sy * 1.2) if wall else rng.uniform(-sy * 0.6, sy * 0.6)
                if height(x, y) > -0.04 or rng.random() < 0.02:
                    return x, y
        strew(bm, height, area, rng, level, chunks, bricks, slabs, sizes)
        bars = []
        for fn, x, y, yaw, pitch, sink in big:
            part, part_bars = fn(level)
            place = Matrix.Translation((x, y, height(x, y) - sink)) @ Matrix.Rotation(math.radians(yaw), 4, "Z") @ \
                Matrix.Rotation(math.radians(pitch), 4, "Y")
            for bar in part_bars:
                bar["path"] = [place @ Vector(p) for p in bar["path"]]
            bars += part_bars
            append(bm, part, place)
        paint(bm, seed, dust=0.75, skip=(BRICK,))
        return bm, bars
    return make


def raw_slab(seed, width, depth, thick, edge=0.35, cell=0.12):
    """A floor slab's broken panel as a flat plate (front up) about its centre, with the
    bars of its rim, before it is placed."""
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
        bars = plate_bars(mask0, cw0, ch0, thick, place, rng, 0.22, 0.007, (0.15, 0.9), droop=0.9, ground=None,
                          skip=0.45)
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
        height = lambda x, y: mound_height(x, y, width * 1.25, depth * 1.25, 0.7, seed)
        z = 0.35
        for k in range(floors):
            part, part_bars = raw_slab(seed + k * 11, width * rng.uniform(0.82, 1.0), depth * rng.uniform(0.82, 1.0),
                                       thick)(level)
            place = Matrix.Translation((rng.uniform(-0.5, 0.5) * (1 + k * 0.3), rng.uniform(-0.4, 0.4) * (1 + k * 0.3), z)) \
                @ Matrix.Rotation(math.radians(rng.uniform(-6, 6) * (1 + 0.5 * k)), 4, "X") \
                @ Matrix.Rotation(math.radians(rng.uniform(-7, 7) * (1 + 0.5 * k)), 4, "Y") \
                @ Matrix.Rotation(math.radians(rng.uniform(-8, 8)), 4, "Z")
            for bar in part_bars:
                path = [place @ Vector(p) for p in bar["path"]]
                bar["path"] = [Vector((p.x, p.y, max(p.z, 0.01))) for p in path]
            bars += part_bars
            append(bm, part, place)
            if level < 2:           # rubble caught between this floor and the next
                lib = library()
                for _ in range((26, 8)[level]):
                    x, y = rng.uniform(-0.36, 0.36) * width, rng.uniform(-0.36, 0.36) * depth
                    scale = rng.uniform(0.4, 1.0)
                    if level == 1 and scale < 0.6:
                        continue
                    stamp(bm, lib["chunk"][rng.randrange(0, 5)],
                          Matrix.Translation((x, y, z + thick / 2 + 0.12 * scale)) @ Matrix.Rotation(rng.uniform(0, 6), 4, "Z")
                          @ Matrix.Rotation(rng.gauss(0, 0.4), 4, "X") @ Matrix.Scale(scale, 4))
            z += thick + gap * rng.uniform(0.5, 1.1) * (0.8 ** k)

        def area():
            a = rng.uniform(0, 2 * math.pi)
            r = rng.uniform(0.75, 1.2)
            return math.cos(a) * width * 0.6 * r, math.sin(a) * depth * 0.6 * r
        strew(bm, height, area, rng, level, chunks=int(width * depth * 2.5), bricks=int(width * depth * 1.5), slabs=6,
              sizes=(0.3, 1.1))
        paint(bm, seed, dust=0.7, skip=(BRICK,))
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
            part = brick_wall(mask, cw, ch)
            rim = break_soot(mask, cw, ch)
            paint(part, seed + s, dust=0.6, soot=rim)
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
        height_at = lambda x, y: mound_height(x - centre[0], y - centre[1], sx, sy, h, seed)

        def area():
            while True:
                x, y = centre[0] + rng.uniform(-0.6, 0.6) * sx, centre[1] + rng.uniform(-0.6, 0.6) * sy
                if height_at(x, y) > -0.04:
                    return x, y
        strew(pile, height_at, area, rng, level, chunks=40, bricks=420, slabs=4, sizes=(0.25, 0.7))
        paint(pile, seed, dust=0.7, skip=(BRICK,))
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
        bars = []
        for depth in (0.2, 0.8):
            for x, z, dx, dz in rim_starts(mask0, cw0, ch0, 0.19, rng, 0.2):
                start = sag(Vector((x - dx * 0.05, z - dz * 0.05, -thick * depth)))
                direction = Vector((dx, dz, -0.15))
                bars.append({"path": bar_path(start, direction, rng.uniform(0.25, 1.3), rng, 1.6, 0.45, None, 0.007),
                             "r": 0.007, "far": len(bars) % 3 == 0})
        longest = max(bars, key=lambda b: len(b["path"]))          # a lump still hanging from a bar
        lump, _ = chunk(seed + 3, (0.45, 0.35, 0.2), 5, edge=0.06, rough=0.02)
        append(bm, lump, Matrix.Translation(longest["path"][-1] - Vector((0, 0, 0.08))) @
               Matrix.Rotation(math.radians(35), 4, "X"))
        paint(bm, seed, dust=0.3, soot=lambda p: 0.25 * max(0.0, -p.z / 0.4))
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
        bm = brick_wall(mask, cw, ch)
        rim = break_soot(mask, cw, ch)
        paint(bm, seed, dust=0.5, soot=rim)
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


def piece_skirt(seed, bays=3, reach=1.6, h=0.75, bricks=260, chunks=50):
    """Rubble banked against the foot of a wall (the wall at y = 0, x from 0)."""
    width = bays * BAY

    def make(level):
        rng = random.Random(seed)
        bm = new_bm()
        mound(bm, width, reach, h, seed, (0.2, 0.4, 0.8)[level], wall=True, centre=(width / 2, 0))
        height = lambda x, y: mound_height(x - width / 2, y, width, reach, h, seed, True)

        def area():
            while True:
                x, y = rng.uniform(0, width), rng.uniform(0.1, reach * 1.2)
                if height(x, y) > -0.04:
                    return x, y
        strew(bm, height, area, rng, level, chunks=chunks, bricks=bricks, slabs=3, sizes=(0.25, 0.7))
        paint(bm, seed, dust=0.7, skip=(BRICK,))
        return bm, []
    return make


# name -> (maker, how its far levels are made: "regen" calls the maker per level,
# (ratio, ratio) decimates level 0).
BIG_A = [(raw_slab(41, 3.4, 2.6, 0.2), -2.2, 2.2, 20, -24, 0.1), (raw_slab(42, 2.6, 2.2, 0.2), 2.6, 1.4, -35, 16, 0.2),
         (piece_long(43, (0.3, 0.5), 3.4), 0.4, 3.6, 70, 12, 0.1), (piece_ibeam(44, 4.2, bend=0.12, twist=25), -0.6, 1.2, -15, -18, -0.5)]
BIG_B = [(raw_slab(51, 4.0, 3.0, 0.22), -3.0, 0.5, 10, 22, 0.1), (raw_slab(52, 3.0, 2.4, 0.22), 2.8, -0.8, 60, -18, 0.2),
         (raw_slab(53, 2.4, 2.0, 0.2), 0.3, 1.8, -40, 30, 0.0), (piece_long(54, (0.45, 0.45), 3.0), -0.8, -2.0, 25, -10, 0.1),
         (piece_ibeam(55, 5.0, bend=0.2, twist=50), 1.5, 0.3, 100, 20, -0.6),
         (piece_ibeam(56, 3.6, kink=0.5), -4.0, -1.5, -30, -8, -0.2)]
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
    "Duct_Crushed_A": (piece_pipe(27, "duct"), "regen"),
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
    "Wall_Burnt_Shell_A": (piece_wall_shell(39), (0.4, 0.12)),
    "Corner_Collapsed_Brick_A": (piece_corner(40), "regen"),
    "Corner_Stub_Brick_A": (piece_corner(40, skirt=False), (0.4, 0.12)),
    "SlabEdge_Hanging_A": (piece_slab_edge(45), "regen"),
    "SlabEdge_Hanging_B": (piece_slab_edge(46, 3, 1.1), "regen"),
    "Panel_Leaning_Brick_A": (piece_panel_leaning(47), (0.4, 0.12)),
    "Panel_Fallen_Concrete_A": (piece_panel_fallen(48), "regen"),
    "Rubble_Skirt_A": (piece_skirt(49), "regen"),
    "Rubble_Skirt_B": (piece_skirt(50, 2, 2.2, 1.1, 200, 90), "regen"),
    "Rubble_Mixed_S_A": (piece_rubble(63, 1.9, 1.6, 0.5, chunks=26, bricks=90, slabs=2, sizes=(0.2, 0.6)), "regen"),
    "Rubble_Mixed_S_B": (piece_rubble(64, 1.4, 1.3, 0.4, chunks=30, bricks=40, slabs=1, sizes=(0.2, 0.55)), "regen"),
    "Rubble_Mixed_M_C": (piece_rubble(57, 4.6, 3.8, 1.3, chunks=150, bricks=260, slabs=10, sizes=(0.25, 0.9)), "regen"),
    "Rubble_Large_A": (piece_rubble(58, 10.5, 6.5, 2.6, wall=True, chunks=420, bricks=380, slabs=40, sizes=(0.3, 1.3),
                                    big=BIG_A), "regen"),
    "Rubble_Large_B": (piece_rubble(59, 12.0, 8.5, 3.0, chunks=520, bricks=420, slabs=50, sizes=(0.3, 1.4),
                                    big=BIG_B), "regen"),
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


def build(job):
    out, work = Path(job["out"]), Path(job["work"])
    out.mkdir(parents=True, exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    report_path = work / "build.json"
    report = json.loads(report_path.read_text(encoding="utf-8")) if report_path.exists() else {}
    only = job.get("only")
    column = 0
    for name, (maker, far) in PIECES.items():
        if only and name not in only:
            continue
        entry = {"parts": {}, "triangles": []}
        low, high = np.full(3, 1e9), np.full(3, -1e9)
        base = None
        for level in range(3):
            if level == 0 or far == "regen":
                bm, bars = maker(level)
                solid = to_object(bm, f"{name}_solid{level}")
            else:
                solid = decimated(base, ratio=far[level - 1])
                solid.data.set_sharp_from_angle(angle=math.radians(38))
            if level == 0:
                base, base_bars = solid, bars
            bm = bmesh.new()
            bm.from_mesh(solid.data)
            add_bars(bm, bars if far == "regen" else base_bars, level)
            bmesh.ops.triangulate(bm, faces=bm.faces)
            mesh = bpy.data.meshes.new(f"{name}_LOD{level}")
            bm.to_mesh(mesh)
            bm.free()
            for part in PARTS:
                mesh.materials.append(bpy.data.materials[part])
            mesh.set_sharp_from_angle(angle=math.radians(38))
            total = 0
            for index, part in enumerate(PARTS):
                written = write_part(mesh, out / f"{name}_{part}_LOD{level}.mesh", index)
                if written is None:
                    (out / f"{name}_{part}_LOD{level}.mesh").unlink(missing_ok=True)
                    continue
                entry["parts"].setdefault(part, [0, 0, 0])[level] = written[0]
                total += written[0]
                if level == 0:
                    low, high = np.minimum(low, written[1]), np.maximum(high, written[2])
            entry["triangles"].append(total)
            if level == 2:      # one coarse mesh of everything, for a mesh collider
                write_part(mesh, out / f"{name}_Collision.mesh")
            if level == 0:          # the .blend keeps level 0, bars and all
                keep = bpy.data.objects.new(name, mesh)
                bpy.context.scene.collection.objects.link(keep)
                keep.location = (column * 14.0, 0, 0)
                column += 1
            else:
                bpy.data.meshes.remove(mesh)
            if solid is not base:
                bpy.data.objects.remove(solid, do_unlink=True)
        bpy.data.objects.remove(base, do_unlink=True)
        entry["low"], entry["high"] = low.tolist(), high.tolist()       # engine frame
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
    source_triangles = triangle_count(body)

    # The dense scan reduced to level 0 and its look baked onto the reduced mesh's atlas.
    scene = cycles_scene()
    low_obj = decimated(body, target=job["levels"][0])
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
    for level, target in enumerate(job["levels"]):
        piece = decimated(low_obj, target=target)
        written = write_part(piece.data, out / f"{name}_LOD{level}.mesh")
        report["triangles"].append(written[0])
        if level == 0:
            report["low"], report["high"] = written[1], written[2]
        bpy.data.objects.remove(piece, do_unlink=True)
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
    for level, ratio in enumerate(job.get("ratios", (1.0, 0.4, 0.12))):
        piece = decimated(body, ratio=ratio)
        written = write_part(piece.data, out / f"{name}_LOD{level}.mesh")
        report["triangles"].append(written[0])
        if level == 0:
            report["low"], report["high"] = written[1], written[2]
        bpy.data.objects.remove(piece, do_unlink=True)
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
    colour = mesh.color_attributes.new("Col", "FLOAT_COLOR", "CORNER")
    colour.data.foreach_set("color", c[loops].reshape(-1))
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
                links.new(attribute.outputs["Alpha"], mix.inputs[0])
                links.new(plain.outputs[2], mix.inputs[6])
                links.new(colour, mix.inputs[7])
                colour = mix.outputs[2]
        else:
            colour = plain.outputs[2]
    if colour is not None:
        links.new(colour, shader.inputs["Base Color"])
    else:
        shader.inputs["Base Color"].default_value = (base[0], base[1], base[2], 1.0)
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
