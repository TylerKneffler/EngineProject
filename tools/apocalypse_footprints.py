"""The assembled buildings' footprints and heights (a BuildingArchive, tools/building_archive.py),
for the setting's tools that place things around and on them (tools/apocalypse_overgrowth.py,
tools/apocalypse_ruin_rule.py): what stands inside a building, which wall a piece of ivy hangs
on, how high a roof is.

Each building gives one Tier per tier outline (BuildingSpec tiers: the outline from floor
`from` up; a building without tiers is its width x depth rectangle), in city coordinates
(cell offset, the building's yaw). Heights follow the kit (kit.json ground, floor,
firstFloorRaise), as the engine's assembler stacks the floors: a tier's roof is the top of the
last floor before the next tier starts (the building's top for the last tier).
"""

import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
SETTING_BUILDINGS = ASSETS / "Apocalypse" / "Terrain" / "Manhattan" / "world.buildings"


class Tier:
    __slots__ = ("polygon", "ring", "base", "bottom", "top", "name", "first")

    def __init__(self, polygon, ring, base, bottom, top, name, first):
        self.polygon = polygon      # shapely Polygon, city x z
        self.ring = ring            # [(x, z)] in city coordinates, as the outline lists them
        self.base = base            # the building's ground height (its record's y)
        self.bottom = bottom        # this tier's lowest height above base (0 for the first)
        self.top = top              # this tier's roof above base
        self.name = name            # the building's record name
        self.first = first          # the tier's first floor (BuildingSpec tier `from`)

    @property
    def roof(self):
        return self.base + self.top


def floor_top(kit, floor):
    """Height above the building's base of the top of floor `floor` (1 = the ground floor)."""
    if floor <= 1:
        return kit["ground"]
    return kit["ground"] + kit.get("firstFloorRaise", 0.0) + (floor - 1) * kit["floor"]


def tiers(span_x, span_z, shapely, path=SETTING_BUILDINGS):
    """Every assembled building's tiers (Tier), from the building archive at `path`."""
    import building_archive as ba
    _, cells = ba.read(path)
    kits = {}
    out = []
    for (cx, cz), records in cells.items():
        for record in records:
            b = record["building"]
            if int(b.get("ruin", 0)) >= 3:      # collapsed: nothing assembled stands there
                continue
            if abs(float(record.get("pitch", 0.0))) > 0.02:   # toppled or leaning: no level roof, no plumb walls
                continue
            kit_path = b.get("kit", "")
            if kit_path not in kits:
                file = ASSETS / kit_path.removeprefix("Assets/")
                kits[kit_path] = json.loads(file.read_text(encoding="utf-8")) if file.is_file() else None
            kit = kits[kit_path]
            if kit is None:
                continue
            ox, oz = cx * span_x + record["position"][0], cz * span_z + record["position"][2]
            base = record["position"][1]
            c, s = math.cos(float(record.get("yaw", 0.0))), math.sin(float(record.get("yaw", 0.0)))
            floors = int(b.get("floors", 1))
            spec = b.get("tiers") or [{"from": 0, "outline": [0.0, 0.0, b.get("width", 0.0), 0.0,
                                                              b.get("width", 0.0), -b.get("depth", 0.0),
                                                              0.0, -b.get("depth", 0.0)]}]
            spec = sorted(spec, key=lambda tier: tier.get("from", 0))
            for i, tier in enumerate(spec):
                flat = tier.get("outline") or []
                ring = [(ox + c * flat[k] + s * flat[k + 1], oz - s * flat[k] + c * flat[k + 1])
                        for k in range(0, len(flat) - 1, 2)]
                if len(ring) < 3:
                    continue
                polygon = shapely.Polygon(ring)
                if not polygon.is_valid:
                    polygon = polygon.buffer(0)
                if polygon.is_empty or polygon.area < 1.0:
                    continue
                first = int(tier.get("from", 0))
                last = int(spec[i + 1].get("from", floors)) if i + 1 < len(spec) else floors
                bottom = 0.0 if first <= 0 else floor_top(kit, first)
                out.append(Tier(polygon, ring, base, bottom, floor_top(kit, last), record.get("name", ""), first))
    return out


class Index:
    """Point queries over the tiers: the tiers at a point, the roof there, how deep inside."""

    def __init__(self, tier_list, shapely):
        self.tiers = tier_list
        self.shapely = shapely
        self.tree = shapely.STRtree([t.polygon for t in tier_list]) if tier_list else None

    def at(self, x, z):
        if self.tree is None:
            return []
        point = self.shapely.Point(x, z)
        return [self.tiers[int(i)] for i in self.tree.query(point, predicate="intersects")]

    def roof_tier(self, x, z):
        """The highest tier over the point (its roof is the roof there), or None."""
        hits = self.at(x, z)
        return max(hits, key=lambda t: t.top) if hits else None

    def inside(self, x, z, y=None, margin=0.0):
        """Whether the point lies inside a building more than `margin` from its walls, at
        height y (any height when None) below that building's roof there."""
        point = self.shapely.Point(x, z)
        for tier in self.at(x, z):
            if y is not None and not (tier.base + tier.bottom - 1.0 <= y < tier.roof - 0.25):
                continue
            if margin <= 0.0 or tier.polygon.exterior.distance(point) > margin:
                return True
        return False

    def walls(self):
        """(face centre x, base y, face centre z, yaw, length, height) of every tier's outer walls,
        as tools/apocalypse_overgrowth.py's walls(): yaw (degrees) turns a piece's +z outward."""
        for tier in self.tiers:
            ring = tier.ring
            ccw = self.shapely.LinearRing(ring).is_ccw
            for (ax, az), (bx, bz) in zip(ring, ring[1:] + ring[:1]):
                length = math.hypot(bx - ax, bz - az)
                if length < 1e-3:
                    continue
                dx, dz = (bx - ax) / length, (bz - az) / length
                # The outward normal: right of the direction for a counter-clockwise ring
                # (x right, z up in the plan), left for a clockwise one.
                nx, nz = (dz, -dx) if ccw else (-dz, dx)
                mx, mz = (ax + bx) / 2, (az + bz) / 2
                # A wall shared with a neighbouring building (party wall) faces nothing.
                if self.inside(mx + nx * 0.6, mz + nz * 0.6, tier.base + tier.bottom + 1.5):
                    continue
                # The outline is the facade's outer face (the assembler insets it by the wall
                # for the slabs); 5 cm out keeps a sheet off the brick.
                yield (mx + nx * 0.05, tier.base + tier.bottom, mz + nz * 0.05,
                       math.degrees(math.atan2(nx, nz)), length, tier.top - tier.bottom)
