"""Refits the travel lanes of the city's exported roads (tools/city_streets.py fit_lanes:
travel lanes at most MAX_LANE wide, the rest parking, then more lanes) in scene files,
without the city caches a re-export needs (.md/todo.md "Road system").

  python tools/city_lane_widths.py [--dry-run] <file.scene> ...

Rewrites only `Road.lanes` specs of the exported form ("W.. P.. T.. T.. P.. W..": sidewalks,
parking and travel lanes) whose travel lanes are wider than MAX_LANE; every other byte of
the file stays as it is (line endings included). The roadbed's width, so curbs, carve and
sidewalks, does not change: only how it is divided (lane lines).
"""

import re
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import city_streets   # noqa: E402

TOKEN = re.compile(r"^([WPT])([0-9.]+)(&gt;|&lt;)?$")


def refit(spec):
    """The spec refitted, or None when it is not of the exported form or already fits."""
    tokens = spec.split()
    parsed = []
    for token in tokens:
        m = TOKEN.match(token)
        if not m:
            return None
        arrow = {"&gt;": ">", "&lt;": "<"}.get(m.group(3) or "", "")
        parsed.append((m.group(1), float(m.group(2)), arrow, token))
    kinds = "".join(kind for kind, _, _, _ in parsed)
    m = re.fullmatch(r"(W?)(P?)(T+)(P?)(W?)", kinds)
    if not m:
        return None
    travel = [p for p in parsed if p[0] == "T"]
    if max(width for _, width, _, _ in travel) <= city_streets.MAX_LANE + 0.05:
        return None
    roadbed = sum(width for kind, width, _, _ in parsed if kind in "PT")
    inner = city_streets.fit_lanes(round(roadbed, 2), bool(m.group(2)), bool(m.group(4)),
                                   [arrow for _, _, arrow, _ in travel])
    inner = inner.replace(">", "&gt;").replace("<", "&lt;")
    walks = [token for kind, _, _, token in parsed if kind == "W"]
    left = [walks[0]] if m.group(1) else []
    right = [walks[-1]] if m.group(5) else []
    new = " ".join(left + [inner] + right)
    same = lambda text: [(t[0], round(float(re.sub(r"[^0-9.]", "", t[1:])), 2), t[-4:]) for t in text.split()]  # noqa: E731
    return None if same(new) == same(spec) else new


def main():
    dry = "--dry-run" in sys.argv
    for path in [Path(a) for a in sys.argv[1:] if not a.startswith("--")]:
        data = path.read_bytes()
        counts = Counter()

        def replace(match):
            spec = match.group(1).decode("utf-8")
            new = refit(spec)
            if new is None:
                counts["kept"] += 1
                return match.group(0)
            counts["refitted"] += 1
            return b'Road.lanes="' + new.encode("utf-8") + b'"'

        out = re.sub(rb'Road\.lanes="([^"]*)"', replace, data)
        print(f"{path}: {counts['refitted']} roads refitted, {counts['kept']} kept")
        if not dry and out != data:
            path.write_bytes(out)


if __name__ == "__main__":
    main()
