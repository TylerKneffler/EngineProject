#!/usr/bin/env python3
"""Bake hemi-octahedral impostors for trees (far-block stand-ins past TerrainManager::farImpostorDistance).

Editor: Tools > Bake tree impostors... runs this script.

For each tree prefab: GRID x GRID orthographic views of its LOD0 (the
prefab's base parts with their own textures) over the upper hemisphere, each
FRAME pixels square, in one colour/alpha atlas and one normal atlas. The
alpha cutoff is chosen so the baked views cover what LOD0 covers (fair
visibility: a far tree lets through what a near one does), with:
  * normals: the surfaces' normals, rounded toward the crown, in each view's
    tangent frame;
  * occlusion: darker deep inside the crown and low down, so a far tree has
    the dark interior its near levels get from the sun's shadow.

View (i, j) looks from the direction that decodes from (i, j) / (GRID - 1)
(hemi-octahedral: u' = u - 0.5, v' = v - 0.5, x = u' + v', z = u' - v',
y = 1 - |x| - |z|); its camera basis is forward = that direction,
right = normalize(cross(up0, forward)) with up0 = +Y (or -Z for the top
view), up = cross(forward, right). Object.hlsl (VSMain, octahedral impostor)
decodes the same way: keep the two in step.

The impostor mesh is three quads (6 triangles). Vertex data the shader reads:
  uv            the quad corner, 0..1 (v down)
  uvChannels[2] crown centre (object space) and radius
  uvChannels[3] GRID, quad index (0-2)
Positions only give the mesh its bounds (a cube round the crown); the vertex
shader places the quads.

The impostor is its own prefab, never a level of the tree's prefab (near and
mid trees must not change picture as the camera moves round them):
  <prefab folder>/Impostors/<Tree>.prefab         (what the far blocks look up)
Woodland trees (Prefabs/Woodland/<Family>/<Tree>.prefab) keep their assets
with the family:
  Models/Woodland/<Family>/Meshes/<Tree>_Impostor.mesh
  Models/Woodland/<Family>/Materials/<Tree>_Impostor.material
  Models/Woodland/<Family>/Textures/<Tree>_Octa_{Color,Normal}.ktx2
other prefabs under Models/Impostors/{Meshes,Materials,Textures}. An existing
impostor material keeps its own settings (tint, translucency, ...); only its
textures and cutoff are rewritten. Sources and previews go to
.local/woodland-gen/octahedral.

Usage: python tools/bake_octahedral_impostors.py [--only Name ...] [--prefab path ...]
                                                  [--grid 8] [--frame 128] [--list]
  (no --only/--prefab: every woodland tree)
"""
from __future__ import annotations

# Brightness of the baked views against the LOD1 meshes they replace: at one
# distance the impostors came out ~8 % brighter than LOD1 (mean luma 0.352 vs
# 0.326 at the ForestWall treeline, 2026-11-27), which read as the forest
# changing colour at the switch. Written into each impostor material's
# baseColor, so it is tunable in the editor.
IMPOSTOR_TINT = 0.92
# Brightness kept deep inside the crown (the occlusion term's floor). At 0.42
# the impostors came out flat and bright next to LOD1, whose crowns are dark
# inside from the sun's real self-shadowing (contrast 0.47 vs 0.76, foliage 19 %
# brighter at ForestWall with fixed exposure, 2026-11-27).
OCCLUSION_FLOOR = 0.15
import argparse
import json
import math
import struct
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402

NS = "{urn:engine-components}"
PREFABS = wa.ASSETS / "Prefabs" / "Woodland"
FAMILIES = ("Oaks", "Conifers", "Broadleaf")
WORK = wa.WORK / "octahedral"
CUTOFF = 0.4
SUPERSAMPLE = 2
TEXTURE_MAX = 1024
_textures: dict = {}


def load_texture(asset: str) -> wa.Texture | None:
    """A material texture as linear RGBA (sRGB colour textures)."""
    if not asset:
        return None
    if asset in _textures:
        return _textures[asset]
    path = wa.ASSETS / asset.removeprefix("Assets/")
    png = path.with_suffix(".png")
    if png.exists():
        image = wa.read_png(png)
        factor = 1
        while image.shape[0] // factor > TEXTURE_MAX:
            factor *= 2
        if factor > 1:
            a = image[..., 3:4]
            rgb = wa.downsample(image[..., :3] * a, factor) / np.maximum(wa.downsample(a, factor), 1e-6)
            image = np.concatenate([rgb, wa.downsample(a, factor)], axis=2)
    else:
        # Cooked KTX2 without its PNG source: TextureCook --decode.
        tool = wa.find_texture_cook()
        if tool is None:
            raise RuntimeError("TextureCook is needed to read " + asset)
        WORK.mkdir(parents=True, exist_ok=True)
        raw_path = WORK / (path.stem + ".rgba")
        subprocess.run([str(tool), "--decode", str(path), str(raw_path), str(TEXTURE_MAX)], check=True)
        raw = raw_path.read_bytes()
        assert raw[:4] == b"RGBA"
        width, height = struct.unpack_from("<II", raw, 4)
        image = np.frombuffer(raw, dtype=np.uint8, offset=12).reshape(height, width, 4) / 255.0
    image = np.array(image, dtype=np.float64)
    image[..., :3] = wa.srgb_to_linear(image[..., :3])
    texture = wa.Texture(image)
    _textures[asset] = texture
    return texture


def prefab_parts(prefab: Path):
    """(mesh element, material element) per part of a prefab."""
    root = ET.parse(prefab).getroot()
    for components in root.iter("components"):
        mesh = components.find(NS + "Mesh")
        material = components.find(NS + "Material")
        if mesh is not None and material is not None:
            yield mesh, material


def resolve(asset: str) -> Path:
    """A path as prefabs write it ("Assets/...", "Engine/Core/Assets/...")."""
    if asset.startswith("Assets/"):
        return wa.ASSETS / asset.removeprefix("Assets/")
    return wa.ROOT / asset


def tree_surfaces(prefab: Path):
    """The tree's LOD0: each part's base mesh and material."""
    surfaces = []
    for mesh_el, material_el in prefab_parts(prefab):
        mesh_asset = mesh_el.get("Mesh.file")
        material_asset = material_el.get("Material.materialAsset")
        if not mesh_asset or not material_asset:
            continue
        material = json.loads(resolve(material_asset).read_text(encoding="utf-8"))
        p, n, uv, c, idx = wa.read_native_mesh(resolve(mesh_asset))
        masked = material.get("alphaMode") == "Mask"
        surfaces.append(wa.Surface(p, n, uv, c, idx, texture=load_texture(material.get("baseColorTexture", "")),
                                   base_color=material.get("baseColor", [1, 1, 1])[:3],
                                   alpha_cutoff=material.get("alphaCutoff", 0.5) if masked else 0.0,
                                   use_vertex_colors=bool(material.get("useVertexColors", False))))
    return surfaces


def outputs(prefab: Path):
    """Where a prefab's impostor goes: (impostor prefab, mesh, material,
    textures folder), as files."""
    name = prefab.stem
    impostor_prefab = prefab.parent / "Impostors" / prefab.name
    try:
        family = prefab.resolve().relative_to(PREFABS.resolve()).parts[0]
        models = wa.ASSETS / "Models" / "Woodland" / family
    except (ValueError, IndexError):
        models = wa.ASSETS / "Models" / "Impostors"
    return (impostor_prefab, models / "Meshes" / f"{name}_Impostor.mesh",
            models / "Materials" / f"{name}_Impostor.material", models / "Textures")


# A new impostor material (an existing one keeps its own settings).
NEW_MATERIAL = {
    "version": 1, "baseColor": [IMPOSTOR_TINT] * 3, "ambientColor": [0.1, 0.115, 0.065],
    "specularModel": "MetallicRoughness", "metallic": 0, "roughness": 0.86,
    "foliageTranslucency": 0.7, "foliageColorVariation": 0.7, "foliageSpecular": 0.25,
    "castsShadows": True, "alphaEdgeFade": 1.0,
}

PREFAB_TEMPLATE = """<?xml version='1.0' encoding='utf-8'?>
<Prefab xmlns:components="urn:engine-components" version="1" type="prefab">
  <object name="{name}_Impostor" enabled="true">
    <components>
      </components>
    <children>
      <item name="Impostor" enabled="true">
        <transform>
          <Transform.position>
            <item>0</item>
            <item>0</item>
            <item>0</item>
          </Transform.position>
          <Transform.rotation>
            <item>0</item>
            <item>0</item>
            <item>0</item>
          </Transform.rotation>
          <Transform.scale>
            <item>1</item>
            <item>1</item>
            <item>1</item>
          </Transform.scale>
        </transform>
        <components>
          <components:Mesh Mesh.file="{mesh}" Mesh.useLightProbes="false" />
          <components:Material Material.materialAsset="{material}" />
        </components>
        <children />
      </item>
    </children>
    <transform>
      <Transform.position>
        <item>0</item>
        <item>0</item>
        <item>0</item>
      </Transform.position>
      <Transform.rotation>
        <item>0</item>
        <item>0</item>
        <item>0</item>
      </Transform.rotation>
      <Transform.scale>
        <item>1</item>
        <item>1</item>
        <item>1</item>
      </Transform.scale>
    </transform>
  </object>
</Prefab>
"""


def view_basis(i: int, j: int, grid: int):
    """forward, right, up of view (i, j): as Object.hlsl decodes it."""
    u, v = i / (grid - 1) - 0.5, j / (grid - 1) - 0.5
    x, z = u + v, u - v
    forward = np.array([x, max(1.0 - abs(x) - abs(z), 0.0), z])
    forward /= np.linalg.norm(forward)
    up0 = np.array([0.0, 0.0, -1.0]) if forward[1] > 0.999 else np.array([0.0, 1.0, 0.0])
    right = np.cross(up0, forward)
    right /= np.linalg.norm(right)
    up = np.cross(forward, right)
    return forward, right, up


def bake(prefab: Path, grid: int, frame: int):
    name = prefab.stem
    surfaces = tree_surfaces(prefab)
    if not surfaces:
        print(f"{name}: no mesh parts; skipped")
        return
    impostor_prefab, mesh_path, material_path, textures = outputs(prefab)
    points = np.concatenate([s.p for s in surfaces if len(s.p)])
    lo, hi = points.min(axis=0), points.max(axis=0)
    center = (lo + hi) * 0.5
    radius = float(np.max(np.linalg.norm(points - center, axis=1))) * 1.02
    # Crown ellipsoid for the occlusion term: the foliage-height part of the
    # bounds (the trunk below the crown is shaded by its height term).
    half = np.maximum((hi - lo) * 0.5, 1e-3)
    size = frame * SUPERSAMPLE
    scale = size / (2.0 * radius)
    atlas = grid * frame
    color = np.zeros((atlas, atlas, 3))
    alpha = np.zeros((atlas, atlas))
    normals = np.zeros((atlas, atlas, 3))
    full_coverage = 0.0  # LOD0's covered share of the full-resolution views
    for j in range(grid):
        for i in range(grid):
            forward, right, up = view_basis(i, j, grid)
            origin = (float(center @ right) - radius, float(center @ up) - radius)
            albedo, a, n, depth = wa.rasterize(surfaces, right, up, forward, origin, scale, (size, size))
            # Row 0 of the rasterizer is the lowest; images keep row 0 at the top.
            albedo, a, n, depth = albedo[::-1], a[::-1], n[::-1], depth[::-1]
            ys, xs = np.mgrid[0:size, 0:size]
            px = (xs + 0.5) / scale + origin[0]
            py = (size - ys - 0.5) / scale + origin[1]
            d = np.where(np.isfinite(depth), depth, 0.0)
            position = (right[None, None] * px[..., None] + up[None, None] * py[..., None] +
                        forward[None, None] * d[..., None])
            relative = (position - center) / half
            depth_in_crown = np.linalg.norm(relative, axis=-1)
            height = np.clip((position[..., 1] - lo[1]) / max(hi[1] - lo[1], 1e-3), 0, 1)
            occlusion = (OCCLUSION_FLOOR + (1.0 - OCCLUSION_FLOOR) *
                         np.clip((depth_in_crown - 0.25) / 0.7, 0, 1) ** 0.8) * \
                (0.72 + 0.28 * height)
            rounded = relative / np.maximum(depth_in_crown[..., None], 1e-6)
            n = wa.normalize(n * 0.55 + rounded * 0.45)
            full_coverage += float(a.mean()) / (grid * grid)
            # Downsample (alpha-weighted colour and normals).
            a_small = wa.downsample(a, SUPERSAMPLE)
            weight = np.maximum(a_small, 1e-6)[..., None]
            c_small = wa.downsample(albedo * (occlusion * a)[..., None], SUPERSAMPLE) / weight
            n_small = wa.normalize(wa.downsample(n * a[..., None], SUPERSAMPLE) + 1e-9)
            # Tangent frame of the quad: T = right, B = cross(N, T) * w = -up
            # (texture v grows downward), N = forward.
            ts = np.stack([n_small @ right, -(n_small @ up), n_small @ forward], axis=-1)
            ts[..., 2] = np.maximum(ts[..., 2], 0.05)
            ts = wa.normalize(ts)
            y0, x0 = j * frame, i * frame
            color[y0:y0 + frame, x0:x0 + frame] = c_small
            alpha[y0:y0 + frame, x0:x0 + frame] = a_small
            normals[y0:y0 + frame, x0:x0 + frame] = ts
        print(f"  {name}: row {j + 1}/{grid}", flush=True)
    # The cutoff at which the atlas covers what the full-resolution views
    # did (each atlas texel holds the covered share of its footprint).
    cutoff = CUTOFF
    lo_c, hi_c = 0.05, 0.95
    for _ in range(20):
        cutoff = 0.5 * (lo_c + hi_c)
        if float((alpha >= cutoff).mean()) > full_coverage:
            lo_c = cutoff
        else:
            hi_c = cutoff
    cutoff = round(cutoff, 3)
    filled = wa.push_pull_fill(color, alpha)
    nfill = wa.normalize(wa.push_pull_fill(normals, alpha) + np.array([0, 0, 1e-6]))
    WORK.mkdir(parents=True, exist_ok=True)
    color_png = WORK / f"{name}_Octa_Color.png"
    normal_png = WORK / f"{name}_Octa_Normal.png"
    wa.write_png(color_png, np.concatenate([wa.linear_to_srgb(filled), alpha[..., None]], axis=2))
    wa.write_png(normal_png, nfill * 0.5 + 0.5)
    # Alpha stays each texel's covered share at every mip (--alpha-fill):
    # the impostor shader tests it with hashed alpha as the leaves do, so its
    # coverage is LOD0's at every distance and a crown's gaps stay gaps. The
    # coverage-preserving rescale made far crowns a solid core (user,
    # 2026-11-27: ground visible through the trees hid at the impostor switch).
    color_asset = wa.cook(color_png, textures / f"{name}_Octa_Color.ktx2", "color", alpha_cutoff=cutoff,
                          alpha_fill=True)
    normal_asset = wa.cook(normal_png, textures / f"{name}_Octa_Normal.ktx2", "normal")
    write_mesh(mesh_path, center, radius, grid)
    material = json.loads(material_path.read_text(encoding="utf-8")) if material_path.exists() \
        else dict(NEW_MATERIAL)
    material.update(baseColorTexture=wa.asset_path(color_asset), normalTexture=wa.asset_path(normal_asset),
                    useVertexColors=False, alphaMode="Mask", alphaCutoff=cutoff,
                    normalScale=1.0, doubleSided=True, impostorBillboard=True)
    material_path.parent.mkdir(parents=True, exist_ok=True)
    material_path.write_text(json.dumps(material, indent=2) + "\n", encoding="utf-8", newline="\n")
    impostor_prefab.parent.mkdir(parents=True, exist_ok=True)
    impostor_prefab.write_text(PREFAB_TEMPLATE.format(
        name=name, mesh=wa.asset_path(mesh_path),
        material=material_path.resolve().relative_to(wa.ROOT.resolve()).as_posix()),
        encoding="utf-8", newline="\n")
    print(f"{name}: {grid}x{grid} views of {frame} px, radius {radius:.2f} m, cutoff {cutoff} "
          f"(LOD0 covers {full_coverage * 100:.1f} % of the views)")


def write_mesh(path: Path, center, radius: float, grid: int):
    """Three quads; positions span a cube round the crown (bounds only)."""
    corners = ((0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0))
    planes = ((0, 1), (2, 1), (0, 2))  # XY, ZY, XZ: together the full cube
    rows, indices = [], []
    for quad, (a, b) in enumerate(planes):
        base = len(rows)
        for u, v in corners:
            vertex = np.zeros(wa.VERTEX_FLOATS, dtype=np.float32)
            position = np.array(center, dtype=np.float64)
            position[a] += (u * 2 - 1) * radius
            position[b] += (1 - v * 2) * radius
            vertex[0:3] = position
            vertex[3:6] = (0, 0, 1)
            vertex[6:8] = (u, v)
            vertex[8:12] = (1, 0, 0, -1)
            vertex[12:14] = (u, v)
            vertex[14:18] = (1, 1, 1, 1)
            vertex[34:38] = (u, v, 0, 0)               # uvChannels[0]
            vertex[38:42] = (u, v, 0, 0)               # uvChannels[1]
            vertex[42:46] = (*center, radius)          # uvChannels[2]
            vertex[46:50] = (grid, quad, 0, 0)         # uvChannels[3]
            rows.append(vertex)
        # Counter-clockwise seen from the front (as MeshBuilder.quad): corners
        # run top-left, top-right, bottom-right, bottom-left.
        indices += [base, base + 3, base + 2, base, base + 2, base + 1]
    data = np.stack(rows)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as f:
        f.write(struct.pack("<4I", wa.NATIVE_MESH_MAGIC, wa.NATIVE_MESH_VERSION, len(data), len(indices)))
        f.write(data.tobytes())
        f.write(np.asarray(indices, dtype=np.uint32).tobytes())


def woodland_trees():
    return [p for family in FAMILIES for p in sorted((PREFABS / family).glob("*.prefab"))]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", action="append", default=[], help="a woodland tree (prefab name); repeatable")
    parser.add_argument("--prefab", action="append", default=[], help="any prefab (path); repeatable")
    parser.add_argument("--grid", type=int, default=8, help="views per side (8: 64 views)")
    parser.add_argument("--frame", type=int, default=128, help="pixels per view")
    parser.add_argument("--list", action="store_true", help="list the woodland trees and whether each has an impostor")
    args = parser.parse_args()
    if args.list:
        for prefab in woodland_trees():
            print(f"{prefab.parent.name}/{prefab.stem}: {'impostor' if outputs(prefab)[0].exists() else 'none'}")
        return
    prefabs = [p for p in woodland_trees() if p.stem in args.only] if args.only else []
    prefabs += [resolve(p) if not Path(p).is_absolute() else Path(p) for p in args.prefab]
    if not args.only and not args.prefab:
        prefabs = woodland_trees()
    missing = set(args.only) - {p.stem for p in prefabs}
    if missing:
        raise SystemExit("not a woodland tree: " + ", ".join(sorted(missing)))
    if not 2 <= args.grid <= 32 or not 16 <= args.frame <= 1024:
        raise SystemExit("--grid 2..32, --frame 16..1024")
    for index, prefab in enumerate(prefabs):
        print(f"[{index + 1}/{len(prefabs)}] {prefab.stem}", flush=True)
        bake(prefab, args.grid, args.frame)


if __name__ == "__main__":
    main()
