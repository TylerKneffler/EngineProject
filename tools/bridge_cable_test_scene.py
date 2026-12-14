"""A small scene for suspension bridge cables (.md/bridges_plan.md phase 5, BridgeCable):
Scenes/Apocalypse/bridge_cable_test.scene.

Brooklyn Bridge's layout at its real size (HAER NY-18; .md/bridges_plan.md "Brooklyn Bridge
dimensions"): four main cables over the main span and both side spans, each span and cable an
ordinary object with a BridgeCable (vertical suspenders, diagonal stays fanning from the towers,
maintenance handropes). The towers, deck and anchorages are grey placeholder boxes: the towers
are to be modelled in Blender to references, the deck is RoadDecks' in the city.

Frame: the bridge runs along +z, the Brooklyn tower at z = 0, the Manhattan tower at MAIN; water
at y = 0.

Usage: python tools/bridge_cable_test_scene.py
Capture: GameBackendCapture --backend vulkan --scene <scene> --shots .local/bridges/cable_shots.txt
(the script writes that shots file too).
"""

import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCENE = ROOT / "Engine/Core/Assets/Scenes/Apocalypse/bridge_cable_test.scene"
SHOTS = ROOT / ".local/bridges/cable_shots.txt"
NS = "urn:engine-components"
CONCRETE = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material"

FT = 0.3048
MAIN = 1595.5 * FT          # main span
SIDE = 930.0 * FT           # land spans
SADDLE = 268.0 * FT         # cable saddles, under the towers' 276.5 ft tops (approx.)
TOWER = 276.5 * FT
TOWER_ACROSS, TOWER_ALONG = 140.0 * FT, 59.0 * FT
DECK = 119.0 * FT           # deck top at the towers, 110 ft clearance + structure (approx.)
ANCHOR_SADDLE = 125.0 * FT  # where the cables enter the anchorages (approx.)
CABLES = (-11.6, -3.4, 3.4, 11.6)   # across: two outside the roadways, two in the median (approx.)
STAYS, STAY_REACH = 24, 120.0


def vec(values):
    return " ".join(f"{v:g}" for v in values)


def item(parent, name, position=(0, 0, 0), rotation=(0, 0, 0), scale=(1, 1, 1)):
    node = ET.SubElement(parent, "item", {"name": name, "enabled": "true"})
    transform = ET.SubElement(node, "transform")
    for key, value in (("position", position), ("rotation", rotation), ("scale", scale)):
        ET.SubElement(transform, f"Transform.{key}", {"_arrayEncoding": "spaceSeparatedNumbers"}).text = vec(value)
    comps = ET.SubElement(node, "components")
    ET.SubElement(node, "children")
    return comps


def box(objects, name, centre, size):
    comps = item(objects, name, centre, scale=size)
    ET.SubElement(comps, f"{{{NS}}}Mesh", {"Mesh.file": "Assets/Mesh/diagnostic_cube.obj"})
    ET.SubElement(comps, f"{{{NS}}}Material", {"Material.materialAsset": CONCRETE})


def cable(objects, name, origin, span, rise, sag, deck_below, start_stays, end_stays):
    comps = item(objects, name, origin)
    values = {"span": span, "rise": rise, "sag": sag, "diameter": 15.75 * 0.0254, "deckHeight": deck_below,
              "deckRise": 0, "suspenderSpacing": 7.5 * FT, "suspenderDiameter": 0.06, "suspenderClearance": 0.5,
              "startStays": start_stays, "endStays": end_stays, "stayReach": STAY_REACH, "stayOffset": TOWER_ALONG / 2, "stayDiameter": 0.05,
              "handropes": "true", "handropeHeight": 1.0, "handropeSpread": 0.45, "handropeDiameter": 0.03,
              "stanchionSpacing": 9.0, "step": 2.0, "sides": 12, "colliders": "true"}
    attrs = {f"BridgeCable.{k}": (v if isinstance(v, str) else f"{v:g}") for k, v in values.items()}
    attrs["BridgeCable.cableMaterial"] = attrs["BridgeCable.riggingMaterial"] = \
        "Engine/Core/Assets/Roads/Materials/cable_paint.material"
    ET.SubElement(comps, f"{{{NS}}}BridgeCable", attrs)


def main():
    ET.register_namespace("components", NS)
    scene = ET.Element("Scene", {"version": "1"})
    ET.SubElement(scene, "settings", {"skyboxEnabled": "true", "toneMapping": "1", "showGrid": "false"})
    objects = ET.SubElement(scene, "objects")
    comps = item(objects, "Camera", (60, 60, -120))
    cam = ET.SubElement(comps, f"{{{NS}}}Camera", {"Camera.active": "true", "Camera.useTransformRotation": "false",
                                                   "Camera.fov": "60", "Camera.near": "0.1", "Camera.far": "6000"})
    ET.SubElement(cam, "Camera.target", {"_arrayEncoding": "spaceSeparatedNumbers"}).text = vec((0, 60, MAIN / 2))
    comps = item(objects, "Sun", (1, 1, -1), (0.75, 0.6, 0))
    ET.SubElement(comps, f"{{{NS}}}Light", {"Light.lightType": "1", "Light.intensity": "2.2",
                                            "Light.castsShadows": "true"})

    length = MAIN + 2 * SIDE
    box(objects, "Water (placeholder)", (0, -0.5, MAIN / 2), (900, 1, length + 600))
    deck_y = DECK - 0.6
    box(objects, "Deck (placeholder)", (0, deck_y, MAIN / 2), (85 * FT, 1.2, length + 80))
    for name, z in (("Brooklyn tower (placeholder)", 0.0), ("Manhattan tower (placeholder)", MAIN)):
        box(objects, name, (0, TOWER / 2, z), (TOWER_ACROSS, TOWER, TOWER_ALONG))
    for name, z in (("Brooklyn anchorage (placeholder)", -SIDE - 20), ("Manhattan anchorage (placeholder)", MAIN + SIDE + 20)):
        box(objects, name, (0, ANCHOR_SADDLE / 2, z), (TOWER_ACROSS * 0.9, ANCHOR_SADDLE, 129 * FT))

    for i, x in enumerate(CABLES):
        cable(objects, f"Main span cable {i + 1}", (x, SADDLE, 0), MAIN, 0.0, SADDLE - DECK - 3.0,
              SADDLE - DECK, STAYS, STAYS)
        cable(objects, f"Brooklyn side span cable {i + 1}", (x, ANCHOR_SADDLE, -SIDE), SIDE,
              SADDLE - ANCHOR_SADDLE, 9.0, ANCHOR_SADDLE - DECK, 0, STAYS)
        cable(objects, f"Manhattan side span cable {i + 1}", (x, SADDLE, MAIN), SIDE,
              ANCHOR_SADDLE - SADDLE, 9.0, SADDLE - DECK, STAYS, 0)

    SCENE.parent.mkdir(parents=True, exist_ok=True)
    ET.indent(scene)
    ET.ElementTree(scene).write(SCENE, encoding="utf-8", xml_declaration=True)
    SHOTS.parent.mkdir(parents=True, exist_ok=True)
    x0 = CABLES[3]
    sag = SADDLE - DECK - 3.0

    def on_cable(z):   # the main span cable's top at z, as BridgeCable builds it
        t = z / MAIN
        return SADDLE - 4 * sag * t * (1 - t) + 0.2

    shots = [
        ("overview", (260, 70, -260), (0, 50, MAIN / 2)),
        ("tower", (40, DECK + 4, 60), (0, SADDLE - 10, 0)),
        ("deck", (6, DECK + 1.7, MAIN / 2 - 60), (6, DECK + 8, MAIN / 2 + 40)),
        ("cable walk", (x0, on_cable(30) + 1.7, 30), (x0, on_cable(110) + 1.0, 110)),
    ]
    SHOTS.write_text("".join(f"{n.replace(' ', '_')} {vec(e).replace(' ', ',')} {vec(t).replace(' ', ',')}\n"
                             for n, e, t in shots))
    print(f"wrote {SCENE.relative_to(ROOT)} and {SHOTS.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
