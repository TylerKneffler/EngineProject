"""Real buildings on real footprints (.md/todo.md city stage 6): the city's
building records (City/Manhattan/buildings.records) as BuildingAssembly
settings, each building assembled by the engine from its kit, facing its street.

For the buildings whose footprint centre lies in a box of the city frame:
  - the kit from the record's style (city_kit_test.KIT_FOR_STYLE; glass towers:
    residential for residential lots, else modernist or contemporary by BIN);
    institutional, industrial, special (their own mesh), irregular (footprint
    under MIN_FILL of its rectangle, several parts) and small lots stay boxes;
  - the lot: the footprint's minimum rotated rectangle, its front the side whose
    middle is nearest a street centreline (the city scene's Roads, no cache
    needed), tallest first, trimmed (depth, then width) or dropped where it
    overlaps a taller one (city_kit_test's rules);
  - floors from the record's height (so the silhouette matches the box);
  - corner lots: a side with nothing built against it and a street beside it
    gets windows (BuildingAssembly::sideWindows).
Buildings that stay boxes keep the object archive's blockout boxes.

Used by road_test_scene.py for the City excerpt (Times Square). The whole city
needs the assembled buildings to stream with the terrain's cells first
(todo.md stage 5): 45,000 components each drawing for itself is too many.
"""

import math
import sys
from pathlib import Path

import numpy as np
import shapely
from shapely.geometry import LineString, MultiLineString

sys.path.insert(0, str(Path(__file__).resolve().parent))
import city_kit_test as legacy   # noqa: E402   (the lot rules, the records reader)
import city_sidewalks   # noqa: E402
import terrain_object_archive as toa   # noqa: E402

KITS = "Assets/Buildings/Kits/{}/kit.json"
TOWER_KITS = legacy.TOWERS


def scene_streets(box):
    """The city scene's road centrelines near a box (shapely box, city frame x, z)."""
    import xml.etree.ElementTree as ET
    lines = []
    for road, points, _ in city_sidewalks.scene_roads(ET.parse(city_sidewalks.SCENE).getroot()):
        line = LineString(points)
        if line.intersects(box):
            lines.append(line)
    return MultiLineString(lines)


def kit_folder(record, mapping):
    folder, _ = mapping
    if folder != "glass":
        return folder
    if record.get("landUse", "") in ("2", "3", "4"):
        return "GlassResidential"
    return legacy.pick(TOWER_KITS[:2], record["bin"])


def floors_for(kit, height, tower):
    G, F, C = kit["ground"], kit["floor"], kit["crown"]
    return max(2, int(round((height - G - (C if tower else C * 0.6)) / F)) + 1)


def buildings(box, pad=200.0):
    """(assembled, boxes, specials) for the buildings in `box` (shapely, city frame):
    assembled: dicts (bin, kit, origin (x, z), yaw radians, width, depth, floors,
    base, groundRole, sideWindows, seed); boxes: (prefab, (x, y, z), yaw degrees,
    scale (x, y, z)) of the boxes for buildings that stay boxes (the archive's
    and the scene's skyline layer's); specials: the scene object names of the
    towers that stay their own meshes."""
    import json
    low_x, low_z, high_x, high_z = box.bounds
    streets = scene_streets(shapely.box(low_x - pad, low_z - pad, high_x + pad, high_z + pad))
    records = legacy.ebin_loads(legacy.RECORDS.read_bytes())["buildings"]
    kits = {folder: json.loads((legacy.ASSETS / "Buildings" / "Kits" / folder / "kit.json").read_text(encoding="utf-8"))
            for folder in ("BrickTenement", "Brownstone", "CastIronLoft", *TOWER_KITS)}
    candidates, kept, replaced, specials = [], [], set(), []
    for record in records:
        polys = legacy.outline_polygons(record)
        if not polys:
            continue
        footprint = shapely.unary_union(polys)
        if not box.contains(footprint.centroid):
            continue
        mapping = legacy.KIT_FOR_STYLE.get(record.get("styleKit", ""))
        height = float(record["roof"]) - float(record["base"]) - legacy.BASE_SINK
        if "object" in record:
            specials.append(record["object"])
        if ("object" in record or "boxes" not in record or mapping is None or height < legacy.MIN_HEIGHT
                or footprint.area < legacy.MIN_AREA):
            kept.append(footprint)
            continue
        lot = legacy.fit_lot(record, streets)
        if isinstance(lot, str):
            kept.append(footprint)
            continue
        candidates.append((record, lot, height, mapping))
    # Overlaps: tallest first; trim the depth, then the width; drop one mostly under a taller one.
    candidates.sort(key=lambda c: -c[2])
    placed, resolved = list(kept), []
    for record, (origin, e, width, depth), height, mapping in candidates:
        rect = legacy.lot_rect(origin, e, width, depth)
        others = [placed[i] for i in np.nonzero(shapely.intersects(np.array(placed, dtype=object), rect))[0]] \
            if placed else []

        def overlap(r):
            return sum(r.intersection(o).area for o in others)
        tolerance = min(legacy.OVERLAP_CAP, max(legacy.OVERLAP_TOLERANCE, legacy.OVERLAP_SHARE * rect.area))
        if overlap(rect) > legacy.MAX_COVERED * rect.area:
            replaced.add(record["bin"])   # stale footprint under a taller building: neither box nor kit
            continue
        fitted = None
        for k in np.arange(1.0, legacy.MIN_TRIM - 1e-6, -0.05):
            if overlap(legacy.lot_rect(origin, e, width, depth * k)) <= tolerance:
                fitted = (origin, width, depth * k)
                break
        if fitted is None:
            d = depth * legacy.MIN_TRIM
            for k in np.arange(0.95, legacy.MIN_TRIM - 1e-6, -0.05):
                o = origin + e * width * (1 - k) / 2
                if overlap(legacy.lot_rect(o, e, width * k, d)) <= tolerance:
                    fitted = (o, width * k, d)
                    break
        if fitted is None:
            placed.append(rect)   # stays a box
            continue
        o, w, d = fitted
        placed.append(legacy.lot_rect(o, e, w, d))
        resolved.append((record, o, e, w, d, height, mapping))
    footprints = shapely.STRtree(placed)
    assembled = []
    for record, origin, e, width, depth, height, mapping in resolved:
        folder = kit_folder(record, mapping)
        tower = folder in TOWER_KITS
        kit = kits[folder]
        sides = 0
        if not tower:
            for bit, side in ((1, "left"), (2, "right")):
                if legacy.open_side(origin, e, width, depth, side, streets, footprints, placed):
                    sides |= bit
        assembled.append({
            "bin": record["bin"], "kit": KITS.format(folder), "folder": folder,
            "origin": (float(origin[0]), float(origin[1])),
            # Building frame -> city frame: +x to e, +z (out of the front) to (-e.z, e.x).
            "yaw": math.atan2(-e[1], e[0]),
            "width": float(width), "depth": float(depth), "floors": floors_for(kit, height, tower),
            "base": float(record["base"]) + legacy.BASE_SINK,
            "groundRole": "" if tower else (mapping[1] or ""), "sideWindows": sides,
            "seed": int(record["bin"]) % 2147483647})
        replaced.add(record["bin"])
    # The archive's boxes of the buildings that stay boxes (box centres in cm, as the records keep them).
    replaced_centres = set()
    for record in records:
        if record["bin"] in replaced and "boxes" in record:
            b = record["boxes"]
            replaced_centres.update((b[i], b[i + 1]) for i in range(0, len(b), 2))
    header, _, cells = toa.read(legacy.ARCHIVE)
    span = header["cells_x"] * header["cell_width"]
    boxes = []
    for (cx, cz), layers in cells.items():
        for name, placement_list, _ in layers:
            if name != "Buildings":
                continue
            for asset, (x, y, z), yaw, scale, stretch, *_ in placement_list:
                wx, wz = cx * span + x, cz * span + z
                if not (low_x <= wx <= high_x and low_z <= wz <= high_z):
                    continue
                key = (int(round(wx * 100)), int(round(wz * 100)))
                if any((key[0] + dx, key[1] + dz) in replaced_centres for dx in (-2, -1, 0, 1, 2)
                       for dz in (-2, -1, 0, 1, 2)):
                    continue
                boxes.append((asset, (wx, y, wz), yaw, tuple(s * scale for s in stretch)))
    # The skyline layer's boxes (buildings over 60 m), packed in the scene.
    import re
    text = city_sidewalks.SCENE.read_text(encoding="utf-8")
    at = text.index('TerrainObjectLayer.layerName="Skyline buildings"')
    packed = re.compile(r'placementsPacked="([0-9a-f]+)"').search(text, at).group(1)
    for asset, (x, y, z), _normal, yaw, scale, stretch in legacy.unpack_placements(packed):
        if not (low_x <= x <= high_x and low_z <= z <= high_z):
            continue
        key = (int(round(x * 100)), int(round(z * 100)))
        if any((key[0] + dx, key[1] + dz) in replaced_centres for dx in (-2, -1, 0, 1, 2) for dz in (-2, -1, 0, 1, 2)):
            continue
        boxes.append((asset, (x, y, z), yaw, tuple(s * scale for s in stretch)))
    return assembled, boxes, specials


if __name__ == "__main__":
    from road_test_scene import CITY_BOX
    built, kept, specials = buildings(shapely.box(*CITY_BOX))
    from collections import Counter
    print(len(built), "assembled", Counter(b["folder"] for b in built), len(kept), "boxes kept",
          len(specials), "special towers", sum(1 for b in built if b["sideWindows"]), "corner lots")
