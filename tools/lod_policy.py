"""Detail levels for the game's models (.claude/rules/modelling-assets.md "Detail levels"):
how many levels a model gets and at what distances they switch, from its triangle count
and size. Every asset tool takes its levels from here, so the rule is in one place.

The target machine is an RTX 4090 at 1440p (memory: perf-target-hardware); a few hundred
triangles more per object cost nothing there, while a level that drops a model to a
handful of triangles makes it pop or vanish within a few metres. So:

  - a model under SINGLE_LEVEL triangles has one level (no reduced levels at all);
  - under TWO_LEVELS triangles it has two;
  - a reduced level keeps at least MIN_KEEP of the level before it, so the silhouette
    holds (a level that would keep less is dropped, the one before it carries on);
  - levels switch by the model's size on screen: the first at about 40 px tall at
    1440p (25 x its largest dimension), the second at about 14 px (75 x), never
    nearer than NEAREST.

A model placed in the tens of thousands (kit modules, weed patches, scatter) may keep a
far level below these counts: pass `mass=True`; its far level still switches no nearer
than NEAREST[1].

Usage (from a tool):
    import lod_policy
    plan = lod_policy.plan(triangles, size)          # -> Plan(levels, distances)
    keep = lod_policy.keep_levels(counts)            # which of the built levels to keep
"""

from dataclasses import dataclass

SINGLE_LEVEL = 1500     # triangles at LOD0 below which a model has one level
TWO_LEVELS = 6000       # ... below which it has two
MIN_KEEP = 0.25         # a level keeps at least this share of the one before it
TARGET_KEEP = (0.5, 0.2)    # what a reduction aims for: LOD1 / LOD0, LOD2 / LOD0
SCREEN_FACTOR = (25.0, 75.0)    # switch distance per metre of the model's largest dimension
NEAREST = (40.0, 120.0)         # metres: no switch nearer than these


@dataclass
class Plan:
    levels: int                 # 1, 2 or 3
    distances: tuple            # (lod1, lod2) metres; unused entries are the far value


def distances(size):
    """(lod1, lod2) switch distances in metres for a model whose largest dimension is size."""
    return (max(NEAREST[0], SCREEN_FACTOR[0] * size), max(NEAREST[1], SCREEN_FACTOR[1] * size))


def plan(triangles, size, mass=False):
    """Levels and switch distances for a model of `triangles` at LOD0, `size` metres across."""
    near, far = distances(size)
    if mass and triangles >= 200:
        return Plan(2 if triangles < TWO_LEVELS else 3, (near, far))
    if triangles < SINGLE_LEVEL:
        return Plan(1, (near, far))
    return Plan(2 if triangles < TWO_LEVELS else 3, (near, far))


def keep_levels(counts, size=1.0, mass=False):
    """Which built levels to keep, from their triangle counts (LOD0 first): indices into
    counts. Drops levels past the plan's count and any level that keeps less than
    MIN_KEEP of the level before it (it would pop)."""
    want = plan(counts[0], size, mass).levels
    kept = [0]
    for index in range(1, min(len(counts), want)):
        if counts[index] <= 0 or counts[index] < MIN_KEEP * counts[kept[-1]]:
            break
        kept.append(index)
    return kept


def mesh_triangles(asset):
    """Triangles of a native .mesh (an asset path "Assets/..." or a file path); 0 when missing."""
    import struct
    from pathlib import Path
    path = Path(asset)
    if not path.is_absolute() and str(asset).startswith("Assets/"):
        path = Path(__file__).resolve().parents[1] / "Engine" / "Core" / asset
    if not path.exists():
        return 0
    with open(path, "rb") as f:
        _, _, count, index_count = struct.unpack("<4I", f.read(16))
    return (index_count or count) // 3


def apply_parts(parts, size, mass=False):
    """A prefab's parts (woodland_assets.write_prefab dicts: mesh, lods, lod1, lod2) put on the
    policy: the levels kept are chosen from the whole prefab's triangles per level, every part
    keeps the same levels, and the switch distances follow its size. A two-level prefab repeats
    its second level as the third (a level past the end of a list hides the part). Returns
    (levels kept, (lod1, lod2))."""
    depth = max([1] + [1 + len(part.get("lods") or []) for part in parts])

    def level(part, index):
        if index == 0:
            return part["mesh"]
        lods = part.get("lods") or []
        if not lods:
            return part["mesh"]      # no levels of its own: the full mesh at every distance
        return lods[index - 1] if index - 1 < len(lods) else ""
    counts = [sum(mesh_triangles(level(part, index)) for part in parts if level(part, index)) for index in range(depth)]
    kept = keep_levels(counts, size, mass)
    near, far = (round(value, 1) for value in plan(counts[0], size, mass).distances)
    for part in parts:
        if len(kept) == 1:
            part["lods"] = []
        else:
            chosen = [level(part, index) for index in kept[1:]]
            part["lods"] = chosen + chosen[-1:] if len(kept) == 2 else chosen
        part["lod1"], part["lod2"] = near, far
    return len(kept), (near, far)


def mesh_size(asset):
    """Largest dimension (m) of a native .mesh's bounds; 0 when missing."""
    import numpy as np
    from pathlib import Path
    import woodland_assets as wa
    path = Path(asset)
    if not path.is_absolute() and str(asset).startswith("Assets/"):
        path = Path(__file__).resolve().parents[1] / "Engine" / "Core" / asset
    if not path.exists():
        return 0.0
    positions = wa.read_native_mesh(path)[0]
    return float(np.max(positions.max(axis=0) - positions.min(axis=0))) if len(positions) else 0.0


def apply_prefab(path, mass=False):
    """Puts a written prefab's Mesh parts on the policy in place (lodMeshes, switch distances).
    Returns (levels, distances) or None when it has no mesh parts."""
    import xml.etree.ElementTree as ET
    from pathlib import Path
    ns = "urn:engine-components"
    ET.register_namespace("components", ns)
    tree = ET.parse(path)
    meshes = list(tree.getroot().iter(f"{{{ns}}}Mesh"))
    if not meshes:
        return None
    parts = []
    for mesh in meshes:
        holder = mesh.find("Mesh.lodMeshes")
        lods = [item.text or "" for item in holder.findall("item")] if holder is not None else []
        parts.append(dict(mesh=mesh.get("Mesh.file"), lods=lods))
    size = max(mesh_size(part["mesh"]) for part in parts)
    result = apply_parts(parts, size, mass)
    for mesh, part in zip(meshes, parts):
        mesh.set("Mesh.gpuLod1Distance", f"{part['lod1']:g}")
        mesh.set("Mesh.gpuLod2Distance", f"{part['lod2']:g}")
        holder = mesh.find("Mesh.lodMeshes")
        if holder is not None:
            mesh.remove(holder)
        if part["lods"]:
            holder = ET.SubElement(mesh, "Mesh.lodMeshes")
            for entry in part["lods"]:
                ET.SubElement(holder, "item").text = entry
    ET.indent(tree, "  ")
    text = "<?xml version='1.0' encoding='utf-8'?>\n" + ET.tostring(tree.getroot(), encoding="unicode") + "\n"
    Path(path).write_text(text, encoding="utf-8", newline="\n")
    return result


if __name__ == "__main__":
    import sys
    from pathlib import Path
    if len(sys.argv) > 2 and sys.argv[1] == "--apply":
        # python tools/lod_policy.py --apply <folder>... : every prefab under the folders
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        tally = {}
        for folder in sys.argv[2:]:
            for prefab in sorted(Path(folder).rglob("*.prefab")):
                result = apply_prefab(prefab)
                if result:
                    tally[result[0]] = tally.get(result[0], 0) + 1
        print("prefabs by levels kept:", dict(sorted(tally.items())))
        sys.exit(0)
    for tris, size in ((40, 0.4), (900, 2.0), (2500, 1.2), (14000, 4.0), (37000, 13.0), (60000, 4.8)):
        p = plan(tris, size)
        print(f"{tris:6d} tris {size:5.1f} m: {p.levels} level(s), switch at {p.distances[0]:.0f} / {p.distances[1]:.0f} m")
