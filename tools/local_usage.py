"""Report how much disk .local (scratch output) uses and what is prunable.

    python tools/local_usage.py            # size per top-level folder, budget check
    python tools/local_usage.py --prunable # also list run output that the scratch rules say to delete

Exit code 1 when .local is over the budget (AGENTS.md "Scratch output"), so a task can check it at the end.
Read-only: it never deletes anything.
"""
import argparse
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LOCAL = ROOT / ".local"
BUDGET_GB = 20.0
# Run output the rules say not to keep once looked at / summarised.
PRUNABLE_EXT = {".ppm", ".etl", ".diagsession", ".pkl"}
PRUNABLE_NAMES = {"dump.csv"}
# Kept data (see AGENTS.md); never reported as prunable.
KEEP = {"tests", "reference-images", "worktree-leftovers", "tree-lod-oak-validation", "cache", "polyhaven"}


def walk_sizes(path):
    total, prunable = 0, []
    for root, _, files in os.walk(path, onerror=lambda e: None):
        for name in files:
            p = os.path.join(root, name)
            try:
                size = os.path.getsize(p)
            except OSError:
                continue
            total += size
            if Path(name).suffix.lower() in PRUNABLE_EXT or name in PRUNABLE_NAMES:
                prunable.append((size, p))
    return total, prunable


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--prunable", action="store_true", help="list prunable run output (largest first)")
    ap.add_argument("--top", type=int, default=15, help="folders / files to show")
    args = ap.parse_args()
    if not LOCAL.is_dir():
        print(".local does not exist")
        return 0

    rows, loose, prunable = [], 0, []
    for entry in LOCAL.iterdir():
        if entry.is_dir():
            size, pr = walk_sizes(entry)
            rows.append((size, entry.name))
            if entry.name not in KEEP:
                prunable += pr
        else:
            loose += entry.stat().st_size
    total = sum(s for s, _ in rows) + loose
    gb = 1024 ** 3
    print(f".local: {total / gb:.1f} GB (budget {BUDGET_GB:.0f} GB)")
    for size, name in sorted(rows, reverse=True)[: args.top]:
        print(f"  {size / gb:7.2f} GB  {name}{'  (kept)' if name in KEEP else ''}")
    if loose:
        print(f"  {loose / gb:7.2f} GB  loose files at .local/ (move into a topic folder or delete)")
    pr_total = sum(s for s, _ in prunable)
    print(f"prunable run output (.ppm, profiler dumps): {pr_total / gb:.1f} GB in {len(prunable)} files")
    if args.prunable:
        for size, p in sorted(prunable, reverse=True)[: args.top]:
            print(f"  {size / 2**20:9.1f} MB  {os.path.relpath(p, ROOT)}")
    if total > BUDGET_GB * gb:
        print("OVER BUDGET: delete your own finished run output (AGENTS.md, 'Scratch output').")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
