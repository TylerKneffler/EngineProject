"""The abandoned city's ground (.md/apocalypse_notes.md, phase 4): the setting's own
materials for the paved terrain layers and the curbs, decayed, so the intact city keeps
its own.

Writes under Engine/Core/Assets/Apocalypse
  Terrain/Materials/terrain_asphalt.material    the roadbeds: cracked, sun-bleached asphalt
                                                (Asphalt021), tiled like any ground layer
  Terrain/Materials/terrain_concrete.material   the sidewalks and plazas: the city's concrete
                                                flags (PavingStones112, the same 7.6 m repeat
                                                on the city frame's axes, so the joints stay
                                                where they are) with the colour map stained:
                                                grime in blotches, soil and moss along the
                                                joints and cracks (stain())
  Terrain/Materials/curb_concrete.material      the city's curb stones, grimier and darker
                                                (its textures stay the city's, shared)
  Textures/Terrain/<Set>/<Set>_{Color,Normal,ORM,Height}.ktx2
                                                the layers' cooked maps (TextureCook: BC7
                                                colour, BC5 normal, BC7 occlusion/roughness,
                                                BC4 height)
Texture sets are ambientCG (CC0 1.0, https://ambientcg.com), 2K JPG, downloaded once into
.local/apocalypse/ground/sources (ignored by git; kept between runs). Both layers take a
strong lush tint (Material::lushTint): where the terrain's lushness is painted, asphalt
turns to weeds and concrete to moss. Every value is an ordinary Material property,
editable in the copies in the editor (a rebuild writes them again from the tables here).

apply(scene text) writes them and points the scene's paint layers
(TerrainManager.terrainLayers) and curbs (RoadCurbs.material) at them;
tools/build_apocalypse_city.py calls it.

Usage: python tools/apocalypse_ground.py   (writes the textures and materials only)
"""

import json
import re
import subprocess
import sys
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import building_materials   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
MATERIALS = ASSETS / "Apocalypse" / "Terrain" / "Materials"
TEXTURES = ASSETS / "Apocalypse" / "Textures" / "Terrain"
SOURCES = ROOT / ".local" / "apocalypse" / "ground" / "sources"
CITY_MATERIALS = ASSETS / "City" / "Manhattan" / "Materials"
MAPS = ("Color", "NormalGL", "Roughness", "AmbientOcclusion", "Displacement")
LAYER_REPEAT = 2.0              # the city's TerrainManager.layerRepeatMetres: what terrainUvScale divides

# Asphalt: alligator cracking with dirt in the cracks, grey from years of sun. The photo
# is about 3.5 m across (cells of 15-25 cm). No rectangular patches or lane lines: ground
# layers are sampled twice, turned and offset, to hide their repeats, which would cut them.
ASPHALT_SET, ASPHALT_REPEAT, ASPHALT_SIZE = "Asphalt021", 3.5, 1024
ASPHALT_TINT = (0.94, 0.93, 0.9)        # a little darker and dustier than the photo
WEED_COLOR = (0.075, 0.13, 0.035)       # asphalt at full lushness (the city's: 0.11 0.15 0.055)
# Concrete: the city's flags (tools/city_streets.py PAVING_SET, PAVING_REPEAT: five 1.52 m
# flags across a repeat), cooked at 2K since a repeat spans 7.6 m.
PAVING_SET, PAVING_REPEAT, PAVING_SIZE = "PavingStones112", 7.6, 2048
MOSS_COLOR = (0.085, 0.14, 0.045)       # concrete at full lushness (the city's: 0.22 0.27 0.15)

# stain(): sRGB colours and amounts.
STAIN_SEED = 112
GRIME_COLOR = (0.62, 0.57, 0.49)        # multiplied in where the grime is full
GRIME_AMOUNT = 0.7
GRIME_BLOTCH = 3                        # blotches no longer than a repeat / this (2.5 m)
SOIL_COLOR = (0.23, 0.2, 0.15)          # in the joints and cracks
MOSS_STAIN = (0.19, 0.25, 0.11)         # ...and where moss took them
JOINT_SPREAD = 26.0                     # texels (of 2048) the soil creeps out of a joint
FADE = (0.93, 0.92, 0.9)                # the whole surface, a little duller

# Curbs: the city's material with these changed (Material::weathering above 1 adds decay).
CURB = {"weathering": 1.6, "tint": (0.8, 0.78, 0.72)}

CITY_CONCRETE = "Assets/City/Manhattan/Materials/terrain_concrete.material"
CITY_ASPHALT = "Assets/City/Manhattan/Materials/terrain_asphalt.material"
CITY_CURB = "Engine/Core/Assets/City/Manhattan/Materials/curb_concrete.material"
# The scene's references: the city's material -> the setting's.
LAYERS = {CITY_CONCRETE: "Assets/Apocalypse/Terrain/Materials/terrain_concrete.material",
          CITY_ASPHALT: "Assets/Apocalypse/Terrain/Materials/terrain_asphalt.material"}
CURBS = {CITY_CURB: "Engine/Core/Assets/Apocalypse/Terrain/Materials/curb_concrete.material"}


def tiling_noise(rng, size, shortest, longest, falloff=1.5):
    """Noise that tiles, 0..1 (about half above 0.5): features between `shortest` and
    `longest` texels, the larger the stronger."""
    fx, fy = np.fft.fftfreq(size)[:, None], np.fft.fftfreq(size)[None, :]
    frequency = np.hypot(fx, fy)
    keep = (frequency >= 1.0 / longest) & (frequency <= 1.0 / shortest)
    spectrum = (rng.standard_normal((size, size)) + 1j * rng.standard_normal((size, size)))
    spectrum = np.where(keep, spectrum / np.maximum(frequency, 1e-6) ** falloff, 0.0)
    field = np.fft.ifft2(spectrum).real
    return np.clip(0.5 + field / (4.0 * field.std()), 0.0, 1.0)


def tiling_blur(field, sigma):
    """Gaussian blur that wraps at the edges."""
    size = field.shape[0]
    fx, fy = np.fft.fftfreq(size)[:, None], np.fft.fftfreq(size)[None, :]
    return np.fft.ifft2(np.fft.fft2(field) * np.exp(-2.0 * (np.pi * sigma) ** 2 * (fx * fx + fy * fy))).real


def smoothstep(low, high, value):
    t = np.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def stain(color_path, height_path, out_path):
    """The paving's colour map after years without a sweeper, written to out_path:
    soil in the joints and cracks (the height map's narrow low places) creeping onto the
    flags, moss over part of it, and grime in blotches. Tiles like its source; the same
    result every run (STAIN_SEED)."""
    color = np.asarray(Image.open(color_path).convert("RGB"), dtype=np.float64) / 255.0
    size = color.shape[0]
    height = np.asarray(Image.open(height_path).convert("L").resize((size, size)), dtype=np.float64) / 255.0
    texel = size / 2048.0
    rng = np.random.default_rng(STAIN_SEED)
    # Joints and cracks: lower than their surroundings.
    low = tiling_blur(height, 24.0 * texel) - height
    joints = smoothstep(0.035, 0.11, low)
    creep = tiling_blur(joints, JOINT_SPREAD * texel)
    creep = creep / max(float(np.percentile(creep, 99.5)), 1e-6)
    ragged = tiling_noise(rng, size, 6 * texel, 160 * texel)
    soil = np.clip(joints + smoothstep(0.1, 0.75, creep * (0.2 + 1.6 * ragged)), 0.0, 1.0)
    moss = smoothstep(0.45, 0.62, tiling_noise(rng, size, 40 * texel, size / 4))
    grime = smoothstep(0.3, 0.9, tiling_noise(rng, size, 10 * texel, size / GRIME_BLOTCH, falloff=1.8))
    speckle = tiling_noise(rng, size, 2 * texel, 12 * texel, falloff=0.5)
    out = color * np.asarray(FADE)
    out *= 1.0 - (GRIME_AMOUNT * grime * (0.75 + 0.5 * speckle))[..., None] * (1.0 - np.asarray(GRIME_COLOR))
    dirt = np.asarray(SOIL_COLOR) + moss[..., None] * (np.asarray(MOSS_STAIN) - np.asarray(SOIL_COLOR))
    dirt = dirt * (0.7 + 0.6 * speckle[..., None])
    out += (0.9 * soil)[..., None] * (dirt - out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    Image.fromarray((np.clip(out, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)).save(out_path)
    return out_path


def newer(output, sources):
    return Path(output).exists() and all(Path(output).stat().st_mtime >= Path(s).stat().st_mtime for s in sources)


def cook(name, size, color=None):
    """The set's cooked maps under TEXTURES/<name> (downloaded when its sources are
    missing; cooked when older than them): {kind: asset path}. `color` replaces the set's
    colour map."""
    folder = building_materials.ensure_set(name, SOURCES, MAPS)
    prefix, out = folder / name, TEXTURES / name
    out.mkdir(parents=True, exist_ok=True)
    color = color or f"{prefix}_Color.jpg"
    limit = ["--max-size", str(size)]
    jobs = {
        "Color": ([color], ["--usage", "color", *limit, str(color)]),
        "Normal": ([f"{prefix}_NormalGL.jpg"], ["--usage", "normal", *limit, f"{prefix}_NormalGL.jpg"]),
        # R occlusion, G roughness (widened by the normal map's lost variance per mip), B metal 0.
        "ORM": ([f"{prefix}_{kind}.jpg" for kind in ("AmbientOcclusion", "Roughness", "NormalGL")],
                [*limit, "--orm", f"{prefix}_AmbientOcclusion.jpg", f"{prefix}_Roughness.jpg", "-",
                 "--toksvig", f"{prefix}_NormalGL.jpg"]),
        "Height": ([f"{prefix}_Displacement.jpg"], ["--usage", "height", *limit, f"{prefix}_Displacement.jpg"]),
    }
    cooked = {}
    for kind, (sources, arguments) in jobs.items():
        output = out / f"{name}_{kind}.ktx2"
        if not newer(output, sources):
            tool = next((path for path in building_materials.TEXTURE_COOK if path.exists()), None)
            if tool is None:
                raise SystemExit("TextureCook is not built (cmake --build build --config Release --target TextureCook)")
            subprocess.run([str(tool), *arguments, str(output)], check=True, stdout=subprocess.DEVNULL)
        cooked[kind] = building_materials.asset(output)
    return cooked, folder


def lush_tint(target, mean):
    """Material::lushTint that turns a layer of this mean colour into `target`."""
    return [round(min(t / max(c, 1e-4), 4.0), 3) for t, c in zip(target, mean)]


def write(path, fields):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(fields, indent=4) + "\n", encoding="utf-8", newline="\n")
    return path.relative_to(ROOT).as_posix()


def layer_material(cooked, mean, tint, lush, repeat, **fields):
    """A paint layer's material as tools/city_streets.py write_materials() builds the
    city's: the layer shows its textures (times baseColorTextureTint, which the terrain
    bakes into the layer), and terrainMacroColor is their mean, the layer's colour in the
    distance."""
    mean = [round(float(c * t), 4) for c, t in zip(mean, tint)]
    return {"version": 1, "baseColor": [1.0, 1.0, 1.0], "baseColorTextureTint": list(tint),
            "specularModel": "MetallicRoughness", "metallic": 0, "roughness": 1.0, "castsShadows": True,
            "doubleSided": False, "normalScale": 1, "terrainMacroColor": mean,
            "lushTint": lush_tint(lush, mean), "lushStrength": 1.0,
            "baseColorTexture": cooked["Color"], "normalTexture": cooked["Normal"],
            "metallicRoughnessTexture": cooked["ORM"], "occlusionTexture": cooked["ORM"],
            "heightTexture": cooked["Height"], "terrainUvScale": round(LAYER_REPEAT / repeat, 4), **fields}


def write_materials():
    """The textures and the three materials; returns what was written, a line each."""
    lines = []
    cooked, folder = cook(ASPHALT_SET, ASPHALT_SIZE)
    mean = building_materials.mean_linear_color(folder / f"{ASPHALT_SET}_Color.jpg")
    material = layer_material(cooked, mean, ASPHALT_TINT, WEED_COLOR, ASPHALT_REPEAT,
                              terrainHeightBlendStrength=0.3, heightScale=0.004)
    lines.append(f"{write(MATERIALS / 'terrain_asphalt.material', material)}: {ASPHALT_SET}, "
                 f"{ASPHALT_REPEAT:g} m a repeat, mean {material['terrainMacroColor']}, lush {material['lushTint']}")

    source = SOURCES / PAVING_SET
    building_materials.ensure_set(PAVING_SET, SOURCES, MAPS)
    stained = source / f"{PAVING_SET}_ColorStained.png"
    inputs = [source / f"{PAVING_SET}_Color.jpg", source / f"{PAVING_SET}_Displacement.jpg", Path(__file__)]
    if not newer(stained, inputs):
        stain(inputs[0], inputs[1], stained)
    cooked, _ = cook(PAVING_SET, PAVING_SIZE, color=stained)
    mean = building_materials.mean_linear_color(stained)
    material = layer_material(cooked, mean, (1.0, 1.0, 1.0), MOSS_COLOR, PAVING_REPEAT,
                              terrainHeightBlendStrength=0.3, heightScale=0.004, terrainRegularTiling=True)
    lines.append(f"{write(MATERIALS / 'terrain_concrete.material', material)}: {PAVING_SET} stained, "
                 f"{PAVING_REPEAT:g} m a repeat, mean {material['terrainMacroColor']}, lush {material['lushTint']}")

    curb = json.loads((CITY_MATERIALS / "curb_concrete.material").read_text(encoding="utf-8"))
    curb["baseColor"] = [round(c * t, 4) for c, t in zip(curb.get("baseColor", [1, 1, 1]), CURB["tint"])]
    curb["weathering"] = CURB["weathering"]
    lines.append(f"{write(MATERIALS / 'curb_concrete.material', curb)}: the city's, weathering "
                 f"{CURB['weathering']:g}")
    return lines


def swap(text, attribute, table, where, others=False):
    """Points attribute="<a key of table>" at the table's value; returns the text and how
    many were changed. Each pair must be there (either side), and unless `others`, every
    value of the attribute must be one of the table's."""
    seen = dict.fromkeys(table, 0)
    back = {new: old for old, new in table.items()}
    changed = 0

    def replace(match):
        nonlocal changed
        value = match.group(2)
        if value not in table and value not in back:
            assert others, f'{where}: unexpected {attribute}="{value}"'
            return match.group(0)
        seen[back.get(value, value)] += 1
        changed += value in table
        return f'{match.group(1)}"{table.get(value, value)}"'

    text = re.sub(rf'(\b{re.escape(attribute)}=)"([^"]*)"', replace, text)
    missing = [old for old, count in seen.items() if not count]
    assert not missing, f"{where}: no {attribute} on {missing}"
    return text, changed


def apply(text):
    """Writes the materials and points the scene text's paint layers and curbs at them
    (a text already pointing at them is left as it is); returns the scene text and what
    was done."""
    write_materials()
    start = text.index("<TerrainManager.terrainLayers>")
    end = text.index("</TerrainManager.terrainLayers>", start)
    assert text.find("<TerrainManager.terrainLayers>", end) < 0, "more than one TerrainManager"
    # The other layers (river bed, grass, soil) stay the shared ones.
    block, layers = swap(text[start:end], "material", LAYERS, "TerrainManager.terrainLayers", others=True)
    text = text[:start] + block + text[end:]
    text, curbs = swap(text, "RoadCurbs.material", CURBS, "RoadCurbs")
    for old in (*LAYERS, *CURBS):
        assert f'"{old}"' not in text, f"{old} is still referenced"
    return text, (f"{layers} paint layers and {curbs} curb materials repointed" if layers or curbs
                  else "paint layers and curbs already the setting's")


if __name__ == "__main__":
    for line in write_materials():
        print(line)
