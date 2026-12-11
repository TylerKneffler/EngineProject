"""A small scene to look at the setting's wrecked towers (.md/apocalypse_notes.md "Wrecked
towers"): Scenes/Apocalypse/wrecks_test.scene.

The apocalypse test scene's terrain, sun and camera (tools/apocalypse_test_scene.py; run it
first) with each wreck of Assets/Apocalypse/Wrecks/wrecks.json (tools/apocalypse_wrecks.py) in a
two rows, fronts to +z (the leaning and fallen ones, then the standing ones), and across a street
in front of each leaning one a standing tower of its kit, as tall as the wreck's bent face is
high there: the wreck rests on its roof edge.
Views per wreck ("<name> side", "street", "foot", "pile", "kink", "floor", "back", "far", "hall"),
for captures:
  SCENE=Engine/Core/Assets/Scenes/Apocalypse/wrecks_test.scene sh .local/apocalypse/scripts/shots.sh <tag> <shots>

Usage: python tools/apocalypse_wreck_scene.py
"""

import json
import math
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_test_scene as ats   # noqa: E402
import road_test_scene as rt   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SCENE = ats.SCENE.parent / "wrecks_test.scene"
INDEX = ats.ASSETS / "Apocalypse" / "Wrecks" / "wrecks.json"
NS = rt.NS
KITS = "Assets/Apocalypse/Kits/{}/kit.json"
STREET = 24.0       # from a wreck's front to the tower it leans on
# Where the wrecks stand on the test terrain (x -128..256, z -128..256, flat but for the ridge
# north of z -80), fronts to +z: (x of the front's left end, z of the front). The first row is
# for those that lean or fall forward (a street and a tower in front of each), the second for
# those that stand.
LEANING = [(-110.0, 40.0), (10.0, 40.0), (130.0, 40.0)]
STANDING = [(-100.0, 210.0), (0.0, 210.0), (100.0, 210.0)]


def reach_of(wreck):
    """The height at which the wreck's bent front face crosses the far side of its street
    (None: it does not lean that far)."""
    face = wreck["face"]            # the front face's middle line after the bend: (x, y, z) up its height
    reach = None
    for a, b in zip(face, face[1:]):
        if a[2] <= STREET <= b[2]:
            t = (STREET - a[2]) / max(b[2] - a[2], 1e-6)
            reach = a[1] + (b[1] - a[1]) * t
    return reach


def neighbour(name, kit, x, Z, wreck):
    """A standing tower across the street whose roof edge is where the wreck's bent front face
    passes: (item, floors) or None when the face does not reach that far."""
    data = json.loads((ats.ASSETS / KITS.format(kit).removeprefix("Assets/")).read_text(encoding="utf-8"))
    reach = reach_of(wreck)
    if reach is None:
        return None
    floors = max(2, int((reach - data["crown"] * 0.5 - data["ground"]) / data["floor"]) + 1)
    width, depth = wreck["width"] + 14.0, 26.0
    item = ET.Element("item", name=name, enabled="true")
    item.append(rt.transform((x - 7.0, ats.BASE, Z + STREET + depth)))
    comps = ET.SubElement(item, "components")
    ET.SubElement(comps, f"{{{NS}}}BuildingAssembly", {
        "BuildingAssembly.kit": KITS.format(kit), "BuildingAssembly.width": f"{width:g}",
        "BuildingAssembly.depth": f"{depth:g}", "BuildingAssembly.floors": str(floors),
        "BuildingAssembly.seed": "5", "BuildingAssembly.ruin": "1", "BuildingAssembly.interior": "3",
        "BuildingAssembly.sideWindows": "3"})
    ET.SubElement(item, "children")
    return item, floors


def views(name, x, Z, wreck):
    w, h = wreck["width"], wreck["height"]
    storey = h / wreck["floors"]
    middle = x + w / 2
    return [
        (f"{name} side", (x - 95.0, h * 0.45, Z + 20.0), (middle, h * 0.5, Z + 5.0)),
        (f"{name} street", (x + w + 30.0, 1.7, Z + 13.0), (middle, h * 0.5, Z + 6.0)),
        (f"{name} foot", (x - 26.0, 1.7, Z + 30.0), (x + 6.0, 6.0, Z - 2.0)),
        (f"{name} pile", (x - 30.0, 9.0, Z + 24.0), (x + 4.0, 3.0, Z + 4.0)),
        (f"{name} kink", (x - 34.0, storey * 12.0, Z + 44.0), (middle, storey * 13.0, Z + 6.0)),
        (f"{name} floor", (middle + 13.0, storey * 5.0 + 3.2, Z - 5.0), (x + 2.0, storey * 5.0 + 1.0, Z - wreck["depth"] * 0.6)),
        (f"{name} back", (middle + 30.0, 22.0, Z - wreck["depth"] - 60.0), (middle, h * 0.42, Z - wreck["depth"])),
        (f"{name} far", (middle - 160.0, 40.0, Z + 260.0), (middle, h * 0.45, Z)),
        (f"{name} hall", (middle + 9.0, 1.7, Z - 4.0), (middle - 6.0, 4.0, Z - wreck["depth"] + 4.0)),
    ]


def main():
    rt.ground = ats.ground
    ET.register_namespace("components", NS)
    wrecks = json.loads(INDEX.read_text(encoding="utf-8"))
    tree = ET.parse(ats.SCENE)
    root = tree.getroot()
    objects = root.find("objects")
    keep = {"Landscape Explorer", "Performance overlay", "Late afternoon sun", ats.TERRAIN}
    for item in list(objects):
        if item.get("name") not in keep:
            objects.remove(item)
    group = ET.SubElement(objects, "item", name="Wrecked towers", enabled="true")
    group.append(rt.transform((0.0, 0.0, 0.0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    camera_list, notes = [], []
    slots = {True: list(LEANING), False: list(STANDING)}
    first = None
    for name, wreck in wrecks.items():
        row = slots[reach_of(wreck) is not None]
        if not row:
            notes.append(f"{name} left out (no place left in its row)")
            continue
        x, Z = row.pop(0)
        first = first or (x, Z)
        item = ET.SubElement(children, "item", prefab=wreck["prefab"], enabled="true")
        item.append(rt.transform((x, ats.BASE, Z), (0, 0, 0)))
        for pile in wreck.get("piles", ()):     # its rubble piles, where the wreck has them
            heap = ET.SubElement(children, "item", prefab=pile["prefab"], enabled="true")
            heap.append(rt.transform((x + pile["x"], ats.BASE, Z + pile["z"]), (0, pile["yaw"], 0)))
        made = neighbour(f"{name} neighbour", wreck["kit"], x, Z, wreck)
        if made:
            children.append(made[0])
            notes.append(f"{name} leans on a {made[1]}-storey tower")
        camera_list += views(name, x, Z, wreck)
    view_group = ET.SubElement(objects, "item", name="Views", enabled="true")
    view_group.append(rt.transform((0.0, 0.0, 0.0)))
    ET.SubElement(view_group, "components")
    view_children = ET.SubElement(view_group, "children")
    for name, eye, target in camera_list:
        eye = (eye[0], ats.BASE + eye[1], eye[2])
        target = (target[0], ats.BASE + target[1], target[2])
        view_children.append(rt.camera_item(f"{name} view", eye, target))
    explorer = next(item for item in objects if item.get("name") == "Landscape Explorer")
    explorer.find("transform/Transform.position").text = rt.vec((first[0] - 18.0, ats.BASE + 1.8, first[1] + 14.0))
    explorer.find(f"components/{{{NS}}}Camera/Camera.target").text = rt.vec((first[0] + 20.0, ats.BASE + 60.0, first[1]))
    ET.indent(root, "  ")
    SCENE.write_text('<?xml version="1.0"?>\n' + ET.tostring(root, encoding="unicode") + "\n",
                     encoding="utf-8", newline="\n")
    shots = ROOT / ".local" / "apocalypse" / "captures" / "wreck_shots.txt"
    shots.parent.mkdir(parents=True, exist_ok=True)
    shots.write_text("".join(
        f"{name.replace(' ', '_')} {eye[0]:.2f},{ats.BASE + eye[1]:.2f},{eye[2]:.2f} "
        f"{target[0]:.2f},{ats.BASE + target[1]:.2f},{target[2]:.2f}\n" for name, eye, target in camera_list),
        encoding="utf-8")
    print(f"{SCENE.relative_to(ROOT)}: {len(wrecks)} wrecks, {len(camera_list)} views; " + "; ".join(notes))
    print(f"shots: {shots.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
