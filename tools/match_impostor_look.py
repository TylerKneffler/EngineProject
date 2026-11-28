"""Match each tree impostor's brightness and coverage to its mesh at the switch.

usage: python tools/match_impostor_look.py [--only Name] [--dry-run] [--passes 2]

Uses the LOD test scene's species line-up (tools/build_lod_test_scene.py,
one tree of every woodland prefab 35 m left of the route). For each species
the camera stands on the route line 2 m above the ground, just inside the
impostor switch (0.92 x, the LOD1 mesh shows) and just outside it (1.08 x,
the impostor shows), looking at the tree's middle; the crown against the sky
(upper part of a box the tree's height wide) gives mean luminance and
covered share for each. The impostor material's baseColor is scaled by the
mesh/impostor luminance ratio and its alphaCutoff nudged toward the mesh's
coverage, in place (Models/Woodland/*/Materials/*_Impostor.material); a
second pass measures again. Switch distances come from the scene's layer
settings scaled by lodReferenceHeight with the heights the engine logs
(ENGINE_LOD_HEIGHT_LOG). Writes .local/impostor_match/report.txt.
"""
import argparse
import json
import math
import os
import re
import subprocess
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
EXE = ROOT / "build/RelWithDebInfo/GameBackendCapture.exe"
SCENE = "Engine/Core/Assets/Scenes/terrain/lod_test.scene"
LAYOUT = ROOT / ".local/lodtest/layout.json"
OUT = ROOT / ".local/impostor_match"
MATERIALS = ROOT / "Engine/Core/Assets/Models/Woodland"
W, H, FOV = 1920, 1080, 67.0

p = argparse.ArgumentParser()
p.add_argument("--only")
p.add_argument("--dry-run", action="store_true")
p.add_argument("--passes", type=int, default=2)
a = p.parse_args()
OUT.mkdir(parents=True, exist_ok=True)

layout = json.loads(LAYOUT.read_text())
route_x = layout["LodLane"][0][0]
species = [q for q in layout["placements"] if q["lane"] == "species"]
if a.only:
    species = [q for q in species if a.only in q["asset"]]
text = (ROOT / SCENE).read_text(encoding="utf-8")


def layer_settings(name):
    m = re.search(rf'<item name="{name}">\s*<settings ([^>]*)>', text)
    attrs = dict(re.findall(r'(\w+)="([^"]*)"', m.group(1)))
    return float(attrs["lod2Distance"]), float(attrs.get("lodReferenceHeight", 0))


def capture(tag, eye, target, env=None):
    run = OUT / "runs" / tag
    args = [str(EXE), "--backend", "dx12", "--scene", SCENE, "--width", str(W), "--height", str(H),
            "--warmup", "150", "--frames", "20", "--require-terrain", "--wait-for-residency", "120",
            "--camera-position", ",".join(f"{v:g}" for v in eye), "--camera-target", ",".join(f"{v:g}" for v in target),
            "--out", str(run)]
    e = dict(os.environ, ENGINE_LAUNCH_BACKGROUND="1", **(env or {}))
    with open(OUT / f"{tag}.log", "w") as log:
        subprocess.run(args, env=e, stdout=log, stderr=subprocess.STDOUT, cwd=ROOT)
    return next(run.rglob("capture.ppm"), None)


# Heights: one capture with the height log (every species' prototype builds).
heights_file = OUT / "heights.json"
if not heights_file.exists():
    first = species[0]
    capture("heights", (route_x, first["position"][1] + 30, first["position"][2] - 200),
            (first["position"][0], first["position"][1], first["position"][2]), {"ENGINE_LOD_HEIGHT_LOG": "1"})
    heights = {}
    for m in re.finditer(r"\[LodHeight\] (\S+) ([\d.]+) m", (OUT / "heights.log").read_text(errors="ignore")):
        heights[Path(m.group(1)).stem] = float(m.group(2))
    heights_file.write_text(json.dumps(heights, indent=1))
heights = json.loads(heights_file.read_text())


def measure(shot, dist, height):
    """Mean crown luminance and covered share against the sky, upper 60 % of a box the tree's height wide."""
    im = np.asarray(Image.open(shot).convert("RGB"), dtype=np.float32) / 255
    f = 1 / math.tan(math.radians(FOV) / 2) * H / 2
    half_w = int(height * 0.6 / dist * f)
    top = int(H / 2 - (height * 0.55) / dist * f)
    bottom = int(H / 2 + (height * 0.05) / dist * f)   # the upper 60 % of the tree (looking at mid height)
    crop = im[max(top, 0):bottom, W // 2 - half_w: W // 2 + half_w]
    lum = crop @ np.array([.2126, .7152, .0722])
    sky = np.median(im[max(top - 40, 0):max(top - 4, 1), W // 2 - half_w: W // 2 + half_w] @ np.array([.2126, .7152, .0722]))
    covered = lum < sky - 0.12
    return float(lum[covered].mean()) if covered.any() else 0.0, float(covered.mean()), float(sky)


def material_path(stem):
    hits = list(MATERIALS.glob(f"*/Materials/{stem}_Impostor.material"))
    return hits[0] if hits else None


report = []
for q in species:
    stem = Path(q["asset"]).stem
    mat = material_path(stem)
    if not mat:
        report.append(f"{stem}: no impostor material")
        continue
    lod2, ref = layer_settings(q["layer"])
    height = heights.get(stem, 12.0)
    scale = min(1.0, max(0.2, height / ref)) if ref > 0 else 1.0
    switch = lod2 * scale
    x, y, z = q["position"]
    lateral = abs(x - route_x)
    middle = (x, y + height / 2, z)
    for pass_index in range(a.passes):
        results = {}
        for name, k in (("mesh", 0.92), ("impostor", 1.08)):
            d = switch * k
            along = math.sqrt(max(d * d - lateral * lateral, 1.0))
            eye = (route_x, y + 2.0, z - along)
            shot = capture(f"{stem}_{name}_{pass_index}", eye, middle)
            if not shot:
                break
            dist = math.dist(eye, middle)
            results[name] = measure(shot, dist, height)
        if len(results) < 2:
            report.append(f"{stem}: capture failed")
            break
        (lm, cm, _), (li, ci, _) = results["mesh"], results["impostor"]
        data = json.loads(mat.read_text())
        base = data.get("baseColor", [1, 1, 1])
        ratio = (lm / li) if li > 0.02 else 1.0
        ratio = min(1.35, max(0.6, ratio))
        new_base = [min(1.5, max(0.3, c * ratio)) for c in base]
        cutoff = float(data.get("alphaCutoff", 0.5))
        new_cutoff = cutoff
        if cm > 0.01 and ci > 0.01:
            new_cutoff = min(0.85, max(0.2, cutoff + 0.25 * (ci / cm - 1.0)))
        line = (f"{stem}: pass {pass_index} switch {switch:.0f} m, luma mesh {lm:.3f} impostor {li:.3f} (x{ratio:.2f}), "
                f"coverage mesh {cm:.3f} impostor {ci:.3f}; baseColor {base[0]:.2f} -> {new_base[0]:.2f}, "
                f"cutoff {cutoff:.2f} -> {new_cutoff:.2f}")
        print(line, flush=True)
        report.append(line)
        if a.dry_run:
            break
        data["baseColor"] = new_base
        data["alphaCutoff"] = round(new_cutoff, 3)
        mat.write_text(json.dumps(data, indent=2) + "\n")
(OUT / "report.txt").write_text("\n".join(report))
print(f"report: {OUT / 'report.txt'}")
