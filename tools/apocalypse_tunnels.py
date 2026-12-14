"""The river tunnels in the abandoned city (.md/bridges_plan.md "Tunnels" and "Profile roads"):
the Lincoln (three tubes), Holland, Queens-Midtown and Brooklyn-Battery Tunnels (two each)
from OpenStreetMap, each tube a profile Road (Road.profileHeights) in the "Tunnels" group of
manhattan_apocalypse.scene. The tool only sets each tube's path and point heights; the road
system works out the rest from the terrain, live: open cuts where the road lies under the
ground, covered (the tunnel, RoadTunnels' liner, portals and headwalls) where ROOF_COVER or
more stands over it across its width, the cuts' ground cut out exactly along their walls,
kit items and placed objects in a cut hidden. Moving a point in the editor reshapes it all.

  Tubes      OSM motorway ways tagged tunnel=yes with one of the four names, joined end to
             start into one run per tube; ways mapped a lane each side by side (Queens-
             Midtown) merged into one road with their lanes added.
  Profile    over the whole road (the tube and its joined approaches), as high as it may be:
             at grade wherever nothing asks for depth; under the OSM tube (between its ends,
             where the way goes under) at least PORTAL_COVER under the lowest ground across
             it, COVER under the river beds; under a building its foundation's depth (see
             Buildings); grades of at most PORTAL_GRADE on the approaches and within
             DIVE of the tube's ends, GRADE deeper in.
  Streets    where another street crosses or meets the road (its joined ends too), the road
             stays at grade across that street's bed and STREET_MARGIN either side, unless it
             runs covered under it (ROOF_COVER): an open cut or a portal never takes a junction.
  Buildings  under a building the road runs deeper: the liner's top (CLEARANCE) and its slab
             (SLAB) below the building's foundation (at least BASEMENT under its ground
             floor), so no foundation reaches into the tube. Where an approach cannot get
             that deep in time (PORTAL_GRADE from the entrance) the run reports it.
  Joins      each entrance's road runs on at grade to the street or outer road it meets:
             along the OSM approach ways (the plazas' ramps) from the tube's end until they
             reach a road of the scene, else straight to the nearest one within JOIN_REACH;
             its end then lies on that road's centre line, so the network joins them.
  Approaches the real approach cuts are in the elevation data as hollows along the approaches.
             The road follows their floor (as first read, kept in FLOORS: the fill below
             removes it) into the portal; the hollows round the approaches (within
             FILL_REACH) are filled to the street level about them (a grey closing of the
             heights, FILL_WIDTH across) and paved, so the road runs in a walled cut where
             the real one is (the road system cuts its ground) instead of beside a sandy
             hollow. Written into the setting's height and paint archives (a one-off
             authoring step); placed objects in the filled ground are raised with it.
  Traffic    a RoadKit on each tube: the setting's jammed tubes (DENSITY).
  Bore       none: terrain is drawn only where its surface is, so a liner through solid
             ground shows only the liner. A run removes the volume edits older runs wrote.

Data: OpenStreetMap (c) OpenStreetMap contributors, ODbL; the outskirts' Overpass cache
(.local/apocalypse/outskirts/osm_roads.json, tools/apocalypse_outskirts.py --refresh).

  python tools/apocalypse_tunnels.py [--dry] [--refill] [--regenerate]
      --regenerate: rebuild the Tunnels group from OSM (the entrances are hand-authored: this loses them);
      --dry: report the tubes, nothing written; --refill: fill the approach hollows again
      (otherwise only on the first run, when tunnel_floors.json does not exist yet)

A run replaces its own group, RoadTunnels and views, and keeps the rest of the scene.
"""

import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_outskirts as ao  # noqa: E402
import apocalypse_road_kit  # noqa: E402
import building_archive  # noqa: E402
import city_ground  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SCENE = ao.SCENE
DATA = ROOT / "Engine" / "Core" / "Assets" / "Apocalypse" / "Terrain" / "Manhattan"
NS = ao.NS
GROUP = "Tunnels"
TERRAIN = "Manhattan terrain"
TUNNELS = ("Lincoln Tunnel", "Holland Tunnel", "Queens-Midtown Tunnel", "Brooklyn-Battery Tunnel")
LANE_WIDTH = 3.2            # m: the tubes' lanes (two lanes in a ~6.5 m roadway)
MERGE = 6.0                 # m: one-lane ways closer than this (on average) are one tube
STEP = 10.0                 # m between the road's points (its heights)
GRADE = 0.04                # the tubes' grade under the rivers (Lincoln ~3.5-4 %)
PORTAL_GRADE = 0.15         # the steepest grade down from an entrance (short, steep urban approaches; user 2026-12-10)
PORTAL_COVER = 7.0          # m of ground over the road at the OSM tube's ends (a portal there)
DIVE = 150.0                # m inside the tube's ends where PORTAL_GRADE still holds
COVER = 14.0                # m of ground over the road where the round tube runs
ROOF_COVER = 6.0            # Road.roofCover: covered from here (the views' portals)
PROFILE_MARGIN = 1.6        # Road.profileMargin: catwalk and wall past the road's edges
CLEARANCE = 4.8             # RoadTunnels.clearance: roadbed to ceiling
SLAB = 1.2                  # m of roof over the ceiling (the entrance frame's)
STREET_MARGIN = 3.0         # m at grade either side of a street the road crosses or meets
END_JUNCTION = 15.0         # m at grade from each joined end (the junction it ends in: a Manhattan junction's half)
BASEMENT = 4.0              # m under a building's ground floor kept clear at least (a basement)
BUILDINGS = DATA / "world.buildings"
DENSITY = {"packed": apocalypse_road_kit.DENSITY["packed"], "normal": apocalypse_road_kit.DENSITY["normal"]}
# Standing water (Road.tunnelFlood, metres over the lowest roadbed point): one flooded tunnel,
# pooled where it dips under the harbor.
FLOOD = {("Brooklyn-Battery Tunnel", 1): 1.5, ("Brooklyn-Battery Tunnel", 2): 1.5}
MERGE_REACH = 120.0         # m: the farthest a portal's ramp reaches to merge onto a road ahead
JOIN_REACH = 60.0           # m: the farthest straight joint from an entrance to a road
APPROACH_REACH = 400.0      # m: the farthest an approach is followed along OSM ways
APPROACH_KINDS = ("motorway", "motorway_link", "trunk", "trunk_link", "primary", "primary_link",
                  "secondary", "secondary_link")
ON_ROAD = 4.0               # m: an approach point this near a road's centre line has reached it (inside its bed)
HEIGHTS = DATA / "world.heights"
PAINT = DATA / "world.paint"
OBJECTS = DATA / "world.objects"
FLOORS = DATA / "tunnel_floors.json"   # the approach cuts' floors as first read (heights before the fill)
FILL_REACH = 45.0           # m round an approach (and the portal's first FILL_INSIDE m) where hollows fill
FILL_INSIDE = 60.0          # m past each portal (covered) still within the fill
FILL_WIDTH = 52.0           # m: hollows narrower than about this fill (the closing's footprint)
FILL_MIN = 0.3              # m: less fill than this is left as it was
FLOOR_REACH = 50.0          # m out from the OSM tube's ends where the road follows a cut's floor (short cuts)
FLOOR_MIN = 1.0             # m of fill over the road's line: the road follows the floor there
BORE_MARK = "# The river tunnels' bore (tools/apocalypse_tunnels.py)."   # headed the volume edit files older runs wrote
FAR_SHORE = {"Lincoln Tunnel": "New Jersey", "Holland Tunnel": "New Jersey", "Queens-Midtown Tunnel": "Queens",
             "Brooklyn-Battery Tunnel": "Brooklyn"}
VIEW_PATTERN = r"(?:Lincoln|Holland|Queens-Midtown|Brooklyn-Battery) Tunnel (?:[^\"]* )?(?:entrance|inside) view"


def clean(name):
    return (name or "").replace("–", "-").replace("—", "-")


def tube_ways(elements):
    """[(tunnel, lanes, points (n, 2))] of the four tunnels' ways (one-way, in their direction)."""
    out = []
    for e in elements:
        tags = e.get("tags", {})
        name = clean(tags.get("tunnel:name") or tags.get("name"))
        if tags.get("highway") != "motorway" or tags.get("tunnel", "no") in ("no", "") or name not in TUNNELS:
            continue
        lon = np.array([p["lon"] for p in e["geometry"]])
        lat = np.array([p["lat"] for p in e["geometry"]])
        x, z = city_ground.local(lon, lat)
        pts = np.column_stack([np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)])
        if tags.get("oneway") == "-1":
            pts = pts[::-1]
        try:
            lanes = max(int(float(str(tags.get("lanes", "2")).split(";")[0])), 1)
        except ValueError:
            lanes = 2
        out.append((name, lanes, pts))
    return out


def join(ways):
    """Ways joined end to start (same tunnel and lanes) into runs."""
    key = lambda p: (round(float(p[0])), round(float(p[1])))
    runs = [list(w) for w in ways]
    joined = True
    while joined:
        joined = False
        for i, a in enumerate(runs):
            for j, b in enumerate(runs):
                if i != j and a[0] == b[0] and a[1] == b[1] and np.hypot(*(a[2][-1] - b[2][0])) < 1.5:
                    a[2] = np.vstack([a[2], b[2][1:]])
                    runs.pop(j)
                    joined = True
                    break
            if joined:
                break
    return [tuple(r) for r in runs]


def resample(pts, step):
    arc = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(pts, axis=0).T))])
    s = np.unique(np.concatenate([np.arange(0.0, arc[-1], step), arc]))
    return np.column_stack([np.interp(s, arc, pts[:, 0]), np.interp(s, arc, pts[:, 1])]), s


def merge(runs):
    """Runs of one tunnel side by side in the same direction (a way per lane) as one tube:
    the middle line, their lanes added."""
    tubes = []
    used = set()
    for i, (name, lanes, pts) in enumerate(runs):
        if i in used:
            continue
        group = [pts]
        total = lanes
        for j in range(i + 1, len(runs)):
            other = runs[j]
            if j in used or other[0] != name:
                continue
            a, _ = resample(pts, 20.0)
            distances = [np.min(np.hypot(*(other[2] - p).T)) for p in a]
            dense, _ = resample(other[2], 5.0)
            distances = [np.min(np.hypot(*(dense - p).T)) for p in a]
            heading = lambda q: q[-1] - q[0]
            if np.mean(distances) < MERGE and np.dot(heading(pts), heading(other[2])) > 0:
                group.append(other[2])
                total += other[1]
                used.add(j)
        if len(group) > 1:
            base, _ = resample(group[0], 5.0)
            middle = []
            for p in base:
                near = [g[np.argmin(np.hypot(*(resample(g, 5.0)[0] - p).T))] if False else
                        resample(g, 5.0)[0][np.argmin(np.hypot(*(resample(g, 5.0)[0] - p).T))] for g in group]
                middle.append(np.mean(near, axis=0))
            pts = np.array(middle)
        tubes.append((name, total, pts))
    return tubes


def lowest_across(heights, pts, reach):
    """The lowest ground across the polyline at each point, out to reach either side."""
    d = np.gradient(pts, axis=0)
    d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
    normal = np.column_stack([-d[:, 1], d[:, 0]])
    low = None
    for f in (-1.0, -0.5, 0.0, 0.5, 1.0):
        q = pts + normal * reach * f
        g = ao.bilinear(heights, q[:, 0], q[:, 1]).astype(np.float64)
        low = g if low is None else np.minimum(low, g)
    return low


def scene_roads(text):
    """[(name, points (n, 2), lanes)] of the scene's roads outside the Tunnels group (world x, z;
    the parents' translations added)."""
    root = ET.fromstring(text)
    out = []

    def position(item):
        found = item.find("transform/Transform.position")
        return [float(v) for v in found.text.split()] if found is not None and found.text else [0.0, 0.0, 0.0]

    def walk(item, offset):
        if item.get("name") == GROUP:
            return
        here = [a + b for a, b in zip(offset, position(item))]
        comps = item.find("components")
        children = item.find("children")
        road = comps.find(f"{{{NS}}}Road") if comps is not None else None
        if road is not None:
            pts = [[here[0] + p[0], here[2] + p[2]] for p in (position(c) for c in (children if children is not None else []))]
            if len(pts) >= 2:
                out.append((item.get("name"), np.array(pts, dtype=np.float64), road.get("Road.lanes", "")))
            return
        for child in (children if children is not None else []):
            walk(child, here)

    objects = root.find("objects")
    for item in (objects if objects is not None else root).findall("item"):
        walk(item, [0.0, 0.0, 0.0])
    return out


class RoadIndex:
    """Nearest point on the scene's road centre lines."""
    def __init__(self, roads, cell=100.0):
        self.cell = cell
        self.segments = []
        self.grid = {}
        # Each road's ends: (point, outward direction), for joining end to end.
        self.ends = []
        for road in roads:
            pts = road[1]
            if len(pts) >= 2:
                for p, q in ((pts[0], pts[1]), (pts[-1], pts[-2])):
                    d = p - q
                    n = np.hypot(*d)
                    if n > 1e-6:
                        self.ends.append((p, d / n))
            for a, b in zip(pts[:-1], pts[1:]):
                k = len(self.segments)
                self.segments.append((a, b))
                lo, hi = np.minimum(a, b) // cell, np.maximum(a, b) // cell
                for i in range(int(lo[0]), int(hi[0]) + 1):
                    for j in range(int(lo[1]), int(hi[1]) + 1):
                        self.grid.setdefault((i, j), []).append(k)

    def nearest(self, p, reach):
        """(distance, point) of the nearest centre line point within reach, else None."""
        best = None
        r = int(np.ceil(reach / self.cell))
        ci, cj = int(p[0] // self.cell), int(p[1] // self.cell)
        seen = set()
        for i in range(ci - r, ci + r + 1):
            for j in range(cj - r, cj + r + 1):
                for k in self.grid.get((i, j), ()):
                    if k in seen:
                        continue
                    seen.add(k)
                    a, b = self.segments[k]
                    d = b - a
                    length = float(d @ d)
                    t = 0.0 if length == 0 else float(np.clip((p - a) @ d / length, 0.0, 1.0))
                    q = a + t * d
                    dist = float(np.hypot(*(p - q)))
                    if dist <= reach and (best is None or dist < best[0]):
                        best = (dist, q)
        return best


def approach_ways(elements):
    """Polylines (x, z) of the OSM ways an approach may follow (not the tunnels themselves)."""
    out = []
    for e in elements:
        tags = e.get("tags", {})
        if tags.get("highway") not in APPROACH_KINDS or tags.get("tunnel", "no") not in ("no", ""):
            continue
        if not e.get("geometry"):
            continue
        x, z = city_ground.local(np.array([p["lon"] for p in e["geometry"]]),
                                 np.array([p["lat"] for p in e["geometry"]]))
        pts = np.column_stack([np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)])
        oneway = tags.get("oneway", "no")
        if oneway == "-1":
            pts = pts[::-1]
        out.append((pts, oneway in ("yes", "true", "1", "-1") or tags.get("highway") == "motorway"))
    return out


def follow(start, heading, ways, leaving, reach=APPROACH_REACH):
    """Points from start along connected approach ways, outward: leaving (the tube's exit
    end) follows one-way ways forward, else backward into the entrance. Each step takes the
    way that keeps closest to the current heading."""
    chain = [start]
    used = set()
    point, total = start, 0.0
    while total < reach:
        best = None
        for k, (pts, oneway) in enumerate(ways):
            if k in used:
                continue
            options = []
            if leaving or not oneway:
                options.append(pts)
            if not leaving or not oneway:
                options.append(pts[::-1])
            for run in options:
                if np.hypot(*(run[0] - point)) > 3.0 or len(run) < 2:
                    continue
                direction = run[min(len(run) - 1, 1)] - run[0]
                norm = np.hypot(*direction)
                if norm < 1e-6:
                    continue
                turn = float(direction @ heading) / norm
                if turn < 0.3:
                    continue
                if best is None or turn > best[0]:
                    best = (turn, k, run)
        if best is None:
            break
        _, k, run = best
        used.add(k)
        for q in run[1:]:
            total += float(np.hypot(*(q - chain[-1])))
            chain.append(q)
            if total >= reach:
                return np.array(chain)
        heading = run[-1] - run[-2]
        heading = heading / max(np.hypot(*heading), 1e-6)
        point = run[-1]
    return np.array(chain)


def joint(end, outward, ways, index, leaving):
    """Points beyond a tube's end (not including it) to the road it meets: along the approach
    ways while they reach no road, cut where they come ON_ROAD of one and ended on its centre
    line; else straight to the nearest road within JOIN_REACH. Empty when the end is on a road
    already, or none is near."""
    here = index.nearest(end, TerrainJoin.JOIN_DISTANCE)
    if here:
        return np.zeros((0, 2))
    chain = follow(end, outward, ways, leaving)
    # Densified, so a crossing road is found where the approach passes it.
    dense = [chain[0]]
    for a, b in zip(chain[:-1], chain[1:]):
        n = max(1, int(np.ceil(np.hypot(*(b - a)) / 2.0)))
        dense += [a + (b - a) * (k / n) for k in range(1, n + 1)]
    for k, p in enumerate(dense[1:], start=1):
        near = index.nearest(p, ON_ROAD)
        if near:
            path = np.array(dense[1:k] + [near[1]])
            return simplify(path, end)
    # No approach ways: a ramp merging onto a road ahead, at a shallow angle. Of the road
    # points within MERGE_REACH, the one best ahead (distance plus a penalty for turning away
    # from the tube's heading), reached by a curve leaving along the heading and arriving
    # along the road's own direction (whichever way agrees with the heading).
    best = None
    r = int(np.ceil(MERGE_REACH / index.cell))
    ci, cj = int(end[0] // index.cell), int(end[1] // index.cell)
    seen = set()
    for i in range(ci - r, ci + r + 1):
        for j in range(cj - r, cj + r + 1):
            for k in index.grid.get((i, j), ()):
                if k in seen:
                    continue
                seen.add(k)
                a_, b_ = index.segments[k]
                seg = b_ - a_
                length = float(np.hypot(*seg))
                if length < 1e-6:
                    continue
                along = seg / length
                for t in np.linspace(0.0, 1.0, max(2, int(length / 5.0) + 1)):
                    p = a_ + seg * t
                    v = p - end
                    d = float(np.hypot(*v))
                    if d < 8.0 or d > MERGE_REACH:
                        continue
                    heading = float(np.dot(v / d, outward))
                    if heading < 0.2:                      # behind or beside the portal
                        continue
                    direction = along if np.dot(along, outward) >= 0 else -along
                    turn = 1.0 - float(np.dot(direction, outward))
                    score = d + 60.0 * (1.0 - heading) + 40.0 * turn
                    if best is None or score < best[0]:
                        best = (score, p, direction, d)
    if best:
        _, p, direction, d = best
        c1, c2 = end + outward * (d / 3.0), p - direction * (d / 3.0)
        t = np.linspace(0.0, 1.0, max(3, int(np.ceil(d / 5.0)) + 1))[1:, None]
        return ((1 - t) ** 3) * end + 3 * ((1 - t) ** 2) * t * c1 + 3 * (1 - t) * t * t * c2 + (t ** 3) * p
    return np.zeros((0, 2))


class TerrainJoin:
    JOIN_DISTANCE = 1.5     # TerrainTrailNetwork::JoinDistance


def simplify(path, start, spacing=STEP):
    """Every point at least spacing from the last kept (the end kept)."""
    kept = []
    last = start
    for k, p in enumerate(path):
        if k == len(path) - 1 or np.hypot(*(p - last)) >= spacing:
            kept.append(p)
            last = p
    return np.array(kept)


def join_ends(items, text, elements, heights, roads=None):
    """Each tube's road extended at grade from its entrances to the roads they meet (in place:
    points and s; the OSM tube's own stretch, "tube", moved by what was added before)."""
    index = RoadIndex(roads if roads is not None else scene_roads(text))
    ways = approach_ways(elements)
    for t in items:
        pts = t["points"]
        t["tube_span"] = (0.0, float(t["s"][-1]))
        first_out = pts[0] - pts[1]
        last_out = pts[-1] - pts[-2]
        before = joint(pts[0], first_out / np.hypot(*first_out), ways, index, leaving=False)[::-1]
        after = joint(pts[-1], last_out / np.hypot(*last_out), ways, index, leaving=True)
        if not len(before) and not len(after):
            t["joined"] = (0.0, 0.0)
            continue
        new = np.vstack([before.reshape(-1, 2), pts, after.reshape(-1, 2)])
        s = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(new, axis=0).T))])
        shift = float(s[len(before)])
        tail = float(s[len(before) + len(pts) - 1])
        t["joined"] = (shift, float(s[-1] - tail))
        t["points"], t["s"] = new, s
        t["tube_span"] = (shift, tail)


def lanes_spec(lanes):
    return " ".join([f"T{LANE_WIDTH:g}>"] * lanes)


def group(items):
    ET.register_namespace("components", NS)
    out = ET.Element("item", name=GROUP, enabled="true", static="true")
    out.append(ao.transform_xml((0, 0, 0)))
    ET.SubElement(out, "components")
    children = ET.SubElement(out, "children")
    for t in items:
        children.append(road_item(t))
    return out


def view_xml(name, eye, target):
    def vec(v):
        return " ".join(f"{float(c):.6f}" for c in v)
    return (f'    <item name="{name}" enabled="true" static="true">\n'
            f"      <transform>\n"
            f'        <Transform.position _arrayEncoding="spaceSeparatedNumbers">{vec(eye)}</Transform.position>\n'
            f'        <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>\n'
            f'        <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>\n'
            f"      </transform>\n"
            f"      <components>\n"
            f'        <components:Camera Camera.active="false" Camera.useTransformRotation="false" Camera.fov="67" '
            f'Camera.near="0.06" Camera.far="30000" Camera.orthographic="false" Camera.orthographicSize="5">\n'
            f'          <Camera.target _arrayEncoding="spaceSeparatedNumbers">{vec(target)}</Camera.target>\n'
            f'          <Camera.up _arrayEncoding="spaceSeparatedNumbers">0 1 0</Camera.up>\n'
            f"        </components:Camera>\n"
            f"      </components>\n"
            f'      <children _arrayEncoding="spaceSeparatedNumbers" />\n'
            f"    </item>\n")


def building_footprints():
    """[(shapely polygon, depth under its ground floor kept clear)] of the city's buildings."""
    import shapely
    if not BUILDINGS.exists():
        return [], None
    _, cells = building_archive.read(BUILDINGS)
    span = city_ground.SPAN
    out = []
    for (cx, cz), records in cells.items():
        for record in records:
            b = record["building"]
            ox, oz = cx * span + record["position"][0], cz * span + record["position"][2]
            c, si = np.cos(float(record.get("yaw", 0.0))), np.sin(float(record.get("yaw", 0.0)))
            rings = [[(t["outline"][i], t["outline"][i + 1]) for i in range(0, len(t["outline"]) - 1, 2)]
                     for t in b.get("tiers") or [] if t.get("outline")]
            if not rings:
                w, d = float(b.get("width", 0.0)), float(b.get("depth", 0.0))
                rings = [[(0.0, 0.0), (w, 0.0), (w, -d), (0.0, -d)]]
            depth = max(float(b.get("foundation", 0.0)), BASEMENT)
            for ring in rings:
                if len(ring) >= 3:
                    shape = shapely.Polygon([(ox + c * x + si * z, oz - si * x + c * z) for x, z in ring])
                    if shape.is_valid and shape.area > 1.0:
                        out.append((shape, depth))
    tree = shapely.STRtree([shape for shape, _ in out]) if out else None
    return out, tree


def under_buildings(pts, reach, buildings):
    """Per point: the deepest a building over the tube (its width, reach either side) keeps
    clear under its ground floor; 0 where none stands over it."""
    import shapely
    shapes, tree = buildings
    out = np.zeros(len(pts))
    if not tree:
        return out
    d = np.gradient(pts, axis=0)
    d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
    for k, (p, u) in enumerate(zip(pts, d)):
        n = np.array([-u[1], u[0]])
        across = shapely.LineString([tuple(p - n * reach), tuple(p + n * reach)])
        for i in tree.query(across):
            if shapes[i][0].intersects(across):
                out[k] = max(out[k], shapes[i][1])
    return out


def profile(s, ground, low, building, tube_span):
    """Road heights over the whole road, as high as they may be: the lowest of each point's cap
    (how high the road may run there) carried to every other point at the grades allowed
    between them. Caps: the ground (at grade, nothing asks for depth); inside the OSM tube
    PORTAL_COVER under the lowest ground across, COVER where that ground is a river bed (under
    0); under a building its depth plus the liner and slab."""
    inside = (s >= tube_span[0] - 0.01) & (s <= tube_span[1] + 0.01)
    need = np.where(inside, np.where(low < 0.0, COVER, PORTAL_COVER), 0.0)
    cap = np.where(inside, low, ground) - need
    cap = np.where(building > 0, np.minimum(cap, ground - building - CLEARANCE - SLAB), cap)
    # Grade-weighted distance: PORTAL_GRADE outside the tube and within DIVE of its ends,
    # GRADE deeper in.
    deep = inside & (s >= tube_span[0] + DIVE) & (s <= tube_span[1] - DIVE)
    slope = np.where(deep, GRADE, PORTAL_GRADE)
    u = np.concatenate([[0.0], np.cumsum(0.5 * (slope[1:] + slope[:-1]) * np.diff(s))])
    y = np.array([np.min(cap + np.abs(u - u[k])) for k in range(len(s))])
    # The road's own ends at grade (they join the streets): no lower than PORTAL_GRADE down
    # from them. A building too near an end then stays too shallow (reported).
    return np.maximum(y, np.maximum(ground[0] - PORTAL_GRADE * s, ground[-1] - PORTAL_GRADE * (s[-1] - s)))


def portals(t):
    """(first, last) s where ROOF_COVER stands over the road across its width (as the Road
    classifies it), for the views; None without cover."""
    covered = np.nonzero(t["low"] - t["y"] >= ROOF_COVER)[0]
    return (float(t["s"][covered[0]]), float(t["s"][covered[-1]])) if len(covered) else None


def tubes(elements, heights):
    """The tubes' paths (OSM), resampled; profiled after their joins (profile_items)."""
    out = []
    by_tunnel = {}
    for name, lanes, pts in merge(join(tube_ways(elements))):
        pts, s = resample(pts, STEP)
        index = by_tunnel[name] = by_tunnel.get(name, 0) + 1
        out.append({"tunnel": name, "tube": index, "lanes": lanes, "points": pts, "s": s})
    return out


def street_crossings(pts, s, roads):
    """(s, half width) where a street's centre line crosses the polyline."""
    out = []
    low, high = pts.min(axis=0) - 20.0, pts.max(axis=0) + 20.0
    for _, other, lanes in roads:
        if (other.max(axis=0) < low).any() or (other.min(axis=0) > high).any():
            continue
        try:
            half = ao.road_half_width(lanes) if lanes else 6.0
        except ValueError:
            half = 6.0
        for i in range(len(pts) - 1):
            p, d1 = pts[i], pts[i + 1] - pts[i]
            for j in range(len(other) - 1):
                a, d2 = other[j], other[j + 1] - other[j]
                den = d1[0] * d2[1] - d1[1] * d2[0]
                if abs(den) < 1e-9:
                    continue
                u = ((a[0] - p[0]) * d2[1] - (a[1] - p[1]) * d2[0]) / den
                v = ((a[0] - p[0]) * d1[1] - (a[1] - p[1]) * d1[0]) / den
                if 0 <= u <= 1 and 0 <= v <= 1:
                    sin = abs(den) / max(np.hypot(*d1) * np.hypot(*d2), 1e-9)
                    out.append((float(s[i] + u * (s[i + 1] - s[i])), half / max(sin, 0.3)))
    return out


def at_grade_at_streets(t, roads):
    """The profile raised to grade across every street it crosses or meets where it would
    otherwise run in an open cut (cover under ROOF_COVER), and no steeper than PORTAL_GRADE
    away from it; the joined ends' junctions too."""
    s, g, y = t["s"], t["ground"], t["y"]
    zones = [(c, half + STREET_MARGIN) for c, half in street_crossings(t["points"], s, roads)]
    zones += [(0.0, END_JUNCTION), (float(s[-1]), END_JUNCTION)]
    for _ in range(4):
        raised = False
        for at, reach in zones:
            inside = np.abs(s - at) <= reach
            if not inside.any():
                continue
            cover = (t["low"] - y)[inside]
            if np.min(cover) >= ROOF_COVER:      # covered under the street: no change
                continue
            if np.all(y[inside] >= g[inside] - 0.05):
                continue
            ground = float(np.max(g[inside]))
            floor = ground - PORTAL_GRADE * np.maximum(np.abs(s - at) - reach, 0.0)
            y = np.maximum(y, np.where(inside, g, floor))
            raised = True
        if not raised:
            break
    t["y"] = y


BUILDING_CLEAR = 4.0         # m round a building's footprint the fill tapers to nothing (its ground floor stays)


def fill_hollows(items, heights, buildings=([], None)):
    """(filled heights, fill) where hollows round the approaches fill to the street level about
    them: a grey closing of the heights within FILL_REACH of each approach (and FILL_INSIDE past
    its portal), only over land."""
    from scipy import ndimage
    side, spacing, first = city_ground.SIDE, city_ground.SPACING, city_ground.FIRST
    mask = np.zeros((side, side), dtype=bool)
    rows_all, cols_all = [], []
    for t in items:
        s, pts = t["s"], t["points"]
        span = t["tube_span"] if "tube_span" in t else (0.0, float(s[-1]))
        keep = (s <= span[0] + FILL_INSIDE) | (s >= span[1] - FILL_INSIDE)
        for p in pts[keep]:
            col = int(round((p[0] - first) / spacing))
            row = int(round((p[1] - first) / spacing))
            r = int(np.ceil(FILL_REACH / spacing))
            rows_all.append((row - r, row + r + 1))
            cols_all.append((col - r, col + r + 1))
            rr, cc = np.ogrid[-r:r + 1, -r:r + 1]
            disc = rr * rr + cc * cc <= r * r
            r0, c0 = max(row - r, 0), max(col - r, 0)
            r1, c1 = min(row + r + 1, side), min(col + r + 1, side)
            mask[r0:r1, c0:c1] |= disc[r0 - (row - r):r1 - (row - r), c0 - (col - r):c1 - (col - r)]
    fill = np.zeros_like(heights)
    if not mask.any():
        return heights, fill
    rows = np.nonzero(mask.any(axis=1))[0]
    cols = np.nonzero(mask.any(axis=0))[0]
    pad = int(np.ceil(FILL_WIDTH / spacing))
    r0, r1 = max(rows[0] - pad, 0), min(rows[-1] + pad + 1, side)
    c0, c1 = max(cols[0] - pad, 0), min(cols[-1] + pad + 1, side)
    window = heights[r0:r1, c0:c1].astype(np.float64)
    size = int(np.ceil(FILL_WIDTH / spacing)) | 1
    closed = ndimage.grey_closing(window, footprint=np.ones((size, size), dtype=bool))
    rise = np.maximum(closed - window, 0.0)
    rise[closed < 0.5] = 0.0                       # never raise the river beds
    # Feathered at the mask's edge so the fill meets the ground round it.
    soft = ndimage.uniform_filter(mask[r0:r1, c0:c1].astype(np.float64), size=5)
    rise *= np.clip(soft * 1.5, 0.0, 1.0)
    # Never against a building: nothing inside a footprint, fading in over BUILDING_CLEAR round it.
    # Only the points that fill are tested (one spatial-index query for all of them).
    shapes, tree = buildings
    if tree is not None and (rise > 0).any():
        import shapely
        rr, cc = np.nonzero(rise > 0)
        xs = first + (c0 + cc) * spacing
        zs = first + (r0 + rr) * spacing
        points = shapely.points(xs, zs)
        hits = tree.query(points, predicate="dwithin", distance=BUILDING_CLEAR)
        near = np.zeros(rise.shape, dtype=bool)
        if hits.size:
            near[rr[hits[0]], cc[hits[0]]] = True
            # Distance to the nearest of them for the fade (exact enough at 4 m spacing).
            distance = np.full(len(rr), BUILDING_CLEAR)
            for k in np.unique(hits[0]):
                p = points[k]
                distance[k] = min(float(shapely.distance(p, shapes[i][0])) for i in hits[1][hits[0] == k])
            rise[rr, cc] *= np.clip(distance / BUILDING_CLEAR, 0.0, 1.0)
    rise[rise < FILL_MIN] = 0.0
    fill[r0:r1, c0:c1] = rise
    return (heights + fill).astype(np.float32), fill


def write_heights(grid):
    """The setting's height archive (TerrainHeightArchive version 3, every cell at full
    resolution), as city_ground.write_heights writes the city's."""
    import hashlib
    import struct
    quantized = np.clip(np.rint(grid * city_ground.SCALE), -32768, 32767).astype("<i2")
    signature = int.from_bytes(hashlib.blake2b(quantized.tobytes(), digest_size=8).digest(), "little") | 1
    codes = city_ground.layer_for_height(grid)
    temporary = HEIGHTS.with_suffix(".heights.tmp")
    with open(temporary, "wb") as out:
        out.write(struct.pack("<QIQiiif", 0x31544748524E5254, 3, signature, city_ground.EXTENT, city_ground.CELLS,
                              city_ground.CELLS, city_ground.SCALE))
        out.write(struct.pack("<ii", city_ground.EXTENT, 1))
        for _, _, rows, cols in city_ground.cells():
            out.write(quantized[rows, cols].tobytes())
            flat = codes[rows, cols].ravel()
            padded = np.zeros((flat.size + 3) // 4 * 4, dtype=np.uint8)
            padded[:flat.size] = flat
            packed = (padded[0::4] | (padded[1::4] << 2) | (padded[2::4] << 4) | (padded[3::4] << 6)).astype(np.uint8)
            out.write(packed.tobytes())
    temporary.replace(HEIGHTS)
    return signature


def pave_fill(fill):
    """The filled ground painted as the ground round it (its nearest unfilled sample's paint:
    grass in a park, soil in the woods, concrete in the streets; the river bed's sand never),
    streets' asphalt kept."""
    from scipy import ndimage
    planes, lushness = ao.read_paint(PAINT)
    filled = fill >= FILL_MIN
    keep = planes[ao.ASPHALT] >= 128
    paved = filled & ~keep
    # The nearest sample that is neither filled nor river bed gives its paint.
    source = ~filled & (planes[ao.RIVER_BED] < 128)
    rows = np.nonzero(paved.any(axis=1))[0]
    cols = np.nonzero(paved.any(axis=0))[0]
    if not len(rows):
        return 0
    pad = 40
    r0, r1 = max(rows[0] - pad, 0), min(rows[-1] + pad + 1, fill.shape[0])
    c0, c1 = max(cols[0] - pad, 0), min(cols[-1] + pad + 1, fill.shape[1])
    _, (ir, ic) = ndimage.distance_transform_edt(~source[r0:r1, c0:c1], return_indices=True)
    pr, pc = np.nonzero(paved[r0:r1, c0:c1])
    sr, sc = ir[pr, pc] + r0, ic[pr, pc] + c0
    for layer in range(planes.shape[0]):
        planes[layer][pr + r0, pc + c0] = planes[layer][sr, sc]
    lushness[pr + r0, pc + c0] = lushness[sr, sc]
    ao.write_paint(planes, lushness, PAINT)
    return int(paved.sum())


def raise_objects(fill):
    """Placed objects standing on filled ground raised by the fill there."""
    import terrain_object_archive as toa
    if not OBJECTS.exists():
        return 0
    header, templates, cells = toa.read(OBJECTS)
    span_x = header["cells_x"] * header["cell_width"]
    span_z = header["cells_y"] * header["cell_depth"]
    side, spacing, first = city_ground.SIDE, city_ground.SPACING, city_ground.FIRST
    raised = 0
    rows = np.nonzero(fill.any(axis=1))[0]
    cols = np.nonzero(fill.any(axis=0))[0]
    if not len(rows):
        return 0
    x_lo, x_hi = first + cols[0] * spacing, first + cols[-1] * spacing
    z_lo, z_hi = first + rows[0] * spacing, first + rows[-1] * spacing
    for (cx, cz), layers in cells.items():
        x0, z0 = cx * span_x, cz * span_z
        if x0 > x_hi or x0 + span_x < x_lo or z0 > z_hi or z0 + span_z < z_lo:
            continue
        new_layers = []
        for name, placements, exact in layers:
            out = []
            for pl in placements:
                x, y, z = x0 + pl[1][0], pl[1][1], z0 + pl[1][2]
                rise = float(ao.bilinear(fill, [x], [z])[0])
                if rise > 0.05:
                    pl = (pl[0], (pl[1][0], y + rise, pl[1][2])) + tuple(pl[2:])
                    raised += 1
                out.append(pl)
            new_layers.append((name, out, exact))
        cells[(cx, cz)] = new_layers
    if raised:
        toa.write(OBJECTS, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                  header["cell_depth"], templates, cells)
    return raised


def floors(items, original):
    """Each tube's approach floor (the original heights along its line), kept in FLOORS so a
    rerun after the fill still has it: {"tunnel tube": [[x, z, floor], ...]}."""
    kept = json.loads(FLOORS.read_text(encoding="utf-8")) if FLOORS.exists() else {}
    for t in items:
        key = f"{t['tunnel']} tube {t['tube']}"
        if key not in kept:
            pts = t["points"]
            g = ao.bilinear(original, pts[:, 0], pts[:, 1]).astype(np.float64)
            kept[key] = [[round(float(x), 2), round(float(z), 2), round(float(v), 3)] for (x, z), v in zip(pts, g)]
    return kept


def floor_along(t, kept):
    """The kept floor under each of the tube's points (nearest kept sample)."""
    data = np.array(kept[f"{t['tunnel']} tube {t['tube']}"], dtype=np.float64)
    out = np.empty(len(t["points"]))
    for k, p in enumerate(t["points"]):
        j = int(np.argmin(np.hypot(data[:, 0] - p[0], data[:, 1] - p[1])))
        out[k] = data[j, 2] if np.hypot(data[j, 0] - p[0], data[j, 1] - p[1]) < STEP else np.nan
    return out


def follow_floors(items, kept):
    """In the filled hollows (FLOOR_MIN or more of fill over the road's line) the road runs on
    the real cut's floor; then no steeper than PORTAL_GRADE anywhere it was lowered."""
    for t in items:
        floor = floor_along(t, kept)
        span = t.get("tube_span", (0.0, float(t["s"][-1])))
        near_portal = (np.abs(t["s"] - span[0]) <= FLOOR_REACH) | (np.abs(t["s"] - span[1]) <= FLOOR_REACH) |             ((t["s"] >= span[0]) & (t["s"] <= span[1]))
        hollow = np.isfinite(floor) & (t["ground"] - floor >= FLOOR_MIN) & near_portal
        if not hollow.any():
            continue
        y = np.where(hollow, np.minimum(t["y"], floor), t["y"])
        s = t["s"]
        # Lower envelope with PORTAL_GRADE (only lowers: no point higher than before).
        y = np.array([np.min(y + PORTAL_GRADE * np.abs(s - s[k])) for k in range(len(s))])
        # The ends stay at grade.
        g = t["ground"]
        t["y"] = np.maximum(y, np.maximum(g[0] - PORTAL_GRADE * s, g[-1] - PORTAL_GRADE * (s[-1] - s)))


def profile_items(items, heights, buildings, roads=()):
    """Each joined road's ground, lowest ground across, buildings over it and heights."""
    for t in items:
        pts, s = resample(t["points"], STEP)
        span = t.get("tube_span", (0.0, float(t["s"][-1])))
        t["points"], t["s"] = pts, s
        reach = ao.road_half_width(lanes_spec(t["lanes"])) + PROFILE_MARGIN
        t["ground"] = ao.bilinear(heights, pts[:, 0], pts[:, 1]).astype(np.float64)
        t["low"] = lowest_across(heights, pts, reach)
        t["building"] = under_buildings(pts, reach, buildings)
        t["y"] = profile(s, t["ground"], t["low"], t["building"], span)
        at_grade_at_streets(t, roads)
        b = t["building"]
        short = (b > 0) & (t["ground"] - t["y"] < b + CLEARANCE + SLAB - 0.05)
        t["conflicts"] = [(float(s[k]), float(b[k] + CLEARANCE + SLAB - (t["ground"][k] - t["y"][k])))
                          for k in np.nonzero(short)[0]]


def report(items):
    for t in items:
        p = portals(t)
        g, s = t["ground"], t["s"]
        print(f"{t['tunnel']} tube {t['tube']}: {s[-1]:.0f} m, {t['lanes']} lanes, ends ground {g[0]:.1f} / "
              f"{g[-1]:.1f}; lowest road {t['y'].min():.1f}; covered {p[0]:.0f}-{p[1]:.0f}" if p else "no cover")
        if t.get("joined"):
            print(f"    joined: {t['joined'][0]:.0f} m before, {t['joined'][1]:.0f} m after")
        if t.get("conflicts"):
            worst = max(t["conflicts"], key=lambda c: c[1])
            print(f"    ! under buildings too shallow at {len(t['conflicts'])} points "
                  f"(worst {worst[1]:.1f} m short at s={worst[0]:.0f})")


def road_item(t):
    """A tube's Road: a profile road at the profile's heights, its kit."""
    ET.register_namespace("components", NS)
    title = f"{t['tunnel']} tube {t['tube']}"
    lanes = lanes_spec(t["lanes"])
    half = ao.road_half_width(lanes)
    item = ET.Element("item", name=title, enabled="true")
    item.append(ao.transform_xml((0, 0, 0)))
    comps = ET.SubElement(item, "components")
    ET.SubElement(comps, f"{{{NS}}}SplinePath", {
        "SplinePath.interpolation": "0", "SplinePath.closed": "false", "SplinePath.tension": "0",
        "SplinePath.arcLengthSamplesPerSegment": "4", "SplinePath.includeDisabledPoints": "false"})
    # Over the river-bed layer too: the approaches cross dry basins painted as bed.
    crossable = sum(1 << layer for layer in (ao.CONCRETE, ao.RIVER_BED, ao.ASPHALT, ao.GRASS, ao.SOIL))
    ET.SubElement(comps, f"{{{NS}}}Road", {
        "Road.terrainObjectName": TERRAIN, "Road.halfWidth": f"{half:g}", "Road.edgeHalfWidth": f"{half + ao.ROAD_EDGE:g}",
        "Road.strength": "1", "Road.carveDepth": "0.12", "Road.layer": str(ao.ASPHALT),
        "Road.crossableLayers": str(crossable), "Road.sampleSpacing": "2", "Road.simplifyTolerance": "0.05",
        "Road.lanes": lanes, "Road.softEdge": f"{ao.ROAD_EDGE:g}", "Road.wear": "0.6", "Road.curbs": "false",
        "Road.profileHeights": "true", "Road.roofCover": f"{ROOF_COVER:g}",
        "Road.profileMargin": f"{PROFILE_MARGIN:g}",
        "Road.tunnelFlood": f"{FLOOD.get((t['tunnel'], t['tube']), 0.0):g}"})
    kit = ET.SubElement(comps, f"{{{NS}}}RoadKit", {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET})
    rows = ET.SubElement(kit, "RoadKit.rows")
    for row in apocalypse_road_kit.rows(lanes, False, title, DENSITY):
        ET.SubElement(rows, "item", row)
    points = ET.SubElement(item, "children")
    for k, ((x, z), y) in enumerate(zip(t["points"], t["y"])):
        point = ET.SubElement(points, "item", name=f"Point {k + 1}", enabled="true")
        point.append(ao.transform_xml((round(float(x), 3), round(float(y), 3), round(float(z), 3))))
        ET.SubElement(point, "components")
        ET.SubElement(point, "children")
    return item


def road_tunnels_xml():
    attributes = {
        "terrainObjectName": "", "surfaceMaterial": "Engine/Core/Assets/Roads/Materials/deck_asphalt.material",
        "wallMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_tile.material",
        "ceilingMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_tile.material",
        "structureMaterial": "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material",
        "lightMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_light.material",
        "clearance": "4.8", "catwalkSide": "1", "catwalkWidth": "0.9", "catwalkHeight": "0.8", "curbWidth": "0.3",
        "curbHeight": "0.25", "lightHeight": "0.15", "lightDrop": "0.35", "entranceFrame": "1.2", "crownRise": "0",
        "step": "4", "colliders": "true"}
    return "<components:RoadTunnels " + " ".join(f'RoadTunnels.{k}="{v}"' for k, v in attributes.items()) + " />"


def clear_bore():
    """The volume edit files older runs wrote (headed BORE_MARK) emptied of their lines;
    files left with nothing removed. Returns how many lines went."""
    removed = 0
    for path in DATA.glob("*.volumeedit"):
        lines = path.read_text(encoding="utf-8").splitlines()
        if not any(line.startswith(BORE_MARK) for line in lines):
            continue
        removed += sum(1 for line in lines if line.strip() and not line.startswith("#"))
        path.unlink()
    return removed


def views(items):
    """Camera views: tube 1 of each tunnel at each portal (25 m out from it along the road, eye
    height over the roadbed), and inside it under the river."""
    out = []
    for t in items:
        p = portals(t)
        if t["tube"] != 1 or not p:
            continue
        pts, y, s = t["points"], t["y"], t["s"]
        manhattan_first = abs(pts[0][0] - 1000.0) < abs(pts[-1][0] - 1000.0)
        for end in (0, 1):
            portal = p[end]
            eye_s = max(portal - 25.0, 0.0) if end == 0 else min(portal + 25.0, s[-1])
            eye = (np.interp(eye_s, s, pts[:, 0]), float(np.interp(eye_s, s, y)) + 1.7, np.interp(eye_s, s, pts[:, 1]))
            target = (np.interp(portal, s, pts[:, 0]), float(np.interp(portal, s, y)) + 2.5,
                      np.interp(portal, s, pts[:, 1]))
            shore = "Manhattan" if (end == 0) == manhattan_first else FAR_SHORE[t["tunnel"]]
            out.append((f"{t['tunnel']} {shore} entrance view", eye, target))
        k = min(max(int(np.argmin(y)), 1), len(pts) - 6)
        ahead = pts[k + 5] - pts[k]
        ahead /= np.hypot(*ahead)
        right = np.array([ahead[1], -ahead[0]])
        eye = pts[k] - right * 1.6
        out.append((f"{t['tunnel']} inside view", (eye[0], y[k] + 1.7, eye[1]),
                    (pts[k + 5][0] - right[0] * 1.6, y[k + 5] + 1.4, pts[k + 5][1] - right[1] * 1.6)))
    return out


def apply(text, items):
    # The tubes' roads.
    xml = group(items)
    ET.indent(xml, "  ")
    body = ET.tostring(xml, encoding="unicode").replace("ns0:", "components:")
    body = re.sub(r' xmlns:\w+="urn:engine-components"', "", body)
    existing = re.search(rf'\n(\s*)<item name="{GROUP}"[^>]*>.*?\n\1</item>', text, re.S)
    if existing:
        indent, start, end = existing.group(1), existing.start(), existing.end()
    else:
        outskirts = re.search(rf'\n(\s*)<item name="{ao.ROADS_GROUP}"[^>]*>.*?\n\1</item>', text, re.S)
        assert outskirts, "no Outskirts roads group"
        indent, start, end = outskirts.group(1), outskirts.end(), outskirts.end()
    text = text[:start] + "\n" + "\n".join(indent + line for line in body.split("\n")) + text[end:]
    # RoadTunnels on the terrain.
    terrain = text.index(f'<item name="{TERRAIN}"')
    components_end = text.index("\n      </components>", terrain)
    block = text[terrain:components_end]
    found = re.search(r"\n\s*<components:RoadTunnels [^>]*/>", block)
    line = "\n        " + road_tunnels_xml()
    if found:
        text = text[:terrain + found.start()] + line + text[terrain + found.end():]
    else:
        text = text[:components_end] + line + text[components_end:]
    # Every tunnel view this tool wrote before (names changed over time), then the new ones.
    text = re.sub(rf'    <item name="{VIEW_PATTERN}"[^>]*>.*?\n    </item>\n', "", text, flags=re.S)
    anchor = text.index("    <item name=\"Ruins collapsed view\"")
    text = text[:anchor] + "".join(view_xml(*v) for v in views(items)) + text[anchor:]
    return text


if __name__ == "__main__":
    elements = json.loads(ao.OSM.read_text(encoding="utf-8"))["elements"]
    heights = ao.heights()
    raw = SCENE.read_bytes().decode("utf-8")
    crlf = "\r\n" in raw
    text = raw.replace("\r\n", "\n")
    roads = scene_roads(text)
    items = tubes(elements, heights)
    join_ends(items, text, elements, heights, roads)
    for t in items:   # resampled as profile_items does, for the fill and the floors
        t["points"], t["s"] = resample(t["points"], STEP)
    # The fill is a one-off step: done when no floors are kept yet (or with --refill); a rerun
    # over filled ground would fill a little more round its edges each time.
    first = not FLOORS.exists() or "--refill" in sys.argv[1:]
    kept = floors(items, heights)
    buildings = building_footprints()
    filled, fill = fill_hollows(items, heights, buildings) if first else (heights, np.zeros_like(heights))
    profile_items(items, filled, buildings, roads)
    follow_floors(items, kept)
    for t in items:   # streets last: following a cut's floor must not take a junction
        at_grade_at_streets(t, roads)
    print(f"approach hollows: {int((fill >= FILL_MIN).sum())} height samples filled, "
          f"up to {float(fill.max()):.1f} m")
    report(items)
    # The tunnels' entrances are set by hand in the scene since 2026-12-10 (points moved and
    # their heights set as in the editor): a run would overwrite them. --regenerate rebuilds
    # the group from OpenStreetMap anyway.
    if "--dry" not in sys.argv[1:] and "--regenerate" not in sys.argv[1:]:
        raise SystemExit("the Tunnels group is hand-authored: pass --regenerate to rebuild it (losing the hand edits), "
                         "or --dry to report")
    if "--dry" not in sys.argv[1:]:
        text = apply(text, items)
        SCENE.write_bytes((text.replace("\n", "\r\n") if crlf else text).encode("utf-8"))
        FLOORS.write_text(json.dumps(kept), encoding="utf-8")
        if (fill >= FILL_MIN).any():
            write_heights(filled)
            print(f"paved {pave_fill(fill)} samples; raised {raise_objects(fill)} placed objects")
        print(f"wrote {len(items)} tubes; removed {clear_bore()} bore edits of older runs")
