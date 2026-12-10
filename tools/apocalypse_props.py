"""Street props for the abandoned city (.md/todo.md "Later: the setting"): CC0 scanned
models from Poly Haven (https://polyhaven.com) cooked into game-ready prefabs.

For each asset in PROPS this
  1. downloads the FBX and the diffuse, normal (GL) and "arm" (R occlusion, G roughness,
     B metal) JPGs into .local/polyhaven/<asset>/ (ignored by git; kept between runs);
  2. cooks three detail levels with tools/PropCook (quadric simplification that keeps
     UV seams; ground pivot) into Assets/Apocalypse/Props/Meshes;
  3. cooks the textures to block-compressed KTX2 (TextureCook: BC7 colour, BC5 normal,
     BC7 mask) at the size class's resolution into .../Props/Textures;
  4. writes a material and a prefab (Assets/Apocalypse/Props/Prefabs/<Name>.prefab)
     carrying every level, a box collider fitted to the mesh and a static body, so a
     TerrainObjectLayer, a RoadKit or a scene can place it.

Size classes (triangles per level, level distances in metres, texture size):
  large   6000 / 2000 / 500    40 / 120   2048   cars
  barrier 4000 / 1200 / 300    30 /  90   1024   road barriers
  medium  2500 /  800 / 200    20 /  60   1024   barrels, bins, furniture
  small   1200 /  400 / 100    10 /  30    512   cans, tyres, bags

Build the cook tools first:
  cmake --build build --config RelWithDebInfo --target PropCook TextureCook

Usage: python tools/apocalypse_props.py [--only id,...] [--list]
"""

import argparse
import json
import shutil
import struct
import subprocess
import sys
import urllib.request
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lod_policy  # noqa: E402
import woodland_assets as wa  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".local" / "polyhaven"
MODELS = wa.ASSETS / "Apocalypse" / "Props"
MESHES, TEXTURES, MATERIALS = MODELS / "Meshes", MODELS / "Textures", MODELS / "Materials"
PREFABS = MODELS / "Prefabs"
API = "https://api.polyhaven.com/files/"
AGENT = {"User-Agent": "asset-fetch/1.0"}
SOURCE_RESOLUTION = "2k"

CLASSES = {
    # triangles per level, level distances, texture size
    "large": ((6000, 2000, 500), (40, 120), 2048),
    "barrier": ((4000, 1200, 300), (30, 90), 1024),
    "medium": ((2500, 800, 200), (20, 60), 1024),
    "small": ((1200, 400, 100), (10, 30), 512),
}

# asset id -> (prefab name, size class[, options]).
# options: "maps": prefix of the texture set to use ("aged_", "rust_": the worn variant
#          some assets ship); "merge": the mesh nodes that make up the prop (--list
#          shows them; default all: sources with several variants or their own detail
#          levels side by side need it); "nodes": mesh nodes to cook as separate props
#          (<name>_01, ...); "tint": base colour factor; "lay": laid on its side
#          (wheels are modelled standing); "alpha": the map whose grey is the colour's alpha
#          (a masked, double-sided material: chain-link wire).
# A key "asset:part" is one more prop from the same asset (its own nodes and texture set).
PROPS = {
    # Road and sidewalk
    "concrete_road_barrier": ("RoadBarrier_A", "barrier", {"merge": (0,)}),
    "concrete_road_barrier_02": ("RoadBarrier_B", "barrier", {"merge": (0,)}),
    "covered_car": ("CoveredCar", "large"),
    "fire_hydrant": ("Hydrant_Aged", "medium", {"maps": "aged_", "merge": (5, 6, 7, 8, 9)}),
    "metal_trash_can": ("TrashCan_Rusted", "medium", {"maps": "rust_", "merge": (4, 5, 6)}),
    "utility_box_01": ("UtilityBox_A", "medium"),
    "utility_box_02": ("UtilityBox_B", "medium"),
    "water_manhole_cover": ("ManholeCover", "small"),
    # Wreckage and litter
    "old_tyre": ("Tyre_Old", "small", {"lay": True}),
    "rusted_wheel_rim_01": ("WheelRim_Rusted", "small", {"lay": True}),
    "trashbag": ("TrashBag", "small"),
    "cardboard_box_01": ("CardboardBox", "small"),
    "cement_bag": ("CementBag", "small"),
    "can_rusted": ("Can_Rusted", "small"),
    # Containers and supplies
    "Barrel_02": ("Barrel_Rusted", "medium"),
    "barrel_03": ("Barrel_Dented", "medium"),
    "wooden_crate_01": ("Crate_Wood", "medium"),
    "old_military_crate": ("Crate_Military", "medium", {"merge": (0, 2, 4, 6, 8)}),
    "metal_jerrycan": ("Jerrycan", "small"),
    "propane_tank": ("PropaneTank", "small"),
    # Dumped and abandoned
    "wheelchair_01": ("Wheelchair", "medium"),
    "sofa_02": ("Sofa_Dumped", "medium"),
    "old_bed_frame": ("BedFrame_Old", "medium"),
    "Television_01": ("Television_Old", "small"),
    "hand_truck": ("HandTruck", "medium"),
    "plastic_monobloc_chair_01": ("PlasticChair", "small"),
    # Alleys (tools/apocalypse_alleys.py): fences and gates across their mouths, a wall's power box.
    # The fence's panels carry two texture sets (frame: posts_, mesh: wire_ with an alpha map).
    "modular_chainlink_fence": ("ChainlinkPanel", "barrier", {"merge": (12,), "parts": [
        {"maps": "posts_", "index": 0}, {"maps": "wire_", "index": 1, "alpha": "wire_alpha"}]}),
    "modular_chainlink_fence:gate": ("ChainlinkGateLeaf", "barrier", {"merge": (0, 1), "parts": [
        {"maps": "posts_", "index": 0}, {"maps": "wire_", "index": 1, "alpha": "wire_alpha"}]}),
    "modular_chainlink_fence:frame": ("ChainlinkGateFrame", "barrier", {"merge": (7,), "parts": [
        {"maps": "posts_", "index": 0}, {"maps": "wire_", "index": 1, "alpha": "wire_alpha"}]}),
    "modular_chainlink_fence:post": ("ChainlinkPost", "medium", {"maps": "posts_", "merge": (16,)}),
    # Leaves and the bar over them: IronGate_01 the right leaf, _02 the left, _03 the bar.
    "large_iron_gate": ("IronGate", "barrier", {"nodes": (0, 2, 3)}),
    "power_box_01": ("PowerBox", "small"),
}


def download(url, path):
    if path.exists() and path.stat().st_size > 0:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    print(f"  downloading {path.name}")
    request = urllib.request.Request(url, headers=AGENT)
    with urllib.request.urlopen(request, timeout=300) as response, open(path, "wb") as out:
        shutil.copyfileobj(response, out)


def tool(name):
    for config in ("RelWithDebInfo", "Release", "Debug"):
        path = ROOT / "build" / config / f"{name}.exe"
        if path.exists():
            return path
    raise SystemExit(f"{name} is not built: cmake --build build --config RelWithDebInfo --target {name}")


def fetch(asset, prefix, alpha=None):
    """The asset's FBX and its (diff, nor_gl, arm) sources, downloaded when missing; with
    `alpha` (a map's key) the colour carries that map's grey as its alpha."""
    folder = CACHE / asset
    listing = folder / "files.json"
    download(API + asset, listing)
    files = json.loads(listing.read_text(encoding="utf-8"))
    fbx = folder / f"{asset}.fbx"
    download(files["fbx"][SOURCE_RESOLUTION]["fbx"]["url"], fbx)
    names = {"diff": ("Diffuse",), "nor_gl": ("nor_gl",), "arm": ("arm",)}
    maps = {}
    for tag, plain in names.items():
        keys = (prefix + tag,) if prefix else plain
        entry = next((files[key][SOURCE_RESOLUTION] for key in keys if key in files), None)
        if entry is None:
            raise SystemExit(f"{asset}: no {prefix}{tag} map")
        source = entry.get("jpg") or entry.get("png")
        maps[tag] = folder / f"{asset}_{prefix}{tag}{Path(source['url']).suffix}"
        download(source["url"], maps[tag])
    if alpha:
        source = files[alpha][SOURCE_RESOLUTION].get("png") or files[alpha][SOURCE_RESOLUTION]["jpg"]
        mask = folder / f"{asset}_{alpha}{Path(source['url']).suffix}"
        download(source["url"], mask)
        combined = folder / f"{asset}_{prefix}diff_alpha.png"
        if not combined.exists() or combined.stat().st_mtime < max(mask.stat().st_mtime, maps["diff"].stat().st_mtime):
            from PIL import Image
            colour = Image.open(maps["diff"]).convert("RGB")
            colour.putalpha(Image.open(mask).convert("L").resize(colour.size))
            colour.save(combined)
        maps["diff"] = combined
    return fbx, maps


def cook_textures(name, maps, size):
    """KTX2 colour, normal and mask beside each other; skipped when newer than the source."""
    cook = tool("TextureCook")
    TEXTURES.mkdir(parents=True, exist_ok=True)
    out = {}
    for tag, usage, suffix in (("diff", "color", "Color"), ("nor_gl", "normal", "Normal"), ("arm", "mask", "ORM")):
        target = TEXTURES / f"{name}_{suffix}.ktx2"
        if not target.exists() or target.stat().st_mtime < maps[tag].stat().st_mtime:
            command = [str(cook), "--usage", usage, "--max-size", str(size)]
            if usage == "mask":
                command += ["--toksvig", str(maps["nor_gl"])]
            subprocess.run([*command, str(maps[tag]), str(target)], check=True, stdout=subprocess.DEVNULL)
        out[tag] = wa.asset_path(target)
    return out


def cluster_level(source, target_path, target):
    """A detail level by vertex clustering, for models PropCook cannot reduce (hard-surface
    models are many small UV islands, and its simplifier never collapses across a seam):
    vertices in one grid cell become the one nearest the cell's mean, with its normal and
    uv; the cell size is searched so about `target` triangles are left. Coarser than edge
    collapse and the texture smears across seams, which is fine at the 20-60 m and beyond
    these levels are drawn at. Returns the triangle count."""
    raw = Path(source).read_bytes()
    magic, version, count, index_count = struct.unpack_from("<4I", raw, 0)
    stride = wa.VERTEX_FLOATS * 4
    vertices = np.frombuffer(raw, np.uint8, count * stride, 16).reshape(count, stride)
    indices = np.frombuffer(raw, np.uint32, index_count, 16 + count * stride).reshape(-1, 3).astype(np.int64)
    positions = np.frombuffer(vertices[:, :12].tobytes(), np.float32).reshape(count, 3).astype(np.float64)
    low = positions.min(axis=0)

    def clustered(cell):
        keys = np.floor((positions - low) / cell).astype(np.int64)
        _, group = np.unique(keys, axis=0, return_inverse=True)
        group = group.reshape(-1)
        groups = group.max() + 1
        mean = np.stack([np.bincount(group, positions[:, k], groups) for k in range(3)], axis=1) /             np.bincount(group, minlength=groups)[:, None]
        distance = np.linalg.norm(positions - mean[group], axis=1)
        order = np.lexsort((distance, group))            # per group, the nearest first
        first = np.ones(len(order), bool)
        first[1:] = group[order][1:] != group[order][:-1]
        representative = order[first]                    # one vertex per group, in group order
        triangles = group[indices]
        keep = (triangles[:, 0] != triangles[:, 1]) & (triangles[:, 1] != triangles[:, 2]) &             (triangles[:, 0] != triangles[:, 2])
        triangles = triangles[keep]
        _, unique = np.unique(np.sort(triangles, axis=1), axis=0, return_index=True)
        return representative, triangles[np.sort(unique)]

    size = float((positions.max(axis=0) - low).max())
    small, large = size / 512, size / 2
    for _ in range(18):
        cell = (small * large) ** 0.5
        representative, triangles = clustered(cell)
        if len(triangles) > target:
            small = cell
        else:
            large = cell
    representative, triangles = clustered(large)
    used, remap = np.unique(triangles.reshape(-1), return_inverse=True)
    Path(target_path).write_bytes(struct.pack("<4I", magic, version, len(used), triangles.size) +
                                  vertices[representative[used]].tobytes() + remap.astype(np.uint32).tobytes())
    return len(triangles)


def lay_flat(mesh):
    """Turns a cooked mesh a quarter about x (what stood along y lies along z) and puts
    its pivot back on the ground under its centre: wheels are modelled standing."""
    raw = bytearray(Path(mesh).read_bytes())
    count = struct.unpack_from("<4I", raw, 0)[2]
    data = np.frombuffer(raw, np.float32, count * wa.VERTEX_FLOATS, 16).reshape(count, wa.VERTEX_FLOATS).copy()
    for first in (0, 3, 8):   # position, normal, tangent
        y, z = data[:, first + 1].copy(), data[:, first + 2].copy()
        data[:, first + 1], data[:, first + 2] = -z, y
    data[:, 1] -= data[:, 1].min()
    data[:, 2] -= (data[:, 2].min() + data[:, 2].max()) / 2
    raw[16:16 + data.nbytes] = data.tobytes()
    Path(mesh).write_bytes(raw)


def collider(mesh):
    """A box collider and a static body fitted to the mesh."""
    return collider_of(wa.read_native_mesh(mesh)[0])


def collider_of(positions):
    """A box collider and a static body fitted to the points."""
    low, high = positions.min(axis=0), positions.max(axis=0)
    low[1] = max(low[1], 0.0)   # the part sunk below the pivot is in the ground
    centre, size = (low + high) / 2, np.maximum(high - low, 0.02)
    numbers = lambda v: " ".join(f"{x:.4g}" for x in v)
    return (
        '      <components:PrimitiveObjectCollider PrimitiveObjectCollider.collisionEnabled="true" '
        'PrimitiveObjectCollider.shape="Box" PrimitiveObjectCollider.bendGrass="false">\n'
        f'        <PrimitiveObjectCollider.center _arrayEncoding="spaceSeparatedNumbers">{numbers(centre)}'
        '</PrimitiveObjectCollider.center>\n'
        f'        <PrimitiveObjectCollider.size _arrayEncoding="spaceSeparatedNumbers">{numbers(size)}'
        '</PrimitiveObjectCollider.size>\n'
        '      </components:PrimitiveObjectCollider>\n'
        '      <components:RigidBody RigidBody.bodyType="Static" RigidBody.mass="1" RigidBody.useGravity="false" '
        'RigidBody.friction="0.85" RigidBody.restitution="0" />'), size


def cook_material(name, maps, alpha, texture_size, tint=None):
    """The textures and material of one texture set (`alpha`: masked and double-sided)."""
    textures = cook_textures(name, maps, texture_size)
    masked = {"alphaMode": "Mask", "alphaCutoff": 0.5} if alpha else {}
    return wa.write_material(
        MATERIALS / f"{name}.material", baseColor=tint or [1.0, 1.0, 1.0],
        baseColorTexture=textures["diff"], normalTexture=textures["nor_gl"],
        metallicRoughnessTexture=textures["arm"], occlusionTexture=textures["arm"],
        metallic=1.0, roughness=1.0, normalScale=1.0, useVertexColors=False,
        doubleSided=bool(alpha), **masked)


def cook_levels(fbx, name, nodes, merge, lods, material_index=None):
    """PropCook's levels of the nodes (split: one prop per node, <name>_NN), cleaned up;
    returns {prop: [level meshes]}."""
    split = (["--split", "--only", ",".join(str(n) for n in nodes)] if nodes else
             ["--only", ",".join(str(n) for n in merge)] if merge else [])
    if material_index is not None:
        split += ["--material-index", str(material_index)]
    subprocess.run([str(tool("PropCook")), str(fbx), str(MESHES), "--name", name, *split,
                    "--lods", ",".join(str(t) for t in lods), "--sink", "0",
                    "--mesh-asset", wa.asset_path(MESHES)], check=True, stdout=subprocess.DEVNULL)
    out = {}
    for prop in ([f"{name}_{i + 1:02d}" for i in range(len(nodes))] if nodes else [name]):
        levels = [MESHES / f"{prop}_LOD{k}.mesh" for k in range(len(lods))]
        levels = [level for level in levels if level.exists()]
        # Levels PropCook left well above their target: clustered from the level before.
        for k in range(1, len(levels)):
            if len(wa.read_native_mesh(levels[k])[4]) > 1.3 * lods[k]:
                cluster_level(levels[k - 1], levels[k], lods[k])
        out[prop] = levels
    return out


def cook(asset, name, size_class, options, list_only):
    """One asset's props. options "parts" ([{maps, index, alpha}]): a model whose nodes use
    several texture sets, each set's faces (material slot `index`) cooked as one part of the
    same prefab (posts and wire of a fence panel); the parts share the pivot."""
    lods, distances, texture_size = CLASSES[size_class]
    parts_of = options.get("parts") or [dict(maps=options.get("maps", ""), alpha=options.get("alpha"))]
    sources = [fetch(asset.split(":")[0], part.get("maps", ""), part.get("alpha")) for part in parts_of]
    fbx = sources[0][0]
    if list_only:
        subprocess.run([str(tool("PropCook")), str(fbx), str(MESHES), "--list"], check=True)
        return []
    for folder in (MESHES, MATERIALS, PREFABS):
        folder.mkdir(parents=True, exist_ok=True)
    nodes = tuple(options.get("nodes", ()))
    merge = tuple(options.get("merge", ()))
    several = len(parts_of) > 1
    cooked = []   # per part: (material, {prop: levels})
    for k, (part, (_, maps)) in enumerate(zip(parts_of, sources)):
        stem = f"{name}_{part['maps'].rstrip('_')}" if several else name
        material = cook_material(stem, maps, part.get("alpha"), texture_size, options.get("tint"))
        levels = cook_levels(fbx, stem, nodes, merge, lods, part.get("index") if several else None)
        cooked.append((material, {prop[len(stem):]: found for prop, found in levels.items()}))
    rows = []
    for suffix in cooked[0][1]:
        prop = name + suffix
        all_levels = [found[suffix] for _, found in cooked if found.get(suffix)]
        for levels in all_levels:
            if options.get("lay"):
                for level in levels:
                    lay_flat(level)
        # The collider round every part (the box of their first levels together).
        positions = np.concatenate([wa.read_native_mesh(levels[0])[0] for levels in all_levels])
        extra, size = collider_of(positions)
        parts = [dict(mesh=wa.asset_path(found[suffix][0]), lods=[wa.asset_path(level) for level in found[suffix][1:]],
                      material=wa.engine_path(material), lod1=distances[0], lod2=distances[1])
                 for material, found in cooked if found.get(suffix)]
        lod_policy.apply_parts(parts, max(size))      # levels and distances by the shared rule
        if prop in IMPOSTORS:
            extra += "\n" + wa.solid_impostor_component(prop, "Assets/Apocalypse/Props", view_size=64)
        wa.write_prefab(PREFABS / f"{prop}.prefab", prop, parts, extra)
        triangles = [sum(len(wa.read_native_mesh(levels[k])[4]) for levels in all_levels if k < len(levels))
                     for k in range(max(len(levels) for levels in all_levels))]
        rows.append((prop, asset.split(":")[0], size_class, size, triangles))
        print(f"{prop}: {' / '.join(str(t) for t in triangles)} triangles, "
              f"{size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} m")
    return rows


def write_attribution(rows, merge=False):
    """The props' ATTRIBUTION.md; merge (an --only run) keeps the other props' rows, in PROPS order."""
    if merge and (MODELS / "ATTRIBUTION.md").exists():
        cooked = {row[0] for row in rows}
        kept = [line for line in (MODELS / "ATTRIBUTION.md").read_text(encoding="utf-8").splitlines()
                if line.startswith("| ") and not line.startswith("| Prefab ")
                and line.split("|")[1].strip() not in cooked]
    else:
        kept = []
    lines = ["# Apocalypse props: sources", "",
             "Scanned models from [Poly Haven](https://polyhaven.com), CC0 1.0 (public domain). Cooked by",
             "`tools/apocalypse_props.py`; the sources are downloaded to `.local/polyhaven/` and not kept in git.", "",
             "| Prefab | Poly Haven asset | Class | Size (m) | Triangles per level |", "|---|---|---|---|---|"]
    table = {line.split("|")[1].strip(): line for line in kept}
    for prop, asset, size_class, size, triangles in rows:
        table[prop] = (f"| {prop} | [{asset}](https://polyhaven.com/a/{asset}) | {size_class} | "
                       f"{size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} | {' / '.join(str(t) for t in triangles)} |")
    order = [entry[0] for entry in PROPS.values()]

    def rank(prop):
        # A prop's place in PROPS (a split model's parts, Name_01..., after their name).
        base = next((k for k, name in enumerate(order) if prop == name or prop.startswith(name + "_")), len(order))
        return base, prop
    lines += [table[prop] for prop in sorted(table, key=rank)]
    (MODELS / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


# The road kit's props (tools/apocalypse_road_kit.py: sidewalk rubbish, hydrant, barriers) carry
# an Impostor, 64 px views as they are small (baked by tools/bake_octahedral_impostors.py --all):
# the road kit draws it past an item's impostor distance.
IMPOSTORS = {
    "TrashBag", "CardboardBox", "TrashCan_Rusted", "Tyre_Old", "Can_Rusted", "Crate_Wood", "Barrel_Rusted",
    "Barrel_Dented", "Sofa_Dumped", "Television_Old", "PlasticChair", "CementBag", "Wheelchair", "BedFrame_Old",
    "Jerrycan", "WheelRim_Rusted", "Hydrant_Aged", "RoadBarrier_A", "RoadBarrier_B",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="comma-separated asset ids")
    parser.add_argument("--list", action="store_true", help="list mesh nodes and sizes, cook nothing")
    args = parser.parse_args()
    wanted = set(args.only.split(",")) if args.only else None
    rows = []
    for asset, (name, size_class, *options) in PROPS.items():
        if wanted and asset not in wanted and asset.split(":")[0] not in wanted:
            continue
        print(f"{asset}:")
        rows += cook(asset, name, size_class, options[0] if options else {}, args.list)
    if rows and not args.list:
        write_attribution(rows, merge=bool(wanted))


if __name__ == "__main__":
    main()
