"""The modelled brownstone row-house kit (run by tools/apocalypse_kits.py Brownstone).

Run: blender --background --python tools/blender/kit_brownstone.py -- <job.json>

An Italianate New York brownstone (references: .local/reference-images/kits/Brownstone): a
rusticated garden level, a high stoop with cast-iron railings to the parlour floor's round-arched
doorway under a hood on scroll consoles, tall windows with eared surrounds, sills on brackets and
cornice hoods, a deep bracketed wood cornice; iron areaway railings at the sidewalk. Garden-level
shops (a storefront where the stoop was, common on the avenues) for the ground floor set.

On the generated kit's grid and module names (Engine/Core/Assets/Buildings/Kits/Brownstone/kit.json,
tools/building_kit.py brownstone()): bay 2.1, ground 5.4 (garden level and parlour floor, the
parlour 1.6 above the street), floor 3.2, crown 0.9, wall 0.35. Primitives, the trim sheet, the
levels and the export are tools/blender/kit_tenement.py's (imported as the library); the doors are
door objects (tools/blender/kit_doors.py).
"""

import math
import sys
from pathlib import Path

from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import kit_tenement as kt  # noqa: E402
kt.FACE = (0.07, 0.038, 0.026)        # the shopfront's wall (kit_tenement.shop_front): brownstone
from kit_tenement import add, box, beam, cylinder, prism, wall_body, window  # noqa: E402
from kit_parts import arch_opening, arch_ring, archivolt, console, iron_fence, oriented  # noqa: E402

W, G, F, C = 2.1, 5.4, 3.2, 0.9
RAISE = 1.6
WALL = 0.35
GRID = {"bay": W, "ground": G, "floor": F, "crown": C, "firstFloorRaise": RAISE, "wall": WALL,
        "crownDepth": 0.6, "pierHalf": 0.2}

STONE = (0.07, 0.038, 0.026)         # the brownstone face (sRGB about 108 76 59, the references)
STONE_TRIM = (0.062, 0.033, 0.023)      # surrounds, hoods, sills (a shade darker, less weathered)
STONE_DARK = (0.052, 0.028, 0.02)      # the rusticated garden level
STEP = (0.06, 0.033, 0.023)
FRAME_DARK = (0.05, 0.038, 0.03)
FRAME_WHITE = (0.70, 0.69, 0.64)
CORNICE_BROWN = (0.11, 0.065, 0.045)
CORNICE_BLACK = (0.04, 0.038, 0.036)
IRON = kt.IRON
VISION = kt.VISION
PLASTER = kt.PLASTER
REVEAL = 0.13


def lod():
    return kt.LOD


# --- pieces ------------------------------------------------------------------------------------

def sashes(trim, glass, x0, x1, y0, y1, frame, muntins, zf=-REVEAL):
    """A box frame and its two sashes in the opening (the tenement's window without its stone)."""
    fw = 0.05
    box(trim, x0, x0 + fw, y0, y1, zf - 0.09, zf, frame, "wood", only=("+z", "+x"))
    box(trim, x1 - fw, x1, y0, y1, zf - 0.09, zf, frame, "wood", only=("+z", "-x"))
    box(trim, x0 + fw, x1 - fw, y1 - fw, y1, zf - 0.09, zf, frame, "wood", only=("+z", "-y"))
    box(trim, x0 + fw, x1 - fw, y0, y0 + 0.04, zf - 0.09, zf + 0.02, frame, "wood", only=("+z", "+y", "-x", "+x"))
    ix0, ix1, iy0, iy1 = x0 + fw, x1 - fw, y0 + 0.04, y1 - fw
    middle = (iy0 + iy1) / 2
    kt.sash(trim, glass, ix0, ix1, middle - 0.0175, iy1, zf - 0.02, frame, 0.035, 0.05, muntins, under=True)
    kt.sash(trim, glass, ix0, ix1, iy0, middle + 0.0175, zf - 0.055, frame, 0.075, 0.035, muntins, over=True)


def surround(trim, x0, x1, y0, y1, colour=STONE_TRIM, band=0.10, proud=0.035, ears=True):
    """An architrave round the opening: a flat band, eared at its head (it steps out past the
    jambs a little below the top), its edge chamfered at LOD 0."""
    bevel = 0.008
    box(trim, x0 - band, x0, y0, y1, 0.0, proud, colour, "stone", skip=("-z", "-y", "+y"), bevel=bevel)
    box(trim, x1, x1 + band, y0, y1, 0.0, proud, colour, "stone", skip=("-z", "-y", "+y"), bevel=bevel)
    box(trim, x0 - band, x1 + band, y1, y1 + band, 0.0, proud, colour, "stone", skip=("-z",), bevel=bevel)
    if ears and lod() == 0:
        for a, b in ((x0 - band - 0.05, x0 - band), (x1 + band, x1 + band + 0.05)):
            box(trim, a, b, y1 - 0.12, y1 + band, 0.0, proud, colour, "stone", skip=("-z",), bevel=bevel)


def sill(trim, x0, x1, y0, colour=STONE_TRIM, brackets=True):
    """A projecting sill (a slab with a drip) on two small brackets."""
    prism(trim, [(0.0, y0 - 0.09), (0.085, y0 - 0.09), (0.10, y0 - 0.07), (0.10, y0 - 0.02), (0.0, y0 + 0.002)],
          x0 - 0.16, x1 + 0.16, "x", colour, "stone", skip_edges=(4,))
    box(trim, x0, x1, y0 - 0.03, y0 + 0.002, -REVEAL, 0.0, colour, "stone", only=("+y",))
    if brackets and lod() < 2:
        for x in (x0 - 0.12, x1 + 0.02):
            bracket = [(0.0, y0 - 0.30), (0.03, y0 - 0.30), (0.08, y0 - 0.17), (0.08, y0 - 0.09), (0.0, y0 - 0.09)]
            prism(trim, bracket, x, x + 0.10, "x", colour, "stone", skip_edges=(4,), bevel=0.006)


def hood(trim, x0, x1, y, colour=STONE_TRIM, depth=0.20, consoles=True):
    """A cornice hood over an opening: a frieze and a moulded cap, on two consoles."""
    a, b = x0 - 0.16, x1 + 0.16
    box(trim, a + 0.04, b - 0.04, y, y + 0.17, 0.0, 0.06, colour, "stone", skip=("-z",), bevel=0.008)
    cap = ([(0.0, y + 0.17), (depth * 0.6, y + 0.17), (depth * 0.6, y + 0.20), (depth * 0.8, y + 0.22),
            (depth, y + 0.26), (depth, y + 0.30), (0.0, y + 0.33)] if lod() == 0 else
           [(0.0, y + 0.17), (depth, y + 0.22), (depth, y + 0.30), (0.0, y + 0.33)])
    prism(trim, cap, a, b, "x", colour, "stone", skip_edges=(len(cap) - 1,))
    if consoles and lod() < 2:
        for c0 in (a, b - 0.08):
            console(trim, c0, c0 + 0.08, y - 0.30, y + 0.17, 0.11, colour)


def rusticated(trim, x0, x1, y0, y1, courses, colour=STONE_DARK, holes=()):
    """Rusticated courses proud of the wall, chamfered (V-jointed), stopping at `holes` (x0, x1,
    y0, y1 to keep clear)."""
    if lod() == 2:
        return
    step = (y1 - y0) / courses
    for k in range(courses):
        c0, c1 = y0 + k * step + 0.012, y0 + (k + 1) * step - 0.012
        spans = [(x0, x1)]
        for h0, h1, v0, v1 in holes:
            if c1 > v0 and c0 < v1:
                spans = [s for span in spans for s in ((span[0], min(span[1], h0)), (max(span[0], h1), span[1]))
                         if s[1] - s[0] > 0.02]
        for a, b in spans:
            box(trim, a, b, c0, c1, 0.0, 0.035, colour, "stone", skip=("-z",) if lod() == 0 else ("-z", "-x", "+x"),
                bevel=0.012)


# --- modules -----------------------------------------------------------------------------------

def floor_window(frame=FRAME_DARK, muntins=(2, 1), hooded=True):
    """An upper-floor bay: a tall window in an eared surround, a sill on brackets, a cornice hood
    on consoles (or a plain lintel)."""
    x0, x1, y0, y1 = 0.55, 1.55, 0.75, 2.70

    def build(wall, trim, glass):
        wall_body(wall, W, F, [(x0, x1, y0, y1)], colour=STONE, reveal=REVEAL)
        if lod() == 2:
            box(wall, x0, x1, y0, y1, -0.03, -0.015, kt.FAR_GLASS, only=("+z",))
            box(wall, x0 - 0.16, x1 + 0.16, y0 - 0.09, y0, 0.0, 0.10, STONE_TRIM, skip=("-z",))
            box(wall, x0 - 0.16, x1 + 0.16, y1, y1 + 0.33, 0.0, 0.16 if hooded else 0.05, STONE_TRIM, skip=("-z",))
            return
        sashes(trim, glass, x0, x1, y0, y1, frame, muntins)
        sill(trim, x0, x1, y0)
        if hooded:
            surround(trim, x0, x1, y0, y1 - 0.0)
            hood(trim, x0, x1, y1 + 0.10)
        else:
            box(trim, x0 - 0.09, x1 + 0.09, y1, y1 + 0.24, 0.0, 0.045, STONE_TRIM, "stone", skip=("-z",), bevel=0.008)
            box(trim, x0 - 0.11, x1 + 0.11, y1 + 0.24, y1 + 0.30, 0.0, 0.08, STONE_TRIM, "stone", skip=("-z",),
                bevel=0.008)
    return build


def floor_blind(wall, trim, glass):
    wall_body(wall, W, F, [], colour=STONE)


def garden_base(wall, trim, holes=()):
    """The garden level's face: rusticated courses to the water table, the water table (a moulded
    band course at the parlour floor line)."""
    if lod() == 2:
        box(wall, 0.0, W, 0.0, RAISE - 0.08, 0.0, 0.035, STONE_DARK, only=("+z", "+y"))
        box(wall, 0.0, W, RAISE - 0.08, RAISE + 0.04, 0.0, 0.07, STONE_TRIM, only=("+z", "+y", "-y"))
        return
    rusticated(trim, 0.0, W, 0.0, RAISE - 0.08, 4, holes=holes)
    band = ([(0.0, RAISE - 0.08), (0.05, RAISE - 0.08), (0.07, RAISE - 0.05), (0.07, RAISE), (0.05, RAISE + 0.02),
             (0.05, RAISE + 0.04), (0.0, RAISE + 0.04)] if lod() == 0 else
            [(0.0, RAISE - 0.08), (0.07, RAISE - 0.06), (0.07, RAISE + 0.04), (0.0, RAISE + 0.04)])
    prism(trim, band, 0.0, W, "x", STONE_TRIM, "stone", caps=(False, False), skip_edges=(len(band) - 1,))


AREAWAY = 1.75        # m out from the facade: the areaway railing along the sidewalk


def ground_window(wall, trim, glass):
    """A row house's plain ground bay: a barred garden window in the rusticated base, the tall
    parlour window over it (surround, sill on brackets, hood), the areaway railing."""
    gx0, gx1, gy0, gy1 = 0.62, 1.48, 0.38, 1.28
    px0, px1, py0, py1 = 0.55, 1.55, 2.05, 4.65
    wall_body(wall, W, G, [(gx0, gx1, gy0, gy1), (px0, px1, py0, py1)], colour=STONE, reveal=REVEAL)
    garden_base(wall, trim, holes=[(gx0 - 0.08, gx1 + 0.08, gy0 - 0.08, gy1 + 0.08)])
    if lod() == 2:
        for x0, x1, y0, y1 in ((gx0, gx1, gy0, gy1), (px0, px1, py0, py1)):
            box(wall, x0, x1, y0, y1, -0.03, -0.015, kt.FAR_GLASS, only=("+z",))
        box(wall, px0 - 0.16, px1 + 0.16, py1 + 0.10, py1 + 0.43, 0.0, 0.16, STONE_TRIM, skip=("-z",))
        iron_fence(trim, 0.0, W, AREAWAY, posts=False)
        return
    sashes(trim, glass, gx0, gx1, gy0, gy1, FRAME_DARK, (2, 1))
    surround(trim, gx0, gx1, gy0, gy1, STONE_TRIM, band=0.08, proud=0.045, ears=False)
    box(trim, gx0 - 0.08, gx1 + 0.08, gy0 - 0.08, gy0, 0.0, 0.045, STONE_TRIM, "stone", skip=("-z",))
    for i in range(7 if lod() == 0 else 4):                    # the window's iron grille
        x = gx0 + 0.06 + (gx1 - gx0 - 0.12) * i / (6 if lod() == 0 else 3)
        box(trim, x - 0.009, x + 0.009, gy0, gy1, 0.05, 0.068, IRON, "iron", skip=("-y", "+y"))
    for y in (gy0 + 0.12, gy1 - 0.12):
        box(trim, gx0 - 0.02, gx1 + 0.02, y - 0.012, y + 0.012, 0.068, 0.08, IRON, "iron", skip=("-x", "+x"))
    sashes(trim, glass, px0, px1, py0, py1, FRAME_DARK, (2, 1))
    sill(trim, px0, px1, py0)
    surround(trim, px0, px1, py0, py1)
    hood(trim, px0, px1, py1 + 0.10)
    iron_fence(trim, 0.0, W, AREAWAY, posts=False)


def railing_end(wall, trim, glass, height=1.05):
    """The areaway railing's return at the end of a row's run (ground.railingEnd, put by the
    assembler at each end of a street front whose end bay carries the railing): from the facade
    out to the run in the plane x = 0, a post at the wall and a corner post where it meets the run."""
    z0, z1 = 0.04, AREAWAY
    for y, size in ((0.10, 0.03), (height - 0.10, 0.03)):
        box(trim, -0.015, 0.015, y - size / 2, y + size / 2, z0, z1, IRON, "iron", skip=("-z", "+z"))
    if lod() < 2:
        count = max(1, round((z1 - z0) / (0.115 if lod() == 0 else 0.23)))
        for i in range(count):
            z = z0 + (z1 - z0) * (i + 0.5) / count
            box(trim, -0.008, 0.008, 0.0, height - 0.02, z - 0.008, z + 0.008, IRON, "iron", skip=("-y", "+y"))
            if lod() == 0:
                cylinder(trim, (0.0, height - 0.02, z), "y", 0.018, 0.08, 4, IRON, "iron", radius_top=0.0,
                         caps=(True, False))
    for z in (z0 + 0.03, z1):
        box(trim, -0.03, 0.03, 0.0, height + 0.05, z - 0.03, z + 0.03, IRON, "iron", skip=("-y",))
        if lod() == 0:
            cylinder(trim, (0.0, height + 0.05, z), "y", 0.035, 0.07, 8, IRON, "iron", radius_top=0.0,
                     caps=(True, False))


def ground_entrance(wall, trim, glass):
    """The stoop bay: nine steps between stone cheek walls with cast-iron railings and newels up to
    the parlour floor's round-arched doorway (pilasters, an archivolt with a keystone, a hood on
    scroll consoles), a fanlight over the doors; the doors are door objects (PanelGlazedOak)."""
    x0, x1 = 0.45, 1.65
    r = (x1 - x0) / 2
    spring = 4.15
    top = spring + r
    cx = (x0 + x1) / 2
    zd = -0.22
    n = 12 if lod() == 0 else 6
    # The doorway's reveals: stone to the door frame (its threshold too), plaster behind it.
    wall_body(wall, W, G, [(x0, x1, RAISE, top)], colour=STONE, reveal=-zd)
    arch_opening(wall, x0, x1, spring, WALL, STONE, top, n)
    garden_base(wall, trim)
    # The stoop.
    risers, run, landing = 9, 0.28, 0.80
    rise = RAISE / risers
    front = landing + (risers - 1) * run
    sx0, sx1 = 0.40, 1.70
    section = [(0.0, 0.0), (front, 0.0)]
    for k in range(risers):
        z = front - k * run
        y = rise * (k + 1)
        section += [(z, y - 0.04), (z + 0.025, y - 0.035), (z + 0.025, y)] if lod() == 0 else [(z, y)]
        section.append((z - run, y) if k < risers - 1 else (0.0, y))
    prism(trim, section, sx0, sx1, "x", STEP, "stone", caps=(False, False), skip_edges=(0, len(section) - 1))
    # Cheek walls: their tops follow the steps, a pedestal at the foot.
    lift = 0.30
    foot = front + 0.12
    cheek = [(0.0, 0.0), (foot, 0.0), (foot, 0.95), (foot - 0.42, 0.95), (foot - 0.42, rise * 2 + lift),
             (landing, RAISE + lift), (0.0, RAISE + lift)]
    for a, b in ((0.25, sx0), (sx1, 1.85)):
        prism(trim, cheek, a, b, "x", STONE_TRIM, "stone", skip_edges=(0, len(cheek) - 1), bevel=0.012)
        if lod() == 0:   # the pedestal's cap
            box(trim, a - 0.02, b + 0.02, 0.95, 1.00, foot - 0.44, foot + 0.02, STONE_TRIM, "stone", bevel=0.008)
        centre = (a + b) / 2
        kt.railing_run(trim, (centre, foot - 0.45), (centre, landing), rise * 2 + lift, RAISE + lift, 0.88, 0.12)
        kt.railing_run(trim, (centre, landing), (centre, 0.04), RAISE + lift, RAISE + lift, 0.88, 0.12)
        # The newel on the pedestal: a square cast-iron post, a cap and an urn.
        nz = foot - 0.21
        box(trim, centre - 0.05, centre + 0.05, 1.00, 1.75, nz - 0.05, nz + 0.05, IRON, "iron", skip=("-y",),
            bevel=0.008)
        if lod() < 2:
            box(trim, centre - 0.07, centre + 0.07, 1.75, 1.80, nz - 0.07, nz + 0.07, IRON, "iron", bevel=0.01)
            cylinder(trim, (centre, 1.80, nz), "y", 0.06, 0.16, 10 if lod() == 0 else 6, IRON, "iron", radius_top=0.035)
            if lod() == 0:
                box(trim, centre - 0.07, centre + 0.07, 1.00, 1.08, nz - 0.07, nz + 0.07, IRON, "iron", skip=("-y",))
                cylinder(trim, (centre, 1.96, nz), "y", 0.045, 0.06, 10, IRON, "iron", radius_top=0.0)
        if lod() == 2:
            continue
        # The areaway railing either side of the stoop, back to the cheek wall.
        if a < 0.3:
            iron_fence(trim, 0.0, a, AREAWAY)
        else:
            iron_fence(trim, b, W, AREAWAY)
    if lod() == 2:
        box(wall, x0, x1, RAISE, top, -0.25, -0.24, kt.FAR_GLASS, only=("+z",))
        box(wall, 0.12, 1.98, 4.95, 5.30, 0.0, 0.30, STONE_TRIM, skip=("-z",))
        return
    # The surround: pilasters on plinths with capitals, the archivolt and its keystone.
    for a, b in ((0.27, x0), (x1, 1.83)):
        box(trim, a, b, RAISE, spring + 0.10, 0.0, 0.09, STONE_TRIM, "stone", skip=("-z", "-y", "+y"), bevel=0.01)
        if lod() == 0:
            box(trim, a - 0.02, b + 0.02, RAISE, RAISE + 0.30, 0.0, 0.11, STONE_TRIM, "stone", skip=("-z", "-y"),
                bevel=0.01)
            box(trim, a - 0.02, b + 0.02, spring - 0.06, spring + 0.10, 0.0, 0.11, STONE_TRIM, "stone", skip=("-z",),
                bevel=0.01)
    archivolt(trim, x0, x1, spring, 0.14, 0.06, STONE_TRIM, n)
    box(trim, cx - 0.08, cx + 0.08, top - 0.05, top + 0.22, 0.0, 0.10, STONE_TRIM, "stone", skip=("-z",), bevel=0.01)
    # Scroll consoles over the pilasters carrying the hood.
    for a in (0.24, 1.70):
        console(trim, a, a + 0.16, spring + 0.10, 4.95, 0.28, STONE_TRIM)
    cap = ([(0.0, 4.95), (0.30, 4.95), (0.30, 5.06), (0.33, 5.09), (0.36, 5.15), (0.36, 5.22), (0.0, 5.30)]
           if lod() == 0 else [(0.0, 4.95), (0.30, 4.95), (0.36, 5.15), (0.36, 5.22), (0.0, 5.30)])
    prism(trim, cap, 0.12, 1.98, "x", STONE_TRIM, "stone", skip_edges=(len(cap) - 1,))
    # The doorway: a frame, a transom bar at the arch's spring, a fanlight with radial bars.
    frame = 0.05
    box(trim, x0, x0 + frame, RAISE, spring, zd - 0.05, zd + 0.03, FRAME_DARK, "wood", only=("+z", "+x"))
    box(trim, x1 - frame, x1, RAISE, spring, zd - 0.05, zd + 0.03, FRAME_DARK, "wood", only=("+z", "-x"))
    box(trim, x0, x1, spring, spring + 0.07, zd - 0.05, zd + 0.04, FRAME_DARK, "wood", only=("+z", "+y", "-y"))
    fan = [(cx, spring + 0.07, zd - 0.03)]
    angles = arch_ring(n)
    rf = r - 0.04
    fan += [(cx + rf * math.cos(a), spring + 0.07 + (rf - 0.07) * math.sin(a), zd - 0.03) for a in angles]
    add(glass, fan, oriented(fan, [[0, i + 1, i + 2] for i in range(len(angles) - 1)], (0, 0, 1)), VISION,
        smooth=False)
    ring = [(cx + (rf + k * 0.04) * math.cos(a), spring + 0.07 + (rf - 0.07 + k * 0.04) * math.sin(a))
            for k in (0, 1) for a in angles]
    m = len(angles)
    verts = [(x, y, zd + 0.02) for x, y in ring]
    add(trim, verts, oriented(verts, [[i, i + 1, m + i + 1, m + i] for i in range(m - 1)], (0, 0, 1)), FRAME_DARK,
        "wood")
    if lod() == 0:
        for a in (math.radians(45), math.radians(90), math.radians(135)):
            p = (cx + rf * math.cos(a), spring + 0.07 + (rf - 0.07) * math.sin(a), zd - 0.02)
            beam(trim, (cx, spring + 0.07, zd - 0.02), p, 0.02, 0.02, FRAME_DARK, "wood", up=(0, 0, 1))
    leaf = (x1 - x0) / 2 - frame - 0.004
    kt.door("PanelGlazedOak", x0 + frame, RAISE + 0.01, zd, leaf, spring - RAISE - 0.01, "left")
    kt.door("PanelGlazedOak", x1 - frame, RAISE + 0.01, zd, leaf, spring - RAISE - 0.01, "right")


def ground_shop(sign, paint, kind="window", door_type="ShopDoorBlack"):
    """A garden-level shop (the stoop gone, a storefront at the street): the tenement's shopfront
    (iron pilasters, bulkhead, display glass, transom, sign band, cornice) on this bay, a window
    over it in the parlour floor's wall, the water table at the parlour floor line."""
    upper = (0.55, 1.55, 3.80, 4.95, FRAME_DARK, STONE_TRIM)    # the window over it (kit_tenement.ground_shop)
    shop = kt.ground_shop(sign, paint, kind, door_type, upper)

    def build(wall, trim, glass):
        shop(wall, trim, glass)
        if lod() < 2:
            box(trim, 0.0, W, 3.36, 3.44, 0.0, 0.05, STONE_TRIM, "stone", skip=("-z",))
    return build


def cornice_profile():
    """The bracketed cornice's section (z out, y up) from the crown's floor line: an architrave
    band, the frieze, a bed moulding, the corona's soffit and fascia, the cap; back over the wall."""
    if lod() == 2:
        return [(0.0, 0.0), (0.03, 0.0), (0.03, 0.58), (0.52, 0.64), (0.60, 0.80), (0.60, 0.90), (-WALL, 0.90),
                (-WALL, 0.84)]
    if lod() == 1:
        return [(0.0, 0.0), (0.05, 0.0), (0.05, 0.06), (0.025, 0.08), (0.025, 0.54), (0.10, 0.62), (0.54, 0.64),
                (0.54, 0.76), (0.60, 0.82), (0.60, 0.90), (-WALL, 0.90), (-WALL, 0.84)]
    return [(0.0, 0.0), (0.05, 0.0), (0.05, 0.05), (0.025, 0.08), (0.025, 0.53), (0.05, 0.55), (0.06, 0.58),
            (0.10, 0.61), (0.10, 0.63), (0.54, 0.64), (0.54, 0.75), (0.56, 0.76), (0.57, 0.79), (0.60, 0.83),
            (0.60, 0.88), (0.58, 0.90), (-WALL, 0.90), (-WALL, 0.84)]


def crown_cornice(colour=CORNICE_BROWN):
    """The Italianate cornice: paired scroll brackets at the bay lines and one in the middle of the
    bay, modillions under the corona between them, panels in the frieze."""
    def build(wall, trim, glass):
        box(wall, 0.0, W, 0.0, 0.84, -WALL, 0.0, STONE, only=("-z",), alpha=1.0)     # the parapet's roof side
        profile = cornice_profile()
        prism(trim, profile, 0.0, W, "x", colour, "wood", caps=(False, False), skip_edges=(len(profile) - 1,))
        if lod() == 2:
            for x in (0.06, W / 2 - 0.08, W - 0.22):
                box(trim, x, x + 0.16, 0.08, 0.64, 0.025, 0.40, colour, "wood", skip=("-z", "+y"))
            return
        bracket = ([(0.025, 0.06), (0.10, 0.06), (0.13, 0.10), (0.12, 0.20), (0.15, 0.30), (0.24, 0.40),
                    (0.38, 0.48), (0.50, 0.55), (0.52, 0.60), (0.52, 0.64), (0.025, 0.64)] if lod() == 0 else
                   [(0.025, 0.06), (0.12, 0.06), (0.14, 0.30), (0.50, 0.55), (0.52, 0.64), (0.025, 0.64)])
        for x in (0.06, W / 2 - 0.08, W - 0.22):
            prism(trim, bracket, x, x + 0.16, "x", colour, "wood", skip_edges=(len(bracket) - 1,))
            if lod() == 0:
                for side, length in ((x - 0.006, 0.006), (x + 0.16, 0.006)):
                    cylinder(trim, (side, 0.17, 0.12), "x", 0.07, length, 10, colour, "wood",
                             caps=(side < x, side >= x + 0.16))
                box(trim, x + 0.05, x + 0.11, 0.24, 0.52, 0.13, 0.15, colour, "wood", skip=("-z",))     # its rib
        # Modillions under the corona between the brackets.
        for start, end in ((0.22, W / 2 - 0.08), (W / 2 + 0.08, W - 0.22)):
            count = 3
            for i in range(count):
                x = start + (end - start) * (i + 0.5) / count - 0.03
                box(trim, x, x + 0.06, 0.58, 0.635, 0.10, 0.48, colour, "wood", skip=("+y", "-z"))
        if lod() == 0:
            # Frieze panels between the brackets: a raised frame round each.
            for a, b in ((0.30, W / 2 - 0.16), (W / 2 + 0.16, W - 0.30)):
                for x0, x1, y0, y1 in ((a, b, 0.16, 0.18), (a, b, 0.44, 0.46), (a, a + 0.02, 0.18, 0.44),
                                       (b - 0.02, b, 0.18, 0.44)):
                    box(trim, x0, x1, y0, y1, 0.025, 0.045, colour, "wood", skip=("-z",))
            # Dentils under the bed moulding.
            for i in range(26):
                x = 0.02 + i * (W - 0.04) / 26
                box(trim, x, x + 0.04, 0.49, 0.53, 0.025, 0.05, colour, "wood", skip=("-z", "+y"))
    return build


def corner_outer(wall, trim, glass):
    box(wall, -0.2, 0.2, 0.0, 1.0, -0.2, 0.2, STONE, skip=("-y",), alpha=1.0)


MODULE_PATH = "Assets/Buildings/Kits/Brownstone/Modules/"
SIGN_GREEN, SIGN_RED, SIGN_BLUE = kt.SIGN_GREEN, kt.SIGN_RED, kt.SIGN_BLUE

MODULES = {
    "floor_window": (floor_window(FRAME_DARK, (2, 1)), "floor.window", F, MODULE_PATH, "Modules"),
    "floor_window__plain_lintel": (floor_window(FRAME_DARK, (1, 1), hooded=False), "floor.window", F, MODULE_PATH,
                                   "Modules"),
    "floor_window__white_sash": (floor_window(FRAME_WHITE, (2, 1)), "floor.window", F, None, "Modules"),
    "floor_blind": (floor_blind, "floor.blind", F, MODULE_PATH, "Modules"),
    "ground_window": (ground_window, "ground.window", G, MODULE_PATH, "Modules"),
    "ground_entrance": (ground_entrance, "ground.entrance", G, MODULE_PATH, "Modules"),
    # The garden-level door at grade (the parlour floor stands 1.6 m up).
    "ground_service": (kt.ground_service(STONE, sill=0.15), "ground.service", G, None, "Modules"),
    "railing_end": (railing_end, "ground.railingEnd", G, None, "Modules"),
    "ground_shop": (ground_shop(SIGN_GREEN, kt.SHOP_PAINT), "ground.shop", G, None, "Modules"),
    "ground_shop__red_sign": (ground_shop(SIGN_RED, (0.20, 0.07, 0.05)), "ground.shop", G, None, "Modules"),
    "ground_shop__door": (ground_shop(SIGN_BLUE, (0.07, 0.09, 0.16), "door"), "ground.shop", G, None, "Modules"),
    "ground_shop__gate": (ground_shop(SIGN_RED, (0.20, 0.07, 0.05), "gate"), "ground.shop", G, None, "Modules"),
    "crown_cornice": (crown_cornice(CORNICE_BROWN), "crown.cornice", C, MODULE_PATH, "Modules"),
    "crown_cornice__black": (crown_cornice(CORNICE_BLACK), "crown.cornice", C, MODULE_PATH, "Modules"),
    "crown_corner": (kt.make_crown_corner(cornice_profile, CORNICE_BROWN, "wood"), "crown.corner", C, MODULE_PATH,
                     "Modules"),
    "corner_outer": (corner_outer, "corner.outer", 1.0, MODULE_PATH, "Modules"),
    "corner_inner": (kt.corner_inner, "corner.inner", 1.0, MODULE_PATH, "Modules"),
    "core_stair": (kt.core(), "core.stair", F, MODULE_PATH, "Modules"),
    "core_top": (kt.core(True), "core.top", F, MODULE_PATH, "Modules"),
}

SPEC = kt.KitSpec("Brownstone row house (modelled)", "Assets/Buildings/Kits/Brownstone/kit.json", GRID, MODULES,
                  trim_only={"crown_corner", "railing_end"}, single_level={"floor_blind", "corner_outer", "corner_inner",
                                                            "core_stair", "core_top"},
                  blend="kit_brownstone.blend")

if __name__ == "__main__":
    kt.model(SPEC)
