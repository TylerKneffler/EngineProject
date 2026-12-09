"""Facade kits for the city's buildings (.md/buildings_notes.md, todo.md city stage 6).

Writes the generated kits under Engine/Core/Assets/Buildings:
  Materials/kit_vertex.material          one vertex-coloured material (blockout quality)
  Kits/<Kit>/kit.json                    the kit: grid, roles -> modules, entrance rule
  Kits/<Kit>/Modules/<role>.mesh         its modules
  Props/Roof/<prop>.mesh                 roof props shared by the kits
  Prefabs/<Kit>/<building>.prefab        assembled buildings (write_building_prefab), placed
                                         repeatedly and edited by hand in the editor
  Prefabs/generated.json                 what this script last wrote to each prefab (hashes)

Hand edits are kept: a prefab whose file no longer matches what this script last
wrote there was edited in the editor, and the script leaves it alone (reports
it; --force rewrites it). Unedited prefabs are rewritten, so kit changes reach
them.

Module frame: x across the facade from 0 to the kit's bay width, y up from the
floor line, z out of the wall (facade plane z = 0, wall body to -WALL). Pivot at
the bottom left of the facade plane. Ground-floor modules carry the steps up to
a raised first floor (they stand out on the sidewalk, z > 0).

assemble() lays a kit onto a rectangular building (the reference for the engine's
assembler): placements of module meshes in the building's frame (x along the
front, y up, z out of the front; the building runs back to z = -depth).

Usage: python tools/building_kit.py   (also called by road_test_scene.py)
"""

import argparse
import hashlib
import json
import math
import random
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

import woodland_assets as wa
import building_materials

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
BUILDINGS = ASSETS / "Buildings"
MATERIAL = BUILDINGS / "Materials" / "kit_vertex.material"
PREFABS = BUILDINGS / "Prefabs"
MANIFEST = PREFABS / "generated.json"
NS = "urn:engine-components"
WALL = 0.35        # m: wall body behind the facade plane
PLASTER = (0.80, 0.78, 0.73)
FLOOR_FINISH = (0.50, 0.44, 0.36)   # interior floors (the Floors interior option)
CORE_WALL = (0.74, 0.73, 0.70)      # the stair core's walls
STAIR = (0.52, 0.52, 0.50)          # its flights and landings   # the walls' inside faces (hollow shells; never wall-textured)

# Colours (vertex colours on a white material).
BRICK_RED = (0.46, 0.21, 0.15)
BRICK_BROWN = (0.40, 0.24, 0.17)
BROWNSTONE = (0.24, 0.15, 0.11)
BROWNSTONE_DARK = (0.18, 0.11, 0.08)
STONE = (0.70, 0.66, 0.58)
STEP_STONE = (0.56, 0.54, 0.50)
IRON_CREAM = (0.78, 0.74, 0.64)
IRON_DARK = (0.10, 0.11, 0.11)
METAL_CORNICE = (0.52, 0.50, 0.46)
WOOD_DARK = (0.20, 0.12, 0.08)
FRAME_GREEN = (0.08, 0.16, 0.11)
FRAME_WHITE = (0.82, 0.82, 0.78)
SIGN_GREEN = (0.10, 0.26, 0.18)
AWNING = (0.12, 0.30, 0.20)
ROOF_TAR = (0.16, 0.16, 0.17)
TANK_WOOD = (0.36, 0.27, 0.19)


# --- geometry ------------------------------------------------------------------------

FACES = {
    "+z": (((0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1)), (0, 0, 1)),
    "-z": (((1, 0, 0), (0, 0, 0), (0, 1, 0), (1, 1, 0)), (0, 0, -1)),
    "+x": (((1, 0, 1), (1, 0, 0), (1, 1, 0), (1, 1, 1)), (1, 0, 0)),
    "-x": (((0, 0, 0), (0, 0, 1), (0, 1, 1), (0, 1, 0)), (-1, 0, 0)),
    "+y": (((0, 1, 1), (1, 1, 1), (1, 1, 0), (0, 1, 0)), (0, 1, 0)),
    "-y": (((0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)), (0, -1, 0)),
}


# Distance LODs (write_kits): while set, trims thinner than this face-on (m) are
# left out: muntins, frame rails, pickets, transoms and sills alias to a flicker
# under the TAA jitter once they are under a pixel. Wall bodies (WALL deep:
# wall_with_openings) always stay, however narrow a pier between openings.
DETAIL_MIN = 0.0
LOD_THRESHOLDS = (0.065, 0.12)   # LOD1, LOD2: thinner than this face-on
LOD_DISTANCES = (35.0, 120.0)    # m: where the levels take over
FAR_GLASS = (0.16, 0.18, 0.2)    # windows at the last level: the fake interiors' far tone


def box(mb, x0, x1, y0, y1, z0, z1, color, skip=()):
    """An axis-aligned box; `skip` names faces left out (hidden against neighbours)."""
    if x1 - x0 <= 1e-6 or y1 - y0 <= 1e-6 or z1 - z0 <= 1e-6:
        return
    if DETAIL_MIN and min(x1 - x0, y1 - y0) < DETAIL_MIN and abs((z1 - z0) - WALL) > 1e-6:
        return
    lo, hi = np.array([x0, y0, z0]), np.array([x1, y1, z1])
    for name, (corners, normal) in FACES.items():
        if name in skip:
            continue
        points = [lo + (hi - lo) * np.array(c) for c in corners]
        n = np.array(normal, dtype=float)
        # UVs: world metres on the face's plane.
        axis_u = np.array([1, 0, 0]) if abs(n[0]) < .5 else np.array([0, 0, 1])
        ids = [mb.vertex(p, n, (float(np.dot(p, axis_u)), float(p[1] if abs(n[1]) < .5 else p[2])), color)
               for p in points]
        mb.quad(*ids)


def beam(mb, p0, p1, width, height, color, up=(0, 1, 0)):
    """A box along p0 -> p1, `width` across and `height` along `up` (stair stringers, rails)."""
    if DETAIL_MIN and max(width, height) < DETAIL_MIN:
        return
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    d = p1 - p0
    length = np.linalg.norm(d)
    if length < 1e-6:
        return
    f = d / length
    side = np.cross(f, np.asarray(up, float))
    if np.linalg.norm(side) < 1e-6:
        side = np.cross(f, [1, 0, 0])
    side /= np.linalg.norm(side)
    u = np.cross(side, f)
    corners = {}
    for i, a in enumerate((0, length)):
        for j, s in enumerate((-width / 2, width / 2)):
            for k, h in enumerate((-height / 2, height / 2)):
                corners[(i, j, k)] = p0 + f * a + side * s + u * h
    faces = [((0, 0, 0), (0, 1, 0), (0, 1, 1), (0, 0, 1), -f), ((1, 1, 0), (1, 0, 0), (1, 0, 1), (1, 1, 1), f),
             ((1, 0, 0), (0, 0, 0), (0, 0, 1), (1, 0, 1), -side), ((0, 1, 0), (1, 1, 0), (1, 1, 1), (0, 1, 1), side),
             ((0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0), -u), ((0, 0, 1), (0, 1, 1), (1, 1, 1), (1, 0, 1), u)]
    for a, b, c, e, n in faces:
        pts = [corners[a], corners[b], corners[c], corners[e]]
        # Wind toward n.
        if np.dot(np.cross(pts[1] - pts[0], pts[3] - pts[0]), n) < 0:
            pts = [pts[1], pts[0], pts[3], pts[2]]
        ids = [mb.vertex(p, n, (float(p[0] + p[2]), float(p[1])), color) for p in pts]
        mb.quad(*ids)


def prism(mb, cx, cz, radius, y0, y1, sides, color, cap=True):
    """A vertical prism (water tanks)."""
    for i in range(sides):
        a0, a1 = 2 * math.pi * i / sides, 2 * math.pi * (i + 1) / sides
        p0 = np.array([cx + radius * math.cos(a0), 0, cz + radius * math.sin(a0)])
        p1 = np.array([cx + radius * math.cos(a1), 0, cz + radius * math.sin(a1)])
        n = np.array([math.cos((a0 + a1) / 2), 0, math.sin((a0 + a1) / 2)])
        pts = [p1 + [0, y0, 0], p0 + [0, y0, 0], p0 + [0, y1, 0], p1 + [0, y1, 0]]
        if np.dot(np.cross(pts[1] - pts[0], pts[3] - pts[0]), n) < 0:
            pts = [pts[1], pts[0], pts[3], pts[2]]
        ids = [mb.vertex(p, n, (radius * a0, p[1]), color) for p in pts]
        mb.quad(*ids)
    if cap:
        centre = mb.vertex((cx, y1, cz), (0, 1, 0), (0, 0), color)
        ring = [mb.vertex((cx + radius * math.cos(2 * math.pi * i / sides), y1,
                           cz + radius * math.sin(2 * math.pi * i / sides)), (0, 1, 0), (0, 0), color)
                for i in range(sides)]
        for i in range(sides):
            mb.tri(centre, ring[(i + 1) % sides], ring[i])


def wall_with_openings(mb, width, height, openings, color, skip_sides=True):
    """The wall body (facade plane z = 0, back at -WALL) with rectangular openings
    (x0, x1, y0, y1); reveals take the wall's colour. Back, top, bottom and the
    module's own sides are left out (neighbours, floors and the interior hide them)."""
    xs = sorted({0.0, width} | {o[0] for o in openings} | {o[1] for o in openings})
    ys = sorted({0.0, height} | {o[2] for o in openings} | {o[3] for o in openings})
    for i in range(len(xs) - 1):
        for j in range(len(ys) - 1):
            x0, x1, y0, y1 = xs[i], xs[i + 1], ys[j], ys[j + 1]
            cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
            if any(o[0] <= cx <= o[1] and o[2] <= cy <= o[3] for o in openings):
                continue
            skip = {"-z"}
            # Faces against neighbouring wall cells or outside the module are hidden.
            if x0 <= 1e-6 and skip_sides: skip.add("-x")
            if x1 >= width - 1e-6 and skip_sides: skip.add("+x")
            if y0 <= 1e-6: skip.add("-y")
            if y1 >= height - 1e-6: skip.add("+y")
            def solid(px, py):
                return 0 <= px <= width and 0 <= py <= height and not any(
                    o[0] <= px <= o[1] and o[2] <= py <= o[3] for o in openings)
            if x0 > 1e-6 and solid(x0 - 1e-3, cy): skip.add("-x")
            if x1 < width - 1e-6 and solid(x1 + 1e-3, cy): skip.add("+x")
            if y0 > 1e-6 and solid(cx, y0 - 1e-3): skip.add("-y")
            if y1 < height - 1e-6 and solid(cx, y1 + 1e-3): skip.add("+y")
            box(mb, x0, x1, y0, y1, -WALL, 0.0, color, skip)
            inside_face(mb, x0, x1, y0, y1)


def inside_face(mb, x0, x1, y0, y1):
    """A wall cell's inside face (z = -WALL, facing in), plaster: buildings are
    hollow shells (todo.md "Buildings: pieces, outlines and hollow shells").
    Kept at the first distance level (a large room's far wall), left out at the
    last (nobody stands inside a building that far away)."""
    if DETAIL_MIN >= LOD_THRESHOLDS[1]:
        return
    ids = [mb.vertex(p, (0.0, 0.0, -1.0), (p[0], p[1]), PLASTER)
           for p in ((x1, y0, -WALL), (x0, y0, -WALL), (x0, y1, -WALL), (x1, y1, -WALL))]
    mb.quad(*ids)


# --- corner and crown pieces (todo.md "Buildings: pieces, outlines and hollow shells") ---
#
# Two walls meeting at an outward (convex) corner close by themselves at any angle:
# each ends at the outline's corner, their outside faces meet along the corner's
# edge and their bodies overlap out of sight. corner.outer is a pier dressing that
# edge. At an inward (concave) corner the walls leave a gap behind them, a wall's
# thickness square (a parallelogram at other angles): corner.inner is a unit block
# the assembler shears onto it. A cornice projects past the facade, so at an
# outward corner two cornices leave a wedge open outside: crown.corner is a unit
# cap the assembler shears onto it.

def corner_pier(half, colour, height=1.0):
    """corner.outer: a square pier centred on the corner (unit height, scaled to
    the wall's), `half` past each facade."""
    mb = wa.MeshBuilder()
    box(mb, -half, half, 0.0, height, -half, half, colour, skip={"-y"})
    return mb


def corner_filler():
    """corner.inner: the unit block x 0..1, z -1..0, y 0..1 (the assembler maps x
    and z onto the gap's two sides: a wall's thickness along each wall's inward
    normal), plaster on every face (only its inside faces show)."""
    mb = wa.MeshBuilder()
    box(mb, 0.0, 1.0, 0.0, 1.0, -1.0, 0.0, PLASTER)
    return mb


def crown_corner(height, depth, colour, band=None):
    """crown.corner: a cornice's corner cap, the unit square x 0..1, z 0..1 out of
    both facades (the assembler scales it by the cornice's depth along each
    facade's outward normal), the cap's height as the cornice's (cornice())."""
    mb = wa.MeshBuilder()
    box(mb, 0.0, 1.0, height * .6, height, 0.0, 1.0, colour)                  # projecting cap
    frieze = min(0.12 / max(depth, 1e-3), 1.0)
    box(mb, 0.0, frieze, 0.0, height * .3, 0.0, frieze, colour, skip={"-y"})  # frieze
    if band:
        box(mb, 0.0, 0.02 / max(depth, 1e-3), height * .3, height * .6, 0.0, 0.02 / max(depth, 1e-3), band)
    return mb


def glass_part(mb):
    """The module's glass, beside its frame: written as its own mesh on the kit's
    glass material (fake interiors: Assets/Shaders/BuildingInterior.hlsl)."""
    if not hasattr(mb, "glass"):
        mb.glass = wa.MeshBuilder()
    return mb.glass


def glass_pane(mb, x0, x1, y0, y1, z):
    """A window pane facing out, in the module's glass part. White: a vision pane,
    with a room behind it (rooms_uv sets its uv when the kit is written)."""
    box(glass_part(mb), x0, x1, y0, y1, z - 0.01, z, VISION, skip={"-z", "+x", "-x", "+y", "-y"})


def rooms_uv(glass, room_width, room_height):
    """Glass uv in rooms: whole numbers pick the room, the fraction is the point on
    its window wall (box() wrote metres on the face: x across, y up from the module's
    floor line). One room a bay (towers: two) and a storey."""
    glass.uv = [(u / room_width, v / room_height) for u, v in glass.uv]


def window(mb, x0, x1, y0, y1, frame=FRAME_GREEN, panes=(1, 2), depth=0.12):
    """Glass and a frame recessed in an opening, with muntins (columns, rows). At
    the last distance level an opaque pane flush with the wall instead: seen at
    a grazing angle far away, the opening's reveals in front of a recessed pane
    aliased to vertical stripes on a facade (Times Square)."""
    if DETAIL_MIN >= LOD_THRESHOLDS[1]:
        # The glass part has no distance levels: an opaque pane in the frame's
        # mesh, flush with the wall, covers the recess (and the glass behind).
        box(mb, x0, x1, y0, y1, -0.02, -0.01, FAR_GLASS, skip={"-z", "+x", "-x", "+y", "-y"})
        return
    z = -depth
    t = 0.06
    glass_pane(mb, x0, x1, y0, y1, z - 0.01)
    box(mb, x0, x1, y0, y0 + t, z - 0.02, z + 0.03, frame, skip={"-z"})
    box(mb, x0, x1, y1 - t, y1, z - 0.02, z + 0.03, frame, skip={"-z"})
    box(mb, x0, x0 + t, y0 + t, y1 - t, z - 0.02, z + 0.03, frame, skip={"-z"})
    box(mb, x1 - t, x1, y0 + t, y1 - t, z - 0.02, z + 0.03, frame, skip={"-z"})
    columns, rows = panes
    for c in range(1, columns):
        x = x0 + (x1 - x0) * c / columns
        box(mb, x - .025, x + .025, y0 + t, y1 - t, z - .015, z + .02, frame, skip={"-z"})
    for r in range(1, rows):
        y = y0 + (y1 - y0) * r / rows
        box(mb, x0 + t, x1 - t, y - .03, y + .03, z - .015, z + .025, frame, skip={"-z"})


def steps(mb, x0, x1, rise_total, risers, run, color, z_front=None, cheeks=None):
    """Steps up to a raised floor: from the sidewalk at z = risers * run out to
    the facade, each a box down to the ground; optional cheek walls."""
    rise = rise_total / risers
    for k in range(risers):
        z1 = (risers - k) * run
        box(mb, x0, x1, 0.0, rise * (k + 1), z1 - run, z1, color, skip={"-y", "-z"} if k else {"-y"})
    if cheeks:
        width, color2 = cheeks
        for side in ((x0 - width, x0), (x1, x1 + width)):
            for k in range(risers):
                z1 = (risers - k) * run
                box(mb, side[0], side[1], 0.0, rise * (k + 1) + 0.35, z1 - run, z1, color2, skip={"-y"})


def railing(mb, x0, x1, z, height, color, spacing=0.12):
    box(mb, x0, x1, height - 0.04, height, z - 0.02, z + 0.02, color)
    box(mb, x0, x1, 0.08, 0.12, z - 0.015, z + 0.015, color)
    n = max(1, int((x1 - x0) / spacing))
    for i in range(n + 1):
        x = x0 + (x1 - x0) * i / n
        box(mb, x - 0.012, x + 0.012, 0.0, height, z - 0.012, z + 0.012, color, skip={"-y"})


def cornice(mb, width, height, depth, color, bracket_spacing, band=BRICK_RED):
    """Frieze, bracketed projecting cap."""
    box(mb, 0, width, 0, height * .3, 0, 0.12, color, skip={"-x", "+x", "-y"})
    box(mb, 0, width, height * .3, height * .6, -WALL, 0.02, band, skip={"-x", "+x", "-z"})
    box(mb, 0, width, height * .6, height, -WALL, depth, color, skip={"-x", "+x"})
    n = max(1, round(width / bracket_spacing))
    for i in range(n):
        x = (i + .5) * width / n
        box(mb, x - 0.06, x + 0.06, height * .25, height * .6, 0.0, depth * .8, color, skip={"-z"})


# --- kits ----------------------------------------------------------------------------

def tenement():
    W, G, F, C = 1.9, 3.6, 3.0, 0.9
    raise_ = 0.54
    m = {}

    def bay(frame, panes):
        mb = wa.MeshBuilder()
        wall_with_openings(mb, W, F, [(0.45, 1.45, 0.85, 2.55)], BRICK_RED)
        window(mb, 0.45, 1.45, 0.85, 2.55, frame, panes)
        box(mb, 0.38, 1.52, 0.77, 0.85, -0.05, 0.07, STONE)              # sill
        box(mb, 0.38, 1.52, 2.55, 2.78, 0.0, 0.05, STONE, skip={"-z"})   # lintel
        return mb
    m["floor.window"] = bay(FRAME_GREEN, (1, 2))
    m["floor.window#White sash"] = bay(FRAME_WHITE, (1, 2))
    m["floor.window#Six over six"] = bay(FRAME_WHITE, (3, 4))

    mb = wa.MeshBuilder()
    wall_with_openings(mb, W, F, [], BRICK_RED)
    m["floor.blind"] = mb

    def shop(sign):
      mb = wa.MeshBuilder()   # shopfront between iron pilasters
      wall_with_openings(mb, W, G, [(0.12, 1.78, 0.0, 3.3)], BRICK_RED)
      box(mb, 0.0, 0.12, 0.0, 3.3, 0.0, 0.08, IRON_DARK, skip={"-y"})
      box(mb, 1.78, 1.9, 0.0, 3.3, 0.0, 0.08, IRON_DARK, skip={"-y"})
      box(mb, 0.12, 1.78, 0.0, 0.5, -0.25, -0.2, WOOD_DARK, skip={"-z", "-y"})            # bulkhead
      window(mb, 0.12, 1.78, 0.5, 2.7, IRON_DARK, (2, 1), depth=0.22)
      box(mb, 0.12, 1.78, 2.7, 2.78, -0.25, -0.15, IRON_DARK, skip={"-z"})
      glass_pane(mb, 0.12, 1.78, 2.78, 3.25, -0.2)                                       # transom
      box(mb, 0.0, 1.9, 3.25, 3.3, -0.1, 0.18, METAL_CORNICE)                            # sign cap
      box(mb, 0.0, 1.9, 2.82, 3.25, 0.0, 0.08, sign, skip={"-z", "-y"})                  # sign band
      return mb
    m["ground.shop"] = shop(SIGN_GREEN)
    m["ground.shop#Red sign"] = shop((0.40, 0.08, 0.06))
    m["ground.shop#Blue sign"] = shop((0.08, 0.13, 0.30))

    mb = wa.MeshBuilder()   # residential door, 3 steps up
    wall_with_openings(mb, W, G, [(0.45, 1.45, 0.0, 3.0)], BRICK_RED)
    box(mb, 0.45, 1.45, 0.0, raise_, -WALL, 0.0, STEP_STONE, skip={"-z", "-x", "+x"})   # threshold
    box(mb, 0.45, 1.45, raise_, 2.6, -0.3, -0.25, WOOD_DARK, skip={"-z"})                # door
    window(mb, 0.45, 1.45, 2.6, 3.0, FRAME_GREEN, (1, 1), depth=0.27)                   # transom
    box(mb, 0.33, 0.45, 0.0, 3.05, 0.0, 0.08, STONE, skip={"-y", "-z"})
    box(mb, 1.45, 1.57, 0.0, 3.05, 0.0, 0.08, STONE, skip={"-y", "-z"})
    box(mb, 0.33, 1.57, 3.0, 3.22, 0.0, 0.12, STONE)
    steps(mb, 0.45, 1.45, raise_, 3, 0.3, STEP_STONE)
    m["ground.entrance"] = mb

    mb = wa.MeshBuilder()   # residential ground floor: a window over a stone base (raised first floor)
    wall_with_openings(mb, W, G, [(0.45, 1.45, 1.1, 2.95)], BRICK_RED)
    box(mb, 0.0, W, 0.0, 0.9, 0.0, 0.04, STONE, skip={"-y", "-z", "-x", "+x"})
    window(mb, 0.45, 1.45, 1.1, 2.95, FRAME_GREEN, (1, 2))
    box(mb, 0.38, 1.52, 1.02, 1.1, -0.05, 0.07, STONE)
    box(mb, 0.38, 1.52, 2.95, 3.18, 0.0, 0.05, STONE, skip={"-z"})
    m["ground.window"] = mb

    mb = wa.MeshBuilder()
    cornice(mb, W, C, 0.55, METAL_CORNICE, 0.95)
    m["crown.cornice"] = mb
    mb = wa.MeshBuilder()
    cornice(mb, W, C, 0.55, (0.14, 0.22, 0.17), 0.63)
    m["crown.cornice#Painted green"] = mb

    mb = wa.MeshBuilder()   # fire escape over two bays, one floor (platform at the floor line)
    w = 2 * W
    box(mb, 0.25, w - 0.25, -0.03, 0.02, 0.0, 1.0, IRON_DARK)
    railing(mb, 0.25, w - 0.25, 0.98, 0.95, IRON_DARK, spacing=0.15)
    for x in (0.25, w - 0.25):
        box(mb, x - .015, x + .015, 0.0, 0.95, 0.0, 1.0, IRON_DARK)
    # Stair down to the platform below (from its far end).
    beam(mb, (w - 0.6, 0.0, 0.55), (0.9, -F + 0.05, 0.55), 0.5, 0.06, IRON_DARK)
    for side in (0.3, 0.8):
        beam(mb, (w - 0.6, 0.9, side), (0.9, -F + 0.95, side), 0.03, 0.03, IRON_DARK)
    m["overlay.fire_escape"] = mb

    m["corner.outer"] = corner_pier(0.22, STONE)          # stone quoins
    m["corner.inner"] = corner_filler()
    m["crown.corner"] = crown_corner(C, 0.55, METAL_CORNICE, BRICK_RED)
    kit = {"name": "Brick tenement walk-up", "bay": W, "ground": G, "floor": F, "crown": C,
           "firstFloorRaise": raise_, "entrance": "centre", "groundDefault": "ground.shop",
           "floors": [4, 6], "roof": ["water_tank", "bulkhead"], "overlays": {"overlay.fire_escape": 2},
           # Old-law tenements mostly carry their fire escapes on the street front (the 1901 law
           # asked for front and rear); the rest go on an alley or rear wall.
           "overlayRules": {"overlay.fire_escape": {"chance": 0.85, "front": 0.6}},
           "pieces": {"wall": WALL, "crownDepth": 0.55, "pierHalf": 0.22}}
    return kit, m


def brownstone():
    W, G, F, C = 2.1, 5.4, 3.2, 0.9      # base: garden level (1.6 above the street) and parlour floor
    raise_ = 1.6
    m = {}

    def bay(hood):
        mb = wa.MeshBuilder()
        wall_with_openings(mb, W, F, [(0.5, 1.6, 0.7, 2.75)], BROWNSTONE)
        window(mb, 0.5, 1.6, 0.7, 2.75, WOOD_DARK, (1, 2))
        box(mb, 0.42, 1.68, 0.62, 0.7, -0.05, 0.08, BROWNSTONE_DARK)
        if hood:
            box(mb, 0.38, 1.72, 2.75, 3.0, 0.0, 0.16, BROWNSTONE_DARK)    # hood
            for x in (0.44, 1.66):
                box(mb, x - .05, x + .05, 2.55, 2.75, 0.0, 0.12, BROWNSTONE_DARK, skip={"-z"})
        else:
            box(mb, 0.45, 1.65, 2.75, 2.9, 0.0, 0.04, BROWNSTONE_DARK, skip={"-z"})
        return mb
    m["floor.window"] = bay(True)
    m["floor.window#Plain lintel"] = bay(False)

    mb = wa.MeshBuilder()
    wall_with_openings(mb, W, F, [], BROWNSTONE)
    m["floor.blind"] = mb

    mb = wa.MeshBuilder()   # garden window behind an areaway railing, tall parlour window above
    wall_with_openings(mb, W, G, [(0.55, 1.55, 0.3, 1.35), (0.5, 1.6, 2.0, 4.75)], BROWNSTONE)
    box(mb, 0.0, W, 0.0, 1.55, 0.0, 0.03, BROWNSTONE_DARK, skip={"-y", "-z", "-x", "+x"})   # rusticated base
    window(mb, 0.55, 1.55, 0.3, 1.35, WOOD_DARK, (2, 1))
    window(mb, 0.5, 1.6, 2.0, 4.75, WOOD_DARK, (1, 2))
    box(mb, 0.42, 1.68, 1.92, 2.0, -0.05, 0.08, BROWNSTONE_DARK)
    box(mb, 0.35, 1.75, 4.75, 5.05, 0.0, 0.2, BROWNSTONE_DARK)
    railing(mb, 0.05, W - 0.05, 1.5, 1.0, IRON_DARK)
    m["ground.window"] = mb

    mb = wa.MeshBuilder()   # high stoop to the parlour floor, door with a hood
    wall_with_openings(mb, W, G, [(0.5, 1.6, raise_, raise_ + 2.7)], BROWNSTONE)
    box(mb, 0.0, W, 0.0, 1.55, 0.0, 0.03, BROWNSTONE_DARK, skip={"-y", "-z", "-x", "+x"})
    box(mb, 0.5, 1.6, raise_, raise_ + 2.7, -0.3, -0.25, WOOD_DARK, skip={"-z"})
    box(mb, 0.4, 1.7, raise_ + 2.7, raise_ + 2.95, 0.0, 0.28, BROWNSTONE_DARK)
    for x in (0.42, 1.68):
        box(mb, x - .06, x + .06, raise_ + 2.3, raise_ + 2.7, 0.0, 0.22, BROWNSTONE_DARK)
    box(mb, 0.35, 1.75, raise_ - 0.05, raise_, 0.0, 0.5, BROWNSTONE_DARK)                 # landing
    box(mb, 0.35, 1.75, 0.0, raise_ - 0.05, 0.0, 0.5, BROWNSTONE, skip={"-y", "-z"})
    steps(mb, 0.45, 1.65, raise_, 9, 0.3, BROWNSTONE_DARK, cheeks=(0.12, BROWNSTONE))
    m["ground.entrance"] = mb

    mb = wa.MeshBuilder()
    cornice(mb, W, C, 0.6, WOOD_DARK, 0.7, band=BROWNSTONE)
    m["crown.cornice"] = mb
    mb = wa.MeshBuilder()
    cornice(mb, W, C, 0.6, (0.07, 0.07, 0.07), 0.525, band=BROWNSTONE)
    m["crown.cornice#Black"] = mb

    m["corner.outer"] = corner_pier(0.2, BROWNSTONE_DARK)
    m["corner.inner"] = corner_filler()
    m["crown.corner"] = crown_corner(C, 0.6, WOOD_DARK, BROWNSTONE)
    kit = {"name": "Brownstone / row house", "bay": W, "ground": G, "floor": F, "crown": C,
           "firstFloorRaise": raise_, "entrance": "left", "groundDefault": "ground.window",
           "floors": [3, 5], "roof": ["bulkhead"], "overlays": {},
           "pieces": {"wall": WALL, "crownDepth": 0.6, "pierHalf": 0.2}}
    return kit, m


def cast_iron_loft():
    W, G, F, C = 3.0, 4.6, 4.2, 1.3
    raise_ = 0.9
    m = {}

    def pilasters(mb, height):
        box(mb, 0.0, 0.2, 0.0, height, 0.0, 0.14, IRON_CREAM, skip={"-y", "+y", "-x"})
        box(mb, W - 0.2, W, 0.0, height, 0.0, 0.14, IRON_CREAM, skip={"-y", "+y", "+x"})

    def bay(panes):
        mb = wa.MeshBuilder()
        wall_with_openings(mb, W, F, [(0.35, 2.65, 0.6, 3.6)], IRON_CREAM)
        window(mb, 0.35, 2.65, 0.6, 3.6, IRON_DARK, panes, depth=0.15)
        pilasters(mb, F)
        box(mb, 0.0, W, 3.8, 4.2, 0.0, 0.18, IRON_CREAM, skip={"-x", "+x"})              # entablature
        box(mb, 0.25, 2.75, 0.5, 0.6, 0.0, 0.1, IRON_CREAM)
        return mb
    m["floor.window"] = bay((2, 2))
    m["floor.window#Three lights"] = bay((3, 2))

    mb = wa.MeshBuilder()
    wall_with_openings(mb, W, F, [], BRICK_BROWN)
    m["floor.blind"] = mb

    mb = wa.MeshBuilder()   # storefront over a loading platform, columns at the edges
    wall_with_openings(mb, W, G, [(0.3, 2.7, raise_, 4.1)], IRON_CREAM)
    box(mb, 0.0, W, 0.0, raise_, 0.0, 1.2, STEP_STONE, skip={"-z", "-x", "+x"})          # platform
    box(mb, 0.3, 2.7, raise_, raise_ + 0.4, -0.2, -0.15, IRON_DARK, skip={"-z"})
    window(mb, 0.3, 2.7, raise_ + 0.4, 4.1, IRON_DARK, (3, 1), depth=0.2)
    for x in (0.15, W - 0.15):
        prism(mb, x, 0.25, 0.14, raise_, 4.2, 10, IRON_CREAM)
    box(mb, 0.0, W, 4.1, 4.6, 0.0, 0.3, IRON_CREAM, skip={"-x", "+x"})
    m["ground.shop"] = mb

    mb = wa.MeshBuilder()   # door over the platform, steps up at its side
    wall_with_openings(mb, W, G, [(0.7, 2.3, raise_, 3.6)], IRON_CREAM)
    box(mb, 0.0, 0.6, 0.0, raise_, 0.0, 1.2, STEP_STONE, skip={"-z", "-x"})
    box(mb, 0.7, 2.3, raise_, 3.4, -0.3, -0.25, WOOD_DARK, skip={"-z"})
    window(mb, 0.7, 2.3, 3.4, 3.6, IRON_DARK, (2, 1), depth=0.27)
    box(mb, 0.6, W, 0.0, raise_, 0.0, 0.2, STEP_STONE, skip={"-z", "+x"})
    steps(mb, 0.6, W, raise_, 5, 0.25, STEP_STONE)
    box(mb, 0.0, W, 3.6, 4.6, 0.0, 0.3, IRON_CREAM, skip={"-x", "+x"})
    for x in (0.15, W - 0.15):
        prism(mb, x, 0.25, 0.14, raise_, 3.6, 10, IRON_CREAM)
    m["ground.entrance"] = mb

    mb = wa.MeshBuilder()
    cornice(mb, W, C, 0.85, IRON_CREAM, 0.75, band=IRON_CREAM)
    m["crown.cornice"] = mb

    m["corner.outer"] = corner_pier(0.24, IRON_CREAM)      # a cast-iron corner pilaster
    m["corner.inner"] = corner_filler()
    m["crown.corner"] = crown_corner(C, 0.85, IRON_CREAM, IRON_CREAM)
    kit = {"name": "Cast-iron / loft", "bay": W, "ground": G, "floor": F, "crown": C,
           "firstFloorRaise": raise_, "entrance": "right", "groundDefault": "ground.shop",
           "floors": [5, 8], "roof": ["water_tank"], "overlays": {},
           "pieces": {"wall": WALL, "crownDepth": 0.85, "pierHalf": 0.24}}
    return kit, m


def roof_props():
    props = {}
    mb = wa.MeshBuilder()   # water tank on a steel stand
    for x, z in ((-1.1, -1.1), (1.1, -1.1), (1.1, 1.1), (-1.1, 1.1)):
        box(mb, x - .08, x + .08, 0.0, 2.2, z - .08, z + .08, IRON_DARK, skip={"-y"})
    box(mb, -1.5, 1.5, 2.2, 2.35, -1.5, 1.5, IRON_DARK)
    prism(mb, 0, 0, 1.45, 2.35, 5.4, 12, TANK_WOOD, cap=False)
    for i in range(12):   # conical top
        a0, a1 = 2 * math.pi * i / 12, 2 * math.pi * (i + 1) / 12
        p0 = (1.45 * math.cos(a0), 5.4, 1.45 * math.sin(a0))
        p1 = (1.45 * math.cos(a1), 5.4, 1.45 * math.sin(a1))
        apex = (0, 6.2, 0)
        n = wa.normalize(np.cross(np.subtract(p0, apex), np.subtract(p1, apex)))
        if n[1] < 0:
            n = -n
            ids = [mb.vertex(p, n, (0, 0), METAL_CORNICE) for p in (apex, p0, p1)]
        else:
            ids = [mb.vertex(p, n, (0, 0), METAL_CORNICE) for p in (apex, p1, p0)]
        mb.tri(*ids)
    props["water_tank"] = mb
    mb = wa.MeshBuilder()   # stair bulkhead with a door
    box(mb, -1.3, 1.3, 0.0, 2.6, -1.6, 1.6, BRICK_BROWN, skip={"-y"})
    box(mb, -0.45, 0.45, 0.0, 2.1, 1.6, 1.64, WOOD_DARK, skip={"-y", "-z"})
    box(mb, -1.4, 1.4, 2.6, 2.75, -1.7, 1.7, ROOF_TAR)
    props["bulkhead"] = mb
    mb = wa.MeshBuilder()   # scaffold over one bay and floor (2 m x 3 m, scaled to the kit's), out of the facade
    for x in (0.06, 1.94):
        for z in (0.25, 1.25):
            box(mb, x - .03, x + .03, 0.0, 3.0, z - .03, z + .03, (0.45, 0.46, 0.47))
    box(mb, 0.0, 2.0, -0.03, 0.03, 0.2, 1.3, TANK_WOOD)                                  # planks
    for y in (1.0, 0.5):
        box(mb, 0.0, 2.0, y - .02, y + .02, 1.23, 1.27, (0.45, 0.46, 0.47))              # rails
    beam(mb, (0.06, 0.05, 1.29), (1.94, 2.95, 1.29), 0.04, 0.04, (0.45, 0.46, 0.47))      # brace
    box(mb, 0.0, 2.0, 0.0, 3.0, 1.3, 1.31, (0.18, 0.32, 0.22), skip={"-z"})              # debris net (front)
    props["scaffold_bay"] = mb
    mb = wa.MeshBuilder()   # wall lamp: bracket and lantern, its back on the facade
    box(mb, -0.05, 0.05, -0.1, 0.1, 0.0, 0.06, IRON_DARK)
    beam(mb, (0.0, 0.0, 0.03), (0.0, 0.05, 0.45), 0.03, 0.03, IRON_DARK)
    box(mb, -0.1, 0.1, -0.32, -0.02, 0.35, 0.55, (0.95, 0.85, 0.55))
    box(mb, -0.12, 0.12, -0.02, 0.03, 0.33, 0.57, IRON_DARK)
    props["wall_lamp"] = mb
    mb = wa.MeshBuilder()   # shop awning: 1 m wide (stretched to the bay), hanging from its top edge, out 1 m
    beam(mb, (0.5, 0.0, 0.04), (0.5, -0.75, 1.0), 1.0, 0.03, AWNING)
    box(mb, 0.0, 1.0, -0.98, -0.74, 0.98, 1.02, AWNING)                                   # valance
    for x in (0.02, 0.98):
        beam(mb, (x, -0.02, 0.02), (x, -0.74, 0.98), 0.025, 0.025, IRON_DARK)             # arms
    props["awning"] = mb
    mb = wa.MeshBuilder()   # sign board: 1 m wide (stretched to the bay), hanging from its top edge
    box(mb, 0.0, 1.0, -0.7, 0.0, 0.0, 0.08, IRON_DARK, skip={"-z"})
    box(mb, 0.06, 0.94, -0.62, -0.08, 0.08, 0.1, SIGN_GREEN, skip={"-z"})
    box(mb, 0.15, 0.85, -0.42, -0.28, 0.1, 0.11, IRON_CREAM, skip={"-z"})               # lettering band
    props["sign_board"] = mb
    mb = wa.MeshBuilder()   # rooftop plant: a louvered box (centred)
    box(mb, -4.0, 4.0, 0.0, 4.5, -3.0, 3.0, ALUMINIUM_DARK, skip={"-y"})
    y = 0.4
    while y < 4.2:
        box(mb, -4.05, 4.05, y, y + 0.08, -3.05, 3.05, (0.45, 0.46, 0.47), skip={"-y", "+y"})
        y += 0.35
    props["rooftop_plant"] = mb
    mb = wa.MeshBuilder()   # antenna mast with two platforms (centred)
    for x, z in ((-0.6, -0.6), (0.6, -0.6), (0.6, 0.6), (-0.6, 0.6)):
        beam(mb, (x, 0.0, z), (x * 0.3, 18.0, z * 0.3), 0.12, 0.12, (0.75, 0.75, 0.76))
    beam(mb, (0.0, 18.0, 0.0), (0.0, 32.0, 0.0), 0.15, 0.15, (0.75, 0.75, 0.76))
    for y in (6.0, 13.0):
        box(mb, -1.0, 1.0, y, y + 0.1, -1.0, 1.0, (0.4, 0.4, 0.42))
    box(mb, -0.12, 0.12, 31.8, 32.2, -0.12, 0.12, (0.9, 0.1, 0.08))      # beacon
    props["antenna"] = mb
    mb = wa.MeshBuilder()   # roof slab (unit, scaled to the footprint) and its parapet cap
    box(mb, 0.0, 1.0, 0.0, 1.0, -1.0, 0.0, ROOF_TAR, skip={"-y"})
    props["roof_slab"] = mb
    # Not wall-textured (the kits' materials texture faces by vertex alpha).
    props["roof_tri"] = mask_textured(roof_triangle(), ())
    props["floor_tri"] = mask_textured(roof_triangle(FLOOR_FINISH), ())
    return props


def roof_triangle(top=ROOF_TAR):
    """roof_tri: a unit triangle (x, z) (0, 0), (1, 0), (0, 1), its roof on top (y = 1)
    and the top floor's ceiling under it (y = 0, plaster). Any polygon's roof is
    these mapped onto its triangles (BuildingAssembler's outline assembler: an
    affine map takes the unit triangle onto any triangle). floor_tri: the same
    with a floor on top (interior floor slabs)."""
    mb = wa.MeshBuilder()
    corners = [np.array(c, float) for c in ((0, 0), (1, 0), (0, 1))]
    for y, normal, colour in ((1.0, (0.0, 1.0, 0.0), top), (0.0, (0.0, -1.0, 0.0), PLASTER)):
        pts = [np.array([c[0], y, c[1]]) for c in corners]
        if np.dot(np.cross(pts[1] - pts[0], pts[2] - pts[0]), normal) < 0:
            pts = [pts[0], pts[2], pts[1]]
        ids = [mb.vertex(q, normal, (q[0], q[2]), colour) for q in pts]
        mb.tri(*ids)
    return mb



# --- glass towers ----------------------------------------------------------------------
# Curtain-wall modules are two parts: the frame (aluminium, on the kit's vertex-colour
# material) and the glass (vision panes white, spandrel bands grey, on a reflective
# glass material that tints them). They are blocks of 4 bays x 4 floors (and 1-floor
# blocks for the rest), so a tower is a few hundred pieces, not thousands.

ALUMINIUM = (0.60, 0.62, 0.64)
ALUMINIUM_DARK = (0.17, 0.18, 0.19)
VISION = (1.0, 1.0, 1.0)      # vision glass: a room behind it (BuildingInterior.hlsl: white only)
SPANDREL = (0.40, 0.40, 0.42)
PARAPET_GLASS = (0.66, 0.68, 0.70)   # glass against the sky: no room
GLASS_MATERIALS = {
    # name: (tint, metallic): smooth, reflective (they show the scene's sky).
    "bronze": ((0.30, 0.23, 0.16), 0.85),       # Seagram-era tinted glass
    "silverblue": ((0.42, 0.50, 0.56), 0.90),   # contemporary (One WTC, Hudson Yards)
    "grey": ((0.26, 0.29, 0.31), 0.80),         # residential window walls
    "window": ((0.06, 0.06, 0.06), 0.0),        # punched windows of the masonry kits: clear glass
}
# The clear glass over real interiors (glass_<name>_clear): (reflection colour, metallic, opacity).
# Glass (Material.glassFresnel): the reflection is drawn whole over what shows through, and what
# shows through, (1 - opacity) less the Fresnel reflectance, falls toward grazing angles: straight on
# only a trace of the room shows (about 2%), along the facade it is a mirror (2026-12-09, user: the towers
# should read as huge reflective tinted panes; 0.7 still read as see-through, 0.98 asked for). Before,
# blended glass scaled its reflection by its opacity, and a metallic bronze base tinted the sky amber.
# Reflection colour near neutral (f0 about 0.25, a little of the kit's tint).
CLEAR_GLASS = {
    "bronze": ((0.30, 0.25, 0.18), 0.85, 0.98),
    "silverblue": ((0.24, 0.30, 0.36), 0.85, 0.98),
    "grey": ((0.24, 0.26, 0.28), 0.8, 0.98),
    "window": ((0.05, 0.06, 0.06), 0.0, 0.72),   # punched windows: plain glass, as before
}
# Fake interiors behind the vision glass (Material | Interior). Each glass material
# comes in each: glass_<name>.material the first (the city's), glass_<name>_<interior>
# the others, to swap in on a building's glass parts.
INTERIORS = {
    # Daytime city: dim rooms, a few lights on, soft as through dusty glass.
    "dark": dict(interiorRoomDepth=4.5, interiorLitShare=0.08, interiorLightBrightness=0.6,
                 interiorDaylight=0.9, interiorBlur=0.55, interiorBlindShare=0.5, interiorFurniture=0.6,
                 interiorTransmission=0.75),
    # Evening: most lights on, crisper.
    "lit": dict(interiorRoomDepth=4.5, interiorLitShare=0.6, interiorLightBrightness=2.5,
                interiorDaylight=0.3, interiorBlur=0.25, interiorBlindShare=0.4, interiorFurniture=0.7,
                interiorTransmission=0.8),
}
INTERIOR_SHADER = "Assets/Shaders/BuildingInterior.hlsl"
BRONZE = (0.24, 0.17, 0.11)
CONCRETE = (0.78, 0.77, 0.74)
PRECAST = (0.80, 0.76, 0.67)         # light-tan precast (MetLife)
PRECAST_LIGHT = (0.82, 0.80, 0.75)   # light concrete piers (the Harlem State Office Building)
LIMESTONE = (0.76, 0.72, 0.64)       # Indiana limestone piers (30 Rockefeller Plaza, the Empire State Building)
# Curtain-wall pieces are one bay wide (were 4, 6.1 m: an edge took whole blocks, so short
# edges squeezed a block to a sixth and others stretched it half again; 2026-12-03).
BLOCK_BAYS = 1
# An overlay's (fire escape's) placement when the kit has no overlayRules entry for it: the
# share of buildings that get one, and of those the share on the street front (the default
# of BuildingKitDefinition::OverlayRule).
OVERLAY_RULE = {"chance": 0.55, "front": 0.2}


def curtain_block(W, F, floors, frame, fin, spandrel, glass_spandrel=True, spandrel_colour=SPANDREL,
                  bays=BLOCK_BAYS):
    """A curtain wall `bays` bays wide and `floors` floors tall: (frame, glass).
    Mullions on each bay's left edge (the next block or a corner column closes the
    right), a transom at each floor line and at the spandrel's top."""
    fm, gm = wa.MeshBuilder(), wa.MeshBuilder()
    width, height = W * bays, F * floors
    for f in range(floors):
        y0 = f * F
        for b in range(bays):
            x0 = b * W
            if glass_spandrel:
                box(gm, x0, x0 + W, y0, y0 + spandrel, -0.07, -0.06, spandrel_colour,
                    skip={"-z", "-x", "+x", "-y", "+y"})
            else:
                box(fm, x0, x0 + W, y0, y0 + spandrel, -0.07, -0.02, frame, skip={"-z", "-x", "+x", "-y", "+y"})
            box(gm, x0, x0 + W, y0 + spandrel, y0 + F, -0.07, -0.06, VISION, skip={"-z", "-x", "+x", "-y", "+y"})
        box(fm, 0.0, width, y0 - 0.04, y0 + 0.04, -0.07, 0.06, frame, skip={"-z", "-x", "+x"})
        box(fm, 0.0, width, y0 + spandrel - 0.025, y0 + spandrel + 0.025, -0.07, 0.04, frame, skip={"-z", "-x", "+x"})
    fin_width, fin_depth = fin
    for b in range(bays):
        x = b * W
        box(fm, x - fin_width / 2, x + fin_width / 2, 0.0, height, -0.07, fin_depth, frame, skip={"-z", "-y", "+y"})
    return fm, gm


def lobby_block(W, G, frame, fin, entrance, bays=BLOCK_BAYS):
    """The ground floor: tall glass with a transom at 3.2 m and the slab edge on top;
    the entrance has doors in its middle bays and a canopy."""
    fm, gm = wa.MeshBuilder(), wa.MeshBuilder()
    width = W * bays
    slab = 0.7
    for b in range(bays):
        x0 = b * W
        box(gm, x0, x0 + W, 0.0, G - slab, -0.25, -0.24, VISION, skip={"-z", "-x", "+x", "-y", "+y"})
        box(gm, x0, x0 + W, G - slab, G, -0.07, -0.06, SPANDREL, skip={"-z", "-x", "+x", "-y", "+y"})
    for y in (0.0, 3.2, G - slab):
        box(fm, 0.0, width, y, y + 0.08, -0.25, -0.12, frame, skip={"-z", "-x", "+x"})
    for b in range(bays):
        x = b * W
        box(fm, x - fin[0] / 2, x + fin[0] / 2, 0.0, G, -0.25, fin[1], frame, skip={"-z", "-y", "+y"})
    if entrance:
        # A pair of doors filling the bay (1.3 m by 2.4 m) and a canopy over it.
        x0 = 0.0
        box(fm, x0 + 0.1, x0 + width - 0.1, 0.0, 2.4, -0.2, -0.16, ALUMINIUM_DARK, skip={"-z"})
        box(fm, x0 + width / 2 - 0.02, x0 + width / 2 + 0.02, 0.0, 2.4, -0.2, -0.1, frame, skip={"-z"})
        box(fm, -0.3, width + 0.3, 3.5, 3.75, -0.1, 2.4, ALUMINIUM_DARK)        # canopy
    return fm, gm


def louvered_screen(W, H, frame, bays=BLOCK_BAYS):
    fm = wa.MeshBuilder()
    width = W * bays
    if DETAIL_MIN >= LOD_THRESHOLDS[1]:
        # Far away a solid screen: its 12 cm fins every bay aliased to a
        # flickering comb on the crowns (the slats are gone already).
        box(fm, 0.0, width, 0.0, H, -0.6, 0.12, frame, skip={"-z", "-x", "+x", "-y"})
        return fm
    box(fm, 0.0, width, 0.0, H, -0.6, -0.55, ALUMINIUM_DARK, skip={"-z", "-x", "+x", "-y"})
    y = 0.15
    while y < H - 0.2:
        box(fm, 0.0, width, y, y + 0.08, -0.2, 0.08, frame, skip={"-x", "+x"})
        y += 0.32
    box(fm, 0.0, width, H - 0.15, H, -0.6, 0.12, frame, skip={"-x", "+x"})
    for b in range(bays):
        box(fm, b * W - 0.06, b * W + 0.06, 0.0, H, -0.55, 0.1, frame, skip={"-y", "+y"})
    return fm


def glass_parapet(W, H, frame, bays=BLOCK_BAYS):
    fm, gm = wa.MeshBuilder(), wa.MeshBuilder()
    width = W * bays
    box(gm, 0.0, width, 0.0, H, -0.07, -0.06, PARAPET_GLASS, skip={"-z", "-x", "+x", "-y", "+y"})
    box(fm, 0.0, width, H - 0.1, H, -0.1, 0.08, frame, skip={"-x", "+x"})
    for b in range(bays):
        box(fm, b * W - 0.03, b * W + 0.03, 0.0, H, -0.07, 0.05, frame, skip={"-y", "+y"})
    return fm, gm


def glass_tower(name, glass, frame, fin, spandrel, glass_spandrel, F, G, spandrel_colour=SPANDREL, floors=(12, 60),
                wall=0.07, bay=1.524, bays=BLOCK_BAYS):
    """A glass tower kit (.md/buildings_notes.md "Towers: references"): 5 ft (1.524 m)
    bays (or `bay`), `bays` to a block, floor height F, lobby height G."""
    W, C = bay, 4.5
    m = {}
    m["floor.block4"] = curtain_block(W, F, 4, frame, fin, spandrel, glass_spandrel, spandrel_colour, bays)
    m["floor.block1"] = curtain_block(W, F, 1, frame, fin, spandrel, glass_spandrel, spandrel_colour, bays)
    m["ground.lobby"] = lobby_block(W, G, frame, fin, False, bays)
    m["ground.entrance"] = lobby_block(W, G, frame, fin, True, bays)
    m["crown.screen"] = louvered_screen(W, C, frame, bays)
    m["crown.screen#Glass parapet"] = glass_parapet(W, C, frame, bays)
    mb = wa.MeshBuilder()   # podium edge: a low aluminium parapet on a setback's roof
    box(mb, 0.0, W * bays, 0.0, 1.1, -0.25, 0.1, frame, skip={"-x", "+x"})
    m["crown.parapet"] = mb
    mb = wa.MeshBuilder()   # corner column (unit height, scaled), centred on the corner
    box(mb, -0.3, 0.3, 0.0, 1.0, -0.3, 0.3, frame, skip={"-y"})
    m["corner"] = mb
    m["corner.outer"] = corner_pier(0.3, frame)            # the same column, by its piece role
    m["corner.inner"] = corner_filler()
    m["crown.corner"] = crown_corner(1.1, 0.12, frame)      # the parapet's cap
    kit = {"name": name, "bay": W, "ground": G, "floor": F, "crown": C,
           "firstFloorRaise": 0.0, "entrance": "centre", "groundDefault": "ground.lobby", "floors": list(floors),
           "roof": [], "overlays": {}, "blockBays": bays, "glass": glass, "roomBays": 2,
           "pieces": {"wall": wall, "crownDepth": 0.12, "pierHalf": 0.3}}
    return kit, m


def glass_tower_modernist():
    # Lever House / Seagram (1952-1970s): tinted bronze glass between deep bronze I-beam
    # mullions, dark glass spandrels, 12.5 ft floors, a tall lobby; stands on a plaza.
    return glass_tower("Modernist glass slab (Seagram, Lever House)", "bronze", BRONZE, (0.10, 0.32), 0.95, True,
                       F=3.81, G=7.0, spandrel_colour=(0.30, 0.28, 0.27), floors=(20, 45))


def glass_tower_contemporary():
    # One WTC / Hudson Yards: near-flush unitized glass, 5 ft x 13 ft 4 in units spanning the
    # floor, silver-blue reflective; a fritted band at the slab; a tall glass lobby.
    return glass_tower("Contemporary glass tower (One WTC, Hudson Yards)", "silverblue", (0.72, 0.74, 0.76),
                       (0.05, 0.05), 0.55, True, F=4.064, G=9.0, spandrel_colour=(0.78, 0.80, 0.82),
                       floors=(30, 100))


def glass_residential():
    # Residential window wall (432 Park and most new condos): glass between the floor slabs,
    # the slab edges showing as concrete bands; lower floors.
    return glass_tower("Residential window wall", "grey", CONCRETE, (0.06, 0.04), 0.42, False, F=3.2, G=5.0,
                       floors=(15, 90))


def concrete_grid_tower():
    # Cast-in-place concrete grid (Kips Bay Towers, 1960s): a concrete column on
    # every bay line and a slab band at every floor, the windows set deep between them; the
    # glass the reflective grey. The wall is the grid's depth (the windows sit 0.5 m in).
    return glass_tower("Concrete grid tower (Kips Bay)", "grey", CONCRETE, (0.30, 0.0), 0.85, False,
                       F=2.75, G=5.5, floors=(12, 32), wall=0.55)


def precast_fin_tower():
    # Precast concrete panels and fins (MetLife / Pan Am Building, 1963): 6 ft panels a storey
    # tall around a 4 x 8 ft window, tapered fins 0.33 m proud on every bay line.
    return glass_tower("Precast fin tower (MetLife)", "grey", PRECAST, (0.30, 0.33), 1.0, False,
                       F=4.17, G=6.0, floors=(20, 60), wall=0.15, bay=1.829)


def steel_diagrid_tower():
    # Steel diagrid (Hearst Tower, 2006): a flush curtain wall behind a stainless diagrid,
    # nodes four storeys apart; a block is four bays and four storeys, one X of the diagrid.
    return glass_tower("Steel diagrid tower (Hearst)", "silverblue", (0.66, 0.68, 0.70), (0.05, 0.05), 0.5, True,
                       F=4.1, G=6.0, spandrel_colour=(0.78, 0.80, 0.82), floors=(25, 60), bays=4)


def concrete_frame_midrise():
    # Concrete piers and window strips (Adam Clayton Powell Jr. State Office Building, 1973):
    # broad piers every second bay, dark spandrel panels and bronze windows set back between.
    return glass_tower("Concrete frame mid-rise (Harlem State Office Building)", "bronze", PRECAST_LIGHT,
                       (0.90, 0.45), 0.9, False, F=3.66, G=5.0, floors=(6, 20), wall=0.45, bays=2)


def art_deco_tower():
    # Limestone piers and window strips (30 Rockefeller Plaza 1933, the Empire State Building
    # 1931): a limestone pier on every bay line, the window strip set back between them, dark
    # cast-aluminium spandrels under each window, double-hung windows; setbacks.
    return glass_tower("Art deco tower (30 Rockefeller Plaza)", "window", LIMESTONE, (0.90, 0.0), 1.0, False,
                       F=3.81, G=6.0, floors=(15, 102), wall=0.3, bay=2.5)


def core_module(w, d, F, top=False):
    """core.stair / core.top: a stair core w wide and d deep (x 0..w, z -d..0, the
    front at z = 0 with a doorway), one floor high (F, scaled to the ground
    floor's height). Switchback stairs: the front landing at the floor, the left
    flight up to the back landing at half height, the right flight on up to the
    next floor's front landing. core.top (the top floor): the walls and a floor,
    no stairs (the roof is over it)."""
    mb = wa.MeshBuilder()
    T, L, door = 0.15, 1.2, 0.55
    box(mb, 0.0, w / 2 - door, 0.0, F, -T, 0.0, CORE_WALL)
    box(mb, w / 2 + door, w, 0.0, F, -T, 0.0, CORE_WALL)
    box(mb, w / 2 - door, w / 2 + door, 2.1, F, -T, 0.0, CORE_WALL)
    box(mb, 0.0, w, 0.0, F, -d, -d + T, CORE_WALL)
    box(mb, 0.0, T, 0.0, F, -d + T, -T, CORE_WALL)
    box(mb, w - T, w, 0.0, F, -d + T, -T, CORE_WALL)
    if top:
        box(mb, T, w - T, -0.2, 0.0, -d + T, -T, STAIR)
        return mb
    box(mb, T, w - T, -0.2, 0.0, -T - L, -T, STAIR)                 # front landing
    box(mb, T, w - T, F / 2 - 0.2, F / 2, -d + T, -d + T + L, STAIR)  # back landing
    front, back = -T - L, -d + T + L
    steps = max(4, round(F / 2 / 0.18))
    rise, run = F / 2 / steps, (front - back) / steps
    for k in range(steps):
        # Left flight: front to back, 0 -> F/2; right flight: back to front, F/2 -> F.
        box(mb, T, w / 2, k * rise, (k + 1) * rise, front - (k + 1) * run, front - k * run, STAIR, skip={"-y"})
        box(mb, w / 2, w - T, F / 2 + k * rise, F / 2 + (k + 1) * rise, back + k * run, back + (k + 1) * run, STAIR,
            skip={"-y"})
    return mb


def with_interior(result):
    """A kit's interior pieces (todo.md "Buildings: pieces, outlines and hollow
    shells" step 3): the stair core, its size in "pieces"."""
    kit, m = result
    w, d = (7.0, 9.0) if kit.get("blockBays") else (2.6, 5.6)
    kit["pieces"]["core"] = [w, d]
    m["core.stair"] = core_module(w, d, kit["floor"])
    m["core.top"] = core_module(w, d, kit["floor"], top=True)
    return kit, m


# --- floor kits (modular interiors) ------------------------------------------------------
# A floor kit furnishes one floor of a building with the Modular interior option
# (BuildingAssembly interior 3; todo.md "Buildings: pieces, outlines and hollow
# shells" step 5): Assets/Buildings/FloorKits/<Kit>/floorkit.json and its pieces.
# Two pieces build every wall: `partition` (a unit wall, x 0..1 along it, y 0..1 up,
# PARTITION thick centred on z = 0: stretched to any length and height) and `door`
# (a frame DOOR_WIDTH x DOOR_HEIGHT with its leaf open into the room, +z). Props
# stand with their back at z = 0, facing +z, centred on x; "size" is their
# footprint (width along x, depth along z) the assembler fits into rooms.
#
# Layouts: "corridor" (rooms both sides of a corridor in front of the stair core,
# split to about "roomWidth", deeper than "roomDepth" split again with a door
# through; each room a type by weight, its props at anchors: back, front, left,
# right, centre) and "open" (no rooms: items at the core's front, along the front
# wall and in rows, with walkways kept from the entrance to the core).

PARTITION = 0.12
DOOR_WIDTH, DOOR_HEIGHT = 1.0, 2.1
WOOD_LIGHT = (0.62, 0.48, 0.32)
FABRIC_GREY = (0.42, 0.43, 0.45)
FABRIC_BLUE = (0.22, 0.30, 0.44)
FABRIC_RED = (0.48, 0.18, 0.15)
LINEN = (0.88, 0.87, 0.84)
CERAMIC = (0.93, 0.93, 0.91)
STEEL = (0.56, 0.57, 0.59)
SCREEN = (0.05, 0.05, 0.06)
COUNTER_TOP = (0.28, 0.28, 0.30)
LEAF_GREEN = (0.20, 0.38, 0.18)
GOODS = ((0.70, 0.22, 0.18), (0.20, 0.42, 0.62), (0.86, 0.70, 0.22), (0.30, 0.55, 0.30), (0.80, 0.78, 0.74))


def partition_piece():
    mb = wa.MeshBuilder()
    box(mb, 0.0, 1.0, 0.0, 1.0, -PARTITION / 2, PARTITION / 2, PLASTER, skip={"-y", "+y"})
    return mb


def door_piece():
    """A door frame in a partition's thickness and its leaf open 90 degrees into the room (+z)."""
    mb = wa.MeshBuilder()
    t, f = PARTITION / 2 + 0.01, 0.05
    box(mb, 0.0, f, 0.0, DOOR_HEIGHT, -t, t, FRAME_WHITE, skip={"-y"})
    box(mb, DOOR_WIDTH - f, DOOR_WIDTH, 0.0, DOOR_HEIGHT, -t, t, FRAME_WHITE, skip={"-y"})
    box(mb, f, DOOR_WIDTH - f, DOOR_HEIGHT - f, DOOR_HEIGHT, -t, t, FRAME_WHITE)
    box(mb, f + 0.01, f + 0.05, 0.01, DOOR_HEIGHT - f - 0.01, t, t + DOOR_WIDTH - 2 * f - 0.02, WOOD_LIGHT)
    return mb


def chair(mb, x, z, facing, colour=FABRIC_GREY):
    """A chair centred at (x, z), its back away from `facing` (+1: faces +z, -1: faces -z)."""
    box(mb, x - 0.22, x + 0.22, 0.42, 0.48, z - 0.22, z + 0.22, colour)
    for dx in (-0.19, 0.19):
        for dz in (-0.19, 0.19):
            box(mb, x + dx - 0.02, x + dx + 0.02, 0.0, 0.42, z + dz - 0.02, z + dz + 0.02, STEEL, skip={"-y"})
    back = z - 0.2 * facing
    box(mb, x - 0.22, x + 0.22, 0.48, 0.9, min(back, back - 0.04 * facing), max(back, back - 0.04 * facing), colour)


def table(mb, x0, x1, z0, z1, height=0.74, top=WOOD_LIGHT, legs=STEEL):
    box(mb, x0, x1, height - 0.04, height, z0, z1, top)
    for x in (x0 + 0.05, x1 - 0.09):
        for z in (z0 + 0.05, z1 - 0.09):
            box(mb, x, x + 0.04, 0.0, height - 0.04, z, z + 0.04, legs, skip={"-y"})


ELEVATOR_WIDTH, ELEVATOR_HEIGHT = 1.3, 2.35   # an elevator's doors in their frame (1.0 x 2.15 m car door)
CABIN_STEEL = (0.66, 0.67, 0.68)


def elevator_doors(mb, w=ELEVATOR_WIDTH, d=0.1):
    """An elevator's landing doors on the core's front wall (back at z = 0, facing +z): a
    steel frame round two closed sliding leaves, a floor indicator over it and a call button
    beside it. Generated like the door frame (a flat architectural piece, not furniture)."""
    h, f = ELEVATOR_HEIGHT, 0.08
    box(mb, -w / 2, -w / 2 + f, 0.0, h, 0.0, d, STEEL, skip={"-y"})
    box(mb, w / 2 - f, w / 2, 0.0, h, 0.0, d, STEEL, skip={"-y"})
    box(mb, -w / 2, w / 2, h - 0.15, h, 0.0, d, STEEL)
    for x0, x1 in ((-w / 2 + f, -0.005), (0.005, w / 2 - f)):
        box(mb, x0, x1, 0.0, h - 0.15, 0.0, d * 0.5, CABIN_STEEL, skip={"-y"})
    box(mb, -0.2, 0.2, h - 0.13, h - 0.03, d, d + 0.01, SCREEN)               # floor indicator
    box(mb, w / 2 - 0.07, w / 2 - 0.01, 1.0, 1.2, d, d + 0.015, SCREEN)        # call buttons on the jamb


def floor_props():
    """name -> (mesh, (width, depth)): every prop the floor kits use."""
    props = {}

    def prop(name, size):
        def wrap(make):
            mb = wa.MeshBuilder()
            make(mb, *size)
            props[name] = (mb, size)
            return make
        return wrap

    @prop("bed", (1.6, 2.1))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.35, 0.0, d, WOOD_DARK, skip={"-y"})
        box(mb, -w / 2 + 0.04, w / 2 - 0.04, 0.35, 0.55, 0.05, d - 0.04, LINEN)
        box(mb, -w / 2 + 0.03, w / 2 - 0.03, 0.5, 0.6, 0.75, d - 0.02, FABRIC_BLUE)
        box(mb, -w / 2, w / 2, 0.0, 1.0, 0.0, 0.06, WOOD_DARK, skip={"-y"})
        for x in (-0.38, 0.38):
            box(mb, x - 0.3, x + 0.3, 0.55, 0.68, 0.1, 0.5, CERAMIC)

    @prop("nightstand", (0.5, 0.42))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.55, 0.0, d, WOOD_LIGHT, skip={"-y"})

    @prop("wardrobe", (1.2, 0.6))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 2.1, 0.0, d, WOOD_LIGHT, skip={"-y"})
        box(mb, -0.01, 0.01, 0.1, 2.0, d, d + 0.01, WOOD_DARK)

    @prop("sofa", (2.1, 0.9))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.42, 0.0, d, FABRIC_GREY, skip={"-y"})
        box(mb, -w / 2, w / 2, 0.42, 0.85, 0.0, 0.22, FABRIC_GREY)
        for x in (-w / 2, w / 2 - 0.18):
            box(mb, x, x + 0.18, 0.42, 0.62, 0.22, d, FABRIC_GREY)

    @prop("armchair", (0.9, 0.85))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.42, 0.0, d, FABRIC_RED, skip={"-y"})
        box(mb, -w / 2, w / 2, 0.42, 0.88, 0.0, 0.2, FABRIC_RED)
        for x in (-w / 2, w / 2 - 0.15):
            box(mb, x, x + 0.15, 0.42, 0.6, 0.2, d, FABRIC_RED)

    @prop("coffee_table", (1.1, 0.6))
    def _(mb, w, d):
        table(mb, -w / 2, w / 2, 0.0, d, height=0.42, top=WOOD_DARK, legs=WOOD_DARK)

    @prop("tv_stand", (1.6, 0.45))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.5, 0.0, d, WOOD_DARK, skip={"-y"})
        box(mb, -0.6, 0.6, 0.58, 1.28, 0.12, 0.16, SCREEN)
        box(mb, -0.1, 0.1, 0.5, 0.58, 0.1, 0.25, SCREEN)

    @prop("kitchen", (2.4, 0.62))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.86, 0.0, d - 0.02, CERAMIC, skip={"-y"})
        box(mb, -w / 2, w / 2, 0.86, 0.9, 0.0, d, COUNTER_TOP)
        box(mb, -w / 2, w / 2, 1.45, 2.15, 0.0, 0.35, CERAMIC)
        box(mb, -0.75, -0.25, 0.9, 0.91, 0.15, 0.5, STEEL)       # sink
        box(mb, 0.35, 0.95, 0.9, 0.92, 0.08, 0.55, SCREEN)        # hob

    @prop("dining_table", (1.4, 1.9))
    def _(mb, w, d):
        table(mb, -0.7, 0.7, 0.5, 1.4)
        for x in (-0.35, 0.35):
            chair(mb, x, 0.25, 1, WOOD_LIGHT)
            chair(mb, x, 1.65, -1, WOOD_LIGHT)

    @prop("bathtub", (1.7, 0.75))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.55, 0.0, d, CERAMIC, skip={"-y"})
        box(mb, -w / 2 + 0.08, w / 2 - 0.08, 0.55, 0.56, 0.08, d - 0.08, (0.70, 0.78, 0.82))

    @prop("toilet", (0.42, 0.7))
    def _(mb, w, d):
        box(mb, -0.2, 0.2, 0.0, 0.8, 0.0, 0.18, CERAMIC, skip={"-y"})
        box(mb, -0.18, 0.18, 0.0, 0.42, 0.18, d, CERAMIC, skip={"-y"})

    @prop("vanity", (0.7, 0.48))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.85, 0.0, d, WOOD_LIGHT, skip={"-y"})
        box(mb, -0.2, 0.2, 0.85, 0.86, 0.1, 0.38, CERAMIC)
        box(mb, -0.3, 0.3, 1.1, 1.8, 0.0, 0.02, (0.70, 0.76, 0.80))   # mirror

    @prop("desk", (1.4, 1.3))
    def _(mb, w, d):
        table(mb, -w / 2, w / 2, 0.0, 0.7)
        box(mb, -0.3, 0.3, 0.76, 1.16, 0.15, 0.18, SCREEN)
        chair(mb, 0.0, 1.0, -1)

    @prop("bookshelf", (0.9, 0.35))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 2.0, 0.0, 0.03, WOOD_LIGHT, skip={"-y"})
        for x in (-w / 2, w / 2 - 0.03):
            box(mb, x, x + 0.03, 0.0, 2.0, 0.0, d, WOOD_LIGHT, skip={"-y"})
        for k, y in enumerate((0.0, 0.48, 0.96, 1.44, 1.97)):
            box(mb, -w / 2, w / 2, y, y + 0.03, 0.0, d, WOOD_LIGHT)
            if y < 1.9:
                box(mb, -w / 2 + 0.06, w / 2 - 0.2, y + 0.03, y + 0.3, 0.04, d - 0.06, GOODS[k % len(GOODS)])

    @prop("meeting_table", (2.4, 2.5))
    def _(mb, w, d):
        table(mb, -1.2, 1.2, 0.7, 1.8)
        for x in (-0.75, 0.0, 0.75):
            chair(mb, x, 0.4, 1)
            chair(mb, x, 2.1, -1)

    @prop("storage_shelf", (1.8, 0.5))
    def _(mb, w, d):
        for x in (-w / 2, w / 2 - 0.04):
            for z in (0.0, d - 0.04):
                box(mb, x, x + 0.04, 0.0, 2.0, z, z + 0.04, STEEL, skip={"-y"})
        for k, y in enumerate((0.1, 0.7, 1.3, 1.9)):
            box(mb, -w / 2, w / 2, y, y + 0.03, 0.0, d, STEEL)
            box(mb, -0.7 + 0.2 * k, -0.1 + 0.2 * k, y + 0.03, y + 0.4, 0.05, d - 0.05, TANK_WOOD)

    @prop("shop_shelf", (2.0, 0.9))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.12, 0.0, d, STEEL, skip={"-y"})
        box(mb, -w / 2, w / 2, 0.12, 1.6, d / 2 - 0.03, d / 2 + 0.03, STEEL)
        for k, y in enumerate((0.15, 0.6, 1.05)):
            for side in (0.0, d / 2 + 0.03):
                box(mb, -w / 2, w / 2, y, y + 0.03, side, side + d / 2 - 0.03, STEEL)
                for j in range(4):
                    x0 = -w / 2 + 0.06 + j * 0.48
                    box(mb, x0, x0 + 0.38, y + 0.03, y + 0.3, side + 0.05, side + d / 2 - 0.1,
                        GOODS[(k + j) % len(GOODS)])

    @prop("counter", (2.0, 0.7))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 1.0, 0.0, d, WOOD_DARK, skip={"-y"})
        box(mb, -w / 2 - 0.02, w / 2 + 0.02, 1.0, 1.04, -0.02, d + 0.02, COUNTER_TOP)
        box(mb, 0.4, 0.75, 1.04, 1.2, 0.15, 0.45, SCREEN)          # register

    @prop("display_table", (1.4, 0.9))
    def _(mb, w, d):
        table(mb, -w / 2, w / 2, 0.0, d, height=0.8, top=WOOD_LIGHT, legs=WOOD_DARK)
        for j in range(3):
            x0 = -0.55 + j * 0.4
            box(mb, x0, x0 + 0.3, 0.8, 0.95, 0.25, 0.65, GOODS[j])

    @prop("reception", (2.6, 0.9))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 1.1, 0.6, d, STONE, skip={"-y"})
        box(mb, -w / 2, w / 2, 0.0, 0.75, 0.0, 0.6, WOOD_DARK, skip={"-y"})
        box(mb, -w / 2 - 0.02, w / 2 + 0.02, 1.1, 1.14, 0.55, d + 0.02, COUNTER_TOP)
        box(mb, -0.6, -0.1, 0.75, 1.1, 0.1, 0.14, SCREEN)

    @prop("bench", (1.8, 0.5))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.38, 0.45, 0.0, d, WOOD_LIGHT)
        for x in (-w / 2 + 0.1, w / 2 - 0.16):
            box(mb, x, x + 0.06, 0.0, 0.38, 0.05, d - 0.05, IRON_DARK, skip={"-y"})

    @prop("planter", (0.8, 0.8))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.0, 0.6, 0.0, d, CONCRETE, skip={"-y"})
        prism(mb, 0.0, d / 2, 0.34, 0.6, 1.7, 8, LEAF_GREEN)

    @prop("cubicle", (1.7, 1.7))
    def _(mb, w, d):
        # A workstation: a desk against its back panel, a low panel on the left and a short
        # one on the right (the way in), the chair at the desk facing the panel.
        panel = 1.2
        box(mb, -w / 2, w / 2, 0.0, panel, 0.0, 0.05, FABRIC_GREY, skip={"-y"})
        box(mb, -w / 2, -w / 2 + 0.05, 0.0, panel, 0.05, d - 0.05, FABRIC_GREY, skip={"-y"})
        box(mb, w / 2 - 0.05, w / 2, 0.0, panel, 0.05, 0.8, FABRIC_GREY, skip={"-y"})
        box(mb, -w / 2 + 0.05, w / 2 - 0.05, 0.7, 0.74, 0.05, 0.75, WOOD_LIGHT)
        box(mb, -w / 2 + 0.05, -w / 2 + 0.75, 0.7, 0.74, 0.75, 1.3, WOOD_LIGHT)
        box(mb, -w / 2 + 0.08, -w / 2 + 0.5, 0.0, 0.7, 0.1, 0.6, STEEL, skip={"-y"})   # drawers
        box(mb, -0.3, 0.3, 0.76, 1.14, 0.2, 0.23, SCREEN)
        chair(mb, 0.1, 1.15, -1)

    @prop("elevator_doors", (ELEVATOR_WIDTH, 0.12))
    def _(mb, w, d):
        elevator_doors(mb, ELEVATOR_WIDTH, d)

    @prop("toilet_stall", (1.0, 1.6))
    def _(mb, w, d):
        # A stall: side panels on legs, the toilet against the back, the door standing open.
        for x in (-w / 2, w / 2 - 0.03):
            box(mb, x, x + 0.03, 0.15, 2.0, 0.0, d, FRAME_WHITE)
        box(mb, -0.2, 0.2, 0.0, 0.8, 0.0, 0.18, CERAMIC, skip={"-y"})
        box(mb, -0.18, 0.18, 0.0, 0.42, 0.18, 0.7, CERAMIC, skip={"-y"})
        box(mb, -w / 2 + 0.03, -w / 2 + 0.06, 0.15, 2.0, d - 0.65, d, FRAME_WHITE)   # door, open inward

    @prop("restroom_sinks", (1.8, 0.55))
    def _(mb, w, d):
        box(mb, -w / 2, w / 2, 0.78, 0.84, 0.0, d, COUNTER_TOP)
        box(mb, -w / 2, w / 2, 0.0, 0.78, 0.0, 0.08, COUNTER_TOP, skip={"-y"})
        for x in (-0.45, 0.45):
            box(mb, x - 0.2, x + 0.2, 0.84, 0.85, 0.12, 0.42, CERAMIC)
        box(mb, -w / 2, w / 2, 1.1, 1.9, 0.0, 0.02, (0.70, 0.76, 0.80))   # mirror

    @prop("desk_pair", (1.6, 2.6))
    def _(mb, w, d):
        table(mb, -w / 2, w / 2, 0.6, 2.0)
        box(mb, -w / 2, w / 2, 0.74, 1.1, 1.28, 1.32, FABRIC_GREY)   # screen between the desks
        for z, facing in ((0.3, 1), (2.3, -1)):
            chair(mb, 0.0, z, facing)
            box(mb, -0.25, 0.25, 0.74, 1.08, 1.0 if facing > 0 else 1.57, 1.03 if facing > 0 else 1.6, SCREEN)

    return props


# The floor kits. Room props: (prop, anchor, along): along the anchor's wall as a share (0..1).
FLOOR_KITS = {
    "Apartments": {
        "name": "Apartments", "use": "residential", "layout": "corridor",
        "corridor": 1.5, "roomWidth": 3.8, "roomDepth": 6.5, "minDepth": 2.4,
        "rooms": [
            {"name": "Bedroom", "weight": 3, "minWidth": 2.2, "minDepth": 2.6,
             "props": [("bed", "back", 0.5), ("nightstand", "back", 0.12), ("wardrobe", "left", 0.4)]},
            {"name": "Living room", "weight": 2, "minWidth": 2.6, "minDepth": 2.8,
             "props": [("sofa", "back", 0.5), ("coffee_table", "centre", 0.5), ("tv_stand", "front", 0.7),
                       ("armchair", "right", 0.5), ("bookshelf", "left", 0.7)]},
            {"name": "Kitchen", "weight": 2, "minWidth": 2.0, "minDepth": 2.4,
             "props": [("kitchen", "back", 0.5), ("dining_table", "centre", 0.5)]},
            {"name": "Bathroom", "weight": 1, "minWidth": 1.6, "minDepth": 2.0,
             "props": [("bathtub", "back", 0.5), ("toilet", "left", 0.35), ("vanity", "right", 0.35)]},
        ],
        # Elevators beside the stair door where the core is a tower's (a walk-up's is too narrow).
        "items": [("elevator_doors", "coreWall", (1.3, 0.0)), ("elevator_doors", "coreWall", (2.7, 0.0))],
    },
    "Offices": {
        "name": "Offices", "use": "office", "layout": "corridor",
        "corridor": 1.8, "roomWidth": 4.2, "roomDepth": 7.0, "minDepth": 2.6,
        "rooms": [
            {"name": "Office", "weight": 4, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("desk", "back", 0.5), ("bookshelf", "left", 0.5), ("storage_shelf", "front", 0.75),
                       ("planter", "right", 0.85)]},
            {"name": "Meeting room", "weight": 2, "minWidth": 3.2, "minDepth": 3.6,
             "props": [("meeting_table", "centre", 0.5), ("tv_stand", "back", 0.5)]},
            {"name": "Storage", "weight": 1, "minWidth": 2.0, "minDepth": 2.4,
             "props": [("storage_shelf", "back", 0.5), ("storage_shelf", "left", 0.5),
                       ("storage_shelf", "right", 0.5)]},
        ],
        "items": [("elevator_doors", "coreWall", (1.3, 0.0)), ("elevator_doors", "coreWall", (2.7, 0.0))],
    },
    "OpenOffice": {
        "name": "Open office", "use": "office", "layout": "open",
        "items": [("reception", "core", (4.2, 2.6)), ("planter", "front", (6.0, 0.0)),
                  ("desk_pair", "rows", (2.6, 3.6)),
                  ("elevator_doors", "coreWall", (1.3, 0.0)), ("elevator_doors", "coreWall", (2.7, 0.0))],
    },
    # A high-rise office floor (the tower kits' upper floors): the floor behind the core's front
    # line is rooms (meeting rooms, restrooms, offices, a pantry, a copy room) opening onto the
    # open floor in front, which is rows of desks and cubicles behind a strip of planters along
    # the windows; elevators either side of the stair door.
    "OfficeTower": {
        "name": "Office tower floor", "use": "office", "layout": "open",
        "corridor": 1.8, "roomWidth": 4.2, "roomDepth": 7.0, "minDepth": 2.6,
        "rooms": [
            {"name": "Meeting room", "weight": 3, "minWidth": 3.2, "minDepth": 3.6,
             "props": [("meeting_table", "centre", 0.5), ("tv_stand", "back", 0.5), ("planter", "front", 0.95)]},
            {"name": "Restrooms", "weight": 3, "minWidth": 3.2, "minDepth": 3.0,
             "props": [("toilet_stall", "back", 0.1), ("toilet_stall", "back", 0.5), ("toilet_stall", "back", 0.9),
                       ("restroom_sinks", "front", 0.8)]},
            {"name": "Office", "weight": 2, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("desk", "back", 0.5), ("bookshelf", "left", 0.5), ("planter", "right", 0.85)]},
            {"name": "Pantry", "weight": 1, "minWidth": 2.6, "minDepth": 2.6,
             "props": [("kitchen", "back", 0.5), ("dining_table", "centre", 0.5)]},
            {"name": "Copy room", "weight": 1, "minWidth": 2.0, "minDepth": 2.4,
             "props": [("storage_shelf", "back", 0.5), ("storage_shelf", "left", 0.5)]},
        ],
        "items": [("planter", "front", (7.0, 0.0)), ("desk_pair", "rows", (2.8, 7.2)),
                  ("cubicle", "rows", (1.8, 3.6)),
                  ("elevator_doors", "coreWall", (1.3, 0.0)), ("elevator_doors", "coreWall", (2.7, 0.0))],
    },
    # A tower's ground floor: the security desk before the core, elevators either side of the
    # stair door, benches along the glass, sofas and planters on the floor.
    "TowerLobby": {
        "name": "Tower lobby", "use": "lobby", "layout": "open",
        "items": [("reception", "core", (4.0, 3.0)),
                  ("elevator_doors", "coreWall", (1.3, 0.0)), ("elevator_doors", "coreWall", (2.7, 0.0)),
                  ("bench", "front", (5.0, 0.0)), ("sofa", "rows", (8.0, 6.0)), ("planter", "rows", (6.0, 6.0))],
    },
    "Shop": {
        "name": "Shop", "use": "retail", "layout": "open",
        "items": [("counter", "core", (-3.4, 1.8)), ("display_table", "front", (3.2, 0.0)),
                  ("shop_shelf", "rows", (2.6, 2.4))],
    },
    "Lobby": {
        "name": "Lobby", "use": "lobby", "layout": "open",
        "items": [("reception", "core", (4.0, 3.0)), ("bench", "front", (4.5, 0.0)),
                  ("planter", "rows", (9.0, 8.0)),
                  ("elevator_doors", "coreWall", (1.3, 0.0)), ("elevator_doors", "coreWall", (2.7, 0.0))],
    },
}

# Land use of each facade kit: the floor kits of its ground floor and the floors above.
FLOOR_KIT_USE = {
    "BrickTenement": ("Shop", "Apartments"),
    "Brownstone": ("Apartments", "Apartments"),
    "CastIronLoft": ("Shop", "OpenOffice"),
    "GlassTowerModernist": ("TowerLobby", "OfficeTower"),
    "GlassTowerContemporary": ("TowerLobby", "OfficeTower"),
    "GlassResidential": ("Lobby", "Apartments"),
    "ConcreteGridTower": ("Lobby", "Apartments"),
    "PrecastFinTower": ("TowerLobby", "OfficeTower"),
    "SteelDiagridTower": ("TowerLobby", "OfficeTower"),
    "ConcreteFrameMidrise": ("Lobby", "OpenOffice"),
    "ArtDecoTower": ("TowerLobby", "OfficeTower"),
}
# The tower kits' versions of an office building's floor kits (city_assembly.floor_kit_settings).
TOWER_FLOOR_KITS = {"Offices": "OfficeTower", "Lobby": "TowerLobby"}
# Every kit building's interior unless it sets its own (kit.json "interior",
# BuildingAssembly.interior -1): Modular, furnished from the floor kits above.
DEFAULT_INTERIOR = 3


def floor_kit_path(folder):
    return f"Assets/Buildings/FloorKits/{folder}/floorkit.json"


def write_floor_kits():
    """Writes FloorKits/<Kit>/floorkit.json and its pieces (shared props under FloorKits/Props)."""
    root = BUILDINGS / "FloorKits"
    shared = {}
    for name, (mb, size) in floor_props().items():
        path = root / "Props" / f"{name}.mesh"
        mask_textured(mb, ()).write_native(path)   # plain colours on any kit's material
        shared[name] = {"mesh": asset(path), "size": [size[0], size[1]]}
    pieces = {}
    for name, mb in (("partition", partition_piece()), ("door", door_piece())):
        path = root / "Pieces" / f"{name}.mesh"
        mask_textured(mb, ()).write_native(path)
        pieces[name] = asset(path)
    written = {}
    for folder, spec in FLOOR_KITS.items():
        kit = {key: value for key, value in spec.items() if key not in ("rooms", "items")}
        kit.update({"partition": PARTITION, "door": [DOOR_WIDTH, DOOR_HEIGHT], "modules": pieces})
        used = set()
        if "rooms" in spec:
            kit["rooms"] = []
            for room in spec["rooms"]:
                entry = {key: value for key, value in room.items() if key != "props"}
                entry["props"] = [{"prop": prop, "at": at, "along": along} for prop, at, along in room["props"]]
                used.update(prop for prop, _, _ in room["props"])
                kit["rooms"].append(entry)
        if "items" in spec:
            # "core": an offset from the core's door (along the front, out toward it); "coreWall": a
            # pair on the core's front wall, offset either side of its door; "front" and "rows":
            # the spacing along the front and between rows.
            kit["items"] = [{"prop": prop, "at": at, ("offset" if at in ("core", "coreWall") else "spacing"): list(spacing)}
                            for prop, at, spacing in spec["items"]]
            used.update(prop for prop, _, _ in spec["items"])
        kit["props"] = {name: shared[name] for name in sorted(used)}
        out = root / folder / "floorkit.json"
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
        written[folder] = kit
    return written


KITS = {"BrickTenement": tenement, "Brownstone": brownstone, "CastIronLoft": cast_iron_loft,
        "GlassTowerModernist": glass_tower_modernist, "GlassTowerContemporary": glass_tower_contemporary,
        "GlassResidential": glass_residential, "ConcreteGridTower": concrete_grid_tower,
        "PrecastFinTower": precast_fin_tower, "SteelDiagridTower": steel_diagrid_tower,
        "ConcreteFrameMidrise": concrete_frame_midrise, "ArtDecoTower": art_deco_tower}


def asset(path):
    return wa.asset_path(path)


OPTION_NAMES = {"floor.window": "Green sash", "ground.shop": "Green sign", "crown.cornice": "Original",
                "crown.screen": "Louvered screen"}
SLOT_NAMES = {"floor.window": "Windows", "ground.shop": "Shopfronts", "crown.cornice": "Cornice",
              "ground.window": "Ground windows", "ground.entrance": "Entrance", "crown.screen": "Crown"}


# Textured wall bodies (building_materials.py: CC0 sets in world space, as
# detail over the vertex colour): the kit's texture set and the colours of the
# faces that show it. Other faces (trims, frames, ironwork) keep their plain
# colour (vertex alpha 0). Kits not listed use the plain MATERIAL.
KIT_SURFACES = {
    "BrickTenement": ("Bricks005", (BRICK_RED,)),
    "CastIronLoft": ("Bricks005", (BRICK_BROWN,)),
    "Brownstone": ("Bricks113A", (BROWNSTONE, BROWNSTONE_DARK)),
    "GlassResidential": ("Concrete048", (CONCRETE,)),
    "ConcreteGridTower": ("Concrete048", (CONCRETE,)),
    "PrecastFinTower": ("Concrete048", (PRECAST,)),
    "ConcreteFrameMidrise": ("Concrete048", (PRECAST_LIGHT,)),
    "ArtDecoTower": ("Concrete048", (LIMESTONE,)),
}


def named_colours():
    return {name: value for name, value in globals().items()
            if name.isupper() and isinstance(value, tuple) and len(value) == 3
            and all(isinstance(v, float) for v in value)}


def mask_textured(mb, textured):
    """Vertex alpha 1 on faces whose colour is nearest one of `textured` (variants
    shift a tone a little), 0 elsewhere (Material::vertexAlphaMasksTextures)."""
    names = named_colours()
    keys = np.array(list(names.values()))
    wanted = {i for i, value in enumerate(names.values()) if value in textured}
    colours = []
    for colour in mb.c:
        rgb = np.array(colour[:3])
        nearest = int(np.argmin(np.linalg.norm(keys - rgb, axis=1)))
        on = nearest in wanted and np.linalg.norm(keys[nearest] - rgb) < 0.08
        colours.append((colour[0], colour[1], colour[2], 1.0 if on else 0.0))
    mb.c = colours
    return mb


def write_kits():
    wa.write_material(MATERIAL, baseColor=[1.0, 1.0, 1.0], metallic=0, roughness=0.85,
                      useVertexColors=True, doubleSided=False)
    kit_materials = {}
    for folder, (texture, _) in KIT_SURFACES.items():
        path = MATERIAL.parent / f"kit_{folder}.material"
        wa.write_material(path, baseColor=[1.0, 1.0, 1.0], useVertexColors=True, doubleSided=False,
                          **building_materials.material_fields(texture, detail=True))
        kit_materials[folder] = wa.engine_path(path)
    for old in ("kit_vertex_warm", "kit_vertex_faded", "kit_vertex_dark"):   # the dropped colour tints
        (MATERIAL.parent / f"{old}.material").unlink(missing_ok=True)
    glass_materials, clear_materials = {}, {}
    for name, (tint, metallic) in GLASS_MATERIALS.items():
        for k, (interior, fields) in enumerate(INTERIORS.items()):
            path = MATERIAL.parent / (f"glass_{name}.material" if k == 0 else f"glass_{name}_{interior}.material")
            wa.write_material(path, baseColor=list(tint), metallic=metallic, roughness=0.04, useVertexColors=True,
                              doubleSided=False, reflectionStrength=1.0, shader=INTERIOR_SHADER,
                              interiorEnabled=True, **fields)
            if k == 0:
                glass_materials[name] = wa.engine_path(path)
        # Clear glass for buildings with an interior (the real floors show through).
        # It casts a full shadow (the shadow pass draws it solid): without it the
        # sun crossed the empty interiors through windows on both sides and lit
        # dots and dashed rows inside the buildings' shadows (city, 2026-12-02).
        # Glass with Fresnel (CLEAR_GLASS): mirror along the facade, the room straight on.
        clear_tint, clear_metallic, opacity = CLEAR_GLASS[name]
        path = MATERIAL.parent / f"glass_{name}_clear.material"
        glass_fields = {"glassFresnel": True} if name != "window" else {}
        wa.write_material(path, baseColor=list(clear_tint), baseColorAlpha=opacity,
                          metallic=clear_metallic, roughness=0.04, useVertexColors=False, doubleSided=True,
                          reflectionStrength=1.0, alphaMode="Blend", castsShadows=True, **glass_fields)
        clear_materials[name] = wa.engine_path(path)
    # Props shared by the kits (roof slab and roof props, scaffolding, lamps, antenna):
    # each kit.json lists them, so the engine's assembler (BuildingAssembly) finds them.
    props = {}
    # Masked as the kits' modules (Material::vertexAlphaMasksTextures): only the kits' textured
    # surfaces (a bulkhead's brick) take the kit's texture. Unmasked, every prop took it (a
    # scaffold's green debris net showed as green brick, 2026-12-03).
    textured_surfaces = tuple({colour for _, colours in KIT_SURFACES.values() for colour in colours})
    for name, mb in roof_props().items():
        folder = "Street" if name in ("scaffold_bay", "wall_lamp", "awning", "sign_board") else "Roof"
        path = BUILDINGS / "Props" / folder / f"{name}.mesh"
        mask_textured(mb, textured_surfaces).write_native(path)
        props[name] = asset(path)
    write_floor_kits()
    global DETAIL_MIN
    written = {}
    for folder, make in KITS.items():
        kit, modules = with_interior(make())
        ground_kit, upper_kit = FLOOR_KIT_USE[folder]
        kit["floorKits"] = {"ground": floor_kit_path(ground_kit), "upper": floor_kit_path(upper_kit)}
        kit["interior"] = DEFAULT_INTERIOR
        # Distance levels: the same modules without the trims under each threshold.
        levels = []
        for threshold in LOD_THRESHOLDS:
            DETAIL_MIN = threshold
            try:
                levels.append(with_interior(make())[1])
            finally:
                DETAIL_MIN = 0.0
        glass_parts = {}
        textured = KIT_SURFACES.get(folder, (None, ()))[1]
        out = BUILDINGS / "Kits" / folder
        for old in (out / "Modules").glob("*.mesh") if (out / "Modules").exists() else []:
            old.unlink()
        files, options, lods = {}, {}, {}
        for key, mb in modules.items():
            role, _, variant = key.partition("#")
            stem = role.replace(".", "_") + ("__" + variant.lower().replace(" ", "_") if variant else "")
            path = out / "Modules" / f"{stem}.mesh"
            if not isinstance(mb, tuple) and hasattr(mb, "glass"):
                mb = (mb, mb.glass)
            if isinstance(mb, tuple):   # (frame, glass): the glass beside it, on the glass material
                mb, glass = mb
                rooms_uv(glass, kit["bay"] * kit.get("roomBays", 1),
                         kit["ground"] if role.startswith("ground") else kit["floor"])
                glass_path = out / "Modules" / f"{stem}_glass.mesh"
                glass.write_native(glass_path)
                glass_parts[asset(path)] = asset(glass_path)
            mask_textured(mb, textured).write_native(path)
            # Its levels: written when they differ from the one before (else reused).
            chain, previous = [], mb
            for level, level_modules in enumerate(levels, 1):
                lod = level_modules[key]
                lod = lod[0] if isinstance(lod, tuple) else lod
                if not lod.p:
                    chain.append("")   # nothing left at this distance: the part is hidden
                    previous = lod
                elif len(lod.p) != len(previous.p):
                    lod_path = out / "Modules" / f"{stem}_lod{level}.mesh"
                    mask_textured(lod, textured).write_native(lod_path)
                    chain.append(asset(lod_path))
                    previous = lod
                elif chain:
                    chain.append(chain[-1])
                else:
                    chain.append(asset(path))
            if any(entry != asset(path) for entry in chain):
                lods[asset(path)] = chain
            if not variant:
                files[role] = asset(path)
            options.setdefault(role, []).append({"name": variant or OPTION_NAMES.get(role, "Original"),
                                                 "asset": asset(path)})
        # The base module first in each role's options.
        for role, entries in options.items():
            entries.sort(key=lambda entry: entry["asset"] != files[role])
        kit["modules"] = files
        kit["options"] = {role: entries for role, entries in options.items() if len(entries) > 1}
        kit["material"] = kit_materials.get(folder, wa.engine_path(MATERIAL))
        kit["lods"] = lods
        kit["lodDistances"] = list(LOD_DISTANCES)
        kit["props"] = props
        kit["overlayChoices"] = overlay_choices(kit, props)
        kit["slots"] = {role: SLOT_NAMES.get(role, role) for role in kit["options"]}
        if glass_parts:
            kit["glassParts"] = glass_parts
            kit["glassMaterial"] = glass_materials[kit.get("glass", "window")]
            kit["clearGlassMaterial"] = clear_materials[kit.get("glass", "window")]
        (out / "kit.json").write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
        written[folder] = kit
    return written, props


# --- assembly ------------------------------------------------------------------------

def overlay_choices(kit, props):
    """What the building tool can lay over a bay (BuildingAssembly bay overlays): name ->
    mesh, the size it is authored at (a bay's width and height scale it; 0 keeps that
    axis), where it hangs (from the bay's bottom or top) and an offset (x as a share of
    the bay's width, y in metres)."""
    choices = {}
    for role in kit.get("overlays", {}):
        name = role.split(".", 1)[1].replace("_", " ").capitalize()
        choices[name] = {"mesh": kit["modules"][role], "size": [kit["bay"], 0.0], "anchor": "bottom",
                         "offset": [0.0, 0.0]}
    if not kit.get("blockBays"):
        choices["Awning"] = {"mesh": props["awning"], "size": [1.0, 0.0], "anchor": "top", "offset": [0.0, -0.2]}
        choices["Sign board"] = {"mesh": props["sign_board"], "size": [1.0, 0.0], "anchor": "top",
                                 "offset": [0.0, -0.05]}
        choices["Scaffolding"] = {"mesh": props["scaffold_bay"], "size": [2.0, 3.0], "anchor": "bottom",
                                  "offset": [0.0, 0.0]}
    choices["Wall lamp"] = {"mesh": props["wall_lamp"], "size": [0.0, 0.0], "anchor": "top", "offset": [0.5, -0.9]}
    return choices


def assemble(kit, props, width, depth, floors, seed, ground=None):
    """Module placements for a rectangular building: (mesh, (x, y, z), yaw, (sx, sy, sz)) in
    the building's frame (x along the front from its left end, y up, z out of the front;
    the building runs back to z = -depth). floors counts the ground floor (a row
    house's base, garden level and parlour, is one). ground: role for the non-entrance
    ground bays (default: the kit's)."""
    rng = random.Random(seed)
    W, G, F, C = kit["bay"], kit["ground"], kit["floor"], kit["crown"]
    mods = kit["modules"]
    bays = max(1, round(width / W))
    sx = width / (bays * W)
    entrance = {"centre": bays // 2, "left": 0, "right": bays - 1}[kit["entrance"]]
    ground = ground or kit["groundDefault"]
    out = []
    # Front.
    for b in range(bays):
        x = b * W * sx
        role = "ground.entrance" if b == entrance else ground
        out.append((mods[role], (x, 0.0, 0.0), 0.0, (sx, 1.0, 1.0)))
        for f in range(1, floors):
            out.append((mods["floor.window"], (x, G + (f - 1) * F, 0.0), 0.0, (sx, 1.0, 1.0)))
        out.append((mods["crown.cornice"], (x, G + (floors - 1) * F, 0.0), 0.0, (sx, 1.0, 1.0)))
    top = G + (floors - 1) * F
    # Fire escapes, on every floor above the ground: on a share of buildings (overlayRules
    # "chance"), most on the back wall at a column by seed, the rest ("front") on the front
    # clear of the entrance. The engine's assembler (BuildingAssembler.cpp) follows the same rule.
    for role, span in kit.get("overlays", {}).items():
        rule = {**OVERLAY_RULE, **kit.get("overlayRules", {}).get(role, {})}
        pick = random.Random(f"{seed}/{role}")
        on, front, column = pick.random() < rule["chance"], pick.random() < rule["front"], pick.random()
        if not on or bays < span + (1 if front else 0):
            continue
        for f in range(1, floors):
            y = G + (f - 1) * F
            if front:
                start = 0 if entrance >= span else bays - span
                out.append((mods[role], (start * W * sx, y, 0.0), 0.0, (sx, 1.0, 1.0)))
            else:     # the back's bays run from the right end (seen from behind: its left)
                start = min(bays - span, int(column * (bays - span + 1)))
                out.append((mods[role], (width - start * W * sx, y, -depth), math.pi, (sx, 1.0, 1.0)))
    # Sides (party walls, blind) and back (windows), each one module stretched or repeated.
    blind, win = mods["floor.blind"], mods["floor.window"]
    height = top + C * 0.6
    side_scale = (depth / W, height / F, 1.0)
    out.append((blind, (0.0, 0.0, -depth), -math.pi / 2, side_scale))          # left side, facing -x
    out.append((blind, (width, 0.0, 0.0), math.pi / 2, side_scale))           # right side, facing +x
    for b in range(bays):
        for f in range(floors):
            y = 0.0 if f == 0 else G + (f - 1) * F
            sy = G / F if f == 0 else 1.0
            out.append((win, (width - b * W * sx, y, -depth), math.pi, (sx, sy, 1.0)))
    # Roof: slab, props by seed.
    out.append((props["roof_slab"], (0.0, height - 0.3, 0.0), 0.0, (width, 0.3, depth)))
    for i, name in enumerate(kit.get("roof", [])):
        if rng.random() < (0.85 if name == "water_tank" else 1.0):
            px = width * (0.3 + 0.4 * rng.random())
            pz = -depth * (0.25 + 0.5 * (i + rng.random()) / max(1, len(kit["roof"])))
            out.append((props[name], (px, height, pz), rng.choice((0.0, math.pi / 2)), (1.0, 1.0, 1.0)))
    return out


# --- prefabs --------------------------------------------------------------------------

def _vec(values):
    return " ".join(f"{v:.9g}" for v in values)


def _transform(parent, position=(0, 0, 0), rotation=(0, 0, 0), scale=(1, 1, 1)):
    t = ET.SubElement(parent, "transform")
    for tag, value in (("position", position), ("rotation", rotation), ("scale", scale)):
        ET.SubElement(t, f"Transform.{tag}", _arrayEncoding="spaceSeparatedNumbers").text = _vec(value)


def extras(kit, props, width, floors):
    """Custom objects a building may carry, by layer: scaffolding over its front (every
    bay, every floor), wall lamps beside its entrance."""
    W, G, F = kit["bay"], kit["ground"], kit["floor"]
    bays = max(1, round(width / W))
    sx = width / (bays * W)
    scaffold = []
    for b in range(bays):
        for f in range(floors):
            y = 0.0 if f == 0 else G + (f - 1) * F
            h = G if f == 0 else F
            scaffold.append((props["scaffold_bay"], (b * W * sx, y, 0.0), 0.0, (W * sx / 2.0, h / 3.0, 1.0)))
    entrance = {"centre": bays // 2, "left": 0, "right": bays - 1}[kit["entrance"]]
    raise_ = kit.get("firstFloorRaise", 0.0)
    lamps = [(props["wall_lamp"], ((entrance + k) * W * sx + (0.12 if k == 0 else -0.12), raise_ + 2.7, 0.0), 0.0,
              (1.0, 1.0, 1.0)) for k in (0, 1)]
    return {"None": [], "Scaffolding": scaffold, "Wall lamps": lamps}


def tower_blocks(width, depth, floors, podium_floors=0, setback=0.0):
    """A tower's blocks (x, z, width, depth, first floor, last floor): the whole
    footprint, or a podium and the tower set back on every side above it."""
    if podium_floors and setback > 0 and podium_floors < floors:
        return [(0.0, 0.0, width, depth, 0, podium_floors),
                (setback, -setback, width - 2 * setback, depth - 2 * setback, podium_floors, floors)]
    return [(0.0, 0.0, width, depth, 0, floors)]


def assemble_tower(kit, props, width, depth, floors, podium_floors=0, setback=0.0):
    """Placements for a glass tower (all four sides curtain wall): a block of `floors`
    floors on the whole footprint, or a podium of podium_floors floors and the tower
    set back by `setback` on every side above it. Floor 0 is the lobby."""
    W, G, F, C = kit["bay"], kit["ground"], kit["floor"], kit["crown"]
    mods = kit["modules"]
    span = W * kit["blockBays"]

    def level(f):
        return 0.0 if f == 0 else G + (f - 1) * F

    blocks = tower_blocks(width, depth, floors, podium_floors, setback)
    out = []
    for index, (bx, bz, bw, bd, f0, f1) in enumerate(blocks):
        top = index == len(blocks) - 1
        faces = [((bx, bz), 0.0, bw, True), ((bx + bw, bz), math.pi / 2, bd, False),
                 ((bx + bw, bz - bd), math.pi, bw, False), ((bx, bz - bd), -math.pi / 2, bd, False)]
        for (ox, oz), yaw, length, front in faces:
            columns = max(1, round(length / span))
            sx = length / (columns * span)
            c, s_ = math.cos(yaw), math.sin(yaw)
            for col in range(columns):
                along = col * span * sx
                x, z = ox + along * c, oz - along * s_

                def put(role, y, sy=1.0):
                    out.append((mods[role], (x, y, z), yaw, (sx, sy, 1.0)))
                f = f0
                if f == 0:
                    put("ground.entrance" if front and col == columns // 2 else "ground.lobby", 0.0)
                    f = 1
                while f < f1:
                    if f1 - f >= 4:
                        put("floor.block4", level(f)); f += 4
                    else:
                        put("floor.block1", level(f)); f += 1
                put("crown.screen" if top else "crown.parapet", level(f1))
        # Corner columns, to the block's top (and its crown).
        height = level(f1) - level(f0) + (C if top else 1.1)
        for cx, cz in ((bx, bz), (bx + bw, bz), (bx + bw, bz - bd), (bx, bz - bd)):
            out.append((mods["corner"], (cx, level(f0), cz), 0.0, (1.0, height, 1.0)))
        out.append((props["roof_slab"], (bx, level(f1) - 0.3, bz), 0.0, (bw, 0.3, bd)))
        if top:
            out.append((props["rooftop_plant"], (bx + bw / 2, level(f1), bz - bd / 2), 0.0, (1.0, 1.0, 1.0)))
    return out


def tower_extras(kit, props, width, depth, floors, podium_floors=0, setback=0.0):
    """A tower's extras: an antenna mast on its roof, or none."""
    G, F = kit["ground"], kit["floor"]
    top = G + (floors - 1) * F
    inset = setback if podium_floors and setback > 0 else 0.0
    return {"None": [], "Antenna": [(props["antenna"], (inset + (width - 2 * inset) * 0.3, top,
                                                        -inset - (depth - 2 * inset) * 0.3), 0.0, (1.0, 1.0, 1.0))]}


def mesh_element(comps, mesh, lods=None, distances=LOD_DISTANCES):
    """A Mesh component for a module file, with its distance levels (Mesh.lodMeshes)."""
    attributes = {"Mesh.file": mesh, "Mesh.useLightProbes": "false"}
    if lods:
        attributes |= {"Mesh.gpuLodSelection": "true", "Mesh.gpuLod1Distance": f"{distances[0]:g}",
                       "Mesh.gpuLod2Distance": f"{distances[1]:g}"}
    element = ET.SubElement(comps, f"{{{NS}}}Mesh", attributes)
    if lods:
        items = ET.SubElement(element, "Mesh.lodMeshes")
        for path in lods:
            ET.SubElement(items, "item").text = path
    return element


def _module_item(parent, name, mesh, material, position=(0, 0, 0), yaw=0.0, scale=(1, 1, 1), lods=None):
    item = ET.SubElement(parent, "item", name=name, enabled="true")
    _transform(item, position, (0, yaw, 0), scale)
    comps = ET.SubElement(item, "components")
    mesh_element(comps, mesh, lods)
    ET.SubElement(comps, f"{{{NS}}}Material", {"Material.materialAsset": material})
    ET.SubElement(item, "children")
    return item


def _group(parent, name):
    item = ET.SubElement(parent, "item", name=name, enabled="true")
    _transform(item)
    ET.SubElement(item, "components")
    return ET.SubElement(item, "children")


# Shadow proxies (Material::shadowCasterOnly; the engine's BuildingAssembly and
# city_kit_test.py build the same): solid boxes inside the building, drawn into
# the shadow maps only. The kit buildings are hollow shells of separate pieces,
# so the sun crossed them through the seams of both facades and lit a lattice of
# dots in their shadows (road test's kit row, 2026-12-02).
SHADOW_PROXY = ASSETS / "Buildings/ShadowProxy"
PROXY_MARGIN = 0.05   # m behind the walls' inside face (kit "pieces" "wall")
PROXY_TOP_GAP = 0.2   # m under the top floor line


def proxy_boxes(kit, blocks, floors):
    """Boxes (centre of the base, size) in the building frame for blocks
    (x, z, width, depth, first floor, last floor): each inset behind the walls,
    from its base to under its top floor line; a tower's top block through its
    crown screen (the sun crossed the open roof through the slats)."""
    G, F = kit["ground"], kit["floor"]
    inset = kit.get("pieces", {}).get("wall", WALL) + PROXY_MARGIN
    level = lambda f: 0.0 if f == 0 else G + (f - 1) * F
    boxes = []
    for index, (x, z, width, depth, first, last) in enumerate(blocks):
        top = level(last) + (kit["crown"] if kit.get("blockBays", 0) and index + 1 == len(blocks) else 0.0)
        y0 = 0.0 if first == 0 else level(first) - PROXY_TOP_GAP
        w, d, h = width - 2 * inset, depth - 2 * inset, top - PROXY_TOP_GAP - y0
        if w > 0.5 and d > 0.5 and h > 0.5:
            boxes.append(((x + width / 2, y0, z - depth / 2), (w, h, d)))
    return boxes


def _shadow_proxy_group(children, boxes):
    group = _group(children, "Shadow proxy")
    mesh = wa.asset_path(SHADOW_PROXY / "unit_box.mesh")
    material = wa.engine_path(SHADOW_PROXY / "shadow_proxy.material")
    for k, (position, size) in enumerate(boxes):
        _module_item(group, f"Shadow proxy {k + 1}", mesh, material, position, 0.0, size)


def building_prefab_text(name, kit, placements, extra_layers=None, shadow_proxies=None):
    """A building prefab: a root object (the building's frame: x along the front, +z
    out of it) holding groups of modules: "Structure", one group per variation of
    each interchangeable role ("Windows - White sash": every window bay in white
    sashes) and per extra ("Extras - Scaffolding"). Its BuildingKit's slots show one
    variation group each (by placement until chosen by hand)."""
    ET.register_namespace("components", NS)
    root = ET.Element("Prefab", {"version": "1", "type": "prefab"})
    building = ET.SubElement(root, "object", name=name, enabled="true")
    components = ET.SubElement(building, "components")
    kit_component = ET.SubElement(components, f"{{{NS}}}BuildingKit", {"BuildingKit.seed": "0"})
    slots = ET.SubElement(kit_component, "BuildingKit.slots")
    children = ET.SubElement(building, "children")
    material = kit["material"]
    glass_parts, glass_material = kit.get("glassParts", {}), kit.get("glassMaterial", "")
    base_role = {kit["modules"][role]: role for role in kit.get("options", {})}

    def module(parent, name, mesh, position, yaw, scale):
        item = _module_item(parent, name, mesh, material, position, yaw, scale, kit.get("lods", {}).get(mesh))
        if mesh in glass_parts:   # its glass, on the reflective material
            _module_item(item.find("children"), "glass", glass_parts[mesh], glass_material)
        return item
    structure = _group(children, "Structure")
    by_role = {}
    for k, (mesh, position, yaw, scale) in enumerate(placements):
        if mesh in base_role:
            by_role.setdefault(base_role[mesh], []).append((position, yaw, scale))
        else:
            module(structure, f"{Path(mesh).stem} {k + 1}", mesh, position, yaw, scale)

    def slot_of(slot_name, layers):
        slot = ET.SubElement(slots, "item", name=slot_name, selected="-1")
        items = ET.SubElement(slot, "layers")
        for layer_name, paths in layers:
            layer = ET.SubElement(items, "item", name=layer_name)
            objects = ET.SubElement(layer, "objects")
            for path in paths:
                ET.SubElement(objects, "item", path=path)

    for role, entries in kit.get("options", {}).items():
        if role not in by_role:
            continue
        slot_name = SLOT_NAMES.get(role, role)
        layers = []
        for entry in entries:
            group_name = f"{slot_name} - {entry['name']}"
            group = _group(children, group_name)
            for k, (position, yaw, scale) in enumerate(by_role[role]):
                module(group, f"{Path(entry['asset']).stem} {k + 1}", entry["asset"], position, yaw, scale)
            layers.append((entry["name"], [group_name]))
        slot_of(slot_name, layers)
    if extra_layers:
        layers = []
        for layer_name, items in extra_layers.items():
            if not items:
                layers.append((layer_name, []))
                continue
            group_name = f"Extras - {layer_name}"
            group = _group(children, group_name)
            for k, (mesh, position, yaw, scale) in enumerate(items):
                module(group, f"{Path(mesh).stem} {k + 1}", mesh, position, yaw, scale)
            layers.append((layer_name, [group_name]))
        slot_of("Extras", layers)
    if shadow_proxies:
        _shadow_proxy_group(children, shadow_proxies)
    _transform(building)
    ET.indent(root, "  ")
    return "<?xml version='1.0' encoding='utf-8'?>\n" + ET.tostring(root, encoding="unicode") + "\n"


def _hash(text):
    return hashlib.sha1(text.replace("\r\n", "\n").encode("utf-8")).hexdigest()


def write_building_prefab(folder, name, kit, props, width, depth, floors, seed, ground=None, force=False):
    """Writes (or keeps) Prefabs/<folder>/<name>.prefab; returns (asset path, status):
    status "written", "unchanged" or "kept" (edited by hand since this script wrote it)."""
    path = PREFABS / folder / f"{name}.prefab"
    text = building_prefab_text(name.replace("_", " "), kit,
                                assemble(kit, props, width, depth, floors, seed, ground),
                                extras(kit, props, width, floors),
                                proxy_boxes(kit, [(0.0, 0.0, width, depth, 0, floors)], floors))
    return _write_prefab(path, text, force)


def write_tower_prefab(folder, name, kit, props, width, depth, floors, podium_floors=0, setback=0.0, force=False):
    """write_building_prefab for a glass tower (assemble_tower)."""
    path = PREFABS / folder / f"{name}.prefab"
    text = building_prefab_text(name.replace("_", " "), kit,
                                assemble_tower(kit, props, width, depth, floors, podium_floors, setback),
                                tower_extras(kit, props, width, depth, floors, podium_floors, setback),
                                proxy_boxes(kit, tower_blocks(width, depth, floors, podium_floors, setback), floors))
    return _write_prefab(path, text, force)


def _write_prefab(path, text, force):
    manifest = json.loads(MANIFEST.read_text(encoding="utf-8")) if MANIFEST.exists() else {}
    key = path.relative_to(PREFABS).as_posix()
    status = "written"
    if path.exists():
        current = _hash(path.read_text(encoding="utf-8"))
        if current == _hash(text):
            status = "unchanged"
        elif not force and key in manifest and current != manifest[key]:
            return wa.asset_path(path), "kept"
        elif not force and key not in manifest:
            return wa.asset_path(path), "kept"      # not ours: never overwrite
    if status == "written":
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")
    manifest[key] = _hash(text)
    MANIFEST.parent.mkdir(parents=True, exist_ok=True)
    MANIFEST.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
    return wa.asset_path(path), status


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--force", action="store_true", help="rewrite building prefabs edited by hand")
    parser.parse_args()
    kits, props = write_kits()
    for name, kit in kits.items():
        print(f"{name}: {len(kit['modules'])} modules, bay {kit['bay']} m")
    print(f"props: {', '.join(props)}")


if __name__ == "__main__":
    main()
