"""Rewrite engine-rooted asset paths in a project's content to portable Assets/ paths.

Content authored inside the engine repository stores paths such as
"Engine/Core/Assets/Models/x.prefab", or absolute ones from the authoring checkout
("C:/repos/EngineProject/Engine/Core/Assets/..."). In a project the runtime resolves
"Assets/..." against the project first and the engine's assets second, so engine-rooted
paths do not load once content moves into a project. This tool rewrites them, in text
files only, to "Assets/<rest>".

Usage:
    python tools/project_asset_paths.py <project root> [--dry-run] [--remap OLD=NEW ...]

--remap rewrites an Assets/ prefix after the rewrite, for content that moved inside
Assets (e.g. --remap Assets/mmd/=Assets/Models/mmd/). The report lists rewritten paths
whose target exists in neither the project nor the engine (ENGINE_ASSETS, default: this
checkout's Engine/Core/Assets) so stale references are visible.
"""
import argparse
import os
import re
import sys
from pathlib import Path

ENGINE_ASSETS = Path(__file__).resolve().parent.parent / "Engine" / "Core" / "Assets"
# An absolute checkout prefix, or the bare engine-rooted marker.
ABSOLUTE = re.compile(r'[A-Za-z]:[\\/][^"<>|\s=`]*?Engine[\\/]Core[\\/]Assets[\\/]')
RELATIVE = re.compile(r'(?<![\w/\\.])Engine[\\/]Core[\\/]Assets[\\/]')
COMBINED = re.compile(f"(?:{ABSOLUTE.pattern})|(?:{RELATIVE.pattern})")
# Where a path ends, for the report and remaps only: quotes, tags, backticks, line ends.
PATH_END = re.compile(r'[^"<>|\r\n`]*')


def is_text(data: bytes) -> bool:
    if b"\0" in data[:8192]:
        return False
    try:
        data.decode("utf-8")
        return True
    except UnicodeDecodeError:
        return False


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("project")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--remap", action="append", default=[], metavar="OLD=NEW")
    args = parser.parse_args()
    root = Path(args.project).resolve()
    assets = root / "Assets"
    if not assets.is_dir():
        print(f"no Assets folder in {root}", file=sys.stderr)
        return 2
    remaps = [tuple(item.split("=", 1)) for item in args.remap]

    files_changed = 0
    paths_changed = 0
    missing = set()
    for path in assets.rglob("*"):
        if not path.is_file():
            continue
        data = path.read_bytes()
        if b"Engine" not in data or not is_text(data):
            continue
        text = data.decode("utf-8")

        count = 0
        out = []
        pos = 0
        for match in COMBINED.finditer(text):
            # Only the prefix is replaced: text after it stays as it was, so a
            # second path on the same line (prose) is still found.
            rest = PATH_END.match(text, match.end()).group(0)
            replacement = "Assets/"
            skip = 0
            for old, new in remaps:
                if ("Assets/" + rest.replace("\\", "/")).startswith(old):
                    replacement, skip = new, len(old) - len("Assets/")
                    break
            path_text = (replacement + rest[skip:]).replace("\\", "/")
            target = path_text[len("Assets/"):].split("#", 1)[0] if path_text.startswith("Assets/") else ""
            if target and path.suffix not in (".md", ".txt") and not (assets / target).exists() and not (ENGINE_ASSETS / target).exists():
                missing.add(path_text)
            out.append(text[pos:match.start()])
            out.append(replacement)
            pos = match.end() + skip
            count += 1
        if not count:
            continue
        out.append(text[pos:])
        new_text = "".join(out)
        files_changed += 1
        paths_changed += count
        if not args.dry_run:
            with open(path, "w", encoding="utf-8", newline="") as handle:
                handle.write(new_text)

    verb = "would rewrite" if args.dry_run else "rewrote"
    print(f"{verb} {paths_changed} path(s) in {files_changed} file(s)")
    for item in sorted(missing):
        print(f"  target not found: {item}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
