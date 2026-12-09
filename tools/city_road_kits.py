"""Street furniture on the city's roads (.md/todo.md "Road system"): a RoadKit on
every road of Scenes/City/manhattan_blockout.scene (Engine/Core/Components/Terrain/
RoadKit.h; the kit is tools/road_kit.py's Assets/Roads/Kit/road_kit.json).

  Streets with sidewalks: street lights along both sides every LIGHT_SPACING m,
  a hydrant every HYDRANT_SPACING m on the right; at their junctions the
  "Signalized" rule (signals on the approaches, name signs at the corners;
  nearly every Manhattan intersection has signals), or "Names only" on narrow
  roadbeds (alleys, slips: under NARROW m).
  Roads without sidewalks (highways, ramps, approaches, park drives: their
  no-sidewalk section, city_sidewalks.py): street lights only, every
  HIGHWAY_LIGHT_SPACING m, no junction items.

This script owns each kit's rows and junction rule set (rewritten every run);
the sections (city_sidewalks.py) and single items (placed by hand) are kept.
city_join_roads.py runs it after the sidewalks.

Usage: python tools/city_road_kits.py
"""

import collections
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import city_sidewalks   # noqa: E402

SCENE = city_sidewalks.SCENE
NS = "urn:engine-components"
C = f"{{{NS}}}"
KIT = city_sidewalks.ROAD_KIT
LIGHT_SPACING = 30.0
HIGHWAY_LIGHT_SPACING = 45.0
HYDRANT_SPACING = 120.0
NARROW = 7.0


def kit_rows(with_sidewalks):
    """The rows a road's kit gets: (item, side, spacing)."""
    if with_sidewalks:
        return [("Street light", 0, LIGHT_SPACING), ("Hydrant", 1, HYDRANT_SPACING)]
    return [("Street light", 0, HIGHWAY_LIGHT_SPACING)]


def apply(scene=SCENE):
    ET.register_namespace("components", NS)
    tree = ET.parse(scene)
    counts = collections.Counter()
    for item in tree.getroot().iter("item"):
        components = item.find("components")
        road = components.find(f"{C}Road") if components is not None else None
        children = item.find("children")
        if road is None or children is None:
            continue
        points = [child for child in children if child.get("name", "").startswith("Point")]
        if len(points) < 2:
            continue
        walks = city_sidewalks.has_sidewalks(item, road, [(0, 0)] * len(points))
        kit = components.find(f"{C}RoadKit")
        if kit is None:
            kit = ET.SubElement(components, f"{C}RoadKit")
        kit.set("RoadKit.kit", KIT)
        # Rows and the junction rule set are this script's; sections and items stay.
        for old in kit.findall("RoadKit.rows"):
            kit.remove(old)
        rows = ET.SubElement(kit, "RoadKit.rows")
        for name, side, spacing in kit_rows(walks):
            ET.SubElement(rows, "item", item=name, side=str(side), spacing=f"{spacing:g}", to="-1", offset="-1")
        if walks:
            rule = "Signalized" if city_sidewalks.roadbed_width(road.get("Road.lanes", "")) >= NARROW else "Names only"
            kit.set("RoadKit.junctions", rule)
            counts[rule] += 1
        else:
            kit.attrib.pop("RoadKit.junctions", None)
            counts["no sidewalks: lights only"] += 1
    ET.indent(tree.getroot(), "  ")
    text = '<?xml version="1.0"?>\n' + ET.tostring(tree.getroot(), encoding="unicode") + "\n"
    scene.write_text(text, encoding="utf-8", newline="\n")
    return dict(counts)


if __name__ == "__main__":
    print(apply())
