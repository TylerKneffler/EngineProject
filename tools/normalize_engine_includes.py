"""Rewrite engine #include paths to the root-relative form a project's Engine/ overlay needs.

A project overrides an engine header by placing a file at the same path under its own Engine/ folder;
the build puts that folder first on the include path. A quoted include is looked up next to the including
file before the include path, so a same-folder include ("Scene.h") or a "../" include would find the
engine's copy instead of the override. This tool rewrites such includes to the form rooted at Engine/
("Core/Scene/Scene.h"), which only the include path resolves.

Usage:
  python tools/normalize_engine_includes.py [--check] [--overlay <project>/Engine] <folder> ...
    <folder>   files to rewrite (default: the engine's Engine/ folder), e.g. a project's Engine/ folder
    --overlay  a project's Engine/ folder, searched before the engine when resolving includes
    --check    report the includes that would change and exit 1 if any, without writing

Includes that resolve to nothing under the engine or the overlay (third-party headers such as "box2d/box2d.h")
are left alone. Shaders are not touched: they build from a merged tree in which relative includes work.
"""
import argparse
import os
import re
import sys

ENGINE_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "Engine"))
SOURCE_SUFFIXES = (".cpp", ".h", ".hpp", ".inl", ".c")
EXTRA_INCLUDE_DIRS = ("Editor", "Editor/Core")
INCLUDE = re.compile(r'^(\s*#\s*include\s*")([^"]+)(".*)$')


def resolve(include, file_dir, roots):
    """The root-relative form of `include` written in a file in `file_dir`, or None to leave it."""
    normalized = include.replace("\\", "/")
    # "Engine/Core/X.h": rooted at the repository, one level above the engine root.
    if normalized.startswith("Engine/"):
        candidate = normalized[len("Engine/"):]
        if any(os.path.isfile(os.path.join(root, candidate)) for root in roots):
            return candidate
    # Next to the including file (the compiler's first choice), in either tree.
    for root in roots:
        try:
            relative_dir = os.path.relpath(file_dir, root)
        except ValueError:
            continue
        if relative_dir.startswith(".."):
            continue
        candidate = os.path.normpath(os.path.join(relative_dir, normalized)).replace("\\", "/")
        if candidate.startswith(".."):
            continue
        if any(os.path.isfile(os.path.join(other, candidate)) for other in roots):
            return candidate
    # Already rooted.
    if any(os.path.isfile(os.path.join(root, normalized)) for root in roots):
        return normalized
    # Resolved through a target's extra include directory (the Editor's Engine/Editor and
    # Engine/Editor/Core), in the order the Editor target lists them.
    for extra in EXTRA_INCLUDE_DIRS:
        candidate = f"{extra}/{normalized}"
        if any(os.path.isfile(os.path.join(root, candidate)) for root in roots):
            return candidate
    return None


def process(path, roots, check):
    with open(path, encoding="utf-8", errors="surrogateescape", newline="") as file:
        lines = file.readlines()
    changes = []
    for index, line in enumerate(lines):
        match = INCLUDE.match(line)
        if not match:
            continue
        include = match.group(2)
        if include == "pch.h":
            continue
        rooted = resolve(include, os.path.dirname(os.path.abspath(path)), roots)
        if rooted and rooted != include:
            lines[index] = f"{match.group(1)}{rooted}{match.group(3)}"
            if not lines[index].endswith("\n") and line.endswith("\n"):
                lines[index] += "\n"
            changes.append((index + 1, include, rooted))
    if changes and not check:
        with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as file:
            file.writelines(lines)
    return changes


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folders", nargs="*")
    parser.add_argument("--overlay")
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    roots = ([os.path.abspath(arguments.overlay)] if arguments.overlay else []) + [ENGINE_ROOT]
    folders = arguments.folders or [ENGINE_ROOT]
    total = 0
    for folder in folders:
        for directory, _, names in os.walk(folder):
            # Built-in asset scripts (Engine/Core/Assets) compile in the sandbox only; projects never
            # override them. Other folders named Assets (Editor/.../Templates/Assets) are engine code.
            relative = os.path.relpath(directory, folder).replace("\\", "/")
            if relative == "Core/Assets" or relative.startswith("Core/Assets/"):
                continue
            for name in names:
                if not name.endswith(SOURCE_SUFFIXES):
                    continue
                path = os.path.join(directory, name)
                for line, before, after in process(path, roots, arguments.check):
                    total += 1
                    if arguments.check:
                        print(f"{path}:{line}: \"{before}\" -> \"{after}\"")
    print(f"{total} include(s) {'to rewrite' if arguments.check else 'rewritten'}")
    return 1 if arguments.check and total else 0


if __name__ == "__main__":
    sys.exit(main())
