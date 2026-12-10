"""The abandoned city's buildings (.md/apocalypse_notes.md, phase 3, first step): the
setting's own copies of the city's building materials and prefabs, decayed, so the intact
city keeps its own.

Writes under Engine/Core/Assets/Apocalypse/Kits
  Materials/<name>.material   copies of City/Manhattan/Materials/blockout*.material and
                              Buildings/Materials/{kit_*,glass_*}.material, changed by
                              DECAY: walls grimier and darker (weathering, base colour),
                              glass dusty over dark rooms (no lights on, little daylight,
                              blinds down, blurred)
  Blockout/<name>.prefab      copies of City/Manhattan/Prefabs (the far and tower boxes)
  Modules/<name>.prefab       copies of Buildings/CityKitTest (the facade kit modules);
                              a kit that has been modelled (MODELLED: its manifest.json
                              under Kits/<Kit>) has its module prefabs written from the
                              manifest instead: the modelled meshes, wall and trim parts
                              and their own materials
with the prefabs' materials pointed at the copies. The meshes and textures stay the
city's (shared, read only).

apply(scene text) points the setting's object archive (the Buildings and Kit buildings
layers' prefabs) and the scene's own references at the copies; tools/build_apocalypse_
city.py calls it. Every value in DECAY is an ordinary Material property, editable in the
copies in the editor (a rebuild writes them again from this table).

Usage: python tools/apocalypse_buildings.py   (writes the copies only)
"""

import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import terrain_object_archive as toa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
KITS = ASSETS / "Apocalypse" / "Kits"
ARCHIVE = ASSETS / "Apocalypse" / "Terrain" / "Manhattan" / "world.objects"
MATERIAL_SOURCES = [(ASSETS / "City" / "Manhattan" / "Materials", "blockout*.material"),
                    (ASSETS / "Buildings" / "Materials", "kit_*.material"),
                    (ASSETS / "Buildings" / "Materials", "glass_*.material")]
PREFAB_SOURCES = {"Assets/City/Manhattan/Prefabs/": "Blockout", "Assets/Buildings/CityKitTest/": "Modules"}

DECAY = {
    # Walls: full grime and most of the decay tier (Material::weathering above 1: faded,
    # stained in broad dark washes, moss in patches). The tint only greys them a little:
    # auto exposure cancels plain darkening.
    "wall": {"weathering": 1.85, "tint": (0.86, 0.84, 0.78)},
    # Glass with rooms behind it: nobody home. Dark rooms, blinds half down; the glass more
    # mirror than window (2026-12-08, as the modelled kits': tools/apocalypse_kits.akt_glass_decay).
    "glass": {"interiorLitShare": 0.0, "interiorLightBrightness": 0.0, "interiorDaylight": 0.2,
              "interiorBlur": 0.85, "interiorBlindShare": 0.75, "roughness": 0.08, "reflectionStrength": 1.0,
              "interiorTransmission": 0.25, "tint": (0.8, 0.8, 0.76)},
}


# A module part without detail levels (the glass panes) is given its own mesh at every
# level: in the kit city the towers' glass was missing past the layer's level distances
# while their piers still drew (user, 2026-12-03: "floating windows").
NO_LEVELS = re.compile(r'<components:Mesh Mesh\.file="([^"]*)" Mesh\.useLightProbes="false" />')
EVERY_LEVEL = (r'<components:Mesh Mesh.file="\1" Mesh.useLightProbes="false" Mesh.gpuLodSelection="true" '
               r'Mesh.gpuLod1Distance="35" Mesh.gpuLod2Distance="120"><Mesh.lodMeshes><item>\1</item>'
               r'<item>\1</item></Mesh.lodMeshes></components:Mesh>')


def decayed(material):
    kind = "glass" if material.get("interiorEnabled") else "wall"
    out = dict(material)
    for key, value in DECAY[kind].items():
        if key == "tint":
            # Clear tower glass (glassFresnel) keeps its colour: the tint dimmed its reflection
            # (user, 2026-12-10: towers stay highly tinted and reflective, commit 9c7c63eb).
            if material.get("glassFresnel"):
                continue
            out["baseColor"] = [round(c * t, 4) for c, t in zip(material.get("baseColor", [1, 1, 1]), value)]
        else:
            out[key] = value
    return out


def write_copies():
    """The decayed materials and the prefabs using them; returns {source repo path: copy
    repo path} of the materials."""
    materials = {}
    (KITS / "Materials").mkdir(parents=True, exist_ok=True)
    for folder, pattern in MATERIAL_SOURCES:
        for source in sorted(folder.glob(pattern)):
            target = KITS / "Materials" / source.name
            target.write_text(json.dumps(decayed(json.loads(source.read_text(encoding="utf-8"))), indent=4) + "\n",
                              encoding="utf-8", newline="\n")
            materials[source.relative_to(ROOT).as_posix()] = target.relative_to(ROOT).as_posix()
    count = 0
    for prefix, folder in PREFAB_SOURCES.items():
        source_folder = ASSETS / prefix.removeprefix("Assets/")
        (KITS / folder).mkdir(parents=True, exist_ok=True)
        for source in sorted(source_folder.glob("*.prefab")):
            text = source.read_text(encoding="utf-8")
            for old, new in materials.items():
                text = text.replace(f'"{old}"', f'"{new}"')
            if folder == "Modules":
                text = NO_LEVELS.sub(EVERY_LEVEL, text)
            (KITS / folder / source.name).write_text(text, encoding="utf-8", newline="\n")
            count += 1
    count += modelled_kits()
    return materials, count


# Modelled kits (tools/apocalypse_kit_tenement.py and its kind): a manifest of modules,
# each of parts (wall, trim, glass) with their own material and detail levels, standing in
# for the generated modules by name. kit folder under Assets/Apocalypse/Kits -> the prefix
# the kit's module prefabs carry (roof props are shared by the kits and carry none).
MODELLED = {"BrickTenement": "BrickTenement_", "Brownstone": "Brownstone_", "CastIronLoft": "CastIronLoft_",
            "GlassResidential": "GlassResidential_", "GlassTowerContemporary": "GlassTowerContemporary_",
            "GlassTowerModernist": "GlassTowerModernist_", "ConcreteGridTower": "ConcreteGridTower_",
            "PrecastFinTower": "PrecastFinTower_", "SteelDiagridTower": "SteelDiagridTower_",
            "ConcreteFrameMidrise": "ConcreteFrameMidrise_", "ArtDecoTower": "ArtDecoTower_"}
ROOF_PROPS = ("water_tank", "bulkhead", "chimney")


def modelled_kits():
    """Module prefabs from each modelled kit's manifest, over the copies of the generated
    ones: <prefix><module>.prefab holds the opaque parts (wall and trim: two draws),
    <prefix><module>_glass.prefab the glass, as the placements expect them. A module whose
    generated one had no glass (nothing places a _glass prefab for it) keeps its glass in the
    first prefab. Doors are not in them: the manifest's "doors" are placed as their own objects."""
    import woodland_assets as wa
    written = 0
    for kit, prefix in MODELLED.items():
        manifest = KITS / kit / "manifest.json"
        if not manifest.exists():
            continue
        data = json.loads(manifest.read_text(encoding="utf-8"))
        for name, module in data["modules"].items():
            # Each module's own switch distances (tools/lod_policy.py), else the kit's.
            near, far = module.get("lodDistances") or data.get("lodDistances", (35, 120))
            stem = name if name in ROOF_PROPS else prefix + name
            solid, glass = [], []
            for part in module["parts"]:
                levels = part.get("lods") or [part["mesh"], part["mesh"]]
                entry = dict(name=part["part"], mesh=part["mesh"], lods=levels, material=part["material"],
                             lod1=near, lod2=far)
                (glass if part["part"] == "glass" else solid).append(entry)
            separate = (ASSETS / "Buildings" / "CityKitTest" / f"{stem}_glass.prefab").exists()
            if glass and not separate:
                solid, glass = solid + glass, []
                (KITS / "Modules" / f"{stem}_glass.prefab").unlink(missing_ok=True)
            if solid:
                wa.write_prefab(KITS / "Modules" / f"{stem}.prefab", stem, solid)
                written += 1
            if glass:
                wa.write_prefab(KITS / "Modules" / f"{stem}_glass.prefab", f"{stem}_glass", glass)
                written += 1
    return written


def remap(asset):
    for prefix, folder in PREFAB_SOURCES.items():
        if asset.startswith(prefix) and "/" not in asset[len(prefix):]:
            return f"Assets/Apocalypse/Kits/{folder}/{asset[len(prefix):]}"
    return asset


def apply(text):
    """Writes the copies, points the setting's archive and the scene text at them;
    returns the scene text and what was done."""
    materials, prefabs = write_copies()
    header, templates, cells = toa.read(ARCHIVE)
    moved = 0
    for entries in cells.values():
        for index, (layer, placements, exact) in enumerate(entries):
            if any(remap(p[0]) != p[0] for p in placements[:1]) or any(remap(p[0]) != p[0] for p in placements):
                entries[index] = (layer, [(remap(p[0]), *p[1:]) for p in placements], exact)
                moved += len(placements)
    # The layers' templates name prefabs too (objectLods: a prefab's cull distance).
    repointed = json.dumps(templates)
    for prefix, folder in PREFAB_SOURCES.items():
        repointed = re.sub(rf'{re.escape(prefix)}([^"/]+\.prefab)', rf"Assets/Apocalypse/Kits/{folder}/\1", repointed)
    if repointed != json.dumps(templates):
        templates, moved = [tuple(entry) for entry in json.loads(repointed)], max(moved, 1)
    if moved:
        toa.write(ARCHIVE, header["extent"], header["cells_x"], header["cells_y"], header["cell_width"],
                  header["cell_depth"], templates, cells)
    for prefix, folder in PREFAB_SOURCES.items():
        text = re.sub(rf'{re.escape(prefix)}([^"/]+\.prefab)', rf"Assets/Apocalypse/Kits/{folder}/\1", text)
    for old, new in materials.items():
        text = text.replace(old, new)
    # The scene's skyline layers (towers over 60 m: "Skyline buildings" always drawn, "Far
    # skyline" the assembled towers' boxes past its minimum distance) keep their placements
    # packed, their prefab paths inside.
    import city_kit_test
    towers = 0
    for layer in ("Skyline buildings", "Far skyline"):
        at = text.find(f'TerrainObjectLayer.layerName="{layer}"')
        if at < 0:
            continue
        packed = re.compile(r'placementsPacked="([0-9a-f]+)"').search(text, at)
        skyline = [(remap(p[0]), *p[1:]) for p in city_kit_test.unpack_placements(packed.group(1))]
        text = text[:packed.start(1)] + city_kit_test.pack_placements(skyline) + text[packed.end(1):]
        towers += len(skyline)
    return text, (f"{len(materials)} materials, {prefabs} prefabs, {moved} placements and {towers} skyline "
                  f"towers repointed")


if __name__ == "__main__":
    made, copied = write_copies()
    print(f"{len(made)} materials, {copied} prefabs: {KITS.relative_to(ROOT)}")
