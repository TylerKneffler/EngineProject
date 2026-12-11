"""Bake profile roads (Road.profileHeights) into plain authored stretches.

A profile road works out its decks, tunnels and tunnel roofs from the ground each time the scene
loads. Baking writes what it worked out into the road's Bridge properties (Road.decks, Road.tunnels,
Road.tunnelRoofs: "from-to" metres, "none" for a tunnel with no roofed part) and turns profileHeights
off, so the scene holds the stretches as ordinary data the inspector shows and edits.

1. Record the classifications: load the scene once with ENGINE_PROFILE_BAKE=<file.tsv> set, e.g.
     ENGINE_PROFILE_BAKE=C:/.../profiles.tsv build/RelWithDebInfo/GameBackendCapture.exe \
         --scene <scene> --backend vulkan --warmup 200 --frames 2 --wait-for-residency 120 --out <dir>
2. python tools/bake_profile_roads.py <scene> <file.tsv> [--names "A,B"] [--dry]

Only roads with profileHeights="true" whose name is in the file change (the file's last line for a
name wins: a road reclassified while loading). To reshape a baked road later, turn profileHeights
back on in the inspector (its stretches are then worked out again and these properties ignored).
"""
import argparse
import re
import sys
from pathlib import Path


def load(tsv):
    out = {}
    for line in Path(tsv).read_text(encoding="utf-8").splitlines():
        parts = line.split("\t")
        if len(parts) == 4:
            out[parts[0]] = parts[1:]
    return out


def set_attr(tag, name, value):
    pattern = rf'(\s){re.escape(name)}="[^"]*"'
    if re.search(pattern, tag):
        return re.sub(pattern, lambda m: f'{m.group(1)}{name}="{value}"', tag, count=1)
    return re.sub(r"\s*/?>$", lambda m: f' {name}="{value}"{m.group(0)}', tag, count=1)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("scene")
    parser.add_argument("tsv")
    parser.add_argument("--names", default="", help="comma-separated road names (default: every recorded one)")
    parser.add_argument("--dry", action="store_true")
    args = parser.parse_args()
    path = Path(args.scene)
    raw = path.read_bytes().decode("utf-8")
    recorded = load(args.tsv)
    wanted = {n.strip() for n in args.names.split(",") if n.strip()} or set(recorded)
    baked = 0

    def bake(match):
        nonlocal baked
        name, body = match.group(1), match.group(0)
        if name not in wanted or name not in recorded:
            return body
        road = re.search(r"<components:Road [^>]*/?>", body)
        if not road or 'Road.profileHeights="true"' not in road.group(0):
            return body
        decks, tunnels, roofs = recorded[name]
        tag = road.group(0)
        for attr, value in (("Road.decks", decks), ("Road.tunnels", tunnels), ("Road.tunnelRoofs", roofs),
                            ("Road.profileHeights", "false")):
            tag = set_attr(tag, attr, value)
        baked += 1
        print(f"{name}: decks [{decks}] tunnels [{tunnels}] roofs [{roofs}]")
        return body[:road.start()] + tag + body[road.end():]

    # One road item: its opening tag up to its components block (a road's points are child items).
    text = re.sub(r'<item name="([^"]+)"[^>]*>\s*<transform>(?:(?!<item name=).)*?</components>', bake, raw,
                  flags=re.S)
    print(f"{baked} road(s) baked")
    if baked and not args.dry:
        path.write_bytes(text.encode("utf-8"))


if __name__ == "__main__":
    sys.exit(main())
