"""A road tunnel's bore as volume terrain edits, as the engine makes it: a Python copy of
RoadTunnels::BoreEdits (Engine/Core/Components/Terrain/Roads/RoadTunnels.cpp; the editor's
"Bore tunnels" on the terrain's RoadTunnels). Scene generators use it where the engine is not
running (tools/apocalypse_test_scene.py, tools/apocalypse_tunnels.py); change both together.

  bore_edits(points, heights, half_width, span, ground=None, roof=None, **settings) -> [edit dicts]

points: the road's centre line (x, z) in the terrain manager's space, heights: the road's
height at each point, half_width: its lanes' half width, span: (from, to) metres along it
under ground, ground(x, z) -> top surface height (for the open cuts at its entrances),
roof: (from, to) its roofed part (Road.tunnelRoofs; None: all of it), an open trench either side.
Settings as RoadTunnels' properties (defaults the same). Each edit: shape ("box" or "capsule"),
subtract, a, b (box: centre, half extents; capsule: ends), radius (box: rounding), yaw, blend,
detail. to_cells() splits them by owning cell (the centre of their bounds) into cell space.
"""

import math

import numpy as np

DEFAULTS = {"clearance": 4.8, "crown_rise": 0.0, "catwalk_side": 1, "catwalk_width": 0.9,
            "curb_width": 0.3, "bore_margin": 1.6, "box_section": 12.0, "round_bore": True,
            "cut_widening": 0.6, "bore_detail": 2, "entrance_frame": 1.2, "trench_wall": 0.6}


def bore_edits(points, heights, half_width, span, ground=None, roof=None, **settings):
    o = dict(DEFAULTS, **settings)
    pts = np.asarray(points, dtype=np.float64)
    hs = np.asarray(heights, dtype=np.float64)
    seg = np.hypot(*np.diff(pts, axis=0).T)
    arc = np.concatenate([[0.0], np.cumsum(seg)])
    length = float(arc[-1])
    lo, hi = min(max(span[0], 0.0), length), min(max(span[1], 0.0), length)
    if hi - lo < 0.1:
        return []
    margin = max(o["bore_margin"], 0.0)
    height = max(o["clearance"], 1.0) + max(o["crown_rise"], 0.0)
    d = o["bore_detail"]
    detail = 4 if d >= 4 else 2 if d >= 2 else 1
    walk, curb = max(o["catwalk_width"], 0.0), max(o["curb_width"], 0.0)
    left = half_width + (walk if o["catwalk_side"] < 0 else curb)
    right = half_width + (walk if o["catwalk_side"] > 0 else curb)
    edits = []

    def frame(s):
        # PointAt: the first segment whose end reaches s (the last one past the end).
        i = int(np.searchsorted(arc[1:], s, side="left"))
        i = min(i, len(seg) - 1)
        t = 0.0 if seg[i] <= 0 else min(max((s - arc[i]) / seg[i], 0.0), 1.0)
        p = pts[i] + (pts[i + 1] - pts[i]) * t
        direction = (pts[i + 1] - pts[i]) / seg[i] if seg[i] > 1e-6 else np.array([1.0, 0.0])
        rgt = np.array([direction[1], -direction[0]])
        middle = p + rgt * (0.5 * (right - left))
        return middle, direction, float(np.interp(s, arc, hs)), 0.5 * (left + right)

    def pieces(a, b):
        cuts = sorted([a, b] + [float(x) for x in arc[1:-1] if min(a, b) + 0.5 < x < max(a, b) - 0.5])
        out = []
        for c0, c1 in zip(cuts, cuts[1:]):
            parts = max(1, int(math.ceil((c1 - c0) / 16.0)))
            out += [(c0 + (c1 - c0) * k / parts, c0 + (c1 - c0) * (k + 1) / parts) for k in range(parts)]
        return out

    def unit(v, fallback):
        n = float(np.hypot(*v))
        return v / n if n > 1e-6 else fallback

    def box(a, b, low, high, widen, reach, subtract=True):
        ma, da, _, ha = frame(a)
        mb, _, _, hb = frame(b)
        along = unit(mb - ma, da)
        middle = 0.5 * (ma + mb)
        edits.append({"shape": "box", "subtract": subtract,
                      "a": (middle[0], 0.5 * (low + high), middle[1]),
                      "b": (0.5 * float(np.hypot(*(mb - ma))) + reach, 0.5 * (high - low), max(ha, hb) + widen),
                      "yaw": math.degrees(math.atan2(-along[1], along[0])), "radius": 0.3, "blend": 0.5,
                      "detail": detail})

    # RoadTunnels::RoofOf: the roofed part, within the stretch.
    roof_lo, roof_hi = lo, hi
    if roof is not None and roof[1] > lo and roof[0] < hi:
        roof_lo, roof_hi = max(roof[0], lo), min(roof[1], hi)
    trench_in, trench_out = roof_lo - lo > 0.1, hi - roof_hi > 0.1
    tube_lo = min(roof_lo + (margin if trench_in else 0.0), roof_hi)
    tube_hi = max(roof_hi - (margin if trench_out else 0.0), tube_lo)
    box_length = max(o["box_section"], 0.0)
    round_from = min(roof_lo + box_length, tube_hi)
    round_to = max(roof_hi - box_length, round_from)
    is_round = o["round_bore"] and round_to - round_from > 1.0

    def box_bore(a, b):
        if b - a < 0.05:
            return
        for p, q in pieces(a, b):
            ya, yb = frame(p)[2], frame(q)[2]
            box(p, q, min(ya, yb) - margin, max(ya, yb) + height + margin, margin, max(margin, 0.25))

    if not is_round:
        box_bore(tube_lo, tube_hi)
    else:
        box_bore(tube_lo, round_from)
        box_bore(round_to, tube_hi)
        for p, q in pieces(round_from, round_to):
            ma, da, ya, ha = frame(p)
            mb, _, yb, hb = frame(q)
            half = max(ha, hb)
            radius = math.sqrt(half * half + 0.25 * height * height) + margin
            edits.append({"shape": "capsule", "subtract": True, "a": (ma[0], ya + 0.5 * height, ma[1]),
                          "b": (mb[0], yb + 0.5 * height, mb[1]), "radius": radius, "yaw": 0.0, "blend": 0.5,
                          "detail": detail})
            along = unit(mb - ma, da)
            middle = 0.5 * (ma + mb)
            top = min(ya, yb) - margin
            edits.append({"shape": "box", "subtract": False, "a": (middle[0], top - radius, middle[1]),
                          "b": (0.5 * float(np.hypot(*(mb - ma))) + radius + 0.5, radius, radius + 0.5),
                          "yaw": math.degrees(math.atan2(-along[1], along[0])), "radius": 0.3, "blend": 0.3,
                          "detail": detail})

    head = height + max(max(o["entrance_frame"], 0.0), margin + 0.4)
    for end in (False, True):
        if not (trench_out if end else trench_in):
            continue
        a, b = (roof_hi - 0.6, hi) if end else (lo, roof_lo + 0.6)
        highest, s = -math.inf, a
        while s <= b + 1.0:
            m, _, y, _ = frame(min(s, b))
            highest = max(highest, y + head)
            g = ground(m[0], m[1]) if ground is not None else None
            if g is not None:
                highest = max(highest, g)
            s += 2.0
        for p, q in pieces(a, b):
            ya, yb = frame(p)[2], frame(q)[2]
            box(p, q, min(ya, yb) - 0.3, highest + 2.0, max(o["trench_wall"], 0.05) - 0.1, 0.25)

    if ground is not None:
        for end in (False, True):
            entrance, out = (hi, 1.0) if end else (lo, -1.0)
            if (entrance > length - 0.5) if end else (entrance < 0.5):
                continue
            reach, highest, s = entrance, -math.inf, entrance
            while (s <= length) if end else (s >= 0.0):
                if abs(s - entrance) > 400.0:
                    break
                m, _, y, _ = frame(s)
                g = ground(m[0], m[1])
                if g is None or g <= y + 0.5:
                    break
                highest, reach = max(highest, g), s
                s += out * 2.0
            if reach == entrance:
                continue
            reach = min(max(reach + out * 2.0, 0.0), length)
            lip = entrance - out * 0.6
            for p, q in pieces(min(lip, reach), max(lip, reach)):
                ya, yb = frame(p)[2], frame(q)[2]
                box(p, q, min(ya, yb), highest + 2.0, margin + max(o["cut_widening"], 0.0), 0.25)
    return edits


def bounds_centre(edit):
    """x, z of the centre of an edit's bounds (TerrainVolumeEdit::Minimum/Maximum): its owner."""
    a = np.asarray(edit["a"], dtype=np.float64)
    if edit["shape"] == "capsule":
        c = 0.5 * (a + np.asarray(edit["b"], dtype=np.float64))
        return float(c[0]), float(c[2])
    return float(a[0]), float(a[2])


def to_cells(edits, span):
    """{(cx, cz): [edit in that cell's space]} for cells `span` metres across, each edit in the
    cell holding the centre of its bounds (TerrainManager::AddVolumeEdit), in order."""
    cells = {}
    for edit in edits:
        x, z = bounds_centre(edit)
        cx, cz = math.floor(x / span), math.floor(z / span)
        shift = np.array([cx * span, 0.0, cz * span])
        local = dict(edit, a=tuple(np.asarray(edit["a"]) - shift))
        if edit["shape"] == "capsule":
            local["b"] = tuple(np.asarray(edit["b"]) - shift)
        cells.setdefault((cx, cz), []).append(local)
    return cells


def file_line(edit):
    """One line of a .volumeedit file (TerrainVolumeBuild.h)."""
    op = "subtract" if edit["subtract"] else "add"
    f = lambda v: f"{float(v) + 0.0:g}"   # no "-0"
    if edit["shape"] == "capsule":
        numbers = list(edit["a"]) + list(edit["b"]) + [edit["radius"], edit["blend"]]
    else:
        numbers = list(edit["a"]) + list(edit["b"]) + [edit["yaw"], edit["radius"], edit["blend"]]
    return f"{op} {edit['shape']} " + " ".join(f(v) for v in numbers) + f" detail {edit['detail']}"


def scene_numbers(edit):
    """The edit as TerrainManager's scene list holds it (Serialize "volumeEdits"): shape, subtract,
    a, b, radius, yaw, blend, then detail, flags and the mesh path."""
    shape = {"box": 1, "capsule": 2}[edit["shape"]]
    numbers = [shape, 1 if edit["subtract"] else 0, *edit["a"], *edit["b"], edit["radius"], edit["yaw"],
               edit["blend"]]
    return [float(v) + 0.0 for v in numbers] + [float(edit["detail"]), 0.0, ""]
