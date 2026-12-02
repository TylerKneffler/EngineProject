"""The road kit (.md/todo.md "Road system"): street furniture placed along roads
by the engine's RoadKit component (Engine/Core/Components/Terrain/RoadKit.h).

Writes
  Engine/Core/Assets/Roads/Kit/Props/<item>.mesh   blockout street furniture (vertex colours)
  Engine/Core/Assets/Roads/Kit/road_kit.json       the kit: items, their default placement, junction rules

Item frame: origin at the foot (on the sidewalk), +z toward the road (across
it, to the curb), +x along the road's direction on the right-hand side (a
left-side item is turned half round, so +z still faces the road), y up.

Placement (road_kit.json "items"): `anchor` "curb" measures `offset` from the
curb's face onto the sidewalk, "building" from the sidewalk's outer edge back
toward the curb; `yaw` turns the item about its foot (degrees). Junction rules
("junctions") place items where the road meets a junction: `at` "approach"
(before the junction, on the right-hand side of traffic coming in) or
"corner" (both sides, at the corner), `back` metres from the junction's
crosswalk.

Usage: python tools/road_kit.py
"""

import json
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import building_kit as bk   # noqa: E402
import woodland_assets as wa   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
KIT = ASSETS / "Roads" / "Kit"
MATERIAL = "Engine/Core/Assets/Buildings/Materials/kit_vertex.material"

POLE_GREY = (0.32, 0.34, 0.35)
SIGNAL_YELLOW = (0.62, 0.52, 0.12)
SIGNAL_BLACK = (0.05, 0.05, 0.05)
LAMP = (0.95, 0.90, 0.75)
RED = (0.62, 0.05, 0.05)
WHITE = (0.88, 0.88, 0.86)
STREET_GREEN = (0.05, 0.32, 0.16)
HYDRANT_RED = (0.55, 0.12, 0.08)
BASKET_GREEN = (0.10, 0.22, 0.14)


def pole(mb, height, radius=0.08, colour=POLE_GREY):
    bk.prism(mb, 0.0, 0.0, radius, 0.0, height, 8, colour)


def street_light():
    """NYC cobra head: a 9 m pole and a mast arm reaching out over the road."""
    mb = wa.MeshBuilder()
    bk.prism(mb, 0.0, 0.0, 0.16, 0.0, 1.2, 8, POLE_GREY)   # base
    pole(mb, 8.6, 0.09)
    bk.beam(mb, (0.0, 8.4, 0.0), (0.0, 9.0, 2.2), 0.08, 0.08, POLE_GREY)   # arm up and out toward the road
    bk.box(mb, -0.18, 0.18, 8.85, 9.05, 2.0, 2.8, POLE_GREY)              # head
    bk.box(mb, -0.14, 0.14, 8.8, 8.85, 2.05, 2.75, LAMP, skip={"+y"})     # lens, facing down
    return mb


def traffic_signal():
    """A signal pole with a mast arm over the near lanes and a three-lamp head
    facing traffic coming toward the junction (-x)."""
    mb = wa.MeshBuilder()
    pole(mb, 6.2, 0.12)
    bk.beam(mb, (0.0, 5.9, 0.0), (0.0, 5.9, 4.5), 0.1, 0.1, POLE_GREY)
    for z in (2.4, 4.3):
        bk.box(mb, -0.18, 0.18, 4.9, 5.85, z - 0.18, z + 0.18, SIGNAL_YELLOW)
        for k, colour in enumerate(((0.8, 0.1, 0.05), (0.85, 0.6, 0.1), (0.1, 0.7, 0.3))):
            y = 5.62 - k * 0.3
            bk.box(mb, -0.2, -0.18, y - 0.1, y + 0.1, z - 0.1, z + 0.1, colour)
    # A pedestrian signal on the pole.
    bk.box(mb, -0.3, -0.12, 2.6, 2.95, -0.15, 0.15, SIGNAL_BLACK)
    return mb


def stop_sign():
    """A 2.4 m post and a red octagon facing traffic (-x)."""
    mb = wa.MeshBuilder()
    pole(mb, 2.4, 0.03)
    for k in range(8):   # octagon of thin wedges
        a0, a1 = (k + 0.5) * math.pi / 4, (k + 1.5) * math.pi / 4
        p0, p1 = (0.0, 2.15 + 0.38 * math.sin(a0), 0.38 * math.cos(a0)), (0.0, 2.15 + 0.38 * math.sin(a1),
                                                                          0.38 * math.cos(a1))
        centre = (0.0, 2.15, 0.0)
        for x, sign in ((-0.04, -1.0), (-0.02, 1.0)):
            ids = [mb.vertex((x, p[1], p[2]), (sign, 0.0, 0.0), (0, 0), RED) for p in (centre, p0, p1)]
            if sign < 0:
                mb.tri(ids[0], ids[1], ids[2])
            else:
                mb.tri(ids[0], ids[2], ids[1])
    bk.box(mb, -0.045, -0.04, 2.08, 2.22, -0.2, 0.2, WHITE)   # the word's band
    return mb


def street_name_sign():
    """A post with two green name blades, along and across the road."""
    mb = wa.MeshBuilder()
    pole(mb, 3.2, 0.04)
    bk.box(mb, -0.6, 0.6, 2.85, 3.05, -0.02, 0.02, STREET_GREEN)
    bk.box(mb, -0.02, 0.02, 3.08, 3.28, -0.6, 0.6, STREET_GREEN)
    return mb


def hydrant():
    mb = wa.MeshBuilder()
    bk.prism(mb, 0.0, 0.0, 0.13, 0.0, 0.62, 10, HYDRANT_RED)
    bk.prism(mb, 0.0, 0.0, 0.1, 0.62, 0.78, 10, HYDRANT_RED)
    bk.box(mb, -0.2, 0.2, 0.38, 0.48, -0.05, 0.05, HYDRANT_RED)   # side nozzles
    bk.box(mb, -0.05, 0.05, 0.36, 0.5, 0.0, 0.2, HYDRANT_RED)     # front nozzle, toward the road
    return mb


def litter_basket():
    mb = wa.MeshBuilder()
    bk.prism(mb, 0.0, 0.0, 0.3, 0.0, 0.85, 12, BASKET_GREEN)
    return mb


def bus_stop_sign():
    mb = wa.MeshBuilder()
    pole(mb, 3.0, 0.04)
    bk.box(mb, -0.02, 0.02, 2.2, 2.95, -0.25, 0.25, (0.08, 0.2, 0.5))
    return mb


PROPS = {"street_light": street_light, "traffic_signal": traffic_signal, "stop_sign": stop_sign,
         "street_name_sign": street_name_sign, "hydrant": hydrant, "litter_basket": litter_basket,
         "bus_stop_sign": bus_stop_sign}

# name -> mesh, anchor, offset (m), yaw (degrees), spacing for rows (m), view distance (m: not
# drawn past it; a city's worth of street furniture is tens of thousands of placements)
ITEMS = {
    "Street light": ("street_light", "curb", 0.6, 0.0, 30.0, 600.0),
    "Traffic signal": ("traffic_signal", "curb", 0.7, 0.0, 0.0, 400.0),
    "Stop sign": ("stop_sign", "curb", 0.5, 0.0, 0.0, 250.0),
    "Street name sign": ("street_name_sign", "curb", 0.6, 0.0, 0.0, 250.0),
    "Hydrant": ("hydrant", "curb", 0.5, 0.0, 0.0, 150.0),
    "Litter basket": ("litter_basket", "curb", 0.7, 0.0, 0.0, 150.0),
    "Bus stop sign": ("bus_stop_sign", "curb", 0.5, 0.0, 0.0, 250.0),
}

# Junction rule sets: what a road places where it meets a junction.
JUNCTIONS = {
    "Signalized": [{"item": "Traffic signal", "at": "approach", "back": 1.0},
                   {"item": "Street name sign", "at": "corner", "back": 0.5}],
    "Stop": [{"item": "Stop sign", "at": "approach", "back": 1.5},
             {"item": "Street name sign", "at": "corner", "back": 0.5}],
    "Names only": [{"item": "Street name sign", "at": "corner", "back": 0.5}],
}


def write():
    props = {}
    for name, make in PROPS.items():
        path = KIT / "Props" / f"{name}.mesh"
        make().write_native(path)
        props[name] = "Assets/" + path.resolve().relative_to(ASSETS.resolve()).as_posix()
    kit = {
        "name": "NYC street furniture (blockout)",
        "material": MATERIAL,
        "items": {name: {"mesh": props[mesh], "anchor": anchor, "offset": offset, "yaw": yaw, "spacing": spacing,
                         "viewDistance": view}
                  for name, (mesh, anchor, offset, yaw, spacing, view) in ITEMS.items()},
        "junctions": JUNCTIONS,
    }
    (KIT / "road_kit.json").write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
    return kit


if __name__ == "__main__":
    kit = write()
    print(f"{len(kit['items'])} items, {len(kit['junctions'])} junction rule sets: {KIT.relative_to(ROOT)}")
