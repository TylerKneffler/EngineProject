"""The modelled brick tenement kit (abandoned-city setting, .md/apocalypse_notes.md phase 3).

The city's facade kits are generated blockouts (tools/building_kit.py). This tool builds the
modelled replacement of the first one, the brick tenement walk-up, on the same grid, frame and
module file names, so its pieces swap in by name:

  references   reference photos (Wikimedia Commons) into .local/reference-images/buildings/tenement/
  textures     the kit's trim sheet (CC0 ambientCG sets laid out as strips) cooked to KTX2
  materials    the kit's materials (brick wall, trim sheet, glass)
  model        tools/blender/kit_tenement.py in headless Blender: models every module, exports the
               engine meshes (three levels, wall / trim / glass parts) and the manifest
  verify       assembles sample buildings in Blender from the exported meshes and renders them
               (and the generated kit's same building, for a before/after)

Outputs: Engine/Core/Assets/Apocalypse/Kits/BrickTenement/ (Modules, Materials, Textures,
manifest.json, ATTRIBUTION.md); the .blend and renders under .local/apocalypse/kit_tenement/.

  compare      each view's reference photo beside the two renders (.local/.../compare)
  doors        the door leaves every modelled kit's manifest asks for ("doors" of its modules),
               modelled in Blender (tools/blender/kit_doors.py) as their own prefabs with a box
               collider: Engine/Core/Assets/Apocalypse/Kits/Doors/
  kitjson      the kit's kit.json for the engine's BuildingAssembly (the generated kit's, its
               modules pointed at the modelled meshes, with their trim, glass, levels and doors)
  farcards     the window and ground modules' far cards (their last distance level): each module
               rendered straight on in Blender as surface colour, alpha 0 through its glass and
               openings, packed into one atlas (one masked material); a one-quad card mesh per
               module, its trim hidden at that level (kit.json "lods", "lodMaterials"). Runs from
               the shipped textures, without the kit's .local sources

Usage: python tools/apocalypse_kit_tenement.py [references] [textures] [materials] [model] [verify] [compare]
                                               [doors] [kitjson] [farcards]
       (no arguments: textures, materials, model, doors, kitjson, verify, compare)
       verify-modelled / verify-generated render one kit; shots=a_front,a_window picks views;
       level=1 or level=2 shows the modelled kit's far levels.
"""

import io
import json
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image

import woodland_assets as wa

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Engine" / "Core" / "Assets"
OUT = ASSETS / "Apocalypse" / "Kits" / "BrickTenement"
WORK = ROOT / ".local" / "apocalypse" / "kit_tenement"
REFERENCES = ROOT / ".local" / "reference-images" / "buildings" / "tenement"
GENERATED = ASSETS / "Buildings" / "Kits" / "BrickTenement"
BRICK = ASSETS / "Textures" / "Buildings" / "PBR" / "Bricks005"
SCRIPT = ROOT / "tools" / "blender" / "kit_tenement.py"
DOORS_SCRIPT = ROOT / "tools" / "blender" / "kit_doors.py"
KITS = ASSETS / "Apocalypse" / "Kits"
DOORS = KITS / "Doors"
BLENDER = [Path(r"C:\Program Files\Blender Foundation\Blender 5.2\blender.exe"),
           Path(r"C:\Program Files\Blender Foundation\Blender 4.2\blender.exe"),
           # Any other install, newest first (the dev laptop has 4.5).
           *sorted(Path(r"C:\Program Files\Blender Foundation").glob("Blender */blender.exe"), reverse=True,
                   key=lambda path: [int(part) for part in path.parent.name.split()[1].split(".")])]
TEXTURE_COOK = [ROOT / "build" / tree / "TextureCook.exe"
                for tree in ("Release", "RelWithDebInfo", "Debug/Release", "Debug/RelWithDebInfo")]

# --- references ---------------------------------------------------------------------------

# (file name here, Commons title, what it is looked at for)
REFERENCE_FILES = [
    ("facade_97_orchard_front.jpg", "File:97 Orchard Street Front.jpg",
     "whole facade straight on: 5 floors, 4 bays, shops at the ground floor, fire escape, cornice"),
    ("facade_13th_street_tenements.jpg", "File:13th Street Tenements (54515745873).jpg",
     "a row of walk-ups: bay rhythm, lintels and sills, fire escapes, cornices"),
    ("facade_first_avenue_tenements.jpg", "File:First Avenue Tenements (51267903645).jpg",
     "avenue fronts with shops under apartments"),
    ("facade_st_marks_96_98.jpg", "File:96 and 98 St. Mark's Place, NYC.jpg",
     "two tenements straight on: stoops, entrances, fire escapes, bracketed cornices"),
    ("facade_standard_east_village.jpg", "File:Standard East Village (10397107346).jpg",
     "an East Village walk-up, three-quarter"),
    ("facade_fire_escapes_manhattan_cc0.jpg",
     "File:Brick Tenement Buildings with Wrought-Iron Fire Escapes in Manhattan, New York City.jpg",
     "brick colour and bond, fire escapes across fronts"),
    ("facade_lower_manhattan_mv0003.jpg",
     "File:Brick Apartment Buildings With Fire Escapes in Lower Manhattan, New York City (MV-NYC-0003).jpg",
     "fire escape balconies and stairs seen from below; window surrounds"),
    ("fire_escape_west_10th.jpg", "File:Fire escape, West 10th Street, Greenwich Village, NYC.jpg",
     "fire escape close: balcony, railing bars, stair, drop ladder"),
    ("fire_escape_nyc_17041724829.jpg", "File:NYC fire escape (17041724829).jpg",
     "fire escape close: bar sizes, brackets"),
    ("fire_escape_harlem.jpg", "File:Harlem Fire Escape (4593626520).jpg",
     "fire escape and windows close"),
    ("detail_341_e48_entrance_cornice.jpg",
     "File:341 EAST FORTY-EIGHTH STREET (TENEMENT HOUSE ) DETAIL OF ENTRANCE CORNICE AND FIRE ESCAPE - United Nations "
     "Vicinity Area Study, Second Avenue, East Forty-first, East Forty-third HABS NY,31-NEYO,152-29.tif",
     "HABS detail: entrance, cornice, fire escape of a tenement"),
    ("facade_w44_hells_kitchen.jpg", "File:W 44 St Apr 2022 07.jpg", "Hell's Kitchen walk-ups"),
    ("facade_physical_graffiti.jpg", "File:Physical Graffiti.jpg",
     "96-98 St. Mark's Place: entrances up steps, basement shops, lintels with keystones"),
    ("facade_tenement_museum_cc.jpg", "File:The Tenement Museum (51624759160).jpg",
     "97 Orchard street level: shopfronts, entrance stoop, ironwork"),
]


def commons(params):
    url = "https://commons.wikimedia.org/w/api.php?" + urllib.parse.urlencode(params)
    return json.loads(download(url))


def download(url, agent="asset-fetch/1.0", tries=6):
    """The bytes at url; waits and tries again when the server asks to slow down."""
    for attempt in range(tries):
        try:
            request = urllib.request.Request(url, headers={"User-Agent": agent})
            return urllib.request.urlopen(request, timeout=180).read()
        except urllib.error.HTTPError as error:
            if error.code not in (429, 503) or attempt == tries - 1:
                raise
            time.sleep(20.0 * (attempt + 1))


def fetch_references(extra=()):
    """Downloads the reference photos (1280 wide) and writes sources.md. Looked at only:
    nothing of them goes into an asset."""
    REFERENCES.mkdir(parents=True, exist_ok=True)
    listing = REFERENCES / "sources.json"
    known = json.loads(listing.read_text(encoding="utf-8")) if listing.exists() else {}
    for name, title, what in [*REFERENCE_FILES, *extra]:
        target = REFERENCES / name
        if target.exists() and name in known:
            continue
        data = commons({"action": "query", "titles": title, "prop": "imageinfo",
                        "iiprop": "url|size|extmetadata", "iiurlwidth": 1280, "format": "json"})
        page = next(iter(data["query"]["pages"].values()))
        if "imageinfo" not in page:
            print("missing on Commons:", title)
            continue
        info = page["imageinfo"][0]
        meta = info.get("extmetadata", {})
        target.write_bytes(download(info.get("thumburl") or info["url"]))
        artist = meta.get("Artist", {}).get("value", "")
        known[name] = {"title": title, "page": info.get("descriptionurl", ""),
                       "licence": meta.get("LicenseShortName", {}).get("value", "?"),
                       "author": strip_tags(artist), "what": what}
        print("reference", name)
        time.sleep(2.0)
    listing.write_text(json.dumps(known, indent=1) + "\n", encoding="utf-8")
    lines = ["# Brick tenement walk-up: reference photos", "",
             "Looked at for proportions and details only; nothing here is copied into an asset.",
             "From Wikimedia Commons (1280 px wide copies). Notes on what they show are in `notes.md`.", "",
             "| File | Shows | Author | Licence | Source |", "|---|---|---|---|---|"]
    for name, entry in sorted(known.items()):
        lines.append(f"| {name} | {entry['what']} | {entry['author'][:60]} | {entry['licence']} | "
                     f"[{entry['title'][5:60]}]({entry['page']}) |")
    (REFERENCES / "sources.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def strip_tags(text):
    out, depth = [], 0
    for ch in text:
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth = max(0, depth - 1)
        elif depth == 0:
            out.append(ch)
    return " ".join("".join(out).split())


# --- the trim sheet ------------------------------------------------------------------------------

# One 2048 x 2048 sheet of strips that tile along u (2.56 m a repeat, 800 px a metre): trims are
# long and narrow, so each face takes a band of its strip, running along its length. The colour is
# neutral (each strip divided by its mean, stored at 0.5): the vertex colour is the tone, so one
# sheet serves every paint and stone colour and the kit's colour variants are vertex colours.
SHEET = {"size": 2048, "pixelsPerMetre": 800, "margin": 6,
         "strips": {"stone": [0, 512], "wood": [512, 448], "metal": [960, 448], "iron": [1408, 256],
                    "planks": [1664, 384]}}
# strip: (ambientCG set, first source row, treatment)
SHEET_SOURCES = {
    "stone": ("Concrete034", 300, "neutral"),       # fine-grained, stained stone: brownstone trims, steps
    "wood": ("PaintedWood005", 500, "neutral"),     # cracked paint on wood: sashes, frames, doors, shopfronts
    "metal": ("PaintedMetal006", 200, "rusted"),    # paint flaking to rust: cornice, pilasters, gates
    "iron": ("Rust004", 900, "iron"),               # rusted iron: fire escapes, railings
    "planks": ("Planks012", 100, "neutral"),        # weathered boards: water tank staves
}
SETS_URL = "https://ambientcg.com/get?file={name}_2K-JPG.zip"
RUST = np.array([0.42, 0.17, 0.09])   # rust in the neutral sheet (x 2 x a mid paint tone = rust's own colour)


def ensure_set(name):
    folder = WORK / "acg" / name
    if not (folder / f"{name}_Color.jpg").exists():
        data = download(SETS_URL.format(name=name))
        folder.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for entry in archive.namelist():
                for kind in ("Color", "NormalGL", "Roughness", "AmbientOcclusion"):
                    if entry.endswith(f"_{kind}.jpg"):
                        (folder / f"{name}_{kind}.jpg").write_bytes(archive.read(entry))
    return folder


def band(folder, name, kind, first, height, mode):
    path = folder / f"{name}_{kind}.jpg"
    if not path.exists():
        return None
    image = Image.open(path).convert(mode)
    if image.size != (2048, 2048):
        image = image.resize((2048, 2048), Image.LANCZOS)
    pixels = np.asarray(image, dtype=np.float64) / 255.0
    rows = (np.arange(height) + first) % 2048
    return pixels[rows]


def build_sheet():
    """The sheet's colour, normal, roughness and occlusion images (WORK/sheet) and its KTX2 maps."""
    size = SHEET["size"]
    colour = np.zeros((size, size, 3))
    normal = np.zeros((size, size, 3))
    rough = np.zeros((size, size))
    occlusion = np.ones((size, size))
    for strip, (top, height) in SHEET["strips"].items():
        name, first, treatment = SHEET_SOURCES[strip]
        folder = ensure_set(name)
        linear = wa.srgb_to_linear(band(folder, name, "Color", first, height, "RGB"))
        luminance = linear @ np.array([0.2126, 0.7152, 0.0722])
        if treatment == "rusted":
            # Paint to neutral grey, the rust through it kept as rust.
            r, b = linear[..., 0], linear[..., 2]
            mask = np.clip(((r - b) / (r + b + 1e-3)) / 0.25, 0.0, 1.0)
            mask = mask * mask * (3 - 2 * mask) * 0.8
            paint = luminance / max(float((luminance * (1 - mask)).sum() / max((1 - mask).sum(), 1.0)), 1e-3) * 0.5
            rust = RUST[None, None, :] * (luminance / max(float((luminance * mask).sum() / max(mask.sum(), 1.0)),
                                                          1e-3))[..., None]
            out = paint[..., None] * (1 - mask[..., None]) + rust * mask[..., None]
        elif treatment == "iron":
            out = (luminance / luminance.mean() * 0.5)[..., None] * np.array([1.22, 0.96, 0.78])[None, None, :]
        else:
            out = linear / linear.reshape(-1, 3).mean(axis=0)[None, None, :] * 0.5
        colour[top:top + height] = np.clip(out, 0.0, 1.0)
        normal[top:top + height] = band(folder, name, "NormalGL", first, height, "RGB")
        rough[top:top + height] = band(folder, name, "Roughness", first, height, "L")
        ao = band(folder, name, "AmbientOcclusion", first, height, "L")
        if ao is not None:
            occlusion[top:top + height] = ao
    sheet = WORK / "sheet"
    sheet.mkdir(parents=True, exist_ok=True)
    images = {"color": sheet / "trim_Color.png", "normal": sheet / "trim_NormalGL.png",
              "roughness": sheet / "trim_Roughness.png", "occlusion": sheet / "trim_AmbientOcclusion.png"}
    Image.fromarray((wa.linear_to_srgb(colour) * 255 + 0.5).astype(np.uint8)).save(images["color"])
    Image.fromarray((normal * 255 + 0.5).astype(np.uint8)).save(images["normal"])
    Image.fromarray((rough * 255 + 0.5).astype(np.uint8)).save(images["roughness"])
    Image.fromarray((occlusion * 255 + 0.5).astype(np.uint8)).save(images["occlusion"])
    tool = next((path for path in TEXTURE_COOK if path.exists()), None)
    if tool is None:
        raise SystemExit("TextureCook is not built")
    textures = OUT / "Textures"
    textures.mkdir(parents=True, exist_ok=True)
    cooked = {"color": textures / "trim_Color.ktx2", "normal": textures / "trim_Normal.ktx2",
              "orm": textures / "trim_ORM.ktx2"}
    size_option = ["--max-size", str(size)]
    subprocess.run([str(tool), "--usage", "color", *size_option, str(images["color"]), str(cooked["color"])],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(tool), "--usage", "normal", *size_option, str(images["normal"]), str(cooked["normal"])],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(tool), *size_option, "--orm", str(images["occlusion"]), str(images["roughness"]), "-",
                    "--toksvig", str(images["normal"]), str(cooked["orm"])], check=True, stdout=subprocess.DEVNULL)
    return images, cooked


def sheet_images():
    sheet = WORK / "sheet"
    return {"color": str(sheet / "trim_Color.png"), "normal": str(sheet / "trim_NormalGL.png"),
            "roughness": str(sheet / "trim_Roughness.png")}


# --- materials -----------------------------------------------------------------------------------

# The wall's brick: an old red running-bond wall with dark headers (the city kit's Bricks005 is a
# new, salmon, rough-faced brick). 24 courses a repeat, 7.5 cm a course.
BRICK_SET = "Bricks101"
BRICK_METRES = 1.8


def cook_brick():
    folder = ensure_set(BRICK_SET)
    tool = next((path for path in TEXTURE_COOK if path.exists()), None)
    textures = OUT / "Textures"
    textures.mkdir(parents=True, exist_ok=True)
    prefix = folder / BRICK_SET
    cooked = {"color": textures / f"{BRICK_SET}_Color.ktx2", "normal": textures / f"{BRICK_SET}_Normal.ktx2",
              "orm": textures / f"{BRICK_SET}_ORM.ktx2"}
    ao = Path(f"{prefix}_AmbientOcclusion.jpg")
    if not all(path.exists() for path in cooked.values()):
        if tool is None:
            raise SystemExit("TextureCook is not built")
        size = ["--max-size", "2048"]
        subprocess.run([str(tool), "--usage", "color", *size, f"{prefix}_Color.jpg", str(cooked["color"])],
                       check=True, stdout=subprocess.DEVNULL)
        subprocess.run([str(tool), "--usage", "normal", *size, f"{prefix}_NormalGL.jpg", str(cooked["normal"])],
                       check=True, stdout=subprocess.DEVNULL)
        subprocess.run([str(tool), *size, "--orm", str(ao) if ao.exists() else "-", f"{prefix}_Roughness.jpg", "-",
                        "--toksvig", f"{prefix}_NormalGL.jpg", str(cooked["orm"])], check=True,
                       stdout=subprocess.DEVNULL)
    image = np.asarray(Image.open(f"{prefix}_Color.jpg").convert("RGB").resize((256, 256)), dtype=np.float64) / 255.0
    mean = wa.srgb_to_linear(image).reshape(-1, 3).mean(axis=0)
    cooked["tint"] = [round(float(1.0 / max(c, 0.02)), 4) for c in mean]
    cooked["occlusion"] = ao.exists()
    cooked["source"] = f"{prefix}_Color.jpg"
    return cooked

MATERIALS = {"wall": OUT / "Materials" / "wall_brick.material",
             "trim": OUT / "Materials" / "trim_sheet.material",
             "glass": OUT / "Materials" / "glass_window.material",
             "glassClear": OUT / "Materials" / "glass_window_clear.material"}
TEXTURE_LOD = {"overrideTextureLod": True, "textureLodEnabled": True, "textureLodNearDistance": 40.0,
               "textureLodFarDistance": 200.0, "textureLodMipBias": 1.5}


# The setting's punched windows (every masonry kit's glass): no room lit, blinds half down, and
# the glass more mirror than window: a smooth reflection over a dim room (2026-12-08: the rooms
# read too clearly through the panes).
WINDOW_GLASS = {"interiorLitShare": 0.0, "interiorBlindShare": 0.7, "roughness": 0.07, "reflectionStrength": 1.0,
                "interiorTransmission": 0.45, "interiorDaylight": 0.55}


# The brick wall's material colour (times the brick texture and the vertex tone). 0.86/0.84/0.78
# until 2026-12-08 (user: darken the tenements); 0.6 of that since.
WALL_COLOUR = [0.52, 0.5, 0.47]


def write_materials():
    """wall: the city kit's brick (world-space projection, tinted by the vertex colour, masked by
    vertex alpha), aged. trim: the trim sheet by uv, tinted by the vertex colour. glass: the
    fake-interior glass with every room dark (nobody lives here)."""
    base = json.loads((ASSETS / "Buildings" / "Materials" / "kit_BrickTenement.material").read_text(encoding="utf-8"))
    brick = cook_brick()
    base.update(baseColor=WALL_COLOUR, weathering=1.6, triplanarScale=BRICK_METRES,
                baseColorTexture=wa.asset_path(brick["color"]), normalTexture=wa.asset_path(brick["normal"]),
                metallicRoughnessTexture=wa.asset_path(brick["orm"]), baseColorTextureTint=brick["tint"])
    if brick["occlusion"]:
        base["occlusionTexture"] = wa.asset_path(brick["orm"])
    MATERIALS["wall"].parent.mkdir(parents=True, exist_ok=True)
    MATERIALS["wall"].write_text(json.dumps(base, indent=4) + "\n", encoding="utf-8", newline="\n")
    textures = OUT / "Textures"
    wa.write_material(MATERIALS["trim"], baseColor=[1.0, 1.0, 1.0], useVertexColors=True, doubleSided=False,
                      metallic=0, roughness=1.0,
                      baseColorTexture=wa.asset_path(textures / "trim_Color.ktx2"),
                      normalTexture=wa.asset_path(textures / "trim_Normal.ktx2"),
                      metallicRoughnessTexture=wa.asset_path(textures / "trim_ORM.ktx2"),
                      occlusionTexture=wa.asset_path(textures / "trim_ORM.ktx2"),
                      baseColorTextureTint=[2.0, 2.0, 2.0], weathering=1.2, **TEXTURE_LOD)
    for key, source in (("glass", "glass_window.material"), ("glassClear", "glass_window_clear.material")):
        glass = json.loads((ASSETS / "Buildings" / "Materials" / source).read_text(encoding="utf-8"))
        if key == "glass":
            glass.update(WINDOW_GLASS)
        MATERIALS[key].write_text(json.dumps(glass, indent=4) + "\n", encoding="utf-8", newline="\n")
    return {key: wa.engine_path(path) for key, path in MATERIALS.items()}


def write_attribution():
    lines = ["# Brick tenement kit (modelled): sources", "",
             "Modelled by script in Blender (`tools/blender/kit_tenement.py`, run by "
             "`tools/apocalypse_kit_tenement.py`) against reference photos of New York tenements "
             "(`.local/reference-images/buildings/tenement/sources.md`: looked at only, nothing copied). "
             "No found model is used in the kit's geometry.", "",
             "## Textures (all CC0 1.0, [ambientCG](https://ambientcg.com))", "",
             "| Use | Set | Licence |", "|---|---|---|",
             f"| Wall brick (world-space projection, {BRICK_METRES} m a repeat) | "
             f"[{BRICK_SET}](https://ambientcg.com/a/{BRICK_SET}) | CC0 1.0 |"]
    uses = {"stone": "Trim sheet: stone (sills, lintels, stoop, door surround, base course)",
            "wood": "Trim sheet: painted wood (sashes, frames, doors, shopfronts)",
            "metal": "Trim sheet: painted metal flaking to rust (cornice, pilasters, roll-down gate)",
            "iron": "Trim sheet: rusted iron (fire escape, railings, tank stand)",
            "planks": "Trim sheet: weathered boards (water tank)"}
    for strip, (name, _, _) in SHEET_SOURCES.items():
        lines.append(f"| {uses[strip]} | [{name}](https://ambientcg.com/a/{name}) | CC0 1.0 |")
    lines += ["", "## Found models looked at and not used", "",
              "Rendered with `tools/blender/preview_model.py` (previews in `.local/apocalypse/kit_tenement/found/`).", "",
              "| Model | Source, licence | Why not |", "|---|---|---|",
              "| modular_fire_escape | [Poly Haven](https://polyhaven.com/a/modular_fire_escape), CC0 | 11,322 triangles in "
              "7 loose pieces on two texture sets of its own: fitted to the kit's two-bay, 3.0 m balcony it would be "
              "5,000+ triangles and two more draws for each floor of each building; modelled on the kit's grid on the "
              "trim sheet instead (its bar sizes were a reference) |",
              "| rollershutter_door, rollershutter_window_01 | [Poly Haven](https://polyhaven.com/a/rollershutter_door), "
              "CC0 | a flat slab with painted-on slats, 3.1 m and 5.1 m wide, clean white; the kit's gate is 1.66 m and "
              "takes real slat ridges on the trim sheet |",
              "| modular_urban_apartments_facade | [Poly Haven](https://polyhaven.com/a/modular_urban_apartments_facade), "
              "CC0 | 270,045 triangles; plastered European apartment pieces on their own grid, not New York brick |",
              "| large_iron_gate | [Poly Haven](https://polyhaven.com/a/large_iron_gate), CC0 | an estate gate; no place "
              "in this kit |"]
    (OUT / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


# --- Blender ---------------------------------------------------------------------------------------

def run_blender(job, tag, script=SCRIPT, work=WORK):
    blender = next((path for path in BLENDER if path.exists()), None)
    if blender is None:
        raise SystemExit("Blender is not installed (see .claude/rules/modelling-assets.md)")
    work.mkdir(parents=True, exist_ok=True)
    path = work / f"job_{tag}.json"
    path.write_text(json.dumps(job, indent=1), encoding="utf-8")
    log = work / f"blender_{tag}.log"
    with open(log, "w", encoding="utf-8") as out:
        # --factory-startup: the user's add-ons stay out (one failing at startup reads as a failed run).
        result = subprocess.run([str(blender), "--background", "--factory-startup", "--python", str(script), "--",
                                 str(path)], stdout=out, stderr=subprocess.STDOUT)
    text = log.read_text(encoding="utf-8", errors="replace")
    for line in text.splitlines():
        if line.startswith(("MODULE", "DOOR", "STALE", "BAD_WINDING", "RENDER", "Traceback", "Error")) or "Error:" in line:
            print(line)
    if result.returncode or "Traceback" in text:
        print(text[-3000:])
        raise SystemExit(f"Blender failed: see {log}")


def base_job(mode):
    return {"mode": mode, "out": str(OUT), "work": str(WORK), "assets": str(ASSETS), "sheet": SHEET,
            "materials": {"wall": wa.engine_path(MATERIALS["wall"]), "trim": wa.engine_path(MATERIALS["trim"]),
                          "glass": wa.engine_path(MATERIALS["glass"])}}


def compare_bounds(out=OUT):
    """Each module's extents beside the generated one it replaces."""
    manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    for stem, entry in manifest["modules"].items():
        if not entry["replaces"]:
            continue
        p = wa.read_native_mesh(ASSETS / entry["replaces"][len("Assets/"):])[0]
        low, high = p.min(axis=0), p.max(axis=0)
        ours = entry["bounds"]
        delta = max(float(np.abs(low - ours["min"]).max()), float(np.abs(high - ours["max"]).max()))
        flag = "" if delta < 0.021 else "   <-- differs"
        print(f"{stem:32s} generated {np.round(low, 3)} {np.round(high, 3)}  modelled {ours['min']} {ours['max']}{flag}")


def check_exports(out=OUT):
    """Reads the exported meshes back: the facade faces out (+z), wall alpha is 0 or 1, trim and
    glass alpha 1 (a module without a wall body: its trim 0), glass uv inside its room, triangles
    wound with their normals."""
    manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    problems = 0
    for stem, entry in manifest["modules"].items():
        for part in entry["parts"]:
            for mesh in [part["mesh"], *part["lods"]]:
                if not mesh:
                    continue
                p, n, uv, c, idx = wa.read_native_mesh(ASSETS / mesh[len("Assets/"):])
                face = np.cross(p[idx[:, 1]] - p[idx[:, 0]], p[idx[:, 2]] - p[idx[:, 0]])
                wound = np.sum(face * (n[idx[:, 0]] + n[idx[:, 1]] + n[idx[:, 2]]), axis=1)
                issues = []
                if np.any(wound < -1e-9):
                    issues.append(f"{int(np.sum(wound < -1e-9))} triangles wound against their normals")
                alpha = set(np.round(c[:, 3], 3).tolist())
                if part["part"] == "wall" and not alpha <= {0.0, 1.0}:
                    issues.append(f"wall alpha {alpha}")
                trim_only = not any(other["part"] == "wall" for other in entry["parts"])
                if part["part"] != "wall" and alpha != ({0.0} if trim_only and part["part"] == "trim" else {1.0}):
                    issues.append(f"{part['part']} alpha {alpha}")
                if part["part"] == "glass":
                    # Whole numbers pick the room (a tower's block stacks a room a storey): each
                    # triangle inside one room.
                    corners = uv[idx]
                    low = np.floor(corners.min(axis=1) + 1e-5)
                    high = np.floor(corners.max(axis=1) - 1e-5)
                    if uv.min() < -1e-5 or np.any(low != high):
                        issues.append(f"glass uv {uv.min(axis=0)} {uv.max(axis=0)}")
                    if np.any(n[:, 2] < 0.99):
                        issues.append("glass not facing +z")
                if part["part"] == "wall" and stem.startswith(("floor_", "ground_")) and not stem.endswith("_drum"):
                    front = np.abs(p[:, 2]) < 1e-6
                    brick = front & (c[:, 3] > 0.5) & (np.abs(n[:, 2]) > 0.9)
                    if np.any(n[brick, 2] < 0.99):
                        issues.append("facade plane not facing +z")
                for issue in issues:
                    problems += 1
                    print("CHECK", mesh, issue)
    print(f"checked exports: {problems} problems")


# --- doors -----------------------------------------------------------------------------------------

DOOR_MATERIALS = {"trim": DOORS / "Materials" / "door_trim.material",
                  "glass": DOORS / "Materials" / "door_glass.material"}


def box_collider(centre, size):
    numbers = lambda values: " ".join(f"{v:.4g}" for v in values)   # noqa: E731
    return ('      <components:PrimitiveObjectCollider PrimitiveObjectCollider.collisionEnabled="true" '
            'PrimitiveObjectCollider.shape="Box" PrimitiveObjectCollider.bendGrass="false">\n'
            f'        <PrimitiveObjectCollider.center _arrayEncoding="spaceSeparatedNumbers">{numbers(centre)}'
            '</PrimitiveObjectCollider.center>\n'
            f'        <PrimitiveObjectCollider.size _arrayEncoding="spaceSeparatedNumbers">{numbers(size)}'
            '</PrimitiveObjectCollider.size>\n'
            '      </components:PrimitiveObjectCollider>')


def write_door_materials():
    """The doors' trim (the kits' shared trim sheet, BrickTenement/Textures) and glass (dark
    rooms behind dusty glass, as the kits' windows)."""
    DOOR_MATERIALS["trim"].parent.mkdir(parents=True, exist_ok=True)
    trim = json.loads(MATERIALS["trim"].read_text(encoding="utf-8"))
    DOOR_MATERIALS["trim"].write_text(json.dumps(trim, indent=4) + "\n", encoding="utf-8", newline="\n")
    glass = json.loads(MATERIALS["glass"].read_text(encoding="utf-8"))
    DOOR_MATERIALS["glass"].write_text(json.dumps(glass, indent=4) + "\n", encoding="utf-8", newline="\n")
    return {key: wa.engine_path(path) for key, path in DOOR_MATERIALS.items()}


def write_doors():
    """Every door leaf the modelled kits' manifests ask for, modelled at its size and written as
    a prefab (trim and glass child objects, a box collider on the root, pivot on the hinge)."""
    specs = {}
    for manifest in sorted(KITS.glob("*/manifest.json")):
        for entry in json.loads(manifest.read_text(encoding="utf-8"))["modules"].values():
            for item in entry.get("doors", []):
                name = Path(item["prefab"]).stem
                specs[name] = {"name": name, "type": item["type"], "width": item["size"][0],
                               "height": item["size"][1], "hinge": item["hinge"]}
    materials = write_door_materials()
    run_blender({"mode": "doors", "out": str(DOORS), "work": str(WORK / "doors"), "sheet": SHEET,
                 "doors": list(specs.values())}, "doors", DOORS_SCRIPT, WORK / "doors")
    report = json.loads((DOORS / "doors.json").read_text(encoding="utf-8"))
    for old in DOORS.glob("*.prefab"):
        if old.stem not in report:
            old.unlink()
    for name, door in report.items():
        low, high = np.array(door["bounds"]["min"]), np.array(door["bounds"]["max"])
        if door["hinge"] == "centre":
            radius = max(abs(low[0]), abs(high[0]), abs(low[2]), abs(high[2]))
            low[0], high[0], low[2], high[2] = -radius, radius, -radius, radius
        else:
            # The leaf's slab, not its handles: x and y the leaf, z its thickness behind the pivot.
            width, height = door["width"], door["height"]
            low[0], high[0] = (-width, 0.0) if door["hinge"] == "right" else (0.0, width)
            low[1], high[1] = 0.0, height
            low[2], high[2] = max(low[2], -0.06), 0.0
        near, far = door["lodDistances"]
        parts = [dict(name=part["part"], mesh=part["mesh"], lods=part["lods"], material=materials[part["part"]],
                      lod1=near, lod2=far) for part in door["parts"]]
        wa.write_prefab(DOORS / f"{name}.prefab", name, parts,
                        extra_root_components=box_collider((low + high) / 2, np.maximum(high - low, 0.02)))
    lines = ["# Door leaves of the modelled facade kits: sources", "",
             "Modelled by script in Blender (`tools/blender/kit_doors.py`, run by `tools/apocalypse_kit_tenement.py "
             "doors`) against the kits' reference photos (`.local/reference-images/`); no found model is used.", "",
             "Textures: the kits' shared trim sheet (`Assets/Apocalypse/Kits/BrickTenement/Textures`, CC0 sets from "
             "[ambientCG](https://ambientcg.com), credited in `../BrickTenement/ATTRIBUTION.md`)."]
    (DOORS / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"doors: {len(report)} prefabs in {DOORS.relative_to(ROOT)}")
    return report


# --- kit.json for the engine's assembler ---------------------------------------------------------

SLOT_NAMES = {"floor.window": "Windows", "ground.shop": "Shopfronts", "crown.cornice": "Cornice",
              "ground.window": "Ground windows", "ground.entrance": "Entrance", "crown.screen": "Crown",
              "ground.lobby": "Lobby", "floor.block4": "Curtain wall", "floor.block1": "Curtain wall (1 floor)",
              "overlay.fire_escape": "Fire escape"}
ROOF_PROPS = {"roof.water_tank": "water_tank", "roof.bulkhead": "bulkhead", "roof.chimney": "chimney"}


def option_name(stem, base_options):
    for entries in base_options.values():
        for option in entries:
            if Path(option["asset"]).stem == stem:
                return option["name"]
    variant = stem.partition("__")[2]
    return variant.replace("_", " ").capitalize() if variant else "Original"


# The setting's floor kits per kit (Assets/Apocalypse/Interiors/FloorKits, tools/apocalypse_interiors.py):
# the ground floor's and the floors' above when a building names none (the city picks its own per
# building: tools/apocalypse_interior_rule.py).
FLOOR_KITS = {"BrickTenement": ("Convenience", "Apartments"), "Brownstone": ("Apartments", "Apartments"),
              "CastIronLoft": ("Clothing", "OpenOffice"), "GlassResidential": ("Lobby", "Apartments"),
              "GlassTowerModernist": ("TowerLobby", "OfficeTower"),
              "GlassTowerContemporary": ("TowerLobby", "OfficeTower"),
              "ConcreteGridTower": ("Lobby", "Apartments"),
              "PrecastFinTower": ("TowerLobby", "OfficeTower"),
              "SteelDiagridTower": ("TowerLobby", "OfficeTower"),
              "ConcreteFrameMidrise": ("Lobby", "OpenOffice"),
              "ArtDecoTower": ("TowerLobby", "OfficeTower")}
# Every kit building's interior unless it sets its own (kit.json "interior"; BuildingAssembly.interior -1
# takes it): Modular, as the generated kits (building_kit.DEFAULT_INTERIOR).
DEFAULT_INTERIOR = 3


_RUIN_MESHES = "Assets/Apocalypse/Ruins/Meshes/"
# The ruin set's wall ends (tools/apocalypse_ruins.py): the brick part drawn on the kit's wall material,
# the plaster inside face on the set's plaster. Kit-specific broken pieces are to come (user, 2026-12-05).
RUIN = {
    "endLeft": _RUIN_MESHES + "WallEnd_Brick_L_Brick_LOD0.mesh",
    "endRight": _RUIN_MESHES + "WallEnd_Brick_R_Brick_LOD0.mesh",
    "size": [1.9, 3.3],
    "share": 0.45,
    "inner": {_RUIN_MESHES + "WallEnd_Brick_L_Brick_LOD0.mesh": _RUIN_MESHES + "WallEnd_Brick_L_Plaster_LOD0.mesh",
              _RUIN_MESHES + "WallEnd_Brick_R_Brick_LOD0.mesh": _RUIN_MESHES + "WallEnd_Brick_R_Plaster_LOD0.mesh"},
    "innerMaterial": "Assets/Apocalypse/Ruins/Materials/ruin_plaster.material",
}
def ruin_for(kit):
    """RUIN for a kit: the wall ends copied beside its modules (ruin_end_L/R.mesh) in the colour of
    its own walls (the kit material tints its texture by vertex colour: the set's grey made pale
    brick), their inside faces the set's plaster."""
    import numpy as np
    assets = ROOT / "Engine" / "Core" / "Assets"
    blind = (kit.get("modules") or {}).get("floor.blind")
    if not blind:
        return RUIN
    source = assets / blind.removeprefix("Assets/")
    _, _, _, colours, _ = wa.read_native_mesh(source)
    walls = colours[colours[:, 3] > 0.5]
    if not len(walls):
        return RUIN
    values, counts = np.unique(walls.round(3), axis=0, return_counts=True)
    colour = tuple(float(v) for v in values[counts.argmax()])
    section = dict(RUIN, inner={})
    for key, side in (("endLeft", "L"), ("endRight", "R")):
        positions, normals, uvs, _, triangles = wa.read_native_mesh(assets / RUIN[key].removeprefix("Assets/"))
        builder = wa.MeshBuilder()
        for p, n, uv in zip(positions, normals, uvs):
            builder.vertex(tuple(p[:3]), tuple(n[:3]), tuple(uv[:2]), colour)
        for a, b, c in triangles:
            builder.tri(int(a), int(b), int(c))
        out = source.with_name(f"ruin_end_{side}.mesh")
        builder.write_native(out)
        mesh = blind.replace(source.name, out.name)
        section[key] = mesh
        section["inner"][mesh] = RUIN["inner"][RUIN[key]]
    return section


CORE_DOOR = (0.55, 2.1, 0.15)   # kit_tenement.core(): half the doorway's width, its height, the wall


def closed_core(kit):
    """The kit's stair core module (core.stair) with its doorway filled in the wall's own colour
    (core_flight.mesh beside it): a tall ground floor climbs in two flights, and the upper one's
    doorway would open in mid-air. Returns its asset path, or None without a core."""
    module = (kit.get("modules") or {}).get("core.stair")
    if not module:
        return None
    source = ROOT / "Engine" / "Core" / "Assets" / module.removeprefix("Assets/")
    if not source.exists():
        return None
    positions, normals, uvs, colours, triangles = wa.read_native_mesh(source)
    builder = wa.MeshBuilder()
    for p, n, uv, c in zip(positions, normals, uvs, colours):
        builder.vertex(tuple(p[:3]), tuple(n[:3]), tuple(uv[:2]), tuple(c))
    for a, b, c in triangles:
        builder.tri(int(a), int(b), int(c))
    width = float(positions[:, 0].max())
    front = (abs(positions[:, 2]) < 1e-3) & (normals[:, 2] > 0.9)
    colour = tuple(colours[front][0]) if front.any() else (0.74, 0.73, 0.7, 0.0)
    half, height, wall = CORE_DOOR
    x0, x1 = width / 2 - half, width / 2 + half
    for z, nz in ((0.0, 1.0), (-wall, -1.0)):
        corners = [(x0, 0.0, z), (x1, 0.0, z), (x1, height, z), (x0, height, z)]
        if nz < 0:
            corners = corners[::-1]
        first = None
        for x, y, zz in corners:
            index = builder.vertex((x, y, zz), (0.0, 0.0, nz), (x if nz > 0 else -x, y), colour)
            first = index if first is None else first
        builder.quad(first, first + 1, first + 2, first + 3)
    out = source.with_name(source.stem.replace("core_stair", "core_flight") + source.suffix)
    builder.write_native(out)
    return module.replace(source.name, out.name)


# The far cards: the roles whose modules get one (every option); a module whose trim stands out
# further than FAR_CARD_PROUD (m: a stoop, an entrance canopy) keeps its trim as geometry at the
# card's level and its card shows the rest (a tower module that is all trim gets none). Cells are
# FAR_CARD_WIDTH pixels across (the module's width) and its height in proportion, in steps of 128
# up to 2048; a gutter round each repeats its edge, so the mips do not bleed the next module in.
FAR_CARD_ROLES = ("floor.window", "floor.block", "ground.")
FAR_CARD_PROUD = 0.5
FAR_CARD_WIDTH = 256
FAR_CARD_GUTTER = 4


def far_card_plan(out, manifest, kit):
    """stem -> {width, height (m), parts (rendered), keepTrim} for the kit's carded modules."""
    plan = {}
    for stem, entry in manifest["modules"].items():
        if not entry["role"].startswith(FAR_CARD_ROLES):
            continue
        parts = {part["part"]: part for part in entry["parts"]}
        top, proud = 0.0, False
        for name, part in parts.items():
            positions = wa.read_native_mesh(ASSETS / part["mesh"][len("Assets/"):])[0]
            if name != "glass":
                top = max(top, float(positions[:, 1].max()))
            if name == "trim":
                proud = float(positions[:, 2].max()) > FAR_CARD_PROUD
        if proud and "wall" not in parts:
            continue
        rendered = [name for name in ("wall", "trim", "glass") if name in parts and not (proud and name == "trim")]
        plan[stem] = {"width": kit["bay"], "height": round(top, 4), "parts": rendered, "keepTrim": proud}
    return plan


def far_cards(out=OUT):
    """Renders the kit's window, block and ground modules' far cards, packs them into one atlas,
    writes a card mesh per module and the atlas material, and lists them in kit.json
    (apply_far_cards)."""
    import ktx2_decode
    manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    kit_path = out / "kit.json"
    kit = json.loads(kit_path.read_text(encoding="utf-8"))
    plan = far_card_plan(out, manifest, kit)
    if not plan:
        print(f"far cards: {out.name} has no modules to card")
        return
    wall = json.loads((ROOT / manifest["materials"]["wall"]).read_text(encoding="utf-8"))
    trim = json.loads((ROOT / manifest["materials"]["trim"]).read_text(encoding="utf-8"))
    work = WORK / "far_cards" / out.name
    source = work / "sources"
    source.mkdir(parents=True, exist_ok=True)

    def decoded(texture, name):
        path = source / f"{name}.png"
        ktx2_decode.decode(ASSETS / texture[len("Assets/"):]).convert("RGB").save(path)
        return str(path)

    flat_normal, grey = source / "flat_normal.png", source / "rough.png"
    Image.new("RGB", (4, 4), (128, 128, 255)).save(flat_normal)
    Image.new("L", (4, 4), 230).save(grey)
    job = base_job("cards")
    job.update(out=str(out), work=str(work), brick=decoded(wall["baseColorTexture"], "wall"),
               brickTint=[t * b for t, b in zip(wall["baseColorTextureTint"], wall.get("baseColor", [1.0] * 3))],
               brickMetres=wall["triplanarScale"], samples=32,
               sheetScale=trim.get("baseColorTextureTint", [2.0])[0] * trim.get("baseColor", [1.0])[0],
               sheetImages={"color": decoded(trim["baseColorTexture"], "trim"), "normal": str(flat_normal),
                            "roughness": str(grey)},
               cards={stem: {key: card[key] for key in ("width", "height", "parts")} for stem, card in plan.items()})
    run_blender(job, "far_cards", work=work)
    # Cells in columns FAR_CARD_WIDTH wide, tallest first.
    cw, g = FAR_CARD_WIDTH, FAR_CARD_GUTTER
    heights = {stem: min(2048, max(256, -(-round(cw * card["height"] / card["width"]) // 128) * 128))
               for stem, card in plan.items()}
    atlas_h = max(1024, max(heights.values()))
    cells, column, y = {}, 0, 0
    for stem in sorted(plan, key=lambda stem: -heights[stem]):
        if y + heights[stem] > atlas_h:
            column, y = column + 1, 0
        cells[stem] = (column * cw, y, cw, heights[stem])
        y += heights[stem]
    atlas_w = 1 << max(8, (cw * (column + 1) - 1).bit_length())
    atlas = Image.new("RGBA", (atlas_w, atlas_h), (0, 0, 0, 0))
    for stem, (x, y, w, h) in cells.items():
        render = Image.open(work / "far_cards" / f"{stem}.png").convert("RGBA")
        # Its border pixels are half covered (the module ends there): trimmed, or every cell's
        # edge would be a see-through seam.
        render = render.crop((2, 2, render.width - 2, render.height - 2))
        inner = render.resize((w - 2 * g, h - 2 * g), Image.LANCZOS)
        cell = Image.new("RGBA", (w, h))
        cell.paste(inner, (g, g))
        # The gutter: the inner edge repeated outward.
        cell.paste(inner.crop((0, 0, w - 2 * g, 1)).resize((w - 2 * g, g)), (g, 0))
        cell.paste(inner.crop((0, h - 2 * g - 1, w - 2 * g, h - 2 * g)).resize((w - 2 * g, g)), (g, h - g))
        cell.paste(cell.crop((g, 0, g + 1, h)).resize((g, h)), (0, 0))
        cell.paste(cell.crop((w - g - 1, 0, w - g, h)).resize((g, h)), (w - g, 0))
        atlas.paste(cell, (x, y))
    atlas_png = work / "atlas.png"
    atlas.save(atlas_png)
    tool = next((path for path in TEXTURE_COOK if path.exists()), None)
    if tool is None:
        raise SystemExit("TextureCook is not built")
    texture = out / "Textures" / "far_cards_Color.ktx2"
    texture.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(tool), "--usage", "color", "--alpha-cutoff", "0.5", str(atlas_png), str(texture)],
                   check=True, stdout=subprocess.DEVNULL)
    wa.write_material(out / "Materials" / "far_cards.material", baseColor=[1.0, 1.0, 1.0],
                      baseColorTexture=wa.asset_path(texture), metallic=0.0, roughness=0.9,
                      useVertexColors=False, doubleSided=False, castsShadows=True,
                      alphaMode="Mask", alphaCutoff=0.5)
    # A card per module: one quad over its front (x 0..width, up 0..height, z 0 facing +z), its
    # cell's inner rectangle (v 0 at the top row).
    for stem, (x, y, w, h) in cells.items():
        card = plan[stem]
        u0, u1, v0, v1 = (x + g) / atlas_w, (x + w - g) / atlas_w, (y + g) / atlas_h, (y + h - g) / atlas_h
        builder = wa.MeshBuilder()
        first = None
        for px, py, u, v in ((0.0, 0.0, u0, v1), (card["width"], 0.0, u1, v1),
                             (card["width"], card["height"], u1, v0), (0.0, card["height"], u0, v0)):
            index = builder.vertex((px, py, 0.0), (0.0, 0.0, 1.0), (u, v), (1.0, 1.0, 1.0, 1.0))
            first = index if first is None else first
        builder.quad(first, first + 1, first + 2, first + 3)
        builder.write_native(out / "Modules" / f"{stem}_card.mesh")
    apply_far_cards(kit, out, manifest)
    kit_path.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"far cards: {out.name}: {len(plan)} modules, atlas {atlas_w}x{atlas_h} -> {texture.relative_to(ROOT)}")


def apply_far_cards(kit, out, manifest):
    """The modules whose card is on disk (step farcards) draw it as their last distance level on
    the card material (kit.json "lods", "lodMaterials"): in place of the wall (of the trim when the
    module is all trim), its trim hidden there unless it stands proud (far_card_plan)."""
    material = out / "Materials" / "far_cards.material"
    if not material.exists():
        return
    lods, lod_materials = kit.setdefault("lods", {}), {}
    for stem, card in far_card_plan(out, manifest, kit).items():
        mesh = out / "Modules" / f"{stem}_card.mesh"
        if not mesh.exists():
            continue
        card_path = wa.asset_path(mesh)
        parts = {part["part"]: part for part in manifest["modules"][stem]["parts"]}
        carrier = parts.get("wall") or parts["trim"]
        lods[carrier["mesh"]] = [carrier["mesh"], card_path]
        if "trim" in parts and carrier is not parts["trim"]:
            trim = parts["trim"]
            if card["keepTrim"]:
                if trim["lods"] and trim["lods"] != [trim["mesh"], trim["mesh"]]:
                    lods[trim["mesh"]] = trim["lods"]
                else:
                    lods.pop(trim["mesh"], None)
            else:
                lods[trim["mesh"]] = [trim["mesh"], ""]
        lod_materials[card_path] = wa.engine_path(material)
    kit["lodMaterials"] = lod_materials


def write_kit_json(out, generated):
    """out/kit.json: the generated kit's kit.json (generated: its path) with the modules and
    options pointed at the modelled kit's meshes (the wall part; a module without a wall body:
    its trim, listed in "trimOnly"), their trim and glass parts, levels and doors, and the kit's
    materials."""
    manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    kit = json.loads(generated.read_text(encoding="utf-8"))
    base_options = kit.get("options", {})
    modules = dict(manifest["modules"])
    # Roof props the kit does not model are the tenement's (water tank, bulkhead, chimney).
    if out != OUT and (OUT / "manifest.json").exists():
        shared = json.loads((OUT / "manifest.json").read_text(encoding="utf-8"))["modules"]
        held = {entry["role"] for entry in modules.values()}
        modules.update({stem: entry for stem, entry in shared.items() if entry["role"] in ROOF_PROPS
                        and entry["role"] not in held})

    def parts(stem):
        return {part["part"]: part for part in modules[stem]["parts"]}

    def mesh(stem):
        found = parts(stem)
        return (found.get("wall") or found["trim"])["mesh"]

    by_role = {}
    for stem, entry in modules.items():
        by_role.setdefault(entry["role"], []).append(stem)
    roles, options = {}, {}
    for role, stems in by_role.items():
        if role in ROOF_PROPS:
            continue
        base = Path(kit["modules"][role]).stem if role in kit["modules"] else None
        stems = sorted(stems, key=lambda stem: (stem != base, "__" in stem, stem))
        roles[role] = mesh(stems[0])
        if len(stems) > 1:
            options[role] = [{"name": option_name(stem, base_options), "asset": mesh(stem)} for stem in stems]
    missing = [role for role in kit["modules"] if role not in roles]
    if missing:
        print("kit.json: roles the modelled kit has no module for (kept generated):", missing)
        roles.update({role: kit["modules"][role] for role in missing})
    props = dict(kit.get("props", {}))
    for role, prop in ROOF_PROPS.items():
        if role in by_role:
            props[prop] = mesh(by_role[role][0])
    trim_parts, trim_only, glass_parts, lods, doors = {}, [], {}, {}, {}
    for stem in modules:
        found = parts(stem)
        main = mesh(stem)
        if "wall" in found and "trim" in found:
            trim_parts[main] = found["trim"]["mesh"]
        if "wall" not in found:
            trim_only.append(main)
        if "glass" in found:
            glass_parts[main] = found["glass"]["mesh"]
        for part in found.values():
            if part["part"] != "glass" and part["lods"] and part["lods"] != [part["mesh"], part["mesh"]]:
                lods[part["mesh"]] = part["lods"]
        if modules[stem].get("doors"):
            doors[main] = modules[stem]["doors"]
    old_meshes = {value: roles.get(role, value) for role, value in kit["modules"].items()}
    for choice in kit.get("overlayChoices", {}).values():
        choice["mesh"] = old_meshes.get(choice["mesh"], choice["mesh"])
    materials = manifest["materials"]
    # The clear glass beside the kit's glass (glass_<tone>.material -> glass_<tone>_clear.material).
    glass_stem = Path(materials["glass"]).stem
    clear = out / "Materials" / f"{glass_stem}_clear.material"
    if any(stem not in manifest["modules"] for stem in modules):
        # The borrowed props' trim draws on this kit's trim material (the same sheet); their wall on
        # this kit's wall material.
        pass
    kit.update(name=manifest["kit"], modules=roles, options=options,
               slots={role: kit.get("slots", {}).get(role, SLOT_NAMES.get(role, role)) for role in options},
               props=props, material=materials["wall"], trimMaterial=materials["trim"], trimParts=trim_parts,
               trimOnly=trim_only, glassMaterial=materials["glass"], glassParts=glass_parts, lods=lods,
               lodDistances=manifest["lodDistances"], doors=doors)
    if clear.exists():
        kit["clearGlassMaterial"] = wa.engine_path(clear)
    # The concrete base course the buildings stand on (tools/apocalypse_ground_rule.py).
    import apocalypse_ground_rule
    kit["plinth"] = apocalypse_ground_rule.plinth_for(kit)
    # Broken wall stubs round a ruined facade's openings, on the kit's own wall material (BuildingKitDefinition::Ruin).
    kit["ruin"] = ruin_for(kit)
    # The core's flight without a doorway, for a tall ground floor's upper flights (core.flight).
    flight = closed_core(kit)
    if flight:
        kit["modules"]["core.flight"] = flight
    if out.name in FLOOR_KITS:
        kit["floorKits"] = {level: f"Assets/Apocalypse/Interiors/FloorKits/{name}/floorkit.json"
                            for level, name in zip(("ground", "upper"), FLOOR_KITS[out.name])}
        kit["interior"] = DEFAULT_INTERIOR
    # The far cards (step farcards) as the last distance level of their modules.
    apply_far_cards(kit, out, manifest)
    (out / "kit.json").write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(f"kit.json: {out.relative_to(ROOT)}: {len(roles)} roles, {sum(len(v) for v in options.values())} options, "
          f"{len(doors)} modules with doors")
    return kit


# reference (file, crop box or None), render, what is compared
COMPARISONS = {
    "front": (("facade_97_orchard_front.jpg", None), ["modelled_a_front", "generated_a_front"]),
    "cornice": (("facade_97_orchard_front.jpg", (80, 20, 1200, 300)), ["modelled_a_cornice", "generated_a_cornice"]),
    "window": (("facade_97_orchard_front.jpg", (860, 250, 1100, 790)), ["modelled_a_window", "generated_a_window"]),
    "entrance": (("facade_st_marks_96_98.jpg", (270, 1040, 500, 1314)),
                 ["modelled_b_entrance", "generated_b_entrance"]),
    "fire_escape": (("fire_escape_west_10th.jpg", None), ["modelled_a_fire_escape", "generated_a_fire_escape"]),
    "street": (("facade_13th_street_tenements.jpg", None), ["modelled_both_street", "generated_both_street"]),
}


def compare_sheets():
    """Each view's reference photo, the modelled kit's render and the generated kit's, side by side."""
    out = WORK / "compare"
    out.mkdir(parents=True, exist_ok=True)
    for name, ((reference, crop), renders) in COMPARISONS.items():
        images = []
        source = REFERENCES / reference
        if source.exists():
            image = Image.open(source).convert("RGB")
            images.append(image.crop(crop) if crop else image)
        for render in renders:
            path = WORK / "renders" / f"{render}.png"
            if path.exists():
                images.append(Image.open(path).convert("RGB"))
        if not images:
            continue
        height = 900
        scaled = [image.resize((max(1, round(image.width * height / image.height)), height), Image.LANCZOS)
                  for image in images]
        sheet = Image.new("RGB", (sum(image.width for image in scaled) + 12 * (len(scaled) - 1), height), (20, 20, 20))
        x = 0
        for image in scaled:
            sheet.paste(image, (x, 0))
            x += image.width + 12
        sheet.save(out / f"compare_{name}.jpg", quality=90)
        print("COMPARE", out / f"compare_{name}.jpg")


def main():
    steps = sys.argv[1:] or ["textures", "materials", "model", "doors", "kitjson", "verify", "compare"]
    if "references" in steps:
        fetch_references()
    if "textures" in steps:
        build_sheet()
    if "materials" in steps:
        write_materials()
        write_attribution()
    if "model" in steps:
        # only=a,b: just these modules, merged into the manifest (nothing else rewritten or removed).
        only = [stem for step in steps if step.startswith("only=") for stem in step[len("only="):].split(",")]
        run_blender(dict(base_job("model"), only=only), "model")
        compare_bounds()
        check_exports()
    if "doors" in steps:
        write_doors()
    if "kitjson" in steps:
        write_kit_json(OUT, GENERATED / "kit.json")
    shots = [step[len("shots="):].split(",") for step in steps if step.startswith("shots=")]
    levels = [int(step[len("level="):]) for step in steps if step.startswith("level=")]
    for kit in ("modelled", "generated"):
        if "verify" in steps or f"verify-{kit}" in steps:
            wall = json.loads(MATERIALS["wall"].read_text(encoding="utf-8"))
            job = base_job("verify")
            # Each kit under its own wall material: the city's brick for the generated one.
            if kit == "generated":
                wall = json.loads((ASSETS / "Buildings" / "Materials" / "kit_BrickTenement.material")
                                  .read_text(encoding="utf-8"))
                brick = BRICK / "Bricks005_Color.jpg"
            else:
                brick = WORK / "acg" / BRICK_SET / f"{BRICK_SET}_Color.jpg"
            job.update(kit=kit, brick=str(brick), brickTint=wall["baseColorTextureTint"],
                       brickMetres=wall["triplanarScale"], sheetImages=sheet_images(), samples=48,
                       shots=shots[0] if shots else None, level=levels[0] if levels and kit == "modelled" else 0)
            run_blender(job, f"verify_{kit}")
    if "compare" in steps:
        compare_sheets()
    if "farcards" in steps:
        far_cards()


if __name__ == "__main__":
    main()
