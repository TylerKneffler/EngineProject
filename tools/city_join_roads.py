"""Joins the city's road pieces into continuous roads (.md/todo.md "Road system";
user, 2026-12-02: "joining the avenue pieces").

city_streets.py writes a Road per connected run of a street with one lane
layout, so a street breaks into a new Road wherever the centreline data's
attributes change: every one of the city's 2,805 same-street joints is a lane
change, and most are noise in the data (a block of "one 6 m lane" where the
lane count was missing, then four lanes again). At each joint the curbs, paint
and sidewalks restart, and crossings made of four road ends stay nodes rather
than continuous roads crossing.

Here, pieces of one street meeting end to end (the only two ends of that street
at the point, the same one-way sense, the same curbs, both with or without a
no-sidewalk kit) form chains, each walked in one direction (pieces drawn the
other way are reversed, their lanes with them: RoadProfile.h ReverseRoadSpec).
A chain is split where the roadbed's width changes by more than WIDTH_CHANGE of
the run so far (an avenue narrowing, a plaza: real changes stay joints); each
run becomes one Road with the lane layout covering most of its length. The
sidewalks are measured again for the joined roads (city_sidewalks.py), and
their no-sidewalk kits written again to the new lengths, then their street
furniture (city_road_kits.py).

Usage: python tools/city_join_roads.py [--dry-run]
"""

import argparse
import collections
import copy
import math
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import city_sidewalks   # noqa: E402

SCENE = city_sidewalks.SCENE
NS = "urn:engine-components"
C = f"{{{NS}}}"
WIDTH_CHANGE = 0.2     # a run ends where the roadbed width leaves its median by more than this share
NODE = 0.05            # m: ends this close meet
SHORT_PIECE = 25.0     # m: a piece this short joins another street's piece it continues (same lanes)


def tokens(spec):
    return spec.split()


def paved(spec):
    """The lanes without sidewalks (W), as tokens."""
    return [t for t in tokens(spec) if not t.startswith("W")]


def reverse_spec(spec):
    """RoadProfile.h ReverseRoadSpec: lanes and separators reversed, arrows flipped."""
    out = []
    for t in reversed(tokens(spec)):
        if t[0] in "TPBMSWtpbmsw":
            t = t.replace(">", "#").replace("<", ">").replace("#", "<")
        out.append(t)
    return " ".join(out)


def width_of(lane_tokens):
    total = 0.0
    for t in lane_tokens:
        match = re.match(r"^[TPBMSW](\d+(?:\.\d+)?)", t)
        if match:
            total += float(match.group(1))
    return total


def one_way(lane_tokens):
    """+1 all travel lanes forward, -1 all backward, 0 two-way (or none)."""
    arrows = {t[-1] for t in lane_tokens if t.startswith("T")}
    if arrows == {">"}:
        return 1
    if arrows == {"<"}:
        return -1
    return 0


def roads_of(root):
    """[(item, parent, Road element, points [(x, y, z)])] for every road in the scene."""
    parents = {child: parent for parent in root.iter() for child in parent}
    roads = []
    for item in root.iter("item"):
        road = item.find(f"components/{C}Road")
        children = item.find("children")
        if road is None or children is None:
            continue
        points = []
        for child in children:
            position = child.find("transform/Transform.position")
            if child.get("name", "").startswith("Point") and position is not None:
                points.append(tuple(map(float, position.text.split())))
        if len(points) >= 2:
            roads.append((item, parents[item], road, points))
    return roads


def chains(roads):
    """Chains of road indices, each with each piece's direction (True: as drawn)."""
    key = lambda p: (round(p[0] / NODE), round(p[2] / NODE))
    ends = collections.defaultdict(list)
    for index, (_, _, _, points) in enumerate(roads):
        ends[key(points[0])].append((index, True))
        ends[key(points[-1])].append((index, False))
    base = lambda index: roads[index][0].get("name", "").rsplit(" ", 1)[0]
    has_kit = lambda index: roads[index][0].find(f"components/{C}RoadKit") is not None
    links = collections.defaultdict(dict)   # index -> {at_start: (other, other_at_start)}
    def same_lanes_walked(a, a_start, b, b_start):
        """Their lanes alike, walking from a into b."""
        lanes_a = " ".join(paved(roads[a][2].get("Road.lanes", "")))
        lanes_b = " ".join(paved(roads[b][2].get("Road.lanes", "")))
        walk_a = reverse_spec(lanes_a) if a_start else lanes_a
        walk_b = lanes_b if b_start else reverse_spec(lanes_b)
        return walk_a == walk_b

    for group in ends.values():
        by_street = collections.defaultdict(list)
        for index, at_start in group:
            by_street[base(index)].append((index, at_start))
        pairs = list(by_street.values())
        # A street renamed where it crosses another (Bond Street becomes East
        # 2nd Street across the Bowery's median): when its pieces are the only
        # two road ends there and one is a short piece with the same lanes,
        # they are one roadway. Kept apart, the curbs had no room for corners
        # on 6-7 m pieces between the median's roadways (2026-12-03).
        if len(group) == 2 and len(by_street) == 2:
            (a, a_start), (b, b_start) = group
            short = min(length_of(roads[a][3]), length_of(roads[b][3])) < SHORT_PIECE
            if a != b and short and same_lanes_walked(a, a_start, b, b_start):
                pairs = [group]
        for pair in pairs:
            if len(pair) != 2:
                continue
            (a, a_start), (b, b_start) = pair
            if a == b:
                continue
            road_a, road_b = roads[a][2], roads[b][2]
            if road_a.get("Road.curbs") != road_b.get("Road.curbs") or has_kit(a) != has_kit(b):
                continue
            if road_a.get("Road.endLanes") or road_b.get("Road.endLanes"):
                continue
            # The same one-way sense, walking from a into b.
            lanes_a = paved(road_a.get("Road.lanes", ""))
            lanes_b = paved(road_b.get("Road.lanes", ""))
            walk_a = one_way(lanes_a) * (1 if not a_start else -1)
            walk_b = one_way(lanes_b) * (1 if b_start else -1)
            if walk_a != walk_b:
                continue
            links[a][a_start] = (b, b_start)
            links[b][b_start] = (a, a_start)
    def walk(start, forward, seen):
        """From `start`, walked as drawn (forward) or reversed, through its links."""
        chain, index = [], start
        while index not in seen:
            seen.add(index)
            chain.append((index, forward))
            nxt = links[index].get(not forward)   # leaving by the last point (forward) or the first
            if not nxt:
                break
            index, forward = nxt[0], nxt[1]       # entered at its first point: walked as drawn
        return chain

    seen, result = set(), []
    # Chain ends first (one link), walking away from the link; then loops.
    for index in sorted(links):
        if index not in seen and len(links[index]) == 1:
            chain = walk(index, False in links[index], seen)
            if len(chain) > 1:
                result.append(chain)
    for index in sorted(links):
        if index not in seen:
            chain = walk(index, True, seen)
            if len(chain) > 1:
                result.append(chain)
    return result


def runs(chain, roads):
    """The chain split where the roadbed width changes: lists of (index, forward)."""
    out, current, widths = [], [], []
    for index, forward in chain:
        width = width_of(paved(roads[index][2].get("Road.lanes", "")))
        if current:
            median = sorted(widths)[len(widths) // 2]
            if median > 0 and abs(width - median) / median > WIDTH_CHANGE:
                out.append(current)
                current, widths = [], []
        current.append((index, forward))
        widths.append(width)
    out.append(current)
    return [run for run in out if len(run) > 1]


def length_of(points):
    return sum(math.dist((a[0], a[2]), (b[0], b[2])) for a, b in zip(points, points[1:]))


def join(run, roads):
    """Joins a run into its first piece: points, lanes; returns the pieces to remove."""
    first_item, _, first_road, _ = roads[run[0][0]]
    points, lengths = [], collections.Counter()
    for index, forward in run:
        piece = roads[index][3] if forward else list(reversed(roads[index][3]))
        lanes = " ".join(paved(roads[index][2].get("Road.lanes", "")))
        if not forward:
            lanes = reverse_spec(lanes)
        lengths[lanes] += length_of(piece)
        points.extend(piece if not points else piece[1:])
    layout = lengths.most_common(1)[0][0]
    first_road.set("Road.lanes", layout)
    # Sidewalks and the no-sidewalk kit are written again by city_sidewalks.py.
    for kit in first_item.findall(f"components/{C}RoadKit"):
        first_item.find("components").remove(kit)
    children = first_item.find("children")
    template = next(child for child in children if child.get("name", "").startswith("Point"))
    for child in list(children):
        if child.get("name", "").startswith("Point"):
            children.remove(child)
    for k, (x, y, z) in enumerate(points):
        point = copy.deepcopy(template)
        point.set("name", f"Point {k + 1}")
        point.find("transform/Transform.position").text = f"{x:.9g} {y:.9g} {z:.9g}"
        children.append(point)
    return [index for index, _ in run[1:]]


def apply(dry_run=False):
    ET.register_namespace("components", NS)
    tree = ET.parse(SCENE)
    roads = roads_of(tree.getroot())
    found = chains(roads)
    all_runs = [run for chain in found for run in runs(chain, roads)]
    pieces = sum(len(run) for run in all_runs)
    summary = {"roads": len(roads), "chains": len(found), "runs": len(all_runs), "pieces_joined": pieces,
               "roads_after": len(roads) - pieces + len(all_runs)}
    if dry_run:
        return summary
    removed = set()
    for run in all_runs:
        removed.update(join(run, roads))
    for index in sorted(removed):
        item, parent = roads[index][0], roads[index][1]
        parent.remove(item)
    ET.indent(tree.getroot(), "  ")
    text = '<?xml version="1.0"?>\n' + ET.tostring(tree.getroot(), encoding="unicode") + "\n"
    SCENE.write_text(text, encoding="utf-8", newline="\n")
    summary["sidewalks"] = city_sidewalks.apply(SCENE)
    import city_road_kits   # street furniture on the joined roads
    summary["road_kits"] = city_road_kits.apply(SCENE)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dry-run", action="store_true", help="count only; leave the scene as it is")
    args = parser.parse_args()
    print(apply(args.dry_run))


if __name__ == "__main__":
    main()
