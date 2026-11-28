"""Builds the LOD test scene: the landscape demo with its trees replaced by test
lanes (lodtest.objects, baked by .local/tests/LodTestBake.cpp) along one
straight 1.8 km strip, and two routes down it (LodLane at 2 m, LodLaneHigh at
30 m). Same terrain, layer settings, far blocks and handovers as the demo, so
each switch can be watched on single objects at known distances
(.local/routes/lodtest.py captures them).

Writes Engine/Core/Assets/Scenes/terrain/lod_test.scene from landscape_demo.scene.
Usage: LodTestBake (once), then python tools/build_lod_test_scene.py
"""
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import add_landscape_viewpoints as v  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "Engine/Core/Assets/Scenes/terrain/landscape_demo.scene"
OUTPUT = ROOT / "Engine/Core/Assets/Scenes/terrain/lod_test.scene"
LAYOUT = ROOT / ".local/lodtest/layout.json"


def main():
    layout = json.loads(LAYOUT.read_text())
    text = SOURCE.read_text(encoding="utf-8")
    for key, old, new in (("objectArchive", "world.objects", "lodtest.objects"),
                          ("cacheDirectory", ".local/cache/landscape_demo", ".local/cache/lod_test")):
        pattern = f'TerrainManager.{key}="'
        count = text.count(pattern + ("Assets/TerrainData/Landscape/" if key == "objectArchive" else "") + old)
        if count != 1:
            raise SystemExit(f"{key}: expected one {old}, found {count}")
        text = text.replace(f'{pattern}{"Assets/TerrainData/Landscape/" if key == "objectArchive" else ""}{old}"',
                            f'{pattern}{"Assets/TerrainData/Landscape/" if key == "objectArchive" else ""}{new}"')
    ET.register_namespace("components", v.NAMESPACE)
    anchor = re.search(r'(?m)^(\s*)<item name="ForestTrailWalk"', text)
    if not anchor:
        raise SystemExit("ForestTrailWalk not found (insertion point)")
    indent = anchor.group(1)
    for name in ("LodLane", "LodLaneHigh"):
        existing = re.search(rf'(?ms)^(\s*)<item name="{name}".*?^\1</item>\n', text)
        if existing:
            text = text.replace(existing.group(0), "")
        item = v.route_object(name, [tuple(p) for p in layout[name]])
        item.set("static", "true")
        ET.indent(item, "  ")
        xml = ET.tostring(item, encoding="unicode").replace(f' xmlns:components="{v.NAMESPACE}"', "")
        block = "\n".join(indent + line for line in xml.split("\n")) + "\n"
        anchor = re.search(r'(?m)^(\s*)<item name="ForestTrailWalk"', text)
        text = text[:anchor.start()] + block + text[anchor.start():]
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"{OUTPUT.relative_to(ROOT)}: {len(layout['placements'])} placements, routes LodLane, LodLaneHigh")


if __name__ == "__main__":
    main()
