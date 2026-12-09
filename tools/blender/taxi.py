"""The abandoned city's taxi, modelled in Blender (.claude/rules/modelling-assets.md).

A full-size American sedan of the 1998-2011 pattern that made up most of New York's
taxi fleet (after the Ford Crown Victoria: 5.39 m long, 1.96 m wide without mirrors,
1.44 m high, 2.91 m wheelbase, 225/60R16 tyres on black steel wheels), without brand
marks. References: .local/reference-images/vehicles/taxi/ (sources.md there).

Run: blender --background --python tools/blender/taxi.py -- [--preview]
Writes .local/apocalypse/blender/taxi.blend and, with --preview, renders of it there
from the references' angles.
"""

import math
import sys
from pathlib import Path

import bmesh
import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
import vehicle_lib as vl  # noqa: E402

LENGTH, HALF, WHEELBASE = 5.385, 0.98, 2.913
NOSE, TAIL = LENGTH / 2, -LENGTH / 2
FRONT_AXLE = NOSE - 1.07
REAR_AXLE = FRONT_AXLE - WHEELBASE
TYRE_RADIUS, TYRE_WIDTH, TRACK_FACE = 0.338, 0.225, 0.915      # TRACK_FACE: x of the tyre's outer face
ARCH = 0.40
WELL = 0.62                 # |x| of a wheel well's inner wall

# The body's stations, tail to nose: y, floor, half width, belt (the deck, the window
# sills, the hood's edge), top (the roof inside the cabin, else the deck or hood crown),
# half width at the top, and whether the station is in the cabin.
STATIONS = [
    (TAIL, 0.40, 0.88, 0.975, 1.00, 0.78, False),      # 0  tail face
    (-2.64, 0.34, 0.945, 1.005, 1.045, 0.83, False),   # 1
    (-2.25, 0.27, 0.965, 1.01, 1.06, 0.85, False),     # 2
    (-1.72, 0.22, 0.98, 1.01, 1.065, 0.855, False),    # 3  behind the rear wheel
    (-1.50, 0.22, 0.98, 1.005, 1.065, 0.855, False),   # 4  rear window's base
    (-1.02, 0.21, 0.98, 0.995, 1.42, 0.725, True),     # 5  roof's rear edge
    (-0.95, 0.21, 0.98, 0.995, 1.435, 0.73, True),     # 6  rear door's fixed quarter light
    (-0.71, 0.21, 0.98, 0.99, 1.442, 0.733, True),     # 7  its divider
    (-0.675, 0.21, 0.98, 0.99, 1.442, 0.733, True),    # 8
    (-0.13, 0.21, 0.98, 0.985, 1.445, 0.735, True),    # 9  B pillar
    (-0.05, 0.21, 0.98, 0.985, 1.445, 0.735, True),    # 10
    (0.47, 0.21, 0.98, 0.985, 1.43, 0.725, True),      # 11 windshield's top
    (1.10, 0.21, 0.978, 0.99, 1.035, 0.85, False),     # 12 cowl: windshield's base
    (1.62, 0.22, 0.975, 0.965, 1.00, 0.83, False),     # 13 front axle
    (2.15, 0.25, 0.965, 0.925, 0.955, 0.81, False),    # 14
    (2.58, 0.33, 0.94, 0.885, 0.905, 0.78, False),     # 15
    (NOSE, 0.40, 0.86, 0.84, 0.86, 0.70, False),       # 16 nose face
]
# Glass, as station intervals: the side glass runs on down the windshield's rake (the
# front door's window follows the A pillar).
REAR_WINDOW, WINDSHIELD = (4, 5), (11, 12)
SIDE_GLASS = ((6, 7), (8, 9), (10, 11), (11, 12))
HOOD_EDGE, TRUNK_EDGE = 0.83, 0.80      # |x| of the hood's and the trunk lid's side seams


def ring(floor, w, belt, top, wr, cabin):
    waist = floor + 0.45 * (belt - floor)
    points = [(0.0, floor), (w - 0.12, floor), (w - 0.02, floor + 0.09), (w, waist), (w - 0.012, belt - 0.07),
              (w - 0.045, belt)]
    if cabin:
        points += [(wr, top - 0.075), (wr - 0.11, top - 0.012), (wr * 0.5, top + 0.012), (0.0, top + 0.02)]
    else:
        points += [(w - 0.11, belt + (top - belt) * 0.7), (w - 0.24, top - 0.004), (w * 0.5, top + 0.01),
                   (0.0, top + 0.015)]
    return points


def both(make):
    """make(side) for the right (+1) and left (-1): the two objects."""
    return [make(1), make(-1)]


def build():
    vl.reset()
    paint = vl.material("Paint", (0.83, 0.47, 0.02), 0.35)
    glass = vl.material("Glass", (0.05, 0.07, 0.07), 0.08, 0.0, 0.35)
    dark = vl.material("Underside", (0.02, 0.02, 0.02), 0.9)
    trim = vl.material("InteriorTrim", (0.11, 0.11, 0.12), 0.8)
    rubber = vl.material("Rubber", (0.015, 0.015, 0.015), 0.7)
    tyre = vl.material("Tyre", (0.02, 0.02, 0.02), 0.85)
    steel = vl.material("Chrome", (0.75, 0.76, 0.78), 0.2, 1.0)
    black = vl.material("BlackPaint", (0.012, 0.012, 0.013), 0.45)
    plastic = vl.material("BlackPlastic", (0.02, 0.02, 0.021), 0.6)
    lens = vl.material("Lens", (0.78, 0.80, 0.82), 0.12)
    amber = vl.material("Amber", (0.85, 0.35, 0.03), 0.2)
    red = vl.material("TailLens", (0.45, 0.02, 0.02), 0.2)
    white = vl.material("White", (0.80, 0.80, 0.76), 0.5)
    vinyl = vl.material("Vinyl", (0.03, 0.03, 0.032), 0.55)
    carpet = vl.material("Carpet", (0.035, 0.035, 0.04), 0.95)
    dash = vl.material("Dash", (0.05, 0.05, 0.055), 0.6)
    opaque, clear = [], []

    # --- the body shell ---------------------------------------------------------
    def face_material(i, j):
        if j == 0:
            return 2
        if j == 5 and (i, i + 1) in SIDE_GLASS:
            return 1
        if j in (7, 8) and (i, i + 1) in (REAR_WINDOW, WINDSHIELD):
            return 1
        return 0

    creases = {("ring", 5): 0.6, ("ring", 6): 0.5, ("ring", 7): 0.35, ("ring", 2): 0.45, ("ring", 3): 0.2,
               ("station", 0): 0.85, ("station", len(STATIONS) - 1): 0.85}
    for i in (4, 5, 6, 7, 8, 9, 10, 11, 12):
        creases[("station", i)] = 0.7
    stations = [(y, ring(*rest)) for y, *rest in STATIONS]
    body = vl.loft("Body", stations, [paint, glass, dark, trim, rubber, rubber], face_material, creases)
    clear.append(vl.separate_material(body, 1, "Glazing"))

    # Panel gaps, cut from the outer skin: doors, hood, trunk lid, bumper covers.
    gap = 0.0045
    side = lambda low, high: (lambda p: abs(p.x) > 0.5 and low <= p.z <= high)
    cuts = [
        ((0, 1.03, 0), (0, 1, 0), side(0.27, 0.99)),                                     # front door, front edge
        ((0, -0.09, 0), (0, 1, 0), side(0.27, 0.99)),                                    # between the doors
        ((0, -1.08, 0), (0, 1, 0), side(0.70, 0.99)),                                    # rear door, rear edge
        ((0, 0, 0.285), (0, 0, 1), lambda p: abs(p.x) > 0.5 and -1.0 <= p.y <= 1.03),    # door bottoms
        ((0, 1.085, 0), (0, 1, 0), lambda p: abs(p.x) < HOOD_EDGE and p.z > 0.95),       # hood, rear edge
        ((0, 2.60, 0), (0, 1, 0), lambda p: abs(p.x) < HOOD_EDGE and p.z > 0.86),        # hood, front edge
        ((0, -1.53, 0), (0, 1, 0), lambda p: abs(p.x) < TRUNK_EDGE and p.z > 1.0),       # trunk lid, front edge
        ((0, 0, 0.62), (0, 0, 1), lambda p: p.y > 2.25),                                 # front bumper cover
        ((0, 2.25, 0), (0, 1, 0), lambda p: abs(p.x) > 0.5 and 0.3 < p.z < 0.62),
        ((0, 0, 0.64), (0, 0, 1), lambda p: p.y < -2.2),                                 # rear bumper cover
        ((0, -2.2, 0), (0, 1, 0), lambda p: abs(p.x) > 0.5 and 0.3 < p.z < 0.64),
    ]
    for sign in (1, -1):
        cuts.append(((sign * HOOD_EDGE, 0, 0), (1, 0, 0), lambda p: 1.085 <= p.y <= 2.60 and p.z > 0.85))
        cuts.append(((sign * TRUNK_EDGE, 0, 0), (1, 0, 0), lambda p: p.y <= -1.53 and p.z > 0.95))
    seams = [vl.seam(body, point, normal, keep, gap, rubber) for point, normal, keep in cuts]
    opaque += [s for s in seams if s]

    shell = body.modifiers.new("Solidify", "SOLIDIFY")
    shell.thickness, shell.offset = 0.03, -1.0
    shell.material_offset, shell.material_offset_rim = 3, 4
    vl.apply_modifiers(body)
    vl.cut(body, [vl.cylinder_x("ArchCut", ARCH, s * 0.55, s * 1.3, y, TYRE_RADIUS)
                  for y in (FRONT_AXLE, REAR_AXLE) for s in (1, -1)])
    vl.shade_smooth(body)
    opaque.append(body)

    # --- wheels and their wells -------------------------------------------------
    r = TYRE_RADIUS
    profile = [(0.0, 0.03, 1), (0.055, 0.03, 1), (0.062, 0.045, 3), (0.085, 0.06, 3), (0.19, 0.05, 3),
               (0.20, 0.012, 3), (0.215, 0.0, 0), (0.29, -0.012, 0), (0.325, 0.02, 0), (r, 0.05, 0),
               (r, TYRE_WIDTH - 0.05, 0), (0.325, TYRE_WIDTH - 0.02, 0), (0.29, TYRE_WIDTH + 0.012, 0),
               (0.215, TYRE_WIDTH, 2), (0.0, TYRE_WIDTH, 2)]
    for name, y in (("Front", FRONT_AXLE), ("Rear", REAR_AXLE)):
        wheel = vl.lathe_x(f"Wheel{name}", profile, TRACK_FACE, y, r, 40, [tyre, steel, dark, black])
        vl.shade_smooth(wheel, 30)
        opaque += [wheel, vl.mirrored_copy(wheel)]
        # The well: a drum over the wheel, seen from inside.
        well = vl.cylinder_x(f"Well{name}", ARCH + 0.004, WELL, 0.962, y, r, 24, dark)
        bm = bmesh.new()
        bm.from_mesh(well.data)
        # Open toward the wheel's face, and only the part above the floor.
        bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.calc_center_median().x > 0.95], context="FACES")
        bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], plane_co=(0, 0, 0.23),
                               plane_no=(0, 0, 1), clear_inner=True)
        bmesh.ops.reverse_faces(bm, faces=bm.faces[:])
        bm.to_mesh(well.data)
        bm.free()
        opaque += [well, vl.mirrored_copy(well)]

    # --- nose -------------------------------------------------------------------
    opaque.append(vl.box("BumperFront", (-0.935, NOSE - 0.26, 0.29), (0.935, NOSE + 0.05, 0.61), paint, 0.05, 4))
    opaque.append(vl.box("IntakeFront", (-0.55, NOSE + 0.03, 0.335), (0.55, NOSE + 0.055, 0.39), plastic, 0.01))
    opaque.append(vl.box("PlateFront", (-0.16, NOSE + 0.05, 0.42), (0.16, NOSE + 0.058, 0.56), white))
    opaque.append(vl.box("Grille", (-0.37, NOSE - 0.06, 0.635), (0.37, NOSE + 0.022, 0.845), plastic, 0.035, 3))
    opaque.append(vl.box("GrilleMesh", (-0.31, NOSE - 0.02, 0.665), (0.31, NOSE + 0.026, 0.815), dark, 0.02, 2))
    opaque += both(lambda s: vl.box("Headlight", (s * 0.40, NOSE - 0.08, 0.665), (s * 0.80, NOSE + 0.018, 0.825),
                                    lens, 0.025, 3))
    opaque += both(lambda s: vl.box("Indicator", (s * 0.72, NOSE - 0.15, 0.67), (s * 0.895, NOSE - 0.004, 0.815),
                                    amber, 0.03, 3))
    # --- tail -------------------------------------------------------------------
    opaque.append(vl.box("BumperRear", (-0.94, TAIL - 0.05, 0.31), (0.94, TAIL + 0.26, 0.63), paint, 0.05, 4))
    opaque += both(lambda s: vl.box("RubStrip", (s * 0.62, TAIL - 0.06, 0.44), (s * 0.955, TAIL - 0.02, 0.49),
                                    plastic, 0.01))
    opaque.append(vl.box("TailPanel", (-0.62, TAIL - 0.012, 0.79), (0.62, TAIL + 0.05, 0.955), plastic, 0.01))
    opaque.append(vl.box("PlateRear", (-0.16, TAIL - 0.02, 0.80), (0.16, TAIL + 0.03, 0.94), white))
    opaque += both(lambda s: vl.box("ReverseLamp", (s * 0.20, TAIL - 0.018, 0.80), (s * 0.40, TAIL + 0.03, 0.94),
                                    lens, 0.01))
    opaque += both(lambda s: vl.box("TailLamp", (s * 0.60, TAIL - 0.02, 0.775), (s * 0.925, TAIL + 0.12, 0.99),
                                    red, 0.035, 3))
    # --- sides ------------------------------------------------------------------
    opaque += both(lambda s: vl.box("Mirror", (s * 1.00, 0.86, 1.005), (s * 1.20, 0.975, 1.135), plastic, 0.03, 3))
    opaque += both(lambda s: vl.box("MirrorStalk", (s * 0.93, 0.90, 1.00), (s * 1.02, 0.96, 1.05), plastic, 0.01))
    for y in (0.0, -1.04):
        opaque += both(lambda s: vl.box("Handle", (s * 0.972, y, 0.895), (s * 0.992, y + 0.14, 0.93), plastic, 0.008))
    # --- the roof light: a dark base and a white wedge -------------------------------
    opaque.append(vl.box("RoofLightBase", (-0.50, -0.04, 1.455), (0.50, 0.22, 1.515), plastic, 0.012))
    wedge = vl.box("RoofLight", (-0.47, -0.02, 1.515), (0.47, 0.20, 1.74), white, 0.012)
    vl.taper(wedge, 1.6, 0.72, 0.35, (0.0, 0.09))
    opaque.append(wedge)

    # --- interior ---------------------------------------------------------------
    opaque.append(vl.box("Floor", (-0.90, REAR_AXLE + ARCH + 0.02, 0.215), (0.90, 1.12, 0.27), carpet))
    opaque.append(vl.box("FloorRear", (-WELL + 0.02, -1.56, 0.215), (WELL - 0.02, REAR_AXLE + ARCH + 0.02, 0.27),
                         carpet))
    opaque.append(vl.box("Firewall", (-0.92, 0.98, 0.27), (0.92, 1.12, 0.64), dash))
    opaque.append(vl.box("Dashboard", (-0.91, 0.68, 0.62), (0.91, 1.13, 0.985), dash, 0.06, 4))
    opaque.append(vl.box("Binnacle", (-0.62, 0.60, 0.92), (-0.16, 0.80, 1.035), dash, 0.035, 3))
    opaque.append(vl.box("Console", (-0.13, 0.30, 0.27), (0.13, 0.75, 0.52), dash, 0.03, 2))
    opaque.append(vl.torus("SteeringWheel", 0.19, 0.017, (-0.39, 0.50, 0.905), (math.radians(65), 0, 0), vinyl))
    opaque.append(vl.box("SteeringHub", (-0.47, 0.49, 0.865), (-0.31, 0.56, 0.945), vinyl, 0.025, 3))
    opaque.append(vl.box("SteeringColumn", (-0.425, 0.52, 0.85), (-0.355, 0.76, 0.92), dash, 0.01))

    def seat(s):
        cushion = vl.box("SeatCushion", (s * 0.10, 0.02, 0.27), (s * 0.80, 0.56, 0.50), vinyl, 0.06, 4)
        back = vl.box("SeatBack", (s * 0.12, -0.10, 0.44), (s * 0.78, 0.06, 1.08), vinyl, 0.06, 4)
        vl.tilt(back, 14, (0.0, 0.44))
        rest = vl.box("Headrest", (s * 0.32, -0.30, 1.09), (s * 0.58, -0.19, 1.29), vinyl, 0.04, 3)
        return vl.join([cushion, back, rest], "FrontSeat")
    opaque += both(seat)
    # The taxi's partition: a panel behind the front seats, clear above the belt.
    opaque.append(vl.box("Partition", (-0.88, -0.40, 0.27), (0.88, -0.36, 0.99), dash))
    clear.append(vl.box("PartitionGlass", (-0.80, -0.385, 0.99), (0.80, -0.375, 1.40), glass))
    # The rear bench narrows between the wheel wells.
    opaque.append(vl.box("RearCushion", (-0.76, REAR_AXLE + ARCH + 0.02, 0.27), (0.76, -0.56, 0.50), vinyl, 0.06, 4))
    opaque.append(vl.box("RearCushionBack", (-0.59, -1.24, 0.27), (0.59, REAR_AXLE + ARCH + 0.08, 0.50), vinyl,
                         0.05, 3))
    rear = vl.box("RearBack", (-0.59, -1.38, 0.44), (0.59, -1.21, 1.03), vinyl, 0.06, 4)
    vl.tilt(rear, 20, (-1.21, 0.44))
    opaque.append(rear)
    opaque.append(vl.box("ParcelShelf", (-0.82, -1.62, 0.985), (0.82, -1.40, 1.01), dash))

    for obj in opaque + clear:
        if obj is not body and obj.name != "Glazing":
            vl.shade_smooth(obj, 35)
    print(f"taxi: {vl.triangles(opaque)} opaque and {vl.triangles(clear)} glass triangles in "
          f"{len(opaque) + len(clear)} pieces")
    return vl.join(opaque, "Taxi"), vl.join(clear, "TaxiGlass")


def main():
    arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    build()
    vl.WORK.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(vl.WORK / "taxi.blend"))
    if "--preview" in arguments:
        vl.preview(str(vl.WORK / "taxi"), [
            ("front", (3.6, 7.2, 1.75), (0, 0.6, 0.75)), ("side", (9.5, -0.2, 1.3), (0, -0.2, 0.75)),
            ("rear", (0.9, -8.5, 1.9), (0, 0, 0.8)), ("rear_quarter", (5.2, -5.6, 1.6), (0, -0.4, 0.75)),
            ("interior", (2.3, 0.9, 1.45), (0, 0.1, 0.85))])


if __name__ == "__main__":
    main()
