"""Manage a project's engine overrides (<project>/Engine/, see cmake/ProjectOverlay.cmake).

A project replaces an engine file by putting its own copy at the same path under <project>/Engine/.
<project>/Engine/overrides.json records, per replaced file, the engine commit and the SHA-256 of the
engine file the copy was taken from; CMake configure warns when the engine file has changed since.

Run from the project root (or pass --project). Paths are relative to Engine/, e.g. Core/Scene/Scene.cpp.

  python ../EngineProject/tools/engine_override.py add Core/Scene/Scene.cpp     copy into the overlay, record it
  python ../EngineProject/tools/engine_override.py status                       ok / stale / unrecorded / orphaned
  python ../EngineProject/tools/engine_override.py diff Core/Scene/Scene.cpp    engine change since the copy
  python ../EngineProject/tools/engine_override.py merge Core/Scene/Scene.cpp   3-way merge that change into the override
  python ../EngineProject/tools/engine_override.py refresh [paths]              record the current engine file as merged

Files the overlay adds (no engine file at that path) are not tracked here.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

ENGINE_REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
ENGINE_ROOT = os.path.join(ENGINE_REPO, "Engine")


def sha256(path):
    with open(path, "rb") as file:
        return hashlib.sha256(file.read()).hexdigest()


def git(*args, check=True):
    result = subprocess.run(["git", "-C", ENGINE_REPO, *args], capture_output=True, check=False)
    if check and result.returncode != 0:
        sys.exit(f"git {' '.join(args)} failed: {result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def engine_commit():
    return git("rev-parse", "HEAD").decode().strip()


class Manifest:
    def __init__(self, overlay):
        self.path = os.path.join(overlay, "overrides.json")
        self.data = {"engineCommit": "", "files": {}}
        if os.path.isfile(self.path):
            with open(self.path, encoding="utf-8") as file:
                self.data = json.load(file)
            self.data.setdefault("files", {})

    def record(self, rel):
        commit = engine_commit()
        self.data["files"][rel] = {"sha256": sha256(os.path.join(ENGINE_ROOT, rel)), "engineCommit": commit}
        self.data["engineCommit"] = commit

    def save(self):
        self.data["files"] = dict(sorted(self.data["files"].items()))
        with open(self.path, "w", encoding="utf-8", newline="\n") as file:
            json.dump(self.data, file, indent=2)
            file.write("\n")


def overlay_files(overlay):
    for directory, _, names in os.walk(overlay):
        for name in names:
            path = os.path.join(directory, name)
            rel = os.path.relpath(path, overlay).replace("\\", "/")
            if rel != "overrides.json":
                yield rel


def normalize(rel):
    rel = rel.replace("\\", "/")
    return rel[len("Engine/"):] if rel.startswith("Engine/") else rel


def command_add(overlay, manifest, paths):
    for rel in map(normalize, paths):
        source = os.path.join(ENGINE_ROOT, rel)
        target = os.path.join(overlay, rel)
        if not os.path.isfile(source):
            sys.exit(f"no engine file Engine/{rel}")
        if os.path.exists(target):
            sys.exit(f"{target} exists already; use refresh to record it")
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copyfile(source, target)
        manifest.record(rel)
        print(f"overriding Engine/{rel}")
    manifest.save()


def states(overlay, manifest):
    files = manifest.data["files"]
    for rel in sorted(overlay_files(overlay)):
        engine_file = os.path.join(ENGINE_ROOT, rel)
        if not os.path.isfile(engine_file):
            if rel in files:
                yield rel, "orphaned"  # the engine removed or moved the file
            continue
        if rel not in files:
            yield rel, "unrecorded"
        elif files[rel]["sha256"] != sha256(engine_file):
            yield rel, "stale"
        else:
            yield rel, "ok"


def command_status(overlay, manifest, _):
    bad = 0
    for rel, state in states(overlay, manifest):
        bad += state != "ok"
        print(f"{state:10} {rel}")
    return 1 if bad else 0


def recorded_commit(manifest, rel):
    entry = manifest.data["files"].get(rel)
    if not entry or not entry.get("engineCommit"):
        sys.exit(f"Engine/{rel} has no recorded engine commit")
    return entry["engineCommit"]


def command_diff(overlay, manifest, paths):
    for rel in map(normalize, paths):
        sys.stdout.buffer.write(git("diff", recorded_commit(manifest, rel), "--", f"Engine/{rel}"))


def command_merge(overlay, manifest, paths):
    conflicts = 0
    for rel in map(normalize, paths):
        target = os.path.join(overlay, rel)
        with open(target, "rb") as file:
            project = file.read()
        with open(os.path.join(ENGINE_ROOT, rel), "rb") as file:
            current = file.read()
        base = git("show", f"{recorded_commit(manifest, rel)}:Engine/{rel}")
        # git stores LF, a Windows checkout has CRLF: merge all three as LF, or every line conflicts.
        with tempfile.TemporaryDirectory() as folder:
            names = [os.path.join(folder, name) for name in ("project", "base", "engine")]
            for name, content in zip(names, (project, base, current)):
                with open(name, "wb") as file:
                    file.write(content.replace(b"\r\n", b"\n"))
            result = subprocess.run(["git", "merge-file", "-L", "project", "-L", "engine (old)", "-L",
                                     "engine (new)", *names], check=False)
            with open(names[0], "rb") as file:
                merged = file.read()
        with open(target, "wb") as file:
            file.write(merged.replace(b"\n", b"\r\n") if b"\r\n" in project else merged)
        if result.returncode == 0:
            manifest.record(rel)
            print(f"merged     {rel}")
        else:
            conflicts += 1
            print(f"conflicts  {rel}: resolve the markers, then run refresh {rel}")
    manifest.save()
    return 1 if conflicts else 0


def command_refresh(overlay, manifest, paths):
    targets = list(map(normalize, paths)) or [rel for rel, state in states(overlay, manifest)
                                             if state in ("stale", "unrecorded")]
    for rel in targets:
        manifest.record(rel)
        print(f"recorded   {rel}")
    for rel, state in list(states(overlay, manifest)):
        if state == "orphaned" and not paths:
            print(f"orphaned   {rel}: the engine no longer has this file; move or delete the override")
    manifest.save()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["add", "status", "diff", "merge", "refresh"])
    parser.add_argument("paths", nargs="*")
    parser.add_argument("--project", default=os.getcwd())
    arguments = parser.parse_args()
    overlay = os.path.join(os.path.abspath(arguments.project), "Engine")
    if os.path.abspath(overlay) == os.path.abspath(ENGINE_ROOT):
        sys.exit("run from a project root (or pass --project), not from the engine")
    os.makedirs(overlay, exist_ok=True)
    manifest = Manifest(overlay)
    handler = {"add": command_add, "status": command_status, "diff": command_diff,
               "merge": command_merge, "refresh": command_refresh}[arguments.command]
    if arguments.command in ("add", "diff", "merge") and not arguments.paths:
        sys.exit(f"{arguments.command} needs at least one path")
    return handler(overlay, manifest, arguments.paths) or 0


if __name__ == "__main__":
    sys.exit(main())
