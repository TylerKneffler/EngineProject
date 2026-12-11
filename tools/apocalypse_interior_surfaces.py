"""Interior surfaces of the apocalypse floor kits: floor, wall and ceiling materials.

A building's interior structure (floor slabs, partitions, the inside of the outer walls, the
stair core) is drawn on the facade kit's wall material unless the floor kit furnishing the
storey names its own (floorkit.json "surfaces": floor, wall, ceiling, trim, core; see
BuildingFloorKitDefinition::Surfaces). This tool makes what those keys point at:

  Interiors/Surfaces/Textures    CC0 texture sets from ambientCG, aged here (dirt and stains on
                                 floors, a suspended ceiling with tiles missing and water-stained)
                                 and cooked to KTX2 (colour, normal, occlusion/roughness)
  Interiors/Surfaces/Materials   one material per surface: tiled by the world (triplanarScale),
                                 grimed (weathering), and dim (LIGHT: the power is off, a room
                                 has only the daylight that reaches it)
  Interiors/Pieces/ceiling_tri.mesh   the slab's unit triangle facing down, a hair under it:
                                 the ceiling, drawn at the slab's own placements
  Interiors/Linings/<Kit>/       the room-side faces of a masonry kit's wall modules, a hair into
                                 the room, and the kit's kit.json "innerParts" naming them

tools/apocalypse_interiors.py writes the "surfaces" of each floor kit from KIT_SURFACES
(--floor-kits) and the credits (--kits); run this tool first:

  python tools/apocalypse_interior_surfaces.py            # everything missing
  python tools/apocalypse_interior_surfaces.py --force    # cook the textures again
  python tools/apocalypse_interior_surfaces.py --sheet    # contact sheet of the aged textures

Textures and materials tile in world space: a pattern (planks, a ceiling grid) runs along the
world's axes, not the building's.
"""

import argparse
import io
import json
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402

ROOT = wa.ROOT
INTERIORS = wa.ASSETS / "Apocalypse" / "Interiors"
SURFACES = INTERIORS / "Surfaces"
KITS = wa.ASSETS / "Apocalypse" / "Kits"
WORK = ROOT / ".local" / "apocalypse" / "interiors" / "surfaces"
AGENT = {"User-Agent": "asset-fetch/1.0"}
SETS_URL = "https://ambientcg.com/get?file={name}_2K-JPG.zip"
TEXTURE_COOK = [ROOT / "build" / config / "TextureCook.exe" for config in ("RelWithDebInfo", "Release")]
CEILING = "Assets/Apocalypse/Interiors/Pieces/ceiling_tri.mesh"

# The power is off: a room is lit by the daylight that reaches it, not by the sky. The sky's
# diffuse light and reflection are cut on everything indoors (a material cannot ask whether it
# is under a roof); nothing adds ambient light of its own.
LIGHT = {"environmentDiffuseStrength": 0.22, "ambientColor": [0.0, 0.0, 0.0], "reflectionStrength": 0.05}

# Texture sets (ambientCG, CC0): title for the credits and how the set is aged before cooking.
# dirt: how much of the surface lies under a film of dust (0..1; fine-grained, the broad stains
# are the material's weathering, which does not repeat); gain: the colour brightened first (dark
# sets); grid: a suspended ceiling, see age_grid.
SETS = {
    "Planks037A": {"title": "Planks 037 A", "dirt": 0.35, "gain": 1.7},
    "Fabric028": {"title": "Fabric 028", "dirt": 0.45, "gain": 1.5},
    "Tiles012": {"title": "Tiles 012", "dirt": 0.45},
    "Tiles133D": {"title": "Tiles 133 D", "dirt": 0.3},
    "Terrazzo011": {"title": "Terrazzo 011", "dirt": 0.45},
    "Concrete047A": {"title": "Concrete 047 A", "dirt": 0.2, "gain": 1.3},
    "PaintedPlaster017": {"title": "Painted Plaster 017", "dirt": 0.15},
    "PaintedPlaster018": {"title": "Painted Plaster 018", "dirt": 0.12},
    "PaintedPlaster015": {"title": "Painted Plaster 015", "dirt": 0.12},
    "Plaster007": {"title": "Plaster 007", "dirt": 0.2},
    "OfficeCeiling001": {"title": "Office Ceiling 001", "grid": True, "size": 2048},
}

# Materials: set, metres a repeat covers, tint, weathering (the shader's world-space grime, 0..1;
# above 1 adds dark washes and moss).
MATERIALS = {
    "floor_wood": {"set": "Planks037A", "scale": 1.8, "tint": [0.9, 0.86, 0.8], "weathering": 0.8},
    "floor_carpet": {"set": "Fabric028", "scale": 1.3, "tint": [0.78, 0.8, 0.88], "weathering": 0.9},
    "floor_checker": {"set": "Tiles012", "scale": 1.2, "tint": [0.72, 0.7, 0.64], "weathering": 0.9},
    "floor_tile": {"set": "Tiles133D", "scale": 1.2, "tint": [0.74, 0.74, 0.7], "weathering": 0.7},
    "floor_terrazzo": {"set": "Terrazzo011", "scale": 0.7, "tint": [0.55, 0.53, 0.5], "weathering": 0.9},
    "floor_concrete": {"set": "Concrete047A", "scale": 2.5, "tint": [0.8, 0.8, 0.8], "weathering": 0.6},
    "wall_plaster_yellow": {"set": "PaintedPlaster018", "scale": 2.4, "tint": [0.86, 0.84, 0.78], "weathering": 1.25},
    "wall_plaster_grey": {"set": "PaintedPlaster015", "scale": 2.4, "tint": [0.9, 0.9, 0.86], "weathering": 1.25},
    "wall_plaster_white": {"set": "PaintedPlaster017", "scale": 2.4, "tint": [0.84, 0.82, 0.76], "weathering": 1.3},
    "wall_plaster_green": {"set": "PaintedPlaster017", "scale": 2.4, "tint": [0.6, 0.72, 0.62], "weathering": 1.3},
    "wall_plaster_rose": {"set": "PaintedPlaster017", "scale": 2.4, "tint": [0.7, 0.46, 0.4], "weathering": 1.3},
    "ceiling_plaster": {"set": "Plaster007", "scale": 3.0, "tint": [0.82, 0.8, 0.76], "weathering": 1.2},
    "ceiling_grid": {"set": "OfficeCeiling001", "scale": 7.2, "tint": [0.8, 0.8, 0.78], "weathering": 0.8},
    "trim_wood": {"set": "Planks037A", "scale": 0.9, "tint": [0.62, 0.5, 0.4], "weathering": 0.5},
    "core_concrete": {"set": "Concrete047A", "scale": 2.5, "tint": [0.85, 0.85, 0.83], "weathering": 1.0},
}

# Floor kit -> its surfaces. "trim" (door frames) falls back to the wall when left out.
KIT_SURFACES = {
    "Apartments": {"floor": "floor_wood", "wall": "wall_plaster_yellow", "ceiling": "ceiling_plaster", "trim": "trim_wood"},
    "Offices": {"floor": "floor_carpet", "wall": "wall_plaster_grey", "ceiling": "ceiling_grid"},
    "OpenOffice": {"floor": "floor_carpet", "wall": "wall_plaster_grey", "ceiling": "ceiling_grid"},
    "OfficeTower": {"floor": "floor_carpet", "wall": "wall_plaster_grey", "ceiling": "ceiling_grid"},
    "TowerLobby": {"floor": "floor_terrazzo", "wall": "wall_plaster_white", "ceiling": "ceiling_grid"},
    "Lobby": {"floor": "floor_terrazzo", "wall": "wall_plaster_white", "ceiling": "ceiling_plaster", "trim": "trim_wood"},
    "Grocery": {"floor": "floor_terrazzo", "wall": "wall_plaster_white", "ceiling": "ceiling_grid"},
    "Convenience": {"floor": "floor_checker", "wall": "wall_plaster_white", "ceiling": "ceiling_grid"},
    "Diner": {"floor": "floor_checker", "wall": "wall_plaster_rose", "ceiling": "ceiling_plaster"},
    "Bar": {"floor": "floor_wood", "wall": "wall_plaster_rose", "ceiling": "ceiling_plaster", "trim": "trim_wood"},
    "Laundromat": {"floor": "floor_tile", "wall": "wall_plaster_green", "ceiling": "ceiling_grid"},
    "Pharmacy": {"floor": "floor_terrazzo", "wall": "wall_plaster_green", "ceiling": "ceiling_grid"},
    "Barber": {"floor": "floor_checker", "wall": "wall_plaster_white", "ceiling": "ceiling_plaster", "trim": "trim_wood"},
    "Clinic": {"floor": "floor_tile", "wall": "wall_plaster_green", "ceiling": "ceiling_grid"},
    "Bank": {"floor": "floor_terrazzo", "wall": "wall_plaster_grey", "ceiling": "ceiling_plaster", "trim": "trim_wood"},
    "Clothing": {"floor": "floor_wood", "wall": "wall_plaster_white", "ceiling": "ceiling_plaster", "trim": "trim_wood"},
    "Hardware": {"floor": "floor_concrete", "wall": "wall_plaster_grey", "ceiling": "ceiling_plaster"},
}
CORE = "core_concrete"
DISTANCE = 150.0     # metres: ceilings and wall linings are drawn nearer than this

# Masonry kits: their wall modules have a plain inside face the lining covers.
LINED_KITS = ["BrickTenement", "Brownstone", "CastIronLoft"]
LINING_OUT = 0.014   # metres into the room (BuildingAssembler.cpp LiningOut)


def material_path(name):
    return f"Assets/Apocalypse/Interiors/Surfaces/Materials/{name}.material"


def kit_surfaces(folder):
    """The "surfaces" object of a floor kit (tools/apocalypse_interiors.py write_floor_kits)."""
    entry = KIT_SURFACES.get(folder)
    if not entry:
        return None
    out = {key: material_path(entry[key]) for key in ("floor", "wall", "ceiling", "trim") if key in entry}
    out["core"] = material_path(CORE)
    out["distance"] = DISTANCE
    return out


# --- textures -------------------------------------------------------------------------

def ensure_set(name):
    folder = WORK / "acg" / name
    if not (folder / f"{name}_Color.jpg").exists():
        request = urllib.request.Request(SETS_URL.format(name=name), headers=AGENT)
        data = urllib.request.urlopen(request, timeout=180).read()
        folder.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for entry in archive.namelist():
                for kind in ("Color", "NormalGL", "Roughness", "AmbientOcclusion"):
                    if entry.endswith(f"_{kind}.jpg"):
                        (folder / f"{name}_{kind}.jpg").write_bytes(archive.read(entry))
    return folder


def load(folder, name, kind, size, mode="RGB"):
    path = folder / f"{name}_{kind}.jpg"
    if not path.exists():
        return None
    image = Image.open(path).convert(mode)
    if image.size != (size, size):
        image = image.resize((size, size), Image.LANCZOS)
    return np.asarray(image, dtype=np.float64) / 255.0


def noise(size, beta, seed):
    """Tileable noise in 0..1: white noise shaped to a 1/f^beta spectrum."""
    rng = np.random.default_rng(seed)
    spectrum = np.fft.fft2(rng.standard_normal((size, size)))
    fx = np.fft.fftfreq(size)[:, None]
    fy = np.fft.fftfreq(size)[None, :]
    f = np.sqrt(fx * fx + fy * fy)
    f[0, 0] = 1.0
    shaped = np.real(np.fft.ifft2(spectrum / f ** beta))
    low, high = np.percentile(shaped, [1, 99])
    return np.clip((shaped - low) / (high - low), 0.0, 1.0)


def smoothstep(low, high, x):
    t = np.clip((x - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def age_dirt(maps, amount, seed, gain=1.0):
    """Years of dust: a brown-grey film, fine-grained (the texture repeats every few metres, so
    nothing broad), darker and rougher where it lies."""
    size = maps["colour"].shape[0]
    maps["colour"] = np.clip(maps["colour"] * gain, 0.0, 1.0)
    patches = noise(size, 1.5, seed) * 0.55 + noise(size, 0.9, seed + 1) * 0.45
    film = (0.75 * smoothstep(0.55 - 0.5 * amount, 1.0 - 0.3 * amount, patches))[..., None]
    grey = maps["colour"].mean(axis=2, keepdims=True)
    dusty = (0.45 * maps["colour"] + 0.55 * grey) * np.array([0.52, 0.47, 0.4])
    maps["colour"] = maps["colour"] * (1.0 - film) + dusty * film
    maps["rough"] = maps["rough"] * (1.0 - film[..., 0]) + film[..., 0]
    return maps


def age_grid(folder, name, size, seed=7):
    """The suspended ceiling of an abandoned office: the set's 6 x 6 tiles laid 12 x 12, some
    tiles gone (the dark void over the grid shows), some brown with water, all of it dusty."""
    tiles, source = 12, 2048
    maps = {"colour": load(folder, name, "Color", source), "normal": load(folder, name, "NormalGL", source),
            "rough": load(folder, name, "Roughness", source, "L"), "ao": load(folder, name, "AmbientOcclusion", source, "L")}
    maps = {key: np.tile(value, (2, 2) + (1,) * (value.ndim - 2)) for key, value in maps.items()}
    full = source * 2
    rng = np.random.default_rng(seed)
    edge = full / tiles
    gone = set()
    for _ in range(4):                                   # a few gaps of two to four tiles
        x, y = rng.integers(0, tiles, 2)
        for _ in range(int(rng.integers(2, 5))):
            gone.add((int(x) % tiles, int(y) % tiles))
            step = rng.integers(0, 4)
            x, y = x + (step == 0) - (step == 1), y + (step == 2) - (step == 3)
    while len(gone) < 17:                                # and single ones
        gone.add((int(rng.integers(0, tiles)), int(rng.integers(0, tiles))))
    # Water: brown blooms with a darker rim, on the tiles that are still there.
    wet = noise(full, 2.4, seed + 3) * 0.75 + noise(full, 1.4, seed + 4) * 0.25
    bloom = smoothstep(0.6, 0.74, wet)
    rim = smoothstep(0.56, 0.62, wet) * (1.0 - smoothstep(0.62, 0.7, wet))
    stain = np.clip(0.55 * bloom + 0.5 * rim, 0.0, 0.85)[..., None]
    maps["colour"] = maps["colour"] * (1.0 - stain) + maps["colour"] * np.array([0.5, 0.36, 0.2]) * stain
    maps["colour"] *= np.array([0.86, 0.84, 0.78])       # yellowed
    margin = edge * 0.035                                # the grid's T-bar stays
    for x, y in sorted(gone):
        x0, x1 = int(round(x * edge + margin)), int(round((x + 1) * edge - margin))
        y0, y1 = int(round(y * edge + margin)), int(round((y + 1) * edge - margin))
        shade = np.linspace(0.05, 0.02, y1 - y0)[:, None, None] * np.array([1.0, 0.95, 0.9])
        maps["colour"][y0:y1, x0:x1] = shade
        maps["normal"][y0:y1, x0:x1] = [0.5, 0.5, 1.0]
        maps["rough"][y0:y1, x0:x1] = 1.0
        maps["ao"][y0:y1, x0:x1] = 0.25
    out = {}
    for key, value in maps.items():
        image = Image.fromarray(np.clip(value * 255.0 + 0.5, 0, 255).astype(np.uint8))
        out[key] = np.asarray(image.resize((size, size), Image.LANCZOS), dtype=np.float64) / 255.0
    return out


def cook_set(name, force=False):
    """The set's aged images (WORK/aged) and its KTX2 maps; returns the three engine paths."""
    spec = SETS[name]
    textures = SURFACES / "Textures"
    cooked = {"color": textures / f"{name}_Color.ktx2", "normal": textures / f"{name}_Normal.ktx2",
              "orm": textures / f"{name}_ORM.ktx2"}
    if not force and all(path.exists() for path in cooked.values()):
        return cooked
    tool = next((path for path in TEXTURE_COOK if path.exists()), None)
    if tool is None:
        raise SystemExit("TextureCook is not built (cmake --build --preset devoptimized --target TextureCook)")
    folder = ensure_set(name)
    size = spec.get("size", 1024)
    if spec.get("grid"):
        maps = age_grid(folder, name, size)
    else:
        maps = {"colour": load(folder, name, "Color", size), "normal": load(folder, name, "NormalGL", size),
                "rough": load(folder, name, "Roughness", size, "L"), "ao": load(folder, name, "AmbientOcclusion", size, "L")}
        maps = age_dirt(maps, spec.get("dirt", 0.0), sum(name.encode()), spec.get("gain", 1.0))
    aged = WORK / "aged"
    aged.mkdir(parents=True, exist_ok=True)
    files = {}
    for key, value in maps.items():
        if value is None:
            continue
        files[key] = aged / f"{name}_{key}.png"
        Image.fromarray(np.clip(value * 255.0 + 0.5, 0, 255).astype(np.uint8)).save(files[key])
    textures.mkdir(parents=True, exist_ok=True)
    limit = ["--max-size", str(size)]
    quiet = {"check": True, "stdout": subprocess.DEVNULL}
    subprocess.run([str(tool), "--usage", "color", *limit, str(files["colour"]), str(cooked["color"])], **quiet)
    subprocess.run([str(tool), "--usage", "normal", *limit, str(files["normal"]), str(cooked["normal"])], **quiet)
    subprocess.run([str(tool), *limit, "--orm", str(files["ao"]) if "ao" in files else "-", str(files["rough"]), "-",
                    "--toksvig", str(files["normal"]), str(cooked["orm"])], **quiet)
    return cooked


def write_materials(force=False):
    written = []
    for name, spec in MATERIALS.items():
        cooked = cook_set(spec["set"], force)
        maps = {key: wa.asset_path(path) for key, path in cooked.items()}
        wa.write_material(SURFACES / "Materials" / f"{name}.material",
                          baseColor=spec["tint"], metallic=0.0, roughness=1.0, useVertexColors=False,
                          baseColorTexture=maps["color"], normalTexture=maps["normal"],
                          metallicRoughnessTexture=maps["orm"], occlusionTexture=maps["orm"], occlusionStrength=0.8,
                          triplanarScale=spec["scale"], weathering=spec["weathering"], **LIGHT)
        written.append(name)
    return written


# --- meshes ---------------------------------------------------------------------------

def write_ceiling():
    """The slab's unit triangle (Assets/Buildings/Props/Roof/floor_tri.mesh: a right triangle,
    top at y = 1, bottom at y = 0) facing down, 0.08 of the slab's thickness under it (2 cm
    under a 25 cm slab)."""
    builder = wa.MeshBuilder()
    y = -0.08
    corners = [(0.0, y, 0.0), (1.0, y, 0.0), (0.0, y, 1.0)]
    builder.tri(*[builder.vertex(corner, (0.0, -1.0, 0.0), (corner[0], corner[2])) for corner in corners])
    builder.write_native(wa.ASSETS.parent / CEILING)
    return CEILING


def lining_of(mesh, wall):
    """The room-side faces of a wall module (its plane at z = -wall, facing -z), moved LINING_OUT
    into the room; None when the module has none."""
    positions, normals, uvs, colours, triangles = wa.read_native_mesh(wa.ASSETS.parent / mesh)
    corners = positions[triangles]
    facing = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
    length = np.linalg.norm(facing, axis=1)
    keep = (length > 1e-9) & (facing[:, 2] < -0.9 * length) & (np.abs(corners[:, :, 2] + wall).max(axis=1) < 0.02)
    if not keep.any():
        return None
    builder = wa.MeshBuilder()
    for triangle in corners[keep]:
        builder.tri(*[builder.vertex((p[0], p[1], p[2] - LINING_OUT), (0.0, 0.0, -1.0), (p[0], p[1]))
                      for p in triangle])
    return builder


def write_linings():
    """Interiors/Linings/<Kit>/<n>.mesh and each kit's kit.json "innerParts" (module mesh ->
    lining mesh). Modules with the same room side (a window in three sash styles) share one."""
    report = {}
    for kit_name in LINED_KITS:
        path = KITS / kit_name / "kit.json"
        raw = path.read_bytes().decode("utf-8")
        newline = "\r\n" if "\r\n" in raw else "\n"
        kit = json.loads(raw)
        wall = kit["pieces"]["wall"]
        meshes = []
        for role, mesh in kit["modules"].items():
            if role.split(".")[0] in ("floor", "ground") and mesh not in meshes:
                meshes.append(mesh)
        for role, choices in kit.get("options", {}).items():
            if role.split(".")[0] not in ("floor", "ground"):
                continue
            for choice in choices:
                mesh = choice.get("asset") if isinstance(choice, dict) else choice
                if mesh and mesh not in meshes:
                    meshes.append(mesh)
        shapes, inner = {}, {}
        folder = INTERIORS / "Linings" / kit_name
        for mesh in meshes:
            builder = lining_of(mesh, wall)
            if builder is None:
                continue
            p, _, _, _, idx = builder.arrays()
            key = np.round(p[idx.reshape(-1)], 4).tobytes()
            if key not in shapes:
                target = folder / f"{Path(mesh).stem.split('__')[0]}_inner.mesh"
                number = 1
                while target in shapes.values():
                    number += 1
                    target = folder / f"{Path(mesh).stem.split('__')[0]}_inner{number}.mesh"
                builder.write_native(target)
                shapes[key] = target
            inner[mesh] = wa.asset_path(shapes[key])
        if kit.get("innerParts") != inner:
            kit["innerParts"] = inner
            path.write_bytes((json.dumps(kit, indent=2) + "\n").replace("\n", newline).encode("utf-8"))
        report[kit_name] = (len(inner), len(shapes))
    return report


def write_attribution_rows():
    """Rows for Interiors/ATTRIBUTION.md (tools/apocalypse_interiors.py write_attribution)."""
    rows = []
    for name, spec in SETS.items():
        used = sorted(material for material, entry in MATERIALS.items() if entry["set"] == name)
        if not used:
            continue
        change = ("laid 12 x 12, tiles removed, water stains painted in" if spec.get("grid")
                  else "dust film painted in")
        rows.append(f"| `Surfaces/Textures/{name}_*.ktx2` ({', '.join(used)}) | {spec['title']} | ambientCG | "
                    f"[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) | https://ambientcg.com/a/{name} | "
                    f"{change}; reduced to {spec.get('size', 1024)} px; cooked to KTX2 |")
    return rows


def sheet():
    """WORK/aged_sheet.png: the aged colour images side by side, for looking at."""
    names = [name for name in SETS if (WORK / "aged" / f"{name}_colour.png").exists()]
    columns = 4
    rows = (len(names) + columns - 1) // columns
    out = Image.new("RGB", (columns * 512, rows * 512))
    for index, name in enumerate(names):
        image = Image.open(WORK / "aged" / f"{name}_colour.png").convert("RGB").resize((512, 512))
        out.paste(image, ((index % columns) * 512, (index // columns) * 512))
    out.save(WORK / "aged_sheet.png")
    return WORK / "aged_sheet.png"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--force", action="store_true", help="age and cook the textures again")
    parser.add_argument("--sheet", action="store_true", help="write the contact sheet of the aged textures")
    args = parser.parse_args()
    materials = write_materials(args.force)
    print(f"materials: {', '.join(materials)}")
    print(f"ceiling: {write_ceiling()}")
    for kit, (modules, shapes) in write_linings().items():
        print(f"linings {kit}: {modules} modules, {shapes} meshes")
    if args.sheet:
        print(sheet())


if __name__ == "__main__":
    main()
