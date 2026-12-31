"""Proves a shader refactor changed nothing (or shows exactly what it changed).

Compiles every built-in Object.hlsl entry point and every material shader under Engine/Core/Assets and
ProjectTemplate to SPIR-V (Vulkan) and DXIL (DX12), plus the preprocessed text without #line markers,
and records a hash of each. The engine shaders are read as the build merges them, with the asset features'
(Engine/Core/Assets/*/EngineShaders) on top. Run it before the change, then after with --against: identical hashes mean
identical compiled shaders. Needs the DXC that CMake downloads into build/_deps.

Usage:
  python tools/shader_hash_compare.py <before.json>
  ... make the change ...
  python tools/shader_hash_compare.py <after.json> --against <before.json>
Keep the JSON files outside the repository (e.g. a scratch folder).
"""
import argparse
import concurrent.futures
import hashlib
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading

ROOT = pathlib.Path(__file__).resolve().parent.parent
DXC = ROOT / "build/_deps/dxc_spirv-src/bin/x64/dxc.exe"
SHADERS = ROOT / "Engine/Core/Shaders"
ASSETS = ROOT / "Engine/Core/Assets"
OBJECT = SHADERS / "Object/Object.hlsl"
OBJECT_ENTRIES = {
    "VS": ["VSMain", "VSTerrainMain", "VSSurfaceMain", "VSTerrainVirtualTexture",
           "VSTerrainVirtualTextureSurface"],
    "PS": ["PSMain", "PSShadowMain", "PSDepthEqualMain", "PSParallaxDepthMain", "PSFoliageIdMain",
           "PSFoliageMain", "PSTerrainVirtualTexture"],
}
MATERIAL_ENTRIES = [("VS", "VSMain"), ("PS", "PSMain"), ("VS", "VSTerrainMain"), ("VS", "VSSurfaceMain")]


def jobs():
    for stage, entries in OBJECT_ENTRIES.items():
        for entry in entries:
            yield OBJECT, stage, entry
    for base in (ASSETS, ROOT / "ProjectTemplate"):
        for source in sorted(base.rglob("*.hlsl")):
            if "EngineShaders" in source.parts:
                continue
            for stage, entry in MATERIAL_ENTRIES:
                yield source, stage, entry


def merge_shaders(merged):
    shutil.copytree(SHADERS, merged)
    for feature in sorted(ASSETS.glob("*/EngineShaders")):
        shutil.copytree(feature, merged, dirs_exist_ok=True)


def compile_hash(source, stage, entry, mode, scratch):
    merged = scratch / "MergedShaders"
    if source.is_relative_to(SHADERS):
        source = merged / source.relative_to(SHADERS)
    out = scratch / f"out{threading.get_ident()}.bin"
    out.unlink(missing_ok=True)
    profile = ("vs" if stage == "VS" else "ps") + "_6_0"
    if mode == "spirv":
        args = [DXC, "-T", profile, "-E", entry, "-spirv", "-fspv-target-env=vulkan1.1",
                "-fvk-use-dx-layout", "-D", "VULKAN=1", "-Fo", out, source]
    elif mode == "dxil":
        args = [DXC, "-T", profile, "-E", entry, "-Qstrip_reflect", "-Qstrip_debug", "-Fo", out, source]
    else:
        args = [DXC, "-P", "-Fi", out, "-D", "VULKAN=1", source]
    args[1:1] = ["-I", merged, "-I", ASSETS]  # as the build
    result = subprocess.run([str(a) for a in args], capture_output=True, text=True)
    if result.returncode != 0 or not out.exists():
        return "FAIL"
    data = out.read_bytes()
    if mode == "pp":
        data = b"\n".join(line for line in data.splitlines()
                          if line.strip() and not line.startswith(b"#line"))
    return hashlib.sha256(data).hexdigest()[:16]


def snapshot():
    work = {}
    seen_pp = set()
    with tempfile.TemporaryDirectory() as folder:
        scratch = pathlib.Path(folder)
        merge_shaders(scratch / "MergedShaders")
        for source, stage, entry in jobs():
            rel = source.relative_to(ROOT).as_posix()
            for mode in ("spirv", "dxil"):
                work[f"{rel}|{entry}|{mode}"] = (source, stage, entry, mode, scratch)
            if rel not in seen_pp:
                seen_pp.add(rel)
                work[f"{rel}|preprocessed"] = (source, stage, entry, "pp", scratch)
        with concurrent.futures.ThreadPoolExecutor(12) as pool:
            return dict(zip(work, pool.map(lambda args: compile_hash(*args), work.values())))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", help="JSON file to write the hashes to")
    parser.add_argument("--against", help="earlier JSON to compare with")
    args = parser.parse_args()
    if not DXC.is_file():
        sys.exit(f"DXC not found at {DXC}; configure the debug preset first (cmake --preset debug)")

    results = snapshot()
    pathlib.Path(args.output).write_text(json.dumps(results, indent=1), encoding="utf-8")
    failed = sum(v == "FAIL" for v in results.values())
    print(f"{len(results)} results, {len(results) - failed} compiled, {failed} failed -> {args.output}")
    if not args.against:
        return

    before = json.loads(pathlib.Path(args.against).read_text(encoding="utf-8"))
    changed = sorted(k for k in results if k in before and before[k] != results[k])
    added = sorted(k for k in results if k not in before)
    removed = sorted(k for k in before if k not in results)
    for label, keys in (("changed", changed), ("new", added), ("gone", removed)):
        for key in keys:
            print(f"  {label}: {key}")
    if changed or added or removed:
        print(f"DIFFERENT: {len(changed)} changed, {len(added)} new, {len(removed)} gone")
        sys.exit(1)
    print("IDENTICAL: every compiled shader matches")


if __name__ == "__main__":
    main()
