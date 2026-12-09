"""Door leaves for the modelled facade kits (run by tools/apocalypse_kit_tenement.py "doors").

Run: blender --background --python tools/blender/kit_doors.py -- <job.json>

A kit's modules keep their door openings and frames; each leaf is its own object, so scripts can
open and close it (Assets/Apocalypse/Kits/Doors, shared by the kits). The job lists the leaves
the kits' manifests ask for ({name, type, width, height, hinge}); each is modelled at its size.

Door frame (each prefab's pivot): on the hinge axis at the bottom of the leaf, closed, its
outside face in the plane z = 0 facing +z, the leaf behind it (z -thickness..0). A left-hinged
leaf runs along +x from the pivot, a right-hinged one along -x (the left one mirrored), so a turn
about +y opens it. "up": a roll-down gate's curtain, pivot bottom left (it rolls up); "centre":
a revolving door's four wings round the pivot (the drum's axis).

Parts as the kits' (tools/blender/kit_tenement.py): trim on the trim sheet (vertex colour the
tone), glass white with room uv for the fake-interior glass. Built at three levels; the levels
kept and their switch distances come from tools/lod_policy.py (mass=True).
"""

import json
import math
import sys
from pathlib import Path

import bpy
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kit_tenement as kt  # noqa: E402

wa, lod_policy = kt.wa, kt.lod_policy
JOB = kt.JOB

DOOR_RED = (0.26, 0.055, 0.045)
OAK = (0.15, 0.08, 0.045)
GREEN = (0.07, 0.13, 0.10)
BLACK = (0.035, 0.035, 0.037)
STEEL_GREY = (0.30, 0.31, 0.32)
ALUMINIUM = (0.50, 0.51, 0.52)
BRONZE = (0.16, 0.11, 0.07)
BRASS = (0.34, 0.25, 0.11)
IRON = kt.IRON
VISION = kt.VISION

# type: (builder name, colour, hardware colour)
TYPES = {
    "PanelGlazedRed": ("panel_glazed", DOOR_RED, BRASS),
    "PanelGlazedOak": ("panel_glazed", OAK, BRASS),
    "PanelGlazedGreen": ("panel_glazed", GREEN, BRASS),
    "ShopDoorGreen": ("shop", GREEN, IRON),
    "ShopDoorBlack": ("shop", BLACK, IRON),
    "SteelGrey": ("steel", STEEL_GREY, IRON),
    "SteelGreen": ("steel", (0.10, 0.17, 0.12), IRON),
    "RollGate": ("roll_gate", (0.30, 0.31, 0.32), IRON),
    "StoopGate": ("stoop_gate", IRON, IRON),
    "StorefrontAluminium": ("storefront", ALUMINIUM, (0.62, 0.63, 0.64)),
    "StorefrontBronze": ("storefront", BRONZE, (0.22, 0.16, 0.10)),
    "RevolvingAluminium": ("revolving", ALUMINIUM, (0.62, 0.63, 0.64)),
    "RevolvingBronze": ("revolving", BRONZE, (0.22, 0.16, 0.10)),
    # Interior doors (the floor kits' door frames; tools/apocalypse_interiors.py "doors").
    "PanelInteriorCream": ("panel_interior", (0.62, 0.58, 0.48), BRASS),
    "PanelInteriorBrown": ("panel_interior", (0.21, 0.12, 0.07), BRASS),
    "FlushInteriorOak": ("flush_interior", (0.36, 0.24, 0.14), (0.55, 0.56, 0.57)),
}

MIRROR = False          # building a right-hinged leaf: x -> -x


# --- mirrored primitives (a right-hinged leaf is the left one mirrored in x) -----------------

def _faces(names):
    if names is None or not MIRROR:
        return names
    swap = {"+x": "-x", "-x": "+x"}
    return tuple(swap.get(n, n) for n in names)


def box(part, x0, x1, y0, y1, z0, z1, colour, strip=None, skip=(), only=None, **kw):
    if MIRROR:
        x0, x1 = -x1, -x0
    kt.box(part, x0, x1, y0, y1, z0, z1, colour, strip, skip=_faces(skip), only=_faces(only), **kw)


def cylinder(part, base, axis, radius, height, sides, colour, strip=None, **kw):
    if MIRROR:
        base = (-(base[0] + height) if axis == "x" else -base[0], base[1], base[2])
    kt.cylinder(part, base, axis, radius, height, sides, colour, strip, **kw)


def beam(part, p0, p1, width, height, colour, strip=None, **kw):
    if MIRROR:
        p0, p1 = (-p0[0], p0[1], p0[2]), (-p1[0], p1[1], p1[2])
    kt.beam(part, p0, p1, width, height, colour, strip, **kw)


def pane(glass, x0, x1, y0, y1, z):
    """A glass pane at depth z, both faces (an open leaf shows its back)."""
    box(glass, x0, x1, y0, y1, z - 0.004, z + 0.004, VISION, only=("+z", "-z"))


def leaf_edges(trim, w, h, t, colour, strip):
    """The leaf's four edges (seen when it stands open)."""
    box(trim, 0.0, w, 0.0, h, -t, 0.0, colour, strip, only=("-x", "+x", "+y", "-y"))


def framed(trim, glass, w, h, t, colour, strip, stile, top, bottom, lock=None, lower="panel", lite=(1, 1),
           glazed=True):
    """A stile-and-rail leaf: stiles and rails full thickness; between them a glass lite over
    a lock rail and a raised panel (lower "panel"), or glass to the bottom rail (lower None).
    lite: muntins (columns, rows) in the glass."""
    kind = kt.LOD
    leaf_edges(trim, w, h, t, colour, strip)
    sides = ("+z", "-z")
    box(trim, 0.0, stile, 0.0, h, -t, 0.0, colour, strip, only=sides + ("+x",))
    box(trim, w - stile, w, 0.0, h, -t, 0.0, colour, strip, only=sides + ("-x",))
    box(trim, stile, w - stile, h - top, h, -t, 0.0, colour, strip, only=sides + ("-y",))
    box(trim, stile, w - stile, 0.0, bottom, -t, 0.0, colour, strip, only=sides + ("+y",))
    glass_low = bottom
    if lock is not None:
        rail = 0.12
        box(trim, stile, w - stile, lock, lock + rail, -t, 0.0, colour, strip, only=sides + ("-y", "+y"))
        glass_low = lock + rail
        if lower == "panel":
            # The panel: a field set in from both faces, raised in its middle (chamfered at LOD 0).
            px0, px1, py0, py1 = stile, w - stile, bottom, lock
            box(trim, px0, px1, py0, py1, -t + 0.012, -0.012, colour, strip, only=sides)
            for z0, z1, face in ((-0.012, -0.002, "+z"), (-t + 0.002, -t + 0.012, "-z")):
                if kind == 0:
                    box(trim, px0, px1, py0, py0 + 0.01, z0, z1, colour, strip, only=("+y",))
                    box(trim, px0, px1, py1 - 0.01, py1, z0, z1, colour, strip, only=("-y",))
                    box(trim, px0 + 0.06, px1 - 0.06, py0 + 0.06, py1 - 0.06, z0, z1, colour, strip,
                        skip=("-z",) if face == "+z" else ("+z",), bevel=0.012)
            if kind == 0:   # the panel's mouldings in the stiles' corners
                for y0, y1 in ((py0, py0 + 0.018), (py1 - 0.018, py1)):
                    box(trim, px0, px1, y0, y1, -0.012, 0.004, colour, strip, skip=("-z",))
                for x0, x1 in ((px0, px0 + 0.018), (px1 - 0.018, px1)):
                    box(trim, x0, x1, py0 + 0.018, py1 - 0.018, -0.012, 0.004, colour, strip, skip=("-z", "-y", "+y"))
    if glazed:
        gx0, gx1, gy0, gy1 = stile, w - stile, glass_low, h - top
        pane(glass, gx0, gx1, gy0, gy1, -t / 2)
        columns, rows = lite
        bar = 0.03
        for c in range(1, columns):
            x = gx0 + (gx1 - gx0) * c / columns
            box(trim, x - bar / 2, x + bar / 2, gy0, gy1, -t / 2 - 0.012, -t / 2 + 0.012, colour, strip,
                only=("+z", "-z", "-x", "+x") if kind == 0 else ("+z", "-z"))
        for r in range(1, rows):
            y = gy0 + (gy1 - gy0) * r / rows
            box(trim, gx0, gx1, y - bar / 2, y + bar / 2, -t / 2 - 0.012, -t / 2 + 0.012, colour, strip,
                only=("+z", "-z", "-y", "+y") if kind == 0 else ("+z", "-z"))
        if kind == 0:   # glazing beads round the lite, both faces
            for z0, z1 in ((-t / 2 + 0.004, -0.004), (-t + 0.004, -t / 2 - 0.004)):
                box(trim, gx0, gx1, gy0, gy0 + 0.02, z0, z1, colour, strip, only=("+z", "-z", "+y"))
                box(trim, gx0, gx1, gy1 - 0.02, gy1, z0, z1, colour, strip, only=("+z", "-z", "-y"))
                box(trim, gx0, gx0 + 0.02, gy0 + 0.02, gy1 - 0.02, z0, z1, colour, strip, only=("+z", "-z", "+x"))
                box(trim, gx1 - 0.02, gx1, gy0 + 0.02, gy1 - 0.02, z0, z1, colour, strip, only=("+z", "-z", "-x"))
    else:
        box(trim, stile, w - stile, glass_low, h - top, -t + 0.012, -0.012, colour, strip, only=sides)


def knob(trim, w, t, hardware, y=1.0):
    """A knob and its rose on both faces, at the latch side; a keyhole plate outside."""
    x = w - 0.065
    for z, sign in ((0.0, 1.0), (-t, -1.0)):
        if kt.LOD == 0:
            # Rose, shank and knob outward from the face (built from their low z up).
            for start, length, radius, sides, caps in ((0.0, 0.008, 0.028, 10, (False, True)),
                                                       (0.008, 0.04, 0.008, 6, (False, False)),
                                                       (0.048, 0.02, 0.028, 10, (True, True))):
                base = z + start if sign > 0 else z - start - length
                cylinder(trim, (x, y, base), "z", radius, length, sides, hardware, "metal",
                         caps=caps if sign > 0 else caps[::-1])
        else:
            box(trim, x - 0.025, x + 0.025, y - 0.025, y + 0.025, min(z, z + 0.06 * sign), max(z, z + 0.06 * sign),
                hardware, "metal", skip=("-z",) if sign > 0 else ("+z",))
    if kt.LOD == 0:
        box(trim, x - 0.02, x + 0.02, y - 0.17, y - 0.07, 0.0, 0.004, hardware, "metal", skip=("-z",))


def lever(trim, w, t, hardware, y=1.0):
    """A lever handle on a rose, both faces."""
    x = w - 0.07
    for z, sign in ((0.0, 1.0), (-t, -1.0)):
        if kt.LOD == 0:
            cylinder(trim, (x, y, z if sign > 0 else z - 0.01), "z", 0.026, 0.01, 10, hardware, "metal",
                     caps=(False, True) if sign > 0 else (True, False))
        beam(trim, (x, y, z + 0.055 * sign), (x - 0.12, y, z + 0.055 * sign), 0.02, 0.018, hardware, "metal",
             ends=True)
        beam(trim, (x, y, z), (x, y, z + 0.062 * sign), 0.018, 0.018, hardware, "metal")


# --- door types -------------------------------------------------------------------------------

def panel_glazed(trim, glass, w, h, colour, hardware):
    """A wood entrance leaf (a walk-up's or a row house's): a glass lite over a lock rail and a
    raised panel; two lites side by side on a wide leaf."""
    t = 0.045
    stile = min(0.11, w * 0.2)
    lock = min(1.05, h * 0.42)
    framed(trim, glass, w, h, t, colour, "wood", stile, 0.11, 0.22, lock=lock, lite=(2 if w > 0.7 else 1, 1))
    knob(trim, w, t, hardware)
    if kt.LOD == 0:   # a mail slot in the lock rail
        box(trim, w / 2 - 0.13, w / 2 + 0.13, lock + 0.04, lock + 0.08, 0.0, 0.005, hardware, "metal", skip=("-z",))


def shop(trim, glass, w, h, colour, hardware):
    """A shop door: narrow stiles round one big pane over a kick rail, a push bar across it."""
    t = 0.045
    framed(trim, glass, w, h, t, colour, "wood", 0.10, 0.12, 0.30)
    # Push bar outside (a round bar on two standoffs), pull handle inside.
    y = 1.02
    a, b = 0.14, w - 0.12
    if kt.LOD == 0:
        cylinder(trim, (a, y, 0.065), "x", 0.016, b - a, 8, hardware, "iron", caps=(True, True))
        for x in (a + 0.04, b - 0.04):
            beam(trim, (x, y, 0.0), (x, y, 0.065), 0.025, 0.025, hardware, "iron")
        cylinder(trim, (w - 0.08, y - 0.18, -t - 0.06), "y", 0.014, 0.36, 8, hardware, "iron", caps=(True, True))
        for yy in (y - 0.14, y + 0.14):
            beam(trim, (w - 0.08, yy, -t), (w - 0.08, yy, -t - 0.06), 0.02, 0.02, hardware, "iron")
    else:
        box(trim, a, b, y - 0.016, y + 0.016, 0.0, 0.08, hardware, "iron", skip=("-z",))
        box(trim, w - 0.095, w - 0.065, y - 0.18, y + 0.18, -t - 0.07, -t, hardware, "iron", skip=("+z",))


def steel(trim, glass, w, h, colour, hardware):
    """A hollow-metal service door: a flush leaf with a stamped perimeter, a lever, a kick plate,
    the closer's arm on the inside."""
    t = 0.045
    leaf_edges(trim, w, h, t, colour, "metal")
    box(trim, 0.0, w, 0.0, h, -t, 0.0, colour, "metal", only=("+z", "-z"))
    if kt.LOD == 0:
        for x0, x1, y0, y1 in ((0.06, w - 0.06, 0.06, 0.075), (0.06, w - 0.06, h - 0.075, h - 0.06),
                               (0.06, 0.075, 0.075, h - 0.075), (w - 0.075, w - 0.06, 0.075, h - 0.075)):
            box(trim, x0, x1, y0, y1, 0.0, 0.004, colour, "metal", skip=("-z",))
        box(trim, 0.02, w - 0.02, 0.02, 0.27, 0.0, 0.002, (0.20, 0.20, 0.21), "metal", skip=("-z",))   # kick plate
        beam(trim, (0.08, h - 0.08, -t - 0.03), (0.42, h - 0.10, -t - 0.03), 0.04, 0.05, BLACK, "metal",
             ends=True)                                                                                  # closer
    lever(trim, w, t, hardware)


def roll_gate(trim, glass, w, h, colour, hardware):
    """A roll-down shop gate's curtain (closed): interlocking slats, each a shallow ridge, a
    bottom bar with a padlock hasp; flat inside."""
    pitch = 0.075
    top = h
    if kt.LOD == 0:
        verts, faces = [], []
        rows = int(round(top / pitch))
        x0, x1 = (-w, 0.0) if MIRROR else (0.0, w)
        for r in range(rows + 1):
            y = r * pitch
            verts += [(x0, y, -0.03), (x1, y, -0.03)]
            if r < rows:
                verts += [(x0, y + pitch * 0.5, -0.014), (x1, y + pitch * 0.5, -0.014)]
        for r in range(rows):
            a = 4 * r
            faces += [[a, a + 1, a + 3, a + 2], [a + 2, a + 3, a + 5, a + 4]]
        kt.add(trim, verts, faces, colour, "metal", udir=(0, 1, 0), vspan=((1, 0, 0), x0, x1))
    else:
        box(trim, 0.0, w, 0.0, top, -0.03, -0.014, colour, "metal", only=("+z",))
    box(trim, 0.0, w, 0.0, top, -0.034, -0.03, colour, "metal", only=("-z", "-x", "+x"))
    box(trim, 0.0, w, 0.0, 0.07, -0.034, 0.0, colour, "metal", skip=("-y",))                     # bottom bar
    if kt.LOD == 0:
        box(trim, w / 2 - 0.03, w / 2 + 0.03, 0.07, 0.16, -0.01, 0.012, hardware, "iron")         # hasp
        box(trim, w / 2 - 0.035, w / 2 + 0.035, 0.0, 0.07, 0.0, 0.03, hardware, "iron", skip=("-z",))  # padlock


def stoop_gate(trim, glass, w, h, colour, hardware):
    """The iron gate under a brownstone's stoop: a frame, bars with spear tops, a lock box."""
    t = 0.03
    leaf_edges(trim, w, h, t, colour, "iron")
    for x0, x1 in ((0.0, 0.04), (w - 0.04, w)):
        box(trim, x0, x1, 0.0, h, -t, 0.0, colour, "iron", only=("+z", "-z", "-x", "+x"))
    for y0 in (0.0, 0.30, h - 0.04):
        box(trim, 0.04, w - 0.04, y0, y0 + 0.04, -t, 0.0, colour, "iron", only=("+z", "-z", "+y", "-y"))
    count = max(3, round((w - 0.08) / 0.11))
    for i in range(1, count):
        x = 0.04 + (w - 0.08) * i / count
        box(trim, x - 0.009, x + 0.009, 0.04, h + (0.06 if kt.LOD == 0 else 0.0), -t / 2 - 0.009, -t / 2 + 0.009,
            colour, "iron", skip=("-y",))
        if kt.LOD == 0:
            cylinder(trim, (x, h + 0.06, -t / 2), "y", 0.02, 0.07, 4, colour, "iron", radius_top=0.0, caps=(True, False))
    box(trim, w - 0.16, w - 0.04, 0.88, 1.06, -t - 0.03, 0.02, hardware, "iron")       # lock box


def storefront(trim, glass, w, h, colour, hardware):
    """An aluminium (or bronze) glass door of a lobby: medium stiles, a deep bottom rail, a
    tall pull handle outside and a push bar inside."""
    t = 0.045
    framed(trim, glass, w, h, t, colour, "metal", 0.10, 0.10, 0.25)
    x = w - 0.09
    if kt.LOD == 0:
        cylinder(trim, (x, 0.75, 0.07), "y", 0.016, 0.75, 8, hardware, "metal", caps=(True, True))
        for y in (0.85, 1.40):
            beam(trim, (x, y, 0.0), (x, y, 0.07), 0.022, 0.022, hardware, "metal")
        cylinder(trim, (0.14, 1.0, -t - 0.06), "x", 0.016, w - 0.26, 8, hardware, "metal", caps=(True, True))
        for xx in (0.18, w - 0.16):
            beam(trim, (xx, 1.0, -t), (xx, 1.0, -t - 0.06), 0.022, 0.022, hardware, "metal")
    else:
        box(trim, x - 0.016, x + 0.016, 0.75, 1.50, 0.0, 0.08, hardware, "metal", skip=("-z",))
        box(trim, 0.14, w - 0.12, 0.98, 1.02, -t - 0.07, -t, hardware, "metal", skip=("+z",))


def revolving(trim, glass, w, h, colour, hardware):
    """A revolving door's wings (the drum is the module's): four glass wings in aluminium frames
    round a centre post, set at 45 degrees (closed off from the street), pivot on the axis."""
    radius = w / 2 - 0.02
    t = 0.05
    cylinder(trim, (0.0, 0.0, 0.0), "y", 0.07 if kt.LOD == 0 else 0.065, h, 12 if kt.LOD == 0 else 6, colour,
             "metal", caps=(False, True))
    for k in range(4):
        angle = math.radians(45 + 90 * k)
        c, s = math.cos(angle), math.sin(angle)

        def at(r, y, side):
            # A point r along the wing, `side` across its thickness.
            return (r * c - side * s, y, -r * s - side * c)

        rails = [(0.0, 0.18), (h - 0.10, h), (0.95, 1.05)]
        for y0, y1 in rails:
            beam(trim, at(0.07, (y0 + y1) / 2, 0.0), at(radius, (y0 + y1) / 2, 0.0), t, y1 - y0, colour, "metal",
                 up=(0, 1, 0), ends=True)
        beam(trim, (at(radius - 0.03, 0.0, 0.0)), (at(radius - 0.03, h, 0.0)), t, 0.06, colour, "metal",
             up=(c, 0, -s), ends=True)                                                         # outer stile
        if kt.LOD == 0:
            beam(trim, at(radius + 0.005, 0.02, 0.0), at(radius + 0.005, h - 0.02, 0.0), 0.012, 0.03, BLACK,
                 "metal", up=(c, 0, -s))                                                        # brush seal
        for y0, y1 in ((0.18, 0.95), (1.05, h - 0.10)):
            corners = [at(0.07, y0, 0.0), at(radius - 0.06, y0, 0.0), at(radius - 0.06, y1, 0.0), at(0.07, y1, 0.0)]
            mirrored = [(-p[0], p[1], p[2]) for p in corners] if MIRROR else corners
            kt.add(glass, mirrored, [[0, 1, 2, 3], [3, 2, 1, 0]], VISION, smooth=False)


def raised_panel(trim, px0, px1, py0, py1, t, colour, strip):
    """A panel set in from both faces between a leaf's stiles and rails, its field raised and
    chamfered and moulded round at LOD 0."""
    sides = ("+z", "-z")
    box(trim, px0, px1, py0, py1, -t + 0.010, -0.010, colour, strip, only=sides)
    if kt.LOD == 0:
        for z0, z1, face in ((-0.010, -0.002, "+z"), (-t + 0.002, -t + 0.010, "-z")):
            box(trim, px0 + 0.05, px1 - 0.05, py0 + 0.05, py1 - 0.05, z0, z1, colour, strip,
                skip=("-z",) if face == "+z" else ("+z",), bevel=0.01)
        for y0, y1 in ((py0, py0 + 0.016), (py1 - 0.016, py1)):
            for z0, z1, skip in ((-0.010, 0.003, "-z"), (-t - 0.003, -t + 0.010, "+z")):
                box(trim, px0, px1, y0, y1, z0, z1, colour, strip, skip=(skip,))
        for x0, x1 in ((px0, px0 + 0.016), (px1 - 0.016, px1)):
            for z0, z1, skip in ((-0.010, 0.003, "-z"), (-t - 0.003, -t + 0.010, "+z")):
                box(trim, x0, x1, py0 + 0.016, py1 - 0.016, z0, z1, colour, strip, skip=(skip, "-y", "+y"))


def panel_interior(trim, glass, w, h, colour, hardware):
    """A four-panel interior door as hung in New York walk-ups and row houses (about 2'10" x
    6'8", 1 3/8" thick, painted): stiles, top, lock and bottom rails and a centre muntin round
    two tall upper and two short lower raised panels, both faces alike; a knob on a rose."""
    t = 0.035
    stile, top, bottom, rail, muntin = 0.11, 0.11, 0.23, 0.17, 0.10
    lock = min(0.86, h * 0.42)
    sides = ("+z", "-z")
    leaf_edges(trim, w, h, t, colour, "wood")
    box(trim, 0.0, stile, 0.0, h, -t, 0.0, colour, "wood", only=sides + ("+x",))
    box(trim, w - stile, w, 0.0, h, -t, 0.0, colour, "wood", only=sides + ("-x",))
    box(trim, stile, w - stile, h - top, h, -t, 0.0, colour, "wood", only=sides + ("-y",))
    box(trim, stile, w - stile, 0.0, bottom, -t, 0.0, colour, "wood", only=sides + ("+y",))
    box(trim, stile, w - stile, lock, lock + rail, -t, 0.0, colour, "wood", only=sides + ("-y", "+y"))
    mx0, mx1 = w / 2 - muntin / 2, w / 2 + muntin / 2
    for y0, y1 in ((bottom, lock), (lock + rail, h - top)):
        box(trim, mx0, mx1, y0, y1, -t, 0.0, colour, "wood", only=sides + ("-x", "+x"))
        for x0, x1 in ((stile, mx0), (mx1, w - stile)):
            raised_panel(trim, x0, x1, y0, y1, t, colour, "wood")
    knob(trim, w, t, hardware, y=0.92)


def flush_interior(trim, glass, w, h, colour, hardware):
    """An office or clinic door: a flush veneered leaf (1 3/4"), a lever, a kick plate and a
    hinge-side edge strip; both faces."""
    t = 0.044
    leaf_edges(trim, w, h, t, colour, "wood")
    box(trim, 0.0, w, 0.0, h, -t, 0.0, colour, "wood", only=("+z", "-z"))
    if kt.LOD == 0:
        for z0, z1, skip in ((0.0, 0.002, "-z"), (-t - 0.002, -t, "+z")):
            box(trim, 0.03, w - 0.03, 0.03, 0.25, z0, z1, (0.40, 0.40, 0.41), "metal", skip=(skip,))
    lever(trim, w, t, hardware, y=1.02)


BUILDERS = {"panel_interior": panel_interior, "flush_interior": flush_interior, "panel_glazed": panel_glazed, "shop": shop, "steel": steel, "roll_gate": roll_gate,
            "stoop_gate": stoop_gate, "storefront": storefront, "revolving": revolving}


def build_door(kind, w, h, hinge, level):
    global MIRROR
    builder, colour, hardware = TYPES[kind]
    kt.LOD = level
    kt.ROOM = (max(w, 0.5), max(h, 2.0))
    kt.RNG.seed(kind)
    MIRROR = hinge == "right"
    trim, glass = kt.Part("trim"), kt.Part("glass")
    BUILDERS[builder](trim, glass, w, h, colour, hardware)
    MIRROR = False
    # Room uv in 0..1: a mirrored leaf (and the revolving wings) lie at negative x.
    glass.uv = [[(u + 1.0 if u < 0.0 else u, v) for u, v in face] for face in glass.uv]
    return trim, glass


def doors():
    out = Path(JOB["out"])
    meshes = out / "Meshes"
    meshes.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    collection = bpy.context.scene.collection
    report = {}
    written = set()
    bad = 0
    for column, spec in enumerate(JOB["doors"]):
        name, kind, w, h, hinge = spec["name"], spec["type"], spec["width"], spec["height"], spec["hinge"]
        built = [build_door(kind, w, h, hinge, level) for level in (0, 1, 2)]
        glass_triangles = kt.triangles_of(built[0][1])
        counts = [kt.triangles_of(trim) + glass_triangles for trim, _ in built]
        points = [v for part in built[0] for v in part.verts]
        low = np.array([min(p[a] for p in points) for a in range(3)])
        high = np.array([max(p[a] for p in points) for a in range(3)])
        size = float(max(high - low))
        keep = lod_policy.keep_levels(counts, size, mass=True)
        if len(keep) == 1:
            slots = (0, 0)
        elif len(keep) == 2:
            slots = (0, 1) if lod_policy.plan(counts[0], size).levels == 1 else (1, 1)
        else:
            slots = (1, 2)
        parts = []
        for kind_name, index in (("trim", 0), ("glass", 1)):
            files = {}
            for level in sorted({0, *slots}):
                part = built[level][index]
                if not part.faces:
                    files[level] = ""
                    continue
                mesh_name = f"{name}_{kind_name}" + (f"_lod{level}" if level else "")
                obj = kt.make_object(mesh_name, part, collection)
                obj.location = (column * 3.0, level * 4.0, 0.0)
                path = meshes / f"{mesh_name}.mesh"
                kt.export_object(obj, path)
                bad += kt.check_mesh(path)
                written.add(path.resolve())
                files[level] = wa.asset_path(path)
            if files.get(0):
                parts.append({"part": kind_name, "mesh": files[0], "lods": [files[level] for level in slots]})
        report[name] = {"type": kind, "width": w, "height": h, "hinge": hinge, "parts": parts,
                        "bounds": {"min": [round(float(v), 4) for v in low], "max": [round(float(v), 4) for v in high]},
                        "trianglesPerLevel": [counts[0]] + [counts[level] for level in slots],
                        "lodDistances": [round(v, 1) for v in lod_policy.distances(size)]}
        print("DOOR", name, report[name]["trianglesPerLevel"], "levels", slots)
    for old in meshes.glob("*.mesh"):
        if old.resolve() not in written:
            old.unlink()
    Path(JOB["work"]).mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(Path(JOB["work"]) / "kit_doors.blend"))
    (out / "doors.json").write_text(json.dumps(report, indent=1) + "\n", encoding="utf-8", newline="\n")
    print("BAD_WINDING", bad)


if __name__ == "__main__":
    doors()
