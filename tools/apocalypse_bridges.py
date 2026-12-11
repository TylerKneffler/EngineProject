"""The bridges joining Manhattan to the outskirts in the abandoned city (.md/bridges_plan.md phase 5):
one crossing per water section of the real bridges, laid into manhattan_apocalypse.scene as the
"Bridges" group of ordinary scene objects.

  Road       each section a profile Road (Road.profileHeights) along the bridge's OpenStreetMap
             centre line, shore to shore: from END_MARGIN onto the land at one side of its water
             section to the other (user, 2026-12-11: the bridges end at the water's edge, not in
             the city). The deck leaves each shore end at the ground and climbs at RAMP at most
             towards its design height, so a crossing narrower than its real approaches peaks
             lower than the real deck. The road system makes the stretches higher than
             deckAbove over the ground decks (RoadDecks on the terrain). Its ends run on to the
             street or outer road they meet (connect: the tunnels' joints, else the shortest
             way along the OSM roads, else a merging curve), so the network joins them.
  Structure  by the section's kind, fitted between the shore ends (the real spans where they
             fit, else shortened together), each part its own object the editor shows and moves:
               suspension  anchorages at the shore ends, towers inside them (Brooklyn: the
                           modelled granite tower prefab, its roadway arches at the deck; the
                           others a generated steel BridgeTower), a BridgeCable per cable and
                           span (Brooklyn's with its diagonal stays), stiffening trusses
                           (BridgeTruss) along the spans, pitched up the deck;
               cantilever  BridgeTruss spans with the Cantilever profile (the Queensboro);
               arch        deck arches (BridgeTruss Deck / Arch: Washington, Alexander Hamilton);
               swing       a through truss over the swing span on a pivot pier (the Harlem River);
               lift        a through truss between two lift towers (BridgeTower Lift);
               truss       a through truss (the RFK's Bronx Kill span).
             Piers: a BridgePier every PIER_SPACING under the deck outside the spans where the
             deck stands PIER_MIN over the ground (River piers in the water).
  Traffic    a RoadKit on each road (the setting's abandoned cars and wrecks, DENSITY).

Each section's dimensions (deck height, spans, towers, cables) are in CROSSINGS: real ones where
the HAER sheet gives them (Brooklyn), else published figures from memory, marked approximate in
.md/bridges_plan.md. A section's main span is centred on its water section's middle.

Data: OpenStreetMap (c) OpenStreetMap contributors, ODbL; the outskirts' Overpass cache
(.local/apocalypse/outskirts/osm_roads.json, tools/apocalypse_outskirts.py --refresh).

  python tools/apocalypse_bridges.py [--dry] [--cook] [--grade] [--only <name>] [--shots <file>]
      --cook: build the Brooklyn tower in Blender (tools/blender/bridge_tower_brooklyn.py), cook
              it (PropCook), its granite texture and material, and its prefab; then lay the bridges
      --grade: one-off: cut and fill the ground under each road's on-grade stretches to at most
              GRADE (world.heights, from .local/bridges/world.heights.before, kept on the first
              run), placed objects moved with it, then lay the bridges on the graded ground
      --dry:  report the sections, nothing written
      --shots: write a GameBackendCapture shot file looking up each bridge's two approaches

A run replaces its own group, RoadDecks and views, and keeps the rest of the scene.
"""

import json
import math
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from scipy import sparse
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_outskirts as ao  # noqa: E402
import apocalypse_road_kit  # noqa: E402
import apocalypse_tunnels as at  # noqa: E402
import building_materials  # noqa: E402
import city_ground  # noqa: E402
import terrain_object_archive as toa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SCENE = ao.SCENE
NS = ao.NS
GROUP = "Bridges"
TERRAIN = "Manhattan terrain"
ASSETS = ROOT / "Engine" / "Core" / "Assets"
BROOKLYN = ASSETS / "Apocalypse" / "Bridges" / "Brooklyn"
TOWER_PREFAB = "Assets/Apocalypse/Bridges/Brooklyn/BrooklynTower.prefab"
GRANITE = "Engine/Core/Assets/Apocalypse/Bridges/Brooklyn/Materials/granite.material"
CONCRETE = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material"
STEEL = "Engine/Core/Assets/Roads/Materials/bridge_steel.material"
CABLE = "Engine/Core/Assets/Roads/Materials/cable_paint.material"
CUBE = "Assets/Mesh/diagnostic_cube.obj"
BLENDER = Path("C:/Program Files/Blender Foundation/Blender 4.5/blender.exe")
PROPCOOK = ROOT / "build" / "RelWithDebInfo" / "PropCook.exe"

FT = 0.3048
WATER = 0.0                 # the harbour's level (the WaterBody's)
LAND = 0.5                  # m over the water: ground from here on is the shore
END_MARGIN = 15.0           # m a bridge runs onto the shore past the water's edge (its ends)
RAMP = 0.08                 # the deck's steepest grade up from a shore end towards its design height
STEP = 10.0                 # m between the road's points
BLUFF_REACH = 200.0         # m past the water a bank rising to the deck carries the bridge to its top
BLUFF_SLACK = 3.0           # m under the deck's design height that counts as the bank's top
MIN_SIDE = 50.0             # m from an anchorage to its tower at least (a suspension span fitted to the water)
CORRIDOR = 40.0             # m either side of a section's axis where its OSM ways count
PIER_SPACING = 40.0         # m between approach piers
PIER_MIN = 5.0              # m of deck over the ground for a pier
DECK_ABOVE = 0.3            # Road.deckAbove: a deck starts this little over the ground (no step at its ends)
FLUSH_BLEND = 20.0          # m from a shore end over which the deck leaves the road's middle ground for its highest
DIP_REACH = 150.0           # m: the longest dip a joint bridges (an overpass), longer ones it runs through
GRADE = 0.08                # the steepest a joint runs on the ground once graded (--grade)
GRADE_PIN = 2.0             # m over the ground: a road point this high (a deck) keeps its height when grading
JUNCTION_GIVE = 1.5         # m a road's junction with a street may move when grading
SHOULDER_SLOPE = 2.0        # m out per m of cut or fill: the graded road's side slopes
SHOULDER_MAX = 20.0         # m: the widest side slope
HEIGHTS_BEFORE = ROOT / ".local" / "bridges" / "world.heights.before"
FILL_TOP = 0.55             # m under the road where an approach fill's top stands (the deck's slab over it)
LANE = 3.4
CABLE_CLEAR = 6.0           # m from a main cable's low point down to the deck at least
ANCHOR_RISE = 1.2           # m over the deck where a cable enters its anchorage housing
HOUSING_LENGTH = 10.0       # m the housing runs back from the anchorage's face
ANCHORAGE_LENGTH = 40.0     # m of an anchorage block along the road (under the deck, inside the shore end)
ROUTE_STEP = 10.0           # m between the OSM road graph's points
ROUTE_ENTRY = 60.0          # m from a bridge road's end the OSM roads may be entered
ROUTE_REACH = 1500.0        # m: the longest way along the OSM roads to a scene road
MERGE_REACH = 400.0         # m: the farthest merging curve to a road ahead (last resort)
JOIN_GRADE = 0.6            # the steepest ground (over 10 m) a joint may run on (a terrace edge is steeper)
OWN_FREE = 40.0             # m round a bridge end where its joint may still pass near its own line
TREE_CLEAR = 25.0           # m: trees under a road lower than this over the ground are cleared
TOWER_BASE = 6.0            # the Brooklyn tower model's foot below its waterline (its pivot)


def lanes(each_way, median=0.0):
    middle = [f"M{median:g}"] if median > 0 else []
    return " ".join([f"T{LANE:g}<"] * each_way + middle + [f"T{LANE:g}>"] * each_way)


def pairs(width, gap=2.6):
    """Four cables in pairs over a portal's two legs `width` apart."""
    return (-width / 2 - gap / 2, -width / 2 + gap / 2, width / 2 - gap / 2, width / 2 + gap / 2)


def suspension(main, side, deck, tower, cables, diameter, **extra):
    return dict(kind="suspension", main=main, side=side, deck=deck, tower=tower, cables=cables, diameter=diameter,
                **extra)


# Sections: OSM name, which of its water sections (0: the only or the first by x; "west", "east",
# "north", "south" pick by the cluster's centre), lanes each way, and the structure.
CROSSINGS = [
    dict(name="Brooklyn Bridge", osm="Brooklyn Bridge", lanes=3, median=5.6,
         **suspension(1595.5 * FT, (930 * FT, 930 * FT), 110 * FT + 7.5 * FT, dict(prefab=True, height=276.5 * FT, road=35.81),
                      (-13.6, -2.4, 2.4, 13.6), 15.75 * 0.0254, crown=5.5, stays=24, stay_reach=120.0, sag=128 * FT,
                      stiffening=("Deck", "Warren", 5.0), anchorage=GRANITE)),
    dict(name="Manhattan Bridge", osm="Manhattan Bridge", lanes=3,
         **suspension(448.0, (221.0, 221.0), 41.0, dict(style="Portal", height=102.0, width=34.0, leg=5.0),
                      pairs(34.0), 0.53, sag=45.0, stiffening=("Deck", "Warren", 7.4))),
    dict(name="Williamsburg Bridge", osm="Williamsburg Bridge", lanes=3,
         **suspension(488.0, (181.0, 181.0), 41.0, dict(style="Lattice", height=102.0, width=36.0, leg=6.0),
                      pairs(36.0), 0.47, sag=54.0, side_suspended=False, stiffening=("Through", "Warren", 12.0))),
    dict(name="George Washington Bridge", osm="George Washington Bridge Upper Level", lanes=4, bluff_reach=450.0,
         **suspension(1067.0, (186.0, 198.0), 65.0, dict(style="Lattice", height=184.0, width=36.0, leg=9.0),
                      pairs(36.0), 0.91, sag=99.7, side_suspended=False, stiffening=("Deck", "Warren", 9.0))),
    dict(name="Queensboro Bridge", osm="Queensboro Bridge", lanes=2, kind="cantilever", deck=40.0,
         spans=(143.0, 360.0, 192.0, 300.0, 140.0), height=30.0, both=True),
    dict(name="RFK Bridge Hell Gate span", osm="Robert F. Kennedy Bridge", section="east", lanes=3,
         **suspension(421.0, (216.0, 216.0), 44.0, dict(style="Portal", height=96.0, width=30.0, leg=4.5),
                      (-15.0, 15.0), 0.52, sag=42.0, side_suspended=False, stiffening=("Deck", "Warren", 7.0))),
    dict(name="RFK Bridge Harlem River lift span", osm="Robert F. Kennedy Bridge", section="west", lanes=3,
         kind="lift", deck=17.0, span=94.0, lift=40.0, hub=True),
    dict(name="RFK Bridge Bronx Kill span", osm="Robert F. Kennedy Bridge", section="north", lanes=3,
         kind="truss", deck=17.0, span=117.0, height=10.0, hub=True),
    dict(name="Washington Bridge", osm="Washington Bridge", lanes=2, kind="arch", deck=41.0,
         arches=(155.0, 155.0), rise=30.0),
    dict(name="Alexander Hamilton Bridge", osm="Alexander Hamilton Bridge", lanes=3, kind="arch", deck=31.0,
         arches=(168.0,), rise=24.0),
    dict(name="Macombs Dam Bridge", osm="Macombs Dam Bridge", lanes=2, kind="swing", deck=10.0, span=126.0),
    dict(name="145th Street Bridge", osm="145th Street Bridge", lanes=2, kind="swing", deck=10.0, span=91.0),
    dict(name="Madison Avenue Bridge", osm="Madison Avenue Bridge", lanes=2, kind="swing", deck=10.0, span=91.0),
    dict(name="Third Avenue Bridge", osm="Third Avenue Bridge", lanes=2, kind="swing", deck=10.0, span=107.0),
    dict(name="Willis Avenue Bridge", osm="Willis Avenue Bridge", lanes=2, kind="swing", deck=10.0, span=107.0),
    dict(name="University Heights Bridge", osm="University Heights Bridge", lanes=2, kind="swing", deck=10.0,
         span=82.0),
    dict(name="Broadway Bridge", osm="Broadway Bridge", lanes=1, kind="lift", deck=10.0, span=93.0, lift=35.0),
    dict(name="Roosevelt Island Bridge", osm="Roosevelt Island Bridge", lanes=1, kind="lift", deck=12.0, span=127.0,
         lift=30.0),
]


# --- assets -------------------------------------------------------------------------------

def cook_tower():
    """The Brooklyn tower: Blender model -> OBJ -> PropCook mesh, the granite material, its prefab."""
    subprocess.run([str(BLENDER), "--background", "--python", str(ROOT / "tools/blender/bridge_tower_brooklyn.py")],
                   check=True, stdout=subprocess.DEVNULL)
    meshes, materials = BROOKLYN / "Meshes", BROOKLYN / "Materials"
    meshes.mkdir(parents=True, exist_ok=True)
    materials.mkdir(parents=True, exist_ok=True)
    source = ROOT / ".local/apocalypse/blender/brooklyn_tower.obj"
    subprocess.run([str(PROPCOOK), str(source), str(meshes), "--name", "BrooklynTower", "--lods", "1500",
                    "--sink", "0", "--mesh-asset", "Assets/Apocalypse/Bridges/Brooklyn/Meshes",
                    "--prefab-dir", str(BROOKLYN), "--material",
                    "Assets/Apocalypse/Bridges/Brooklyn/Materials/granite.material"], check=True,
                   stdout=subprocess.DEVNULL)
    # The tower collides (a static mesh collider on its own mesh).
    prefab = BROOKLYN / "BrooklynTower.prefab"
    text = prefab.read_text(encoding="utf-8")
    if "MeshObjectCollider" not in text:
        text = text.replace(
            '<components:Material ',
            '<components:MeshObjectCollider MeshObjectCollider.collisionEnabled="true" '
            'MeshObjectCollider.meshPath="Assets/Apocalypse/Bridges/Brooklyn/Meshes/BrooklynTower_LOD0.mesh" '
            'MeshObjectCollider.convex="false" />\n      <components:RigidBody RigidBody.bodyType="Static" '
            'RigidBody.mass="1" RigidBody.useGravity="false" RigidBody.friction="0.85" RigidBody.restitution="0" />\n'
            '      <components:Material ', 1)
        prefab.write_text(text, encoding="utf-8")
    # Granite: ambientCG Bricks008 (CC0; coursed rock-faced ashlar), triplanar, tinted to the
    # towers' buff granite (HAER sheet: "buff granite above the waterline").
    folder = building_materials.ensure_set("Bricks008")
    building_materials.cook("Bricks008", folder, folder)
    cooked = folder
    material = {
        "version": 1, "baseColor": [1.0, 1.0, 1.0], "baseColorTextureTint": [0.86, 0.80, 0.70],
        "specularModel": "MetallicRoughness", "metallic": 0, "roughness": 1.0, "castsShadows": True,
        "doubleSided": False, "normalScale": 1, "useVertexColors": False, "triplanarScale": 5.0,
        "baseColorTexture": building_materials.asset(cooked / "Bricks008_Color.ktx2"),
        "normalTexture": building_materials.asset(cooked / "Bricks008_Normal.ktx2"),
        "metallicRoughnessTexture": building_materials.asset(cooked / "Bricks008_ORM.ktx2"),
        "occlusionTexture": building_materials.asset(cooked / "Bricks008_ORM.ktx2"),
    }
    (materials / "granite.material").write_text(json.dumps(material, indent=4) + "\n", encoding="utf-8")


# --- sections -----------------------------------------------------------------------------

def bridge_points(elements, name):
    """Points every 5 m along the OSM bridge ways of a crossing (x, z)."""
    out = []
    for e in elements:
        tags = e.get("tags", {})
        if tags.get("bridge", "no") in ("no", "") or "geometry" not in e:
            continue
        if (tags.get("bridge:name") or tags.get("name")) not in (name, name.replace("Upper Level", "(upper level)")):
            continue
        x, z = city_ground.local(np.array([p["lon"] for p in e["geometry"]]),
                                 np.array([p["lat"] for p in e["geometry"]]))
        pts = np.column_stack([np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)])
        for a, b in zip(pts[:-1], pts[1:]):
            n = max(1, int(np.hypot(*(b - a)) / 5.0))
            out += [a + (b - a) * k / n for k in range(n)]
        out.append(pts[-1])
    return np.array(out)


def water_sections(points, heights):
    """[(centre, points)] of the bridge's points over water, clustered (60 m links)."""
    ground = ao.bilinear(heights, points[:, 0], points[:, 1])
    wet = points[ground < WATER]
    if len(wet) < 4:
        return []
    pairs = cKDTree(wet).query_pairs(60.0, output_type="ndarray")
    graph = sparse.coo_matrix((np.ones(len(pairs)), (pairs[:, 0], pairs[:, 1])), shape=(len(wet), len(wet)))
    count, label = connected_components(graph, directed=False)
    out = [(wet[label == k].mean(axis=0), wet[label == k]) for k in range(count) if (label == k).sum() >= 4]
    return sorted(out, key=lambda c: c[0][0])


def pick(sections, which):
    if not sections:
        return None
    if which in (None, 0):
        return sections
    key = {"west": lambda c: c[0][0], "east": lambda c: -c[0][0], "south": lambda c: c[0][1],
           "north": lambda c: -c[0][1]}[which]
    return [min(sections, key=key)]


def centre_line(points, wet, reach):
    """The section's road: a straight axis through its water (principal direction of the bridge
    points near it), offset sideways by the median of the OSM points in 10 m bins, from the
    farthest bridge point along it (within CORRIDOR) at each end, at least `reach` from the
    water's middle. Returns (points (n, 2), axis, origin, wet extent (s0, s1) along the axis)."""
    centre = wet.mean(axis=0)
    near = points[np.hypot(*(points - centre).T) < max(250.0, 0.6 * np.ptp(wet @ np.array([1.0, 0.0])) + 250.0)]
    _, _, vt = np.linalg.svd(near - near.mean(axis=0))
    axis = vt[0] / np.hypot(*vt[0])
    if axis[0] < 0 or (abs(axis[0]) < 1e-6 and axis[1] < 0):
        axis = -axis
    normal = np.array([-axis[1], axis[0]])
    along = (points - centre) @ axis
    side = (points - centre) @ normal
    corridor = np.abs(side) < CORRIDOR
    wet_along = (wet - centre) @ axis
    s0, s1 = float(wet_along.min()), float(wet_along.max())
    lo = min(float(along[corridor].min()), s0 - reach[0])
    hi = max(float(along[corridor].max()), s1 + reach[1])
    s = np.arange(lo, hi + 1e-6, STEP)
    # The sideways offset as a smooth quadratic over the corridor's points (a bridge with two
    # carriageways has points either side of its middle: binned medians flipped between them),
    # held at its end values past the points.
    a0, a1 = float(along[corridor].min()), float(along[corridor].max())
    fit = np.polyfit(along[corridor], side[corridor], 2 if a1 - a0 > 200.0 else 1)
    offset = np.polyval(fit, np.clip(s, a0, a1))
    pts = centre + s[:, None] * axis + offset[:, None] * normal
    return pts, axis, centre, (s0, s1), s


def profile(c, pts, s_mid, zone, heights, half):
    """Heights along the road: on the ground (the highest across the road) outside the bridge
    (zone: its shore ends), over it the deck's design height (a crown over a suspended main
    span), but within RAMP up or down from the ground at each shore end. The ends start on the
    ground under the road's middle (what Road classifies against, so a deck starts flush) and
    keep over the highest ground across the road from FLUSH_BLEND in."""
    s, ground, centre, _ = ground_lines(pts, heights, half)
    deck = np.full_like(s, c["deck"])
    if c.get("crown"):
        t = np.clip((s - (s_mid - c["main"] / 2)) / c["main"], 0.0, 1.0)
        deck += 4.0 * c["crown"] * t * (1.0 - t)
    # Within RAMP of each shore end's ground, up or down (a high bank comes down to the deck too).
    g0, g1 = float(np.interp(zone[0], s, centre)), float(np.interp(zone[1], s, centre))
    # Ends too far apart in height for RAMP (a bluff over low ground: the Washington Bridge) take
    # the gentlest grade that joins them, rather than meeting halfway with a cliff at the low end.
    ramp = max(RAMP, 1.05 * abs(g1 - g0) / max(zone[1] - zone[0], 1.0))
    d0, d1 = np.maximum(s - zone[0], 0.0), np.maximum(zone[1] - s, 0.0)
    upper = np.minimum(g0 + ramp * d0, g1 + ramp * d1)
    lower = np.maximum(g0 - ramp * d0, g1 - ramp * d1)
    target = np.where(lower <= upper, np.clip(deck, lower, upper), 0.5 * (lower + upper))
    inside = (s >= zone[0]) & (s <= zone[1])
    blend = np.clip(np.minimum(d0, d1) / FLUSH_BLEND, 0.0, 1.0)
    floor = centre + (ground - centre) * blend
    y = np.where(inside, np.maximum(target, floor), over_dips(s, centre))
    return s, y, ground


def over_dips(s, ground):
    """The joints' heights: on the ground, but over a dip (a cutting, a gully: ground higher on both
    sides within DIP_REACH) at RAMP down from its rims, as a short overpass, rather than down
    into it and up again."""
    y = ground.copy()
    left, right = ground.copy(), ground.copy()
    for k in range(1, len(s)):
        left[k] = max(ground[k], left[k - 1] - RAMP * (s[k] - s[k - 1]))
    for k in range(len(s) - 2, -1, -1):
        right[k] = max(ground[k], right[k + 1] - RAMP * (s[k + 1] - s[k]))
    raised = np.minimum(left, right) > ground + 0.05
    # Over a dip the higher of the rims' slopes, out to where it meets the ground on each side (a
    # steep flank is bridged too); each kept only when short enough (a valley is left to the road).
    cover = np.maximum(left, right)
    k = 0
    while k < len(s):
        if not raised[k]:
            k += 1
            continue
        j = k
        while j + 1 < len(s) and raised[j + 1]:
            j += 1
        a, b = k, j
        while a > 0 and cover[a - 1] > ground[a - 1] + 0.05:
            a -= 1
        while b + 1 < len(s) and cover[b + 1] > ground[b + 1] + 0.05:
            b += 1
        if s[b] - s[a] <= DIP_REACH:
            y[a:b + 1] = cover[a:b + 1]
        k = j + 1
    return y


def ground_lines(pts, heights, half):
    """(arc length, highest, middle, lowest): the ground across the road's width at each point."""
    s = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(pts, axis=0).T))])
    d = np.gradient(pts, axis=0)
    d /= np.maximum(np.hypot(*d.T), 1e-9)[:, None]
    normal = np.column_stack([-d[:, 1], d[:, 0]])
    lines = []
    for f in (-1.0, 0.0, 1.0):
        q = pts + normal * half * f
        lines.append(ao.bilinear(heights, q[:, 0], q[:, 1]).astype(np.float64))
    return s, np.maximum.reduce(lines), lines[1], np.minimum.reduce(lines)


def ground_along(pts, heights, half):
    """(arc length, ground): the highest ground across the road's width at each point."""
    s, highest, _, _ = ground_lines(pts, heights, half)
    return s, highest


# --- objects ------------------------------------------------------------------------------

def item(name, position, yaw=0.0, prefab=None):
    node = ET.Element("item", {"prefab": prefab, "enabled": "true"} if prefab else {"name": name, "enabled": "true"})
    t = ET.SubElement(node, "transform")
    for key, value in (("position", position), ("rotation", (0.0, yaw, 0.0)), ("scale", (1, 1, 1))):
        ET.SubElement(t, f"Transform.{key}", _arrayEncoding="spaceSeparatedNumbers").text = " ".join(
            f"{float(v):.4f}".rstrip("0").rstrip(".") for v in value)
    if not prefab:
        ET.SubElement(node, "components")
    ET.SubElement(node, "children")
    return node


def component(node, kind, values):
    comps = node.find("components")
    attrs = {f"{kind}.{k}": (v if isinstance(v, str) else ("true" if v is True else "false" if v is False
                                                             else f"{v:g}")) for k, v in values.items()}
    return ET.SubElement(comps, f"{{{NS}}}{kind}", attrs)


def box_object(name, centre, size, yaw, material):
    node = item(name, centre, yaw)
    node.find("transform/Transform.scale").text = " ".join(f"{v:g}" for v in size)
    component(node, "Mesh", {"file": CUBE})
    component(node, "Material", {"materialAsset": material})
    component(node, "MeshObjectCollider", {"collisionEnabled": True, "meshPath": CUBE, "convex": False})
    component(node, "RigidBody", {"bodyType": "Static", "mass": 1, "useGravity": False, "friction": 0.85,
                                  "restitution": 0})
    return node


def road_item(title, c, pts, y):
    lane_spec = lanes(c["lanes"], c.get("median", 0.0))
    half = ao.road_half_width(lane_spec)
    node = item(title, (0, 0, 0))
    comps = node.find("components")
    ET.SubElement(comps, f"{{{NS}}}SplinePath", {
        "SplinePath.interpolation": "0", "SplinePath.closed": "false", "SplinePath.tension": "0",
        "SplinePath.arcLengthSamplesPerSegment": "4", "SplinePath.includeDisabledPoints": "false"})
    crossable = sum(1 << layer for layer in (ao.CONCRETE, ao.RIVER_BED, ao.ASPHALT, ao.GRASS, ao.SOIL))
    ET.SubElement(comps, f"{{{NS}}}Road", {
        "Road.terrainObjectName": TERRAIN, "Road.halfWidth": f"{half:g}", "Road.edgeHalfWidth": f"{half + ao.ROAD_EDGE:g}",
        "Road.strength": "1", "Road.carveDepth": "0.12", "Road.layer": str(ao.ASPHALT),
        "Road.crossableLayers": str(crossable), "Road.sampleSpacing": "2", "Road.simplifyTolerance": "0.05",
        "Road.lanes": lane_spec, "Road.softEdge": f"{ao.ROAD_EDGE:g}", "Road.wear": "0.6", "Road.curbs": "false",
        "Road.profileHeights": "true", "Road.deckAbove": f"{DECK_ABOVE:g}"})
    kit = ET.SubElement(comps, f"{{{NS}}}RoadKit", {"RoadKit.kit": apocalypse_road_kit.KIT_ASSET})
    rows = ET.SubElement(kit, "RoadKit.rows")
    for row in apocalypse_road_kit.rows(lane_spec, False, title, ao.OUTSKIRTS_DENSITY):
        ET.SubElement(rows, "item", row)
    children = node.find("children")
    for k, ((x, z), h) in enumerate(zip(pts, y)):
        children.append(item(f"Point {k + 1}", (round(float(x), 3), round(float(h), 3), round(float(z), 3))))
    return node, half


def frame_at(pts, s, value):
    """(x, z) and the unit direction of the road at s = value."""
    x = float(np.interp(value, s, pts[:, 0]))
    z = float(np.interp(value, s, pts[:, 1]))
    k = int(np.clip(np.searchsorted(s, value), 1, len(s) - 1))
    d = pts[k] - pts[k - 1]
    return np.array([x, z]), d / max(np.hypot(*d), 1e-9)


def yaw_of(direction):
    """The rotation about y turning an object's +z onto the direction (x, z)."""
    return math.atan2(float(direction[0]), float(direction[1]))


def structure(c, group, pts, s, y, ground, s_mid, half, zone, lowest, centre):
    """The section's structure objects (into `group`'s children), fitted between the shore ends
    (zone): the real spans where they fit, else shortened; spans kept clear of piers: [(s0, s1)]."""
    children = group.find("children")
    width = 2.0 * half + 3.0
    deck_at = lambda v: float(np.interp(v, s, y))
    ground_at = lambda v: float(np.interp(v, s, ground))
    clear = []
    solid = GRANITE if c.get("anchorage") == GRANITE else CONCRETE

    def place(node):
        children.append(node)
        return node

    def at(v, lateral=0.0):
        p, d = frame_at(pts, s, v)
        right = np.array([d[1], -d[0]])
        q = p + right * lateral
        return q, d

    def under_deck(name, v0, v1, across, material):
        """Solid blocks under the deck from v0 to v1 (each at most STEP long, pitched with the
        road, their tops FILL_TOP under it), down into the lowest ground across the road."""
        pieces = max(1, int(math.ceil((v1 - v0) / STEP - 1e-6)))
        edges = np.linspace(v0, v1, pieces + 1)
        for k, (a, b) in enumerate(zip(edges[:-1], edges[1:])):
            top_a, top_b = deck_at(a) - FILL_TOP, deck_at(b) - FILL_TOP
            probe = np.linspace(a, b, 5)
            bottom = float(np.interp(probe, s, lowest).min()) - 1.5
            rise, length = top_b - top_a, b - a
            top = 0.5 * (top_a + top_b)
            height = top - bottom + abs(rise) / 2
            q, d = at(0.5 * (a + b))
            node = place(box_object(f"{name} {k + 1}" if pieces > 1 else name, (q[0], top - height / 2, q[1]),
                                    (across, height, math.hypot(length, rise) + 0.3), yaw_of(d), material))
            node.find("transform/Transform.rotation").text = f"{-math.atan2(rise, length):.5f} {yaw_of(d):.5f} 0"

    def span_item(name, v0, length):
        """A span's object at the deck over v0, turned along the road and pitched up the deck
        from v0 to v0 + length; (node, length along the slope)."""
        q, d = at(v0)
        rise = deck_at(v0 + length) - deck_at(v0)
        node = place(item(name, (q[0], deck_at(v0), q[1]), yaw_of(d)))
        node.find("transform/Transform.rotation").text = f"{-math.atan2(rise, length):.5f} {yaw_of(d):.5f} 0"
        return node, math.hypot(length, rise)

    def fitted(lengths, room):
        """The spans scaled down (together) to fit `room`, centred on the water's middle."""
        scale = min(1.0, room / sum(lengths))
        lengths = [v * scale for v in lengths]
        start = float(np.clip(s_mid - sum(lengths) / 2, zone[0] + 5.0, zone[1] - 5.0 - sum(lengths)))
        return lengths, start

    kind = c["kind"]
    if kind == "suspension":
        # Anchorages at the shore ends, towers inside them: the real main span where it leaves
        # MIN_SIDE to each anchorage, centred on the water's middle as far as that allows.
        a0, a1 = zone[0] + ANCHORAGE_LENGTH / 2, zone[1] - ANCHORAGE_LENGTH / 2
        main = min(c["main"], a1 - a0 - 2.0 * MIN_SIDE)
        t0 = float(np.clip(s_mid - main / 2, a0 + MIN_SIDE, a1 - MIN_SIDE - main))
        t1 = t0 + main
        side0, side1 = t0 - a0, a1 - t1
        s_main = 0.5 * (t0 + t1)
        clear.append((a0 - 20.0, a1 + 20.0))
        tower = c["tower"]
        feet = {}
        for name, v in (("tower 1", t0), ("tower 2", t1)):
            q, d = at(v)
            foot = max(min(ground_at(v), deck_at(v) - 20.0), WATER)
            if tower.get("prefab"):
                # The modelled tower's roadway arches at the deck (its foot sunk below the water
                # where the deck runs lower than the real one).
                foot = deck_at(v) - tower["road"]
                place(item(name, (q[0], foot - TOWER_BASE, q[1]), yaw_of(d), prefab=TOWER_PREFAB))
            feet[name] = foot
            if not tower.get("prefab"):
                node = place(item(f"{c['name']} {name}", (q[0], foot, q[1]), yaw_of(d)))
                component(node, "BridgeTower", {
                    "style": tower["style"], "material": STEEL, "height": tower["height"], "width": tower["width"],
                    "legWidth": tower["leg"], "legDepth": 1.6 * tower["leg"], "taper": 0.35,
                    "deckHeight": deck_at(v) - foot, "clearance": 7.0, "levels": 3, "strutDepth": 3.0,
                    "bracing": True, "colliders": True})
        saddle = {k: v + c["tower"]["height"] - (2.6 if tower.get("prefab") else 0.0) for k, v in feet.items()}
        anchor = {k: deck_at(v) + ANCHOR_RISE for k, v in (("a0", a0), ("a1", a1))}
        # Cables nearer than 6 m share a housing; one straddling the middle stays inside the median.
        groups = []
        for lateral in sorted(c["cables"]):
            if groups and lateral - groups[-1][-1] < 6.0:
                groups[-1].append(lateral)
            else:
                groups.append([lateral])
        reach = max(abs(v) for v in c["cables"]) + 1.0
        for name, v, outward in (("anchorage 1", a0, -1.0), ("anchorage 2", a1, 1.0)):
            material = c.get("anchorage", CONCRETE)
            # The block under the road (the deck runs over it into the ground), out to the cables.
            under_deck(f"{c['name']} {name}", v - ANCHORAGE_LENGTH / 2, v + ANCHORAGE_LENGTH / 2,
                       max(width, 2.0 * reach), material)
            # The housings the cables enter: low, beside the lanes (or inside the median), never on them.
            for k, group in enumerate(groups):
                lo, hi = group[0] - 1.0, group[-1] + 1.0
                if group[0] < 0.0 < group[-1] and c.get("median"):
                    lo, hi = max(lo, -c["median"] / 2), min(hi, c["median"] / 2)
                elif lo >= 0.0:
                    lo = max(lo, half + 0.3)
                else:
                    hi = min(hi, -half - 0.3)
                if hi - lo < 0.5:
                    continue
                middle, across = 0.5 * (lo + hi), hi - lo
                h, dd = at(v + outward * HOUSING_LENGTH / 2, middle)
                base = deck_at(v) - 0.5
                place(box_object(f"{c['name']} {name} cable housing {k + 1}",
                                 (h[0], base + (ANCHOR_RISE + 1.3) / 2, h[1]),
                                 (across, ANCHOR_RISE + 1.3, HOUSING_LENGTH), yaw_of(dd), material))
        suspended = c.get("side_suspended", True)
        for lateral in c["cables"]:
            spans = [("side 1", a0, anchor["a0"], t0, saddle["tower 1"], side0, suspended, 0, c.get("stays", 0)),
                     ("main", t0, saddle["tower 1"], t1, saddle["tower 2"], main, True, c.get("stays", 0),
                      c.get("stays", 0)),
                     ("side 2", t1, saddle["tower 2"], a1, anchor["a1"], side1, suspended, c.get("stays", 0), 0)]
            for label, v0, h0, v1, h1, length, hangers, stays0, stays1 in spans:
                q, d = at(v0, lateral)
                deck0, deck1 = deck_at(v0), deck_at(v1)
                if label == "main":
                    # The real sag, but the cable's low point at least CABLE_CLEAR over the deck.
                    sag = min(c.get("sag", main / 10.0), min(h0, h1) - (deck_at(s_main) + CABLE_CLEAR))
                else:
                    sag = length / 30.0
                # The deck's own rise over the span's straight line (the suspenders' lengths).
                crown = deck_at(v0 + length / 2) - 0.5 * (deck0 + deck1)
                node = place(item(f"{c['name']} cable {lateral:+g} {label}", (q[0], h0, q[1]), yaw_of(d)))
                component(node, "BridgeCable", {
                    "cableMaterial": CABLE, "riggingMaterial": CABLE, "span": length, "rise": h1 - h0, "sag": sag,
                    "diameter": c["diameter"], "deckHeight": h0 - deck0, "deckRise": deck1 - deck0,
                    "deckCrown": crown,
                    "suspenderSpacing": 7.5 * FT if hangers else 0.0, "suspenderDiameter": 0.06,
                    "suspenderClearance": 0.5, "startStays": stays0, "endStays": stays1,
                    "stayReach": c.get("stay_reach", 120.0), "stayOffset": 9.0 if stays0 or stays1 else 0.0,
                    "stayDiameter": 0.05, "handropes": True, "handropeHeight": 1.0, "handropeSpread": 0.45,
                    "handropeDiameter": 0.03, "stanchionSpacing": 9.0, "step": 4.0, "sides": 10,
                    "colliders": True})
        placement, style, height = c["stiffening"]
        for label, v0, length in (("main", t0, main), ("side 1", a0, side0), ("side 2", t1, side1)):
            node, length = span_item(f"{c['name']} stiffening truss {label}", v0, length)
            component(node, "BridgeTruss", {"placement": placement, "style": style, "profile": "Flat",
                                            "material": STEEL, "span": length,
                                            "width": max(width, 2.0 * min(abs(v) for v in c["cables"] if abs(v) > 6.0)), "height": height,
                                            "panel": 7.5, "member": 0.5, "deckDepth": 1.4, "clearance": 5.5,
                                            "colliders": True})
    elif kind in ("swing", "lift", "truss"):
        (span,), v0 = fitted([c["span"]], zone[1] - zone[0] - 20.0)
        clear.append((v0 - 5.0, v0 + span + 5.0))
        node, along = span_item(f"{c['name']} {kind} span", v0, span)
        component(node, "BridgeTruss", {"placement": "Through", "style": "Pratt",
                                        "profile": "Camelback" if kind == "swing" else "Flat",
                                        "material": STEEL, "span": along, "width": width,
                                        "height": c.get("height", 12.0), "panel": 8.0, "member": 0.6,
                                        "deckDepth": 1.2, "clearance": 5.5, "colliders": True})
        if kind == "swing":
            q, _ = at(v0 + span / 2)
            pier = place(item(f"{c['name']} pivot pier", (q[0], ground_at(v0 + span / 2), q[1])))
            component(pier, "BridgePier", {"style": "River", "terrainObjectName": "", "material": CONCRETE,
                                           "columnWidth": 6.0, "columnDepth": 6.0, "capDepth": 1.4, "capInset": 0.5,
                                           "bury": 3.0, "alignToRoad": True, "colliders": True})
        for end, v in (("1", v0), ("2", v0 + span)):
            q, d = at(v)
            if kind == "lift":
                foot = max(ground_at(v), WATER)
                node = place(item(f"{c['name']} lift tower {end}", (q[0], foot, q[1]), yaw_of(d)))
                component(node, "BridgeTower", {
                    "style": "Lift", "material": STEEL, "height": deck_at(v) - foot + c["lift"], "width": width + 2.0,
                    "legWidth": 3.0, "legDepth": 5.0, "taper": 0.2, "deckHeight": deck_at(v) - foot,
                    "clearance": 6.0, "levels": 2, "strutDepth": 2.5, "bracing": True, "colliders": True})
            pier = place(item(f"{c['name']} pier {end}", (q[0], ground_at(v), q[1])))
            component(pier, "BridgePier", {"style": "River", "terrainObjectName": "", "material": CONCRETE,
                                           "columnWidth": 2.4, "columnDepth": 2.0, "capDepth": 1.4, "capInset": 0.5,
                                           "bury": 3.0, "alignToRoad": True, "colliders": True})
    elif kind == "cantilever":
        spans, start = fitted(list(c["spans"]), zone[1] - zone[0] - 10.0)
        total = sum(spans)
        v = start
        clear.append((v - 5.0, v + total + 5.0))
        for k, length in enumerate(spans):
            node, along = span_item(f"{c['name']} span {k + 1}", v, length)
            component(node, "BridgeTruss", {"placement": "Through", "style": "Pratt", "profile": "Cantilever",
                                            "material": STEEL, "span": along, "width": width,
                                            "height": c["height"], "panel": 10.0, "member": 0.9, "deckDepth": 1.4,
                                            "clearance": 6.0, "colliders": True})
            v += length
        v = start
        for k in range(len(spans) + 1):
            q, _ = at(v)
            pier = place(item(f"{c['name']} pier {k + 1}", (q[0], ground_at(v), q[1])))
            component(pier, "BridgePier", {"style": "River", "terrainObjectName": "", "material": GRANITE,
                                           "columnWidth": 4.0, "columnDepth": 4.0, "capDepth": 1.4, "capInset": 0.0,
                                           "bury": 3.0, "alignToRoad": True, "colliders": True})
            if k < len(spans):
                v += spans[k]
    elif kind == "arch":
        arches, v = fitted(list(c["arches"]), zone[1] - zone[0] - 10.0)
        clear.append((v - 5.0, v + sum(arches) + 5.0))
        for k, length in enumerate(arches):
            node, along = span_item(f"{c['name']} arch {k + 1}", v, length)
            springing = max(min(ground_at(v), ground_at(v + length)), WATER)
            rise = max(min(c["rise"], deck_at(v + length / 2) - springing - 2.0), 8.0)
            component(node, "BridgeTruss", {"placement": "Deck", "style": "Pratt", "profile": "Arch",
                                            "material": STEEL, "span": along, "width": width - 2.0,
                                            "height": rise, "panel": 9.0, "member": 1.2, "deckDepth": 1.4,
                                            "clearance": 5.5, "colliders": True})
            v += length
    # Each deck end runs into the ground (the bridge's shore ends, a joint's overpass over a dip): an
    # approach fill under the deck from the end until the deck stands PIER_MIN over the ground
    # (piers from there), a span begins or the deck comes down again.
    probe = np.arange(float(s[0]), float(s[-1]), 1.0)
    above = np.interp(probe, s, y) - np.interp(probe, s, centre) >= 0.5 * DECK_ABOVE
    high = np.interp(probe, s, y) - np.interp(probe, s, ground) >= PIER_MIN
    runs, k = [], 0
    while k < len(probe):
        if not above[k]:
            k += 1
            continue
        j = k
        while j + 1 < len(probe) and above[j + 1]:
            j += 1
        runs.append((k, j))
        k = j + 1
    count = 0
    for k, j in runs:
        for edge, inward in ((float(probe[k]), 1.0), (float(probe[j]), -1.0)):
            within = (probe >= probe[k]) & (probe <= probe[j]) & ((probe - edge) * inward > 0.0)
            ahead = probe[high & within]
            far = float(probe[j]) if inward > 0 else float(probe[k])
            stop = (ahead.min() if inward > 0 else ahead.max()) if len(ahead) else 0.5 * (edge + far)
            for a, b in clear:
                if a <= edge <= b:
                    continue
                if inward > 0 and a > edge:
                    stop = min(stop, a)
                elif inward < 0 and b < edge:
                    stop = max(stop, b)
            if (stop - edge) * inward >= 2.0:
                count += 1
                under_deck(f"{c['name']} approach fill {count}", min(edge, stop), max(edge, stop), 2.0 * half + 0.6,
                           solid)
    return clear


def approach_piers(c, group, pts, s, y, ground, clear):
    children = group.find("children")
    count = 0
    deck = y - ground
    v = float(s[0]) + PIER_SPACING / 2
    while v < s[-1] - PIER_SPACING / 2:
        if all(not (a <= v <= b) for a, b in clear) and float(np.interp(v, s, deck)) >= PIER_MIN:
            q, _ = frame_at(pts, s, v)
            wet = float(np.interp(v, s, ground)) < WATER
            count += 1
            node = item(f"{c['name']} approach pier {count}", (q[0], float(np.interp(v, s, ground)), q[1]))
            component(node, "BridgePier", {"style": "River" if wet else "Bent", "terrainObjectName": "",
                                           "material": GRANITE if c["name"] == "Brooklyn Bridge" else CONCRETE,
                                           "columnWidth": 2.0, "columnDepth": 1.6, "capDepth": 1.4, "capInset": 0.5,
                                           "bury": 2.0, "alignToRoad": True, "colliders": True})
            children.append(node)
        v += PIER_SPACING
    return count


def clear_forest(laid):
    """Removes the outskirts' forest and undergrowth placements (ao.FOREST, ao.UNDERGROWTH) within a
    road's half-width plus ao.ROAD_CLEAR of its centre line wherever it runs less than TREE_CLEAR
    over the ground (no tree in the lanes or through a low deck). A one-off authoring step on the
    saved archive (world.objects), as apocalypse_outskirts.py cleared its own roads."""
    samples, reach = [], []
    for pts, y, ground, half, _ in laid:
        s = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(pts, axis=0).T))])
        dense = np.arange(0.0, s[-1], 2.0)
        low = np.interp(dense, s, y - ground) < TREE_CLEAR
        samples.append(np.column_stack([np.interp(dense, s, pts[:, 0]), np.interp(dense, s, pts[:, 1])])[low])
        reach.append(np.full(int(low.sum()), half + ao.ROAD_EDGE + ao.ROAD_CLEAR))
    samples, reach = np.vstack(samples), np.concatenate(reach)
    tree = cKDTree(samples)
    widest = float(reach.max())
    header, templates, cells = toa.read(ao.ARCHIVE)
    span_x, span_z = header["cells_x"] * header["cell_width"], header["cells_y"] * header["cell_depth"]
    removed = 0
    for (cx, cz), entries in cells.items():
        for k, (layer, placements, exact) in enumerate(entries):
            if layer not in (ao.FOREST, ao.UNDERGROWTH) or not placements:
                continue
            world = np.array([(p[1][0] + cx * span_x, p[1][2] + cz * span_z) for p in placements])
            hits = tree.query_ball_point(world, widest)
            keep = [not any(np.hypot(*(world[i] - samples[j])) <= reach[j] for j in near)
                    for i, near in enumerate(hits)]
            if not all(keep):
                removed += len(keep) - sum(keep)
                entries[k] = (layer, [p for p, kept in zip(placements, keep) if kept], exact)
    if removed:
        toa.write(ao.ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                  header["cell_depth"], templates, cells)
    return removed


class RoadGraph:
    """The OSM roads (the outskirts' cache: every way but tunnels), densified to
    ROUTE_STEP, as a graph: along each way, and across junctions (vertices of different ways
    within 3 m)."""
    def __init__(self, elements):
        nodes, edges = [], []
        for e in elements:
            tags = e.get("tags", {})
            if "highway" not in tags or not e.get("geometry"):
                continue
            if tags.get("tunnel", "no") not in ("no", ""):   # bridges stay: approach viaducts lead on
                continue
            x, z = city_ground.local(np.array([q["lon"] for q in e["geometry"]]),
                                     np.array([q["lat"] for q in e["geometry"]]))
            pts = np.column_stack([np.asarray(x, dtype=np.float64), np.asarray(z, dtype=np.float64)])
            dense = [pts[0]]
            for a, b in zip(pts[:-1], pts[1:]):
                n = max(1, int(np.ceil(np.hypot(*(b - a)) / ROUTE_STEP)))
                dense += [a + (b - a) * (k / n) for k in range(1, n + 1)]
            base = len(nodes)
            nodes += dense
            edges += [(base + k, base + k + 1) for k in range(len(dense) - 1)]
        self.nodes = np.array(nodes)
        self.tree = cKDTree(self.nodes)
        edges += [tuple(pair) for pair in self.tree.query_pairs(3.0)]
        self.links = [[] for _ in nodes]
        self.blocked = np.zeros(len(nodes), dtype=bool)
        for a, b in edges:
            d = float(np.hypot(*(self.nodes[a] - self.nodes[b])))
            self.links[a].append((b, d))
            self.links[b].append((a, d))

    def block(self, buildings, reach, own=None, end=None):
        """Marks the nodes within `reach` of a building's footprint, and those near the bridge's
        own line (own: (points, reach), but for OWN_FREE round `end`): a route never passes them."""
        import shapely
        shapes, tree = buildings
        self.blocked[:] = False
        if tree is not None:
            hits = tree.query(shapely.points(self.nodes), predicate="dwithin", distance=reach)
            self.blocked[np.unique(hits[0])] = True
        if own is not None:
            d, _ = cKDTree(own[0]).query(self.nodes)
            near = (d < own[1]) & (np.hypot(*(self.nodes - end).T) > OWN_FREE)
            self.blocked |= near

    def route(self, end, outward, index):
        """The shortest path along the OSM roads from `end` (entering them within ROUTE_ENTRY,
        ahead of it) to the first point on a scene road (at.ON_ROAD), within ROUTE_REACH; the
        points beyond `end` ending on that road's centre line, else None."""
        import heapq
        start = []
        for k in self.tree.query_ball_point(end, ROUTE_ENTRY):
            v = self.nodes[k] - end
            d = float(np.hypot(*v))
            if not self.blocked[k] and (d < 1e-6 or float(v @ outward) / d > 0.3):
                start.append((1.5 * d, k))
        best, previous, queue = {}, {}, []
        for d, k in start:
            if d < best.get(k, 1e18):
                best[k], previous[k] = d, None
                heapq.heappush(queue, (d, k))
        while queue:
            d, k = heapq.heappop(queue)
            if d > best.get(k, 1e18) or d > ROUTE_REACH:
                continue
            near = index.nearest(self.nodes[k], at.ON_ROAD)
            if near:
                path = [near[1]]
                while k is not None:
                    path.append(self.nodes[k])
                    k = previous[k]
                return np.array(path[::-1][:-1] + [near[1]]) if len(path) > 1 else np.array([near[1]])
            for j, step in self.links[k]:
                if self.blocked[j]:
                    continue
                if d + step < best.get(j, 1e18):
                    best[j], previous[j] = d + step, k
                    heapq.heappush(queue, (d + step, j))
        return None


def clear_of(path, end, buildings, half, own=None, heights=None):
    """Whether a joint's path (from `end`) keeps its width off every building's footprint, and
    off the bridge's own line past OWN_FREE from the end (no joint loops back under its bridge)."""
    if path is None or not len(path):
        return path is not None
    full = np.vstack([end[None, :], path])
    if (at.under_buildings(full, half + 0.5, buildings) > 0.0).any():
        return False
    if heights is not None:
        # The ground along it no steeper than JOIN_GRADE over any 10 m (a joint dropping off a
        # terrace onto a road below is a cliff, not a join).
        dense = at.resample(full, 2.0)[0]
        if len(dense) > 5:
            g = ao.bilinear(heights, dense[:, 0], dense[:, 1]).astype(np.float64)
            if (np.abs(g[5:] - g[:-5]) > JOIN_GRADE * 10.0).any():
                return False
    if own is not None:
        dense = at.resample(full, 2.0)[0]
        d, _ = cKDTree(own[0]).query(dense)
        if ((d < own[1]) & (np.hypot(*(dense - end).T) > OWN_FREE)).any():
            return False
    return True


def connect(end, outward, ways, graph, index, leaving, buildings, half, own=None, heights=None):
    """Points beyond a bridge road's end (not including it) to the scene road it meets: the
    tunnels' joint (along the approach ways, or a merge within its short reach), else the
    shortest way along the OSM roads (RoadGraph.route), else a merging curve to the best road
    point ahead within MERGE_REACH. Empty when the end is on a road already."""
    near = index.nearest(end, at.TerrainJoin.JOIN_DISTANCE)
    if near and clear_of(np.array([near[1]]), end, buildings, half, None, heights):
        return np.zeros((0, 2))
    joined = at.joint(end, outward, ways, index, leaving)
    if len(joined) and clear_of(joined, end, buildings, half, own, heights):
        return joined
    routed = graph.route(end, outward, index)
    if routed is not None and len(routed):
        routed = at.simplify(routed, end)
        if clear_of(routed, end, buildings, half, own, heights):
            return routed
    # Last resort: a merging curve to a road point within MERGE_REACH, best first (near, ahead,
    # arriving along the road), the first whose width keeps off the buildings.
    candidates = []
    for k, (a, b) in enumerate(index.segments):
        if min(np.hypot(*(a - end)), np.hypot(*(b - end))) > MERGE_REACH + 200.0:
            continue
        seg = b - a
        length = float(np.hypot(*seg))
        if length < 1e-6:
            continue
        along = seg / length
        for f in np.linspace(0.0, 1.0, max(2, int(length / 5.0) + 1)):
            q = a + seg * f
            v = q - end
            d = float(np.hypot(*v))
            if d < 8.0 or d > MERGE_REACH:
                continue
            heading = float(v @ outward) / d
            if heading < -0.3:
                continue
            direction = along if along @ outward >= 0 else -along
            score = d + 80.0 * (1.0 - heading) + 40.0 * (1.0 - float(direction @ outward))
            candidates.append((score, q, direction, d))
    candidates.sort(key=lambda item: item[0])
    for _, q, direction, d in candidates[:60]:
        c1, c2 = end + outward * (d / 3.0), q - direction * (d / 3.0)
        f = np.linspace(0.0, 1.0, max(3, int(np.ceil(d / 5.0)) + 1))[1:, None]
        curve = ((1 - f) ** 3) * end + 3 * ((1 - f) ** 2) * f * c1 + 3 * (1 - f) * f * f * c2 + (f ** 3) * q
        if clear_of(curve, end, buildings, half, own, heights):
            return curve
    return np.zeros((0, 2))


def grade(laid, heights):
    """One-off authoring step (--grade): the ground under each bridge road's on-grade stretches
    cut and filled to a profile no steeper than GRADE (a bank's top cut, its foot filled), with
    side slopes out to the ground round it; decks and the roads' two ends (where they meet the
    network) keep their heights. (graded heights, change)."""
    side, spacing, first = city_ground.SIDE, city_ground.SPACING, city_ground.FIRST
    best = np.zeros_like(heights, dtype=np.float32)      # the change at each vertex
    weight = np.zeros_like(heights, dtype=np.float32)    # how firmly (1 under the road)
    nearest = np.full(heights.shape, np.inf, dtype=np.float32)   # to the sample that set it
    for pts, y, ground, half, centre in laid:
        s = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(pts, axis=0).T))])
        pinned = y - centre >= GRADE_PIN
        # The junctions (where the road meets a street) move at most JUNCTION_GIVE: graded freely
        # first, then pinned within that of where they were.
        free = graded_profile(s, y.astype(np.float64), pinned)
        ends = y.astype(np.float64).copy()
        for k in (0, -1):
            ends[k] = float(np.clip(free[k], y[k] - JUNCTION_GIVE, y[k] + JUNCTION_GIVE))
        pinned[0] = pinned[-1] = True
        target = graded_profile(s, ends, pinned)
        delta = np.where(y - centre >= GRADE_PIN, 0.0, target - centre)
        if np.abs(delta).max() < 0.05:
            continue
        # Densified to 2 m, each sample laying its change round it.
        dense = np.append(np.arange(0.0, s[-1], 2.0), s[-1])
        xs, zs = np.interp(dense, s, pts[:, 0]), np.interp(dense, s, pts[:, 1])
        ds = np.interp(dense, s, delta)
        core = half + ao.ROAD_EDGE
        for x, z, d in zip(xs, zs, ds):
            if abs(d) < 0.05:
                continue
            reach = core + min(SHOULDER_SLOPE * abs(d), SHOULDER_MAX)
            c0, c1 = int((x - reach - first) // spacing), int((x + reach - first) // spacing) + 2
            r0, r1 = int((z - reach - first) // spacing), int((z + reach - first) // spacing) + 2
            c0, r0, c1, r1 = max(c0, 0), max(r0, 0), min(c1, side), min(r1, side)
            cx = first + np.arange(c0, c1) * spacing
            rz = first + np.arange(r0, r1) * spacing
            dist = np.hypot(*np.meshgrid(cx - x, rz - z))
            w = np.clip((reach - dist) / max(reach - core, 1e-3), 0.0, 1.0).astype(np.float32)
            window, near = weight[r0:r1, c0:c1], nearest[r0:r1, c0:c1]
            # The firmest sample, and of equally firm ones (under the road) the nearest.
            take = (w > window) | ((w == window) & (w > 0.0) & (dist < near))
            best[r0:r1, c0:c1][take] = d
            window[take] = w[take]
            near[take] = dist[take]
    change = best * weight
    # Never against a building: nothing within BUILDING_CLEAR of a footprint.
    shapes, tree = at.building_footprints()
    if tree is not None and (np.abs(change) > 0.05).any():
        import shapely
        rr, cc = np.nonzero(np.abs(change) > 0.05)
        hits = tree.query(shapely.points(first + cc * spacing, first + rr * spacing), predicate="dwithin",
                          distance=at.BUILDING_CLEAR)
        if hits.size:
            change[rr[hits[0]], cc[hits[0]]] = 0.0
    change[np.abs(change) < 0.05] = 0.0
    return (heights + change).astype(np.float32), change


def graded_profile(s, y, pinned):
    """The road's heights with each run of free points between two pinned ones (a deck's end,
    a road's end) made no steeper than GRADE: kept within GRADE of both pins, then the middle of
    its own GRADE envelopes (as near the ground as that allows, cut and fill balanced). Pins too
    far apart in height for GRADE: the straight line between them."""
    out = y.copy()
    k = 0
    while k < len(s):
        if pinned[k]:
            k += 1
            continue
        j = k
        while j + 1 < len(s) and not pinned[j + 1]:
            j += 1
        # The pins either side.
        a, b = (k - 1 if k > 0 else None), (j + 1 if j + 1 < len(s) else None)
        run = slice(k, j + 1)
        sr = s[run]
        lower, upper = np.full(len(sr), -np.inf), np.full(len(sr), np.inf)
        for p in (a, b):
            if p is not None:
                lower = np.maximum(lower, y[p] - GRADE * np.abs(sr - s[p]))
                upper = np.minimum(upper, y[p] + GRADE * np.abs(sr - s[p]))
        if (lower > upper).any():
            out[run] = np.interp(sr, [s[a], s[b]], [y[a], y[b]])
        else:
            ends = [p for p in (a, b) if p is not None]
            ss = np.concatenate([sr, s[ends]])
            v = np.concatenate([np.clip(y[run], lower, upper), y[ends]])
            gap = np.abs(sr[:, None] - ss[None, :])
            high = (v[None, :] - GRADE * gap).max(axis=1)
            low = (v[None, :] + GRADE * gap).min(axis=1)
            out[run] = np.clip(0.5 * (high + low), lower, upper)
        k = j + 1
    return out


def shift_objects(change):
    """Placed objects standing on graded ground moved up or down with it."""
    import terrain_object_archive as toa
    header, templates, cells = toa.read(at.OBJECTS)
    span_x = header["cells_x"] * header["cell_width"]
    span_z = header["cells_y"] * header["cell_depth"]
    moved = 0
    for key, layers in cells.items():
        x0, z0 = key[0] * span_x, key[1] * span_z
        new_layers = []
        for name, placements, exact in layers:
            out = []
            for pl in placements:
                d = float(ao.bilinear(change, [x0 + pl[1][0]], [z0 + pl[1][2]])[0])
                if abs(d) > 0.05:
                    pl = (pl[0], (pl[1][0], pl[1][1] + d, pl[1][2])) + tuple(pl[2:])
                    moved += 1
                out.append(pl)
            new_layers.append((name, out, exact))
        cells[key] = new_layers
    if moved:
        toa.write(at.OBJECTS, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                  header["cell_depth"], templates, cells)
    return moved


def road_decks_xml():
    attributes = {
        "terrainObjectName": "", "surfaceMaterial": "Engine/Core/Assets/Roads/Materials/deck_asphalt.material",
        "structureMaterial": CONCRETE, "thickness": "0.5", "parapetHeight": "1.05", "parapetWidth": "0.4", "parapetLead": "10",
        "sidewalkRaise": "0.18", "step": "4", "girders": "5", "girderDepth": "1.3", "girderWidth": "0.45",
        "girderMinSpan": "25", "colliders": "true"}
    return "<components:RoadDecks " + " ".join(f'RoadDecks.{k}="{v}"' for k, v in attributes.items()) + " />"


def lay_out(c, elements, heights, ways, graph, index, buildings, report):
    """The section's road: (points, zone, water middle s, head joint, tail joint, half width,
    axis origin, axis, water extent along it), or None (no water section)."""
    points = bridge_points(elements, c["osm"])
    sections = pick(water_sections(points, heights), c.get("section"))
    if not sections:
        report.append(f"{c['name']}: no water section found")
        return None
    wet = np.vstack([w for _, w in sections])
    line, axis, origin, (w0, w1), s_axis = centre_line(points, wet, (500.0, 500.0))
    # The bridge runs shore to shore: from the water section's outermost water (along the
    # axis) on over any beach until the ground stands LAND over the water, END_MARGIN further.
    half = ao.road_half_width(lanes(c["lanes"], c.get("median", 0.0)))
    _, g0 = ground_along(line, heights, half)
    inside = np.nonzero((s_axis >= w0) & (s_axis <= w1))[0]
    k0, k1 = int(inside.min()), int(inside.max())
    while k0 > 0 and g0[k0] < WATER + LAND:
        k0 -= 1
    while k1 < len(line) - 1 and g0[k1] < WATER + LAND:
        k1 += 1
    inside_building = at.under_buildings(line, half + 0.5, buildings) > 0.0
    # A bank rising to the deck's design height within BLUFF_REACH of the water (a gorge: the
    # Palisades, the Harlem River's bluffs) carries the bridge on to its top, where the real
    # deck lands; a building on the way stops it.
    # A crossing with its own bluff_reach (the GWB) lands on its bank's top whatever its
    # height (the highest ground in reach before a building), when lower than the deck.
    top, reach = c["deck"] - BLUFF_SLACK, int(c.get("bluff_reach", BLUFF_REACH) / STEP)
    for k, step in ((k0, -1), (k1, 1)):
        window = []
        for j in range(k, min(max(k + step * reach, 0), len(line) - 1) + step, step):
            if inside_building[j]:
                break
            window.append(j)
        if not window:
            continue
        target = top
        if "bluff_reach" in c:
            target = min(top, float(g0[window].max()) - 1.0)
        reached = next((j for j in window if g0[j] >= target), None)
        if reached is not None:
            if step < 0:
                k0 = reached
            else:
                k1 = reached
    # The margin onto the shore stops short of a building (an end lands beside it, not in it).
    margin = int(np.ceil(END_MARGIN / STEP))
    lo, hi = k0, k1
    while lo > max(k0 - margin, 0) and not inside_building[lo - 1]:
        lo -= 1
    while hi < min(k1 + margin, len(line) - 1) and not inside_building[hi + 1]:
        hi += 1
    line = line[lo:hi + 1]
    first_out = line[0] - line[1]
    last_out = line[-1] - line[-2]
    own = (at.resample(line, 2.0)[0], 2.0 * half + 8.0)
    graph.block(buildings, half + 1.0, own, line[0])
    head = connect(line[0], first_out / np.hypot(*first_out), ways, graph, index, False, buildings, half, own,
                   heights)[::-1]
    graph.block(buildings, half + 1.0, own, line[-1])
    tail = connect(line[-1], last_out / np.hypot(*last_out), ways, graph, index, True, buildings, half, own,
                   heights)
    pts = np.vstack([head.reshape(-1, 2), line, tail.reshape(-1, 2)])
    pts, s = at.resample(pts, STEP)
    # The bridge (zone) between the shore ends; the water section's middle along the road.
    zone = (float(s[int(np.argmin(np.hypot(*(pts - line[0]).T)))]),
            float(s[int(np.argmin(np.hypot(*(pts - line[-1]).T)))]))
    d_mid = np.hypot(*(pts - (origin + axis * (w0 + w1) / 2)).T)
    s_mid = float(np.clip(s[int(np.argmin(d_mid))], zone[0], zone[1]))
    return pts, zone, s_mid, head, tail, half, origin, axis, w0, w1


def build(elements, heights, text, only=None, layouts=None):
    """(group element, report lines, views, laid, shots); `layouts` (name: the layout of an earlier
    build, filled in when given empty) keeps each road where it was (--grade lays the bridges on the
    graded ground along the roads it graded)."""
    roads = at.scene_roads(re.sub(rf'\n(\s*)<item name="{GROUP}"[^>]*>.*?\n\1</item>', "", text, flags=re.S))
    index = at.RoadIndex(roads)
    ways = at.approach_ways(elements)
    graph = RoadGraph(elements)
    buildings = at.building_footprints()
    ET.register_namespace("components", NS)
    out = ET.Element("item", name=GROUP, enabled="true", static="true")
    out.append(ao.transform_xml((0, 0, 0)))
    ET.SubElement(out, "components")
    children = ET.SubElement(out, "children")
    report, views, hubs = [], [], {}
    laid, shots = [], []
    for c in CROSSINGS:
        if only and only not in c["name"]:
            continue
        if layouts is not None and c["name"] in layouts:
            pts, zone, s_mid, head, tail, half, origin, axis, w0, w1 = layouts[c["name"]]
            s = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(pts, axis=0).T))])
        else:
            found = lay_out(c, elements, heights, ways, graph, index, buildings, report)
            if found is None:
                continue
            pts, zone, s_mid, head, tail, half, origin, axis, w0, w1 = found
            if layouts is not None:
                layouts[c["name"]] = found
        s, y, ground = profile(c, pts, s_mid, zone, heights, half)
        group = item(c["name"], (0, 0, 0))
        road, half = road_item(f"{c['name']} road", c, pts, y)
        group.find("children").append(road)
        _, _, centre, lowest = ground_lines(pts, heights, half)
        clear = structure(c, group, pts, s, y, ground, s_mid, half, zone, lowest, centre)
        piers = approach_piers(c, group, pts, s, y, ground, clear)
        children.append(group)
        laid.append((pts, y, ground, half, centre))
        # End shots (GameBackendCapture --shots, not scene views): on the road 50 m outside each
        # shore end (or its last point), 3 m up, looking along the bridge 120 m past the end.
        for tag, edge, outward in (("end1", zone[0], -1.0), ("end2", zone[1], 1.0)):
            v = float(np.clip(edge + outward * 50.0, s[0], s[-1]))
            eye, _ = frame_at(pts, s, v)
            v_look = float(np.clip(edge - outward * 120.0, zone[0], zone[1]))
            look, _ = frame_at(pts, s, v_look)
            shots.append((f"{re.sub('[^a-z0-9]+', '_', c['name'].lower()).strip('_')}_{tag}",
                          (eye[0], float(np.interp(v, s, y)) + 3.0, eye[1]),
                          (look[0], float(np.interp(v_look, s, y)) + 3.0, look[1])))
        ends = tuple("joined" if index.nearest(p, at.TerrainJoin.JOIN_DISTANCE) or len(j) else "open"
                     for p, j in ((pts[0], head), (pts[-1], tail)))
        # Metres of road whose width crosses a building's footprint (on the bridge, in its joints).
        hit = at.under_buildings(pts, half + 0.5, buildings) > 0.0
        on_bridge = (s >= zone[0]) & (s <= zone[1])
        through = (int((hit & on_bridge).sum()) * STEP, int((hit & ~on_bridge).sum()) * STEP)
        report.append(f"{c['name']}: through buildings {through[0]} m bridge, {through[1]} m joints")
        report.append(f"{c['name']}: {c['kind']}, bridge {zone[1] - zone[0]:.0f} m (water {w1 - w0:.0f} m), "
                      f"joints {len(head)} + {len(tail)} points, deck {float(y.max()):.1f} m (design {c['deck']:.1f}), "
                      f"{piers} piers, ends {ends}")
        # A view from the deck's end towards mid-span, and one from the water beside it.
        p_end, d_end = frame_at(pts, s, zone[0] + 30.0)
        p_mid, _ = frame_at(pts, s, s_mid)
        views.append((f"{c['name']} deck view", (p_end[0], float(np.interp(zone[0] + 30.0, s, y)) + 1.7, p_end[1]),
                      (p_mid[0], float(np.interp(s_mid, s, y)) + 6.0, p_mid[1])))
        right = np.array([d_end[1], -d_end[0]])
        span = zone[1] - zone[0]
        # From the water beside the bridge: the first candidate (either side, nearer first) over water.
        eye = p_mid + right * max(300.0, 0.6 * span)
        for reach in (max(300.0, 0.6 * span), 250.0, 400.0, 200.0, 550.0, 150.0, 700.0):
            found = next((p_mid + right * side * reach for side in (1.0, -1.0)
                          if float(ao.bilinear(heights, *(p_mid + right * side * reach)[:, None])[0]) < -1.0), None)
            if found is not None:
                eye = found
                break
        views.append((f"{c['name']} river view", (eye[0], 12.0, eye[1]),
                      (p_mid[0], float(np.interp(s_mid, s, y)) * 0.8, p_mid[1])))
    return out, report, views, laid, shots


def apply(text, group, views):
    ET.indent(group, "  ")
    body = ET.tostring(group, encoding="unicode").replace("ns0:", "components:")
    body = re.sub(r' xmlns:\w+="urn:engine-components"', "", body)
    existing = re.search(rf'\n(\s*)<item name="{GROUP}"[^>]*>.*?\n\1</item>', text, re.S)
    if existing:
        indent, start, end = existing.group(1), existing.start(), existing.end()
    else:
        tunnels = re.search(rf'\n(\s*)<item name="{at.GROUP}"[^>]*>.*?\n\1</item>', text, re.S)
        assert tunnels, "no Tunnels group"
        indent, start, end = tunnels.group(1), tunnels.end(), tunnels.end()
    text = text[:start] + "\n" + "\n".join(indent + line for line in body.split("\n")) + text[end:]
    terrain = text.index(f'<item name="{TERRAIN}"')
    components_end = text.index("\n      </components>", terrain)
    block = text[terrain:components_end]
    found = re.search(r"\n\s*<components:RoadDecks [^>]*/>", block)
    line = "\n        " + road_decks_xml()
    if found:
        text = text[:terrain + found.start()] + line + text[terrain + found.end():]
    else:
        text = text[:components_end] + line + text[components_end:]
    names = "|".join(re.escape(c["name"]) for c in CROSSINGS)
    text = re.sub(rf'    <item name="(?:{names}) (?:deck|river) view"[^>]*>.*?\n    </item>\n', "", text, flags=re.S)
    anchor = text.index("    <item name=\"Ruins collapsed view\"")
    text = text[:anchor] + "".join(at.view_xml(*v) for v in views) + text[anchor:]
    return text


def main():
    args = sys.argv[1:]
    only = args[args.index("--only") + 1] if "--only" in args else None
    if "--cook" in args:
        cook_tower()
        print("cooked the Brooklyn tower, its granite and prefab")
    elements = json.loads(ao.OSM.read_text(encoding="utf-8"))["elements"]
    if "--grade" in args:
        # Graded from the heights as they were before any grading (kept in HEIGHTS_BEFORE), so a
        # rerun grades afresh.
        import shutil
        HEIGHTS_BEFORE.parent.mkdir(parents=True, exist_ok=True)
        if HEIGHTS_BEFORE.exists():
            shutil.copyfile(HEIGHTS_BEFORE, at.HEIGHTS)
        else:
            shutil.copyfile(at.HEIGHTS, HEIGHTS_BEFORE)
    heights = ao.heights()
    raw = SCENE.read_bytes().decode("utf-8")
    crlf = "\r\n" in raw
    text = raw.replace("\r\n", "\n")
    layouts = {}
    group, report, views, laid, shots = build(elements, heights, text, only, layouts)
    if "--grade" in args and not only:
        heights, change = grade(laid, heights)
        print(f"graded {int((change != 0).sum())} vertices (cut {-change.min():.1f} m, fill {change.max():.1f} m)")
        if "--dry" not in args:
            at.write_heights(heights)
            print(f"moved {shift_objects(change)} placed objects with the ground")
        group, report, views, laid, shots = build(elements, heights, text, only, layouts)
    print("\n".join(report))
    if "--shots" in args:
        Path(args[args.index("--shots") + 1]).write_text("".join(
            f"{name} {','.join(f'{v:.2f}' for v in eye)} {','.join(f'{v:.2f}' for v in target)}\n"
            for name, eye, target in shots), encoding="utf-8")
    if "--dry" in args:
        return
    text = apply(text, group, views)
    print(f"cleared {clear_forest(laid)} outskirts trees and undergrowth along the bridge roads")
    SCENE.write_bytes((text.replace("\n", "\r\n") if crlf else text).encode("utf-8"))
    print(f"wrote {len(group.find('children'))} crossings into {SCENE.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
