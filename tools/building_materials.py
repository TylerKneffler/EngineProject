"""Textured building materials (CC0 PBR sets) for the city's buildings.

Texture sets are ambientCG (CC0 1.0, https://ambientcg.com), 2K JPG, kept under
Engine/Core/Assets/Textures/Buildings/PBR/<set>/ as <set>_Color, _NormalGL,
_Roughness, _AmbientOcclusion (where the set has one) and, for sets with a
metalness map, none: facades stay dielectric (see ensure_set). Missing sets
are downloaded once.

Materials map them in world space (Material::triplanarScale, metres per
repeat), so every face of every building shares one real-world texel size and
no mesh needs an unwrap:

- Facade sets (whole facades with windows) on the blockout boxes: the texture's
  own colours.
- Wall sets (brick, ashlar, concrete) on the kit modules as detail: the base
  colour texture is divided by its mean colour (baseColorTextureTint), so the
  vertex colour keeps each building's tone and the texture adds the pattern
  (mortar, joints, pores), its relief and roughness. Vertex alpha masks it
  (Material::vertexAlphaMasksTextures): wall bodies 1, trims and frames 0.

Both add weathering (Material::weathering): world-space rain streaks and
blotches.

Usage: python tools/building_materials.py   (writes the textures it lacks; the
materials themselves are written by building_kit.py and build_city_blockout.py
through material_fields()).
"""

import io
import json
import urllib.request
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TEXTURES = ASSETS / "Textures" / "Buildings" / "PBR"

# set: metres per repeat (measured from the texture: brick courses of 7.5 cm,
# facade storeys of about 3.5 m).
SETS = {
    "Bricks005": 1.5,      # red brick, ~20 courses
    "Bricks113A": 2.0,     # squared stone (ashlar), brownstone walls
    "Concrete048": 2.0,    # smooth beige concrete (precast, limestone-like)
    "Concrete031": 4.0,    # grey board-formed concrete
    "Facade020A": 21.0,    # brick piers and bands, 6 storeys x 6 bays
    "Facade019A": 21.0,    # grey stone piers and bands, 6 storeys
    "Facade006": 28.8,     # white-framed glass curtain wall, 8 storeys
    "Facade001": 28.8,     # dark glass curtain wall, 8 storeys
}
# The terrain's gravel (already in the repository) for flat roofs.
GRAVEL = ASSETS / "Textures" / "Terrain" / "PBR" / "Gravel022"
MAPS = ("Color", "NormalGL", "Roughness", "AmbientOcclusion", "Metalness")


def ensure_set(name):
    """The set's maps on disk (downloaded and unpacked when missing)."""
    folder = TEXTURES / name
    if not (folder / f"{name}_Color.jpg").exists():
        url = f"https://ambientcg.com/get?file={name}_2K-JPG.zip"
        request = urllib.request.Request(url, headers={"User-Agent": "engine-asset-tool/1.0"})
        data = urllib.request.urlopen(request, timeout=120).read()
        folder.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for entry in archive.namelist():
                for kind in MAPS:
                    if entry.endswith(f"_{kind}.jpg"):
                        (folder / f"{name}_{kind}.jpg").write_bytes(archive.read(entry))
    # Facade glass stays dielectric (metallic 0): reflections are dropped by
    # the distance lighting bands past 250 m, where metal windows went black;
    # the colour maps already show the glass. No metalness map is kept.
    (folder / f"{name}_Metalness.jpg").unlink(missing_ok=True)
    return folder


def mean_linear_color(path):
    """Mean linear colour of an sRGB image (what the shader multiplies)."""
    image = np.asarray(Image.open(path).convert("RGB").resize((256, 256)), dtype=np.float64) / 255.0
    linear = np.where(image <= 0.04045, image / 12.92, ((image + 0.055) / 1.055) ** 2.4)
    return linear.reshape(-1, 3).mean(axis=0)


def asset(path):
    return "Assets/" + Path(path).resolve().relative_to(ASSETS.resolve()).as_posix()


def material_fields(name, detail, weathering=0.5, scale=None):
    """Material file fields for a set. detail: the texture divided by its mean
    colour (the vertex colour keeps the tone) and masked by vertex alpha."""
    if name == "Gravel022":
        folder, metres = GRAVEL, scale or 3.0
    else:
        folder, metres = ensure_set(name), scale or SETS[name]
    prefix = folder / name
    fields = {
        "baseColorTexture": asset(f"{prefix}_Color.jpg"),
        "normalTexture": asset(f"{prefix}_NormalGL.jpg"),
        "triplanarScale": metres,
        "weathering": weathering,
        "metallic": 0,
        "roughness": 1.0,
    }
    fields["metallicRoughnessTexture"] = asset(f"{prefix}_Roughness.jpg")
    if Path(f"{prefix}_AmbientOcclusion.jpg").exists():
        fields["occlusionTexture"] = asset(f"{prefix}_AmbientOcclusion.jpg")
    if detail:
        mean = mean_linear_color(f"{prefix}_Color.jpg")
        fields["baseColorTextureTint"] = [round(float(1.0 / max(c, 0.02)), 4) for c in mean]
        fields["vertexAlphaMasksTextures"] = True
    return fields


def main():
    for name in SETS:
        folder = ensure_set(name)
        print(name, sorted(p.name for p in folder.iterdir()))
    print(json.dumps(material_fields("Bricks005", detail=True), indent=2))


if __name__ == "__main__":
    main()
