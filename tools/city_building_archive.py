"""The city's assembled buildings, streamed with the terrain's cells (.md/todo.md
"Buildings", stage 5; .md/buildings_notes.md "Streaming with the cells").

  python tools/city_building_archive.py [--dry-run]

Runs city_assembly.buildings over the whole island in tiles and writes:
  - City/Manhattan/Terrain/world.buildings (BuildingArchive): each assembled building filed
    in the cell under its footprint centre, its position in that cell's frame;
  - City/Manhattan/Terrain/world.objects, rewritten: the blockout boxes of the assembled
    buildings move from the "Buildings" layer to "Assembled buildings", the same layer
    template with drawNear off, so the far blocks still draw them beyond the loaded cells
    and the loaded cells keep their colliders, while the cells' assembled buildings are
    what is drawn there;
  - manhattan_blockout.scene: TerrainManager.buildingArchive set (a text edit of that
    attribute only).
Buildings in the always-loaded skyline layer (over 60 m, or beyond the terrain's cells)
stay boxes for now: the far blocks reach 48 cells, the skyline the whole island.
Running it again starts from the boxes as they are, so the "Assembled buildings" layer's
boxes go back to "Buildings" first.
"""

import math
import re
import sys
import time
from collections import Counter
from pathlib import Path

import shapely

sys.path.insert(0, str(Path(__file__).resolve().parent))
import building_archive   # noqa: E402
import city_assembly   # noqa: E402
import city_ground   # noqa: E402
import city_kit_test as legacy   # noqa: E402
import city_sidewalks   # noqa: E402
import terrain_object_archive as toa   # noqa: E402

TILE = 512.0                                  # m: a city_assembly run (overlaps resolved within it)
BUILDINGS = legacy.CITY / "Terrain" / "world.buildings"
SCENE_PATH = "Assets/City/Manhattan/Terrain/world.buildings"
BOXES_LAYER, STAND_IN_LAYER = legacy.BUILDINGS_LAYER, "Assembled buildings"


def key(x, z):
    return int(round(x * 100)), int(round(z * 100))


def main():
    dry = "--dry-run" in sys.argv
    span, extent = city_ground.SPAN, city_ground.EXTENT
    started = time.time()
    # The archive as it is, its stand-ins back with the boxes (a second run starts over).
    header, templates, cells = toa.read(legacy.ARCHIVE)
    templates = [(name, template) for name, template in templates if name != STAND_IN_LAYER]
    for cell, layers in cells.items():
        boxes = [entry for entry in layers if entry[0] in (BOXES_LAYER, STAND_IN_LAYER)]
        if len(boxes) > 1 or (boxes and boxes[0][0] == STAND_IN_LAYER):
            merged = [p for entry in boxes for p in entry[1]]
            cells[cell] = [entry for entry in layers if entry[0] not in (BOXES_LAYER, STAND_IN_LAYER)] + \
                [(BOXES_LAYER, merged, True)]
    city_assembly._CACHE["archive"] = (header, templates, cells)

    centres = city_assembly.record_centres()
    tiles = sorted({(math.floor(x / TILE), math.floor(z / TILE)) for x, z in centres})
    skyline = lambda record: record.get("layer") == legacy.SKYLINE_LAYER   # noqa: E731
    filed, stand_in_keys, kits = {}, set(), Counter()
    count = 0
    for i, (tx, tz) in enumerate(tiles):
        box = shapely.box(tx * TILE, tz * TILE, (tx + 1) * TILE, (tz + 1) * TILE)
        built, _, _, stand_ins = city_assembly.buildings(box, keep=skyline)
        for b in built:
            x, z = b["origin"]
            cell, _ = building_archive.cell_of(*building_archive.footprint_centre(b, x, z), span, span, extent)
            filed.setdefault(cell, []).append({
                "name": f"Building {b['bin']}",
                "position": [round(x - cell[0] * span, 3), round(b["base"], 3), round(z - cell[1] * span, 3)],
                "yaw": b["yaw"], "building": building_archive.assembly_fields(b)})
            kits[b["folder"]] += 1
        count += len(built)
        stand_in_keys.update(key(x, z) for _, (x, _, z), _, _ in stand_ins)
        if (i + 1) % 20 == 0 or i + 1 == len(tiles):
            print(f"  tile {i + 1}/{len(tiles)}: {count} buildings, {time.time() - started:.0f} s", flush=True)

    # The boxes of the assembled buildings: to the stand-in layer.
    moved = kept = 0
    for (cx, cz), layers in cells.items():
        out = []
        for name, placements, exact in layers:
            if name != BOXES_LAYER:
                out.append((name, placements, exact))
                continue
            boxes, stand = [], []
            for p in placements:
                (x, _, z) = p[1]
                (stand if key(cx * span + x, cz * span + z) in stand_in_keys else boxes).append(p)
            moved += len(stand)
            kept += len(boxes)
            if boxes:
                out.append((BOXES_LAYER, boxes, exact))
            if stand:
                out.append((STAND_IN_LAYER, stand, True))
        cells[(cx, cz)] = out
    template = dict(dict(templates)[BOXES_LAYER])
    template.update(layerName=STAND_IN_LAYER, drawNear=False)
    templates.append((STAND_IN_LAYER, template))

    print(f"{count} buildings assembled in {len(filed)} cells ({dict(kits)}); "
          f"{moved} boxes to '{STAND_IN_LAYER}', {kept} stay; {time.time() - started:.0f} s")
    per_cell = sorted(len(r) for r in filed.values())
    print(f"buildings per cell: median {per_cell[len(per_cell) // 2]}, max {per_cell[-1]}")
    if dry:
        return
    size = building_archive.write(BUILDINGS, extent, header["cells_x"], header["cells_y"],
                                  header["cell_width"], header["cell_depth"], filed)
    print(f"{BUILDINGS.name}: {size / 1e6:.1f} MB")
    size = toa.write(legacy.ARCHIVE, header["extent"], header["cells_x"], header["cells_y"],
                     header["cell_width"], header["cell_depth"], templates, cells)
    print(f"{legacy.ARCHIVE.name}: {size / 1e6:.1f} MB")
    # The scene: that one attribute, bytes otherwise untouched (line endings included).
    scene = city_sidewalks.SCENE
    data = scene.read_bytes()
    attribute = f'TerrainManager.buildingArchive="{SCENE_PATH}"'.encode()
    if b"TerrainManager.buildingArchive=" in data:
        data = re.sub(rb'TerrainManager\.buildingArchive="[^"]*"', attribute, data, count=1)
    else:
        data = data.replace(b"TerrainManager.objectArchive=", attribute + b" TerrainManager.objectArchive=", 1)
    scene.write_bytes(data)
    print(f"{scene.name}: {attribute.decode()}")


if __name__ == "__main__":
    main()
