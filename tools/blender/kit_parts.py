"""Pieces the modelled kits after the tenement share (tools/blender/kit_brownstone.py and its kind):
arched openings (round or segmental), archivolts, scroll consoles, iron railings. Built on
tools/blender/kit_tenement.py's primitives, at its current level (kit_tenement.LOD)."""

import math
import sys
from pathlib import Path

from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kit_tenement as kt  # noqa: E402
from kit_tenement import add, box, cylinder, prism  # noqa: E402

IRON = kt.IRON


def lod():
    return kt.LOD


def console(trim, x0, x1, y_low, y_high, depth, colour, strip="stone"):
    """A scroll console against the wall, its face curving out from a narrow foot to the depth at
    its top (cut as a polygon in (z, y), extruded along x); a scroll disc each side at LOD 0."""
    h = y_high - y_low
    profile = [(0.0, y_low), (depth * 0.32, y_low), (depth * 0.40, y_low + h * 0.08), (depth * 0.36, y_low + h * 0.22),
               (depth * 0.42, y_low + h * 0.45), (depth * 0.62, y_low + h * 0.66), (depth * 0.86, y_low + h * 0.80),
               (depth, y_low + h * 0.90), (depth, y_high), (0.0, y_high)]
    if lod() > 0:
        profile = [(0.0, y_low), (depth * 0.38, y_low), (depth * 0.42, y_low + h * 0.45), (depth, y_low + h * 0.88),
                   (depth, y_high), (0.0, y_high)]
    prism(trim, profile, x0, x1, "x", colour, strip, skip_edges=(len(profile) - 1,))
    if lod() == 0:
        for x, axis_len in ((x0 - 0.008, 0.008), (x1, 0.008)):
            cylinder(trim, (x, y_low + h * 0.20, depth * 0.22), "x", h * 0.13, axis_len, 10, colour, strip,
                     caps=(x < x0, x >= x1))
            cylinder(trim, (x, y_low + h * 0.80, depth * 0.62), "x", h * 0.09, axis_len, 10, colour, strip,
                     caps=(x < x0, x >= x1))


def iron_fence(trim, x0, x1, z, height=1.05, posts=True):
    """An areaway railing along x at z: rails, pickets with spear tops, posts at the ends."""
    if x1 - x0 < 0.05:
        return
    for y, size in ((0.10, 0.03), (height - 0.10, 0.03)):
        box(trim, x0, x1, y - size / 2, y + size / 2, z - 0.015, z + 0.015, IRON, "iron", skip=("-x", "+x"))
    if lod() < 2:
        count = max(1, round((x1 - x0) / (0.115 if lod() == 0 else 0.23)))
        for i in range(count):
            x = x0 + (x1 - x0) * (i + 0.5) / count
            box(trim, x - 0.008, x + 0.008, 0.0, height - 0.02, z - 0.008, z + 0.008, IRON, "iron", skip=("-y", "+y"))
            if lod() == 0:
                cylinder(trim, (x, height - 0.02, z), "y", 0.018, 0.08, 4, IRON, "iron", radius_top=0.0,
                         caps=(True, False))
    if posts:
        for x in (x0 + 0.035, x1 - 0.035):                      # inside the span: no overhang past the bay
            box(trim, x - 0.03, x + 0.03, 0.0, height + 0.05, z - 0.03, z + 0.03, IRON, "iron", skip=("-y",))
            if lod() == 0:
                cylinder(trim, (x, height + 0.05, z), "y", 0.035, 0.07, 8, IRON, "iron", radius_top=0.0,
                         caps=(True, False))


def oriented(verts, faces, direction):
    """The faces, each turned to face `direction`."""
    out = []
    for face in faces:
        normal = kt.newell([Vector(verts[k]) for k in face])
        out.append(face[::-1] if normal.dot(Vector(direction)) < 0 else face)
    return out


def arch_ring(n, sweep=math.pi):
    """Angles from the left springing to the right one over `sweep` (pi: a round arch)."""
    start = math.pi / 2 + sweep / 2
    return [start - sweep * i / n for i in range(n + 1)]


def arch_geometry(x0, x1, spring, rise=None):
    """(centre x, centre y, radius, sweep) of an arch over x0..x1 springing at `spring`, `rise`
    high (None: a round arch, rise half the span)."""
    half = (x1 - x0) / 2
    rise = half if rise is None else rise
    radius = (half * half + rise * rise) / (2 * rise)
    cy = spring + rise - radius
    sweep = 2 * math.atan2(half, radius - rise) if radius - rise > 1e-9 else math.pi
    return (x0 + x1) / 2, cy, radius, sweep


def arch_points(x0, x1, spring, rise, n, offset=0.0):
    """The arch's curve (left to right), `offset` out from it (radially)."""
    cx, cy, r, sweep = arch_geometry(x0, x1, spring, rise)
    return [(cx + (r + offset) * math.cos(a), cy + (r + offset) * math.sin(a)) for a in arch_ring(n, sweep)]


def arch_opening(wall, x0, x1, spring, depth, colour, top, n, rise=None, part_alpha=1.0, strip=None):
    """The wall round an arched head: the spandrels between the arch and `top` (x0..x1, the
    rectangle the wall body left open) and the arch's soffit back to `depth`."""
    cx, cy, r, sweep = arch_geometry(x0, x1, spring, rise)
    points = arch_points(x0, x1, spring, rise, n)
    for (ax, ay), (bx, by) in zip(points, points[1:]):
        verts = [(ax, ay, 0.0), (bx, by, 0.0), (bx, top, 0.0), (ax, top, 0.0)]
        add(wall, verts, [[0, 1, 2, 3]], colour, strip, alpha=part_alpha, smooth=False)
    if lod() == 2:
        return
    verts = [(x, y, 0.0) for x, y in points] + [(x, y, -depth) for x, y in points]
    faces = []
    count = len(points)
    for i in range(count - 1):
        face = [i, i + 1, count + i + 1, count + i]
        mid = Vector(((points[i][0] + points[i + 1][0]) / 2, (points[i][1] + points[i + 1][1]) / 2, 0.0))
        inward = Vector((cx, cy, 0.0)) - mid
        if kt.newell([Vector(verts[k]) for k in face]).dot(inward) < 0:
            face.reverse()
        faces.append(face)
    add(wall, verts, faces, colour, strip, alpha=part_alpha)


def archivolt(trim, x0, x1, spring, width, proud, colour, n, strip="stone", rise=None):
    """A moulded band `width` wide round an arch over x0..x1, proud of the wall; its edges closed."""
    cx, cy, r, sweep = arch_geometry(x0, x1, spring, rise)
    r0, r1 = r, r + width
    spring = cy
    angles = arch_ring(n, sweep)
    verts, faces = [], []
    for a in angles:
        c, s = math.cos(a), math.sin(a)
        verts += [(cx + r0 * c, spring + r0 * s, proud), (cx + r1 * c, spring + r1 * s, proud),
                  (cx + r1 * c, spring + r1 * s, 0.0), (cx + r0 * c, spring + r0 * s, 0.0)]
    for i in range(len(angles) - 1):
        a, b = 4 * i, 4 * (i + 1)
        for face, toward in (([a, b, b + 1, a + 1], (0, 0, 1)), ([a + 1, b + 1, b + 2, a + 2], None),
                             ([a + 3, b + 3, b, a], None)):
            points = [Vector(verts[k]) for k in face]
            if toward is None:
                mid = sum(points, Vector()) / 4
                radial = Vector((mid.x - cx, mid.y - spring, 0.0))
                toward = radial if face[0] == a + 1 else -radial
            if kt.newell(points).dot(Vector(toward)) < 0:
                face = face[::-1]
            faces.append(face)
    add(trim, verts, faces, colour, strip)


