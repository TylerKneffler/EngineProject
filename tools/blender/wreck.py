"""Wrecked towers for the abandoned city, inside Blender (.claude/rules/modelling-assets.md):
a whole building destroyed as one model, for what the kit assembler cannot do (look targets
6-13 in .local/reference-images/apocalypse: towers gutted to slabs and columns, a slice torn
out with slabs hanging off the break, a tower kinked over onto its neighbour).
Driven by tools/apocalypse_wrecks.py, which holds the recipes and writes materials' paths,
prefabs and wrecks.json.

Run: blender --background --python tools/blender/wreck.py -- <job.json>
job: name, out (folder for the .mesh files), work, seed,
     kit: {bay, ground, floor, crown, blockBays, core: [x, z], modules: {role: path}, glass: {module: path},
           trim: {module: path}}  (the facade kit's own modules: the wreck matches the standing
           buildings of that kit beside it),
     width, depth, floors,
     damage: {chunks: [{c: [x, y, z], r: [rx, ry, rz], rough}], strip, glass, erosion (storeys),
              hang (hanging slabs wanted)},
     bend:   {lean (degrees at the base), kinks: [{floor, angle, storeys}], pivot (0 front .. 1 back)},
     rubble: [{x, z, sx, sz, h, yaw, slabs}],
     levels: how many detail levels (1-3).

What is built (the engine's frame: x along the front from its left end, y up, z out of the
front; the building runs back to z = -depth):
  facade   the kit's bay modules, one a storey (a tower's one-storey block, its lobby bays, its
           crown screen) and its corner piers, each kept, kept without glass, or gone;
  frame    a floor slab per storey (ruins.plate from a mask of cells: where the damage field
           took it the edge is a ragged break), columns on a grid (a stump with a broken top
           where the floor above is gone), the kit's stair core on every storey (the way up
           stays), a foundation block;
  breaks   broken slab panels hanging off the slabs' breaks by their bars, some nearly straight
           down;
  bend     everything turned about a spine by its height: a lean from the base and kinks
           spread over a few storeys (the storeys there are crushed on the falling side and
           fanned open on the other, so the recipe strips them and takes a chunk there);
  rubble   piles at the foot (ruins.piece_rubble at building scale, slabs half buried).
Damage field: chunks are ellipsoids with a noisy surface; an element is gone when its middle
lies in one, or above the ragged top (erosion). The facade is also stripped by a noise of its
own (more near chunks, at the kinks and toward the top), and loses most of its glass.

Parts (materials): Wall, Glass, Trim (the kit's) and the ruin set's Concrete, Break, Rebar,
Rubble, Brick. Detail levels are built again with less (no bars and coarser breaks at level 1;
coarser slabs, no trim, fewer hanging slabs at level 2), not decimated: a tower's detail is
small against its size, so its levels switch by the detail's size (the driver's distances),
not by lod_policy's size-on-screen rule. <name>_Collision.mesh: slabs, columns, stairs, standing
facade and the piles, for a MeshObjectCollider (the floors and stairs are walkable).
"""

import json
import math
import random
import sys
import time
from pathlib import Path

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402
import ruins as R  # noqa: E402

KIT_PARTS = ["Wall", "Glass", "Trim"]
PARTS = KIT_PARTS + R.PARTS
UP = np.array([0.0, 1.0, 0.0])
SLAB_THICK = 0.3
INSET = 0.15            # the frame's edge behind the facade plane
SOFTEN = 40.0           # degrees: broken faces share their vertices' normals within this (write_arrays)


class Soup:
    """Triangles by part, in the engine's frame."""

    def __init__(self):
        self.parts = {}

    def add(self, part, p, n, uv, c, idx):
        if len(idx):
            self.parts.setdefault(part, []).append((np.asarray(p, float), np.asarray(n, float), np.asarray(uv, float),
                                                    np.asarray(c, float), np.asarray(idx, np.int64)))

    def extend(self, other, matrix=None):
        for part, chunks in other.parts.items():
            for p, n, uv, c, idx in chunks:
                if matrix is not None:
                    m3 = matrix[:3, :3]
                    p, n = p @ m3.T + matrix[:3, 3], n @ m3.T
                self.add(part, p, n, uv, c, idx)

    def merged(self, part):
        chunks = self.parts.get(part)
        if not chunks:
            return None
        base, idx = 0, []
        for chunk in chunks:
            idx.append(chunk[4] + base)
            base += len(chunk[0])
        return tuple(np.concatenate([chunk[k] for chunk in chunks]) for k in range(4)) + (np.concatenate(idx),)

    def triangles(self):
        return sum(len(chunk[4]) for chunks in self.parts.values() for chunk in chunks)

    def deform(self, fn):
        for part, chunks in self.parts.items():
            self.parts[part] = [fn(p, n) + (uv, c, idx) for p, n, uv, c, idx in chunks]


def bm_soup(bm, bars=(), level=0, with_bars=True):
    """A ruins bmesh (Blender's frame, ruins.PARTS materials) as a Soup; the bmesh is freed."""
    if with_bars and bars:
        R.add_bars(bm, bars, level)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new("tmp")
    bm.to_mesh(mesh)
    bm.free()
    mesh.set_sharp_from_angle(angle=math.radians(38))
    mesh.calc_loop_triangles()
    soup = Soup()
    count = len(mesh.loops)
    if count and len(mesh.loop_triangles):
        triangles = np.zeros(len(mesh.loop_triangles) * 3, dtype=np.int64)
        mesh.loop_triangles.foreach_get("loops", triangles)
        triangles = triangles.reshape(-1, 3)
        material = np.zeros(len(mesh.loop_triangles), dtype=np.int64)
        mesh.loop_triangles.foreach_get("material_index", material)
        positions = np.zeros(len(mesh.vertices) * 3)
        mesh.vertices.foreach_get("co", positions)
        loop_vertex = np.zeros(count, dtype=np.int64)
        mesh.loops.foreach_get("vertex_index", loop_vertex)
        normals = np.zeros(count * 3)
        mesh.corner_normals.foreach_get("vector", normals)
        uvs = np.zeros(count * 2)
        if mesh.uv_layers.active:
            mesh.uv_layers.active.data.foreach_get("uv", uvs)
        colours = np.ones(count * 4)
        attribute = mesh.color_attributes.get("Col")
        if attribute is not None and attribute.domain == "CORNER":
            attribute.data.foreach_get("color", colours)
        p = positions.reshape(-1, 3)[loop_vertex][:, [0, 2, 1]]
        n = wa.normalize(normals.reshape(-1, 3))[:, [0, 2, 1]]
        uv = np.stack([uvs[0::2], 1.0 - uvs[1::2]], axis=1)
        c = colours.reshape(-1, 4)
        for index in np.unique(material):
            tris = triangles[material == index][:, ::-1]
            used, inverse = np.unique(tris.reshape(-1), return_inverse=True)
            soup.add(R.PARTS[int(index)], p[used], n[used], uv[used], c[used], inverse.reshape(-1, 3))
    bpy.data.meshes.remove(mesh)
    return soup


def rot_y(angle):
    c, s = math.cos(angle), math.sin(angle)
    m = np.eye(4)
    m[0, 0], m[0, 2], m[2, 0], m[2, 2] = c, s, -s, c
    return m


def rot_x(angle):
    c, s = math.cos(angle), math.sin(angle)
    m = np.eye(4)
    m[1, 1], m[1, 2], m[2, 1], m[2, 2] = c, -s, s, c
    return m


def move(x, y, z):
    m = np.eye(4)
    m[:3, 3] = (x, y, z)
    return m


class Module:
    def __init__(self, path):
        self.p, self.n, self.uv, self.c, self.idx = wa.read_native_mesh(wa.ROOT / "Engine" / "Core" / path)


class Building:
    """The tower at rest (before the bend), and what the damage leaves of it."""

    def __init__(self, job):
        self.job = job
        kit = job["kit"]
        self.kit = kit
        self.W, self.D, self.n = float(job["width"]), float(job["depth"]), int(job["floors"])
        self.G, self.F = float(kit["ground"]), float(kit["floor"])
        self.H = self.level(self.n)
        self.seed = int(job.get("seed", 1))
        damage = job.get("damage", {})
        self.chunks = damage.get("chunks", [])
        self.erosion = float(damage.get("erosion", 0.0)) * self.F
        self.strip_share = float(damage.get("strip", 0.4))
        self.glass_share = float(damage.get("glass", 0.25))
        self.hang = int(damage.get("hang", 0))
        bend = job.get("bend", {})
        self.kinks = [(self.level(int(k["floor"])), math.radians(k["angle"]), max(1, int(k.get("storeys", 3))) * self.F)
                      for k in bend.get("kinks", [])]
        self.lean = math.radians(bend.get("lean", 0.0))
        self.pivot = -self.D * float(bend.get("pivot", 0.5))
        core = kit.get("core") or [7.0, 9.0]
        self.core = ((self.W - core[0]) / 2, -(self.D - core[1]) / 2, core[0], core[1])   # x0, z0 (front), size x, z
        self.modules = {}
        # The spine: its angle and position by rest height.
        ys = np.arange(-8.0, self.H + 12.0, 0.25)
        theta = np.full(len(ys), self.lean)
        for y0, angle, span in self.kinks:
            t = np.clip((ys - y0) / span, 0.0, 1.0)
            theta += angle * t * t * (3 - 2 * t)
        theta = np.where(ys < 0, self.lean, theta)
        zero = int(np.searchsorted(ys, 0.0))
        cy = np.concatenate([[0.0], np.cumsum(np.cos(theta[:-1]) * 0.25)])
        cz = np.concatenate([[0.0], np.cumsum(np.sin(theta[:-1]) * 0.25)])
        self.spine = (ys, theta, cy - cy[zero], cz - cz[zero])
        self.breaks = []
        self.libraries = {}

    def level(self, f):
        return 0.0 if f <= 0 else self.G + (f - 1) * self.F

    def module(self, role):
        path = self.kit["modules"].get(role)
        if not path:
            return None
        if path not in self.modules:
            parts = [("Wall", Module(path))]
            if path in self.kit.get("glass", {}):
                parts.append(("Glass", Module(self.kit["glass"][path])))
            if path in self.kit.get("trim", {}):
                parts.append(("Trim", Module(self.kit["trim"][path])))
            self.modules[path] = parts
        return self.modules[path]

    # --- the damage field ---------------------------------------------------------------

    def depth(self, points):
        """Per point: below 1 inside a chunk, 1 on its surface, rising outside (the least over
        the chunks)."""
        points = np.asarray(points, float).reshape(-1, 3)
        least = np.full(len(points), 9.0)
        for k, chunk in enumerate(self.chunks):
            q = (points - np.array(chunk["c"], float)) / np.array(chunk["r"], float)
            rough = float(chunk.get("rough", 0.3))
            d = np.sqrt(np.sum(q * q, axis=1))
            d = d + rough * (wa.fbm_3d(points, 1 / 7.0, 3, self.seed + 11 * k) - 0.5) * 2.0
            least = np.minimum(least, d)
        return least

    def top(self, points):
        """The ragged top: the height above which nothing is left, per point."""
        points = np.asarray(points, float).reshape(-1, 3)
        if self.erosion <= 0:
            return np.full(len(points), self.H + 50.0)
        flat = points * np.array([1.0, 0.0, 1.0])
        n = wa.fbm_3d(flat, 1 / 16.0, 3, self.seed + 77)
        return self.H + 0.2 - self.erosion * np.clip((n - 0.38) / 0.3, 0.0, 1.0) ** 1.3

    def gone(self, points, margin=1.0):
        points = np.asarray(points, float).reshape(-1, 3)
        return (self.depth(points) < margin) | (points[:, 1] > self.top(points))

    def in_kink(self, y, pad=0.6, least=0.0):
        """Heights within a kink of at least `least` degrees."""
        y = np.asarray(y, float)
        inside = np.zeros(y.shape, bool)
        for y0, angle, span in self.kinks:
            if abs(angle) >= math.radians(least):
                inside |= (y > y0 - pad * self.F) & (y < y0 + span + pad * self.F)
        return inside

    # --- the bend -----------------------------------------------------------------------

    def bend(self, p, n):
        ys, theta, cy, cz = self.spine
        t = np.interp(p[:, 1], ys, theta)
        sy, sz = np.interp(p[:, 1], ys, cy), np.interp(p[:, 1], ys, cz)
        dz = p[:, 2] - self.pivot
        cos, sin = np.cos(t), np.sin(t)
        out = np.stack([p[:, 0], sy - dz * sin, self.pivot + sz + dz * cos], axis=1)
        normal = np.stack([n[:, 0], n[:, 1] * cos - n[:, 2] * sin, n[:, 1] * sin + n[:, 2] * cos], axis=1)
        return out, normal

    def bend_point(self, point):
        return self.bend(np.array([point], float), np.array([[0.0, 1.0, 0.0]]))[0][0]

    # --- the facade ---------------------------------------------------------------------

    def edges(self):
        W, D = self.W, self.D
        return [((0.0, 0.0), (1.0, 0.0), (0.0, 1.0), W), ((W, 0.0), (0.0, -1.0), (1.0, 0.0), D),
                ((W, -D), (-1.0, 0.0), (0.0, -1.0), W), ((0.0, -D), (0.0, 1.0), (-1.0, 0.0), D)]

    def facade(self, soup, level, collision=None):
        """The walls, a kit module a bay a storey. A tower kit: its lobby bays, one-storey
        blocks and crown screen on every side. A masonry kit (no blockBays): shopfronts and
        windows on the front, windows on the back, blind party walls on the sides, the cornice
        on the front, and the kit's jagged wall ends (kit.json "ruin") where a standing bay
        meets a lost one."""
        rng = np.random.default_rng(self.seed + 5)
        kit = self.kit
        masonry = not kit.get("blockBays") and "floor.window" in kit["modules"]
        span = kit["bay"] * max(1, int(kit.get("blockBays") or 1))
        crown = float(kit["crown"])
        panels, grid = [], {}          # (role, origin, along, normal, sx, sy, centre, height); (edge, column, floor) -> index
        for e, ((ox, oz), (ax, az), (nx, nz), length) in enumerate(self.edges()):
            columns = max(1, round(length / span))
            sx = length / (columns * span)
            A, N = np.array([ax, 0.0, az]), np.array([nx, 0.0, nz])
            for c in range(columns):
                for f in range(self.n + 1):
                    y, sy = self.level(f), 1.0
                    height = self.G if f == 0 else crown if f == self.n else self.F
                    if masonry:
                        if f == self.n:
                            if e != 0:
                                continue
                            role = "crown.cornice"
                        elif e == 0:
                            role = ("ground.entrance" if c == columns // 2 else kit.get("groundDefault") or "ground.shop") if f == 0 else "floor.window"
                        else:
                            role, sy = ("floor.window" if e == 2 else "floor.blind"), (self.G / self.F if f == 0 else 1.0)
                    else:
                        role = "ground.lobby" if f == 0 else "crown.screen" if f == self.n else "floor.block1"
                        if f == 0 and c == columns // 2 and e == 0:
                            role = "ground.entrance"
                    origin = np.array([ox, y, oz]) + A * (c * span * sx)
                    centre = origin + A * (span * sx / 2) + UP * (height / 2)
                    grid[(e, c, f)] = len(panels)
                    panels.append((role, origin, A, N, sx, sy, centre, height))
        centres = np.array([panel[6] for panel in panels])
        depth = self.depth(centres - np.array([panel[3] for panel in panels]) * 0.6)
        top = self.top(centres)
        strip = (wa.fbm_3d(centres, 1 / 13.0, 3, self.seed + 3) + 0.3 * np.clip(1.0 - (depth - 1.0) / 0.7, 0.0, 1.0)
                 + 0.12 * centres[:, 1] / self.H + 0.22 * (wa.fbm_3d(centres, 1 / 3.0, 2, self.seed + 4) - 0.5)
                 + 0.25 * self.in_kink(centres[:, 1]))
        threshold = np.quantile(strip, 1.0 - self.strip_share) if self.strip_share > 0 else 9.0
        # A sharp kink sheds its whole band of wall; a gentle one only more of it than elsewhere.
        lost = (depth < 1.12) | (centres[:, 1] > top) | (strip > threshold) | self.in_kink(centres[:, 1], least=12.0)
        glass_noise = wa.fbm_3d(centres, 1 / 5.0, 2, self.seed + 9) + rng.uniform(-0.12, 0.12, len(centres))
        glass_keep = glass_noise < np.quantile(glass_noise, self.glass_share)
        trim_keep = rng.random(len(centres)) > 0.12
        kept = 0
        for k, (role, origin, A, N, sx, sy, centre, height) in enumerate(panels):
            if lost[k]:
                continue
            kept += 1
            shade = 0.78 + 0.22 * rng.random()
            if collision is not None:           # a quad a panel
                quad = np.array([origin, origin + A * span * sx, origin + A * span * sx + UP * height, origin + UP * height])
                collision.add("Wall", quad, np.tile(N, (4, 1)), np.zeros((4, 2)), np.ones((4, 4)),
                              np.array([(0, 1, 2), (0, 2, 3)]))
            for part, mesh in self.module(role) or ():
                if part == "Glass" and not glass_keep[k]:
                    continue
                if part == "Trim" and (not trim_keep[k] or level == 2):
                    continue
                p = origin + mesh.p[:, 0:1] * sx * A + mesh.p[:, 1:2] * sy * UP + mesh.p[:, 2:3] * N
                n = wa.normalize(mesh.n[:, 0:1] / sx * A + mesh.n[:, 1:2] / sy * UP + mesh.n[:, 2:3] * N)
                colour = mesh.c * np.array([shade, shade, shade, 1.0]) if part != "Glass" else mesh.c
                soup.add(part, p, n, mesh.uv, colour, mesh.idx)
        # Masonry: a jagged wall end in a lost bay beside a standing one.
        ruin = kit.get("ruin") or {}
        if masonry and ruin.get("endLeft") and level < 2:
            ends = {}
            for key in ("endLeft", "endRight"):
                ends[key] = [("Wall", Module(ruin[key]))]
                inner = (ruin.get("inner") or {}).get(ruin[key])
                if inner:
                    ends[key].append(("Plaster", Module(inner)))
            tall = float((ruin.get("size") or [span, self.F])[1])
            for (e, c, f), k in grid.items():
                if not lost[k] or f >= self.n or centres[k][1] > top[k] + self.F:
                    continue
                right, left = grid.get((e, c + 1, f)), grid.get((e, c - 1, f))
                key = "endLeft" if right is not None and not lost[right] else "endRight" if left is not None and not lost[left] else None
                if key is None:
                    continue
                role, origin, A, N, sx, sy, centre, height = panels[k]
                for part, mesh in ends[key]:
                    p = origin + mesh.p[:, 0:1] * sx * A + mesh.p[:, 1:2] * (height / tall) * UP + mesh.p[:, 2:3] * N
                    n = wa.normalize(mesh.n[:, 0:1] / sx * A + mesh.n[:, 1:2] * (tall / height) * UP + mesh.n[:, 2:3] * N)
                    soup.add(part, p, n, mesh.uv, mesh.c, mesh.idx)
        # Corner piers, a storey at a time (none through a sharp kink: they would be drawn out
        # across the bend).
        pier = self.module("corner.outer")
        if pier:
            corners = [(0.0, 0.0), (self.W, 0.0), (self.W, -self.D), (0.0, -self.D)]
            for x, z in corners:
                inward = np.array([1.0 if x == 0 else -1.0, 0.0, -1.0 if z == 0 else 1.0])
                for f in range(self.n):
                    y0, y1 = self.level(f), self.level(f + 1)
                    middle = np.array([x, (y0 + y1) / 2, z]) + inward * 0.8
                    height = np.array([middle[1]])
                    if (self.gone([middle], 1.1)[0] or self.in_kink(height, least=20.0)[0]
                            or (self.in_kink(height)[0] and rng.random() < 0.7)):
                        continue
                    for part, mesh in pier:
                        p = mesh.p * np.array([1.0, y1 - y0, 1.0]) + np.array([x, y0, z])
                        soup.add(part, p, mesh.n, mesh.uv, mesh.c, mesh.idx)
        return kept, len(panels)

    # --- the frame ----------------------------------------------------------------------

    def slab_mask(self, f, cell):
        """(mask, damaged, cw, ch) of storey f's slab over the frame's rectangle: mask the cells
        kept, damaged the cells the damage took (the core's hole is neither)."""
        w, d = self.W - 2 * INSET, self.D - 2 * INSET
        nx, nz = max(2, round(w / cell)), max(2, round(d / cell))
        cw, ch = w / nx, d / nz
        xs = INSET + (np.arange(nx) + 0.5) * cw
        zs = -INSET - (np.arange(nz) + 0.5) * ch
        gx, gz = np.meshgrid(xs, zs)
        y = self.level(f) - SLAB_THICK / 2
        points = np.stack([gx.ravel(), np.full(gx.size, y), gz.ravel()], axis=1)
        damaged = self.gone(points).reshape(nz, nx)
        x0, z0, cx, cz = self.core
        hole = (gx > x0 + 0.2) & (gx < x0 + cx - 0.2) & (gz < z0 - 0.2) & (gz > z0 - cz + 0.2)
        return ~damaged & ~hole, damaged, cw, ch

    def slabs(self, soup, level, collision=None):
        cell = (1.25, 1.25, 2.5)[level]
        if level == 0:
            self.breaks = []       # (point, outward direction): where hanging slabs can go
        breaks = self.breaks
        for f in range(1, self.n + 1):
            mask, damaged, cw, ch = self.slab_mask(f, cell)
            if not mask.any():
                continue
            y = self.level(f)
            place = Matrix.Translation((INSET, -INSET, y)) @ R.SLAB
            bm = R.plate(mask, cw, ch, SLAB_THICK, (R.CONCRETE, R.CONCRETE, R.CONCRETE, R.BREAK),
                         smooth=2 if level < 2 else 0, seed=self.seed + f)
            if level == 0:
                R.refine(bm, R.BREAK, 0.8)
                R.roughen(bm, R.BREAK, 0.08, 1.4, self.seed + f)
            R.transform(bm, place)
            R.paint(bm, self.seed + f, dust=0.45, grime=0.25)
            bars = []
            if level == 0:
                rng = random.Random(self.seed * 31 + f)
                bars = R.plate_bars(mask, cw, ch, SLAB_THICK, place, rng, spacing=3.0, radius=0.014, length=(0.5, 2.2),
                                    droop=0.9, ground=None, skip=0.5, clump=0.2, stubs=0.08)
            soup.extend(bm_soup(bm, bars, level))
            if collision is not None:
                flat = R.plate(mask, cw, ch, SLAB_THICK, (R.CONCRETE,) * 4)
                R.transform(flat, place)
                collision.extend(bm_soup(flat))
            if level == 0:
                nz, nx = mask.shape
                for j in range(nz):
                    for i in range(nx):
                        if not mask[j, i]:
                            continue
                        for dj, di in ((0, 1), (0, -1), (1, 0), (-1, 0)):
                            jj, ii = j + dj, i + di
                            if 0 <= jj < nz and 0 <= ii < nx and damaged[jj, ii]:
                                x = INSET + (i + 0.5 + di * 0.5) * cw
                                z = -INSET - (j + 0.5 + dj * 0.5) * ch
                                breaks.append(((x, y, z), (float(di), float(-dj))))
        return breaks

    def columns(self, soup, level, collision=None):
        rng = random.Random(self.seed + 21)
        nxc, nzc = max(2, round(self.W / 7.3)), max(2, round(self.D / 7.3))
        xs = np.linspace(0.75, self.W - 0.75, nxc + 1)
        zs = -np.linspace(0.75, self.D - 0.75, nzc + 1)
        x0, z0, cx, cz = self.core
        made = 0
        for x in xs:
            for z in zs:
                if x0 - 0.4 < x < x0 + cx + 0.4 and z0 - cz - 0.4 < z < z0 + 0.4:
                    continue
                for f in range(self.n):
                    y0, y1 = self.level(f), self.level(f + 1) - SLAB_THICK
                    side = 0.95 if f < self.n // 3 else 0.75
                    lean = (rng.gauss(0, 1), rng.gauss(0, 1), rng.random(), rng.random())
                    if self.gone([(x, (y0 + y1) / 2, z)])[0]:
                        continue
                    stump = bool(self.gone([(x, y1 + SLAB_THICK / 2, z)])[0])
                    height = (y1 - y0) * (0.25 + 0.7 * lean[2]) if stump else y1 - y0
                    tilt = (lean[0] * 0.05, lean[1] * 0.05) if stump else (0.0, 0.0)
                    if stump and level == 2 and lean[3] < 0.5:
                        continue
                    self.box(soup, (x, y0, z), side, height, tilt, stump,
                             random.Random(hash((round(x, 2), f, round(z, 2)))) if level == 0 else None)
                    if collision is not None:
                        self.box(collision, (x, y0, z), side, height, tilt, False, None)
                    made += 1
        return made

    def box(self, soup, foot, side, height, tilt, broken, rng):
        """A column: four faces and a top (a break when `broken`, jagged at the near level)."""
        h = side / 2
        base = np.array(foot, float)
        shear = np.array([tilt[0], 0.0, tilt[1]]) * height
        corners = np.array([(-h, 0, -h), (h, 0, -h), (h, 0, h), (-h, 0, h)], float)
        tops = corners + UP * height + shear
        if broken and rng is not None:
            tops = tops + UP * np.array([[rng.uniform(-0.35, 0.25)] for _ in range(4)]) * side
        p, n, c, idx = [], [], [], []
        tone = np.array(R.TONE[R.CONCRETE]) * (0.9 + 0.2 * (hash((round(base[0], 2), round(base[2], 2))) % 100) / 100)
        for k in range(4):
            a, b = corners[k], corners[(k + 1) % 4]
            ta, tb = tops[k], tops[(k + 1) % 4]
            normal = np.cross(b - a, UP)
            normal = -normal / np.linalg.norm(normal)
            first = len(p)
            p += [base + a, base + b, base + tb, base + ta]
            n += [normal] * 4
            c += [(*tone, 1.0)] * 4
            idx += [(first, first + 2, first + 1), (first, first + 3, first + 2)]
        soup.add("Concrete", np.array(p), np.array(n), np.zeros((len(p), 2)), np.array(c), np.array(idx))
        # Engine winding: clockwise seen from outside (left handed); checked against the normal.
        cap = base + tops
        normal = np.cross(cap[1] - cap[0], cap[3] - cap[0])
        normal = normal / max(np.linalg.norm(normal), 1e-9)
        if normal[1] < 0:
            normal = -normal
        part = "Break" if broken else "Concrete"
        tone4 = (*(np.array(R.TONE[R.BREAK]) if broken else tone), 1.0)
        soup.add(part, cap, np.tile(normal, (4, 1)), np.zeros((4, 2)), np.tile(tone4, (4, 1)),
                 np.array([(0, 2, 1), (0, 3, 2)]))

    def stair_core(self, soup, collision=None):
        x0, z0, _, _ = self.core
        stair, flight, head = self.module("core.stair"), self.module("core.flight"), self.module("core.top")
        if not stair:
            return 0
        made = 0
        for f in range(self.n):
            y0, y1 = self.level(f), self.level(f + 1)
            middle = (x0 + self.core[2] / 2, (y0 + y1) / 2, z0 - self.core[3] / 2)
            if middle[1] > self.top([middle])[0] or self.depth([middle])[0] < 0.75:
                continue
            flights = max(1, round(self.G / self.F)) if f == 0 and flight else 1
            tone = 0.36 + 0.16 * ((self.seed * 7 + f * 13) % 10) / 10        # soot and damp, storey by storey
            rise = (y1 - y0) / flights
            for k in range(flights):
                for part, mesh in (stair if k == 0 else flight):
                    p = mesh.p * np.array([1.0, rise / self.F, 1.0]) + np.array([x0, y0 + k * rise, z0])
                    soup.add(part, p, mesh.n, mesh.uv, mesh.c * np.array([tone, tone, tone * 0.96, 1.0]), mesh.idx)
                    if collision is not None:
                        collision.add("Wall", p, mesh.n, mesh.uv, mesh.c, mesh.idx)
            made += 1
        if made == self.n and head:
            for part, mesh in head:
                soup.add(part, mesh.p + np.array([x0, self.H, z0]), mesh.n, mesh.uv,
                         mesh.c * np.array([0.55, 0.55, 0.53, 1.0]), mesh.idx)
        return made

    def foundation(self, soup, collision=None):
        """The block the tower stands on: seen where the lean lifts its back edge."""
        bm = R.block((self.W, self.D, 6.0), (self.W / 2, -self.D / 2, -3.0), R.CONCRETE)
        R.paint(bm, self.seed, dust=0.3, grime=0.3)
        made = bm_soup(bm)
        soup.extend(made)
        if collision is not None:
            collision.extend(made)

    # --- hanging slabs ------------------------------------------------------------------

    def panels(self, level, key="hang", widths=(2.4, 5.5), reaches=(1.8, 4.6), cells=(0.3, 0.45, 0.9), thick=0.24,
               spacing=1.1, sides="lrt"):
        """Broken slab panels lying flat: the hinge edge along x at the origin, the panel
        reaching to -z, its top at y = 0. Level 0 with their bars. Eight a key, made once a
        level: the ones hanging off the breaks ("hang") and the larger ones of the piles."""
        if (key, level) in self.libraries:
            return self.libraries[(key, level)]
        offset = 0 if key == "hang" else 1000
        library = self.libraries[(key, level)] = []
        for k in range(8):
            rng = random.Random(self.seed + offset + 400 + k)
            width, reach = rng.uniform(*widths), rng.uniform(*reaches)
            seed = self.seed + offset + 500 + k
            cell = cells[level]
            keep = R.ragged(width, reach, seed, 0.4, 2, sides=sides)
            mask, cw, ch = R.grid_mask(width, reach, keep, cell)
            bm = R.plate(mask, cw, ch, thick, (R.CONCRETE, R.CONCRETE, R.CONCRETE, R.BREAK), smooth=2 if level < 2 else 0,
                         seed=seed)
            if level == 0:
                R.refine(bm, R.BREAK, cells[0])
                R.roughen(bm, R.BREAK, 0.05, 2.5, seed)
            place = Matrix.Translation((-width / 2, 0.0, 0.0)) @ R.SLAB
            R.transform(bm, place)
            bars = []
            if level == 0:
                mask0, cw0, ch0 = R.grid_mask(width, reach, keep, cells[0])
                bars = R.plate_bars(mask0, cw0, ch0, thick, place, rng, spacing=spacing, radius=0.012, length=(0.3, 1.4),
                                    droop=0.9, ground=None, skip=0.4, clump=0.4, stubs=0.15)
                # The bars it hangs by: out of its hinge edge, up toward the slab it broke from.
                for x in np.arange(-width / 2 + 0.3, width / 2 - 0.2, 0.9):
                    if rng.random() < 0.6:
                        start = Vector((x, -0.05, -0.12))
                        bars.append({"path": [start, start + Vector((rng.uniform(-0.1, 0.1), 0.25, 0.05)),
                                              start + Vector((rng.uniform(-0.15, 0.15), 0.6, 0.12))],
                                     "r": 0.011, "far": False, "shade": rng.uniform(0.75, 1.2)})
            R.paint(bm, seed, dust=0.35, grime=0.3)
            library.append((bm_soup(bm, bars, level), width, reach))
        return library

    def hanging(self, soup, breaks, level):
        if not breaks or self.hang <= 0:
            return 0
        rng = random.Random(self.seed + 600)
        library = self.panels(level)
        order = list(range(len(breaks)))
        rng.shuffle(order)
        placed = []
        for index in order:
            if len(placed) >= self.hang:
                break
            (x, y, z), (dx, dz) = breaks[index]
            if any(abs(y - q[1]) < 0.1 and math.hypot(x - q[0], z - q[2]) < 3.2 for q in placed):
                continue
            pick, pitch, yaw, drop = rng.randrange(len(library)), rng.random(), rng.uniform(-0.4, 0.4), rng.random()
            piece, width, reach = library[pick]
            # Steep where the storey below is open too (it hangs free), else it rests sloping.
            below_open = self.gone([(x + dx * 1.5, y - self.F * 0.6, z + dz * 1.5)])[0]
            angle = math.radians(52 + 36 * pitch) if below_open and pitch > 0.25 else math.radians(8 + 30 * pitch)
            if not below_open and reach > 3.0:
                continue           # a long panel would lie on the floor below
            heading = math.atan2(-dx, -dz) + yaw
            placed.append((x, y, z))
            if level == 2 and drop < 0.5:
                continue
            matrix = move(x - dx * 0.25, y - 0.03 - 0.15 * drop, z - dz * 0.25) @ rot_y(heading) @ rot_x(-angle)
            soup.extend(piece, matrix)
        return len(placed)


def align(normal):
    """The rotation that turns +y onto `normal`."""
    n = np.asarray(normal, float)
    n = n / np.linalg.norm(n)
    axis = np.cross(UP, n)
    s, c = float(np.linalg.norm(axis)), float(UP @ n)
    m = np.eye(4)
    if s > 1e-6:
        k = axis / s
        K = np.array([[0.0, -k[2], k[1]], [k[2], 0.0, -k[0]], [-k[1], k[0], 0.0]])
        m[:3, :3] = np.eye(3) + s * K + (1 - c) * (K @ K)
    return m


def rubble(job, building, level):
    """The piles at the foot, each a model of its own (the city's lots differ: a pile that
    would land in a neighbour is left out or moved, tools/apocalypse_ruin_rule.py): what a
    floor plate breaks into is sheets (look target 8), so a pile is broken floor panels lying
    on one another, some in stacks, over a bed of smaller slab pieces and lumps
    (ruins.piece_rubble). Returns [(the pile about its own middle, its place in the wreck's
    frame, its mound for the collider)]."""
    piles = []
    library = building.panels(level, "pile", (3.5, 9.0), (3.0, 6.5), (0.45, 0.7, 1.4), 0.28, 2.0, "lrbt")
    for k, pile in enumerate(job.get("rubble", [])):
        seed = building.seed + 900 + 13 * k
        rng = random.Random(seed)
        sx, sz, h = pile["sx"], pile["sz"], pile["h"]
        scale = float(pile.get("scale", 2.5))
        # The far level's bed is thinner: a piece a metre across is a pixel at its distance.
        bm, bars = R.piece_rubble(seed, sx, sz, h, mix=(0.3, 0.65, 0.05), density=(1.0, 1.0, 0.4)[level],
                                  scale=scale)(level)
        matrix = move(pile["x"], 0.0, pile["z"]) @ rot_y(math.radians(pile.get("yaw", 0.0)))
        soup = Soup()
        soup.extend(bm_soup(bm, bars, level))
        shape = lambda x, z: R.mound_shape(x, z, sx, sz, h, seed)
        placed, wanted = 0, int(pile.get("slabs", 3))
        for _ in range(wanted * 5):
            if placed >= wanted:
                break
            x, z = rng.uniform(-0.5, 0.5) * sx, rng.uniform(-0.5, 0.5) * sz
            pick, heading, sink, stack = rng.randrange(len(library)), rng.uniform(0, 2 * math.pi), rng.random(), rng.random()
            tilts = [(rng.gauss(0, 0.2), rng.uniform(-0.25, 0.25), rng.uniform(-0.9, 0.9), rng.uniform(-0.9, 0.9))
                     for _ in range(4)]
            top, r = shape(x, z)
            if r > 0.85:
                continue
            placed += 1
            e = 1.0
            slope = np.array([-(shape(x + e, z)[0] - shape(x - e, z)[0]) / (2 * e), 1.0,
                              -(shape(x, z + e)[0] - shape(x, z - e)[0]) / (2 * e)])
            lie = align(slope / np.linalg.norm(slope) * 0.75 + UP * 0.25)
            layers = 1 if stack > 0.4 else 2 + int(stack * 7.5)           # a stack of floors come down together
            for layer in range(layers):
                pitch, turn, dx, dz = tilts[layer]
                if level == 2 and layer >= 2:
                    continue
                piece, width, reach = library[(pick + layer) % len(library)]
                y = top - (0.15 + 0.5 * sink) + layer * 0.42
                place = move(x + dx * layer, y, z + dz * layer) @ lie @ rot_y(heading + turn * min(layer, 1)) @ \
                    rot_x(pitch if layer == 0 else pitch * 0.35) @ move(0.0, 0.0, reach / 2)
                soup.extend(piece, place)
        core = R.new_bm()
        R.mound(core, sx, sz, h, seed, 1.2)
        piles.append((soup, matrix, bm_soup(core)))
    return piles


def write(soup, out, name, level):
    counts = {}
    low, high = np.full(3, 1e9), np.full(3, -1e9)
    for part in PARTS:
        path = out / f"{name}_{part}_LOD{level}.mesh"
        merged = soup.merged(part)
        if merged is None:
            path.unlink(missing_ok=True)
            continue
        counts[part] = write_arrays(path, *merged, smooth=part == "Rebar",
                                    soften=SOFTEN if part in ("Break", "Concrete", "Brick") else 0.0)
        low, high = np.minimum(low, merged[0].min(axis=0)), np.maximum(high, merged[0].max(axis=0))
    return counts, low, high


def write_arrays(path, p, n, uv, c, idx, smooth=False, soften=0.0):
    """One part's mesh. Corners at one place with one normal and uv become one vertex, its
    colour their mean (the paint differs a little from face to face, which made every corner
    its own vertex: a third of a 264-byte-a-vertex file); `smooth` shades by place alone
    (bars: a few-sided tube reads round); `soften` (degrees) does so for the corners whose
    normal lies within that of the place's mean (a rough break's facets share vertices, a
    block's square edges stay sharp: 54.7 degrees from their corner's mean)."""
    n = wa.normalize(n)
    if smooth or soften > 0.0:
        _, group = np.unique(np.round(p, 4), axis=0, return_inverse=True)
        group = group.reshape(-1)
        total = np.zeros((group.max() + 1, 3))
        np.add.at(total, group, n)
        mean = wa.normalize(total)[group]
        near = np.ones(len(n), bool) if smooth else np.sum(mean * n, axis=1) > math.cos(math.radians(soften))
        n = np.where(near[:, None], mean, n)
    rows = np.round(np.concatenate([p, n, uv], axis=1), 4)
    unique, first, inverse = np.unique(rows, axis=0, return_index=True, return_inverse=True)
    inverse = inverse.reshape(-1)
    colour = np.zeros((len(unique), 4))
    np.add.at(colour, inverse, c)
    colour /= np.bincount(inverse, minlength=len(unique))[:, None]
    idx = inverse[idx]
    idx = idx[(idx[:, 0] != idx[:, 1]) & (idx[:, 1] != idx[:, 2]) & (idx[:, 0] != idx[:, 2])]
    mb = wa.MeshBuilder()
    mb.p, mb.n, mb.uv, mb.c = unique[:, 0:3], unique[:, 3:6], unique[:, 6:8], np.round(colour, 4)
    mb.t = []
    mb.idx = idx
    mb.write_native(Path(path))
    return int(len(idx))


def write_collision(soup, path):
    """A collider's mesh: every part of the soup as one."""
    merged = [soup.merged(part) for part in soup.parts]
    base, stacked = 0, []
    for chunk in merged:
        stacked.append(chunk[4] + base)
        base += len(chunk[0])
    p = np.concatenate([chunk[0] for chunk in merged])
    n = np.concatenate([chunk[1] for chunk in merged])
    return write_arrays(path, p, n, np.zeros((len(p), 2)), np.ones((len(p), 4)), np.concatenate(stacked))


def tally(entry, counts, level):
    entry["triangles"].append(sum(counts.values()))
    for part in counts:
        entry["parts"].setdefault(part, [0] * level)
    for part in entry["parts"]:
        entry["parts"][part].append(counts.get(part, 0))


def keep_blend(soup, name, work):
    """Level 0 as Blender objects, one a part: the source of record."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for part in PARTS:
        merged = soup.merged(part)
        if merged is None:
            continue
        p, n, uv, c, idx = merged
        mesh = bpy.data.meshes.new(f"{name}_{part}")
        mesh.from_pydata(p[:, [0, 2, 1]].tolist(), [], idx[:, ::-1].tolist())
        loops = np.zeros(len(mesh.loops), dtype=np.int64)
        mesh.loops.foreach_get("vertex_index", loops)
        colour = mesh.color_attributes.new("Col", "FLOAT_COLOR", "CORNER")
        colour.data.foreach_set("color", c[loops].reshape(-1))
        mesh.materials.append(bpy.data.materials.new(part))
        bpy.context.scene.collection.objects.link(bpy.data.objects.new(f"{name}_{part}", mesh))
    bpy.ops.wm.save_as_mainfile(filepath=str(work / f"{name}.blend"))


def build(job):
    out, work, name = Path(job["out"]), Path(job["work"]), job["name"]
    out.mkdir(parents=True, exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for part in R.PARTS:
        bpy.data.materials.get(part) or bpy.data.materials.new(part)
    building = Building(job)
    report = {"name": name, "parts": {}, "triangles": [], "piles": [], "width": building.W, "depth": building.D,
              "height": building.H, "floors": building.n}
    first = None
    for level in range(int(job.get("levels", 3))):
        started = time.time()
        soup = Soup()
        collision = Soup() if level == 0 else None
        kept, panels = building.facade(soup, level, collision)
        breaks = building.slabs(soup, level, collision)
        columns = building.columns(soup, level, collision)
        stairs = building.stair_core(soup, collision)
        building.foundation(soup, collision)
        hung = building.hanging(soup, breaks, level)
        soup.deform(building.bend)
        counts, low, high = write(soup, out, name, level)
        tally(report, counts, level)
        total = report["triangles"][-1]
        piles = rubble(job, building, level)
        for k, (pile, matrix, mound) in enumerate(piles):
            if level == 0:
                spec = job["rubble"][k]
                report["piles"].append({"x": spec["x"], "z": spec["z"], "yaw": spec.get("yaw", 0.0), "parts": {},
                                        "triangles": []})
            entry = report["piles"][k]
            counts, pile_low, pile_high = write(pile, out, f"{name}_Pile{k}", level)
            tally(entry, counts, level)
            if level == 0:
                entry.update(low=pile_low.tolist(), high=pile_high.tolist(),
                             collision=write_collision(mound, out / f"{name}_Pile{k}_Collision.mesh"))
        if level == 0:
            report.update(low=low.tolist(), high=high.tolist(), panels=[kept, panels], columns=columns, stairs=stairs,
                          hanging=hung)
            collision.deform(building.bend)
            report["collision"] = write_collision(collision, out / f"{name}_Collision.mesh")
            # Where the bend puts the roof's edges and middle (for fitting it against a neighbour).
            report["roof"] = {key: building.bend_point(point).round(2).tolist() for key, point in (
                ("front", (building.W / 2, building.H, 0.0)), ("back", (building.W / 2, building.H, -building.D)),
                ("middle", (building.W / 2, building.H, -building.D / 2)))}
            report["face"] = [building.bend_point((building.W / 2, y, 0.0)).round(2).tolist()
                              for y in np.linspace(0.0, building.H, 25)]
            first = Soup()                  # the whole wreck, piles in place, for the .blend
            first.extend(soup)
            for pile, matrix, _ in piles:
                first.extend(pile, matrix)
        print(f"LEVEL {level}: {total} triangles, {time.time() - started:.0f} s", counts, flush=True)
    (work / f"{name}.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    if job.get("blend", True):
        keep_blend(first, name, work)
    print("DONE wreck", name, report["triangles"], flush=True)


def main():
    job = json.loads(Path(sys.argv[sys.argv.index("--") + 1]).read_text(encoding="utf-8"))
    build(job)


if __name__ == "__main__":
    main()
