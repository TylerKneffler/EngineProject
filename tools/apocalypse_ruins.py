"""Ruins for the abandoned city (.md/apocalypse_notes.md, .claude/rules/modelling-assets.md):
collapsed and damaged building pieces and what buildings break into, as prefabs under
Engine/Core/Assets/Apocalypse/Ruins.

Found (scans and models from Sketchfab under CC Attribution, downloaded from the
Objaverse mirror into .local/apocalypse/models/glb; SCANS and SHEETS below):
  rubble and brick piles, a debris field, broken concrete chunks, a broken barrier, a
  cinder block, a ruined stone corner; corrugated sheets (bent here).
Modelled in Blender (tools/blender/ruins.py, PIECES there), because no usable scan was
found: broken slabs, column and beam pieces with their reinforcing bars, bar bundles and
tangles, steel beams (rusted, paint left in patches), pipes and a galvanised duct, loose
bricks, glass shards; the pieces that fit buildings (walls with a hole, wall ends, a
burnt shell wall, a collapsed corner, hanging floor edges, facade panels); the large
piles (fragments all the way down: concrete lumps, slab pieces and bricks in three
sizes over a core of fines, with slabs and beams half buried) and the stacks of fallen
floors.

Detail levels (tools/lod_policy.py, .claude/rules/modelling-assets.md): every piece,
modelled or scanned, gets its level count from its level-0 triangles and its switch
distances from its size; a reduced level keeps at least a quarter of the one before it.

This tool
  1. downloads the scans (cached) and the CC0 texture sets (ambientCG, cached under
     .local/apocalypse/ruins/textures) and cooks the sets to KTX2 under Ruins/Textures/PBR;
  2. runs Blender headless: "build" for the modelled pieces (every part and level, and a
     coarse collision mesh), "scan" per scan (ground cut away, reduced, re-baked onto a
     new atlas), "keep" per corrugated sheet; skipped when the outputs are newer than
     the scripts and the table entry is unchanged (--force redoes them);
  3. writes the shared materials (MATERIALS: world-space projection for concrete, breaks,
     steel, galvanised sheet and the fines of piles; the UV map for brick and plaster,
     whose breaks follow the courses, and for the ribbed bars, whose texture is
     generated here; vertex colours for dust and soot; vertex alpha 0 for the paint on
     steel; blended glass), a material per scan (its colour graded where the scan's
     light was off), and a prefab per piece with its levels, a collider and a static
     body under Ruins/Prefabs;
  4. writes the example prefabs (EXAMPLES: set pieces whose children are the piece
     prefabs), Ruins/pieces.json (category, size, triangles per level, placement) and
     Ruins/ATTRIBUTION.md;
  5. --render: every piece and example read back from its exported meshes and rendered
     in Blender beside a 1.8 m figure into .local/apocalypse/ruins/renders (contact
     sheets sheet_*.jpg).

Colliders: a box fitted to the mesh for loose props; a MeshObjectCollider on a coarse
mesh (the far level, or <name>_Collision.mesh) for what a box fits badly: piles one
walks over, walls with openings, leaning and hanging pieces.

Build TextureCook first (cmake --build build --config RelWithDebInfo --target TextureCook).
Blender is required (the newest under C:/Program Files/Blender Foundation, or on PATH).

Usage: python tools/apocalypse_ruins.py [--only name,...] [--force] [--render [name,...]]
"""

import argparse
import gzip
import hashlib
import json
import math
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path
from xml.sax.saxutils import quoteattr

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import building_materials  # noqa: E402
import woodland_assets as wa  # noqa: E402

ROOT = wa.ROOT
RUINS = wa.ASSETS / "Apocalypse" / "Ruins"
MESHES, TEXTURES, MATERIALS_DIR, PREFABS = RUINS / "Meshes", RUINS / "Textures", RUINS / "Materials", RUINS / "Prefabs"
DOWNLOADS = ROOT / ".local" / "apocalypse" / "models"
LOCAL = ROOT / ".local" / "apocalypse" / "ruins"
WORK, TEXTURE_CACHE, RENDERS = LOCAL / "work", LOCAL / "textures", LOCAL / "renders"
SCRIPT = ROOT / "tools" / "blender" / "ruins.py"
MIRROR = "https://huggingface.co/datasets/allenai/objaverse/resolve/main/"
AGENT = {"User-Agent": "asset-fetch/1.0"}
LICENCES = {"CC Attribution": ("CC BY 4.0", "https://creativecommons.org/licenses/by/4.0/")}

# Part (tools/blender/ruins.py PARTS) -> the shared material: ambientCG set, metres a
# repeat (world-space projection) or "uv" (the mesh's UV map, 1.5 m a repeat), whether
# the texture is divided by its mean colour (the vertex colour then sets the tone), and
# further Material fields.
MATERIALS = {
    "Concrete": dict(set="Concrete044C", scale=2.4, detail=True, weathering=0.6),
    "Break": dict(set="Concrete018", scale=0.8, detail=True, weathering=0.25, vertexAlphaMasksTextures=True),
    "Brick": dict(set="Bricks097", scale="uv", detail=False, weathering=0.5, doubleSided=False),
    "Plaster": dict(set="PaintedPlaster017", scale="uv", detail=False, weathering=0.9),
    # Rusted steel; vertex alpha 0 shows the plain vertex colour: the paint left on it.
    "Steel": dict(set="Rust004", scale=1.1, detail=True, weathering=0.0, doubleSided=True,
                  vertexAlphaMasksTextures=True),
    # The fines of a pile's core (dust, grit, crushed mortar), seen between fragments.
    "Rubble": dict(set="Gravel040", scale=1.6, detail=False, weathering=0.0),
    # Broken window glass: blended, near mirror smooth, so each shard catches the sun.
    "Glass": dict(set=None, baseColor=[0.5, 0.58, 0.55], baseColorAlpha=0.3, alphaMode="Blend", roughness=0.04,
                  reflectionStrength=0.9, doubleSided=True, castsShadows=False),
    # Ribbed reinforcing bar, rusted: a texture generated here (rebar_texture), on the
    # bars' own UV map (around the bar, along it).
    "Rebar": dict(set="RebarRibbed", scale="uv", detail=False, weathering=0.0, generated=True),
    # Galvanised sheet (ducts): the colour and normal of a mottled zinc coating, plain
    # metal and roughness factors.
    "Galv": dict(set="Metal041A", scale=1.2, detail=False, weathering=0.4, orm=False, metallic=0.6,
                 roughness=0.6, doubleSided=True),
}

# Modelled pieces: name prefix -> (category, placement, collider). Detail levels and
# their switch distances come from tools/lod_policy.py.
MODELLED = [
    ("Chunk_Concrete", "chunk", "ground", "box"),
    ("Slab_Broken", "slab", "ground", "box"),
    ("Column_", "column", "ground", "box"),
    ("Beam_", "beam", "ground", "box"),
    ("Rebar_", "rebar", "ground", "none"),
    ("IBeam_", "steel", "ground", "box"),
    ("Pipe_", "pipe", "ground", "box"),
    ("Duct_", "pipe", "ground", "box"),
    ("Bricks_Loose", "bricks", "ground", "none"),
    ("Glass_", "glass", "ground", "none"),
    ("WallHole_", "wall_hole", "wall replacement", "mesh"),
    ("Wall_Burnt", "wall_hole", "wall replacement", "mesh"),
    ("WallEnd_", "wall_end", "wall replacement", "mesh"),
    ("Corner_Stub", "corner", "wall replacement", "mesh"),
    ("Corner_", "corner", "ground", "mesh"),
    ("SlabEdge_", "slab_edge", "floor edge", "mesh"),
    ("Panel_Leaning", "panel", "against wall", "mesh"),
    ("Panel_Fallen", "panel", "ground", "box"),
    ("Rubble_Skirt", "rubble_medium", "against wall", "mesh"),
    ("Rubble_Mixed_S", "rubble_small", "ground", "mesh"),
    ("Rubble_Mixed_M", "rubble_medium", "ground", "mesh"),
    ("Rubble_Large_A", "rubble_large", "against wall", "mesh"),
    ("Rubble_Large", "rubble_large", "ground", "mesh"),
    ("Pancake_Stack_M", "rubble_medium", "ground", "mesh"),
    ("Pancake_Stack_L", "rubble_large", "ground", "mesh"),
]

# Scans: prefab -> the download (glb stem), its Sketchfab id, the real size (m: the
# longest horizontal side; "height" instead where given), cut (the share of its height
# removed above the ground it was scanned on; None: a loose object), the triangles of
# level 0 (its reduced levels and their distances: tools/lod_policy.py), the atlas
# size, options of tools/blender/ruins.py scan(), and grade: a colour correction of the
# baked colour (grade_colour).
S, M, L = 5000, 14000, 24000
SCANS = {
    "Rubble_Mixed_M_A": dict(source="ruin_heap_arthur", uid="042bc78e7d1d4275b3cd87e97f35d11c", size=4.4, cut=None,
                             triangles=M, texture=2048, category="rubble_medium", collider="mesh"),
    "Rubble_Mixed_M_B": dict(source="ruin_bricks_shenmi", uid="d8e45eed50b0404f97719fd32d581c5d", size=3.6, cut=0.06,
                             triangles=M, texture=2048, category="rubble_medium", collider="mesh",
                             grade=dict(balance=(1.07, 1.0, 0.86), saturation=0.6, contrast=0.9)),
    "Rubble_Concrete_M_A": dict(source="ruin_rubble_greenall", uid="be4004fb62df4f6ab4869e1f7c339867", size=3.2,
                                cut=0.14, triangles=M, texture=2048, category="rubble_medium",
                                collider="mesh", rough=0.95,
                                grade=dict(balance=(1.08, 1.02, 0.9), saturation=0.75, contrast=0.55, highlight=0.62,
                                           gain=1.1)),
    "Rubble_Slabs_M_A": dict(source="ruin_rubble_joeshu", uid="73bf27415ba141aa951a79c6f0782b7b", size=5.0, cut=0.05,
                             crop=dict(low=[0, 0, 0], high=[1, 0.6, 1]),
                             triangles=M, texture=2048, category="rubble_medium", collider="mesh"),
    "Rubble_Debris_Field_A": dict(source="ruin_interior_debris", uid="26a39af97df845f49b4a16e33a5fa06a", size=8.0,
                                  cut=None, triangles=L, texture=2048, category="rubble_medium",
                                  collider="none", sink=0.03,
                                  trim=dict(radius=0.8, noise=0.22, feather=0.6, depth=0.07)),
    "Rubble_Pavers_S_A": dict(source="ruin_brickpile_randomscan", uid="f6e69df7b0a1473498e551a81a942d81", size=1.7,
                              cut=0.22, triangles=S, texture=1024, category="rubble_small",
                              collider="box"),
    "Bricks_Pile_A": dict(source="ruin_brickpile_red", uid="a61ea99ff8da40c8998741afb8a57a84", size=2.3, cut=None,
                          triangles=S, texture=1024, category="bricks", collider="mesh"),
    "Bricks_Pile_L_A": dict(source="ruin_tiles_pile", uid="7e0e42882f354a7aa59fa049e22664ef", size=4.2, cut=None,
                            triangles=M, texture=2048, category="bricks", collider="mesh"),
    "Ruin_Stone_Corner_A": dict(source="ruin_quarry_debris", uid="9593c93b0b7f4c3595f267aad5f1098c", size=7.5,
                                cut=None, triangles=L, texture=2048, category="corner",
                                collider="mesh"),
    "Chunk_Concrete_Scan_A": dict(source="ruin_chunks4", uid="0d654a6e33624665ad20c5191f5d9d95", size=0.6, cut=None,
                                  objects=[0], triangles=1400, texture=1024, category="chunk", collider="box"),
    "Chunk_Concrete_Scan_B": dict(source="ruin_chunks4", uid="0d654a6e33624665ad20c5191f5d9d95", size=0.5, cut=None,
                                  objects=[1], triangles=1400, texture=1024, category="chunk", collider="box"),
    "Chunk_Concrete_Scan_C": dict(source="ruin_chunks4", uid="0d654a6e33624665ad20c5191f5d9d95", size=0.4, cut=None,
                                  objects=[2], triangles=1400, texture=1024, category="chunk", collider="box"),
    "Chunk_Concrete_Scan_D": dict(source="ruin_chunks4", uid="0d654a6e33624665ad20c5191f5d9d95", size=0.8, cut=None,
                                  objects=[3], triangles=1400, texture=1024, category="chunk", collider="box"),
    "Chunk_Barrier_Broken_A": dict(source="ruin_broken_barrier", uid="cc69ab60fb5345a7b8a3bcca1c3cb1d8", size=1.2,
                                   cut=None, triangles=3000, texture=1024, category="chunk", collider="box"),
    "CinderBlock_A": dict(source="ruin_cinder_dex", uid="195436495a6442598f7cf3cac21cdbaa", size=0.39, cut=None,
                          triangles=900, texture=512, category="bricks", collider="box"),
}
# Corrugated sheets of one model, kept on their own UV maps and bent in Blender.
SHEET = dict(source="ruin_corrugated", uid="ea06568a9e304ecc806cb7cb0552e269")
SHEETS = {
    "Sheet_Corrugated_Bent_A": dict(objects=[0], size=2.4, bend=75, fold_at=0.15, crumple=20, seed=1),
    "Sheet_Corrugated_Bent_B": dict(objects=[1], size=2.6, twist=40, crumple=45, seed=2),
    "Sheet_Corrugated_Bent_C": dict(objects=[2], size=2.2, bend=38, fold_at=0.25, twist=12, crumple=30, seed=3),
}
SCAN_CHANGES = ("scaled to real size; ground and stray fragments removed; reduced by decimation with the scan's "
                "colour and surface detail re-baked onto a new atlas; detail levels")
SHEET_CHANGES = "one sheet taken, scaled, bent and crumpled; detail levels by decimation"

# Example set pieces: name -> (what it shows, [(prefab, x, y, z, yaw degrees)]) in the
# engine's frame (y up). Walls follow the module frame: x along the wall from the
# origin, the facade plane at z = 0 facing +z; yaw 180 turns a wall to face -z, yaw 90
# runs it back from its origin facing +x, yaw -90 runs it forward facing -x.
W3, F = 5.7, 3.3
EXAMPLES = {
    "Example_Collapsed_Corner_Stub": (
        "collapsed corner building stub, three floors, with a rubble spill into the street (about 12 x 10 m)", [
            ("Wall_Burnt_Shell_A", 0, 0, 0, 0), ("WallEnd_Brick_Tall_R", W3, 0, 0, 0),
            ("Corner_Stub_Brick_A", 0, 2 * F, 0, 0),
            ("WallHole_Brick_A", 0, 0, -W3 - 0.35, -90), ("WallEnd_Brick_L", 0, F, -1.9 - 0.35, -90),
            ("SlabEdge_Hanging_A", W3, F, -0.35, 180), ("SlabEdge_Hanging_B", W3, 2 * F, -0.35, 180),
            ("Rubble_Large_A", 4.2, 0, 0.1, 0), ("Rubble_Skirt_B", 0.4, 0, -0.5, 180),
            ("Rubble_Mixed_M_C", 2.6, 0, -3.2, 40), ("Column_Stump_A", 5.4, 0, -3.0, 20),
            ("IBeam_Bent_A", 3.0, 0.5, -2.0, 60), ("Slab_Broken_B", -1.6, 0, 1.6, 30),
            ("Chunk_Concrete_L_A", 9.0, 0, 2.4, 70), ("Chunk_Concrete_M_A", -1.2, 0, 4.2, 10),
            ("Bricks_Loose_B", -1.5, 0, -1.5, 0), ("Glass_Shards_B", 2.0, 0, 6.3, 0),
            ("Rebar_Tangle_A", 7.6, 0, 4.8, 120)]),
    "Example_Street_Blocked": (
        "a street blocked from curb to curb by a building's collapse (about 16 m across, 3 m high)", [
            ("Rubble_Large_B", 0, 0, 0, 0), ("Rubble_Large_A", -5.5, 0, -4.0, 0), ("Pancake_Stack_M_A", 5.6, 0, 2.2, 25),
            ("Rubble_Mixed_M_A", 6.6, 0, -2.6, 80), ("Rubble_Concrete_M_A", -6.8, 0, 2.8, 200),
            ("Panel_Fallen_Concrete_A", -3.0, 0, 5.6, 15), ("Slab_Broken_A", 2.6, 0, 5.2, -20),
            ("IBeam_Twisted_A", 3.4, 0, -5.2, 15), ("IBeam_Buckled_A", -7.6, 0, -0.6, 95),
            ("Chunk_Concrete_L_B", 7.9, 0, 0.4, 0), ("Chunk_Concrete_M_B", -1.0, 0, 6.8, 130),
            ("Rebar_Mat_A", 0.8, 0, -5.6, 30), ("Duct_Crushed_A", -4.4, 0, 4.2, 70),
            ("Sheet_Corrugated_Bent_A", 5.0, 0, 5.6, 40), ("Pipe_CastIron_Broken_A", -2.4, 0, -6.2, 10),
            ("Bricks_Pile_A", 8.2, 0, 4.6, 0), ("Glass_Shards_A", -6.0, 0, 6.0, 0)]),
    "Example_Pancaked_LowRise": (
        "a low-rise pancaked onto its own footprint (about 13 x 9 m): the stack of floors, wall remnants "
        "at two corners, column stumps, rubble banked round it", [
            ("Pancake_Stack_L_B", 0, 0, 0, 0), ("Rubble_Skirt_A", -2.85, 0, 3.45, 0), ("Rubble_Skirt_A", 2.85, 0, -3.95, 180),
            ("Rubble_Skirt_B", -5.45, 0, 1.9, -90), ("Rubble_Skirt_B", 5.55, 0, -1.9, 90),
            ("Corner_Stub_Brick_A", -5.45, 0, 3.45, 0), ("WallEnd_Brick_R", 3.65, 0, 3.45, 0),
            ("WallEnd_Brick_L", 5.55, 0, -3.95, 180),
            ("Column_Stump_A", 5.0, 0, 3.1, 0), ("Column_Stump_A", -5.0, 0, -3.1, 140),
            ("Column_Fallen_A", 6.3, 0, 0.4, 80), ("Beam_Broken_A", -1.5, 0, -4.6, 8),
            ("Rebar_Tangle_B", -6.2, 0, -0.5, 0), ("IBeam_Straight_A", 1.6, 0, 5.0, -8),
            ("Chunk_Concrete_L_A", -6.3, 0, 5.2, 40), ("Chunk_Concrete_M_A", 6.6, 0, -4.4, 0),
            ("Sheet_Corrugated_Bent_C", 3.4, 0, -5.0, 60), ("Bricks_Loose_A", -3.4, 0, 5.4, 0)]),
    "Example_Burnt_Shell_Wall": (
        "a burnt shell wall with window holes, 13 m long and two floors high, its ends torn, rubble "
        "banked at its foot", [
            ("WallEnd_Brick_Tall_L", -1.9, 0, 0, 0), ("Wall_Burnt_Shell_A", 0, 0, 0, 0),
            ("WallHole_Brick_A", W3, 0, 0, 0), ("WallEnd_Brick_R", W3, F, 0, 0),
            ("WallEnd_Brick_R", W3 * 2, 0, 0, 0),
            ("SlabEdge_Hanging_B", W3, F, -0.35, 180), ("Rubble_Skirt_A", 0.3, 0, 0, 0),
            ("Rubble_Skirt_B", 7.4, 0, -0.35, 180), ("Rubble_Skirt_A", 5.9, 0, 0, 0),
            ("Bricks_Loose_B", 3.0, 0, 2.6, 0), ("Glass_Shards_B", 1.0, 0, 2.2, 0),
            ("Chunk_Concrete_S_A", 6.2, 0, 2.9, 0), ("Beam_Broken_A", 4.0, 0, -2.2, 12),
            ("Pipe_Steel_Bent_A", 8.4, 0, 2.4, 50), ("Rebar_Bundle_A", 9.5, 0, -2.0, 80)]),
}


def blender():
    base = Path("C:/Program Files/Blender Foundation")
    found = sorted(base.glob("Blender */blender.exe"),
                   key=lambda p: [int(x) for x in p.parent.name.split()[1].split(".")]) if base.exists() else []
    if found:
        return found[-1]
    on_path = shutil.which("blender")
    if on_path:
        return Path(on_path)
    raise SystemExit("Blender is not installed: install it (blender.org) or point PATH at it. Nothing was modelled.")


def run_blender(job, name, done, count=1):
    WORK.mkdir(parents=True, exist_ok=True)
    job_path = WORK / f"job_{name}.json"
    job_path.write_text(json.dumps(job, indent=1), encoding="utf-8")
    result = subprocess.run([str(blender()), "--background", "--python", str(SCRIPT), "--", str(job_path)],
                            capture_output=True, text=True, encoding="utf-8", errors="replace")
    if result.stdout.count(done) < count:
        raise SystemExit(f"{name}: Blender failed\n{result.stdout[-4000:]}\n{result.stderr[-3000:]}")
    return result.stdout


def stale(stamp_path, job, outputs):
    """True when the job differs from the one stamped, or an output is missing or older
    than the Blender script."""
    stamp = hashlib.sha1(json.dumps(job, sort_keys=True).encode()).hexdigest()
    fresh = (stamp_path.exists() and stamp_path.read_text() == stamp and
             all(Path(o).exists() and Path(o).stat().st_mtime >= SCRIPT.stat().st_mtime for o in outputs))
    return (not fresh), stamp


def download(name, uid):
    target = DOWNLOADS / "glb" / f"{name}.glb"
    if target.exists() and target.stat().st_size > 0:
        return target
    paths = json.loads(gzip.open(DOWNLOADS / "object-paths.json.gz").read())
    print(f"  downloading {target.name}")
    request = urllib.request.Request(MIRROR + paths[uid], headers=AGENT)
    with urllib.request.urlopen(request, timeout=900) as response, open(target.with_suffix(".part"), "wb") as out:
        shutil.copyfileobj(response, out)
    target.with_suffix(".part").rename(target)
    return target


def catalogue():
    """Sketchfab metadata of the downloads (uid -> name, lic, faces, likes, user): the
    shared list, with what this tool's searches found merged in."""
    path = DOWNLOADS / "sketchfab_candidates.json"
    entries = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    found = LOCAL / "found.json"
    if found.exists():
        mine = json.loads(found.read_text(encoding="utf-8"))
        used = {scan["uid"] for scan in SCANS.values()} | {SHEET["uid"]}
        added = {uid: mine[uid] for uid in used if uid in mine and uid not in entries}
        if added:
            entries.update(added)
            path.write_text(json.dumps(entries, indent=1), encoding="utf-8")
    return entries


def note_sources(entries):
    """Appends the downloads this tool uses to the shared sources.md, once each."""
    path = DOWNLOADS / "sources.md"
    text = path.read_text(encoding="utf-8") if path.exists() else ""
    lines = []
    for source, uid in sorted({(s["source"], s["uid"]) for s in SCANS.values()} | {(SHEET["source"], SHEET["uid"])}):
        if f"glb/{source}.glb" in text or uid not in entries:
            continue
        e = entries[uid]
        lines.append(f"| glb/{source}.glb | {e['name']} | {e['user']} | {e['lic']} | https://sketchfab.com/3d-models/{uid} |")
    if lines:
        path.write_text(text.rstrip("\n") + "\n" + "\n".join(lines) + "\n", encoding="utf-8", newline="\n")


# --- shared materials -----------------------------------------------------------------

def periodic_noise(shape, scale, rng):
    """Smooth tiling noise (-1..1 about 0): white noise low-passed in frequency space;
    scale: the feature size in pixels (rows, columns)."""
    white = rng.standard_normal(shape)
    fy, fx = np.fft.fftfreq(shape[0])[:, None], np.fft.fftfreq(shape[1])[None, :]
    smooth = np.real(np.fft.ifft2(np.fft.fft2(white) * np.exp(-((fy * scale[0]) ** 2 + (fx * scale[1]) ** 2) * 2.0)))
    return smooth / (np.abs(smooth).max() + 1e-9)


def rebar_texture(folder, name="RebarRibbed", size=256):
    """A ribbed reinforcing bar, rusted (ASTM A615 #4: 12.7 mm, transverse ribs about
    8.5 mm apart, two longitudinal ribs): u runs once round the bar, v along it over
    RIB_REPEAT (0.06 m, 7 ribs). Writes the set's colour, GL normal, roughness and
    occlusion maps, as an ambientCG set would come."""
    from PIL import Image
    folder.mkdir(parents=True, exist_ok=True)
    if all((folder / f"{name}_{kind}.jpg").exists() for kind in ("Color", "NormalGL", "Roughness", "AmbientOcclusion")):
        return
    rng = np.random.default_rng(7)
    u = (np.arange(size) + 0.5)[None, :] / size
    v = (np.arange(size) + 0.5)[:, None] / size
    ribs, around, along = 7, 0.04, 0.06              # around: metres round the bar (12.7 mm), along: v repeat
    height = np.zeros((size, size))
    for side, sign in ((0.0, 1.0), (0.5, -1.0)):     # the two halves' ribs lean opposite ways
        inside = (((u - side) % 1.0) > 0.04) & (((u - side) % 1.0) < 0.46)
        t = ((u - side) % 1.0 - 0.04) / 0.42
        centre = v * ribs - sign * 0.35 * t - 0.18 * np.sin(np.pi * t)
        distance = np.abs(centre - np.round(centre)) / ribs * along
        rib = np.exp(-(distance / 0.0011) ** 2) * np.sin(np.pi * np.clip(t, 0, 1)) ** 0.4
        height = np.maximum(height, np.where(inside, rib, 0.0))
    for line in (0.0, 0.5):                          # longitudinal ribs
        gap = np.minimum(np.abs(u - line), 1 - np.abs(u - line)) * around
        height = np.maximum(height, np.exp(-(gap / 0.0009) ** 2) * np.ones_like(v))
    pitting = 0.15 * periodic_noise((size, size), (3, 3), rng)
    height = height * 0.0008 + pitting * 0.00012
    dy, dx = np.gradient(height, along / size, around / size)
    normal = np.dstack([-dx, dy, np.ones_like(height)])
    normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    Image.fromarray(((normal * 0.5 + 0.5) * 255).astype(np.uint8)).save(folder / f"{name}_NormalGL.jpg", quality=95)
    broad = periodic_noise((size, size), (40, 25), rng)
    fine = periodic_noise((size, size), (4, 4), rng)
    scale_patch = periodic_noise((size, size), (25, 18), rng) > 0.35          # mill scale left, dark grey-blue
    rust = np.array([0.11, 0.045, 0.022]) * (1.0 + 0.35 * broad[..., None] + 0.2 * fine[..., None])
    orange = np.array([0.22, 0.085, 0.028])
    rust = rust + (orange - rust) * np.clip(fine[..., None] * 1.6 - 0.4, 0, 1) * 0.6
    mill = np.array([0.045, 0.042, 0.04]) * (1.0 + 0.2 * fine[..., None])
    colour = np.where(scale_patch[..., None], mill, rust)
    colour *= (1.0 + 2.5 * (height[..., None] / 0.0008 - 0.3) * 0.12)            # ribs catch a little more light
    srgb = np.where(colour <= 0.0031308, colour * 12.92, 1.055 * np.clip(colour, 0, 1) ** (1 / 2.4) - 0.055)
    Image.fromarray((np.clip(srgb, 0, 1) * 255).astype(np.uint8)).save(folder / f"{name}_Color.jpg", quality=95)
    rough = np.clip(0.88 - 0.25 * scale_patch + 0.05 * fine, 0, 1)
    Image.fromarray((rough * 255).astype(np.uint8)).save(folder / f"{name}_Roughness.jpg", quality=95)
    ao = np.clip(1.0 - 0.5 * (1.0 - height / max(height.max(), 1e-9)) * 0.4, 0, 1)
    Image.fromarray((ao * 255).astype(np.uint8)).save(folder / f"{name}_AmbientOcclusion.jpg", quality=95)


def brick_rects(path, sizes=((100, 32), (70, 30))):
    """Mortar-free patches of the brick texture (pixels whose red barely exceeds their
    green and that are light are mortar): [(u0, v0, u1, v1)] on the UV map, so a loose
    brick's faces each show only brick."""
    from PIL import Image
    image = np.asarray(Image.open(path).convert("RGB"), dtype=np.float64) / 255.0
    mortar = ((image[..., 0] - image[..., 1] < 0.1) & (image[..., 0] > 0.42)).astype(np.float64)
    total = np.pad(mortar.cumsum(0).cumsum(1), ((1, 0), (1, 0)))
    rows, columns = mortar.shape
    taken = np.zeros(mortar.shape, bool)
    out = []
    for w, h in sizes:
        for y in range(0, rows - h, 6):
            for x in range(0, columns - w, 6):
                inside = total[y + h, x + w] - total[y, x + w] - total[y + h, x] + total[y, x]
                if inside / (w * h) < 0.004 and not taken[y:y + h, x:x + w].any():
                    taken[y:y + h, x:x + w] = True
                    out.append((round(x / columns, 5), round(1 - (y + h) / rows, 5), round((x + w) / columns, 5),
                                round(1 - y / rows, 5)))
    return out


def shared_materials():
    """Cooks the texture sets and writes the shared materials. Returns {part: (material
    path, what the Blender render needs to show it)}."""
    out = {}
    for part, spec in MATERIALS.items():
        fields = {key: value for key, value in spec.items() if key not in ("set", "scale", "detail", "generated", "orm")}
        look = {"vertex": True, "baseColor": fields.get("baseColor", [1, 1, 1]), "roughness": fields.get("roughness", 0.9)}
        if fields.get("alphaMode") == "Blend":
            look["alpha"] = fields.get("baseColorAlpha", 1.0)
        if fields.get("metallic"):
            look["metallic_look"] = fields["metallic"]
        if spec["set"]:
            name = spec["set"]
            if spec.get("generated"):
                rebar_texture(TEXTURE_CACHE / name, name)
            folder = building_materials.ensure_set(name, TEXTURE_CACHE)
            cooked = building_materials.cook(name, folder, TEXTURES / "PBR" / name)
            fields.update(baseColorTexture=wa.asset_path(cooked["color"]), normalTexture=wa.asset_path(cooked["normal"]))
            if spec.get("orm", True):
                fields.update(metallicRoughnessTexture=wa.asset_path(cooked["orm"]), metallic=0, roughness=1.0)
                if cooked["occlusion"]:
                    fields["occlusionTexture"] = wa.asset_path(cooked["orm"])
            if spec["scale"] != "uv":
                fields["triplanarScale"] = spec["scale"]
                look["triplanar"] = spec["scale"]
            if spec["detail"]:
                mean = building_materials.mean_linear_color(folder / f"{name}_Color.jpg")
                fields["baseColorTextureTint"] = [round(float(1.0 / max(c, 0.02)), 4) for c in mean]
                look["tint"] = fields["baseColorTextureTint"]
            look["color"] = (folder / f"{name}_Color.jpg").as_posix()
            look["mask"] = bool(spec.get("vertexAlphaMasksTextures"))
        material = wa.write_material(MATERIALS_DIR / f"ruin_{part.lower()}.material", useVertexColors=True, **fields)
        out[part] = (material, look)
    return out


# --- colliders and prefabs ------------------------------------------------------------

BODY = ('      <components:RigidBody RigidBody.bodyType="Static" RigidBody.mass="1" RigidBody.useGravity="false" '
        'RigidBody.friction="0.85" RigidBody.restitution="0" />')


def collider(kind, low, high, mesh=None):
    """Root components of a prop's collider: a box fitted to its bounds, or a mesh
    collider on a coarse mesh; with a static body."""
    if kind == "none":
        return ""
    if kind == "mesh":
        return ('      <components:MeshObjectCollider MeshObjectCollider.collisionEnabled="true" '
                f'MeshObjectCollider.meshPath={quoteattr(mesh)} MeshObjectCollider.convex="false" />\n' + BODY)
    low, high = np.array(low, float), np.array(high, float)
    low[1] = max(low[1], 0.0)
    centre, size = (low + high) / 2, np.maximum(high - low, 0.02)
    numbers = lambda v: " ".join(f"{x:.4g}" for x in v)
    return ('      <components:PrimitiveObjectCollider PrimitiveObjectCollider.collisionEnabled="true" '
            'PrimitiveObjectCollider.shape="Box" PrimitiveObjectCollider.bendGrass="false">\n'
            f'        <PrimitiveObjectCollider.center _arrayEncoding="spaceSeparatedNumbers">{numbers(centre)}'
            '</PrimitiveObjectCollider.center>\n'
            f'        <PrimitiveObjectCollider.size _arrayEncoding="spaceSeparatedNumbers">{numbers(size)}'
            '</PrimitiveObjectCollider.size>\n'
            '      </components:PrimitiveObjectCollider>\n' + BODY)


def piece_entry(name, category, place, low, high, triangles, distances, source, collider_kind, render_parts):
    size = [round(float(h - l), 3) for l, h in zip(low, high)]
    return {"prefab": wa.asset_path(PREFABS / f"{name}.prefab"), "category": category, "place": place,
            "width": size[0], "height": size[1], "depth": size[2],
            "min": [round(float(v), 3) for v in low], "max": [round(float(v), 3) for v in high],
            "triangles": triangles, "lodDistances": list(distances), "source": source, "collider": collider_kind,
            "_render": render_parts}


def clear_meshes(name):
    """The piece's engine meshes, before it is written again (a piece that now has
    fewer levels or parts leaves none behind)."""
    for level in range(3):
        (MESHES / f"{name}_LOD{level}.mesh").unlink(missing_ok=True)
        for part in MATERIALS:
            (MESHES / f"{name}_{part}_LOD{level}.mesh").unlink(missing_ok=True)


def modelled(shared, only, force):
    """Builds the modelled pieces in Blender and writes their prefabs."""
    names = json.loads(subprocess.run(
        [sys.executable, "-c", "import ast,sys,json;t=ast.parse(open(sys.argv[1],encoding='utf-8').read());"
         "d=[n for n in t.body if isinstance(n,ast.Assign) and getattr(n.targets[0],'id','')=='PIECES'][0];"
         "print(json.dumps([k.value for k in d.value.keys]))", str(SCRIPT)],
        capture_output=True, text=True, check=True).stdout)
    wanted = [n for n in names if not only or n in only]
    report_path = WORK / "build.json"
    report = json.loads(report_path.read_text(encoding="utf-8")) if report_path.exists() else {}
    newest = max(SCRIPT.stat().st_mtime, (ROOT / "tools" / "lod_policy.py").stat().st_mtime)
    todo = [n for n in wanted if force or n not in report or "distances" not in report[n]
            or report_path.stat().st_mtime < newest]
    if todo:
        print(f"Blender: modelling {len(todo)} pieces")
        rects = brick_rects(TEXTURE_CACHE / "Bricks097" / "Bricks097_Color.jpg")
        job = {"mode": "build", "out": (WORK / "meshes").as_posix(), "work": WORK.as_posix(), "brick_rects": rects}
        if len(todo) < len(names):
            job["only"] = todo
        run_blender(job, "build", "DONE build")
        report = json.loads(report_path.read_text(encoding="utf-8"))
    entries = {}
    for name in wanted:
        built = report[name]
        category, place, kind = next(row[1:] for row in MODELLED if name.startswith(row[0]))
        distances = built["distances"]
        clear_meshes(name)
        parts, render_parts = [], []
        for part, counts in built["parts"].items():
            levels = []
            for level, count in enumerate(counts):
                if not count:
                    levels.append("")
                    continue
                mesh = MESHES / f"{name}_{part}_LOD{level}.mesh"
                shutil.copyfile(WORK / "meshes" / mesh.name, mesh)
                levels.append(wa.asset_path(mesh))
            if not levels[0]:
                continue        # a part only the reduced levels have (none today)
            parts.append(dict(name=part, mesh=levels[0], lods=levels[1:], lod1=distances[0], lod2=distances[1],
                              material=wa.engine_path(shared[part][0])))
            render_parts.append({"mesh": (MESHES / f"{name}_{part}_LOD0.mesh").as_posix(), "material": shared[part][1]})
        collision = MESHES / f"{name}_Collision.mesh"
        if kind == "mesh":
            shutil.copyfile(WORK / "meshes" / collision.name, collision)
        else:
            collision.unlink(missing_ok=True)
        if len(parts) == 1:
            parts[0].pop("name")
        wa.write_prefab(PREFABS / f"{name}.prefab", name, parts,
                        collider(kind, built["low"], built["high"], wa.asset_path(collision)))
        entries[name] = piece_entry(name, category, place, built["low"], built["high"], built["triangles"], distances,
                                    "modelled (tools/blender/ruins.py)", kind, render_parts)
        print(f"{name}: {' / '.join(str(t) for t in built['triangles'])} triangles at "
              f"{distances[0]:.0f} / {distances[1]:.0f} m, "
              + " x ".join(f"{h - l:.2f}" for l, h in zip(built["low"], built["high"])) + " m")
    return entries


def flat_png(path, size, value):
    from PIL import Image
    if not path.exists():
        Image.new("L", (size, size), int(value * 255)).save(path)
    return path


def cook_maps(name, maps, size, rough=None):
    """KTX2 colour, normal and occlusion/roughness/metal of a baked or kept model."""
    tool = wa.find_texture_cook()
    if tool is None:
        raise SystemExit("TextureCook is not built (cmake --build build --config RelWithDebInfo --target TextureCook)")
    (TEXTURES / "Scans").mkdir(parents=True, exist_ok=True)
    jobs = [("Color", ["--usage", "color", maps["color"]]), ("Normal", ["--usage", "normal", maps["normal"]])]
    if "orm" in maps:
        jobs.append(("ORM", ["--usage", "mask", "--toksvig", maps["normal"], maps["orm"]]))
    else:
        flat = flat_png(WORK / f"flat_rough_{int(rough * 100)}_{size}.png", size, rough)
        jobs.append(("ORM", ["--orm", maps["ao"], str(flat), "-", "--toksvig", maps["normal"]]))
    out = {}
    newest = max(Path(p).stat().st_mtime for p in maps.values())
    for suffix, arguments in jobs:
        target = TEXTURES / "Scans" / f"{name}_{suffix}.ktx2"
        if not target.exists() or target.stat().st_mtime < newest:
            subprocess.run([str(tool), "--max-size", str(size), *arguments, str(target)], check=True,
                           stdout=subprocess.DEVNULL)
        out[suffix] = wa.asset_path(target)
    return out


def grade_colour(path, grade):
    """A colour correction of a baked scan colour map, written beside it (_graded.png):
    balance (r, g, b gains: a scan shot under a blue sky comes out blue), saturation,
    contrast about the median (a scan lit by a flash or the sun carries specular
    glints that read as polished metal), highlight (the brightest values rolled off
    above this share of white), gain."""
    from PIL import Image
    target = Path(path).with_name(Path(path).stem + "_graded.png")
    if target.exists() and target.stat().st_mtime >= Path(path).stat().st_mtime:
        return target
    image = np.asarray(Image.open(path).convert("RGB"), dtype=np.float64) / 255.0
    linear = np.where(image <= 0.04045, image / 12.92, ((image + 0.055) / 1.055) ** 2.4)
    used = linear.sum(axis=2) > 0.01
    linear = linear * np.array(grade.get("balance", (1, 1, 1)))
    grey = linear @ np.array([0.2126, 0.7152, 0.0722])
    linear = grey[..., None] + (linear - grey[..., None]) * grade.get("saturation", 1.0)
    median = np.median(grey[used])
    contrast = grade.get("contrast", 1.0)
    new = np.exp(np.log(median) + (np.log(np.maximum(grey, 1e-4)) - np.log(median)) * contrast)
    knee = grade.get("highlight")
    if knee:
        over = np.maximum(new - knee, 0.0)
        new = np.minimum(new, knee) + over / (1.0 + over / (1.0 - knee) * 2.0) * 0.5
    linear = linear * (new / np.maximum(grey, 1e-4))[..., None] * grade.get("gain", 1.0)
    srgb = np.where(linear <= 0.0031308, linear * 12.92, 1.055 * np.clip(linear, 0, 1) ** (1 / 2.4) - 0.055)
    srgb[~used] = image[~used]
    Image.fromarray((np.clip(srgb, 0, 1) * 255).astype(np.uint8)).save(target)
    return target


def found_prefab(name, report, textures, category, place, kind, source, double_sided=False, occlusion=True,
                 colour_map=None):
    fields = dict(baseColor=[1.0, 1.0, 1.0], baseColorTexture=textures["Color"], normalTexture=textures["Normal"],
                  metallicRoughnessTexture=textures["ORM"], metallic=1.0, roughness=1.0, normalScale=1.0,
                  useVertexColors=False, doubleSided=double_sided, weathering=0.3)
    if occlusion:
        fields.update(occlusionTexture=textures["ORM"], occlusionStrength=0.7)
    material = wa.write_material(MATERIALS_DIR / f"{name}.material", **fields)
    distances = report["distances"]
    clear_meshes(name)
    levels = []
    for level in range(len(report["triangles"])):
        mesh = MESHES / f"{name}_LOD{level}.mesh"
        shutil.copyfile(WORK / "meshes" / mesh.name, mesh)
        levels.append(wa.asset_path(mesh))
    wa.write_prefab(PREFABS / f"{name}.prefab", name, [dict(
        mesh=levels[0], lods=levels[1:], lod1=distances[0], lod2=distances[1], material=wa.engine_path(material))],
        collider(kind, report["low"], report["high"], levels[-1]))
    look = {"color": Path(colour_map or report["maps"]["color"]).as_posix(), "roughness": 0.85}
    print(f"{name}: {' / '.join(str(t) for t in report['triangles'])} triangles at "
          f"{distances[0]:.0f} / {distances[1]:.0f} m, "
          + " x ".join(f"{h - l:.2f}" for l, h in zip(report["low"], report["high"])) + " m")
    return piece_entry(name, category, place, report["low"], report["high"], report["triangles"], distances, source,
                       kind, [{"mesh": (MESHES / f"{name}_LOD0.mesh").as_posix(), "material": look}])


def scans(only, force, entries):
    out = {}
    for name, scan in SCANS.items():
        if only and name not in only:
            continue
        source = download(scan["source"], scan["uid"])
        job = {"mode": "scan", "source": source.as_posix(), "name": name, "out": (WORK / "meshes").as_posix(),
               "work": WORK.as_posix(), "triangles": scan["triangles"], "rough": scan.get("rough", 0.9)}
        job.update({k: scan[k] for k in ("size", "height", "cut", "texture", "objects", "crop", "rotate", "sink",
                                         "largest", "also", "reach", "trim") if k in scan})
        report_path = WORK / f"{name}.json"
        redo, stamp = stale(WORK / f"{name}.stamp", job, [report_path])
        if force or redo:
            print(f"Blender: scan {name} from {source.name}")
            run_blender(job, name, "SCANNED")
            (WORK / f"{name}.stamp").write_text(stamp)
        report = json.loads(report_path.read_text(encoding="utf-8"))
        maps = dict(report["maps"])
        if scan.get("grade"):
            maps["color"] = str(grade_colour(maps["color"], scan["grade"]))
        textures = cook_maps(name, maps, scan["texture"], job["rough"])
        e = entries[scan["uid"]]
        out[name] = found_prefab(name, report, textures, scan["category"], scan.get("place", "ground"),
                                 scan["collider"], f"scan: {e['name']} by {e['user']} (Sketchfab, {e['lic']})",
                                 colour_map=maps["color"])
    for name, sheet in SHEETS.items():
        if only and name not in only:
            continue
        source = download(SHEET["source"], SHEET["uid"])
        job = {"mode": "keep", "source": source.as_posix(), "name": name, "out": (WORK / "meshes").as_posix(),
               "work": WORK.as_posix(), **sheet}
        report_path = WORK / f"{name}.json"
        redo, stamp = stale(WORK / f"{name}.stamp", job, [report_path])
        if force or redo:
            print(f"Blender: sheet {name}")
            run_blender(job, name, "KEPT")
            (WORK / f"{name}.stamp").write_text(stamp)
        report = json.loads(report_path.read_text(encoding="utf-8"))
        textures = cook_maps(name, report["maps"], 1024)
        e = entries[SHEET["uid"]]
        out[name] = found_prefab(name, report, textures, "sheet", "ground", "box",
                                 f"model: {e['name']} by {e['user']} (Sketchfab, {e['lic']})", double_sided=True,
                                 occlusion=False)
    return out


def write_examples(pieces):
    """Set pieces: prefabs whose children are the piece prefabs."""
    out = {}
    for name, (what, children) in EXAMPLES.items():
        missing = [child[0] for child in children if child[0] not in pieces]
        if missing:
            print(f"{name}: skipped, missing {sorted(set(missing))}")
            continue
        lines = ["<?xml version='1.0' encoding='utf-8'?>",
                 '<Prefab xmlns:components="urn:engine-components" version="1" type="prefab">',
                 f'  <object name={quoteattr(name)} enabled="true">', "    <components />", "    <children>"]
        low, high = np.full(3, 1e9), np.full(3, -1e9)
        triangles = [0]          # level 0 of every child; each child switches its own levels
        render_parts = []
        for child, x, y, z, yaw in children:
            piece = pieces[child]
            a = math.radians(yaw)
            lines += [f'      <item prefab={quoteattr(piece["prefab"])} enabled="true">',
                      "        <transform>",
                      f'          <Transform.position _arrayEncoding="spaceSeparatedNumbers">{x:g} {y:g} {z:g}</Transform.position>',
                      f'          <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 {a:.8g} 0</Transform.rotation>',
                      '          <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>',
                      "        </transform>", "      </item>"]
            turn = np.array([[math.cos(a), 0, math.sin(a)], [0, 1, 0], [-math.sin(a), 0, math.cos(a)]])
            corners = np.array([[piece[k][i] for i, k in enumerate(pick)] for pick in
                                [(p, q, r) for p in ("min", "max") for q in ("min", "max") for r in ("min", "max")]])
            corners = corners @ turn.T + np.array([x, y, z])
            low, high = np.minimum(low, corners.min(axis=0)), np.maximum(high, corners.max(axis=0))
            triangles[0] += piece["triangles"][0]
            render_parts += [dict(part, position=[x, y, z], yaw=a) for part in piece["_render"]]
        lines += ["    </children>", "    <transform>",
                  '      <Transform.position _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.position>',
                  '      <Transform.rotation _arrayEncoding="spaceSeparatedNumbers">0 0 0</Transform.rotation>',
                  '      <Transform.scale _arrayEncoding="spaceSeparatedNumbers">1 1 1</Transform.scale>',
                  "    </transform>", "  </object>", "</Prefab>"]
        (PREFABS / f"{name}.prefab").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        entry = piece_entry(name, "example", "ground", low, high, triangles, (0, 0), what, "children", render_parts)
        entry["children"] = [{"prefab": child, "position": [x, y, z], "yaw": yaw} for child, x, y, z, yaw in children]
        entry.pop("lodDistances")
        out[name] = entry
        print(f"{name}: {len(children)} pieces, " + " x ".join(f"{h - l:.1f}" for l, h in zip(low, high)) + " m")
    return out


def changes(name, scan):
    if name in SHEETS:
        return SHEET_CHANGES
    text = SCAN_CHANGES
    if scan.get("trim"):
        text += "; cut to an irregular outline, its edge sunk into the ground"
    if scan.get("grade"):
        text += "; colour balance and contrast corrected"
    return text


def write_attribution(pieces, entries):
    lines = ["# Apocalypse ruins: sources and credits", "",
             "Written by `tools/apocalypse_ruins.py`; do not edit by hand. Assets under CC BY must keep this credit",
             "wherever the game's credits are shown. Prefab paths are under `Engine/Core/Assets/Apocalypse/Ruins/Prefabs`.",
             "", "## Scans and models (CC BY 4.0: credit required)", "",
             "| Prefab | Title | Author | Licence | Source | Changes |", "|---|---|---|---|---|---|"]
    for name, scan in list(SCANS.items()) + [(name, SHEET) for name in SHEETS]:
        if name not in pieces:
            continue
        e = entries[scan["uid"]]
        licence, link = LICENCES.get(e["lic"], (e["lic"], ""))
        lines.append(f"| `{name}.prefab` | {e['name']} | {e['user']} (Sketchfab) | [{licence}]({link}) | "
                     f"https://sketchfab.com/3d-models/{scan['uid']} | {changes(name, scan)} |")
    lines += ["", "Downloaded from the Objaverse mirror of Sketchfab (allenai/objaverse on Hugging Face), which stores",
              "textures at 1024 px.", "", "## Texture sets (CC0 1.0: no credit required, given anyway)", "",
              "From [ambientCG](https://ambientcg.com), used by the shared materials of the modelled pieces:", "",
              "| Material | Set |", "|---|---|"]
    for part, spec in MATERIALS.items():
        if spec["set"] and not spec.get("generated"):
            lines.append(f"| `Materials/ruin_{part.lower()}.material` | [{spec['set']}](https://ambientcg.com/a/{spec['set']}) |")
    lines += ["", "## Modelled here", "",
              "Every other prefab is modelled by `tools/blender/ruins.py` (source of record: "
              "`.local/apocalypse/ruins/work/ruins.blend`); the example prefabs are assembled from the pieces.",
              "The ribbed reinforcing-bar texture (`Textures/PBR/RebarRibbed`) is generated by "
              "`tools/apocalypse_ruins.py` (rebar_texture).", ""]
    (RUINS / "ATTRIBUTION.md").write_text("\n".join(lines), encoding="utf-8", newline="\n")


def render(pieces, names):
    RENDERS.mkdir(parents=True, exist_ok=True)
    items = []
    for name, piece in pieces.items():
        if names and name not in names:
            continue
        item = {"out": (RENDERS / f"{name}.png").as_posix(), "parts": piece["_render"]}
        if piece["category"] == "example":
            item["views"] = [(-60, 0.42), (115, 0.3)]
        elif piece["category"] in ("wall_hole", "wall_end", "corner", "panel", "slab_edge"):
            item["views"] = [(62, 0.25), (-118, 0.3)]
            if piece["category"] == "slab_edge":
                item["lift"] = 3.3
        items.append(item)
    for start in range(0, len(items), 12):
        run_blender({"mode": "render", "items": items[start:start + 12], "samples": 40}, "render", "RENDERED",
                    len(items[start:start + 12]))
        print(f"rendered {min(start + 12, len(items))} / {len(items)}")
    from PIL import Image, ImageDraw
    files = sorted(RENDERS.glob("*.png"))
    for sheet, start in enumerate(range(0, len(files), 12)):
        tiles = []
        for path in files[start:start + 12]:
            image = Image.open(path).convert("RGB").resize((640, 400))
            ImageDraw.Draw(image).text((6, 4), path.stem, fill=(255, 255, 0))
            tiles.append(image)
        board = Image.new("RGB", (3 * 640, ((len(tiles) + 2) // 3) * 400))
        for i, tile in enumerate(tiles):
            board.paste(tile, ((i % 3) * 640, (i // 3) * 400))
        board.save(RENDERS / f"sheet_{sheet:02d}.jpg", quality=88)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="comma-separated prefab names")
    parser.add_argument("--force", action="store_true", help="run Blender again for everything asked for")
    parser.add_argument("--render", nargs="?", const="", help="render the pieces (all, or the names given) in Blender")
    args = parser.parse_args()
    only = set(args.only.split(",")) if args.only else None
    for folder in (MESHES, MATERIALS_DIR, PREFABS, WORK / "meshes"):
        folder.mkdir(parents=True, exist_ok=True)
    entries = catalogue()
    note_sources(entries)
    shared = shared_materials()
    pieces_path = RUINS / "pieces.json"
    private_path = WORK / "pieces_render.json"
    pieces = json.loads(private_path.read_text(encoding="utf-8")) if private_path.exists() else {}
    pieces = {name: piece for name, piece in pieces.items() if piece["category"] != "example"}
    pieces.update(modelled(shared, only, args.force))
    pieces.update(scans(only, args.force, entries))
    pieces.update(write_examples(pieces))
    private_path.write_text(json.dumps(pieces, indent=1), encoding="utf-8")
    public = {name: {k: v for k, v in piece.items() if k != "_render"} for name, piece in sorted(pieces.items())}
    pieces_path.write_text(json.dumps(public, indent=1) + "\n", encoding="utf-8", newline="\n")
    write_attribution(pieces, entries)
    print(f"{len(pieces)} prefabs; {pieces_path.relative_to(ROOT)}")
    if args.render is not None:
        wanted = set(args.render.split(",")) if args.render else only
        render(pieces, wanted)


if __name__ == "__main__":
    main()
