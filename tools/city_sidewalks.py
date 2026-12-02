"""Sidewalks for the city's roads (.md/todo.md "Road system"): each Road gets a W
lane at either edge of its lanes (RoadProfile.h), the distance from its curb to
the building line on that side, and Road.sidewalkLayer, so the road paints its
sidewalks past the curb (they wrap junction corners and stop at crossings).

Widths are measured, not guessed: along each road, every SAMPLE_STEP metres
(away from its ends, where junctions are), a ray from the curb outward meets the
nearest building box (the object archive's "Buildings" layer, as
build_city_blockout.py placed them); a side's width is the median of its hits.
Sides with too few hits (parks, plazas, the waterfront) take the NYC standard:
20 ft (6.1 m) beside wide roadbeds (avenues), 15 ft (4.6 m) beside the rest.
Highways, ramps, tunnel and bridge approaches and Central Park's drives get no
sidewalk: their lanes carry the standard widths and a RoadKit section over the
whole road switches them off (the road kit tool edits it like any section).

Measured 2026-12-02 on Midtown and the Upper West Side: 4.95 m beside side
streets, 6.35 m beside avenues, the same on both sides of a street.

Updates Scenes/City/manhattan_blockout.scene in place (only the Road
components' lanes, endLanes and sidewalkLayer). city_streets.py calls apply()
after writing the roads, so its runs keep the sidewalks.

Usage: python tools/city_sidewalks.py [--dry-run]
"""

import argparse
import math
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import LineString, Polygon

sys.path.insert(0, str(Path(__file__).resolve().parent))
import terrain_object_archive as toa   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
SCENE = ASSETS / "Scenes" / "City" / "manhattan_blockout.scene"
ARCHIVE = ASSETS / "City" / "Manhattan" / "Terrain" / "world.objects"
NS = "{urn:engine-components}"
SIDEWALK_LAYER = 0            # city_streets.CONCRETE: the paving flags
ROAD_KIT = "Assets/Roads/Kit/road_kit.json"
SAMPLE_STEP = 8.0             # m between measurements along a road
END_CLEARANCE = 12.0          # m: no measurements this close to a road's ends (junctions)
REACH = 15.0                  # m past the curb a ray looks for a building
MIN_HITS = 3                  # hits a side needs to use its own median
WIDTH_RANGE = (1.5, 9.0)      # m: measured widths are clamped to this
WIDE_ROADBED = 15.0           # m: roadbeds this wide take the avenue default
DEFAULT_WIDE, DEFAULT_NARROW = 6.1, 4.6   # m: 20 ft and 15 ft
# Roads without sidewalks by name (the city's highways, their ramps, tunnel and
# bridge approaches, Central Park's drives and transverses), besides those
# whose curbs are off (city_streets.py turns them off by road type; until that
# runs where the city's caches are, the names catch them).
NO_SIDEWALK_NAMES = re.compile(
    r"FRANKLIN D ROOSEVELT DR|FDR DR|HENRY HUDSON|HARLEM RIVER DR|HWY|PKWY|PARKWAY|EXPWY|EXIT|ENTRANCE|"
    r"EN$|APPR|APPROACH|TUNNEL|TUNL|RAMP|LOWERDECK|LOWER LEVEL|TRANSVERSE|^(WEST|EAST|CENTER) DR$|"
    r"BRIDGE (ENTRANCE|EXIT)|CBE ")


def roadbed_width(lanes):
    """Paved width of a lanes spec (every lane but W), as RoadProfile reads it."""
    width = 0.0
    for token in lanes.split():
        match = re.match(r"^([TPBMSW])(\d+(?:\.\d+)?)", token)
        if match and match.group(1) != "W":
            width += float(match.group(2))
    return width


def without_sidewalks(lanes):
    return " ".join(token for token in lanes.split() if not token.startswith("W"))


def with_sidewalks(lanes, left, right):
    if not lanes.strip():
        return lanes
    return f"W{left:.1f} {without_sidewalks(lanes)} W{right:.1f}"


def building_boxes():
    """The archive's building boxes as polygons (x, z in the city frame)."""
    header, _, cells = toa.read(ARCHIVE)
    span = header["cells_x"] * header["cell_width"]
    polygons = []
    for (cx, cz), layers in cells.items():
        for name, placements, _ in layers:
            if name != "Buildings":
                continue
            for _, (x, _, z), yaw, scale, stretch, *_ in placements:
                wx, wz = cx * span + x, cz * span + z
                hx, hz = stretch[0] * scale / 2, stretch[2] * scale / 2
                c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
                polygons.append(Polygon([(wx + c * px + s * pz, wz - s * px + c * pz)
                                         for px, pz in ((-hx, -hz), (hx, -hz), (hx, hz), (-hx, hz))]))
    return polygons


def scene_roads(root):
    """(Road element, points [(x, z)], item) for every Road in the scene, in document order."""
    roads = []
    for item in root.iter("item"):
        road = item.find(f"components/{NS}Road")
        children = item.find("children")
        if road is None or children is None:
            continue
        points = []
        for child in children:
            position = child.find("transform/Transform.position")
            if child.get("name", "").startswith("Point") and position is not None:
                x, _, z = map(float, position.text.split())
                points.append((x, z))
        roads.append((road, points, item))
    return roads


def has_sidewalks(item, road, points):
    if road.get("Road.curbs") == "false" or len(points) < 2:
        return False
    name = item.get("name", "").rsplit(" ", 1)[0]   # "W 45 ST 4163": the street's name
    return not NO_SIDEWALK_NAMES.search(name)


def measure(roads, polygons):
    """Per road: (left, right) sidewalk widths, or None (no curbs: none)."""
    tree = shapely.STRtree(polygons)
    polygons = np.array(polygons, dtype=object)
    rays, starts, owners = [], [], []
    for index, (road, points, item) in enumerate(roads):
        if not has_sidewalks(item, road, points):
            continue
        half = roadbed_width(road.get("Road.lanes", "")) / 2
        line = LineString(points)
        for d in np.arange(END_CLEARANCE, line.length - END_CLEARANCE, SAMPLE_STEP):
            p, q = line.interpolate(d), line.interpolate(min(d + .5, line.length))
            dx, dz = q.x - p.x, q.y - p.y
            length = math.hypot(dx, dz)
            if length < 1e-6:
                continue
            dx, dz = dx / length, dz / length
            # Right looking along the road (TerrainTrails.cpp Across): (dz, -dx).
            for side, (nx, nz) in (("right", (dz, -dx)), ("left", (-dz, dx))):
                start = (p.x + nx * half, p.y + nz * half)
                end = (p.x + nx * (half + REACH), p.y + nz * (half + REACH))
                rays.append(LineString([start, end]))
                starts.append(shapely.Point(start))
                owners.append((index, side))
    widths = {}
    if rays:
        pairs = tree.query(np.array(rays, dtype=object), predicate="intersects")
        distances = shapely.distance(np.array(starts, dtype=object)[pairs[0]], polygons[pairs[1]])
        nearest = {}
        for ray, distance in zip(pairs[0], distances):
            nearest[ray] = min(nearest.get(ray, math.inf), float(distance))
        for ray, distance in nearest.items():
            widths.setdefault(owners[ray], []).append(distance)
    result = []
    for index, (road, points, item) in enumerate(roads):
        default = DEFAULT_WIDE if roadbed_width(road.get("Road.lanes", "")) >= WIDE_ROADBED else DEFAULT_NARROW
        if len(points) < 2:
            result.append(None)
            continue
        if not has_sidewalks(item, road, points):
            # No sidewalk: the standard widths in its lanes, switched off by a
            # road kit section over its whole length (editable by hand).
            result.append((default, default, LineString(points).length))
            continue
        sides = []
        for side in ("left", "right"):
            hits = widths.get((index, side), [])
            value = float(np.median(hits)) if len(hits) >= MIN_HITS else default
            sides.append(min(max(value, WIDTH_RANGE[0]), WIDTH_RANGE[1]))
        result.append((sides[0], sides[1], None))
    return result


def escape(value):
    return value.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace('"', "&quot;")


def no_sidewalk_kit(indent, length):
    """A RoadKit with one section switching the sidewalks off along the whole road."""
    return (f'{indent}<components:RoadKit RoadKit.kit="{ROAD_KIT}">\n'
            f'{indent}  <RoadKit.sections>\n'
            f'{indent}    <item from="0" to="{length + 1:.1f}" side="0" sidewalk="0" />\n'
            f'{indent}  </RoadKit.sections>\n'
            f'{indent}</components:RoadKit>\n')


def apply(scene=SCENE, dry_run=False):
    """Measures and writes the sidewalks into the scene's Roads; returns a summary."""
    text = scene.read_text(encoding="utf-8")
    roads = scene_roads(ET.fromstring(text.encode("utf-8")))
    widths = measure(roads, building_boxes())
    # Rewrite each Road component's attributes in place, in document order
    # (the rest of the file is left byte for byte).
    pattern = re.compile(r"<components:Road (?P<attributes>[^>]*?)(?P<end>/?>)")
    matches = list(pattern.finditer(text))
    if len(matches) != len(roads):
        raise SystemExit(f"{len(matches)} Road elements in the text, {len(roads)} parsed")
    pieces, at, measured, without = [], 0, [], 0
    for match, (road, _, item), sides in zip(matches, roads, widths):
        attributes = match.group("attributes")
        attributes = re.sub(r'\s*Road\.sidewalkLayer="[^"]*"', "", attributes)
        kit = ""
        if sides is not None:
            left, right, length = sides
            if length is None:
                measured.append((left, right))
            else:
                without += 1
                if item.find(f"components/{NS}RoadKit") is None:   # a kit there was edited by hand: kept
                    line = text.rfind("\n", 0, match.start()) + 1
                    kit = no_sidewalk_kit(text[line:match.start()], length)
            for key in ("lanes", "endLanes"):
                value = road.get(f"Road.{key}")
                if value is None:
                    continue
                attributes = re.sub(rf'Road\.{key}="[^"]*"',
                                    lambda _: f'Road.{key}="{escape(with_sidewalks(value, left, right))}"',
                                    attributes, count=1)
            attributes = attributes.rstrip() + f' Road.sidewalkLayer="{SIDEWALK_LAYER}"'
        pieces.append(text[at:match.start()])
        pieces.append(f"<components:Road {attributes.strip()} {match.group('end')}")
        at = match.end()
        if kit:
            # After the Road element's line.
            newline = text.find("\n", at) + 1
            pieces.append(text[at:newline] + kit)
            at = newline
    pieces.append(text[at:])
    if not dry_run:
        scene.write_text("".join(pieces), encoding="utf-8", newline="\n")
    values = np.array(measured) if measured else np.zeros((0, 2))
    return {"roads": len(roads), "with_sidewalks": len(measured), "no_sidewalk_sections": without,
            "median_m": round(float(np.median(values)), 2) if len(values) else 0.0,
            "p10_m": round(float(np.percentile(values, 10)), 2) if len(values) else 0.0,
            "p90_m": round(float(np.percentile(values, 90)), 2) if len(values) else 0.0}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dry-run", action="store_true", help="measure only; leave the scene as it is")
    args = parser.parse_args()
    print(apply(dry_run=args.dry_run))


if __name__ == "__main__":
    main()
