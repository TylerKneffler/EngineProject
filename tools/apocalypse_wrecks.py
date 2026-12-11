"""Wrecked towers for the abandoned city (.md/apocalypse_notes.md, .claude/rules/modelling-assets.md):
whole destroyed buildings as prefabs under Engine/Core/Assets/Apocalypse/Wrecks, for what the
kit assembler cannot do (look targets 6-13 in .local/reference-images/apocalypse/README.md:
towers gutted to slabs and columns, a slice torn out with slabs hanging off the break, a
tower kinked over onto its neighbour).

Each wreck is modelled in Blender by tools/blender/wreck.py from a recipe here (WRECKS): the
facade kit whose own modules it is laid out from (so it matches the standing buildings of
that kit), its size, and its damage: chunks taken out, the share of facade stripped and of
glass left, the ragged top, hanging slabs, the bend (a lean and kinks) and the rubble piles
at its foot. Recipes give places as shares of the building (x of its width from the left end,
z of its depth from the front to -1 at the back) and heights in storeys.

This tool
  1. runs Blender headless per wreck (skipped when its outputs are newer than the scripts
     and its recipe is unchanged; --force redoes them): every part and level, a collision
     mesh, <name>.blend (level 0, the source of record) and <name>.json under
     .local/apocalypse/wrecks;
  2. copies the meshes to Wrecks/Meshes and writes Wrecks/Prefabs/<name>.prefab (a child per
     part on the kit's and the ruin set's materials, three detail levels, a
     MeshObjectCollider on the collision mesh with a static body: floors and stairs are
     walkable), each rubble pile as a prefab of its own (<name>_Pile<k>: a lot in the city
     has neighbours a pile must not land in, tools/apocalypse_ruin_rule.py places them one by
     one) and Wrecks/wrecks.json (size, the bent front face and roof for fitting a wreck
     against a neighbour, the piles and their places in the wreck's frame, triangles);
  3. --render: each wreck read back from its exported meshes and rendered in Blender
     (tools/blender/ruins.py "render") into .local/apocalypse/wrecks/renders.

Detail levels switch at LOD_DISTANCES, by the size of a tower's detail, not by
tools/lod_policy.py's size-on-screen rule (a 150 m model would keep its bars and broken edges
for 4 km).

Blender is required (the newest under C:/Program Files/Blender Foundation, or on PATH).
The ruin set's materials must exist (tools/apocalypse_ruins.py).

Usage: python tools/apocalypse_wrecks.py [--only name,...] [--force] [--render]
"""

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import woodland_assets as wa  # noqa: E402
import apocalypse_ruins as ruins  # noqa: E402

ROOT = wa.ROOT
KITS = wa.ASSETS / "Apocalypse" / "Kits"
WRECKS_DIR = wa.ASSETS / "Apocalypse" / "Wrecks"
MESHES, PREFABS = WRECKS_DIR / "Meshes", WRECKS_DIR / "Prefabs"
LOCAL = ROOT / ".local" / "apocalypse" / "wrecks"
SCRIPT = ROOT / "tools" / "blender" / "wreck.py"
RUIN_SCRIPT = ROOT / "tools" / "blender" / "ruins.py"
LOD_DISTANCES = (160.0, 520.0)
KIT_PARTS = ("Wall", "Glass", "Trim")
RUIN_PARTS = ("Concrete", "Break", "Brick", "Plaster", "Steel", "Rubble", "Glass", "Rebar", "Galv")

# name -> recipe. chunks: (x share, storey, z share, rx m, storeys, rz m[, rough]); kinks:
# (storey, degrees, storeys the turn is spread over); rubble: (x share, z m from the front
# (+ out in the street), sx, sz, height, yaw, broken floor panels on it). support: whether
# its bent front must lie on something across its street where it is placed ("required": it
# would not stand), may ("optional") or reaches nothing (left out).
WRECKS = {
    # A precast tower broken a third of the way up and folded forward: its back torn open at
    # the break, a slice out of its right side, a corner gone at the street.
    "Wreck_Precast_Kinked_A": dict(
        kit="PrecastFinTower", width=40.0, depth=30.0, floors=30, seed=7,
        strip=0.45, glass=0.25, erosion=3, hang=140, lean=2.0, pivot=0.5, support="required",
        kinks=[(11, 22.0, 4)],
        chunks=[(0.5, 12.8, -1.0, 26.0, 2.6, 9.0), (1.0, 21.0, -0.3, 9.0, 11.0, 11.0, 0.35),
                (0.0, 3.0, 0.0, 12.0, 5.0, 10.0)],
        rubble=[(-0.1, 6.0, 38.0, 30.0, 8.0, 20.0, 22), (1.15, -9.0, 34.0, 40.0, 7.0, 80.0, 18),
                (0.5, -34.0, 46.0, 22.0, 5.5, 5.0, 16), (0.6, 12.0, 30.0, 18.0, 3.0, -15.0, 8)]),
    # A glass tower leaning out over its street, bent a little more two thirds up: most of its
    # curtain wall still on it, gashes in the front and the back, a top corner gone (look
    # target 12).
    "Wreck_Glass_Leaning_A": dict(
        kit="GlassTowerModernist", width=33.5, depth=30.5, floors=34, seed=12,
        strip=0.3, glass=0.5, erosion=2, hang=70, lean=9.0, pivot=0.5, support="optional",
        kinks=[(20, 8.0, 6)],
        chunks=[(0.3, 9.0, 0.0, 10.0, 3.0, 6.0), (1.0, 31.0, -0.2, 9.0, 6.0, 9.0), (0.6, 21.0, -1.0, 13.0, 2.6, 8.0)],
        rubble=[(0.3, 8.0, 26.0, 18.0, 3.5, 10.0, 12), (0.6, -36.0, 30.0, 20.0, 5.0, 0.0, 14),
                (1.1, -6.0, 18.0, 24.0, 3.0, 70.0, 8)]),
    # A concrete tower that stands, gutted: nearly all of its facade and glass gone, floor on
    # floor of slab and column open to the sky, its top eaten away, a corner out (look targets
    # 6 and 13).
    "Wreck_Concrete_Gutted_A": dict(
        kit="ConcreteGridTower", width=36.6, depth=27.4, floors=24, seed=21,
        strip=0.8, glass=0.03, erosion=5, hang=110, lean=0.6, pivot=0.5,
        chunks=[(0.0, 21.0, 0.0, 14.0, 7.0, 12.0, 0.4), (0.7, 10.0, 0.0, 9.0, 3.0, 8.0),
                (0.4, 5.0, -1.0, 12.0, 3.0, 8.0)],
        rubble=[(0.05, 7.0, 30.0, 22.0, 5.5, -10.0, 16), (0.7, 6.0, 22.0, 16.0, 3.0, 12.0, 9),
                (0.4, -31.0, 26.0, 16.0, 3.5, 0.0, 9), (-0.2, -10.0, 16.0, 26.0, 3.5, 85.0, 8)]),
    # An art deco tower with a slice torn out of its front from the top down: the floors'
    # broken ends hang into the gap, what fell lies heaped at its foot (look targets 7 and 8).
    "Wreck_ArtDeco_Slice_A": dict(
        kit="ArtDecoTower", width=30.0, depth=30.0, floors=28, seed=33,
        strip=0.2, glass=0.2, erosion=2, hang=150, lean=0.0, pivot=0.5,
        chunks=[(0.72, 19.0, 0.0, 6.5, 11.0, 13.0, 0.25), (0.72, 28.0, -0.2, 9.0, 4.0, 14.0),
                (0.1, 6.0, -1.0, 8.0, 2.5, 6.0)],
        rubble=[(0.72, 10.0, 28.0, 24.0, 8.0, 0.0, 24), (0.2, 5.0, 16.0, 12.0, 2.0, 20.0, 6),
                (0.1, -33.0, 20.0, 14.0, 3.0, 0.0, 8)]),
    # A tower broken near its foot and fallen across the street: it lies on what stands
    # opposite, a bridge of floors on edge (look target 11).
    "Wreck_Steel_Fallen_A": dict(
        kit="SteelDiagridTower", width=30.5, depth=30.5, floors=22, seed=44,
        strip=0.5, glass=0.15, erosion=3, hang=60, lean=3.0, pivot=0.5, support="required",
        kinks=[(3, 70.0, 3)],
        chunks=[(0.5, 4.5, -1.0, 20.0, 2.4, 9.0), (0.0, 14.0, -0.5, 8.0, 4.0, 20.0, 0.4),
                (0.8, 20.0, 0.0, 10.0, 3.0, 10.0)],
        rubble=[(0.5, -34.0, 34.0, 20.0, 5.0, 0.0, 16), (-0.15, -8.0, 18.0, 30.0, 4.5, 80.0, 10),
                (1.15, -8.0, 18.0, 30.0, 4.5, 95.0, 10), (0.5, 8.0, 26.0, 14.0, 2.5, 0.0, 8)]),
    # A brick walk-up with one end sheared off from roof to cellar: rooms open to the street
    # in section, the floors' broken ends over the heap of what came down (look target 8).
    "Wreck_Tenement_Sheared_A": dict(
        kit="BrickTenement", width=22.8, depth=20.0, floors=6, seed=55,
        strip=0.08, glass=0.3, erosion=1, hang=45, lean=0.0, pivot=0.5,
        chunks=[(1.0, 3.0, -0.45, 9.5, 8.0, 15.0, 0.3), (0.25, 6.0, 0.0, 5.0, 1.6, 5.0)],
        rubble=[(1.0, -9.0, 22.0, 26.0, 6.0, 0.0, 22), (0.9, 9.0, 18.0, 12.0, 2.5, 10.0, 8),
                (0.2, 4.0, 10.0, 7.0, 1.4, -10.0, 4)]),
}


def kit_job(folder):
    kit = json.loads((KITS / folder / "kit.json").read_text(encoding="utf-8"))
    return kit, {"bay": kit["bay"], "ground": kit["ground"], "floor": kit["floor"], "crown": kit["crown"],
                 "blockBays": kit.get("blockBays", 0), "core": kit.get("pieces", {}).get("core"),
                 "modules": kit["modules"], "glass": kit.get("glassParts", {}), "trim": kit.get("trimParts", {}),
                 "groundDefault": kit.get("groundDefault"), "ruin": kit.get("ruin")}


def job_of(name, recipe):
    kit, kit_part = kit_job(recipe["kit"])
    W, D, G, F = recipe["width"], recipe["depth"], kit["ground"], kit["floor"]
    level = lambda storey: G + (storey - 1) * F if storey > 0 else storey * G
    chunks = [{"c": [c[0] * W, level(c[1]), c[2] * D], "r": [c[3], c[4] * F, c[5]], "rough": c[6] if len(c) > 6 else 0.3}
              for c in recipe.get("chunks", [])]
    return {"name": name, "out": (LOCAL / "meshes").as_posix(), "work": LOCAL.as_posix(), "seed": recipe.get("seed", 1),
            "width": W, "depth": D, "floors": recipe["floors"], "levels": 3, "kit": kit_part,
            "damage": {"chunks": chunks, "strip": recipe.get("strip", 0.4), "glass": recipe.get("glass", 0.25),
                       "erosion": recipe.get("erosion", 0), "hang": recipe.get("hang", 0)},
            "bend": {"lean": recipe.get("lean", 0.0), "pivot": recipe.get("pivot", 0.5),
                     "kinks": [{"floor": k[0], "angle": k[1], "storeys": k[2]} for k in recipe.get("kinks", [])]},
            "rubble": [{"x": r[0] * W, "z": r[1], "sx": r[2], "sz": r[3], "h": r[4], "yaw": r[5], "slabs": r[6]}
                       for r in recipe.get("rubble", [])]}


def run_blender(script, job, name, done):
    LOCAL.mkdir(parents=True, exist_ok=True)
    job_path = LOCAL / f"job_{name}.json"
    job_path.write_text(json.dumps(job, indent=1), encoding="utf-8")
    result = subprocess.run([str(ruins.blender()), "--background", "--python", str(script), "--", str(job_path)],
                            capture_output=True, text=True, encoding="utf-8", errors="replace")
    if done not in result.stdout:
        raise SystemExit(f"{name}: Blender failed\n{result.stdout[-4000:]}\n{result.stderr[-3000:]}")
    return result.stdout


def materials(folder):
    """{part: (material path for the prefab, what the Blender render needs to show it)}."""
    kit = json.loads((KITS / folder / "kit.json").read_text(encoding="utf-8"))
    out = {"Wall": (kit["material"], {"vertex": True, "roughness": 0.85}),
           "Glass": (kit.get("glassMaterial", ""), {"baseColor": [0.1, 0.13, 0.15], "roughness": 0.08, "alpha": 0.55}),
           "Trim": (kit.get("trimMaterial", ""), {"baseColor": [0.16, 0.16, 0.17], "roughness": 0.5})}
    for part in RUIN_PARTS:
        if part == "Glass":
            continue
        path = ruins.MATERIALS_DIR / f"ruin_{part.lower()}.material"
        out[part] = (wa.engine_path(path), {"vertex": True, "roughness": 0.9})
    return out


def install_model(name, looks, report):
    """One model's meshes into Wrecks/Meshes and its prefab (a child per part, a mesh collider):
    the wreck, or one of its piles. Returns (megabytes, what the Blender render needs)."""
    parts, render_parts = [], []
    for part, counts in report["parts"].items():
        levels, digests = [], []
        for level, count in enumerate(counts):
            if not count:
                levels.append("")
                digests.append("")
                continue
            mesh = MESHES / f"{name}_{part}_LOD{level}.mesh"
            digest = hashlib.sha1((LOCAL / "meshes" / mesh.name).read_bytes()).hexdigest()
            if digest in digests:           # the same mesh as a nearer level: that file again
                levels.append(levels[digests.index(digest)])
            else:
                shutil.copyfile(LOCAL / "meshes" / mesh.name, mesh)
                levels.append(wa.asset_path(mesh))
            digests.append(digest)
        if not levels[0] or not looks[part][0]:
            continue
        parts.append(dict(name=part, mesh=levels[0], lods=levels[1:], lod1=LOD_DISTANCES[0], lod2=LOD_DISTANCES[1],
                          material=looks[part][0]))
        render_parts.append({"mesh": (MESHES / f"{name}_{part}_LOD0.mesh").as_posix(), "material": looks[part][1]})
    collision = MESHES / f"{name}_Collision.mesh"
    shutil.copyfile(LOCAL / "meshes" / collision.name, collision)
    wa.write_prefab(PREFABS / f"{name}.prefab", name, parts,
                    ruins.collider("mesh", report["low"], report["high"], wa.asset_path(collision)))
    return render_parts


def install(name, recipe, report):
    looks = materials(recipe["kit"])
    for stale in MESHES.glob(f"{name}_*.mesh"):
        stale.unlink()
    for stale in PREFABS.glob(f"{name}_Pile*.prefab"):
        stale.unlink()
    MESHES.mkdir(parents=True, exist_ok=True)
    render_parts = install_model(name, looks, report)
    rounded = lambda values: [round(v, 2) for v in values]
    piles = []
    for k, pile in enumerate(report.get("piles", [])):
        pile_name = f"{name}_Pile{k}"
        install_model(pile_name, looks, pile)
        piles.append({"prefab": wa.asset_path(PREFABS / f"{pile_name}.prefab"), "x": round(pile["x"], 2),
                      "z": round(pile["z"], 2), "yaw": pile["yaw"], "min": rounded(pile["low"]),
                      "max": rounded(pile["high"]), "triangles": pile["triangles"]})
    size = sum(f.stat().st_size for f in MESHES.glob(f"{name}_*.mesh")) / 1e6
    print(f"{name}: {' / '.join(str(t) for t in report['triangles'])} triangles, collision {report['collision']}, "
          f"{len(piles)} piles ({' / '.join(str(sum(p['triangles'][i] for p in piles)) for i in range(3))}), "
          f"{size:.0f} MB of meshes; panels {report['panels'][0]} of {report['panels'][1]}, "
          f"{report['hanging']} hanging slabs")
    return {"prefab": wa.asset_path(PREFABS / f"{name}.prefab"), "kit": recipe["kit"],
            "support": recipe.get("support", "none"), "width": report["width"],
            "depth": report["depth"], "height": report["height"], "floors": report["floors"],
            "min": rounded(report["low"]), "max": rounded(report["high"]),
            "roof": report["roof"], "face": report["face"], "triangles": report["triangles"],
            "lodDistances": list(LOD_DISTANCES), "piles": piles, "_render": render_parts}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--only", default="")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--render", action="store_true")
    args = parser.parse_args()
    only = [n for n in args.only.split(",") if n]
    index_path = WRECKS_DIR / "wrecks.json"
    index = json.loads(index_path.read_text(encoding="utf-8")) if index_path.exists() else {}
    rendered = []
    for name, recipe in WRECKS.items():
        if only and name not in only:
            continue
        job = job_of(name, recipe)
        stamp = hashlib.sha1(json.dumps(job, sort_keys=True).encode()).hexdigest()
        stamp_path, report_path = LOCAL / f"{name}.stamp", LOCAL / f"{name}.json"
        newest = max(SCRIPT.stat().st_mtime, RUIN_SCRIPT.stat().st_mtime)
        fresh = (stamp_path.exists() and stamp_path.read_text() == stamp and report_path.exists()
                 and report_path.stat().st_mtime >= newest)
        if args.force or not fresh:
            print(f"Blender: wrecking {name}")
            run_blender(SCRIPT, job, name, "DONE wreck")
            stamp_path.write_text(stamp)
        report = json.loads(report_path.read_text(encoding="utf-8"))
        index[name] = install(name, recipe, report)
        rendered.append(name)
    for name in [n for n in index if n not in WRECKS]:
        del index[name]
    WRECKS_DIR.mkdir(parents=True, exist_ok=True)
    index_path.write_text(json.dumps({k: {a: b for a, b in v.items() if a != "_render"} for k, v in index.items()},
                                     indent=1) + "\n", encoding="utf-8")
    if args.render:
        items = [{"out": (LOCAL / "renders" / f"{name}.png").as_posix(), "parts": index[name]["_render"],
                  "views": [(-58, 0.28), (118, 0.32), (20, 0.12)], "sun": 35} for name in rendered]
        (LOCAL / "renders").mkdir(parents=True, exist_ok=True)
        run_blender(RUIN_SCRIPT, {"mode": "render", "items": items, "samples": 32, "resolution": (1100, 1300)},
                    "render", "RENDERED")
        print("renders:", ", ".join(item["out"] for item in items))


if __name__ == "__main__":
    main()
