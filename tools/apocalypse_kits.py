"""The modelled facade kits after the brick tenement (abandoned-city setting, .md/apocalypse_notes.md
phase 3): Brownstone, CastIronLoft and the glass towers (GlassResidential, GlassTowerContemporary,
GlassTowerModernist, ConcreteGridTower; one script, tools/blender/kit_glass.py), each built as the tenement was (tools/apocalypse_kit_tenement.py) on its
generated kit's grid (tools/building_kit.py), so its pieces slot into the assembler and the city:

  references   reference photos (Wikimedia Commons) into .local/reference-images/kits/<kit>/
  materials    the kit's wall material (a CC0 ambientCG set in world space), its trim material (the
               kits' shared trim sheet, BrickTenement/Textures) and glass
  model        tools/blender/kit_<script>.py in headless Blender: every module, three levels, wall /
               trim / glass parts, doors recorded (not modelled in the modules), manifest.json
  kitjson      the kit's kit.json for the engine's BuildingAssembly
  farcards     the window, block and ground modules' far cards (their last distance level: one
               masked quad of the module rendered straight on, through its glass), as
               `python tools/apocalypse_kit_tenement.py farcards` does for the tenement

The door leaves are modelled by `python tools/apocalypse_kit_tenement.py doors` (every kit's).

Outputs: Engine/Core/Assets/Apocalypse/Kits/<Kit>/ (Modules, Materials, manifest.json, kit.json,
ATTRIBUTION.md); the .blend and logs under .local/apocalypse/kits/<kit>/.

Usage: python tools/apocalypse_kits.py <Kit> [references] [materials] [model] [only=stem,...] [kitjson] [farcards]
       (only=: the model step builds just those modules, merged into the manifest)
       (no steps: materials, model, kitjson)
"""

import json
import sys
import time
from pathlib import Path

import numpy as np
from PIL import Image

import apocalypse_kit_tenement as akt
import woodland_assets as wa

ROOT = akt.ROOT
ASSETS = akt.ASSETS
KITS = akt.KITS
REFERENCES = ROOT / ".local" / "reference-images" / "kits"
CAPTURES = ROOT / ".local" / "apocalypse" / "captures"

# Per kit: the Blender script, the wall's ambientCG set and its size in metres, what the wall
# material changes from the generated kit's, the glass, the reference photos (file name, Commons
# title, what it shows) and the comparisons (reference file, crop or None, capture names).
# The concrete-walled kits' wall material colour (times the vertex tone, ~0.8): 2026-12-08, user:
# the concrete and limestone towers read near white (0.78 albedo); 0.4 brings them to ~0.31 (0.6 still read near white). Their
# trim sheet too (trimTint: slab edges, columns, spandrels are trim).
CONCRETE_TINT = [0.4, 0.4, 0.4]
KIT_TABLE = {
    "Brownstone": {
        "script": "kit_brownstone.py",
        "wall": ("Plaster003", 2.4), "wallTint": [0.6, 0.6, 0.6],   # darkened 2026-12-08 (was 1.0)
        "weathering": 0.7,
        "glass": "window",
        "references": [
            ("row_park_slope.jpg", "File:Park Slope Brownstone.jpg",
             "a brownstone straight on: high stoop, parlour floor, three bays, bracketed cornice"),
            ("stoop_park_slope.jpg", "File:Brownstone staircase in Park Slope Brooklyn.JPG",
             "the stoop: steps, cast-iron railings and newels, the door's surround"),
            ("row_harlem.jpg", "File:Harlem, New York brownstones.jpg", "a Harlem row: stoops, rhythm, cornices"),
            ("doorway_40_w12.jpg",
             "File:Big brownstone doorway 40 West 12th Street (1860), Greenwich Village, New York (50701654723).jpg",
             "doorway close: double doors, hood on consoles, pilasters"),
            ("cornice_48_w12.jpg", "File:48 West 12th (1854), Greenwich Village, New York (49208250703).jpg",
             "cornice and window hoods"),
            ("row_park_slope_2625843478.jpg", "File:Park Slope Brownstones (2625843478).jpg",
             "a row in perspective: stoops and areaway railings"),
            ("row_prospect_place.jpg", "File:161- 169 Prospect Place.jpg", "a Brooklyn row straight on"),
            ("harlem_brownstone.jpg", "File:Brownstone in Harlem..jpg", "a Harlem brownstone, worn"),
            ("harlem_rows.jpg", "File:HarlemBrownstones.JPG", "Harlem rows: garden level, stoops"),
            ("harlem_e126.jpg", "File:17 E. 126th St, Harlem.jpg", "a Harlem brownstone straight on"),
        ],
    },
    "CastIronLoft": {
        "script": "kit_castiron.py",
        "wall": ("Bricks101", 1.8), "wallTint": [0.95, 0.95, 0.95], "weathering": 1.6,
        "glass": "window",
        "references": [
            ("broome_451.jpg", "File:Cast-Iron 451-Broome-Street from Greene Street.jpg",
             "a cast-iron front: Corinthian columns, arched bays, iron cornice"),
            ("greene_72_south.jpg", "File:72 Greene Street from south.jpg",
             "the King of Greene Street: columns, projecting bays, cornice"),
            ("greene_102.jpg", "File:102 Greene Street.jpg", "a plainer loft front straight on"),
            ("haughwout.jpg", "File:E. V. Haughwout Building, 1.JPG", "Haughwout: arched bays on columns"),
            ("soho_cast_iron.jpg", "File:Cast Iron Buildings - SoHo Historic District.jpg",
             "a row of cast-iron fronts, ground floors with loading docks"),
            ("greene_132_140.jpg", "File:132-140 Greene Street.jpg", "fronts straight on: bays, ground floors"),
            ("greene_28.jpg", "File:28 Greene St, New York City-L1002592.jpg", "a cast-iron front and its ground floor"),
            ("broome_485.jpg", "File:485 Broome Street.jpg", "a loft front"),
            ("broome_435_top.jpg", "File:435 Broome Street top.jpg", "an iron cornice close"),
        ],
    },
    # The glass towers: one script (the job's "kit" picks the tower), the wall material only on
    # the cores and the corner's plain faces.
    "GlassTowerModernist": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 0.8,
        "glass": "bronze",
        "references": [
            ("seagram_full.jpg", "File:NewYorkSeagram 04.30.2008.JPG", "the Seagram Building whole: bronze slab"),
            ("seagram_base_02.jpg", "File:Park Av 53 St Mar 2021 02.jpg", "the curtain wall's base: mullions, lobby"),
            ("seagram_wall_05.jpg", "File:Park Av 53 St Mar 2021 05.jpg", "I-beam mullions, spandrels, vision glass"),
            ("seagram_corner_08.jpg", "File:Park Av 53 St Mar 2021 08.jpg", "the corner and the lobby glass"),
            ("seagram_lobby_10.jpg", "File:Park Av 53 St Mar 2021 10.jpg", "the lobby set back, the canopy"),
            ("seagram_canopy_32.jpg", "File:Park Av 53 St Mar 2021 32.jpg", "the glass canopy on bronze"),
            ("seagram_doors_37.jpg", "File:Park Av 53 St Mar 2021 37.jpg", "the entrance doors under the canopy"),
            ("lever_house.jpg", "File:Lever House 390 Park Avenue.jpg", "Lever House: a modernist curtain wall"),
        ],
    },
    "GlassTowerContemporary": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 0.6,
        "glass": "silverblue",
        "references": [
            ("hy10_001.jpg", "File:10 Hudson Yards 2025 001.jpg", "a unitised curtain wall: slab bands, slim joints"),
            ("hy10_003.jpg", "File:10 Hudson Yards 2025 003.jpg", "the tower's faces, the top"),
            ("hy10_012.jpg", "File:10 Hudson Yards 2025 012.jpg", "the wall close: fritted bands at the slabs"),
            ("hy10_020.jpg", "File:10 Hudson Yards 2025 020.jpg", "the tower over its podium"),
            ("hy30_008.jpg", "File:30 Hudson Yards 2025 008.jpg", "30 Hudson Yards: faces and a sloped top"),
            ("one_wtc_up.jpg", "File:Looking Up At One World Trade Center.jpg", "One WTC: flush glass, fins"),
        ],
    },
    "GlassResidential": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 0.8,
        "glass": "grey",
        "references": [
            ("park432_001.jpg", "File:432 Park Avenue 001.jpg", "exposed concrete slab bands, a window grid"),
            ("park432_003.jpg", "File:432 Park Avenue 003.jpg", "the concrete frame close"),
            ("one57_base.jpg", "File:2017 One57 base from Seventh Avenue.jpg", "a condo's window wall and its base"),
            ("one57_tower.jpg", "File:2017 One57 tower from Seventh Avenue.jpg", "a window wall tower"),
            ("one57_001.jpg", "File:One57 2025 001.jpg", "a window wall: tinted panes and mullions"),
        ],
    },
    # Concrete and glass (2026-12-08): the structure shows, the glass fills it.
    "ConcreteGridTower": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 1.1,
        "glass": "grey",
        "references": [
            ("kipsbay_facade.jpg", "File:Kips Bay Towers Facade.jpg", "the grid close: columns, slab bands, deep windows"),
            ("kipsbay_north.jpg", "File:Kips Bay Plaza North Building.jpg", "a whole slab: the grid's rhythm, the base"),
            ("kipsbay_towers.jpg", "File:Kips Bay Towers.jpg", "the towers from the street"),
            ("kipsbay_55314217360.jpg", "File:Kips Bay Towers (55314217360).jpg", "the grid at an angle: its depth"),
            ("kipsbay_1.jpg", "File:Kips Bay 1 (5095006953).jpg", "Kips Bay: the grid and the base"),
            ("kipsbay_2.jpg", "File:Kips Bay 2 (5095005445).jpg", "Kips Bay: the slab end, the columns at the ground"),
        ],
    },
    "PrecastFinTower": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 0.9,
        "glass": "grey",
        "references": [
            ("metlife_head_on.jpg", "File:MetLife Building Head On.JPG", "the slab face on: fins, panels, windows"),
            ("metlife_side.jpg", "File:MetLife Building side.jpg", "the side: the fins' depth at an angle"),
            ("metlife_park51.jpg", "File:Met-Life (Pan-Am) Building from Park Avenue and 51st Street.JPG",
             "the tower from Park Avenue: the mechanical bands"),
            ("metlife_2008.jpg", "File:MetLife Building 20081011.jpg", "the tower whole"),
            ("metlife_2025_003.jpg", "File:Met Life Building 2025 003.jpg", "the facade close"),
            ("metlife_shankbone.jpg", "File:MetLife Building by David Shankbone.jpg", "the tower over Park Avenue"),
        ],
    },
    "SteelDiagridTower": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 0.5,
        "glass": "silverblue",
        "references": [
            ("hearst_2024.jpg", "File:Hearst Tower (August 2024).jpg", "the diagrid whole: X per four storeys"),
            ("hearst_2014_01.jpg", "File:Hearst Tower New York NY 2014 09 02 01.jpg", "the diagrid and its nodes"),
            ("hearst_56th.jpg", "File:Hearst Tower from 56th Street.jpg", "the tower from the side street"),
            ("hearst_2023.jpg", "File:Hearst Tower February 2023.jpg", "the corner 'birdsmouth', the glass"),
            ("hearst_nyc.jpg", "File:Hearstowernyc.JPG", "the diagrid from below"),
        ],
    },
    "ConcreteFrameMidrise": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 1.3,
        "glass": "bronze",
        "references": [
            ("acp_2017.jpg", "File:Adam Clayton Powell Jr. State Office Building, 2017.jpg",
             "Harlem State Office Building: piers, spandrel beams, dark windows"),
            ("acp_base.jpg", "File:Adam Clayton Powell Jr. State Office Building, 2017, base and plaza.jpg",
             "the base: the arcade, the piers at the ground"),
            ("acp_east.jpg", "File:Adam Clayton Powell Jr. State Office Building from east.jpg", "the frame at an angle"),
            ("acp_harlem.jpg", "File:Harlem State Office Building.jpg", "the building whole, its attic"),
            ("police_plaza.jpg", "File:NYPD One Police Plaza.JPG", "One Police Plaza: a brutalist concrete frame"),
        ],
    },
    # Art deco (2026-12-08): limestone piers and window strips, for the 1920-1940 towers.
    "ArtDecoTower": {
        "script": "kit_glass.py",
        "wall": ("Concrete034", 2.0), "wallTint": CONCRETE_TINT, "trimTint": CONCRETE_TINT, "weathering": 1.0,
        "glass": "window",
        "references": [
            ("rock30_piers.jpg", "File:30 Rockefeller Plaza August 2021 006.jpg",
             "the facade straight up: piers, window strips, dark spandrels, paired sashes"),
            ("rock30_setbacks.jpg", "File:30 Rockefeller Plaza August 2021 003.jpg",
             "the setbacks: stepped pier tops, the strips' rhythm"),
            ("rock30_base.jpg", "File:30 Rockefeller Plaza August 2021 001.jpg",
             "the base: limestone wall, slotted parapets at the low setbacks"),
            ("rock30_corner.jpg", "File:30 Rock corner building.jpg", "a lower Rockefeller Center block: base and shops"),
            ("esb_fifth.jpg", "File:Empire State Building 02.jpg", "the Empire State Building: setbacks, strips"),
            ("esb_32nd.jpg", "File:32nd St 5th Av 06 - Empire State Building.jpg", "the Empire State Building's shaft"),
        ],
    },
}


def fetch_references(kit):
    """The kit's reference photos (1280 wide) and sources.md. Looked at only."""
    folder = REFERENCES / kit
    folder.mkdir(parents=True, exist_ok=True)
    listing = folder / "sources.json"
    known = json.loads(listing.read_text(encoding="utf-8")) if listing.exists() else {}
    for name, title, what in KIT_TABLE[kit]["references"]:
        target = folder / name
        if target.exists() and name in known:
            continue
        data = akt.commons({"action": "query", "titles": title, "prop": "imageinfo",
                            "iiprop": "url|size|extmetadata", "iiurlwidth": 1280, "format": "json"})
        page = next(iter(data["query"]["pages"].values()))
        if "imageinfo" not in page:
            print("missing on Commons:", title)
            continue
        info = page["imageinfo"][0]
        meta = info.get("extmetadata", {})
        target.write_bytes(akt.download(info.get("thumburl") or info["url"]))
        known[name] = {"title": title, "page": info.get("descriptionurl", ""),
                       "licence": meta.get("LicenseShortName", {}).get("value", "?"),
                       "author": akt.strip_tags(meta.get("Artist", {}).get("value", "")), "what": what}
        print("reference", name)
        time.sleep(3.0)
    listing.write_text(json.dumps(known, indent=1) + "\n", encoding="utf-8")
    lines = [f"# {kit}: reference photos", "",
             "Looked at for proportions and details only; nothing here is copied into an asset.",
             "From Wikimedia Commons (1280 px wide copies).", "",
             "| File | Shows | Author | Licence | Source |", "|---|---|---|---|---|"]
    for name, entry in sorted(known.items()):
        lines.append(f"| {name} | {entry['what']} | {entry['author'][:60]} | {entry['licence']} | "
                     f"[{entry['title'][5:60]}]({entry['page']}) |")
    (folder / "sources.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def work(kit):
    return ROOT / ".local" / "apocalypse" / "kits" / kit


def cook_wall(kit, name):
    """The wall's ambientCG set cooked to KTX2 in the kit's Textures; its colour's mean (the
    material's tint divides it out: the vertex colour is the wall's tone)."""
    folder = akt.ensure_set(name)
    tool = next((path for path in akt.TEXTURE_COOK if path.exists()), None)
    textures = KITS / kit / "Textures"
    textures.mkdir(parents=True, exist_ok=True)
    prefix = folder / name
    cooked = {"color": textures / f"{name}_Color.ktx2", "normal": textures / f"{name}_Normal.ktx2",
              "orm": textures / f"{name}_ORM.ktx2"}
    ao = Path(f"{prefix}_AmbientOcclusion.jpg")
    if not all(path.exists() for path in cooked.values()):
        if tool is None:
            raise SystemExit("TextureCook is not built")
        size = ["--max-size", "2048"]
        run = lambda *args: akt.subprocess.run([str(tool), *args], check=True, stdout=akt.subprocess.DEVNULL)  # noqa
        run("--usage", "color", *size, f"{prefix}_Color.jpg", str(cooked["color"]))
        run("--usage", "normal", *size, f"{prefix}_NormalGL.jpg", str(cooked["normal"]))
        run(*size, "--orm", str(ao) if ao.exists() else "-", f"{prefix}_Roughness.jpg", "-", "--toksvig",
            f"{prefix}_NormalGL.jpg", str(cooked["orm"]))
    image = np.asarray(Image.open(f"{prefix}_Color.jpg").convert("RGB").resize((256, 256)), dtype=np.float64) / 255.0
    mean = wa.srgb_to_linear(image).reshape(-1, 3).mean(axis=0)
    cooked["tint"] = [round(float(1.0 / max(c, 0.02)), 4) for c in mean]
    cooked["occlusion"] = ao.exists()
    return cooked


def materials_of(kit):
    folder = KITS / kit / "Materials"
    kind = KIT_TABLE[kit]["glass"]
    return {"wall": folder / "wall.material", "trim": folder / "trim_sheet.material",
            "glass": folder / f"glass_{kind}.material", "glassClear": folder / f"glass_{kind}_clear.material"}


def write_materials(kit):
    """wall: the tenement's wall material with the kit's own set (world space, tinted by the vertex
    colour, masked by vertex alpha); trim: the kits' shared trim sheet; glass: the kit's glass with
    every room dark (nobody lives here)."""
    table = KIT_TABLE[kit]
    paths = materials_of(kit)
    paths["wall"].parent.mkdir(parents=True, exist_ok=True)
    name, metres = table["wall"]
    if name == akt.BRICK_SET:
        textures = {"color": akt.OUT / "Textures" / f"{name}_Color.ktx2",
                    "normal": akt.OUT / "Textures" / f"{name}_Normal.ktx2", "orm": akt.OUT / "Textures" / f"{name}_ORM.ktx2"}
        brick = akt.cook_brick()
        textures.update(tint=brick["tint"], occlusion=brick["occlusion"])
    else:
        textures = cook_wall(kit, name)
    wall = json.loads(akt.MATERIALS["wall"].read_text(encoding="utf-8"))
    wall.update(baseColor=table["wallTint"], weathering=table["weathering"], triplanarScale=metres,
                baseColorTexture=wa.asset_path(textures["color"]), normalTexture=wa.asset_path(textures["normal"]),
                metallicRoughnessTexture=wa.asset_path(textures["orm"]), baseColorTextureTint=textures["tint"])
    wall.pop("occlusionTexture", None)
    if textures["occlusion"]:
        wall["occlusionTexture"] = wa.asset_path(textures["orm"])
    paths["wall"].write_text(json.dumps(wall, indent=4) + "\n", encoding="utf-8", newline="\n")
    trim = json.loads(akt.MATERIALS["trim"].read_text(encoding="utf-8"))
    trim["baseColor"] = table.get("trimTint", trim.get("baseColor", [1.0, 1.0, 1.0]))
    paths["trim"].write_text(json.dumps(trim, indent=4) + "\n", encoding="utf-8", newline="\n")
    glass_kind = table["glass"]
    for key, source in (("glass", f"glass_{glass_kind}.material"), ("glassClear", f"glass_{glass_kind}_clear.material")):
        glass = json.loads((ASSETS / "Buildings" / "Materials" / source).read_text(encoding="utf-8"))
        if key == "glass":
            glass.update(akt_glass_decay(glass_kind))
        paths[key].write_text(json.dumps(glass, indent=4) + "\n", encoding="utf-8", newline="\n")
    return {key: wa.engine_path(path) for key, path in paths.items()}


def akt_glass_decay(kind):
    """The kit's glass in the setting: no room lit, blinds half down (punched windows:
    akt.WINDOW_GLASS). A tower's curtain wall reads as a mirror (2026-12-08): smooth, fully
    reflective, the room behind faint."""
    if kind == "window":
        return dict(akt.WINDOW_GLASS)
    return {"interiorLitShare": 0.0, "interiorBlindShare": 0.7, "interiorLightBrightness": 0.0,
            "interiorDaylight": 0.2, "interiorBlur": 0.8, "roughness": 0.05, "reflectionStrength": 1.0,
            "interiorTransmission": 0.22}


def write_attribution(kit):
    table = KIT_TABLE[kit]
    name, metres = table["wall"]
    lines = [f"# {kit} kit (modelled): sources", "",
             f"Modelled by script in Blender (`tools/blender/{table['script']}`, run by `tools/apocalypse_kits.py "
             f"{kit}`) against reference photos (`.local/reference-images/kits/{kit}/sources.md`: looked at only, "
             "nothing copied). No found model is used in the kit's geometry; the door leaves are "
             "`Assets/Apocalypse/Kits/Doors` (see its ATTRIBUTION.md).", "",
             "## Textures (all CC0 1.0, [ambientCG](https://ambientcg.com))", "",
             "| Use | Set | Licence |", "|---|---|---|",
             f"| Wall (world-space projection, {metres} m a repeat) | [{name}](https://ambientcg.com/a/{name}) | CC0 1.0 |",
             "| Trims: the kits' shared trim sheet (`Assets/Apocalypse/Kits/BrickTenement/Textures`; its sets are "
             "credited in `../BrickTenement/ATTRIBUTION.md`) | Concrete034, PaintedWood005, PaintedMetal006, Rust004, "
             "Planks012 | CC0 1.0 |"]
    (KITS / kit / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def model(kit, only=None):
    """only: module stems to build alone, merged into the kit's manifest (step only=a,b)."""
    table = KIT_TABLE[kit]
    paths = materials_of(kit)
    job = {"mode": "model", "kit": kit, "out": str(KITS / kit), "work": str(work(kit)), "assets": str(ASSETS),
           "sheet": akt.SHEET, "only": only or [],
           "materials": {key: wa.engine_path(paths[key]) for key in ("wall", "trim", "glass")}}
    akt.run_blender(job, "model", ROOT / "tools" / "blender" / table["script"], work(kit))
    akt.compare_bounds(KITS / kit)
    akt.check_exports(KITS / kit)


def main():
    kit = sys.argv[1]
    steps = sys.argv[2:] or ["materials", "model", "kitjson"]
    if "references" in steps:
        fetch_references(kit)
    if "materials" in steps:
        write_materials(kit)
        write_attribution(kit)
    only = [stem for step in steps if step.startswith("only=") for stem in step[len("only="):].split(",")]
    if "model" in steps:
        model(kit, only)
    if "kitjson" in steps:
        akt.write_kit_json(KITS / kit, ASSETS / "Buildings" / "Kits" / kit / "kit.json")
    if "farcards" in steps:
        akt.far_cards(KITS / kit)


if __name__ == "__main__":
    main()
