"""A small scene to look at the setting's building interiors (.md/apocalypse_notes.md "Interiors in
the buildings"): Scenes/Apocalypse/interiors_test.scene.

The apocalypse test scene's terrain, sun and camera (tools/apocalypse_test_scene.py; run it first)
with a row of assembled buildings (BuildingAssembly, the Modular interior: every floor furnished
from its floor kits, the stair core, doors as objects, clear glass): one of each modelled kit,
and the brick tenement damaged and partly collapsed, then four breached buildings (BREACHED:
BuildingAssembly.breaches and disarray; a way in at the ground with a fallen slab up to the
first floor, stepped holes above). Views per building ("<name> street", "<name> hall",
"<name> floor 2", "<name> window"; a breached one's "<name> breach", "<name> way in",
"<name> slab head", "<name> high"), for captures:
  sh .local/apocalypse/scripts/shot.sh <tag> "Tenement hall"   (with SCENE=<this scene>)

Usage: python tools/apocalypse_interior_scene.py
"""

import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_test_scene as ats   # noqa: E402
import road_test_scene as rt   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ats.SCENE
SCENE = SOURCE.parent / "interiors_test.scene"
NS = rt.NS
KITS = "Assets/Apocalypse/Kits/{}/kit.json"
FLOOR_KITS = "Assets/Apocalypse/Interiors/FloorKits/{}/floorkit.json"
Z = 40.0          # the row's fronts (facing +z, the street in front)

# name, kit, width, depth, floors, seed, ruin, ground floor kit, floor kit ("": the kit's)
BUILDINGS = [
    ("Tenement", "BrickTenement", 9.5, 22.0, 5, 21, 0, "", ""),
    ("Tenement damaged", "BrickTenement", 9.5, 22.0, 5, 22, 1, "Diner", ""),
    ("Tenement wrecked", "BrickTenement", 9.5, 22.0, 4, 23, 2, "Hardware", ""),
    ("Brownstone", "Brownstone", 6.3, 15.0, 4, 24, 0, "", ""),
    ("Cast iron", "CastIronLoft", 15.0, 30.0, 6, 25, 0, "", ""),
    ("Glass residential", "GlassResidential", 22.0, 20.0, 8, 26, 0, "", ""),
    ("Glass modernist", "GlassTowerModernist", 24.0, 24.0, 10, 27, 0, "", ""),
    ("Glass contemporary", "GlassTowerContemporary", 24.0, 24.0, 10, 28, 0, "", "Clinic"),
]
# Breached buildings: name, kit, width, depth, floors, seed, ruin, disarray,
# breaches (face, column, floor, bays wide, storeys high, depth m)
BREACHED = [
    ("Tenement breached", "BrickTenement", 15.2, 22.0, 6, 7, 1, 0.7, [(0, 0, 0, 3, 2, 8.0), (0, 4, 2, 3, 4, 7.0)]),
    ("Loft breached", "CastIronLoft", 19.0, 30.0, 6, 25, 0, 0.8, [(0, 1, 1, 3, 4, 10.0)]),
    ("Concrete breached", "ConcreteFrameMidrise", 24.0, 24.0, 8, 31, 1, 0.6,
     [(0, 3, 3, 3, 5, 10.0), (0, 0, 0, 2, 3, 12.0)]),
    ("Tower breached", "GlassTowerModernist", 24.0, 24.0, 12, 27, 0, 0.6, [(0, 1, 0, 2, 2, 9.0), (0, 2, 4, 2, 6, 8.0)]),
]
GAP = 12.0


def kit_grid(kit):
    import json
    data = json.loads((ats.ASSETS / KITS.format(kit).removeprefix("Assets/")).read_text(encoding="utf-8"))
    return data["ground"], data["floor"]


def building_item(name, kit, width, depth, floors, seed, ruin, ground_kit, floor_kit, x, disarray=0.0, breaches=()):
    item = ET.Element("item", name=name, enabled="true")
    item.append(rt.transform((x, ats.BASE, Z)))
    comps = ET.SubElement(item, "components")
    attributes = {"BuildingAssembly.kit": KITS.format(kit), "BuildingAssembly.width": f"{width:g}",
                  "BuildingAssembly.depth": f"{depth:g}", "BuildingAssembly.floors": str(floors),
                  "BuildingAssembly.seed": str(seed), "BuildingAssembly.ruin": str(ruin),
                  "BuildingAssembly.interior": "3"}
    if ground_kit:
        attributes["BuildingAssembly.groundFloorKit"] = FLOOR_KITS.format(ground_kit)
    if floor_kit:
        attributes["BuildingAssembly.floorKit"] = FLOOR_KITS.format(floor_kit)
    component = ET.SubElement(comps, f"{{{NS}}}BuildingAssembly", attributes)
    if disarray:
        component.set("BuildingAssembly.disarray", f"{disarray:g}")
    if breaches:
        listed = ET.SubElement(component, "BuildingAssembly.breaches")
        for face, column, floor, columns, storeys, cut in breaches:
            ET.SubElement(listed, "item", face=str(face), column=str(column), floor=str(floor), columns=str(columns),
                          floors=str(storeys), depth=f"{cut:g}")
    ET.SubElement(item, "children")
    return item


def breach_views(name, kit, width, depth, x):
    """The broken front from the street, the way in, the head of the slab on the first floor
    and the holes from across the street, above."""
    ground, floor = kit_grid(kit)
    middle = x + width / 2
    return [
        (f"{name} breach", (middle - 7.0, 1.7, Z + 20.0), (middle, 8.0, Z)),
        (f"{name} way in", (x + 6.5, 1.7, Z + 7.0), (x + 1.5, 2.2, Z - 5.0)),
        (f"{name} slab head", (x + 2.2, ground + 1.7, Z - 11.5), (x + 2.0, 0.5, Z - 1.0)),
        (f"{name} high", (middle + 10.0, ground + floor * 3 + 4.0, Z + 16.0), (middle, ground + floor * 3, Z - 3.0)),
    ]


def views(name, kit, width, depth, x):
    """Street, entrance hall, second floor corridor and a look in through a second floor window."""
    ground, floor = kit_grid(kit)
    middle = x + width / 2
    level2 = ground + floor
    corridor = Z - depth / 2 + 2.8 + 0.8          # in front of the stair core (near the middle)
    return [
        (f"{name} street", (middle - 4.0, 1.7, Z + 14.0), (middle, 5.0, Z)),
        (f"{name} hall", (middle, 1.65, Z - 1.2), (middle, 1.4, Z - depth / 2)),
        (f"{name} floor 2", (x + 1.0, level2 + 1.6, corridor), (x + width - 1.0, level2 + 1.2, corridor)),
        (f"{name} window", (middle + 0.6, level2 + 1.5, Z + 3.0), (middle, level2 + 1.0, Z - 5.0)),
        (f"{name} room", (x + 0.9, level2 + 1.7, Z - 0.9), (x + width * 0.7, level2 + 0.6, Z - depth * 0.3)),
    ]


def main():
    rt.ground = ats.ground
    ET.register_namespace("components", NS)
    tree = ET.parse(SOURCE)
    root = tree.getroot()
    objects = root.find("objects")
    keep = {"Landscape Explorer", "Performance overlay", "Late afternoon sun", ats.TERRAIN}
    for item in list(objects):
        if item.get("name") not in keep:
            objects.remove(item)
    group = ET.SubElement(objects, "item", name="Interior buildings", enabled="true")
    group.append(rt.transform((0.0, 0.0, 0.0)))
    ET.SubElement(group, "components")
    children = ET.SubElement(group, "children")
    camera_list = []
    x = 0.0
    for name, kit, width, depth, floors, seed, ruin, ground_kit, floor_kit in BUILDINGS:
        children.append(building_item(name, kit, width, depth, floors, seed, ruin, ground_kit, floor_kit, x))
        camera_list += views(name, kit, width, depth, x)
        x += width + GAP
    for name, kit, width, depth, floors, seed, ruin, disarray, breaches in BREACHED:
        children.append(building_item(name, kit, width, depth, floors, seed, ruin, "", "", x, disarray, breaches))
        camera_list += breach_views(name, kit, width, depth, x)
        x += width + GAP
    camera_list.append(("Row", (x / 2, 25.0, Z + 70.0), (x / 2, 8.0, Z)))
    view_group = ET.SubElement(objects, "item", name="Views", enabled="true")
    view_group.append(rt.transform((0.0, 0.0, 0.0)))
    ET.SubElement(view_group, "components")
    view_children = ET.SubElement(view_group, "children")
    for name, eye, target in camera_list:
        view_children.append(rt.camera_item(f"{name} view", eye, target))
    explorer = next(item for item in objects if item.get("name") == "Landscape Explorer")
    explorer.find("transform/Transform.position").text = rt.vec((10.0, ats.BASE + 1.8, Z + 14.0))
    explorer.find(f"components/{{{NS}}}Camera/Camera.target").text = rt.vec((10.0, ats.BASE + 3.0, Z))
    ET.indent(root, "  ")
    SCENE.write_text('<?xml version="1.0"?>\n' + ET.tostring(root, encoding="unicode") + "\n",
                     encoding="utf-8", newline="\n")
    print(f"{SCENE.relative_to(ROOT)}: {len(BUILDINGS) + len(BREACHED)} buildings, {len(camera_list)} views")


if __name__ == "__main__":
    main()
