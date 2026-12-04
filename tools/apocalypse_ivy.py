"""Climbing and hanging ivy for the abandoned city's facades (.md/apocalypse_notes.md,
phase 3 "Overgrowth pieces as overlay modules"): flat-backed pieces of alpha-tested
leaf cards that a placement tool stands against a wall.

  IvySheet_S/M/L_A/B   sheets grown up a wall from the ground, about 3 x 4, 6 x 8 and
                       10 x 15 m, dense at the foot, ragged and holed higher up
  IvyHang_M/L          sheets grown down from a roof edge, 6 x 5 and 10 x 8 m, ending in
                       hanging strands
  VineCurtain_2m/4m/6m strands hanging from a ledge or roof edge under a spill of clumps
  LedgeClump_A/B       mounds along a ledge with a few strands below

A piece's frame is the wall's: x along it (the piece is centred on x = 0), y up, +z out
of it, the wall's plane at z = 0; every card stands 4 to about 35 cm off the wall.
Sheets have their origin at the foot of the wall. Hanging sheets, curtains and clumps
have it on the edge they hang from and reach down to negative y (and a little above it,
to hide the edge). PIECES (below) is the table for placement code: prefab, width,
height, depth, the piece's box (min, max) and where it attaches ("ground", "roof",
"ledge"; the ledge pieces suit roof edges too). It is read from
Assets/Apocalypse/Overgrowth/pieces.json, which a run of this tool writes.

The leaves are photographs: the four-leaf atlas (colour, alpha, normals) of "Ivy" by
Daniel Gryningstjerna (dangry on Sketchfab, CC BY 4.0), downloaded from the Objaverse
mirror into .local/apocalypse/models/glb/. Everything else is built in Blender by
tools/blender/ivy.py (see its docstring): leaf sprays modelled from those leaves and
rendered into a cluster atlas, the pieces laid out from the atlas's tiles, and each
piece's front view baked into a second atlas for its far level. This tool then
  1. writes the three levels of every piece as native meshes (Overgrowth/Meshes):
     bulged card grids, the same cards flat, and a few large cards of the baked view;
  2. cooks the two atlases to KTX2 (Overgrowth/Textures; colour with coverage-keeping
     mips for the 0.4 alpha test, normals in the engine's tangent frame);
  3. writes the two masked foliage materials (Overgrowth/Materials) and a prefab per
     piece (Overgrowth/Prefabs) with level distances by size (LEVEL_DISTANCES): the
     far level is a few dozen triangles, so a layer may draw the large sheets to any
     distance; no colliders, no wind (the grass bend pivots at the origin, wrong for
     plants held by a wall);
  4. writes pieces.json and ATTRIBUTION.md, and renders previews of the cooked meshes
     on a brick wall (.local/apocalypse/ivy/work/preview_*.png) to look at.

Needs Blender (.md/AGENTS.md "Modelling assets") and TextureCook:
  cmake --build build --config RelWithDebInfo --target TextureCook

Usage: python tools/apocalypse_ivy.py [--no-build] [--no-preview]
  --no-build    reuse the Blender output of the last run (.local/apocalypse/ivy/work)
  --no-preview  skip the preview renders
"""

import argparse
import json
import shutil
import struct
import subprocess
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
OVERGROWTH = wa.ASSETS / "Apocalypse" / "Overgrowth"
MESHES, TEXTURES, MATERIALS = OVERGROWTH / "Meshes", OVERGROWTH / "Textures", OVERGROWTH / "Materials"
PREFABS = OVERGROWTH / "Prefabs"
TABLE = OVERGROWTH / "pieces.json"
WORK = ROOT / ".local" / "apocalypse" / "ivy" / "work"
MODELS = ROOT / ".local" / "apocalypse" / "models"
SCRIPT = ROOT / "tools" / "blender" / "ivy.py"

SOURCE = {
    "title": "Ivy", "author": "Daniel Gryningstjerna (dangry on Sketchfab)", "licence": "CC BY 4.0",
    "licence_url": "https://creativecommons.org/licenses/by/4.0/",
    "page": "https://sketchfab.com/3d-models/ivy-d8991bd2a8c84e96b15a721a833bd4c3",
    "file": "glb/ivy_dangry.glb",
    "url": "https://huggingface.co/datasets/allenai/objaverse/resolve/main/glbs/000-059/"
           "d8991bd2a8c84e96b15a721a833bd4c3.glb",
    "leaf_colour": 3, "leaf_normal": 5,      # the images of the file that hold the leaf atlas
}
ALPHA_CUTOFF = 0.4
ATTACH = {"sheet": "ground", "hang": "roof", "curtain": "ledge", "clump": "ledge"}
# Largest side of a piece (m) up to which a row applies -> level 1 and level 2 distances (m).
LEVEL_DISTANCES = ((2.5, 15, 45), (4.5, 20, 60), (8.5, 30, 90), (1e9, 45, 140))
# Shared by both materials (Material.h "Material | Alpha"). No edge fade: a facade is
# mostly seen along the street, its cards near edge-on. No crown scatter: nothing
# stands above these leaves to light them from within.
FOLIAGE = dict(alphaMode="Mask", alphaCutoff=ALPHA_CUTOFF, doubleSided=True, metallic=0, roughness=0.6,
               normalScale=1.0, foliageTranslucency=0.5, foliageCrownScatter=0.0, foliageSpecular=0.3)


# In the engine the pieces read mint green through the setting's haze at full strength
# (2026-12-04): a darker, yellower tint and less of the blue-green hue variation.
IVY_TINT, IVY_VARIATION = [0.5, 0.56, 0.36], 0.15

def load_pieces():
    """{name: {"prefab", "width", "height", "depth", "attach", "min", "max", ...}} of the
    last run; empty before the first."""
    return json.loads(TABLE.read_text(encoding="utf-8")) if TABLE.exists() else {}


PIECES = load_pieces()


def find_blender():
    folder = Path("C:/Program Files/Blender Foundation")
    found = sorted(folder.glob("Blender */blender.exe"), key=lambda p: [int(v) for v in p.parent.name.split()[1].split(".")])
    path = found[-1] if found else shutil.which("blender")
    if not path:
        raise SystemExit("Blender is not installed (.md/AGENTS.md \"Modelling assets\")")
    return str(path)


def fetch_leaves():
    """The source model, downloaded when missing, and its leaf atlas as two PNGs."""
    glb = MODELS / SOURCE["file"]
    if not glb.exists():
        glb.parent.mkdir(parents=True, exist_ok=True)
        print(f"downloading {glb.name}")
        request = urllib.request.Request(SOURCE["url"], headers={"User-Agent": "asset-fetch/1.0"})
        with urllib.request.urlopen(request, timeout=300) as response, open(glb, "wb") as out:
            shutil.copyfileobj(response, out)
        log = MODELS / "sources.md"
        row = (f"| {SOURCE['file']} | {SOURCE['title']} (leaf atlas, for tools/apocalypse_ivy.py) | dangry | "
               f"CC Attribution | {SOURCE['page']} |\n")
        if log.exists() and SOURCE["file"] not in log.read_text(encoding="utf-8"):
            with open(log, "a", encoding="utf-8", newline="\n") as out:
                out.write(row)
    raw = glb.read_bytes()
    length = struct.unpack_from("<I", raw, 12)[0]
    document = json.loads(raw[20:20 + length].decode("utf-8"))
    binary = raw[20 + length + 8:]
    WORK.mkdir(parents=True, exist_ok=True)
    out = []
    for name, index in (("leaf_color.png", SOURCE["leaf_colour"]), ("leaf_normal.png", SOURCE["leaf_normal"])):
        image = document["images"][index]
        if image.get("mimeType") != "image/png":
            raise SystemExit(f"{glb.name}: image {index} is not a PNG")
        view = document["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        (WORK / name).write_bytes(binary[start:start + view["byteLength"]])
        out.append(WORK / name)
    return out


def blender(*arguments):
    result = subprocess.run([find_blender(), "--background", "--python", str(SCRIPT), "--", *map(str, arguments)],
                            capture_output=True, text=True)
    lines = [line for line in result.stdout.splitlines() if "triangles" in line or line.startswith("sprays")]
    print("\n".join(lines))
    if result.returncode != 0 or "Traceback" in result.stderr or "Error:" in result.stdout:
        raise SystemExit(f"Blender failed:\n{result.stdout[-3000:]}\n{result.stderr[-3000:]}")


def write_mesh(path, level):
    builder = wa.MeshBuilder()
    for position, normal, uv, colour in zip(level["positions"], level["normals"], level["uvs"], level["colors"]):
        builder.vertex(position, normal, uv, colour)
    for a, b, c in level["triangles"]:
        builder.tri(a, b, c)
    return builder.write_native(path)


def cook_textures():
    out = {}
    for name in ("Ivy_Clusters", "Ivy_Far"):
        out[name] = (
            wa.asset_path(wa.cook(WORK / f"{name}_Color.png", TEXTURES / f"{name}_Color.ktx2", "color",
                                  alpha_cutoff=ALPHA_CUTOFF)),
            wa.asset_path(wa.cook(WORK / f"{name}_Normal.png", TEXTURES / f"{name}_Normal.ktx2", "normal")))
    return out


def write_attribution(table):
    lines = [
        "# Apocalypse overgrowth: sources", "",
        "Facade ivy written by `tools/apocalypse_ivy.py` (built in Blender by `tools/blender/ivy.py`); do not",
        "edit by hand. The leaves are the photographed leaf atlas (colour, alpha, normal map) of the model",
        "below, which is under CC BY: the credit must be kept wherever the game's credits are shown.", "",
        "| Title | Author | Licence | Source | Changes |", "|---|---|---|---|---|",
        f"| {SOURCE['title']} | {SOURCE['author']} | [{SOURCE['licence']}]({SOURCE['licence_url']}) | {SOURCE['page']} | "
        "only its four-leaf texture atlas is used: the leaves are re-modelled as sprays, rendered into new cluster "
        "and far atlases (`Textures/Ivy_*.ktx2`) and laid out as new card meshes |", "",
        "Downloaded from the Objaverse mirror of Sketchfab (allenai/objaverse on Hugging Face) into",
        "`.local/apocalypse/models/glb/` (not kept in git).", "",
        "| Prefab | Attaches to | Size (m): width x height x depth | Cards | Triangles per level | Level distances (m) |",
        "|---|---|---|---|---|---|"]
    for name, row in table.items():
        lines.append(f"| `Prefabs/{name}.prefab` | {row['attach']} | {row['width']:.1f} x {row['height']:.1f} x "
                     f"{row['depth']:.2f} | {row['cards']} | {' / '.join(str(t) for t in row['triangles'])} | "
                     f"{row['lodDistances'][0]} / {row['lodDistances'][1]} |")
    (OVERGROWTH / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--no-build", action="store_true", help="reuse the last run's Blender output")
    parser.add_argument("--no-preview", action="store_true", help="skip the preview renders")
    args = parser.parse_args()
    if not args.no_build or not (WORK / "pieces.json").exists():
        blender("build", *fetch_leaves(), WORK)
    built = json.loads((WORK / "pieces.json").read_text(encoding="utf-8"))

    for folder in (MESHES, TEXTURES, MATERIALS, PREFABS):
        folder.mkdir(parents=True, exist_ok=True)
    textures = cook_textures()
    near = wa.write_material(MATERIALS / "Ivy_Clusters.material", baseColorTexture=textures["Ivy_Clusters"][0],
                             normalTexture=textures["Ivy_Clusters"][1], useVertexColors=True,
                             foliageColorVariation=IVY_VARIATION, baseColor=IVY_TINT, **FOLIAGE)
    far = wa.write_material(MATERIALS / "Ivy_Far.material", baseColorTexture=textures["Ivy_Far"][0],
                            normalTexture=textures["Ivy_Far"][1], useVertexColors=False,
                            foliageColorVariation=IVY_VARIATION, baseColor=IVY_TINT, **FOLIAGE)
    table = {}
    for name, piece in built.items():
        paths = [MESHES / f"{name}_LOD{k}.mesh" for k in range(3)]
        triangles = [write_mesh(path, level) for path, level in zip(paths, piece["levels"])]
        low, high = piece["min"], piece["max"]
        width, height, depth = high[0] - low[0], high[1] - low[1], high[2]
        _, lod1, lod2 = next(row for row in LEVEL_DISTANCES if max(piece["nominal"]) <= row[0])
        prefab = wa.write_prefab(PREFABS / f"{name}.prefab", name, [dict(
            mesh=wa.asset_path(paths[0]), lods=[wa.asset_path(path) for path in paths[1:]],
            material=wa.engine_path(near), lod_materials=["", wa.engine_path(far)], lod1=lod1, lod2=lod2, wind=0)])
        table[name] = {
            "prefab": wa.asset_path(prefab), "attach": ATTACH[piece["kind"]],
            "width": round(width, 2), "height": round(height, 2), "depth": round(depth, 2),
            "min": low, "max": high, "cards": piece["cards"], "triangles": triangles, "lodDistances": [lod1, lod2],
        }
        print(f"{name}: {table[name]['attach']}, {width:.1f} x {height:.1f} x {depth:.2f} m, "
              f"{' / '.join(str(t) for t in triangles)} triangles, levels at {lod1} / {lod2} m")
    TABLE.write_text(json.dumps(table, indent=1) + "\n", encoding="utf-8", newline="\n")
    write_attribution(table)
    if not args.no_preview:
        blender("preview", WORK, MESHES)
        print(f"previews: {WORK / 'preview_*.png'}")


if __name__ == "__main__":
    main()
