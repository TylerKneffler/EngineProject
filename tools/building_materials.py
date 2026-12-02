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
blotches. Materials use block-compressed KTX2 cooked beside the sources
(cook(): BC7 colour, BC5 normal, BC7 occlusion/roughness; 1K for wall sets,
2K facade colour) at about a sixth of the RGBA8 GPU memory.

Usage: python tools/building_materials.py   (writes the textures it lacks; the
materials themselves are written by building_kit.py and build_city_blockout.py
through material_fields()).
"""

import io
import json
import subprocess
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
COOKED = TEXTURES / "Gravel022"   # the gravel's cooked maps (its sources stay with the terrain)
# build/<config> (one build tree per config) or build/Debug/<config> (the debug preset's tree).
TEXTURE_COOK = [ROOT / "build" / tree / "TextureCook.exe"
                for tree in ("Release", "RelWithDebInfo", "Debug/Release", "Debug/RelWithDebInfo")]
# Largest cooked size: wall sets are seen close but repeat every 1.5-4 m (1K
# is ~500-700 texels a metre); the facades' colour keeps 2K for the windows.
WALL_SIZE, FACADE_COLOR_SIZE = 1024, 2048


def ensure_set(name, textures=None, maps=MAPS):
    """The set's maps on disk (downloaded and unpacked when missing), under
    `textures` (default: the buildings' texture folder)."""
    folder = (textures or TEXTURES) / name
    if not all((folder / f"{name}_{kind}.jpg").exists() for kind in maps if kind != "Metalness"):
        url = f"https://ambientcg.com/get?file={name}_2K-JPG.zip"
        request = urllib.request.Request(url, headers={"User-Agent": "engine-asset-tool/1.0"})
        data = urllib.request.urlopen(request, timeout=120).read()
        folder.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for entry in archive.namelist():
                for kind in maps:
                    if entry.endswith(f"_{kind}.jpg"):
                        (folder / f"{name}_{kind}.jpg").write_bytes(archive.read(entry))
    # Facade glass stays dielectric (metallic 0): reflections are dropped by
    # the distance lighting bands past 250 m, where metal windows went black;
    # the colour maps already show the glass. No metalness map is kept.
    (folder / f"{name}_Metalness.jpg").unlink(missing_ok=True)
    return folder


def cook(name, folder, out):
    """Block-compressed KTX2 beside the sources (TextureCook): colour BC7 sRGB,
    normal BC5, and one ORM mask (BC7: R occlusion, G roughness widened by the
    normal map's lost variance per mip, B metal 0), read by both the occlusion
    and the metal/roughness slots. Skipped when newer than its sources."""
    tool = next((path for path in TEXTURE_COOK if path.exists()), None)
    prefix, target = folder / name, out / name
    out.mkdir(parents=True, exist_ok=True)
    facade = name.startswith("Facade")
    ao = Path(f"{prefix}_AmbientOcclusion.jpg")
    jobs = [
        ([f"{prefix}_Color.jpg"], f"{target}_Color.ktx2",
         ["--usage", "color", "--max-size", str(FACADE_COLOR_SIZE if facade else WALL_SIZE)]),
        ([f"{prefix}_NormalGL.jpg"], f"{target}_Normal.ktx2",
         ["--usage", "normal", "--max-size", str(WALL_SIZE)]),
        ([str(ao) if ao.exists() else None, f"{prefix}_Roughness.jpg", f"{prefix}_NormalGL.jpg"],
         f"{target}_ORM.ktx2", None),
    ]
    for sources, output, options in jobs:
        sources_present = [source for source in sources if source]
        if Path(output).exists() and all(Path(output).stat().st_mtime >= Path(source).stat().st_mtime
                                         for source in sources_present):
            continue
        if tool is None:
            raise SystemExit("TextureCook is not built (cmake --build build --config Release --target TextureCook)")
        if options is None:   # ORM
            command = [str(tool), "--max-size", str(WALL_SIZE), "--orm", sources[0] or "-", sources[1], "-",
                       "--toksvig", sources[2], output]
        else:
            command = [str(tool), *options, sources[0], output]
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    return {"color": f"{target}_Color.ktx2", "normal": f"{target}_Normal.ktx2", "orm": f"{target}_ORM.ktx2",
            "occlusion": ao.exists()}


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
        folder, metres, out = GRAVEL, scale or 3.0, COOKED
    else:
        folder, metres = ensure_set(name), scale or SETS[name]
        out = folder
    prefix = folder / name
    cooked = cook(name, folder, out)
    fields = {
        "baseColorTexture": asset(cooked["color"]),
        "normalTexture": asset(cooked["normal"]),
        "metallicRoughnessTexture": asset(cooked["orm"]),
        "triplanarScale": metres,
        "weathering": weathering,
        # Distance mip bias (Material | Texture LOD): from 0 at 40 m to 1.5 at
        # 200 m. Window grids and mortar lines near the pixel size shimmered
        # under the TAA jitter (aerial flicker 0.13 -> 0.07 % with a flat +1).
        "overrideTextureLod": True,
        "textureLodEnabled": True,
        "textureLodNearDistance": 40.0,
        "textureLodFarDistance": 200.0,
        "textureLodMipBias": 1.5,
        "metallic": 0,
        "roughness": 1.0,
    }
    if cooked["occlusion"]:
        fields["occlusionTexture"] = asset(cooked["orm"])
    if detail:
        mean = mean_linear_color(f"{prefix}_Color.jpg")
        fields["baseColorTextureTint"] = [round(float(1.0 / max(c, 0.02)), 4) for c in mean]
        fields["vertexAlphaMasksTextures"] = True
    return fields


# Curb stones (RoadCurbs.material): grey concrete at about a stone's length a
# repeat. Their own material: the blockout's concrete is a curtain-wall facade
# texture at 28.8 m, which put window frames on the curbs (2026-12-02).
CURB_MATERIAL = ASSETS / "City" / "Manhattan" / "Materials" / "curb_concrete.material"


def write_curb_material():
    import woodland_assets as wa
    return wa.write_material(CURB_MATERIAL, baseColor=[0.85, 0.85, 0.82], useVertexColors=False,
                             doubleSided=False, **material_fields("Concrete031", detail=False, weathering=0.3,
                                                                  scale=1.2))


def main():
    for name in [*SETS, "Gravel022"]:
        fields = material_fields(name, detail=not name.startswith("Facade"))
        print(name, fields["baseColorTexture"])
    print("curbs", write_curb_material())


if __name__ == "__main__":
    main()
