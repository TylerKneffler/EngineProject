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
Buildings in the scene's always-loaded skyline layer (over 60 m, or beyond the terrain's
cells) are assembled too (--keep-skyline: they stay boxes). Their boxes stand in twice:
in the archive's "Assembled buildings" layer (the cell under the box centre), which the
far blocks draw out to farObjectRadius cells, and in the scene layer "Far skyline", a
copy of "Skyline buildings" drawn only past FAR_SKYLINE_MINIMUM (TerrainObjectLayer::
minimumDistance), for the rest of the island. Both copies share yaw and height steps (the
archive's), so where both draw they coincide.
Running it again starts from the boxes as they are: the "Assembled buildings" layer's
boxes go back to "Buildings" first, and "Far skyline" back to "Skyline buildings".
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
FAR_SKYLINE_LAYER = "Far skyline"
# m: below the far blocks' reach (farObjectRadius 48 cells x 128 m, in 8-cell blocks), so
# the two stand-ins overlap a little rather than leave a ring with neither.
FAR_SKYLINE_MINIMUM = 5500.0
PACKED = re.compile(r'placementsPacked="([0-9a-f]+)"')


def snapped(yaw, y):
    """yaw and height on the archive's steps (terrain_object_archive: 256 yaw steps, 1/16 m)."""
    return (round(yaw / 360.0 * 256) % 256) * 360.0 / 256, round(y * 16) / 16


def skyline_layers(text):
    """{layer name: (start, end) of its placementsPacked hex} for the two skyline layers."""
    spans = {}
    for name in (legacy.SKYLINE_LAYER, FAR_SKYLINE_LAYER):
        at = text.find(f'TerrainObjectLayer.layerName="{name}"')
        if at >= 0:
            match = PACKED.search(text, at)
            spans[name] = match.span(1)
    return spans


def far_skyline_item(text, placements):
    """The scene text with the "Far skyline" item (a copy of the skyline layer's, drawn only
    past FAR_SKYLINE_MINIMUM, colliders only in the camera's own square) holding placements."""
    start = text.index(f'<item name="{legacy.SKYLINE_LAYER}"')
    end = text.index("</item>", start) + len("</item>")
    item = text[start:end].replace(f'"{legacy.SKYLINE_LAYER}"', f'"{FAR_SKYLINE_LAYER}"')
    item = re.sub(r'TerrainObjectLayer\.colliderCellRadius="[^"]*"', 'TerrainObjectLayer.colliderCellRadius="0"', item)
    item = re.sub(r' TerrainObjectLayer\.minimumDistance="[^"]*"', "", item)
    item = item.replace(f'TerrainObjectLayer.layerName="{FAR_SKYLINE_LAYER}"',
                        f'TerrainObjectLayer.layerName="{FAR_SKYLINE_LAYER}" '
                        f'TerrainObjectLayer.minimumDistance="{FAR_SKYLINE_MINIMUM:g}"')
    match = PACKED.search(item)
    item = item[:match.start(1)] + legacy.pack_placements(placements) + item[match.end(1):]
    old = text.find(f'<item name="{FAR_SKYLINE_LAYER}"')
    if old >= 0:
        old_end = text.index("</item>", old) + len("</item>")
        return text[:old] + item + text[old_end:]
    line = text.rfind("\n", 0, start) + 1
    return text[:end] + "\n" + text[line:start] + item + text[end:]


COVERED = 0.5     # a box at least this much inside an assembled building's footprint stands in for it


def footprints(filed, span):
    """The assembled buildings' footprints (tier outlines, else width x depth), city frame, shrunk 0.5 m
    (apocalypse_ruin_rule.footprints on the records in memory)."""
    shapes = []
    for (cx, cz), records in filed.items():
        for record in records:
            b = record["building"]
            ox, oz = cx * span + record["position"][0], cz * span + record["position"][2]
            c, s = math.cos(float(record.get("yaw", 0.0))), math.sin(float(record.get("yaw", 0.0)))
            rings = [[(t["outline"][i], t["outline"][i + 1]) for i in range(0, len(t["outline"]) - 1, 2)]
                     for t in b.get("tiers") or [] if t.get("outline")]
            if not rings:
                w, d = float(b.get("width", 0.0)), float(b.get("depth", 0.0))
                rings = [[(0.0, 0.0), (w, 0.0), (w, -d), (0.0, -d)]]
            for ring in rings:
                if len(ring) >= 3:
                    shape = shapely.Polygon([(ox + c * x + s * z, oz - s * x + c * z) for x, z in ring])
                    if shape.is_valid and shape.area > 1.0:
                        shapes.append(shape.buffer(-0.5))
    return shapes


def covered(tree, shapes, x, z, yaw, stretch):
    """Share of a box's footprint inside the assembled footprints."""
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    hx, hz = stretch[0] / 2, stretch[2] / 2
    box = shapely.Polygon([(x + u * c + v * s, z - u * s + v * c) for u, v in ((-hx, -hz), (hx, -hz), (hx, hz), (-hx, hz))])
    if box.area <= 0.0:
        return 0.0
    return sum(shapes[i].intersection(box).area for i in tree.query(box)) / box.area


def key(x, z):
    return int(round(x * 100)), int(round(z * 100))


def main():
    dry = "--dry-run" in sys.argv
    span, extent = city_ground.SPAN, city_ground.EXTENT
    started = time.time()
    # The scene's skyline, the far copy back in it (a second run starts over).
    scene_text = city_sidewalks.SCENE.read_bytes().decode("utf-8")
    spans = skyline_layers(scene_text)
    sky = [p for name in spans for p in legacy.unpack_placements(scene_text[slice(*spans[name])])]
    city_assembly._CACHE["skyline"] = sky
    sky_keys = {key(p[1][0], p[1][2]) for p in sky}
    # The archive as it is, its stand-ins back with the boxes (a second run starts over).
    header, templates, cells = toa.read(legacy.ARCHIVE)
    templates = [(name, template) for name, template in templates if name != STAND_IN_LAYER]
    returned = 0
    for (cx, cz), layers in cells.items():
        # Skyline stand-ins a previous run filed here: they come again from the scene.
        for i, (name, placements, exact) in enumerate(layers):
            if name == STAND_IN_LAYER:
                kept = [p for p in placements if key(cx * span + p[1][0], cz * span + p[1][2]) not in sky_keys]
                returned += len(placements) - len(kept)
                layers[i] = (name, kept, exact)
    for cell, layers in cells.items():
        boxes = [entry for entry in layers if entry[0] in (BOXES_LAYER, STAND_IN_LAYER)]
        if len(boxes) > 1 or (boxes and boxes[0][0] == STAND_IN_LAYER):
            merged = [p for entry in boxes for p in entry[1]]
            cells[cell] = [entry for entry in layers if entry[0] not in (BOXES_LAYER, STAND_IN_LAYER)] + \
                [(BOXES_LAYER, merged, True)]
    city_assembly._CACHE["archive"] = (header, templates, cells)

    centres = city_assembly.record_centres()
    tiles = sorted({(math.floor(x / TILE), math.floor(z / TILE)) for x, z in centres})
    # Towers over 60 m are assembled too (user, 2026-12-07: their boxes looked flat and the kit
    # test's module towers popped in with their cells); --keep-skyline leaves them boxes.
    skyline = (lambda record: record.get("layer") == legacy.SKYLINE_LAYER) \
        if "--keep-skyline" in sys.argv else None   # noqa: E731
    filed, stand_in_keys, kits = {}, {}, Counter()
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
        stand_in_keys.update((key(x, z), (asset, (x, y, z), yaw, stretch))
                             for asset, (x, y, z), yaw, stretch in stand_ins)
        if (i + 1) % 20 == 0 or i + 1 == len(tiles):
            print(f"  tile {i + 1}/{len(tiles)}: {count} buildings, {time.time() - started:.0f} s", flush=True)

    # The boxes of the assembled buildings: to the stand-in layer.
    moved = kept = 0
    matched = set()
    for (cx, cz), layers in cells.items():
        out = []
        for name, placements, exact in layers:
            if name != BOXES_LAYER:
                out.append((name, placements, exact))
                continue
            boxes, stand = [], []
            for p in placements:
                (x, _, z) = p[1]
                k = key(cx * span + x, cz * span + z)
                (stand if k in stand_in_keys else boxes).append(p)
                matched.add(k)
            moved += len(stand)
            kept += len(boxes)
            if boxes:
                out.append((BOXES_LAYER, boxes, exact))
            if stand:
                out.append((STAND_IN_LAYER, stand, True))
        cells[(cx, cz)] = out
    # The assembled skyline towers' boxes (from the scene): into the archive's stand-ins under
    # their centre, and the scene's far copy; the rest stay in "Skyline buildings".
    far_keys, far, outside = set(), [], 0
    for k, (asset, (x, y, z), yaw, stretch) in stand_in_keys.items():
        if k in matched or k not in sky_keys:
            continue
        cell = (math.floor(x / span), math.floor(z / span))
        if max(abs(cell[0]), abs(cell[1])) > extent:
            outside += 1        # no cell to file it in: stays a whole-distance skyline box
            continue
        yaw, y = snapped(yaw, y)
        far_keys.add(k)
        far.append((asset, (x, y, z), (0.0, 1.0, 0.0), yaw, 1.0, stretch))
        layers = cells.setdefault(cell, [])
        entry = next((e for e in layers if e[0] == STAND_IN_LAYER), None)
        if entry is None:
            entry = (STAND_IN_LAYER, [], True)
            layers.append(entry)
        entry[1].append((asset, (x - cell[0] * span, y, z - cell[1] * span), yaw, 1.0, stretch))
    # Boxes of buildings not assembled (overlapping or stale records) that stand inside an assembled
    # one: drawn with it they showed through its facades (user, 2026-12-07). They stand in too.
    shapes = footprints(filed, span)
    tree = shapely.STRtree(shapes)
    inside = 0
    for (cx, cz), layers in cells.items():
        for i, (name, placements, exact) in enumerate(list(layers)):
            if name != BOXES_LAYER:
                continue
            out = [p for p in placements if covered(tree, shapes, cx * span + p[1][0], cz * span + p[1][2], p[2],
                                                   tuple(v * p[3] for v in p[4])) >= COVERED]
            if out:
                ids = {id(p) for p in out}
                layers[i] = (name, [p for p in placements if id(p) not in ids], exact)
                entry = next((e for e in layers if e[0] == STAND_IN_LAYER), None)
                if entry is None:
                    entry = (STAND_IN_LAYER, [], True)
                    layers.append(entry)
                entry[1].extend(out)
                inside += len(out)
    sky_inside = 0
    for p in sky:
        asset, (x, y, z), _normal, yaw, scale, stretch = p
        k = key(x, z)
        cell = (math.floor(x / span), math.floor(z / span))
        if k in far_keys or max(abs(cell[0]), abs(cell[1])) > extent or                 covered(tree, shapes, x, z, yaw, tuple(v * scale for v in stretch)) < COVERED:
            continue
        yaw, y = snapped(yaw, y)
        far_keys.add(k)
        far.append((asset, (x, y, z), (0.0, 1.0, 0.0), yaw, 1.0, tuple(v * scale for v in stretch)))
        layers = cells.setdefault(cell, [])
        entry = next((e for e in layers if e[0] == STAND_IN_LAYER), None)
        if entry is None:
            entry = (STAND_IN_LAYER, [], True)
            layers.append(entry)
        entry[1].append((asset, (x - cell[0] * span, y, z - cell[1] * span), yaw, 1.0, tuple(v * scale for v in stretch)))
        sky_inside += 1
    sky_rest = [p for p in sky if key(p[1][0], p[1][2]) not in far_keys]
    template = dict(dict(templates)[BOXES_LAYER])
    template.update(layerName=STAND_IN_LAYER, drawNear=False)
    templates.append((STAND_IN_LAYER, template))

    print(f"{count} buildings assembled in {len(filed)} cells ({dict(kits)}); "
          f"{moved} boxes to '{STAND_IN_LAYER}', {kept} stay; {time.time() - started:.0f} s")
    print(f"buildings that stay boxes, by reason: {dict(city_assembly.STAYS)}")
    print(f"boxes inside assembled buildings, now stand-ins: {inside} of '{BOXES_LAYER}', {sky_inside} skyline")
    print(f"skyline: {len(far)} of {len(sky)} boxes stand in for assembled towers ('{STAND_IN_LAYER}' and "
          f"'{FAR_SKYLINE_LAYER}'), {len(sky_rest)} stay ({outside} assembled beyond the cells); "
          f"{returned} returned from a previous run")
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
    # The scene: that attribute and the two skyline layers, bytes otherwise untouched.
    scene = city_sidewalks.SCENE
    start, end = skyline_layers(scene_text)[legacy.SKYLINE_LAYER]
    scene_text = scene_text[:start] + legacy.pack_placements(sky_rest) + scene_text[end:]
    scene_text = far_skyline_item(scene_text, far)
    data = scene_text.encode("utf-8")
    attribute = f'TerrainManager.buildingArchive="{SCENE_PATH}"'.encode()
    if b"TerrainManager.buildingArchive=" in data:
        data = re.sub(rb'TerrainManager\.buildingArchive="[^"]*"', attribute, data, count=1)
    else:
        data = data.replace(b"TerrainManager.objectArchive=", attribute + b" TerrainManager.objectArchive=", 1)
    scene.write_bytes(data)
    print(f"{scene.name}: {attribute.decode()}")


if __name__ == "__main__":
    main()
