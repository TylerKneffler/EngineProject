#!/usr/bin/env python3
"""Builds the building stand-in review scene (.md/building_impostor_plan.md, stage 1).

Writes Engine/Core/Assets/Scenes/Buildings/building_impostor_review.scene:

* Comparison groups along x: each test building four times side by side, each copy under its own
  cell object with a BuildingStandIn forcing what it draws while running: its parts, far level 0,
  far level 1, far level 2 (left to right). One viewpoint per group ("<Kit> view") frames the
  four; "<Kit> close view" stands 30 m from the parts copy and its level 0 neighbour.
* A city block (6 x 4 buildings, 20 m streets) south of the groups, drawn by distance (Auto), with
  viewpoints at street level, 400 m, 1.5 km and 4 km: switch the whole scene between parts and
  stand-ins with the BuildingReview keys (0 auto, 1 parts, 2-4 far level 0-2, T toggle) or, for
  captures, ENGINE_BUILDING_STANDIN=<-1..3>.

Lighting and scene settings come from the road test scene (Scenes/Roads/road_test.scene), so the
buildings look as they do in the city. The far meshes bake on first run into
.local/cache/far_buildings_review (a minute or so on the first start).

Captures (run from the repository root):

  build/RelWithDebInfo/GameBackendCapture.exe --backend vulkan \\
    --scene Engine/Core/Assets/Scenes/Buildings/building_impostor_review.scene \\
    --viewpoint "BrickTenement view" --width 1600 --height 900 --warmup 900 --frames 10 \\
    --out .local/building-review/tenement

Usage: python tools/build_building_review_scene.py [--interior kit|none] [--out <scene>]
Re-running replaces the scene.
"""
from __future__ import annotations

import argparse
import math
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Engine/Core/Assets/Scenes/Roads/road_test.scene"
OUT = ROOT / "Engine/Core/Assets/Scenes/Buildings/building_impostor_review.scene"
KITS = "Assets/Apocalypse/Kits"

# (kit, width, depth, floors, seed, extra attributes). The Apocalypse kits carry far cards (their
# modules' last level), except ConcreteFrameMidrise, kept as a kit without them.
BUILDINGS = [
    ("BrickTenement", 9.5, 22.0, 6, 12, ""),
    ("Brownstone", 6.3, 15.0, 4, 13, ""),
    ("CastIronLoft", 12.0, 30.0, 6, 15, ""),
    ("GlassResidential", 20.0, 20.0, 16, 21, ""),
    ("GlassTowerModernist", 24.0, 24.0, 20, 22, ""),
    ("ArtDecoTower", 24.0, 24.0, 18, 23, ' BuildingAssembly.podiumFloors="4" BuildingAssembly.setback="3"'),
    ("ConcreteFrameMidrise", 20.0, 20.0, 8, 24, ""),
]
# Placed in reverse along +x: in the views +x is on the left, so they read left to right in this order.
MODES = [(0, "parts"), (1, "level 0"), (2, "level 1"), (3, "level 2"), (4, "shell")]
COPY_GAP = 6.0       # m between the copies of one building
GROUP_GAP = 40.0     # m between groups
BLOCK_ORIGIN = (0.0, -400.0)   # the city block's north-west corner (x, z)


def transform(position, rotation=(0, 0, 0), scale=(1, 1, 1), indent="      "):
    f = lambda v: " ".join(f"{c:g}" for c in v)
    return (f"{indent}<transform>\n"
            f"{indent}  <Transform.position _arrayEncoding=\"spaceSeparatedNumbers\">{f(position)}</Transform.position>\n"
            f"{indent}  <Transform.rotation _arrayEncoding=\"spaceSeparatedNumbers\">{f(rotation)}</Transform.rotation>\n"
            f"{indent}  <Transform.scale _arrayEncoding=\"spaceSeparatedNumbers\">{f(scale)}</Transform.scale>\n"
            f"{indent}</transform>\n")


def item(name, position, components="", children="", indent="    ", static=False, scale=(1, 1, 1)):
    inner = indent + "  "
    comp = f"{inner}<components>\n{components}{inner}</components>\n" if components else f"{inner}<components />\n"
    kids = f"{inner}<children>\n{children}{inner}</children>\n" if children else f"{inner}<children />\n"
    flag = ' static="true"' if static else ""
    return (f"{indent}<item name=\"{name}\" enabled=\"true\"{flag}>\n" + transform(position, scale=scale, indent=inner)
            + comp + kids + f"{indent}</item>\n")


def building(kit, width, depth, floors, seed, extra, interior, position, indent):
    c = indent + "    "
    attrs = (f'BuildingAssembly.kit="{KITS}/{kit}/kit.json" BuildingAssembly.width="{width:g}" '
             f'BuildingAssembly.depth="{depth:g}" BuildingAssembly.floors="{floors}" BuildingAssembly.seed="{seed}"'
             f'{extra}' + ('' if interior is None else f' BuildingAssembly.interior="{interior}"'))
    return item(f"{kit} {seed}", position, f"{c}<components:BuildingAssembly {attrs} />\n", indent=indent)


def camera_view(name, eye, target, indent="      ", fov=60):
    c = indent + "    "
    f = lambda v: " ".join(f"{x:g}" for x in v)
    comp = (f'{c}<components:Camera Camera.active="false" Camera.useTransformRotation="false" Camera.fov="{fov}" '
            f'Camera.near="0.06" Camera.far="24192" Camera.orthographic="false" Camera.orthographicSize="5">\n'
            f'{c}  <Camera.target _arrayEncoding="spaceSeparatedNumbers">{f(target)}</Camera.target>\n'
            f'{c}  <Camera.up _arrayEncoding="spaceSeparatedNumbers">0 1 0</Camera.up>\n'
            f'{c}</components:Camera>\n')
    return item(name, eye, comp, indent=indent)


def fit_distance(width, height, fov_deg=60.0, aspect=16 / 9, margin=1.15):
    """Distance at which a width x height front fills the view (with margin)."""
    tan = math.tan(math.radians(fov_deg) / 2)
    return max(height / 2 / tan, width / 2 / (tan * aspect)) * margin


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--interior", choices=["kit", "none"], default="kit",
                        help="kit: each kit's default interior (as the city); none: shells only (lighter)")
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    interior = None if args.interior == "kit" else 0

    source = SOURCE.read_text(encoding="utf-8")
    settings = re.search(r"  <settings .*?</settings>\n", source, re.S).group(0)
    sun = re.search(r'    <item name="Late afternoon sun".*?\n    </item>\n', source, re.S).group(0)

    groups, views = [], []
    x = 0.0
    for kit, width, depth, floors, seed, extra in BUILDINGS:
        copies = []
        start = x
        for mode, label in reversed(MODES):
            cell_children = building(kit, width, depth, floors, seed, extra, interior, (0, 0, 0), "          ")
            comps = f'          <components:BuildingStandIn BuildingStandIn.mode="{mode}" />\n'
            copies.append(item(f"{kit} {label}", (x, 0, 0), comps, cell_children, indent="        "))
            x += width + COPY_GAP
        group_width = x - COPY_GAP - start
        groups.append(item(f"{kit} group", (0, 0, 0), "", "".join(copies), indent="      "))
        # Height (floors and a crown) to frame: the kit's storeys are ~3-4 m.
        height = floors * 3.8 + 6
        centre_x = start + group_width / 2
        d = fit_distance(group_width, height)
        views.append(camera_view(f"{kit} view", (centre_x, height * 0.45, d), (centre_x, height * 0.45, -depth / 2)))
        # Close: between parts and level 0 (the last two copies placed).
        close_x = x - width - COPY_GAP * 1.5
        views.append(camera_view(f"{kit} close view", (close_x, 1.7, 30), (close_x, min(height * 0.4, 25), -depth / 2)))
        x += GROUP_GAP

    # City block: 6 x 4 lots, mixed kits, by distance.
    lots = []
    bx, bz = BLOCK_ORIGIN
    street = 20.0
    cols, rows = 6, 4
    lot = 26.0
    for r in range(rows):
        for c in range(cols):
            kit, width, depth, floors, seed, extra = BUILDINGS[(r * cols + c) % len(BUILDINGS)]
            floors = max(3, floors - (r + c) % 3 * 2)
            px = bx + c * (lot + street)
            pz = bz - r * (lot + street)
            lots.append(building(kit, min(width, lot), min(depth, lot), floors, 100 + r * cols + c, extra,
                                 interior, (px, 0, pz), "        "))
    block_w = cols * lot + (cols - 1) * street
    block_d = rows * lot + (rows - 1) * street
    block = item("City block", (0, 0, 0), "", "".join(lots), indent="      ")
    cx, cz = bx + block_w / 2, bz - block_d / 2
    front = bz + 2   # the block's north edge (fronts face +z)
    for name, eye in [("Block street", (cx, 1.7, front + 15)), ("Block 400 m", (cx, 40, front + 400)),
                      ("Block 1.5 km", (cx, 120, front + 1500)), ("Block 4 km", (cx, 250, front + 4000))]:
        views.append(camera_view(name, eye, (cx, 20, cz)))

    c = "        "
    far = (f'{c}<components:BuildingFarMeshes BuildingFarMeshes.enabled="true" BuildingFarMeshes.standInMode="-1" BuildingFarMeshes.shellLevel="true" BuildingFarMeshes.floorLevels="3" '
           f'BuildingFarMeshes.cacheDirectory=".local/cache/far_buildings_review" />\n'
           f'{c}<components:BuildingReview BuildingReview.toggleMode="4" />\n')
    explorer = (
        f'{c}<components:Camera Camera.active="true" Camera.useTransformRotation="false" Camera.fov="60" '
        f'Camera.near="0.06" Camera.far="24192" Camera.orthographic="false" Camera.orthographicSize="5">\n'
        f'{c}  <Camera.target _arrayEncoding="spaceSeparatedNumbers">60 20 0</Camera.target>\n'
        f'{c}  <Camera.up _arrayEncoding="spaceSeparatedNumbers">0 1 0</Camera.up>\n'
        f'{c}</components:Camera>\n'
        f'{c}<components:FirstPersonController FirstPersonController.moveSpeed="25" '
        f'FirstPersonController.sprintMultiplier="10" FirstPersonController.lookSensitivity="0.0025" '
        f'FirstPersonController.invertY="false" FirstPersonController.lockCursor="true" '
        f'FirstPersonController.flightMode="true" FirstPersonController.flightResponse="3" '
        f'FirstPersonController.flightGroundClearance="1.5" FirstPersonController.flightMinimumHeight="0.5" />\n')
    ground = (f'{c}<components:Mesh Mesh.file="Assets/Mesh/plane.obj" />\n'
              f'{c}<components:Material Material.materialAsset="Engine/Core/Assets/City/Manhattan/Materials/blockout_concrete.material" />\n')

    order = ", ".join(label for _, label in MODES)
    header = ("<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!--\n"
              "  Building stand-in review (.md/building_impostor_plan.md). Groups along x: each building five\n"
              f"  times, left to right {order} (BuildingStandIn on each copy's cell). City block at z -400\n"
              "  by distance. Keys while playing (BuildingReview): 0 auto, 1 parts, 2-4 far level 0-2, 5 shell, T toggle.\n"
              "  Generated by tools/build_building_review_scene.py; re-running replaces this file.\n-->\n")
    body = (header + '<Scene xmlns:components="urn:engine-components" version="1">\n' + settings + "  <objects>\n"
            + item("Explorer", (60, 20, 120), explorer)
            + sun
            + item("Ground", (0, 0, 0), ground, static=True, scale=(10000, 1, 10000))
            + item("Building review", (0, 0, 0), far)
            + item("Groups", (0, 0, 0), "", "".join(groups))
            + item("Block", (0, 0, 0), "", block)
            + item("Views", (0, 0, 0), "", "".join(views))
            + "  </objects>\n</Scene>\n")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(body, encoding="utf-8", newline="\n")
    print(f"wrote {args.out.relative_to(ROOT)}: {len(BUILDINGS)} groups x {len(MODES)} copies, "
          f"{cols * rows} block buildings, {len(views)} viewpoints")


if __name__ == "__main__":
    main()
