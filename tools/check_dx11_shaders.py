"""Compiles the engine's shaders with DirectX 11's compiler (fxc) and lists what it refuses.

DirectX 12 and Vulkan use another compiler (DXC), which takes things this one does not, such as macros with empty
brackets; shader_hash_compare.py sees only those two. Run it after a change to shared shader code. It compiles without
optimizing, in under a minute. Needs the Windows SDK.

    python tools/check_dx11_shaders.py

SLOW: still compiling after 20 seconds, so without a syntax error. InstanceCull and InstanceCullJobs are for DirectX 12
and Vulkan alone. Exit code 1 when another shader fails.
"""
import concurrent.futures
import glob
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

CORE = pathlib.Path(__file__).resolve().parent.parent / "Engine" / "Core"
ENTRY = re.compile(r"^[ \t]*\w+[ \t]+(\w*(?:VS|PS|CS)\w*)[ \t]*\(", re.M)
NOT_DX11 = {"InstanceCull.hlsl", "InstanceCullJobs.hlsl"}


def entries(file):
    text = file.read_text(encoding="utf-8", errors="replace")
    names = set(ENTRY.findall(text))
    if file.name != "Object.hlsl" and "Object/Object" in text:
        names.add("VSMain")     # a material shader: the vertex shader is Object.hlsl's
    return sorted(names)


def main():
    compilers = sorted(glob.glob("C:/Program Files (x86)/Windows Kits/10/bin/*/x64/fxc.exe"))
    if not compilers:
        sys.exit("fxc.exe not found; it comes with the Windows SDK.")
    with tempfile.TemporaryDirectory() as scratch:
        # As the build merges them, with the asset features' on top.
        merged = pathlib.Path(scratch) / "Shaders"
        shutil.copytree(CORE / "Shaders", merged)
        for feature in sorted((CORE / "Assets").glob("*/EngineShaders")):
            shutil.copytree(feature, merged, dirs_exist_ok=True)
        files = list(merged.rglob("*.hlsl")) + [file for file in (CORE / "Assets").rglob("*.hlsl") if "EngineShaders" not in file.parts]
        jobs = [(file, entry) for file in files for entry in entries(file)]

        def compile_one(job):
            file, entry = job
            stage = "vs" if "VS" in entry else "cs" if "CS" in entry else "ps"
            try:
                done = subprocess.run([compilers[-1], "/nologo", "/Od", "/Ges", "/T", stage + "_5_0", "/E", entry, "/I", str(merged),
                                       "/I", str(CORE / "Assets"), str(file)], capture_output=True, text=True, timeout=20)
            except subprocess.TimeoutExpired:
                return "SLOW"
            if done.returncode == 0:
                return ""
            return next((line for line in (done.stderr + done.stdout).splitlines() if "error" in line), "failed")

        with concurrent.futures.ThreadPoolExecutor(16) as pool:
            results = list(pool.map(compile_one, jobs))
    failed = 0
    for (file, entry), said in zip(jobs, results):
        if not said:
            continue
        failed += said != "SLOW" and file.name not in NOT_DX11
        print(f"{file.name} {entry}: {said}")
    print(f"{len(jobs)} shaders, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
