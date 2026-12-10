"""The river tunnels in the abandoned city (.md/bridges_plan.md "Tunnels", phase 4): the
Lincoln (three tubes), Holland, Queens-Midtown and Brooklyn-Battery Tunnels (two each) from
OpenStreetMap, each tube a Road in the "Tunnels" group of manhattan_apocalypse.scene with
its tunnel stretch (Road.tunnels), lined by the terrain's RoadTunnels and bored into the
volume terrain (the TerrainManager's volume edits, as the editor's "Bore tunnels" saves
them; tools/road_tunnel_bore.py).

  Tubes      OSM motorway ways tagged tunnel=yes with one of the four names, joined end to
             start into one run per tube; ways mapped a lane each side by side (Queens-
             Midtown) merged into one road with their lanes added.
  Profile    the road leaves each tunnel entrance (OSM's ends: where the way goes under) at
             the ground's height and falls at GRADE until it lies COVER under the ground
             (the river bed under the rivers), that depth limited to GRADE as well.
  Stretch    the tunnel stretch runs where the ground stands BOX_COVER or more over the road;
             before it, the open cut down to it (the bore's cuts). RoadTunnels' box sections
             (BOX_SECTION) take the road to where the round tube fits.
  Traffic    a RoadKit on each tube: the setting's jammed tubes (DENSITY).

Data: OpenStreetMap (c) OpenStreetMap contributors, ODbL; the outskirts' Overpass cache
(.local/apocalypse/outskirts/osm_roads.json, tools/apocalypse_outskirts.py --refresh).

  python tools/apocalypse_tunnels.py [--dry]    (--dry: report the tubes; nothing written)

A run replaces its own group, RoadTunnels and volume edits, and keeps the rest of the scene.
"""

import json
import math
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_outskirts as ao  # noqa: E402
import apocalypse_road_kit  # noqa: E402
import city_ground  # noqa: E402
import road_tunnel_bore  # noqa: E402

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
GRADE = 0.04                # the tubes' steepest grade (Lincoln ~3.5-4 %)
COVER = 14.0                # m of ground over the road where the round tube runs
BOX_COVER = 7.5             # m over the road where the tunnel's roof starts (box section; Road.tunnelRoofs)
TRENCH_COVER = 1.0          # m over the road where the open trench down to it starts (Road.tunnels)
BOX_SECTION = 80.0          # RoadTunnels.boxSection: to where the round tube's cover is reached
DENSITY = {"packed": apocalypse_road_kit.DENSITY["packed"], "normal": apocalypse_road_kit.DENSITY["normal"]}
# Standing water (Road.tunnelFlood, metres over the lowest roadbed point): one flooded tunnel,
# pooled where it dips under the harbor.
FLOOD = {("Brooklyn-Battery Tunnel", 1): 1.5, ("Brooklyn-Battery Tunnel", 2): 1.5}
TUNNEL_SETTINGS = {"clearance": 4.8, "catwalk_side": 1, "catwalk_width": 0.9, "curb_width": 0.3,
                   "bore_margin": 1.6, "box_section": BOX_SECTION, "round_bore": True, "cut_widening": 0.6,
                   "bore_detail": 2}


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


def profile(ground_along, s):
    """Road heights along a tube: down from each entrance at GRADE, no higher than COVER under
    the ground (that depth limited to GRADE too)."""
    length = s[-1]
    # No steeper than GRADE from either entrance.
    v = np.maximum(ground_along[0] - GRADE * s, ground_along[-1] - GRADE * (length - s))
    need = ground_along - COVER
    # The lower envelope of need with slopes of at most GRADE.
    deep = np.array([np.min(need + GRADE * np.abs(s - t)) for t in s])
    return np.maximum(v, deep)


def tubes(elements, heights):
    out = []
    by_tunnel = {}
    for name, lanes, pts in merge(join(tube_ways(elements))):
        pts, s = resample(pts, STEP)
        g = ao.bilinear(heights, pts[:, 0], pts[:, 1]).astype(np.float64)
        y = profile(g, s)
        covered = np.nonzero(g - y >= BOX_COVER)[0]
        span = (float(s[covered[0]]), float(s[covered[-1]])) if len(covered) else None
        sunk = np.nonzero(g - y >= TRENCH_COVER)[0]
        trench = (min(float(s[sunk[0]]), span[0]), max(float(s[sunk[-1]]), span[1])) if span else None
        index = by_tunnel[name] = by_tunnel.get(name, 0) + 1
        out.append({"tunnel": name, "tube": index, "lanes": lanes, "points": pts, "s": s, "ground": g, "y": y,
                    "span": span, "trench": trench})
    return out


def report(items):
    for t in items:
        g, y, s = t["ground"], t["y"], t["s"]
        span = t["span"]
        print(f"{t['tunnel']} tube {t['tube']}: {s[-1]:.0f} m, {t['lanes']} lanes, entrances "
              f"({t['points'][0][0]:.0f}, {t['points'][0][1]:.0f}) ground {g[0]:.1f} / "
              f"({t['points'][-1][0]:.0f}, {t['points'][-1][1]:.0f}) ground {g[-1]:.1f}; lowest road {y.min():.1f}; "
              f"trench {t['trench'][0]:.0f}-{t['trench'][1]:.0f}, roof {span[0]:.0f}-{span[1]:.0f} "
              f"(on grade {t['trench'][0]:.0f} m / {s[-1] - t['trench'][1]:.0f} m)"
              if span else "no stretch")


CACHE = ROOT / ".local" / "apocalypse" / "tunnels"
LAST_BORE = CACHE / "last_bore.json"     # the edits the last run added (to replace them on a rerun)


def lanes_spec(lanes):
    return " ".join([f"T{LANE_WIDTH:g}>"] * lanes)


def road_item(t):
    """A tube's Road: its points at the profile's heights, its tunnel stretch, the kit."""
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
    crossable = sum(1 << layer for layer in (ao.CONCRETE, ao.ASPHALT, ao.GRASS, ao.SOIL))
    ET.SubElement(comps, f"{{{NS}}}Road", {
        "Road.terrainObjectName": TERRAIN, "Road.halfWidth": f"{half:g}", "Road.edgeHalfWidth": f"{half + ao.ROAD_EDGE:g}",
        "Road.strength": "1", "Road.carveDepth": "0.12", "Road.layer": str(ao.ASPHALT),
        "Road.crossableLayers": str(crossable), "Road.sampleSpacing": "2", "Road.simplifyTolerance": "0.05",
        "Road.lanes": lanes, "Road.softEdge": f"{ao.ROAD_EDGE:g}", "Road.wear": "0.6", "Road.curbs": "false",
        "Road.tunnels": f"{t['trench'][0]:.1f}-{t['trench'][1]:.1f}",
        "Road.tunnelRoofs": f"{t['span'][0]:.1f}-{t['span'][1]:.1f}",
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


def group(items):
    ET.register_namespace("components", NS)
    out = ET.Element("item", name=GROUP, enabled="true", static="true")
    out.append(ao.transform_xml((0, 0, 0)))
    ET.SubElement(out, "components")
    children = ET.SubElement(out, "children")
    for t in items:
        children.append(road_item(t))
    return out


def road_tunnels_xml():
    o = TUNNEL_SETTINGS
    attributes = {
        "terrainObjectName": "", "surfaceMaterial": "Engine/Core/Assets/Roads/Materials/deck_asphalt.material",
        "wallMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_tile.material",
        "ceilingMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_tile.material",
        "structureMaterial": "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material",
        "lightMaterial": "Engine/Core/Assets/Roads/Materials/tunnel_light.material",
        "clearance": f"{o['clearance']:g}", "catwalkSide": str(o["catwalk_side"]),
        "catwalkWidth": f"{o['catwalk_width']:g}", "catwalkHeight": "0.8", "curbWidth": f"{o['curb_width']:g}",
        "curbHeight": "0.25", "lightHeight": "0.15", "lightDrop": "0.35", "entranceFrame": "1.2", "crownRise": "0",
        "step": "4", "colliders": "true", "boreMargin": f"{o['bore_margin']:g}", "boxSection": f"{o['box_section']:g}",
        "roundBore": "true", "cutWidening": f"{o['cut_widening']:g}", "boreDetail": str(o["bore_detail"])}
    return "<components:RoadTunnels " + " ".join(f'RoadTunnels.{k}="{v}"' for k, v in attributes.items()) + " />"


def bore(items, heights):
    """Every tube's bore (grid space), in order."""
    ground = lambda x, z: float(ao.bilinear(heights, [x], [z])[0])
    edits = []
    for t in items:
        if not t["span"]:
            continue
        half = ao.road_half_width(lanes_spec(t["lanes"]))
        edits += road_tunnel_bore.bore_edits(t["points"], t["y"], half, t["trench"], ground, roof=t["span"],
                                             **TUNNEL_SETTINGS)
    return edits


def write_bore(edits):
    """The bore into the cells' .volumeedit files (cell space, each edit in the cell holding the
    centre of its bounds), as TerrainManager::AddVolumeEdit saves them; lines the last run wrote
    go, any other edits stay. The scene keeps no list of them: the files are what loads (a scene
    read from disk does not restore its listed edits, its cellDataGeneration "0" reading back
    as a number). Returns {cell: lines} for the record."""
    last = json.loads(LAST_BORE.read_text(encoding="utf-8")) if LAST_BORE.exists() else {}
    ours = {key: [road_tunnel_bore.file_line(e) for e in cell_edits]
            for key, cell_edits in road_tunnel_bore.to_cells(edits, city_ground.SPAN).items()}
    header = ("# Volume terrain edits (TerrainVolumeEdit), cell space, applied in order.",)
    cells = set(ours) | {tuple(int(v) for v in key.split(",")) for key in last}
    for cell in cells:
        path = DATA / f"{cell[0]}_{cell[1]}.volumeedit"
        previous = set(last.get(f"{cell[0]},{cell[1]}", []))
        kept = []
        if path.exists():
            kept = [line for line in path.read_text(encoding="utf-8").splitlines()
                    if line.strip() and not line.startswith("#") and line not in previous]
        lines = kept + ours.get(cell, [])
        if lines:
            path.write_text("\n".join(header + ("# The river tunnels' bore (tools/apocalypse_tunnels.py).",) +
                                       tuple(lines)) + "\n", encoding="utf-8", newline="\n")
        elif path.exists():
            path.unlink()
    return {f"{k[0]},{k[1]}": v for k, v in ours.items()}


def views(items, heights):
    """Camera views: tube 1 of each tunnel from outside each entrance, and inside it under the river."""
    out = []
    for t in items:
        if t["tube"] != 1 or not t["span"]:
            continue
        pts, y, s, g = t["points"], t["y"], t["s"], t["ground"]
        for end in (0, -1):
            inward = pts[1 if end == 0 else -2] - pts[end]
            inward /= np.hypot(*inward)
            side = "west" if abs(inward[0]) > abs(inward[1]) and inward[0] > 0 else \
                   "east" if abs(inward[0]) > abs(inward[1]) else "north" if inward[1] > 0 else "south"
            eye = pts[end] - inward * 45.0
            eye_y = float(ao.bilinear(heights, [eye[0]], [eye[1]])[0]) + 4.0
            k = int(np.argmin(np.abs(s - (t["span"][0] if end == 0 else t["span"][1]))))
            target = (pts[k][0], y[k] + 2.0, pts[k][1])
            out.append((f"{t['tunnel']} {side} entrance view", (eye[0], eye_y, eye[1]), target))
        k = int(np.argmin(y))
        k = min(max(k, 1), len(pts) - 6)
        ahead = pts[k + 5] - pts[k]
        ahead /= np.hypot(*ahead)
        right = np.array([ahead[1], -ahead[0]])
        eye = pts[k] - right * 1.6
        out.append((f"{t['tunnel']} inside view", (eye[0], y[k] + 1.7, eye[1]),
                    (pts[k + 5][0] - right[0] * 1.6, y[k + 5] + 1.4, pts[k + 5][1] - right[1] * 1.6)))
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



def apply(text, items, heights):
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
    # The bore: the cells' volume edit files.
    record = write_bore(bore(items, heights))
    # The views, at the top level after the last view.
    for name, eye, target in views(items, heights):
        old = re.search(rf'    <item name="{re.escape(name)}"[^>]*>.*?\n    </item>\n', text, re.S)
        if old:
            text = text[:old.start()] + text[old.end():]
    anchor = text.index("    <item name=\"Ruins collapsed view\"")
    text = text[:anchor] + "".join(view_xml(*v) for v in views(items, heights)) + text[anchor:]
    return text, record, sum(len(v) for v in record.values())


if __name__ == "__main__":
    elements = json.loads(ao.OSM.read_text(encoding="utf-8"))["elements"]
    heights = ao.heights()
    items = tubes(elements, heights)
    report(items)
    if "--dry" not in sys.argv[1:]:
        raw = SCENE.read_bytes().decode("utf-8")
        crlf = "\r\n" in raw
        text, record, count = apply(raw.replace("\r\n", "\n"), items, heights)
        SCENE.write_bytes((text.replace("\n", "\r\n") if crlf else text).encode("utf-8"))
        CACHE.mkdir(parents=True, exist_ok=True)
        LAST_BORE.write_text(json.dumps(record), encoding="utf-8")
        print(f"wrote {len(items)} tubes, {count} bore edits")
