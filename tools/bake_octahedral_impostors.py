#!/usr/bin/env python3
"""Bake impostors for objects and prefabs that carry an Impostor component.

Editor: Tools > Bake impostors... runs this script. Every setting comes from the
Impostor component (Engine/Core/Components/Mesh/Impostor.h): layout, views, view
size, foliage shading, occlusion floor, tint of a new material, name, output
folder and impostor prefab. Two sources:
  --prefab X.prefab   a prefab whose root object carries an Impostor; its parts
                      (Mesh + Material on the root and, with includeChildren,
                      its children, each moved by its transforms) are read from the file.
  --jobs file.json    scene objects, written by the editor: each object's parts
                      (mesh, material, matrix into the object's frame) and its
                      Impostor settings (see bake_job).
  --all               every prefab under Assets with an Impostor (Bake on).
  --list              those prefabs and whether each is baked.

Each impostor: views of the parts' LOD0 in the component's layout (LAYOUTS),
each FRAME pixels square, in one colour/alpha atlas and one normal atlas. The
alpha cutoff is chosen so the baked views cover what LOD0 covers (fair
visibility: a far tree lets through what a near one does). Foliage shading
adds normals rounded toward the crown and occlusion darker deep inside the
crown and low down (a far tree's dark interior that near levels get from the
sun's shadow). Written to
  <out_folder>/Meshes/<Name>_Impostor.mesh
  <out_folder>/Materials/<Name>_Impostor.material
  <out_folder>/Textures/<Name>_Octa_{Color,Normal}.ktx2
  the impostor prefab (prefabOutput, default <out_folder>/Prefabs/<Name>_Impostor.prefab)
An existing impostor material keeps its own settings (tint, translucency,
...); only its textures and cutoff are rewritten. Sources and previews go to
.local/woodland-gen/octahedral.

Hemisphere view (i, j) looks from the direction that decodes from (i, j) /
(GRID - 1) (u' = u - 0.5, v' = v - 0.5, x = u' + v', z = u' - v',
y = 1 - |x| - |z|); every layout's camera basis is forward = the view
direction, right = normalize(cross(up0, forward)) with up0 = +Y (or -Z at the
poles), up = cross(forward, right). ObjectVertex.hlsli decodes the same way:
keep the two in step.

The camera-facing mesh is three quads (6 triangles). Vertex data the shader reads:
  uv            the quad corner, 0..1 (v down)
  uvChannels[2] centre (object space) and radius
  uvChannels[3] GRID, quad index (0-2), layout
Positions only give the mesh its bounds (a cube round the object); the vertex
shader places the quads. Cross layouts are fixed quads (uvChannels[3].x 0).

The impostor is its own prefab, never a level of the source prefab (near and
mid trees must not change picture as the camera moves round them).

Usage: python tools/bake_octahedral_impostors.py [--assets dir] [--prefab path ...] [--jobs objects.json] [--all] [--list]
--assets: a project's Assets folder (the editor passes the open one's); default: the engine's.
"""
from __future__ import annotations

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
CUTOFF = 0.4
SUPERSAMPLE = 2
TEXTURE_MAX = 1024
_textures: dict = {}


def use_assets(folder: Path):
    """Bake into another Assets folder (a project's): prefabs there name materials "Assets/..."."""
    folder = folder.resolve()
    if folder == wa.ASSETS.resolve():
        return
    wa.ASSETS = folder
    wa.ROOT = folder.parent
    wa.WORK = folder.parent / ".local" / "woodland-gen"


def load_texture(asset: str) -> wa.Texture | None:
    """A material texture as linear RGBA (sRGB colour textures)."""
    if not asset:
        return None
    if asset in _textures:
        return _textures[asset]
    path = wa.ASSETS / asset.removeprefix("Assets/")
    png = path.with_suffix(".png")
    if path.suffix.lower() in (".jpg", ".jpeg", ".tga", ".bmp") and path.exists():
        # Source images other than PNG (scene props): Pillow reads them.
        from PIL import Image
        image = np.asarray(Image.open(path).convert("RGBA"), dtype=np.float64) / 255.0
        factor = 1
        while image.shape[0] // factor > TEXTURE_MAX:
            factor *= 2
        if factor > 1:
            image = wa.downsample(image, factor)
    elif png.exists():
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
        (wa.WORK / "octahedral").mkdir(parents=True, exist_ok=True)
        raw_path = (wa.WORK / "octahedral") / (path.stem + ".rgba")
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


# The Impostor component's fields and defaults (Impostor.h).
IMPOSTOR_DEFAULTS = {
    "bake": True, "show": True, "layout": 0, "views": 8, "viewSize": 128, "includeChildren": True,
    "foliageShading": False, "occlusionFloor": 0.15, "tint": 1.0, "name": "",
    "outputFolder": "Assets/Models/Impostors", "prefabOutput": "",
}


def prefab_impostor(prefab: Path):
    """(settings, root element) of the Impostor on a prefab's root, or (None, root)."""
    root = ET.parse(prefab).getroot().find("object")
    components = root.find("components") if root is not None else None
    element = components.find(NS + "Impostor") if components is not None else None
    if element is None:
        return None, root
    settings = dict(IMPOSTOR_DEFAULTS)
    for key, default in IMPOSTOR_DEFAULTS.items():
        value = element.get("Impostor." + key)
        if value is None:
            continue
        if isinstance(default, bool):
            settings[key] = value.strip().lower() in ("true", "1")
        elif isinstance(default, int):
            settings[key] = int(float(value))
        elif isinstance(default, float):
            settings[key] = float(value)
        else:
            settings[key] = value
    if not settings["name"]:
        settings["name"] = root.get("name") or prefab.stem
    return settings, root


def _vector(transform, tag: str, default: float):
    element = transform.find(tag) if transform is not None else None
    if element is None:
        return [default] * 3
    numbers = [float(x.text) for x in element.findall("item")] or         [float(x) for x in (element.text or "").split()]
    return (numbers + [default] * 3)[:3]


def local_matrix(node) -> np.ndarray:
    """A node's local matrix as Transform::ComposeLocalMatrix builds it:
    T * Rz * Ry * Rx * S, rotation in radians."""
    transform = node.find("transform")
    position = _vector(transform, "Transform.position", 0.0)
    rx, ry, rz = _vector(transform, "Transform.rotation", 0.0)
    scale = _vector(transform, "Transform.scale", 1.0)

    def rotation(axis: int, angle: float) -> np.ndarray:
        c, s = np.cos(angle), np.sin(angle)
        m = np.eye(4)
        a, b = [(1, 2), (2, 0), (0, 1)][axis]
        m[a, a], m[a, b], m[b, a], m[b, b] = c, -s, s, c
        return m

    t = np.eye(4)
    t[:3, 3] = position
    return t @ rotation(2, rz) @ rotation(1, ry) @ rotation(0, rx) @ np.diag([*scale, 1.0])


def prefab_parts(root, include_children: bool):
    """(mesh asset, material asset, matrix) of the root's parts and, with
    include_children, every enabled child's. matrix (16 floats, column-major)
    takes a part into the root's frame, None for the root itself."""
    parts = []

    def visit(node, to_root):
        components = node.find("components")
        mesh = components.find(NS + "Mesh") if components is not None else None
        material = components.find(NS + "Material") if components is not None else None
        if mesh is not None and material is not None and mesh.get("Mesh.file") and                 material.get("Material.materialAsset"):
            matrix = None
            if to_root is not None and not np.allclose(to_root, np.eye(4), atol=1e-9):
                matrix = to_root.T.reshape(-1).tolist()   # column-major
            parts.append((mesh.get("Mesh.file"), material.get("Material.materialAsset"), matrix))
        if to_root is None and not include_children:
            return
        children = node.find("children")
        for child in (children if children is not None else []):
            if child.get("enabled", "true") != "false":
                parent = to_root if to_root is not None else np.eye(4)
                visit(child, parent @ local_matrix(child))

    visit(root, None)
    return parts


def impostor_prefabs():
    """Every prefab under Assets whose root has an Impostor."""
    found = []
    for prefab in sorted(wa.ASSETS.rglob("*.prefab")):
        try:
            if "components:Impostor" not in prefab.read_text(encoding="utf-8", errors="ignore"):
                continue
            settings, _ = prefab_impostor(prefab)
        except ET.ParseError:
            continue
        if settings is not None:
            found.append((prefab, settings))
    return found


def resolve(asset: str) -> Path:
    """A path as prefabs write it ("Assets/...", "Assets/...")."""
    if asset.startswith("Assets/"):
        return wa.ASSETS / asset.removeprefix("Assets/")
    return wa.ROOT / asset


def surface(mesh_asset: str, material: dict | str, matrix=None):
    """One part: a native mesh and its material (a .material asset path, a
    .material file's keys, or a Material component's: "diffuse" for
    "baseColor"), moved by matrix (16 floats, column-major) when given."""
    if isinstance(material, str):
        material = json.loads(resolve(material).read_text(encoding="utf-8"))
    p, n, uv, c, idx = wa.read_native_mesh(resolve(mesh_asset))
    if matrix is not None:
        m = np.asarray(matrix, dtype=np.float64).reshape(4, 4).T   # column-major in
        p = (np.asarray(p) @ m[:3, :3].T + m[:3, 3]).astype(np.asarray(p).dtype)
        normal_matrix = np.linalg.inv(m[:3, :3]).T
        n = np.asarray(n) @ normal_matrix.T
        n = (n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)).astype(p.dtype)
    masked = material.get("alphaMode") == "Mask"
    base = material.get("baseColor", material.get("diffuse", [1, 1, 1]))
    return wa.Surface(p, n, uv, c, idx, texture=load_texture(material.get("baseColorTexture", "")),
                      base_color=list(base)[:3],
                      alpha_cutoff=material.get("alphaCutoff", 0.5) if masked else 0.0,
                      use_vertex_colors=bool(material.get("useVertexColors", False)))




# A new impostor material (an existing one keeps its own settings): foliage-
# shaded impostors get NEW_MATERIAL, solid ones NEW_SOLID_MATERIAL; baseColor
# is the component's tint.
NEW_SOLID_MATERIAL = {
    "version": 1, "baseColor": [1.0, 1.0, 1.0], "specularModel": "MetallicRoughness", "metallic": 0,
    "roughness": 0.8, "castsShadows": True, "alphaEdgeFade": 1.0,
}
NEW_MATERIAL = {
    "version": 1, "baseColor": [1.0] * 3, "ambientColor": [0.1, 0.115, 0.065],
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


# Capture layouts (Impostor::layout; the mesh's uvChannels[3].z for the
# camera-facing ones, which ObjectVertex.hlsli decodes the same way):
#   hemisphere  GRID x GRID octahedral views over the upper half (trees)
#   sphere      GRID x GRID octahedral views over every direction
#   ring        GRID views round the vertical axis, level, in a ceil(sqrt) atlas
#   billboard   one side view, turned to face the camera round the vertical axis
#   cross       GRID (2 or 3) fixed planes: front, side (and top), no turning
LAYOUTS = ("hemisphere", "sphere", "ring", "billboard", "cross")


def basis(forward):
    """right, up of a view looking back along forward (as the shader builds it)."""
    forward = np.asarray(forward, dtype=np.float64)
    forward = forward / np.linalg.norm(forward)
    up0 = np.array([0.0, 0.0, -1.0]) if abs(forward[1]) > 0.999 else np.array([0.0, 1.0, 0.0])
    right = np.cross(up0, forward)
    right /= np.linalg.norm(right)
    return forward, right, np.cross(forward, right)


def view_basis(i: int, j: int, grid: int):
    """forward, right, up of hemisphere view (i, j): as Object.hlsl decodes it."""
    u, v = i / (grid - 1) - 0.5, j / (grid - 1) - 0.5
    x, z = u + v, u - v
    return basis([x, max(1.0 - abs(x) - abs(z), 0.0), z])


def sphere_direction(i: int, j: int, grid: int):
    """Direction of full-sphere view (i, j): octahedral, folded below the equator."""
    px, pz = i / (grid - 1) * 2 - 1, j / (grid - 1) * 2 - 1
    height = 1.0 - abs(px) - abs(pz)
    if height < 0:
        px, pz = (1 - abs(pz)) * (1 if px >= 0 else -1), (1 - abs(px)) * (1 if pz >= 0 else -1)
    return [px, height, pz]


def layout_views(layout: str, grid: int):
    """(atlas cells per side, [(column, row, forward, right, up), ...])."""
    if layout == "hemisphere":
        return grid, [(i, j, *view_basis(i, j, grid)) for j in range(grid) for i in range(grid)]
    if layout == "sphere":
        return grid, [(i, j, *basis(sphere_direction(i, j, grid))) for j in range(grid) for i in range(grid)]
    if layout == "ring":
        cells = math.ceil(math.sqrt(grid) - 1e-4)
        views = []
        for k in range(grid):
            angle = 2 * math.pi * k / grid
            views.append((k % cells, k // cells, *basis([math.cos(angle), 0.0, math.sin(angle)])))
        return cells, views
    if layout == "billboard":
        return 1, [(0, 0, *basis([0.0, 0.0, 1.0]))]
    if layout == "cross":
        directions = ([0.0, 0.0, 1.0], [1.0, 0.0, 0.0], [0.0, 1.0, 0.0])[:max(2, min(grid, 3))]
        return 2, [(k % 2, k // 2, *basis(d)) for k, d in enumerate(directions)]
    raise SystemExit(f"unknown layout {layout} (one of {', '.join(LAYOUTS)})")


def bake_settings(name: str, surfaces, settings: dict, material_hint: dict | None = None):
    """Bakes surfaces with an Impostor's settings (prefab_impostor's keys)."""
    out = resolve(settings["outputFolder"] or IMPOSTOR_DEFAULTS["outputFolder"])
    prefab_out = resolve(settings["prefabOutput"]) if settings["prefabOutput"] else \
        out / "Prefabs" / f"{name}_Impostor.prefab"
    foliage = bool(settings["foliageShading"])
    new_material = dict(NEW_MATERIAL if foliage else NEW_SOLID_MATERIAL)
    new_material["baseColor"] = [float(settings["tint"])] * 3
    if not foliage and material_hint:
        for key in ("metallic", "roughness"):
            if key in material_hint:
                new_material[key] = material_hint[key]
    layout = LAYOUTS[max(0, min(int(settings["layout"]), len(LAYOUTS) - 1))]
    bake_surfaces(name, surfaces, int(settings["views"]), int(settings["viewSize"]), prefab_out,
                  out / "Meshes" / f"{name}_Impostor.mesh", out / "Materials" / f"{name}_Impostor.material",
                  out / "Textures", foliage, new_material, layout, float(settings["occlusionFloor"]))


def bake(prefab: Path):
    """A prefab carrying an Impostor on its root, with that component's settings."""
    settings, root = prefab_impostor(prefab)
    if settings is None:
        raise SystemExit(f"{prefab}: no Impostor component on its root object (add one in the prefab)")
    parts = prefab_parts(root, bool(settings["includeChildren"]))
    if not parts:
        print(f"{prefab.stem}: no Mesh + Material parts; skipped")
        return
    bake_settings(settings["name"], [surface(mesh, material, matrix) for mesh, material, matrix in parts], settings)


def bake_surfaces(name: str, surfaces, grid: int, frame: int, impostor_prefab: Path | None, mesh_path: Path,
                  material_path: Path, textures: Path, foliage: bool, new_material: dict | None = None,
                  layout: str = "hemisphere", occlusion_floor: float = 0.15):
    """Bakes the surfaces (in their object space) into mesh_path, material_path
    and textures; writes impostor_prefab when given. foliage: tree shading
    (darker deep inside and low down, normals rounded toward the centre).
    layout: see LAYOUTS (grid is views per side, views round, or planes)."""
    cells, views = layout_views(layout, grid)
    points = np.concatenate([s.p for s in surfaces if len(s.p)])
    lo, hi = points.min(axis=0), points.max(axis=0)
    center = (lo + hi) * 0.5
    radius = float(np.max(np.linalg.norm(points - center, axis=1))) * 1.02
    # Crown ellipsoid for the occlusion term: the foliage-height part of the
    # bounds (the trunk below the crown is shaded by its height term).
    half = np.maximum((hi - lo) * 0.5, 1e-3)
    size = frame * SUPERSAMPLE
    scale = size / (2.0 * radius)
    atlas = cells * frame
    color = np.zeros((atlas, atlas, 3))
    alpha = np.zeros((atlas, atlas))
    normals = np.zeros((atlas, atlas, 3))
    used = np.zeros((atlas, atlas), dtype=bool)
    full_coverage = 0.0  # LOD0's covered share of the full-resolution views
    for index, (i, j, forward, right, up) in enumerate(views):
        if True:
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
            if foliage:
                occlusion = (occlusion_floor + (1.0 - occlusion_floor) *
                             np.clip((depth_in_crown - 0.25) / 0.7, 0, 1) ** 0.8) * \
                    (0.72 + 0.28 * height)
                rounded = relative / np.maximum(depth_in_crown[..., None], 1e-6)
                n = wa.normalize(n * 0.55 + rounded * 0.45)
            else:
                occlusion = np.ones_like(height)
            full_coverage += float(a.mean()) / len(views)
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
            used[y0:y0 + frame, x0:x0 + frame] = True
            color[y0:y0 + frame, x0:x0 + frame] = c_small
            alpha[y0:y0 + frame, x0:x0 + frame] = a_small
            normals[y0:y0 + frame, x0:x0 + frame] = ts
        if (index + 1) % max(1, cells) == 0 or index + 1 == len(views):
            print(f"  {name}: view {index + 1}/{len(views)}", flush=True)
    # The cutoff at which the atlas covers what the full-resolution views
    # did (each atlas texel holds the covered share of its footprint).
    cutoff = CUTOFF
    lo_c, hi_c = 0.05, 0.95
    for _ in range(20):
        cutoff = 0.5 * (lo_c + hi_c)
        if float((alpha[used] >= cutoff).mean()) > full_coverage:
            lo_c = cutoff
        else:
            hi_c = cutoff
    cutoff = round(cutoff, 3)
    filled = wa.push_pull_fill(color, alpha)
    nfill = wa.normalize(wa.push_pull_fill(normals, alpha) + np.array([0, 0, 1e-6]))
    (wa.WORK / "octahedral").mkdir(parents=True, exist_ok=True)
    color_png = (wa.WORK / "octahedral") / f"{name}_Octa_Color.png"
    normal_png = (wa.WORK / "octahedral") / f"{name}_Octa_Normal.png"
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
    write_mesh(mesh_path, center, radius, grid, layout, views, cells)
    material = json.loads(material_path.read_text(encoding="utf-8")) if material_path.exists() \
        else dict(new_material or (NEW_MATERIAL if foliage else NEW_SOLID_MATERIAL))
    material.update(baseColorTexture=wa.asset_path(color_asset), normalTexture=wa.asset_path(normal_asset),
                    useVertexColors=False, alphaMode="Mask", alphaCutoff=cutoff,
                    normalScale=1.0, doubleSided=True, impostorBillboard=True)
    material_path.parent.mkdir(parents=True, exist_ok=True)
    material_path.write_text(json.dumps(material, indent=2) + "\n", encoding="utf-8", newline="\n")
    if impostor_prefab is not None:
        impostor_prefab.parent.mkdir(parents=True, exist_ok=True)
        impostor_prefab.write_text(PREFAB_TEMPLATE.format(
            name=name, mesh=wa.asset_path(mesh_path),
            material=material_path.resolve().relative_to(wa.ROOT.resolve()).as_posix()),
            encoding="utf-8", newline="\n")
    print(f"{name}: {layout}, {len(views)} views of {frame} px, radius {radius:.2f} m, cutoff {cutoff} "
          f"(LOD0 covers {full_coverage * 100:.1f} % of the views)")


def write_mesh(path: Path, center, radius: float, grid: int, layout: str = "hemisphere", views=(),
               cells: int = 1):
    """Camera-facing layouts: three quads the vertex shader places (positions
    span a cube round the object, for bounds only). Cross: one fixed quad per
    view through the centre, in that view's image plane, its atlas cell mapped."""
    corners = ((0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0))
    rows, indices = [], []
    if layout == "cross":
        for k, (i, j, forward, right, up) in enumerate(views):
            base = len(rows)
            for u, v in corners:
                vertex = np.zeros(wa.VERTEX_FLOATS, dtype=np.float32)
                position = np.asarray(center, dtype=np.float64) + (right * (u * 2 - 1) + up * (1 - v * 2)) * radius
                atlas_uv = ((i + u) / cells, (j + v) / cells)
                vertex[0:3] = position
                vertex[3:6] = forward
                vertex[6:8] = atlas_uv
                vertex[8:12] = (*right, -1)              # T = right, B = cross(N, T) * w = -up (v down)
                vertex[12:14] = atlas_uv
                vertex[14:18] = (1, 1, 1, 1)
                vertex[34:38] = (*atlas_uv, 0, 0)
                vertex[38:42] = (*atlas_uv, 0, 0)
                vertex[42:46] = (*center, radius)
                vertex[46:50] = (0, k, LAYOUTS.index(layout), 0)   # x 0: drawn as placed
                rows.append(vertex)
            indices += [base, base + 3, base + 2, base, base + 2, base + 1]
    else:
        planes = ((0, 1), (2, 1), (0, 2))  # XY, ZY, XZ: together the full cube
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
                vertex[46:50] = (grid if layout != "billboard" else 1, quad, LAYOUTS.index(layout), 0)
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


def bake_job(job: dict):
    """One scene object of a --jobs file (the editor's Impostor components):
    {"name", "parts": [{"mesh", "material": asset path or inline keys,
     "matrix": 16 floats, column-major, into the object's frame}],
     "layout" (LAYOUTS), "grid", "frame", "foliage", "occlusion_floor", "tint",
     "out_folder", "prefab_out"}. The older one-part form ("mesh", "material")
    is read too."""
    parts = job.get("parts") or [{"mesh": job["mesh"], "material": job["material"]}]
    surfaces = [surface(part["mesh"], part["material"], part.get("matrix")) for part in parts]
    first = parts[0]["material"]
    hint = json.loads(resolve(first).read_text(encoding="utf-8")) if isinstance(first, str) else first
    layout = job.get("layout", "hemisphere")
    settings = dict(IMPOSTOR_DEFAULTS, name=job["name"], layout=LAYOUTS.index(layout), views=int(job.get("grid", 8)),
                    viewSize=int(job.get("frame", 128)), foliageShading=bool(job.get("foliage", False)),
                    occlusionFloor=float(job.get("occlusion_floor", 0.15)), tint=float(job.get("tint", 1.0)),
                    outputFolder=job.get("out_folder") or IMPOSTOR_DEFAULTS["outputFolder"],
                    prefabOutput=job.get("prefab_out", ""))
    bake_settings(job["name"], surfaces, settings, hint)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    parser.add_argument("--prefab", action="append", default=[], help="a prefab with an Impostor on its root; repeatable")
    parser.add_argument("--jobs", help="JSON file of scene objects to bake with their own settings (see bake_job)")
    parser.add_argument("--all", action="store_true", help="every prefab under Assets with an Impostor (Bake on)")
    parser.add_argument("--list", action="store_true", help="list the prefabs with an Impostor and whether each is baked")
    parser.add_argument("--assets", help="the project's Assets folder (default: the engine's)")
    args = parser.parse_args()
    if args.assets:
        use_assets(Path(args.assets))
    if args.list:
        for prefab, settings in impostor_prefabs():
            target = resolve(settings["prefabOutput"]) if settings["prefabOutput"] else \
                resolve(settings["outputFolder"]) / "Prefabs" / f"{settings['name']}_Impostor.prefab"
            print(f"{wa.asset_path(prefab)}: {LAYOUTS[settings['layout']]} {settings['views']}, "
                  f"{settings['viewSize']} px, {'baked' if target.exists() else 'not baked'}")
        return
    jobs = json.loads(Path(args.jobs).read_text(encoding="utf-8"))["jobs"] if args.jobs else []
    prefabs = [resolve(p) if not Path(p).is_absolute() else Path(p) for p in args.prefab]
    if args.all:
        prefabs += [prefab for prefab, settings in impostor_prefabs() if settings["bake"]]
    if not prefabs and not jobs:
        parser.error("nothing to bake: --prefab, --jobs or --all")
    total = len(prefabs) + len(jobs)
    for index, prefab in enumerate(prefabs):
        print(f"[{index + 1}/{total}] {prefab.stem}", flush=True)
        bake(prefab)
    for index, job in enumerate(jobs):
        print(f"[{len(prefabs) + index + 1}/{total}] {job['name']}", flush=True)
        if not 1 <= int(job.get("grid", 8)) <= 64 or not 16 <= int(job.get("frame", 128)) <= 2048:
            raise SystemExit(f"{job['name']}: grid 1..64, frame 16..2048")
        bake_job(job)


if __name__ == "__main__":
    main()
