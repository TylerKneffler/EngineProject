"""Writes the benchmark tour into manhattan_apocalypse.scene (one-off authoring step; the result is
ordinary scene data, edited by hand in the editor afterwards).

The tour is a list of stops, each a path camera ("Tour <n> <name>", its PathCamera with tourOrder n and
tourFrames) on its own open SplinePath ("Tour <n> <name> path", linear, PathCameraPoint settings on its
points). GameBackendCapture --tour flies them in order; at each stop the run waits for the world around
the path's start to load with the camera held there, then counts tourFrames frames. Speeds are a person's
(walk 1.2-2 m/s, jog 3.5, run 5.5), so streaming is what a player on foot causes, not a fly-through.

  1 Palisades       outside the city: the cliff top across the Hudson from Midtown, walking out to the
                    edge facing the skyline (no buildings, open terrain, the whole city in view)
  2 Inwood          the city's outskirts: Dyckman St and Seaman Ave along Inwood Hill Park (low-rise,
                    park edge, the northern tip)
  3 Brownstone      an interior: in at a ruined Brownstone's front door on W 80 St, up its stair core
                    and a collapsed slab to floor 4, back down and out through the collapsed front
  4 Times Square    the main street: Broadway from W 47 St down through Times Square to W 42 St
  5 Midrise         an interior: a damaged concrete-frame midrise by Broadway and W 43 St, in at its
                    entrance and up its stairs (see MIDRISE)

Earlier versions wrote "Upper West Side walk" (the Brownstone plus avenue runs at up to 30 m/s); it is
removed. The Midtown loop stays the scene's own path camera.

Usage: python tools/apocalypse_bench_tour.py   (replaces the tour's objects when they exist)
"""
import bisect
import json
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

ROOT = Path(__file__).resolve().parents[1]
SCENE = ROOT / "Engine/Core/Assets/Scenes/Apocalypse/manhattan_apocalypse.scene"
BUILDINGS = ROOT / "Engine/Core/Assets/Apocalypse/Terrain/Manhattan/world.buildings"
AFTER = "Midtown loop"            # the tour's objects go after this one
OLD = ("Path camera Upper West Side walk", "Upper West Side walk")

WALK, BRISK, JOG, RUN = 1.5, 2.0, 3.5, 5.5     # m/s on foot
INDOOR, STAIR = 1.4, 1.2
EYE = 1.65                 # m above a floor
STREET_EYE = 1.7           # m above the ground outside
FPS = 60.0                 # tour cameras step speed / 60 m a frame (fixedFrameStep): every run renders the
                           # same poses; tourFrames covers the path's walking time at 60 frames a second


class Stop:
    def __init__(self, order, name):
        self.order, self.name = order, name
        self.points = []   # (x, y, z, settings)

    def add(self, x, y, z, **settings):
        self.points.append((x, y, z, settings))

    def ground(self, x, z, **settings):
        """A point outside, riding the ground (its stored height: the terrain's, for the editor)."""
        settings.setdefault("groundHeight", STREET_EYE)
        self.add(x, ground_height(x, z) + STREET_EYE, z, **settings)

    @property
    def camera_name(self):
        return f"Tour {self.order} {self.name}"

    @property
    def path_name(self):
        return f"Tour {self.order} {self.name} path"

    def length(self):
        p = self.points
        return sum(math.dist(p[i][:3], p[i + 1][:3]) for i in range(len(p) - 1))

    def seconds(self):
        """Walking time: the speed blends linearly between the points that set it (as PathCamera)."""
        knots, d = [], 0.0
        for i, (x, y, z, s) in enumerate(self.points):
            if i:
                d += math.dist(self.points[i - 1][:3], (x, y, z))
            if s.get("speed"):
                knots.append((d, s["speed"]))
        total, length, step, t = 0.0, d, 0.05, 0.0
        ds = [k[0] for k in knots]
        while t < length:
            i = bisect.bisect_right(ds, t)
            if i == 0:
                v = knots[0][1]
            elif i == len(knots):
                v = knots[-1][1]
            else:
                (a, va), (b, vb) = knots[i - 1], knots[i]
                v = va + (vb - va) * (t - a) / max(b - a, 1e-6)
            total += step / v
            t += step
        return total


_heights = None


def ground_height(x, z):
    global _heights
    if _heights is None:
        import apocalypse_ground_rule
        _heights = apocalypse_ground_rule.heights()
    import numpy as np
    return float(_heights.at(np.array([x]), np.array([z]), 128, 4)[0])


def lerp(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)


def offset(a, b, side):
    """The line a-b moved `side` metres to its right (walking from a to b; negative: left)."""
    dx, dz = b[0] - a[0], b[1] - a[1]
    n = math.hypot(dx, dz)
    # Right of the walking direction in the x-east, z-north frame.
    rx, rz = dz / n, -dx / n
    return (a[0] + rx * side, a[1] + rz * side), (b[0] + rx * side, b[1] + rz * side)


# --- 1 Palisades: outside the city ------------------------------------------------------------------

def palisades():
    s = Stop(1, "Palisades")
    # The cliff top's plateau (45-55 m) west of the edge (x -2700) opposite Midtown (x 300, z -3000):
    # a walk east out to the edge between the trees, picking up to a run in the open and slowing to
    # look across the river.
    line = route([(-2965.0, -2960.0), (-2726.0, -2972.0)])
    walk(s, line, [(0.0, dict(speed=WALK, lookAhead=20.0)), (8.0, dict(speed=WALK)),
                   (20.0, dict(speed=RUN, lookAhead=40.0)), (-44.0, dict(speed=RUN)),
                   (-26.0, dict(speed=WALK, lookAhead=120.0))])
    return s


# --- 2 Inwood: the outskirts ------------------------------------------------------------------------

DYCKMAN_BROADWAY = (-1163.9, 9770.3)
DYCKMAN_SEAMAN = (-1257.6, 9802.5)
SEAMAN = [(-1257.6, 9802.5), (-1213.8, 9935.9), (-1199.1, 9984.4), (-1183.7, 10041.6), (-1082.2, 10185.9)]


def inwood():
    s = Stop(2, "Inwood")
    # Dyckman St's north sidewalk (13.4 m roadway) west from Broadway to Seaman Ave, then Seaman Ave's
    # west sidewalk (the park side) north along Inwood Hill Park.
    a, b = offset(DYCKMAN_BROADWAY, DYCKMAN_SEAMAN, -9.0)
    ways = [lerp(a, b, 0.45), lerp(a, b, 0.9)]
    for p, q in zip(SEAMAN[:4], SEAMAN[1:4]):
        a, b = offset(p, q, -9.0)
        ways += [lerp(a, b, 0.1), lerp(a, b, 0.9)]
    line = route(ways[:-1] + [lerp(a, b, 0.6)])
    walk(s, line, [(0.0, dict(speed=WALK, lookAhead=12.0)), (8.0, dict(speed=WALK)),
                   (20.0, dict(speed=JOG, lookAhead=20.0)), (50.0, dict(speed=RUN, lookAhead=30.0)),
                   (-40.0, dict(speed=RUN)), (-25.0, dict(speed=WALK, lookAhead=12.0))])
    return s


# --- 3 Brownstone: an interior ----------------------------------------------------------------------

# Building 1031963's world matrix (column-major), as assembled (Brownstone, yaw 180 degrees).
BROWNSTONE = [-1.0, 0.0, 0.002, 0.0, 0.0, 1.0, 0.0, 0.0, -0.002, 0.0, -1.0, 0.0, -394.57, 23.623, -188.14, 1.0]
BROWNSTONE_CORE = (1.794, -6.35)  # the stair core's origin in the building frame (x, z); doorway at u 1.3, v 0
BROWNSTONE_MODULES = [(0.0, 0.844), (2.7, 0.844), (5.4, 1.0), (8.6, 1.0)]   # base, scale; floor 3 at 11.8


def to_world(m, x, y, z):
    return (m[0] * x + m[4] * y + m[8] * z + m[12],
            m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14])


class Building:
    """Points in a building's frame on a stop."""

    def __init__(self, stop, matrix, core, ground=0.36):
        self.stop, self.m, self.core_at, self.ground = stop, matrix, core, ground

    def inside(self, x, y, z, **settings):
        """At eye height over floor height y."""
        self.stop.add(*to_world(self.m, x, y + EYE, z), **settings)

    def outside(self, x, z, **settings):
        """On the ground outside (rides the ground)."""
        settings.setdefault("groundHeight", STREET_EYE)
        self.stop.add(*to_world(self.m, x, self.ground + STREET_EYE, z), **settings)

    def core(self, u, v, y, **settings):
        self.inside(self.core_at[0] + u, y, self.core_at[1] + v, **settings)

    def flight_up(self, base, k):
        """One core module up from its entry landing at `base` (scale k: storey height 3.2 k)."""
        self.core(0.7, -1.4, base)
        self.core(0.7, -3.85, base + 1.42 * k)
        self.core(0.75, -4.5, base + 1.6 * k)
        self.core(1.85, -4.5, base + 1.6 * k)
        self.core(1.9, -4.0, base + 1.6 * k)
        self.core(1.9, -1.75, base + 3.2 * k)
        self.core(1.3, -1.2, base + 3.2 * k)

    def flight_down(self, base, k):
        """One core module down to its entry landing at `base`, from the landing 3.2 k above it."""
        self.core(1.9, -1.75, base + 3.2 * k)
        self.core(1.9, -4.0, base + 1.6 * k)
        self.core(1.85, -4.5, base + 1.6 * k)
        self.core(0.75, -4.5, base + 1.6 * k)
        self.core(0.7, -3.85, base + 1.42 * k)
        self.core(0.7, -1.4, base)
        self.core(1.3, -1.2, base)


def brownstone():
    s = Stop(3, "Brownstone")
    b = Building(s, BROWNSTONE, BROWNSTONE_CORE)
    # The W 80 St sidewalk, west of the door, walking east.
    b.outside(9.0, 2.5, speed=WALK, lookAhead=8.0)
    b.outside(3.0, 2.5, speed=WALK, lookAhead=6.0)
    b.outside(1.05, 1.3, speed=INDOOR, lookAhead=3.0)
    # The front door (sill 1.6 m over the ground floor), the entrance landing, the steps down.
    b.inside(1.05, 1.6, 0.25, groundHeight=0.0, lookAhead=2.5)
    b.inside(1.05, 1.6, -1.35)
    b.inside(1.05, 0.18, -3.55)
    b.inside(1.2, 0.0, -4.2)
    # To the core's doorway and up its flights to floor 3.
    b.core(1.3, 0.75, 0.0)
    b.core(1.3, 0.0, 0.0, speed=STAIR)
    b.core(1.3, -0.75, 0.0)
    for base, k in BROWNSTONE_MODULES:
        b.flight_up(base, k)
    # Floor 3. The core ends here: core.top caps the stair well at floor 4, which is reached only by its
    # collapsed front slab (hinged at floor 4's broken edge, z -5.65, x 1.6 to 4.6; its foot on floor 3 at
    # z -1.46). Out of the core, along the slab's right side to the front, and up the slab.
    b.core(1.3, 0.0, 11.8, speed=INDOOR)
    b.core(1.3, 0.45, 11.8)
    b.inside(4.75, 11.8, -5.5)
    b.inside(4.75, 11.8, -1.0)
    b.inside(3.6, 11.8, -0.8, lookAhead=2.0)
    b.inside(3.1, 11.8, -1.2, speed=STAIR)
    b.inside(3.1, 11.75, -1.6)
    b.inside(3.1, 14.9, -5.75, speed=INDOOR, lookAhead=2.5)
    # Floor 4: the corridor beside the core to the back room, a turn there, and back down the slab.
    b.inside(3.6, 15.0, -6.0)
    b.inside(4.7, 15.0, -6.0)
    b.inside(5.15, 15.0, -6.35)
    b.inside(5.15, 15.0, -11.45)
    b.inside(4.4, 15.0, -13.6)
    b.inside(2.4, 15.0, -15.3)
    b.inside(1.4, 15.0, -14.2)
    b.inside(4.2, 15.0, -12.6)
    b.inside(5.15, 15.0, -11.45)
    b.inside(5.15, 15.0, -6.35)
    b.inside(4.7, 15.0, -6.0)
    b.inside(3.6, 15.0, -6.0)
    b.inside(3.1, 14.9, -5.75, speed=STAIR, lookAhead=2.0)
    b.inside(3.1, 11.75, -1.6)
    # Floor 3's open front (the collapsed facade): out to the broken edge, looking over the street.
    b.inside(3.1, 11.8, -1.0, speed=INDOOR)
    b.inside(4.0, 11.8, -0.6, lookAhead=12.0)
    b.inside(4.6, 11.8, -0.2)
    return s


# --- 4 Times Square: the main street ----------------------------------------------------------------

BROADWAY_W47 = (239.7, -2859.5)
BROADWAY_W42 = (335.9, -3260.6)


def times_square():
    s = Stop(4, "Times Square")
    # Broadway south from W 47 St through Times Square to W 43 St: a walk, a run through the square and
    # a walk again, picking its way between the wrecked cars across the cross streets (plan()).
    line = plan((250.0, -2872.0), (296.0, -3150.0), obstacles())
    walk(s, line, [(0.0, dict(speed=WALK, lookAhead=15.0)), (8.0, dict(speed=WALK)),
                   (20.0, dict(speed=RUN, lookAhead=30.0)), (-30.0, dict(speed=RUN)),
                   (-18.0, dict(speed=WALK, lookAhead=12.0))])
    return s


# --- 5 Midrise: an interior -------------------------------------------------------------------------

MIDRISE = "Building 1022612"   # ConcreteFrameMidrise, 8 floors, damaged; its front on W 43 St


def building_matrix(name):
    """A building record's world matrix (column-major), from the setting's building archive."""
    import building_archive as ba
    _, cells = ba.read(BUILDINGS)
    for (cx, cz), records in cells.items():
        for record in records:
            if record.get("name") == name:
                x, y, z = record["position"]
                yaw = float(record.get("yaw", 0.0))
                c, s = math.cos(yaw), math.sin(yaw)
                return [c, 0.0, -s, 0.0, 0.0, 1.0, 0.0, 0.0, s, 0.0, c, 0.0, cx * 128 + x, y, cz * 128 + z, 1.0]
    raise KeyError(name)


# Its placements (building frame) from a run with ENGINE_DUMP_BUILDINGS=<x,z,radius,file> (TEMP-DIAG in
# BuildingAssembly, removed after authoring): the stair core and the furniture each floor is planned around.
MIDRISE_DUMP = ROOT / ".local/apocalypse/route/tour1/dump.jsonl"
MIDRISE_SIZE = (18.2, 61.2)            # width (x), depth (-z)
MIDRISE_CORE = (6.385, -24.95)         # core.stair origin (yaw 0): 7 x 9 m (kit_glass core(False, 7, 9))
MIDRISE_STOREYS = [(0.0, 5.0), (5.0, 3.66), (8.66, 3.66)]   # floor height, storey height
MIDRISE_ENTRANCE = 10.62               # x of the entrance bay's centre (ground.entrance, column 3)
# Furniture a person walks round (floor kits' prop sizes, m); lower debris is walked over.
FURNITURE = {"Cubicle_L": (1.87, 1.84), "Reception_Curved": (3.35, 3.37), "Reception_White": (2.04, 0.77),
             "Copier": (1.06, 0.6), "Plant_Red_Pot": (0.83, 0.81), "Plant_Tall_White": (0.97, 0.99),
             "PaperCardboard_Pile": (1.64, 1.42), "Suitcase_Vintage": (1.65, 0.26), "Bench_Slat": (2.23, 0.69),
             "Vending_Snack": (0.96, 0.81)}


def midrise_furniture(floor_y):
    out = []
    data = json.loads(MIDRISE_DUMP.read_text(encoding="utf-8").splitlines()[0])
    for p in data["placements"]:
        name = p["role"].rsplit(".", 1)[-1]
        if p["role"].startswith("interior.") and name in FURNITURE and floor_y - 0.5 < p["p"][1] < floor_y + 1.5:
            w, d = FURNITURE[name]
            out.append((p["p"][0], p["p"][2], float(p["yaw"]), w / 2 + 0.3, d / 2 + 0.3))
    return out


def plan_floor(start, goal, floor_y, step=0.25):
    """plan() inside the midrise on one floor (building frame x, z): its walls (0.6 m in), the stair
    core (its doorway open) and the furniture kept out."""
    import numpy as np
    w, d = MIDRISE_SIZE
    x0, x1, z0, z1 = 0.0, w, -d, 0.0
    nx, nz = int((x1 - x0) / step) + 1, int((z1 - z0) / step) + 1
    xs, zs = np.meshgrid(x0 + np.arange(nx) * step, z0 + np.arange(nz) * step)
    blocked = (xs < 0.6) | (xs > w - 0.6) | (zs < -d + 0.6) | (zs > -0.6)
    cx, cz = MIDRISE_CORE
    blocked |= (xs > cx - 0.45) & (xs < cx + 7.45) & (zs < cz + 0.45) & (zs > cz - 9.45)
    blocked &= ~((abs(xs - (cx + 3.5)) < 0.3) & (zs < cz + 1.0) & (zs > cz - 1.0))   # its doorway
    for x, z, yaw, hw, hd in midrise_furniture(floor_y):
        c, s_ = math.cos(yaw), math.sin(yaw)
        u, v = (xs - x) * c - (zs - z) * s_, (xs - x) * s_ + (zs - z) * c
        blocked |= (abs(u) < hw) & (abs(v) < hd)
    return astar(blocked, x0, z0, step, start, goal)


def midrise():
    s = Stop(5, "Midrise")
    b = Building(s, building_matrix(MIDRISE), MIDRISE_CORE, ground=0.4)
    # W 43 St's north sidewalk from the west, to the entrance (the front's centre bay).
    start = to_world(b.m, 40.0, 0.0, 3.0)
    door = to_world(b.m, MIDRISE_ENTRANCE, 0.0, 2.2)
    line = route([(start[0], start[2]), (door[0], door[2])])
    walk(s, line, [(0.0, dict(speed=WALK, lookAhead=10.0)), (6.0, dict(speed=WALK)),
                   (14.0, dict(speed=JOG)), (-10.0, dict(speed=WALK, lookAhead=6.0)),
                   (-1.0, dict(speed=INDOOR, lookAhead=3.0))])
    # In through the entrance and across the lobby (round the reception desk) to the core's doorway.
    b.inside(MIDRISE_ENTRANCE, 0.0, 0.2, groundHeight=0.0, lookAhead=4.0)
    cx, cz = MIDRISE_CORE
    lobby = plan_floor((MIDRISE_ENTRANCE, -1.4), (cx + 3.5, cz + 1.1), 0.0)
    for x, z in lobby:
        b.inside(x, 0.0, z)
    # Up the core: each storey's two flights (out of its front landing up the left flight to the back
    # landing, round, up the right flight to the next front landing).
    T, L, cw, cd = 0.15, 1.2, 7.0, 9.0
    front, back, mid = -T - L, -cd + T + L, -cd + T + L / 2
    uL, uR = (T + cw / 2) / 2, (cw / 2 + cw - T) / 2
    run = front - back
    b.core(cw / 2, 0.3, 0.0, speed=STAIR, lookAhead=2.5)
    b.core(cw / 2, -T - L / 2, 0.0)
    for base, h in MIDRISE_STOREYS[:-1]:
        b.core(uL, front, base)
        b.core(uL, back + 0.35, base + h / 2 * (1 - 0.35 / run))
        b.core(uL, mid, base + h / 2)
        b.core(uR, mid, base + h / 2)
        b.core(uR, back + 0.35, base + h / 2 * (1 + 0.35 / run))
        b.core(uR, front, base + h)
        b.core(cw / 2, -T - L / 2, base + h)
    # Out on the top floor into the aisle between the core and the first cubicle row, along it past
    # the open office (its far end is closed by toppled furniture).
    top = MIDRISE_STOREYS[-1][0]
    b.core(cw / 2, 0.3, top, speed=INDOOR, lookAhead=3.0)
    office = plan_floor((cx + 3.5, cz + 1.1), (13.2, -23.9), top)
    for i, (x, z) in enumerate(office):
        b.inside(x, top, z, **({"lookAhead": 6.0, "speed": WALK} if i == len(office) - 1 else {}))
    return s


# --- scene ------------------------------------------------------------------------------------------

def point_xml(i, x, y, z, settings, indent):
    pad = " " * indent
    if settings:
        values = (("speed", settings.get("speed", 0.0)), ("lookAhead", settings.get("lookAhead", 0.0)),
                  ("groundHeight", settings.get("groundHeight", -1.0)))
        attrs = " ".join(f'PathCameraPoint.{k}="{v:g}"' for k, v in values)
        components = (f"{pad}  <components>\n{pad}    <components:PathCameraPoint {attrs} />\n"
                      f"{pad}  </components>\n")
    else:
        components = f"{pad}  <components />\n"
    return (f'{pad}<item name="Point {i}" enabled="true">\n'
            f"{pad}  <transform>\n"
            f'{pad}    <Transform.position _arrayEncoding="spaceSeparatedNumbers">{x:.3f} {y:.3f} {z:.3f}</Transform.position>\n'
            f'{pad}    <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>\n'
            f'{pad}    <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>\n'
            f"{pad}  </transform>\n"
            f"{components}"
            f"{pad}  <children />\n"
            f"{pad}</item>\n")


def stop_xml(stop, frames):
    start, look = stop.points[0], stop.points[1]
    first = stop.points[0][3]
    path_points = "".join(point_xml(i + 1, x, y, z, s, 8) for i, (x, y, z, s) in enumerate(stop.points))
    return (
        f'    <item name="{stop.camera_name}" enabled="true">\n'
        "      <transform>\n"
        f'        <Transform.position _arrayEncoding="spaceSeparatedNumbers">{start[0]:.3f} {start[1]:.3f} {start[2]:.3f}</Transform.position>\n'
        '        <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>\n'
        '        <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>\n'
        "      </transform>\n"
        "      <components>\n"
        '        <components:Camera Camera.active="false" Camera.useTransformRotation="false" Camera.fov="67" '
        'Camera.near="0.059999998658895493" Camera.far="30000" Camera.orthographic="false" Camera.orthographicSize="5">\n'
        f'          <Camera.target _arrayEncoding="spaceSeparatedNumbers">{look[0]:.3f} {look[1]:.3f} {look[2]:.3f}</Camera.target>\n'
        '          <Camera.up _arrayEncoding="spaceSeparatedNumbers">0 1 0</Camera.up>\n'
        "        </components:Camera>\n"
        f'        <components:PathCamera PathCamera.pathObjectName="{stop.path_name}" PathCamera.speed="{first.get("speed", WALK):g}" '
        'PathCamera.lookAhead="12" PathCamera.lookDown="0.05000000074505806" PathCamera.startDistance="0" '
        'PathCamera.loop="false" PathCamera.takeOverOnPlay="false" PathCamera.groundHeight="0" '
        f'PathCamera.fixedFrameStep="true" PathCamera.tourOrder="{stop.order}" PathCamera.tourFrames="{frames}" />\n'
        "      </components>\n"
        '      <children _arrayEncoding="spaceSeparatedNumbers" />\n'
        "    </item>\n"
        f'    <item name="{stop.path_name}" enabled="true" static="true">\n'
        "      <transform>\n"
        '        <Transform.position _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.position>\n'
        '        <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>\n'
        '        <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>\n'
        "      </transform>\n"
        "      <components>\n"
        '        <components:SplinePath SplinePath.interpolation="0" SplinePath.closed="false" SplinePath.tension="0" '
        'SplinePath.arcLengthSamplesPerSegment="16" SplinePath.includeDisabledPoints="false" />\n'
        "      </components>\n"
        "      <children>\n"
        f"{path_points}"
        "      </children>\n"
        "    </item>\n")


def remove_item(text, name):
    start = text.find(f'\n    <item name="{name}"')
    if start < 0:
        return text
    end = text.find("\n    </item>\n", start)
    return text[:start] + text[end + len("\n    </item>"):]


def remove_tour(text):
    for name in OLD:
        text = remove_item(text, name)
    while True:
        start = text.find('\n    <item name="Tour ')
        if start < 0:
            return text
        name = text[start + len('\n    <item name="'):text.find('"', start + len('\n    <item name="'))]
        text = remove_item(text, name)


def check_clear(stop, indoor_names=()):
    """Outdoor points (riding the ground) and the legs between them must stay out of buildings."""
    import shapely
    import apocalypse_ruin_rule as ruin
    global _footprints
    if "_footprints" not in globals():
        _footprints = shapely.STRtree(ruin.footprints(BUILDINGS, 128, 128, shapely, margin=0.3))
    hits = []
    p = stop.points
    for i in range(len(p) - 1):
        if p[i][3].get("groundHeight", 0) <= 0 or p[i + 1][3].get("groundHeight", -1) == 0:
            continue
        leg = shapely.LineString([(p[i][0], p[i][2]), (p[i + 1][0], p[i + 1][2])])
        if len(_footprints.query(leg, predicate="intersects")):
            hits.append(i + 1)
    return hits


# Cars and other road kit items are laid out by the engine (RoadKit) at load, not stored: their feet come
# from a run with ENGINE_DUMP_ROADKIT=<file> (TEMP-DIAG, removed after authoring; lines
# "item|x|y|z|ax|az", the local x axis being the vehicle's width). Each is kept out as a capsule along its
# length: (x, z, length direction, half the length between the caps' centres, radius).
ROADKIT_DUMP = ROOT / ".local/apocalypse/route/tour1/roadkit.txt"
LONG = ("Bus", "Truck", "Ambulance", "Van_Postal")
# Posts along the streets (road kit items) and the object archive's trunks and street structures, kept
# out as discs of this radius (m).
POSTS = {"Street light", "Traffic signal", "Stop sign", "Street name sign", "Hydrant", "Litter basket",
         "Bus stop sign"}
OBJECTS = ROOT / "Engine/Core/Assets/Apocalypse/Terrain/Manhattan/world.objects"
PROP_LAYERS = {"Street trees": 0.9, "Park trees": 0.9, "Overgrowth trees": 0.9, "Outskirts forest": 0.9,
               "Street furniture": 0.7, "Street structures": 1.4}


_vehicles = None


def obstacles():
    global _vehicles
    if _vehicles is not None:
        return _vehicles
    _vehicles = []
    if not ROADKIT_DUMP.exists():
        return []
    import json as _json
    kit = _json.loads((ROOT / "Engine/Core/Assets/Apocalypse/Roads/road_kit.json").read_text(encoding="utf-8"))
    names = list(kit["items"])
    car_names = set(names[names.index("Ambulance_A"):names.index("TrashBag")]) | {"RoadBarrier_A", "RoadBarrier_B"}
    out = {}
    for line in ROADKIT_DUMP.read_text(encoding="utf-8").splitlines():
        item, x, y, z, ax, az = line.split("|")
        if item in car_names:
            half = 4.6 if item.startswith(LONG) else 1.3
            n = math.hypot(float(ax), float(az)) or 1.0
            out[(round(float(x), 1), round(float(z), 1))] = (float(az) / n, -float(ax) / n, half, 1.6)
        elif item in POSTS:
            out[(round(float(x), 1), round(float(z), 1))] = (1.0, 0.0, 0.0, 0.7)
    # Trunks and street structures from the object archive (cell frames; trees and furniture).
    import terrain_object_archive as toa
    _, _, cells = toa.read(OBJECTS)
    for (cx, cz), layers in cells.items():
        for name, placements, _ in layers:
            radius = PROP_LAYERS.get(name)
            if radius:
                for placement in placements:
                    x, _, z = placement[1]
                    out[(round(cx * 128 + x, 1), round(cz * 128 + z, 1))] = (1.0, 0.0, 0.0, radius)
    _vehicles = [(x, z, dx, dz, half, r) for (x, z), (dx, dz, half, r) in out.items()]
    return _vehicles


def segment_distance(px, pz, ax, az, bx, bz):
    dx, dz = bx - ax, bz - az
    t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / (dx * dx + dz * dz or 1e-9)))
    return math.hypot(ax + dx * t - px, az + dz * t - pz)


def plan(start, goal, cars, margin=1.0, step=0.5, pad=40.0):
    """A walkable line from start to goal (x, z): A* on a `step` grid kept `margin` m from building
    footprints and out of the vehicles' reach (obstacles()), then shortened to the fewest straight legs
    that stay clear. Returns the corner points."""
    import numpy as np
    import shapely
    import apocalypse_ruin_rule as ruin
    x0, x1 = min(start[0], goal[0]) - pad, max(start[0], goal[0]) + pad
    z0, z1 = min(start[1], goal[1]) - pad, max(start[1], goal[1]) + pad
    nx, nz = int((x1 - x0) / step) + 1, int((z1 - z0) / step) + 1
    blocked = np.zeros((nz, nx), bool)
    area = shapely.box(x0, z0, x1, z1)
    xs, zs = np.meshgrid(x0 + np.arange(nx) * step, z0 + np.arange(nz) * step)
    for shape in ruin.footprints(BUILDINGS, 128, 128, shapely, margin=margin):
        if shape.intersects(area):
            blocked |= shapely.contains_xy(shape, xs, zs)
    for x, z, dx, dz, half, r in cars:
        if x0 - 8 < x < x1 + 8 and z0 - 8 < z < z1 + 8:
            # Distance from each grid point to the capsule's axis.
            t = np.clip((xs - x) * dx + (zs - z) * dz, -half, half)
            blocked |= (xs - x - dx * t) ** 2 + (zs - z - dz * t) ** 2 < r * r
    return astar(blocked, x0, z0, step, start, goal)


def astar(blocked, x0, z0, step, start, goal):
    """The fewest straight legs from start to goal (x, z) through a blocked grid (rows z, columns x)."""
    import heapq
    nz, nx = blocked.shape
    cell = lambda p: (int(round((p[1] - z0) / step)), int(round((p[0] - x0) / step)))
    import numpy as np
    free = np.argwhere(~blocked)

    def nearest_free(c):
        """A blocked end moves to the nearest free cell (a waypoint beside a parked car)."""
        if not blocked[c]:
            return c
        k = int(np.argmin((free[:, 0] - c[0]) ** 2 + (free[:, 1] - c[1]) ** 2))
        return (int(free[k][0]), int(free[k][1]))
    s, g = nearest_free(cell(start)), nearest_free(cell(goal))
    moves = [(-1, 0, 1.0), (1, 0, 1.0), (0, -1, 1.0), (0, 1, 1.0),
             (-1, -1, 1.414), (-1, 1, 1.414), (1, -1, 1.414), (1, 1, 1.414)]
    best, came, heap = {s: 0.0}, {}, [(0.0, s)]
    while heap:
        _, c = heapq.heappop(heap)
        if c == g:
            break
        for dz, dx, w in moves:
            n = (c[0] + dz, c[1] + dx)
            if not (0 <= n[0] < nz and 0 <= n[1] < nx) or blocked[n]:
                continue
            cost = best[c] + w
            if cost < best.get(n, 1e18):
                best[n], came[n] = cost, c
                heapq.heappush(heap, (cost + math.hypot(n[0] - g[0], n[1] - g[1]), n))
    if g not in came:
        raise RuntimeError(f"no clear way from {start} to {goal}")
    cells = [g]
    while cells[-1] != s:
        cells.append(came[cells[-1]])
    cells.reverse()

    def clear(a, b):
        n = int(max(abs(a[0] - b[0]), abs(a[1] - b[1]))) * 2 + 1
        return all(not blocked[int(round(a[0] + (b[0] - a[0]) * t / n)), int(round(a[1] + (b[1] - a[1]) * t / n))]
                   for t in range(n + 1))
    corners, i = [cells[0]], 0
    while i < len(cells) - 1:
        j = len(cells) - 1
        while j > i + 1 and not clear(cells[i], cells[j]):
            j -= 1
        corners.append(cells[j])
        i = j
    return [(x0 + c[1] * step, z0 + c[0] * step) for c in corners]


def route(ways):
    """plan() from each waypoint to the next, joined."""
    line = []
    for a, b in zip(ways, ways[1:]):
        leg = plan(a, b, obstacles())
        line += leg if not line else leg[1:]
    return line


def along(points, distance):
    """The point `distance` m along a polyline (x, z), and the index of the leg it is on."""
    for i, (a, b) in enumerate(zip(points, points[1:])):
        leg = math.dist(a, b)
        if distance <= leg:
            return lerp(a, b, distance / max(leg, 1e-6)), i
        distance -= leg
    return points[-1], len(points) - 2


def walk(stop, points, plan_speeds):
    """Ground points along a polyline: its corners plus a point at each (distance, settings) of
    plan_speeds (negative distance: from the end), in order."""
    total = sum(math.dist(a, b) for a, b in zip(points, points[1:]))
    marks = sorted(((d if d >= 0 else total + d), settings) for d, settings in plan_speeds)
    out, done = [], 0.0
    corners = [(0.0, points[0], {})]
    d = 0.0
    for a, b in zip(points, points[1:]):
        d += math.dist(a, b)
        corners.append((d, b, {}))
    for d, settings in marks:
        corners.append((d, along(points, d)[0], settings))
    corners.sort(key=lambda c: c[0])
    for d, (x, z), settings in corners:
        if out and d - out[-1][0] < 0.3:
            out[-1][2].update(settings)
            continue
        out.append([d, (x, z), dict(settings)])
    for d, (x, z), settings in out:
        stop.ground(x, z, **settings)


def check_cars(stop, cars):
    """Points whose leg to the next passes within a vehicle's reach."""
    hits = []
    p = stop.points
    for i in range(len(p) - 1):
        if p[i][3].get("groundHeight", 0) <= 0 and p[i + 1][3].get("groundHeight", 0) <= 0:
            continue   # indoors
        ax, az, bx, bz = p[i][0], p[i][2], p[i + 1][0], p[i + 1][2]
        for x, z, dx, dz, half, r in cars:
            if min(ax, bx) - 8 < x < max(ax, bx) + 8 and min(az, bz) - 8 < z < max(az, bz) + 8:
                # Sample the leg against the capsule (legs are short).
                n = max(2, int(math.dist((ax, az), (bx, bz)) / 0.25))
                if any(segment_distance(ax + (bx - ax) * k / n, az + (bz - az) * k / n,
                                        x - dx * half, z - dz * half, x + dx * half, z + dz * half) < r * 0.95
                       for k in range(n + 1)):
                    hits.append((i + 1, round(x, 1), round(z, 1)))
    return hits


def main():
    stops = [s for s in (palisades(), inwood(), brownstone(), times_square(), midrise()) if s]
    text = remove_tour(SCENE.read_text(encoding="utf-8"))
    start = text.find(f'\n    <item name="{AFTER}"')
    end = text.find("\n    </item>\n", start) + len("\n    </item>\n")
    xml = ""
    cars = obstacles()
    for stop in stops:
        seconds = stop.seconds()
        frames = int(round(seconds * FPS / 100.0)) * 100
        hits = check_clear(stop) if stop.order not in (3, 5) else []
        near = check_cars(stop, cars)
        print(f"{stop.camera_name}: {len(stop.points)} points, {stop.length():.0f} m, {seconds:.0f} s on foot, "
              f"tourFrames {frames}" + (f"; legs into buildings after points {hits}" if hits else "")
              + (f"; legs within reach of cars, posts or trunks (point, x, z): {near}" if near else ""))
        xml += stop_xml(stop, frames)
    text = text[:end] + xml + text[end:]
    SCENE.write_text(text, encoding="utf-8", newline="\r\n")   # the scene keeps CRLF


if __name__ == "__main__":
    main()
