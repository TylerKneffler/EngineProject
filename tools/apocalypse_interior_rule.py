"""The setting's building interiors in the city (.md/apocalypse_notes.md "Interiors in the
buildings"): every assembled building of the setting's archive
(Assets/Apocalypse/Terrain/Manhattan/world.buildings) gets the Modular interior and floor kits
from Assets/Apocalypse/Interiors/FloorKits. Modular is every kit's default since 2026-12-07
(kit.json "interior", BuildingAssembly.interior -1), so a record states it only where it differs.

The city's assembly (tools/city_assembly.py) chose each building's floor use from the generated
floor kits (Shop, Lobby, Apartments, Offices, OpenOffice; "" where the generated facade kit's own
fits). This keeps that use and picks the setting's kit for it: a ground floor shop becomes one of
the modelled shop kinds (by kit and the building's seed, so a rerun gives the same), a store
building's upper floors offices (a cast iron loft's: showrooms), a share of office floors a clinic. Settings equal to the modelled kit's own (kit.json "floorKits") are left out.
All of it is ordinary BuildingAssembly settings, shown and editable in the inspector.

apocalypse_ruin_rule.building_archive() calls interior_settings() for each record when it writes
the archive; run this on its own to update the archive in place:
  python tools/apocalypse_interior_rule.py [--off]
(--off sets every building to the shell, interior 0.)
"""

import json
import sys
from functools import lru_cache
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
ARCHIVE = ASSETS / "Apocalypse" / "Terrain" / "Manhattan" / "world.buildings"
FLOOR_KIT = "Assets/Apocalypse/Interiors/FloorKits/{}/floorkit.json"
MODULAR = 3            # BuildingAssembly.interior: Modular (every floor furnished from its floor kits)

# Shop kinds per facade kit, with weights: what a ground floor shop of that kind of building is.
SHOPS = {
    "BrickTenement": {"Convenience": 4, "Grocery": 3, "Diner": 2, "Bar": 2, "Laundromat": 2, "Barber": 2,
                      "Pharmacy": 1, "Hardware": 1, "Clothing": 1},
    "Brownstone": {"Barber": 2, "Laundromat": 2, "Convenience": 2, "Diner": 1, "Bar": 1, "Pharmacy": 1},
    "CastIronLoft": {"Clothing": 4, "Hardware": 2, "Bar": 2, "Diner": 1, "Grocery": 1, "Bank": 1},
    "GlassResidential": {"Pharmacy": 2, "Grocery": 2, "Convenience": 2, "Bank": 1, "Diner": 1},
    "GlassTowerModernist": {"Bank": 3, "Pharmacy": 1, "Diner": 1},
    "GlassTowerContemporary": {"Bank": 2, "Pharmacy": 2, "Clothing": 1, "Diner": 1},
}
CLINIC_SHARE = 0.08    # office upper floors that are a clinic instead
# A tower kit's (blockBays) offices and lobby: its high-rise floor kits.
TOWER_FLOOR_KITS = {"Offices": "OfficeTower", "Lobby": "TowerLobby"}


def mix(seed, salt):
    """A stable hash of a building's seed to 0..1."""
    h = (int(seed) * 2654435761 + salt * 40503) & 0xFFFFFFFF
    h ^= h >> 16
    h = (h * 0x45D9F3B) & 0xFFFFFFFF
    h ^= h >> 16
    return h / 0x100000000


def pick(weights, u):
    total = sum(weights.values())
    for name, w in weights.items():
        u -= w / total
        if u < 0:
            return name
    return next(reversed(weights))


@lru_cache(maxsize=None)
def kit_json(kit):
    return json.loads((ASSETS / kit.removeprefix("Assets/")).read_text(encoding="utf-8"))


@lru_cache(maxsize=None)
def kit_floor_kits(kit):
    """A kit.json's own floor kits as folder names {"ground", "upper"}."""
    data = json.loads((ASSETS / kit.removeprefix("Assets/")).read_text(encoding="utf-8"))
    return {level: Path(path).parent.name for level, path in data.get("floorKits", {}).items()}


def generated_kit(kit):
    return f"Assets/Buildings/Kits/{Path(kit).parent.name}/kit.json"


def interior_settings(building):
    """A record's BuildingAssembly fields with the setting's interiors (a new dict). The record's
    floor kits are read as uses (the generated ones, or the setting's on a rerun)."""
    kit = building["kit"]
    name = Path(kit).parent.name
    if name not in SHOPS:
        return dict(building)
    out = dict(building)
    own_generated = kit_floor_kits(generated_kit(kit)) if (ASSETS / generated_kit(kit).removeprefix("Assets/")).exists() else {}
    own = kit_floor_kits(kit)
    seed = int(building.get("seed", 0))

    def use(field, level):
        path = building.get(field) or ""
        return Path(path).parent.name if path else own_generated.get(level, own.get(level, ""))

    ground, upper = use("groundFloorKit", "ground"), use("floorKit", "upper")
    if ground == "Shop" or ground in SHOPS[name] or (building.get("groundRole") == "ground.shop" and ground != "Lobby"):
        ground = pick(SHOPS[name], mix(seed, 1))
    if upper == "Shop":           # a store building's upper floors: a loft's showrooms, else offices
        upper = "Clothing" if name == "CastIronLoft" else "Offices"
    if upper == "Offices" and mix(seed, 2) < CLINIC_SHARE:
        upper = "Clinic"
    if kit_json(kit).get("blockBays"):
        ground, upper = TOWER_FLOOR_KITS.get(ground, ground), TOWER_FLOOR_KITS.get(upper, upper)
    for field, level, folder in (("groundFloorKit", "ground", ground), ("floorKit", "upper", upper)):
        if folder and folder != own.get(level) and (ASSETS / "Apocalypse" / "Interiors" / "FloorKits" / folder).exists():
            out[field] = FLOOR_KIT.format(folder)
        else:
            out.pop(field, None)
    if kit_json(kit).get("interior", 0) == MODULAR:
        out.pop("interior", None)   # the kit's default
    else:
        out["interior"] = MODULAR
    return out


def main():
    import collections
    import building_archive as ba
    off = "--off" in sys.argv
    header, cells = ba.read(ARCHIVE)
    counts = collections.Counter()
    for records in cells.values():
        for i, record in enumerate(records):
            b = record["building"]
            if off:
                b = dict(b, interior=0)
            else:
                b = interior_settings(b)
                counts["ground " + Path(b.get("groundFloorKit") or "own/x").parent.name] += 1
                counts["upper " + Path(b.get("floorKit") or "own/x").parent.name] += 1
            records[i] = dict(record, building=b)
    size = ba.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"],
                    header["cell_width"], header["cell_depth"], cells)
    print(f"{ARCHIVE.relative_to(ROOT)}: {sum(len(r) for r in cells.values())} buildings, {size} bytes")
    for key, n in sorted(counts.items()):
        print(f"  {key}: {n}")


if __name__ == "__main__":
    main()
