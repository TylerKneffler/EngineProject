"""The modelled cast-iron loft kit (run by tools/apocalypse_kits.py CastIronLoft).

Run: blender --background --python tools/blender/kit_castiron.py -- <job.json>

A SoHo cast-iron front (references: .local/reference-images/kits/CastIronLoft): every bay framed
by engaged columns on pedestals with capitals, a full entablature at each floor (architrave,
frieze, a projecting cornice breaking forward over the columns), segmental-arched windows with a
mullion colonette, an archivolt and a keystone, a sill course on the pedestals; the whole front
painted iron (cream), the party walls brick. The ground floor stands on a loading dock (vault-light
platform) with tall storefronts between iron columns, a raised entrance up steps. A deep iron
cornice on scroll brackets with modillions and frieze panels crowns it.

On the generated kit's grid and module names (Engine/Core/Assets/Buildings/Kits/CastIronLoft/kit.json,
tools/building_kit.py cast_iron_loft()): bay 3.0, ground 4.6 (the dock 0.9 high), floor 4.2,
crown 1.3, crown depth 0.85, wall 0.35. Primitives, the trim sheet, the levels and the export are
tools/blender/kit_tenement.py's; the iron skin is on the trim sheet's painted-metal strip
(wall_body's skin), the brick on the kit's wall material; doors are door objects.
"""

import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kit_tenement as kt  # noqa: E402
from kit_tenement import add, box, cylinder, prism, wall_body  # noqa: E402
from kit_parts import arch_opening, arch_points, archivolt, console, oriented  # noqa: E402

W, G, F, C = 3.0, 4.6, 4.2, 1.3
RAISE = 0.9
WALL = 0.35
CROWN_DEPTH = 0.85
GRID = {"bay": W, "ground": G, "floor": F, "crown": C, "firstFloorRaise": RAISE, "wall": WALL,
        "crownDepth": CROWN_DEPTH, "pierHalf": 0.24}

CREAM = (0.60, 0.565, 0.48)          # the painted iron, weathered
CREAM_SHADE = (0.50, 0.47, 0.40)     # recessed panels, soffits
GREY = (0.40, 0.42, 0.43)            # a grey-painted front (Haughwout)
BRICK = kt.BRICK_BROWN
FRAME_DARK = (0.05, 0.045, 0.04)
FRAME_GREEN = kt.FRAME_GREEN
IRON = kt.IRON
DOCK = (0.24, 0.235, 0.22)           # the vault-light platform's iron plate
STONE = kt.STEP_STONE
VISION = kt.VISION
REVEAL = 0.16
COLUMN_R = 0.15                      # the engaged columns' radius, their axis COLUMN_Z out from the face
COLUMN_Z = 0.07
# The painted iron on the trim sheet: its smooth concrete strip tinted cream (the painted-metal strip
# carries rust blotches that read as camouflage at this scale; the references are cleanly painted).
SKIN = "stone"


def lod():
    return kt.LOD


def skin(trim):
    return (trim, SKIN)


# --- pieces ------------------------------------------------------------------------------------

def half_round(part, xc, side, y0, y1, radius, cz, colour, sides):
    """The half of a round shaft on the `side` (+1 / -1) of x = xc, its axis at z = cz, cut at the
    wall (z 0): an engaged column split at the bay line (the neighbour builds the other half)."""
    end = math.acos(max(-1.0, min(1.0, -cz / radius))) if cz < radius else math.pi
    poly = [(xc, 0.0)]
    for i in range(sides + 1):
        t = end * i / sides
        poly.append((xc + side * radius * math.sin(t), cz + radius * math.cos(t)))
    poly.append((poly[-1][0], 0.0))
    prism(part, poly, y0, y1, "y", colour, SKIN, caps=(False, False), skip_edges=(0, len(poly) - 1),
          udir=(0, 1, 0))


def column(trim, xc, side, y0, y1, colour=CREAM, pedestal=0.0):
    """An engaged column at the bay line xc (its half on `side`): a pedestal from y0 (when given),
    the attic base, the shaft, a bell capital under an abacus."""
    sides = {0: 8, 1: 5, 2: 3}[lod()]
    base = y0
    if pedestal > 0.0:
        x0, x1 = sorted((xc, xc + side * 0.24))
        box(trim, x0, x1, y0, y0 + pedestal, 0.0, 0.27, colour, SKIN, skip=("-z", "-y", "+x" if side < 0 else "-x"),
            bevel=0.01)
        if lod() == 0:
            box(trim, x0, x1, y0 + pedestal - 0.08, y0 + pedestal, 0.0, 0.30, colour, SKIN,
                skip=("-z", "-y", "+x" if side < 0 else "-x"), bevel=0.01)
            box(trim, *sorted((xc + side * 0.03, xc + side * 0.19)), y0 + 0.12, y0 + pedestal - 0.14, 0.27, 0.29,
                CREAM_SHADE, SKIN, skip=("-z",))
        base = y0 + pedestal
    capital = y1 - 0.30
    if lod() < 2:
        half_round(trim, xc, side, base, base + 0.06, COLUMN_R + 0.04, COLUMN_Z, colour, sides)    # plinth torus
        half_round(trim, xc, side, base + 0.06, base + 0.12, COLUMN_R + 0.025, COLUMN_Z, colour, sides)
    half_round(trim, xc, side, base + (0.12 if lod() < 2 else 0.0), capital, COLUMN_R, COLUMN_Z, colour, sides)
    if lod() < 2:
        half_round(trim, xc, side, capital, capital + 0.05, COLUMN_R + 0.02, COLUMN_Z, colour, sides)   # necking
        # The capital's bell: two flaring tiers (the acanthus is not modelled).
        half_round(trim, xc, side, capital + 0.05, capital + 0.14, COLUMN_R + 0.035, COLUMN_Z, colour, sides)
        half_round(trim, xc, side, capital + 0.14, capital + 0.23, COLUMN_R + 0.06, COLUMN_Z, colour, sides)
    x0, x1 = sorted((xc, xc + side * 0.25))
    box(trim, x0, x1, capital + (0.23 if lod() < 2 else 0.0), y1, 0.0, COLUMN_Z + COLUMN_R + 0.08, colour, SKIN,
        skip=("-z", "+x" if side < 0 else "-x"), bevel=0.01)


def entablature(trim, y0, y1, colour=CREAM, projection=0.30):
    """The floor's entablature from y0 to y1: an architrave of two fasciae, the frieze, a cornice
    projecting `projection`, breaking forward over the columns at the bay lines."""
    h = y1 - y0
    a1, f1 = y0 + h * 0.28, y0 + h * 0.58
    box(trim, 0.0, W, y0, a1, 0.0, 0.10, colour, SKIN, skip=("-z", "-x", "+x"))
    if lod() == 0:
        box(trim, 0.0, W, y0 + h * 0.12, a1, 0.10, 0.115, colour, SKIN, skip=("-z", "-x", "+x"))
    box(trim, 0.0, W, a1, f1, 0.0, 0.07, colour, SKIN, skip=("-z", "-x", "+x"))
    profile = ([(0.0, f1), (0.09, f1), (0.11, f1 + 0.03), (0.16, f1 + 0.05), (projection - 0.03, f1 + 0.08),
                (projection - 0.03, y1 - 0.08), (projection, y1 - 0.05), (projection, y1 - 0.02), (0.0, y1)]
               if lod() == 0 else
               [(0.0, f1), (0.10, f1), (projection, f1 + 0.08), (projection, y1 - 0.02), (0.0, y1)])
    prism(trim, profile, 0.0, W, "x", colour, SKIN, caps=(False, False), skip_edges=(len(profile) - 1,))
    if lod() < 2:
        # The breaks over the columns: the architrave and frieze stepped out to the capital's face.
        out = COLUMN_Z + COLUMN_R + 0.08
        for x0, x1 in ((0.0, 0.25), (W - 0.25, W)):
            box(trim, x0, x1, y0, f1, 0.0, out, colour, SKIN,
                skip=("-z", "-y") + (("-x",) if x0 == 0.0 else ("+x",)), bevel=0.008)


def sashes(trim, glass, x0, x1, y0, y1, frame, muntins, zf):
    """A box frame and two sashes in a rectangle (the brownstone's window, a cast-iron front's
    big panes)."""
    fw = 0.05
    box(trim, x0, x0 + fw, y0, y1, zf - 0.09, zf, frame, "wood", only=("+z", "+x"))
    box(trim, x1 - fw, x1, y0, y1, zf - 0.09, zf, frame, "wood", only=("+z", "-x"))
    box(trim, x0 + fw, x1 - fw, y0, y0 + 0.04, zf - 0.09, zf + 0.02, frame, "wood", only=("+z", "+y", "-x", "+x"))
    ix0, ix1, iy0, iy1 = x0 + fw, x1 - fw, y0 + 0.04, y1
    middle = (iy0 + iy1) / 2
    kt.sash(trim, glass, ix0, ix1, middle - 0.0175, iy1, zf - 0.02, frame, 0.035, 0.05, muntins, under=True)
    kt.sash(trim, glass, ix0, ix1, iy0, middle + 0.0175, zf - 0.055, frame, 0.075, 0.035, muntins, over=True)


def arched_head(trim, glass, x0, x1, spring, rise, zf, frame, n):
    """The glazed head of a segmental opening over its transom bar at the spring: the glass
    segment and a frame round the curve."""
    box(trim, x0, x1, spring, spring + 0.06, zf - 0.09, zf + 0.01, frame, "wood", only=("+z", "+y", "-y"))
    points = arch_points(x0, x1, spring + 0.06, rise - 0.06, n)
    centre = ((x0 + x1) / 2, spring + 0.06)
    verts = [(centre[0], centre[1], zf - 0.04)] + [(x, y, zf - 0.04) for x, y in points]
    add(glass, verts, oriented(verts, [[0, i + 1, i + 2] for i in range(len(points) - 1)], (0, 0, 1)), VISION,
        smooth=False)
    inner = arch_points(x0 + 0.05, x1 - 0.05, spring + 0.06, rise - 0.11, n)
    m = len(points)
    verts = [(x, y, zf) for x, y in points] + [(x, y, zf) for x, y in inner]
    add(trim, verts, oriented(verts, [[i, i + 1, m + i + 1, m + i] for i in range(m - 1)], (0, 0, 1)), frame,
        "wood")


# --- modules -----------------------------------------------------------------------------------

def floor_window(colour=CREAM, lights=2, frame=FRAME_DARK):
    """An upper-floor bay: engaged columns on pedestals at the bay lines, the sill course, a
    segmental-arched window (two lights split by a colonette, an archivolt and a keystone), the
    entablature over it; `lights` 3: three square-headed lights (a plainer front)."""
    x0, x1, y0 = 0.40, 2.60, 0.95
    arched = lights == 2
    spring, rise = 3.20, 0.30
    top = spring + rise if arched else 3.40
    n = {0: 10, 1: 6, 2: 4}

    def build(wall, trim, glass):
        wall_body(wall, W, F, [(x0, x1, y0, top)], colour=colour, reveal=REVEAL, skin=skin(trim))
        if arched:
            arch_opening(trim, x0, x1, spring, REVEAL, colour, top, n[lod()], rise=rise, part_alpha=0.0,
                         strip=SKIN)
        for side, xc in ((1, 0.0), (-1, W)):
            column(trim, xc, side, 0.0, 3.62, colour, pedestal=0.92)
        entablature(trim, 3.62, F, colour)
        # The sill course on the pedestals.
        box(trim, 0.0, W, 0.80, 0.92, 0.0, 0.14, colour, SKIN, skip=("-z", "-x", "+x"), bevel=0.008)
        if lod() == 2:
            box(wall, x0, x1, y0, top, -REVEAL - 0.02, -REVEAL, kt.FAR_GLASS, only=("+z",))
            return
        # The spandrel panel under the sill, recessed in a raised frame.
        if lod() == 0:
            for a, b, c, d in ((0.45, 2.55, 0.12, 0.17), (0.45, 2.55, 0.65, 0.70), (0.45, 0.50, 0.17, 0.65),
                               (2.50, 2.55, 0.17, 0.65)):
                box(trim, a, b, c, d, 0.0, 0.03, colour, SKIN, skip=("-z",))
        zf = -REVEAL
        if arched:
            archivolt(trim, x0, x1, spring, 0.10, 0.05, colour, n[lod()], SKIN, rise=rise)
            box(trim, W / 2 - 0.09, W / 2 + 0.09, top - 0.06, top + 0.18, 0.0, 0.08, colour, SKIN, skip=("-z",),
                bevel=0.01)      # keystone
            # Two lights under the arch, a colonette between them.
            mid = W / 2
            sashes(trim, glass, x0, mid - 0.06, y0, spring, frame, (1, 1), zf)
            sashes(trim, glass, mid + 0.06, x1, y0, spring, frame, (1, 1), zf)
            sides = 6 if lod() == 0 else 4
            cylinder(trim, (mid, y0, zf + 0.02), "y", 0.06, spring - y0, sides, colour, SKIN, caps=(False, False))
            if lod() == 0:
                box(trim, mid - 0.09, mid + 0.09, spring - 0.08, spring, zf - 0.06, zf + 0.10, colour, SKIN,
                    skip=("-z",), bevel=0.008)
            arched_head(trim, glass, x0, x1, spring, rise, zf, frame, n[lod()])
        else:
            # Three lights between two flat iron mullions under a moulded lintel.
            step = (x1 - x0) / 3
            for i in range(3):
                a = x0 + i * step + (0.04 if i else 0.0)
                b = x0 + (i + 1) * step - (0.04 if i < 2 else 0.0)
                sashes(trim, glass, a, b, y0, top, frame, (1, 1), zf)
            for i in (1, 2):
                x = x0 + i * step
                box(trim, x - 0.05, x + 0.05, y0, top, zf - 0.05, 0.02, colour, SKIN, skip=("-z", "-y", "+y"),
                    bevel=0.008)
            box(trim, x0 - 0.10, x1 + 0.10, top, top + 0.10, 0.0, 0.06, colour, SKIN, skip=("-z",), bevel=0.008)
    return build


def floor_blind(wall, trim, glass):
    """A party or side wall: plain brick."""
    wall_body(wall, W, F, [], colour=BRICK)


def dock(trim, x0, x1, colour=DOCK, ends=()):
    """The loading dock (a vault-light platform) in front of the bay from x0 to x1, out 1.2;
    `ends`: its side faces to show ("-x", "+x": where steps cut it)."""
    if x1 - x0 < 0.01:
        return
    box(trim, x0, x1, 0.0, RAISE, 0.0, 1.2, STONE, "stone", only=("+z",) + tuple(ends))
    box(trim, x0, x1, RAISE - 0.06, RAISE, 0.0, 1.24, colour, "metal", skip=("-y", "-z"), bevel=0.008)
    if lod() == 0:
        # The vault lights: rows of glass studs in the plate.
        for i in range(int((x1 - x0) / 0.25)):
            for j in range(4):
                x = x0 + 0.12 + i * 0.25
                z = 0.15 + j * 0.25
                box(trim, x - 0.04, x + 0.04, RAISE, RAISE + 0.008, z - 0.04, z + 0.04, (0.32, 0.36, 0.34), "metal",
                    only=("+y",))


def ground_front(trim, colour, opening_top=4.02):
    """What the ground bays share: the columns on the dock, the lintel (a sign frieze) and the
    ground floor's cornice."""
    for side, xc in ((1, 0.0), (-1, W)):
        column(trim, xc, side, RAISE, opening_top, colour, pedestal=0.0)
    box(trim, 0.0, W, opening_top, G - 0.20, 0.0, 0.10, colour, SKIN, skip=("-z", "-x", "+x"))
    profile = ([(0.0, G - 0.20), (0.10, G - 0.20), (0.14, G - 0.16), (0.28, G - 0.12), (0.30, G - 0.06),
                (0.30, G - 0.02), (0.0, G)] if lod() == 0 else
               [(0.0, G - 0.20), (0.10, G - 0.20), (0.30, G - 0.08), (0.30, G - 0.02), (0.0, G)])
    prism(trim, profile, 0.0, W, "x", colour, SKIN, caps=(False, False), skip_edges=(len(profile) - 1,))


def ground_shop(kind="window", colour=CREAM, paint=FRAME_DARK, door_type="ShopDoorBlack"):
    """A storefront bay on the loading dock: the iron columns, a panelled bulkhead, the display
    glass, transom lights, the lintel and cornice. kind: window, door (a door between display
    windows) or gate (a roll-down gate, closed: a door object)."""
    x0, x1 = 0.25, W - 0.25
    zg = -0.22
    top = 4.02

    def build(wall, trim, glass):
        wall_body(wall, W, G, [(x0, x1, RAISE, top)], colour=colour, reveal=0.30, brick_reveal=True, skin=skin(trim))
        ground_front(trim, colour, top)
        dock(trim, 0.0, W)
        if kind == "gate":
            door("RollGate", x0 + 0.04, RAISE, -0.03, x1 - x0 - 0.08, 2.80, "up")
            if lod() == 2:
                return
            for a, b, inner in ((x0, x0 + 0.06, "+x"), (x1 - 0.06, x1, "-x")):
                box(trim, a, b, RAISE, RAISE + 2.80, -0.08, -0.02, kt.GATE, "metal", only=("+z", inner))
            box(trim, x0, x1, RAISE + 2.80, top, -0.20, 0.02, kt.GATE, "metal", only=("+z", "-y"), bevel=0.01)
            return
        if lod() == 2:
            box(wall, x0, x1, RAISE, top, zg - 0.01, zg, kt.FAR_GLASS, only=("+z",))
            return
        frame = 0.06
        lights_top = 3.42
        if kind == "door":
            dx0, dx1 = W / 2 - 0.46, W / 2 + 0.46
            spans = ((x0, dx0), (dx1, x1))
            lx0, lx1 = dx0 + 0.04, dx1 - 0.04
            box(trim, dx0, lx0, RAISE, RAISE + 2.40, zg - 0.04, zg + 0.02, paint, "wood", only=("+z", "+x"))
            box(trim, lx1, dx1, RAISE, RAISE + 2.40, zg - 0.04, zg + 0.02, paint, "wood", only=("+z", "-x"))
            box(trim, dx0, dx1, RAISE + 2.40, RAISE + 2.48, zg - 0.04, zg + 0.04, paint, "wood",
                only=("+z", "+y", "-y"))
            box(glass, dx0, dx1, RAISE + 2.48, lights_top, zg - 0.02, zg - 0.01, VISION, only=("+z",))
            box(trim, dx0, dx1, RAISE - 0.02, RAISE, zg - 0.30, zg, STONE, "stone", only=("+y",))
            door(door_type, lx0, RAISE, zg - 0.02, lx1 - lx0, 2.40, "left")
        else:
            spans = ((x0, x1),)
        for a, b in spans:
            # Bulkhead panels, the display glass in a frame, the window's ledge.
            middle = (a + b) / 2 if b - a > 1.2 else None
            for p, q in (((a, middle), (middle, b)) if middle else ((a, b),)):
                kt.panel(trim, p, q, RAISE, RAISE + 0.45, zg, paint)
            box(trim, a, b, RAISE + 0.45, RAISE + 0.52, zg - 0.02, zg + 0.07, paint, "wood", only=("+z", "+y", "-y"),
                bevel=0.008)
            box(trim, a, a + frame, RAISE + 0.52, lights_top, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "+x"))
            box(trim, b - frame, b, RAISE + 0.52, lights_top, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "-x"))
            box(glass, a + frame, b - frame, RAISE + 0.52, lights_top, zg - 0.02, zg - 0.01, VISION, only=("+z",))
        # Transom bar and lights over the whole opening.
        box(trim, x0, x1, lights_top, lights_top + 0.08, zg - 0.03, zg + 0.07, paint, "wood", only=("+z", "+y", "-y"),
            bevel=0.01)
        lights = 4
        for i in range(lights + 1):
            x = x0 + (x1 - x0) * i / lights
            a, b = max(x0, x - 0.025), min(x1, x + 0.025)
            box(trim, a, b, lights_top + 0.08, top, zg - 0.03, zg + 0.02, paint, "wood", only=("+z", "-x", "+x"))
        for i in range(lights):
            a = x0 + (x1 - x0) * i / lights + 0.025
            b = x0 + (x1 - x0) * (i + 1) / lights - 0.025
            box(glass, a, b, lights_top + 0.08, top, zg - 0.02, zg - 0.01, VISION, only=("+z",))
    return build


def door(kind, x, y, z, width, height, hinge):
    kt.door(kind, x, y, z, width, height, hinge)


def ground_entrance(wall, trim, glass, colour=CREAM, paint=FRAME_GREEN):
    """The building's entrance: steps up to the dock's level between the dock's ends, a recessed
    doorway with a pair of glazed doors (PanelGlazedGreen) under a transom, iron handrails."""
    x0, x1 = 0.55, W - 0.55
    zd = -0.28
    top = 4.02
    wall_body(wall, W, G, [(x0, x1, RAISE, top)], colour=colour, reveal=-zd, skin=skin(trim))
    ground_front(trim, colour, top)
    dock(trim, 0.0, x0 - 0.05, ends=("+x",))
    dock(trim, x1 + 0.05, W, ends=("-x",))
    # The steps: five risers from the sidewalk to the floor, out to the dock's edge.
    risers, run = 5, 0.24
    rise = RAISE / risers
    section = [(0.0, 0.0), (risers * run, 0.0)]
    for k in range(risers):
        z = (risers - k) * run
        section += [(z, rise * (k + 1) - 0.03), (z + 0.02, rise * (k + 1))] if lod() == 0 else [(z, rise * (k + 1))]
        section.append(((risers - k - 1) * run, rise * (k + 1)))
    prism(trim, section, x0 - 0.05, x1 + 0.05, "x", STONE, "stone", caps=(True, True),
          skip_edges=(0, len(section) - 1))
    box(trim, x0, x1, RAISE - 0.02, RAISE, zd, 0.0, STONE, "stone", only=("+y",))      # the threshold
    if lod() == 2:
        box(wall, x0, x1, RAISE, top, zd - 0.01, zd, kt.FAR_GLASS, only=("+z",))
        return
    # Handrails along the steps' ends.
    for x in (x0 + 0.02, x1 - 0.02):
        kt.railing_run(trim, (x, risers * run - 0.05), (x, 0.05), 0.0, RAISE, 0.90, 0.6 if lod() == 0 else 2.0)
    # The doorway: a frame, a transom bar, the transom light.
    frame = 0.06
    door_top = RAISE + 2.62
    box(trim, x0, x0 + frame, RAISE, top, zd - 0.05, zd + 0.03, paint, "wood", only=("+z", "+x"))
    box(trim, x1 - frame, x1, RAISE, top, zd - 0.05, zd + 0.03, paint, "wood", only=("+z", "-x"))
    box(trim, x0, x1, door_top, door_top + 0.10, zd - 0.05, zd + 0.05, paint, "wood", only=("+z", "+y", "-y"),
        bevel=0.01)
    box(glass, x0 + frame, x1 - frame, door_top + 0.10, top, zd - 0.03, zd - 0.02, VISION, only=("+z",))
    for x in (W / 2,):
        box(trim, x - 0.025, x + 0.025, door_top + 0.10, top, zd - 0.04, zd + 0.01, paint, "wood",
            only=("+z", "-x", "+x"))
    leaf = (x1 - x0) / 2 - frame - 0.004
    door("PanelGlazedGreen", x0 + frame, RAISE + 0.005, zd, leaf, door_top - RAISE - 0.005, "left")
    door("PanelGlazedGreen", x1 - frame, RAISE + 0.005, zd, leaf, door_top - RAISE - 0.005, "right")


def cornice_profile():
    """The iron cornice's section (z out, y up) from the crown's floor line: an architrave, the
    frieze, a bed moulding, the corona's soffit and fascia, the cyma; back over the wall."""
    d = CROWN_DEPTH
    if lod() == 2:
        return [(0.0, 0.0), (0.06, 0.0), (0.06, 0.80), (d - 0.06, 0.95), (d, 1.12), (d, 1.30), (-WALL, 1.30),
                (-WALL, 1.22)]
    if lod() == 1:
        return [(0.0, 0.0), (0.10, 0.0), (0.10, 0.18), (0.06, 0.22), (0.06, 0.80), (0.14, 0.88), (d - 0.08, 0.94),
                (d - 0.08, 1.10), (d, 1.18), (d, 1.30), (-WALL, 1.30), (-WALL, 1.22)]
    return [(0.0, 0.0), (0.10, 0.0), (0.10, 0.08), (0.12, 0.09), (0.12, 0.17), (0.06, 0.22), (0.06, 0.78),
            (0.09, 0.80), (0.10, 0.84), (0.14, 0.88), (0.14, 0.91), (d - 0.08, 0.94), (d - 0.08, 1.06),
            (d - 0.05, 1.08), (d - 0.03, 1.12), (d, 1.18), (d, 1.26), (d - 0.02, 1.30), (-WALL, 1.30),
            (-WALL, 1.22)]


def crown_cornice(colour=CREAM):
    """The crowning cornice: scroll brackets over the columns (a half each side of the bay line)
    and two between them, modillions under the corona, raised frieze panels."""
    def build(wall, trim, glass):
        box(wall, 0.0, W, 0.0, 1.22, -WALL, 0.0, BRICK, only=("-z",), alpha=1.0)        # the parapet's roof side
        profile = cornice_profile()
        prism(trim, profile, 0.0, W, "x", colour, SKIN, caps=(False, False), skip_edges=(len(profile) - 1,))
        spots = [(0.008, 0.12), (W / 3 - 0.09, W / 3 + 0.09), (2 * W / 3 - 0.09, 2 * W / 3 + 0.09),
                 (W - 0.12, W - 0.008)]       # the edge brackets' scroll discs stay inside the bay
        if lod() == 2:
            for a, b in spots:
                box(trim, a, b, 0.22, 0.92, 0.06, 0.60, colour, SKIN, skip=("-z", "+y"))
            return
        for a, b in spots:
            console(trim, a, b, 0.18, 0.92, CROWN_DEPTH - 0.14, colour, SKIN)
        for start, end in ((0.12, W / 3 - 0.09), (W / 3 + 0.09, 2 * W / 3 - 0.09), (2 * W / 3 + 0.09, W - 0.12)):
            count = 3 if lod() == 0 else 2
            for i in range(count):
                x = start + (end - start) * (i + 0.5) / count - 0.035
                box(trim, x, x + 0.07, 0.86, 0.935, 0.14, CROWN_DEPTH - 0.12, colour, SKIN, skip=("+y", "-z"))
            if lod() == 0:
                a, b = start + 0.08, end - 0.08
                for x0, x1, y0, y1 in ((a, b, 0.32, 0.35), (a, b, 0.67, 0.70), (a, a + 0.03, 0.35, 0.67),
                                       (b - 0.03, b, 0.35, 0.67)):
                    box(trim, x0, x1, y0, y1, 0.06, 0.085, colour, SKIN, skip=("-z",))
                cx = (start + end) / 2                                                         # a rosette
                cylinder(trim, (cx, 0.51, 0.06), "z", 0.07, 0.03, 8, colour, SKIN)
        if lod() == 0:
            for i in range(30):                                                                # dentils
                x = 0.02 + i * (W - 0.04) / 30
                box(trim, x, x + 0.05, 0.17, 0.22, 0.06, 0.11, colour, SKIN, skip=("-z", "+y"))
    return build


def corner_outer(wall, trim, glass):
    """The front's corner: a painted iron pier (plain colour, the wall material's untextured
    faces), unit height."""
    box(wall, -0.24, 0.24, 0.0, 1.0, -0.24, 0.24, CREAM, skip=("-y",), alpha=0.0)


MODULE_PATH = "Assets/Buildings/Kits/CastIronLoft/Modules/"

MODULES = {
    "floor_window": (floor_window(CREAM, 2), "floor.window", F, MODULE_PATH, "Modules"),
    "floor_window__three_lights": (floor_window(CREAM, 3), "floor.window", F, MODULE_PATH, "Modules"),
    "floor_window__grey": (floor_window(GREY, 2, FRAME_GREEN), "floor.window", F, None, "Modules"),
    "floor_blind": (floor_blind, "floor.blind", F, MODULE_PATH, "Modules"),
    "ground_shop": (ground_shop("window"), "ground.shop", G, MODULE_PATH, "Modules"),
    "ground_shop__door": (ground_shop("door"), "ground.shop", G, None, "Modules"),
    "ground_shop__gate": (ground_shop("gate"), "ground.shop", G, None, "Modules"),
    "ground_shop__grey": (ground_shop("window", GREY, FRAME_GREEN), "ground.shop", G, None, "Modules"),
    "ground_entrance": (ground_entrance, "ground.entrance", G, MODULE_PATH, "Modules"),
    "ground_service": (kt.ground_service(BRICK), "ground.service", G, None, "Modules"),
    "crown_cornice": (crown_cornice(CREAM), "crown.cornice", C, MODULE_PATH, "Modules"),
    "crown_cornice__grey": (crown_cornice(GREY), "crown.cornice", C, None, "Modules"),
    "crown_corner": (kt.make_crown_corner(cornice_profile, CREAM, SKIN), "crown.corner", C, MODULE_PATH,
                     "Modules"),
    "corner_outer": (corner_outer, "corner.outer", 1.0, MODULE_PATH, "Modules"),
    "corner_inner": (kt.corner_inner, "corner.inner", 1.0, MODULE_PATH, "Modules"),
    "core_stair": (kt.core(), "core.stair", F, MODULE_PATH, "Modules"),
    "core_top": (kt.core(True), "core.top", F, MODULE_PATH, "Modules"),
}

SPEC = kt.KitSpec("Cast-iron loft (modelled)", "Assets/Buildings/Kits/CastIronLoft/kit.json", GRID, MODULES,
                  trim_only={"crown_corner"}, single_level={"floor_blind", "corner_outer", "corner_inner",
                                                            "core_stair", "core_top"},
                  blend="kit_castiron.blend")

if __name__ == "__main__":
    kt.model(SPEC)
