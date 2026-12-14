"""The abandoned city: Scenes/Apocalypse/manhattan_apocalypse.scene, the kit city
(tools/city_kit_test.py on Scenes/City/manhattan_blockout.scene) under the setting (.md/todo.md "Later: the setting").

The kit city's scene, changed as text so everything else stays as it is:
  - the setting's atmosphere (apocalypse_test_scene.ENVIRONMENT: dust haze, heavier
    cloud, muted grading) and a lower, warmer sun;
  - road paint worn (Road.wear ROAD_WEAR on every road);
  - every road's RoadKit on the setting's kit (tools/apocalypse_road_kit.py) with its
    rows added after the street furniture's: parked cars, abandoned traffic in each
    travel lane and sidewalk rubbish on streets, wrecks on roads without sidewalks;
  - overgrowth along every road (tools/apocalypse_overgrowth.py): trees, bushes and weed
    patches as three object layers in its own object archive;
  - its own terrain data: Assets/Apocalypse/Terrain/Manhattan holds copies of the
    city's height and paint archives (copied when missing or older than the city's;
    --refresh copies again), its own object archive (the kit buildings laid out
    afresh on every build, then this scene's layers), cell data directory and cache,
    so paint, overgrowth and placements here never touch the intact city.
  - its own decayed building materials and prefabs (tools/apocalypse_buildings.py:
    Assets/Apocalypse/Kits), the archive and scene pointed at them.
  - street and roof furniture at the city's surveyed locations (tools/apocalypse_street_
    furniture.py: subway entrances, bus shelters, litter baskets, kiosks, benches, bike
    racks, newsstands, meters, sidewalk sheds, roof tanks and cooling towers);
  - its own ground materials (tools/apocalypse_ground.py: cracked asphalt, stained
    sidewalk paving, weathered curbs);
  - far meshes for its assembled buildings (BuildingFarMeshes on "Manhattan terrain", baked
    into FAR_MESHES by BuildingFarMeshBake: rerun it after this script, as the buildings are
    laid out afresh), and the "Buildings" stand-in boxes casting with only the level they draw;
  - ruined buildings (tools/apocalypse_ruin_rule.py, settings in Assets/Apocalypse/Ruins/
    ruin_rule.json): seeded district noise and a per-building hash pick kit buildings
    to stand damaged, lose their top floors or collapse, and lay ruin pieces on them in
    two object layers ("Ruins", "Ruin debris"); two viewpoints look at ruins;
  - its alleys (tools/apocalypse_alleys.py): gates and chain-link fences, some open, across
    their mouths, electrical wires strung between their walls, dumpsters and bags along them.
  - its harbor water cut to the shore (WaterBody): no water under land below the waterline;
  - the land across the rivers (tools/apocalypse_outskirts.py): forest in a belt along the
    shores, a few open grassy plains, the real main roads (mostly empty), into its own paint
    and object archive; the bridges to it are .md/bridges_plan.md.
It still shares the kit city's building records, meshes and textures (read only).

Re-running replaces the scene: changes made to it by hand in the editor are lost, so
make lasting changes here or in the kit city.

Usage: python tools/build_apocalypse_city.py [--refresh] [--no-ruins]
Captures: GameBackendCapture --scene Engine/Core/Assets/Scenes/Apocalypse/manhattan_apocalypse.scene --viewpoint "Times Square street"
"""

import re
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_alleys   # noqa: E402
import apocalypse_buildings   # noqa: E402
import apocalypse_ground   # noqa: E402
import apocalypse_outskirts  # noqa: E402
import apocalypse_overgrowth   # noqa: E402
import apocalypse_road_kit   # noqa: E402
import apocalypse_ruin_rule   # noqa: E402
import apocalypse_street_furniture   # noqa: E402
from apocalypse_test_scene import ENVIRONMENT   # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
CITY = ROOT / "Engine" / "Core" / "Assets" / "Scenes" / "City"
# The kit city this scene is made from is laid out afresh on every build (kit_city):
# Scenes/City/manhattan_kits.scene and its archive are only as new as the last run of
# tools/city_kit_test.py, and on 2026-12-03 they were older than the kits (tower pieces
# had become one bay wide: every fourth bay drew, the rest was sky).
SOURCE = ROOT / ".local" / "apocalypse" / "kit_city.scene"
SCENE = CITY.parent / "Apocalypse" / "manhattan_apocalypse.scene"
ROAD_WEAR = 0.6                 # share of the road paint worn away (the intact city: 0.1; 0.35 read broken)
SUN = {"Light.intensity": "2.6"}
SUN_COLOR = "1 0.9 0.76"
CACHE = ".local/cache/manhattan_apocalypse"
ASSETS = ROOT / "Engine" / "Core" / "Assets"
TERRAIN = ASSETS / "Apocalypse" / "Terrain" / "Manhattan"
CITY_TERRAIN = ASSETS / "City" / "Manhattan" / "Terrain"
# Baked far meshes (BuildingFarMeshBake <archive> --cache FAR_MESHES; missing cells bake in play).
FAR_MESHES = "Assets/Apocalypse/Terrain/Manhattan/FarBuildings"
STAND_IN_SHADOW_LOD = 0         # the "Buildings" stand-ins cast with the level they draw (they never switch; was every level)
# TerrainManager attribute -> (the kit city's archive, this scene's copy)
ARCHIVES = {"heightArchive": ("world.heights", "world.heights"), "paintArchive": ("world.paint", "world.paint")}


def kit_city():
    """Lays the kit buildings out with the kits as they are now (tools/city_kit_test.py,
    its outputs sent here): the setting's object archive and the scene text to work from.
    The kit city's own scene and archive are not touched."""
    import city_kit_test
    TERRAIN.mkdir(parents=True, exist_ok=True)
    SOURCE.parent.mkdir(parents=True, exist_ok=True)
    city_kit_test.ARCHIVE_OUT = TERRAIN / "world.objects"
    city_kit_test.SCENE_OUT = SOURCE
    arguments, sys.argv = sys.argv, sys.argv[:1]
    try:
        city_kit_test.main()
    finally:
        sys.argv = arguments


def copy_terrain(refresh):
    """This scene's archives: copies of the kit city's. A copy edited here (newer than
    its source) is kept unless refresh."""
    TERRAIN.mkdir(parents=True, exist_ok=True)
    for source, target in ARCHIVES.values():
        source, target = CITY_TERRAIN / source, TERRAIN / target
        if refresh or not target.exists() or target.stat().st_mtime < source.stat().st_mtime:
            shutil.copy2(source, target)
            print(f"copied {source.name} -> {target.relative_to(ROOT)}")


def set_attribute(text, element, name, value):
    """Sets name="value" in the first <element ...> tag of text."""
    tag = re.search(rf"<{re.escape(element)}\b[^>]*>", text)
    assert tag, element
    changed, count = re.subn(rf'\b{re.escape(name)}="[^"]*"', f'{name}="{value}"', tag.group(0), count=1)
    assert count == 1, (element, name)
    return text[:tag.start()] + changed + text[tag.end():]


def set_text(text, element, value):
    changed, count = re.subn(rf"(<{re.escape(element)}\b[^>]*>)[^<]*(</{re.escape(element)}>)",
                             rf"\g<1>{value}\g<2>", text, count=1)
    assert count == 1, element
    return changed


ROAD_WITH_KIT = re.compile(
    r'(<components:Road [^>]*?Road\.lanes="([^"]*)"[^>]*>(?:(?!</components>).)*?'
    r'<components:RoadKit RoadKit\.kit=")[^"]*("([^>]*)>(?:(?!</components:RoadKit>).)*?<RoadKit\.rows>.*?)'
    r'(\n\s*)</RoadKit\.rows>', re.S)


# m: buildings nearer draw their parts, farther their baked far mesh (the component's default
# is 150). At 100 the Midtown walk went from 14.2 / 25.1 to 12.3 / 20.7 ms median / p95
# (DX12, RTX 4090, 2026-12-08) and a street view changed only in the towers' window detail
# 100-150 m away.
FAR_NEAR_DISTANCE = 100.0
# Building impostors (.md/building_impostor_plan.md, R4): the facade shells drawn past 1.5 km and
# out to 6 km in place of the stand-in boxes (BuildingFarMeshes defaults for the distances).
# Baked ahead by BuildingFarMeshBake ... --shell into FAR_MESHES (their own files).
FAR_SHELLS = True


def far_buildings(body):
    """BuildingFarMeshes on the terrain object (its baked meshes in FAR_MESHES), and the
    "Buildings" stand-in layer's shadows from one level."""
    terrain = body.index('<item name="Manhattan terrain"')
    components = body.index("<components>", terrain) + len("<components>")
    indent = re.match(r"\n(\s*)", body[components:]).group(1)
    element = (f'<components:BuildingFarMeshes BuildingFarMeshes.enabled="true" '
               f'BuildingFarMeshes.nearDistance="{FAR_NEAR_DISTANCE:g}" '
               f'BuildingFarMeshes.cacheDirectory="{FAR_MESHES}" '
               f'BuildingFarMeshes.shellLevel="{"true" if FAR_SHELLS else "false"}"/>')
    body = body[:components] + "\n" + indent + element + body[components:]
    layer = body.index('<item name="Buildings">', terrain)
    end = body.index("</item>", layer)
    block, count = re.subn(r'shadowLod="[^"]*"', f'shadowLod="{STAND_IN_SHADOW_LOD}"', body[layer:end], count=1)
    assert count == 1
    return body[:layer] + block + body[end:]


WATER = {"shoreOverlap": "0.5", "sampleStride": "2", "chunkCells": "8", "outerReach": "20000", "cellExtent": "0"}


def shore_water(body):
    """The harbor water cut to the shore (WaterBody, .md/bridges_plan.md "Water cut to the
    shore") in place of the 40 km plane mesh, so nothing below the waterline under land (a
    tunnel approach, a basement) has the water running through it. Its Material stays."""
    start = body.index('<item name="Harbor water"')
    end = body.index("</item>", start)
    item = body[start:end]
    mesh = re.search(r"\n\s*<components:Mesh [^>]*/>", item)
    if mesh is None:
        return body   # done already
    indent = re.match(r"\n(\s*)", mesh.group(0)).group(1)
    attributes = " ".join(f'WaterBody.{key}="{value}"' for key, value in ({"terrainObjectName": ""} | WATER).items())
    item = item[:mesh.start()] + "\n" + indent + f"<components:WaterBody {attributes}/>" + item[mesh.end():]
    item = re.sub(r"(<Transform.scale[^>]*>)[^<]*", r"\g<1>1 1 1", item, count=1)
    return body[:start] + item + body[end:]


def road_kits(body):
    """Each road's RoadKit on the setting's kit, the setting's rows after its own."""
    def dress(match):
        head, lanes, middle, attributes, indent = match.groups()
        streets = "RoadKit.junctions=" in attributes      # city_road_kits.py: highways have no junction rules
        # The road's object name seeds its density class (some roads bare, some packed).
        before = match.string[max(match.start() - 20000, 0):match.start()]
        names = re.findall(r'<item name="([^"]*)"', before)
        seed = names[-1] if names else head
        added = "".join(f"{indent}  <item " + " ".join(f'{key}="{value}"' for key, value in row.items()) + " />"
                        for row in apocalypse_road_kit.rows(lanes, streets, seed))
        fill = "".join(f' RoadKit.{key}="{value}"'
                       for key, value in apocalypse_road_kit.junction_fill(streets, seed).items())
        # middle starts with the kit attribute's closing quote: the fill's attributes follow it.
        return f"{head}{apocalypse_road_kit.KIT_ASSET}\"{fill}{middle[1:]}{added}{indent}</RoadKit.rows>"
    return ROAD_WITH_KIT.subn(dress, body)


def main():
    ruins = "--no-ruins" not in sys.argv
    if ruins:
        apocalypse_ruin_rule.install()      # city_kit_test's hooks: ruined buildings lower or left out
    try:
        kit_city()
    finally:
        apocalypse_ruin_rule.uninstall()
    if ruins:
        apocalypse_ruin_rule.save_states()
    text = SOURCE.read_text(encoding="utf-8")
    split = text.index("<objects>")
    head, body = text[:split], text[split:]
    for name, value in ENVIRONMENT["settings"].items():
        head = set_attribute(head, "settings", name, value)
    for element in ("atmosphereFog", "volumetricClouds", "physicalSky"):
        for name, value in ENVIRONMENT[element].items():
            head = set_attribute(head, element, name, value)
    head = set_text(head, "inscatterColor", ENVIRONMENT["inscatterColor"])
    for element in ("gradingShadowTint", "gradingHighlightTint"):
        head = set_text(head, element, ENVIRONMENT[element])
    body, roads = re.subn(r'Road\.wear="[^"]*"', f'Road.wear="{ROAD_WEAR:g}"', body)
    body, caches = re.subn(r'TerrainManager\.cacheDirectory="[^"]*"', f'TerrainManager.cacheDirectory="{CACHE}"', body)
    assert roads and caches == 1, (roads, caches)
    apocalypse_road_kit.write()
    body, kits = road_kits(body)
    assert kits == roads, (kits, roads)
    copy_terrain("--refresh" in sys.argv)
    body, count = re.subn(r'TerrainManager\.objectArchive="[^"]*"',
                          'TerrainManager.objectArchive="Assets/Apocalypse/Terrain/Manhattan/world.objects"', body)
    assert count == 1
    for attribute, (_, target) in ARCHIVES.items():
        body, count = re.subn(rf'TerrainManager\.{attribute}="[^"]*"',
                              f'TerrainManager.{attribute}="Assets/Apocalypse/Terrain/Manhattan/{target}"', body)
        assert count == 1, attribute
    body, count = re.subn(r'TerrainManager\.cellDataDirectory="[^"]*"',
                          'TerrainManager.cellDataDirectory="Engine/Core/Assets/Apocalypse/Terrain/Manhattan"', body)
    assert count == 1
    sun = body.index('<item name="Late afternoon sun"')
    end = body.index("</item>", sun)
    block = body[sun:end]
    for name, value in SUN.items():
        block = set_attribute(block, "components:Light", name, value)
    block = set_text(block, "Light.color", SUN_COLOR)
    body = body[:sun] + block + body[end:]
    # Overgrowth along the roads, into this scene's own object archive.
    body, grown = apocalypse_overgrowth.apply(body)
    print("overgrowth: " + ", ".join(f"{count} {name.lower()}" for name, count in grown.items()))
    # Street and roof furniture from the city's open location data (tools/apocalypse_street_furniture.py):
    # only the categories that have a model (Assets/Apocalypse/Street/pieces.json).
    if (ASSETS / "Apocalypse" / "Street" / "pieces.json").exists():
        body, furniture = apocalypse_street_furniture.apply(body)
        print("street furniture: " + apocalypse_street_furniture.summary(furniture))
    else:
        print("street furniture: none (no Assets/Apocalypse/Street/pieces.json yet)")
    # Ruin pieces on the ruined buildings (after the roof furniture: a collapsed lot's goes).
    if ruins:
        body, report = apocalypse_ruin_rule.apply(body)
        print("ruins: " + apocalypse_ruin_rule.summary(report))
    # The setting's own decayed building materials and prefabs (tools/apocalypse_buildings.py).
    body, buildings = apocalypse_buildings.apply(body)
    print("buildings: " + buildings)
    # The alleys between the standing buildings (tools/apocalypse_alleys.py): gates and fences at
    # their mouths, wires across them, bins and bags along them; after the ruins (a collapsed
    # building has no walls to string wires to).
    body, alleys = apocalypse_alleys.apply(body)
    print("alleys: " + apocalypse_alleys.summary(alleys))
    # The setting's own ground: cracked asphalt, stained paving, weathered curbs (tools/apocalypse_ground.py).
    body, ground = apocalypse_ground.apply(body)
    print("ground: " + ground)
    # The land across the rivers (tools/apocalypse_outskirts.py): forest, plains and the main roads,
    # mostly empty; last, so the overgrowth and road kit steps above leave the outer roads alone.
    body, outskirts = apocalypse_outskirts.apply(body, "--refresh" in sys.argv)
    print("outskirts: " + ", ".join(f"{key} {value}" for key, value in outskirts.items() if key != "plains"))
    body = far_buildings(body)
    body = shore_water(body)
    SCENE.write_text(head + body, encoding="utf-8", newline="\n")
    print(f"far meshes: rerun BuildingFarMeshBake Engine/Core/Assets/Apocalypse/Terrain/Manhattan/world.buildings --shell "
          f"--cache {FAR_MESHES} (cells it does not hold bake in play, on first sight)")
    print(f"{SCENE.relative_to(ROOT)}: {roads} roads at wear {ROAD_WEAR:g}, {SCENE.stat().st_size // 1_000_000} MB")


if __name__ == "__main__":
    main()
