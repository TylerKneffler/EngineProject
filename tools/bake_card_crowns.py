#!/usr/bin/env python3
"""Bake card crowns: the trees' far mesh level, the same from every side.

Trees carry no impostor level: an octahedral impostor changes picture as the
camera moves round a tree, which near and mid trees must never do (user,
2026-11-27). Impostors came back on 2026-12-03 only as an optional far-block
stand-in past TerrainManager::farImpostorDistance (3-5 km; separate prefabs in
Prefabs/Woodland/<Family>/Impostors/, never a level of the tree's prefab).
A card crown is geometry: the
tree's leaves (LOD0) are grouped into patches (k-means over the leaf
triangles), and each patch becomes one flat alpha-tested card in the patch's
own plane (its least-variance axis, facing out of the crown), textured with an
orthographic render of that patch's leaves. The trunk keeps its own last mesh
level. Seen from anywhere the cards sit where the leaves were, so nothing
switches as the view moves.

Two card levels go into the prefab, after its mesh levels:
  <Tree>_Cards     the near bands' third (TerrainPrefabInstances.cpp: LOD0,
                   LOD1 and the level before the last), 16-48 patches;
  <Tree>_FarCards  (--far) the last level, what far blocks draw past the
                   loaded cells: a few big patches (--far-patches, default 6)
                   in a small atlas. Near crowns there cost 80-100 ms of GPU a
                   frame over a wide forest view (2026-11-27).
Trees whose last mesh is already light (conifers, saplings, small oaks: under
--min-vertices) get neither; their own last mesh serves both. Any old
impostor level in a prefab is taken out.

The cards' alpha cutoff is chosen so the cards cover what LOD0 covers from
six views (fair visibility: a far tree lets through what a near one does).

Writes, per tree:
  Models/Woodland/<Family>/Meshes/<Tree>_{Cards,FarCards}.mesh
  Models/Woodland/<Family>/Materials/<Tree>_{Cards,FarCards}.material
  Models/Woodland/<Family>/Textures/<Tree>_{Cards,FarCards}_{Color,Normal}.ktx2
  the prefab (the card level last; rerunning replaces it)
Sources and previews go to .local/woodland-gen/cards.

Usage: python tools/bake_card_crowns.py [--far [--far-patches 6]] [--only Name] [--atlas N]
                                         [--min-vertices 1000] [--dry-run]
                                         [--prefabs-only]  (only take impostor levels out)
"""
from __future__ import annotations

import argparse
import json
import math
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402

NS = "{urn:engine-components}"
PREFABS = wa.ASSETS / "Prefabs" / "Woodland"
FAMILIES = ("Oaks", "Conifers", "Broadleaf")
WORK = wa.WORK / "cards"
SUPERSAMPLE = 2
VERTEX_BYTES = 264


# --- prefab parts -----------------------------------------------------------

class Part:
    """One prefab part: its mesh/material elements and level lists."""

    def __init__(self, mesh_el, material_el):
        self.mesh_el, self.material_el = mesh_el, material_el
        self.base_mesh = mesh_el.get("Mesh.file") or ""
        self.base_material = material_el.get("Material.materialAsset") or ""
        self.lods = [item.text or "" for item in mesh_el.findall("Mesh.lodMeshes/item")]
        self.lod_materials = [item.text or "" for item in material_el.findall("Material.lodMaterials/item")]

    def material_json(self, level: int):
        asset = self.base_material
        if level > 0 and level - 1 < len(self.lod_materials) and self.lod_materials[level - 1]:
            asset = self.lod_materials[level - 1]
        return json.loads((wa.ROOT / asset).read_text(encoding="utf-8")) if asset else {}

    @property
    def is_leaves(self):
        return self.material_json(0).get("alphaMode") == "Mask"

    def mesh_at(self, level: int):
        if level == 0:
            return self.base_mesh
        return self.lods[level - 1] if level - 1 < len(self.lods) else ""


def prefab_parts(root):
    parts = []
    for components in root.iter("components"):
        mesh = components.find(NS + "Mesh")
        material = components.find(NS + "Material")
        if mesh is not None and material is not None:
            parts.append(Part(mesh, material))
    return parts


def level_count(parts):
    return 1 + max((len(p.lods) for p in parts), default=0)


def card_level(parts, suffix="_Cards"):
    """The level holding a previous bake's cards (`suffix`: _Cards or
    _FarCards), or None."""
    for part in parts:
        for index, entry in enumerate(part.lods):
            if entry.endswith(f"{suffix}.mesh"):
                return index + 1
    return None


def vertex_count(asset: str) -> int:
    if not asset:
        return 0
    path = wa.ASSETS / asset.removeprefix("Assets/")
    return len(path.read_bytes()) // VERTEX_BYTES if path.exists() else 0


def surface(part: Part, level: int):
    asset = part.mesh_at(level)
    if not asset or "Impostor" in asset:
        return None
    material = part.material_json(level)
    p, n, uv, c, idx = wa.read_native_mesh(wa.ASSETS / asset.removeprefix("Assets/"))
    masked = material.get("alphaMode") == "Mask"
    return wa.Surface(p, n, uv, c, idx, texture=wa.load_material_texture(material.get("baseColorTexture", "")),
                      base_color=material.get("baseColor", [1, 1, 1])[:3],
                      alpha_cutoff=material.get("alphaCutoff", 0.5) if masked else 0.0,
                      use_vertex_colors=bool(material.get("useVertexColors", False)))


# --- clustering ---------------------------------------------------------------

def kmeans(points, weights, k, iterations=30, seed=7):
    rng = np.random.default_rng(seed)
    # k-means++ seeding.
    centers = [points[rng.choice(len(points), p=weights / weights.sum())]]
    for _ in range(1, k):
        d = np.min(np.linalg.norm(points[:, None] - np.array(centers)[None], axis=2) ** 2, axis=1) * weights
        centers.append(points[rng.choice(len(points), p=d / d.sum())])
    centers = np.array(centers)
    for _ in range(iterations):
        labels = np.argmin(np.linalg.norm(points[:, None] - centers[None], axis=2), axis=1)
        for j in range(k):
            mask = labels == j
            if mask.any():
                centers[j] = np.average(points[mask], axis=0, weights=weights[mask])
    return labels


def card_basis(points, weights, crown_center):
    """Centroid, normal (out of the crown), right, up of a patch's plane."""
    centroid = np.average(points, axis=0, weights=weights)
    d = points - centroid
    cov = (d * weights[:, None]).T @ d / weights.sum()
    _, vectors = np.linalg.eigh(cov)
    normal = vectors[:, 0]
    if normal @ (centroid - crown_center) < 0:
        normal = -normal
    reference = np.array([0.0, 0.0, -1.0]) if abs(normal[1]) > 0.9 else np.array([0.0, 1.0, 0.0])
    right = wa.normalize(np.cross(reference, normal))
    up = np.cross(normal, right)
    return centroid, normal, right, up


# --- baking -----------------------------------------------------------------

class TopShade:
    """A simple shadow from straight above, baked into the cards' colour.

    The leaves are rendered top-down into a height map of the highest leaf
    over each point (blurred, so the shade is soft). A leaf `below` metres
    under that top is darkened toward SHADE_FLOOR as exp(-below / FALLOFF)
    falls off: the crown's top stays lit, its inside and underside darken,
    as the sun's own self-shadowing does on the mesh levels. Without it the
    flat cards read as one tone against the shadow they cast."""

    FLOOR = 0.45          # brightness kept deep in the crown
    FALLOFF = 3.0         # metres of foliage for most of the darkening
    PIXELS_PER_METRE = 4.0

    def __init__(self, surfaces):
        points = np.concatenate([s.p for s in surfaces if len(s.p)])
        lo, hi = points.min(axis=0), points.max(axis=0)
        self.x0, self.z0 = lo[0] - 1.0, lo[2] - 1.0
        size = (int(math.ceil((hi[0] - lo[0] + 2.0) * self.PIXELS_PER_METRE)),
                int(math.ceil((hi[2] - lo[2] + 2.0) * self.PIXELS_PER_METRE)))
        # Looking down: forward +Y (toward the camera above), right +X, up -Z;
        # row r holds -z = origin[1] + r / PIXELS_PER_METRE (__call__).
        right = np.array([1.0, 0.0, 0.0])
        up = np.array([0.0, 0.0, -1.0])
        forward = np.array([0.0, 1.0, 0.0])
        origin = (self.x0, -(self.z0 + size[1] / self.PIXELS_PER_METRE))
        _, a, _, depth = wa.rasterize(surfaces, right, up, forward, origin, self.PIXELS_PER_METRE, size)
        top = np.where(a > 0, depth, -np.inf)
        # Spread each top over its neighbours (soft edges), then blur.
        filled = np.where(np.isfinite(top), top, lo[1])
        self.top = wa.blur(filled, 2)
        self.origin = origin
        self.size = size

    def __call__(self, world):
        """Brightness (FLOOR..1) for world points (..., 3)."""
        col = ((world[..., 0] - self.origin[0]) * self.PIXELS_PER_METRE).astype(int)
        row = ((-world[..., 2] - self.origin[1]) * self.PIXELS_PER_METRE).astype(int)
        col = np.clip(col, 0, self.size[0] - 1)
        row = np.clip(row, 0, self.size[1] - 1)
        below = np.maximum(self.top[row, col] - world[..., 1], 0.0)
        return self.FLOOR + (1.0 - self.FLOOR) * np.exp(-below / self.FALLOFF)


def shelf_pack(sizes, width):
    """Positions (x, y) for rectangles (w, h) in rows of `width`; total height."""
    order = sorted(range(len(sizes)), key=lambda i: -sizes[i][1])
    positions = [None] * len(sizes)
    x = y = row = 0
    for i in order:
        w, h = sizes[i]
        if x + w > width:
            x, y, row = 0, y + row, 0
        positions[i] = (x, y)
        x += w
        row = max(row, h)
    return positions, y + row


def coverage(surfaces, center, radius, size=192):
    """Mean covered share over six views (four round, two from above)."""
    shares = []
    for yaw, pitch in ((0, 5), (90, 5), (180, 5), (270, 5), (45, 40), (225, 40)):
        a, p = math.radians(yaw), math.radians(pitch)
        forward = np.array([math.cos(p) * math.sin(a), math.sin(p), math.cos(p) * math.cos(a)])
        reference = np.array([0.0, 1.0, 0.0])
        right = wa.normalize(np.cross(reference, forward))
        up = np.cross(forward, right)
        scale = size / (2.0 * radius)
        origin = (float(center @ right) - radius, float(center @ up) - radius)
        _, alpha, _, _ = wa.rasterize(surfaces, right, up, forward, origin, scale, (size, size))
        shares.append(float(alpha.mean()))
    return float(np.mean(shares)), shares


def drop_level(parts, level: int):
    for part in parts:
        if level - 1 < len(part.lods):
            del part.lods[level - 1]
        if level - 1 < len(part.lod_materials):
            del part.lod_materials[level - 1]


def strip_impostors(parts) -> bool:
    """Takes any old impostor level out of the prefab (impostors are gone:
    they changed picture as the camera moved). True when one was there."""
    stripped = False
    while True:
        level = next((index + 1 for part in parts for index, entry in enumerate(part.lods)
                      if "Impostor" in entry), None)
        if level is None:
            return stripped
        drop_level(parts, level)
        stripped = True


def bake(prefab: Path, atlas_size: int, min_vertices: int, dry_run: bool, prefabs_only: bool = False,
         far: bool = False, far_patches: int = 6, far_without_near: bool = False):
    name = prefab.stem
    tree = ET.parse(prefab)
    parts = prefab_parts(tree.getroot())
    stripped = strip_impostors(parts)
    if prefabs_only:
        # Keep the cards already baked (now the last level); only the
        # impostor level goes.
        if stripped and not dry_run:
            write_prefab_levels(tree, prefab, parts)
        print(f"{name}: {'impostor level removed' if stripped else 'no impostor level'}; "
              f"{level_count(parts)} levels")
        return
    suffix = "_FarCards" if far else "_Cards"
    previous = card_level(parts, suffix)
    if previous is not None:
        # Rerun: take the old card level out, then bake again.
        drop_level(parts, previous)
    near_level = card_level(parts, "_Cards")
    far_level = card_level(parts, "_FarCards")
    leaves = [part for part in parts if part.is_leaves]
    if far:
        # The far crown: only trees with near cards get one (the others'
        # last mesh is already light and serves far blocks as it is). It
        # goes last; its trunk is the near card level's.
        if not leaves or (near_level is None and not far_without_near):
            print(f"{name}: no near card level; its last mesh is the far level (no far cards)")
            if (previous is not None or stripped) and not dry_run:
                write_prefab_levels(tree, prefab, parts)
            return
        # --far-without-near (conifers): the crown follows the last mesh
        # level, so the near bands keep LOD0, LOD1 and LOD2 and far blocks
        # draw the crown. Their LOD2 (150-240 triangles) on ~30k far trees
        # was ~5M triangles a frame, drawn twice (2026-11-28).
        card_index = level_count(parts)
        last_mesh = near_level if near_level is not None else card_index - 1
    else:
        # The near cards: after the last mesh level, before any far crown.
        card_index = far_level if far_level is not None else level_count(parts)
        last_mesh = card_index - 1
        last_vertices = sum(vertex_count(part.mesh_at(last_mesh)) for part in parts)
        if not leaves or last_vertices < min_vertices:
            print(f"{name}: last mesh level {last_mesh} has ~{last_vertices} vertices; it stays the far level (no cards)")
            if (previous is not None or stripped) and not dry_run:
                write_prefab_levels(tree, prefab, parts)
            return

    leaf_surfaces = [s for s in (surface(part, 0) for part in leaves) if s is not None]
    # Leaf triangles: centroids and areas.
    tri_points, tri_weights, tri_source = [], [], []
    for index, s in enumerate(leaf_surfaces):
        a, b, c = s.p[s.tri[:, 0]], s.p[s.tri[:, 1]], s.p[s.tri[:, 2]]
        area = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1)
        tri_points.append((a + b + c) / 3.0)
        tri_weights.append(np.maximum(area, 1e-8))
        tri_source.append(np.stack([np.full(len(s.tri), index), np.arange(len(s.tri))], axis=1))
    tri_points = np.concatenate(tri_points)
    tri_weights = np.concatenate(tri_weights)
    tri_source = np.concatenate(tri_source)
    lo, hi = tri_points.min(axis=0), tri_points.max(axis=0)
    crown_center = (lo + hi) * 0.5
    diameter = float(np.max(hi - lo))
    # Near: a patch per ~16 m2 of crown outline (10-24); far: a handful of
    # big patches. Trees at card distance are a few pixels tall and the
    # forest is vertex-bound there, so each card is what the GPU pays for
    # (16-48 patches: 2.45 ms of leaves and 2.73 of depth pre-pass, 2026-11-28).
    k = max(2, far_patches) if far else int(np.clip(round(0.06 * diameter * diameter), 10, 24))
    labels = kmeans(tri_points, tri_weights, k)

    # Each patch: its plane, its extent and its own leaves.
    cards = []
    for j in range(k):
        mask = labels == j
        if not mask.any():
            continue
        subsets = []
        corners = []
        for index, s in enumerate(leaf_surfaces):
            rows = tri_source[mask & (tri_source[:, 0] == index), 1]
            if len(rows):
                subsets.append(wa.Surface(s.p, s.n, s.uv, s.c, s.tri[rows], s.texture, s.base, s.cutoff,
                                          s.use_vertex_colors))
                corners.append(s.p[np.unique(s.tri[rows])])
        points = np.concatenate(corners)
        centroid, normal, right, up = card_basis(points, np.ones(len(points)), crown_center)
        # Two cards per patch: its own plane, and a crossed one through it
        # (containing the patch's outward normal), so a patch seen edge-on
        # from the side still covers what its leaves do. One card each lost
        # a fifth of LOD0's coverage from the side (24 % vs 19 %).
        cross_normal = np.cross(normal, [0.0, 1.0, 0.0]) if abs(normal[1]) < 0.9 else np.cross(normal, [1.0, 0.0, 0.0])
        cross_normal = wa.normalize(cross_normal)
        reference = np.array([0.0, 0.0, -1.0]) if abs(cross_normal[1]) > 0.9 else np.array([0.0, 1.0, 0.0])
        cross_right = wa.normalize(np.cross(reference, cross_normal))
        cross_up = np.cross(cross_normal, cross_right)
        for nrm, rgt, upv in ((normal, right, up), (cross_normal, cross_right, cross_up)):
            u, v = points @ rgt, points @ upv
            margin = 0.02 * max(u.max() - u.min(), v.max() - v.min()) + 0.05
            cards.append(dict(surfaces=subsets, normal=nrm, right=rgt, up=upv,
                              depth=float(centroid @ nrm),
                              u0=u.min() - margin, u1=u.max() + margin, v0=v.min() - margin, v1=v.max() + margin))

    # The far crown carries the trunk too: two crossed vertical cards through
    # it, rendered from LOD0's bark parts (trunk and branches), and no trunk
    # mesh. Every far tree drawing its LOD2 trunk cost 3-10 ms of bark on
    # the GPU against 0.3-1.2 with the impostors (2026-11-28).
    lod0_trunk = [s for s in (surface(part, 0) for part in parts if not part.is_leaves) if s is not None]
    if far and lod0_trunk:
        bark_points = np.concatenate([s.p for s in lod0_trunk])
        low = bark_points[bark_points[:, 1] <= np.quantile(bark_points[:, 1], 0.1)]
        axis_point = low.mean(axis=0)
        for nrm in (np.array([1.0, 0.0, 0.0]), np.array([0.0, 0.0, 1.0])):
            rgt = wa.normalize(np.cross([0.0, 1.0, 0.0], nrm))
            upv = np.cross(nrm, rgt)
            u, v = bark_points @ rgt, bark_points @ upv
            cards.append(dict(surfaces=lod0_trunk, normal=nrm, right=rgt, up=upv,
                              depth=float(axis_point @ nrm),
                              u0=u.min() - 0.05, u1=u.max() + 0.05, v0=v.min() - 0.05, v1=v.max() + 0.05))

    # Texel density: the cards fill about 70 % of the atlas.
    area = sum((c["u1"] - c["u0"]) * (c["v1"] - c["v0"]) for c in cards)
    density = math.sqrt(0.7 * atlas_size * atlas_size / max(area, 1e-6))
    while True:
        sizes = [(max(4, int(math.ceil((c["u1"] - c["u0"]) * density)) + 2),
                  max(4, int(math.ceil((c["v1"] - c["v0"]) * density)) + 2)) for c in cards]
        positions, height = shelf_pack(sizes, atlas_size)
        if height <= atlas_size:
            break
        density *= 0.95

    color = np.zeros((atlas_size, atlas_size, 3))
    alpha = np.zeros((atlas_size, atlas_size))
    normals = np.zeros((atlas_size, atlas_size, 3))
    normals[..., 2] = 1.0
    mesh = wa.MeshBuilder()
    shade_from_above = TopShade(leaf_surfaces)
    for card, (w, h), (x, y) in zip(cards, sizes, positions):
        # Inner rect (1 px gutter each side), rendered at SUPERSAMPLE.
        iw, ih = w - 2, h - 2
        scale = iw / (card["u1"] - card["u0"])
        ss = SUPERSAMPLE
        albedo, a, n, depth = wa.rasterize(card["surfaces"], card["right"], card["up"], card["normal"],
                                           (card["u0"], card["v0"]), scale * ss, (iw * ss, ih * ss))
        # Fake shadow from above: each leaf pixel darkened by the foliage
        # over it (TopShade), so a crown keeps a lit top and a darker
        # inside and underside against its own shadow casters.
        rows_, cols_ = np.mgrid[0:ih * ss, 0:iw * ss]
        pu = (cols_ + 0.5) / (scale * ss) + card["u0"]
        pv = (rows_ + 0.5) / (scale * ss) + card["v0"]
        d = np.where(np.isfinite(depth), depth, card["depth"])
        world = (card["right"][None, None] * pu[..., None] + card["up"][None, None] * pv[..., None] +
                 card["normal"][None, None] * d[..., None])
        albedo = albedo * shade_from_above(world)[..., None]
        albedo, a, n = albedo[::-1], a[::-1], n[::-1]     # row 0 at the top (largest up)
        a_small = wa.downsample(a, ss)
        weight = np.maximum(a_small, 1e-6)[..., None]
        c_small = wa.downsample(albedo * a[..., None], ss) / weight
        # Normals: the leaves', rounded toward the crown as baked foliage
        # normals are, in the card's tangent frame (T = right, B = -up, N).
        n_small = wa.normalize(wa.downsample(n * a[..., None], ss) + 1e-9)
        n_small = wa.normalize(n_small * 0.6 + card["normal"] * 0.4)
        ts = np.stack([n_small @ card["right"], -(n_small @ card["up"]), n_small @ card["normal"]], axis=-1)
        ts[..., 2] = np.maximum(ts[..., 2], 0.05)
        ts = wa.normalize(ts)
        y0, x0 = y + 1, x + 1
        color[y0:y0 + ih, x0:x0 + iw] = c_small
        alpha[y0:y0 + ih, x0:x0 + iw] = a_small
        normals[y0:y0 + ih, x0:x0 + iw] = ts
        # The quad: the patch's plane at its centroid depth. (Cut to an
        # octagon round its texels, 6 triangles a card, the forest's leaves
        # and depth pre-pass got slower, 2.45 -> 3.15 and 2.73 -> 3.17 ms:
        # far trees are vertex-bound, not pixel-bound; 2026-11-28.)
        nrm, right, up, depth = card["normal"], card["right"], card["up"], card["depth"]
        u1 = card["u0"] + iw / scale
        v1 = card["v0"] + ih / scale
        tangent = (right[0], right[1], right[2], -1.0)   # cross(N, T) * w = -up: v grows downward
        def corner(u, v, tu, tv):
            return mesh.vertex(right * u + up * v + nrm * depth, nrm,
                               (tu / atlas_size, tv / atlas_size), tangent=tangent)
        bl = corner(card["u0"], card["v0"], x0, y0 + ih)
        br = corner(u1, card["v0"], x0 + iw, y0 + ih)
        tr = corner(u1, v1, x0 + iw, y0)
        tl = corner(card["u0"], v1, x0, y0)
        mesh.quad(bl, br, tr, tl)

    # Alpha cutoff: the cards cover what LOD0 covers (six views).
    # The trunk the level draws besides the cards (none for the far crown).
    trunk_surfaces = [] if far else \
        [s for s in (surface(part, last_mesh) for part in parts if not part.is_leaves) if s is not None]
    all_points = np.concatenate([s.p for s in leaf_surfaces + lod0_trunk])
    center = (all_points.min(axis=0) + all_points.max(axis=0)) * 0.5
    radius = float(np.max(np.linalg.norm(all_points - center, axis=1))) * 1.02
    target, target_views = coverage(leaf_surfaces + lod0_trunk, center, radius)
    filled = wa.push_pull_fill(color, alpha)
    p, n_, uv, c_, idx = mesh.arrays()
    atlas_texture = wa.Texture(np.concatenate([filled, alpha[..., None]], axis=2))
    lo_c, hi_c = 0.05, 0.95
    cutoff = 0.5
    for _ in range(8):
        cutoff = 0.5 * (lo_c + hi_c)
        card_surface = wa.Surface(p, n_, uv, c_, idx, texture=atlas_texture, alpha_cutoff=cutoff,
                                  use_vertex_colors=False)
        got, got_views = coverage([card_surface] + trunk_surfaces, center, radius)
        if got > target:
            lo_c = cutoff
        else:
            hi_c = cutoff
    cutoff = round(cutoff, 3)
    print(f"{name}{suffix}: {len(cards)} cards (k {k}, crown {diameter:.1f} m), {density:.0f} px/m, cutoff {cutoff}; "
          f"coverage LOD0 {target * 100:.1f} % cards {got * 100:.1f} % "
          f"(views {' '.join(f'{a * 100:.0f}/{b * 100:.0f}' for a, b in zip(target_views, got_views))})")
    if dry_run:
        WORK.mkdir(parents=True, exist_ok=True)
        wa.write_png(WORK / f"{name}{suffix}_Preview.png",
                     np.concatenate([wa.linear_to_srgb(filled), alpha[..., None]], axis=2))
        # LOD0 (top row) against the cards (bottom row) from four sides
        # and above, albedo over grey.
        card_surface = wa.Surface(p, n_, uv, c_, idx, texture=atlas_texture, alpha_cutoff=cutoff,
                                  use_vertex_colors=False)
        size = 256
        rows = []
        for surfaces in (leaf_surfaces + lod0_trunk, [card_surface] + trunk_surfaces):
            tiles = []
            for yaw, pitch in ((0, 5), (60, 5), (135, 5), (250, 5), (30, 60)):
                a_, p_ = math.radians(yaw), math.radians(pitch)
                forward = np.array([math.cos(p_) * math.sin(a_), math.sin(p_), math.cos(p_) * math.cos(a_)])
                right = wa.normalize(np.cross([0.0, 1.0, 0.0], forward))
                up = np.cross(forward, right)
                scale = size / (2.0 * radius)
                origin = (float(center @ right) - radius, float(center @ up) - radius)
                albedo, a, _, _ = wa.rasterize(surfaces, right, up, forward, origin, scale, (size, size))
                tile = albedo * a[..., None] + 0.35 * (1 - a[..., None])
                tiles.append(tile[::-1])
            rows.append(np.concatenate(tiles, axis=1))
        wa.write_png(WORK / f"{name}{suffix}_Compare.png", wa.linear_to_srgb(np.clip(np.concatenate(rows, axis=0), 0, 1)))
        return

    family = prefab.parent.name
    base = wa.ASSETS / "Models" / "Woodland" / family
    WORK.mkdir(parents=True, exist_ok=True)
    color_png = WORK / f"{name}{suffix}_Color.png"
    normal_png = WORK / f"{name}{suffix}_Normal.png"
    wa.write_png(color_png, np.concatenate([wa.linear_to_srgb(filled), alpha[..., None]], axis=2))
    nfill = wa.normalize(wa.push_pull_fill(normals, alpha) + np.array([0, 0, 1e-6]))
    wa.write_png(normal_png, nfill * 0.5 + 0.5)
    color_asset = wa.cook(color_png, base / "Textures" / f"{name}{suffix}_Color.ktx2", "color", alpha_cutoff=cutoff)
    normal_asset = wa.cook(normal_png, base / "Textures" / f"{name}{suffix}_Normal.ktx2", "normal")
    mesh_path = base / "Meshes" / f"{name}{suffix}.mesh"
    mesh.write_native(mesh_path)
    # The leaves' own material with the card textures.
    material = leaves[0].material_json(0)
    material.update(baseColorTexture=wa.asset_path(color_asset), normalTexture=wa.asset_path(normal_asset),
                    metallicRoughnessTexture="", occlusionTexture="", useVertexColors=False,
                    alphaMode="Mask", alphaCutoff=cutoff, normalScale=1.0, doubleSided=True)
    material.pop("impostorBillboard", None)
    material_path = base / "Materials" / f"{name}{suffix}.material"
    material_path.write_text(json.dumps(material, indent=2) + "\n", encoding="utf-8", newline="\n")

    # The prefab: the card level at card_index. Leaves: the cards on the
    # first leaf part, the others hidden; the trunk: its last mesh.
    for part in parts:
        while len(part.lods) < card_index - 1:
            part.lods.append("")
        while len(part.lod_materials) < len(part.lods):
            part.lod_materials.append("")
        if part is leaves[0]:
            entry, entry_material = wa.asset_path(mesh_path), wa.engine_path(material_path)
        elif part.is_leaves or far:
            # Other leaf parts are in the cards; so is the far crown's trunk.
            entry, entry_material = "", ""
        else:
            entry = part.mesh_at(last_mesh)
            entry_material = part.lod_materials[last_mesh - 1] if last_mesh >= 1 else ""
        part.lods.insert(card_index - 1, entry)
        part.lod_materials.insert(card_index - 1, entry_material)
    write_prefab_levels(tree, prefab, parts)


def write_prefab_levels(tree, prefab: Path, parts):
    for part in parts:
        for tag, values, owner in (("Mesh.lodMeshes", part.lods, part.mesh_el),
                                   ("Material.lodMaterials", part.lod_materials, part.material_el)):
            while values and not values[-1]:
                values.pop()
            element = owner.find(tag)
            if element is None:
                if not values:
                    continue
                element = ET.SubElement(owner, tag)
            for child in list(element):
                element.remove(child)
            for value in values:
                item = ET.SubElement(element, "item")
                if value:
                    item.text = value
                else:
                    item.set("_valueType", "string")
            if not values:
                owner.remove(element)
    ET.indent(tree, space="  ")
    tree.write(prefab, encoding="utf-8", xml_declaration=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="one tree (prefab name)")
    parser.add_argument("--atlas", type=int, help="atlas size (default 1024 near, 256 far)")
    parser.add_argument("--min-vertices", type=int, default=1000,
                        help="trees whose last mesh level is lighter keep it as their far level")
    parser.add_argument("--dry-run", action="store_true", help="report and preview; write no assets")
    parser.add_argument("--far", action="store_true",
                        help="bake the far crown (last level, what far blocks draw) for trees with near cards")
    parser.add_argument("--far-patches", type=int, default=6, help="leaf patches of the far crown (two cards each)")
    parser.add_argument("--far-without-near", action="store_true",
                        help="with --far: also trees without near cards (conifers); the crown follows their last mesh")
    parser.add_argument("--prefabs-only", action="store_true",
                        help="take impostor levels out of the prefabs, keep the baked cards; bake nothing")
    args = parser.parse_args()
    ET.register_namespace("components", "urn:engine-components")
    prefabs = [p for family in FAMILIES for p in sorted((PREFABS / family).glob("*.prefab"))]
    if args.only:
        prefabs = [p for p in prefabs if p.stem == args.only]
    for prefab in prefabs:
        bake(prefab, args.atlas or (256 if args.far else 1024), args.min_vertices, args.dry_run,
             args.prefabs_only, args.far, args.far_patches, args.far_without_near)


if __name__ == "__main__":
    main()
