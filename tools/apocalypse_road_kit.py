"""The setting's road kit (.md/apocalypse_notes.md, phase 2): what stands along the abandoned
city's roads, laid out by the engine's RoadKit component (Engine/Core/Components/Terrain/
Roads/RoadKit.h).

Writes Engine/Core/Assets/Apocalypse/Roads/road_kit.json:
  - the base city's street furniture (Assets/Roads/Kit/road_kit.json: lights, signals,
    signs, hydrants), as it is;
  - every vehicle of Assets/Apocalypse/Vehicles/Prefabs (tools/apocalypse_vehicle_models.py) twice: "<name>" parked (anchor
    "parking": in the parking lane, along the curb) and "<name> lane" (anchor "centre":
    a row's offset from the centre line puts it in a travel lane);
  - street props of Assets/Apocalypse/Props/Prefabs on the sidewalk (anchor "curb");
  - groups a row draws from by weight: "Parked cars", "Abandoned traffic", "Jammed
    traffic" (avenues), "Sidewalk rubbish", "Wrecks";
  - the base kit's junction rule sets.
An item made from a prefab carries the prefab's parts: each part's material and the mesh
of every detail level, and the prefab's level distances; a prefab with an Impostor
component (vehicles, street lights, traffic signals) adds "impostor" (the prefab and the
distance its baked impostor takes over from, IMPOSTOR_FROM).

rows(lanes, sidewalks) gives a road's rows for the setting from its lane spec: used by
tools/build_apocalypse_city.py for the city's roads and tools/apocalypse_test_scene.py.
The amounts are the ROWS table; every value is a RoadKit row property in the inspector.
Dense traffic (.md/todo.md, 2026-12-07) goes through these rows, not merged meshes: kit
vehicles are instanced per type, so draws follow the ~20 vehicle types, not the car count.

Usage: python tools/apocalypse_road_kit.py
"""

import json
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
BASE_KIT = ASSETS / "Roads" / "Kit" / "road_kit.json"
KIT = ASSETS / "Apocalypse" / "Roads" / "road_kit.json"
KIT_ASSET = "Assets/Apocalypse/Roads/road_kit.json"
VEHICLES = ASSETS / "Apocalypse" / "Vehicles" / "Prefabs"
PROPS = ASSETS / "Apocalypse" / "Props" / "Prefabs"
NS = "{urn:engine-components}"
VEHICLE_VIEW = 1000.0           # metres a vehicle is drawn to (its impostor past IMPOSTOR_FROM)
# Metres from which an item whose prefab carries a baked Impostor draws it in place of its
# meshes (RoadKitDefinition::Item impostor): at least IMPOSTOR_FROM and IMPOSTOR_AFTER_LOD1
# times the prefab's LOD 1 distance (a bus keeps its LOD 1 longer than a hatchback). A car
# is some 20 px wide there at 1080p; the impostor views are 128 px.
IMPOSTOR_FROM = 220.0
IMPOSTOR_AFTER_LOD1 = 1.25
# Street furniture with an impostor (tools/apocalypse_street_models.py IMPOSTORS): view
# distance with it.
IMPOSTOR_VIEW = {"Street light": 1200.0, "Traffic signal": 1000.0}
# Props with an impostor (sidewalk rubbish, hydrant, litter basket, signs, barriers;
# apocalypse_props.py / apocalypse_street_models.py IMPOSTORS, 64 px views): it takes over
# from PROP_IMPOSTOR_FROM (or IMPOSTOR_AFTER_LOD1 times LOD 1) and they are drawn
# PROP_IMPOSTOR_VIEW_SCALE times as far as without (a trash bag some 10 px tall there).
PROP_IMPOSTOR_FROM = 50.0
PROP_IMPOSTOR_VIEW_SCALE = 2.0
# Sun shadows (as the object layers': "Street furniture" 40 m, "Street structures" 120 m):
# street furniture casts to SHADOW_DISTANCE, vehicles to VEHICLE_SHADOW, both with their
# LOD 1 at every distance. Beyond, their shadows are a few texels of the outer cascades.
SHADOW_DISTANCE = 40.0
VEHICLE_SHADOW = 120.0
SHADOW_LOD = 1
# Metres: the square the roads' placements of one part are merged over (RoadKitDefinition::
# mergeCell). This kit has some 180 parts (vehicles by paint and level); at the base kit's
# 512 m the city's blocks cost 10 ms of draw recording a frame (Times Square, 2026-12-03).
MERGE_CELL = 2048.0
# Metres (RoadKitDefinition::nearCell / nearMargin, .md/city_notes.md "Hierarchical far city
# (C5)"): items are merged per square of this size by position, and only squares within their
# view distance + margin of the camera are drawn or tested (with mergeCell alone a 2 km block
# sent all its items to the GPU cull, most of them past their view distance). 0: off.
NEAR_CELL = 256.0
NEAR_MARGIN = 32.0

STREET = ASSETS / "Apocalypse" / "Street" / "Prefabs"
# Base kit item -> (prefab folder, prefab, yaw) of the model that replaces its blockout mesh.
FURNITURE = {
    "Street light": (STREET, "StreetLight_Cobra", 0.0),
    "Traffic signal": (STREET, "TrafficSignal_MastArm", 0.0),
    "Stop sign": (STREET, "Sign_Stop", -90.0),
    "Street name sign": (STREET, "Sign_StreetName", 0.0),
    "Hydrant": (PROPS, "Hydrant_Aged", 0.0),
    "Litter basket": (STREET, "LitterBasket_Slatted", 0.0),
    "Bus stop sign": (STREET, "Sign_Parking_A", -90.0),
}
# Sidewalk props: prefab -> (offset from the curb, view distance).
SIDEWALK = {
    "TrashBag": (1.0, 90), "CardboardBox": (1.2, 70), "TrashCan_Rusted": (0.6, 120), "Tyre_Old": (0.9, 80),
    "Can_Rusted": (0.8, 40), "Crate_Wood": (1.4, 100), "Barrel_Rusted": (0.8, 120), "Barrel_Dented": (0.8, 120),
    "Sofa_Dumped": (1.6, 140), "Television_Old": (1.3, 80), "PlasticChair": (1.2, 90), "CementBag": (1.0, 70),
    "Wheelchair": (1.3, 110), "BedFrame_Old": (1.7, 140), "Jerrycan": (0.9, 60), "WheelRim_Rusted": (0.7, 60),
}
# Groups: name -> (spacing, {item: weight}).
GROUPS = {
    # About twenty vehicle types between the groups: every type is two parts at three
    # levels, each a draw batch across the city (40 types cost 12 ms of draw recording a
    # frame, 2026-12-04). The other vehicles stay kit items, to place by hand.
    "Parked cars": (6.5, {
        "Sedan_CrownVic": 4, "Sedan_Pack_A": 4, "Hatch_Pack_A": 4, "Hatch_95": 3, "SUV_Pack": 4, "SUV_Dusty": 3,
        "Wagon_84": 3, "Minivan_Pack": 3, "Sedan_Rusty": 3, "Van_92": 2, "Pickup_Pack": 2, "Taxi_CrownVic": 2,
        "Truck_Box_95": 0.7, "Police_Car": 0.4, "Wreck_Sedan_Red": 1.5, "Wreck_Rusted_Sedan": 1.5,
        "Wreck_Burnt_A": 1, "Wreck_Burnt_B": 1, "Wreck_Burnt_SUV": 0.8}),
    "Abandoned traffic": (9.0, {
        "Taxi_CrownVic lane": 9, "Sedan_CrownVic lane": 3, "Sedan_Pack_A lane": 3, "Hatch_Pack_A lane": 3,
        "Hatch_95 lane": 2, "SUV_Pack lane": 3, "SUV_Dusty lane": 2, "Wagon_84 lane": 2, "Minivan_Pack lane": 2,
        "Van_92 lane": 2, "Sedan_Rusty lane": 2, "Pickup_Pack lane": 1.5, "Truck_Box_95 lane": 1.2,
        "Bus_Transit lane": 1, "Police_Car lane": 0.7, "Wreck_Burnt_A lane": 1.5, "Wreck_Burnt_B lane": 1.5,
        "Wreck_Burnt_SUV lane": 1, "Wreck_Rusted_Sedan lane": 0.7}),
    # Avenues (AVENUE_LANES travel lanes or more): bumper to bumper, the same types as the
    # abandoned traffic but no bus or box truck (longer than a slot). The longest member is
    # 5.4 m (Police_Car; tools/apocalypse_vehicle_models.py lengths): 6.5 m slots less
    # twice the 0.25 m jitter leave at least 0.6 m between bumpers.
    "Jammed traffic": (6.5, {
        "Taxi_CrownVic lane": 9, "Sedan_CrownVic lane": 3, "Sedan_Pack_A lane": 3, "Hatch_Pack_A lane": 3,
        "Hatch_95 lane": 2, "SUV_Pack lane": 3, "SUV_Dusty lane": 2, "Wagon_84 lane": 2, "Minivan_Pack lane": 2,
        "Van_92 lane": 2, "Sedan_Rusty lane": 2, "Pickup_Pack lane": 1.5, "Police_Car lane": 0.5,
        "Wreck_Burnt_A lane": 1, "Wreck_Burnt_B lane": 1, "Wreck_Burnt_SUV lane": 0.7, "Wreck_Rusted_Sedan lane": 0.7}),
    "Wrecks": (14.0, {
        "Wreck_Burnt_A lane": 4, "Wreck_Burnt_B lane": 4, "Wreck_Burnt_SUV lane": 3, "Wreck_Sedan_Red lane": 3,
        "Wreck_Rusted_Sedan lane": 2.5, "Truck_Box_95 lane": 1, "Bus_Transit lane": 0.5, "Police_Car lane": 0.4}),
    "Sidewalk rubbish": (9.0, {
        "TrashBag": 8, "CardboardBox": 5, "TrashCan_Rusted": 3, "Tyre_Old": 2, "Can_Rusted": 3, "Crate_Wood": 1,
        "Barrel_Rusted": 1, "Barrel_Dented": 1, "Sofa_Dumped": 1, "Television_Old": 1, "PlasticChair": 1,
        "CementBag": 1, "Wheelchair": 0.3, "BedFrame_Old": 0.3, "Jerrycan": 0.5, "WheelRim_Rusted": 1}),
}
# A road's rows in the setting: group -> chance (share of slots filled), jitter along (m),
# jitter across (m), yaw jitter (degrees). "lane" rows are one per travel lane.
# Dense traffic (2026-12-07): parked 0.35 -> 0.8, abandoned 0.10 -> 0.5, jammed on avenues.
ROWS = {
    "Parked cars": (0.8, 1.0, 0.15, 4.0),
    "Abandoned traffic": (0.5, 3.0, 0.5, 22.0),
    "Jammed traffic": (0.95, 0.25, 0.35, 8.0),     # avenues: every travel lane
    "Sidewalk rubbish": (0.30, 3.5, 0.8, 180.0),
    "Wrecks": (0.12, 5.0, 0.8, 40.0),          # roads without sidewalks (highways), per lane
}
# Travel lanes from which a road with sidewalks is an avenue (its lanes get "Jammed traffic").
AVENUE_LANES = 4


def prefab_item(path, anchor, offset, yaw, view, impostor_from=IMPOSTOR_FROM):
    """A kit item from a prefab: its parts' materials and detail levels."""
    parts, distances = [], [40.0, 120.0]
    for element in ET.parse(path).getroot().iter():
        mesh = element.find(f"components/{NS}Mesh")
        material = element.find(f"components/{NS}Material")
        if mesh is None or material is None:
            continue
        levels = [mesh.get("Mesh.file")] + [item.text for item in mesh.findall("Mesh.lodMeshes/item") if item.text]
        parts.append({"material": material.get("Material.materialAsset"), "levels": levels})
        distances = [float(mesh.get("Mesh.gpuLod1Distance", 40)), float(mesh.get("Mesh.gpuLod2Distance", 120))]
    item = {"parts": parts, "lodDistances": distances, "anchor": anchor, "offset": offset, "yaw": yaw,
            "spacing": 8.0, "viewDistance": view}
    # The prefab's Impostor (Impostor.h; baked by tools/bake_octahedral_impostors.py): the
    # engine draws it past the distance when it is baked, else keeps the meshes.
    root = ET.parse(path).getroot().find("object/components")
    if root is not None and root.find(f"{NS}Impostor") is not None:
        item["impostor"] = {"prefab": "Assets/" + Path(path).resolve().relative_to(ASSETS.resolve()).as_posix(),
                            "distance": round(max(impostor_from, IMPOSTOR_AFTER_LOD1 * distances[0]), 1)}
    return item


def prop_item(path, anchor, offset, yaw, view):
    """A prop's or street furniture's item: with an impostor from PROP_IMPOSTOR_FROM and drawn
    PROP_IMPOSTOR_VIEW_SCALE times as far (street lights and signals: IMPOSTOR_VIEW)."""
    item = prefab_item(path, anchor, offset, yaw, view, PROP_IMPOSTOR_FROM)
    if "impostor" in item:
        item["viewDistance"] = round(view * PROP_IMPOSTOR_VIEW_SCALE, 1)
    return item


def write():
    kit = json.loads(BASE_KIT.read_text(encoding="utf-8"))
    kit["name"] = "Abandoned city streets"
    kit["mergeCell"] = MERGE_CELL
    kit["nearCell"] = NEAR_CELL
    kit["nearMargin"] = NEAR_MARGIN
    kit["shadowDistance"] = SHADOW_DISTANCE
    kit["shadowLod"] = SHADOW_LOD
    items = kit["items"]
    for prefab in sorted(VEHICLES.glob("*.prefab")):
        # A vehicle's +z is its nose: turned a quarter, it stands along the road.
        yaw = 90.0
        items[prefab.stem] = prefab_item(prefab, "parking", 0.0, yaw, VEHICLE_VIEW) | {"shadowDistance": VEHICLE_SHADOW}
        items[f"{prefab.stem} lane"] = prefab_item(prefab, "centre", 1.7, yaw, VEHICLE_VIEW) | {
            "shadowDistance": VEHICLE_SHADOW}
    for name, (offset, view) in SIDEWALK.items():
        items[name] = prop_item(PROPS / f"{name}.prefab", "curb", offset, 0.0, float(view))
    # The base kit's blockout furniture, replaced by the found street models where there is
    # one (tools/apocalypse_street_models.py): the item keeps its name, anchor, offset and
    # spacing, so the roads' rows and junction rules stay as they are. yaw: the models face
    # +z (toward the road); signs and signal heads turn to meet traffic coming along +x.
    for name, (folder, prefab, yaw) in FURNITURE.items():
        path = folder / f"{prefab}.prefab"
        if name in items and path.exists():
            base = items[name]
            items[name] = prop_item(path, base["anchor"], base["offset"], yaw, base["viewDistance"]) | {
                "spacing": base["spacing"]}
            if "impostor" in items[name] and name in IMPOSTOR_VIEW:
                items[name]["viewDistance"] = IMPOSTOR_VIEW[name]
    for barrier in ("RoadBarrier_A", "RoadBarrier_B"):
        items[barrier] = prop_item(PROPS / f"{barrier}.prefab", "centre", 1.0, 90.0, 250.0)
    kit["groups"] = {}
    for name, (spacing, members) in GROUPS.items():
        # A member whose prefab is not there (not imported yet) is left out, with a note.
        missing = [member for member in members if member not in items]
        if missing:
            print(f"road kit: {name} without {', '.join(missing)} (no such prefab)")
        present = {member: weight for member, weight in members.items() if member in items}
        assert present, name
        kit["groups"][name] = {"spacing": spacing, "items": present}
    KIT.parent.mkdir(parents=True, exist_ok=True)
    KIT.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
    return kit


def travel_lanes(lanes):
    """(side, metres from the roadbed's centre, direction) of each travel lane of a lane spec
    ("W3 P2.4 T3.3< T3.3> P2.4 W3": letter, width, direction; direction +1 ">" along the
    path, -1 "<" against it, 0 none)."""
    bed = [(token[0], float(token[1:].rstrip("<>")), (token[-1] == ">") - (token[-1] == "<"))
           for token in lanes.replace("&lt;", "<").replace("&gt;", ">").split() if token[0] != "W"]
    half = sum(width for _, width, _ in bed) / 2
    out, x = [], -half
    for kind, width, direction in bed:
        if kind == "T":
            centre = x + width / 2
            out.append((1 if centre >= 0 else -1, abs(centre), direction))
        x += width
    return out


def rows(lanes, sidewalks=True):
    """The setting's rows for a road: attribute dicts of RoadKit.rows items."""
    def row(group, side, offset=-1.0, turn=0.0):
        chance, jitter, across, yaw = ROWS[group]
        out = {"item": group, "from": "0", "to": "-1", "side": str(side), "spacing": "0", "offset": f"{offset:g}",
               "chance": f"{chance:g}", "jitter": f"{jitter:g}", "across": f"{across:g}", "yawJitter": f"{yaw:g}"}
        if turn:
            out["yaw"] = f"{turn:g}"
        return out
    out = []
    if sidewalks:
        out += [row("Parked cars", 0), row("Sidewalk rubbish", 0)]
    travel = travel_lanes(lanes)
    traffic = "Wrecks" if not sidewalks else "Jammed traffic" if len(travel) >= AVENUE_LANES else "Abandoned traffic"
    for side, offset, direction in travel:
        # A row's cars face along the path on the right side, against it on the left: a lane
        # whose direction is the other way (one-way roads) turns them round (RoadKit row yaw).
        out.append(row(traffic, side, round(offset, 2), 180.0 if direction and direction != side else 0.0))
    return out


if __name__ == "__main__":
    kit = write()
    print(f"{len(kit['items'])} items, {len(kit['groups'])} groups: {KIT.relative_to(ROOT)}")
