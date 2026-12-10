"""The setting's vehicles from found models (.claude/rules/modelling-assets.md): freely
licensed vehicle models and scans (Sketchfab, CC Attribution; downloaded from the
Objaverse mirror into .local/apocalypse/models/glb, see sources.md there) turned into
engine prefabs.

For each model in MODELS this
  1. runs tools/blender/import_vehicle.py in Blender (headless): real size, the glass as
     its own part, every other material baked into one 2K atlas, three detail levels,
     native meshes (skipped when its outputs are newer than the source and this table's
     entry is unchanged; --force redoes it);
  2. cooks the baked maps to KTX2 (colour, normal, and one occlusion/roughness/metal mask);
  3. writes the material, the prefab (Body and Glass parts, each with its levels, a box
     collider and a static body) under Assets/Apocalypse/Vehicles;
and then writes .md/ATTRIBUTION.md: every third-party model and texture
the setting uses, with author, licence and source, and what was changed.

Blender is required (the newest under C:/Program Files/Blender Foundation, or on PATH).

Usage: python tools/apocalypse_vehicle_models.py [--only name,...] [--force]
"""

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apocalypse_props  # noqa: E402
import lod_policy  # noqa: E402
import woodland_assets as wa  # noqa: E402

ROOT = wa.ROOT
DOWNLOADS = ROOT / ".local" / "apocalypse" / "models"
WORK = ROOT / ".local" / "apocalypse" / "vehicle_work"
VEHICLES = wa.ASSETS / "Apocalypse" / "Vehicles"
MESHES, TEXTURES, MATERIALS, PREFABS = (VEHICLES / "Meshes", VEHICLES / "Textures", VEHICLES / "Materials",
                                        VEHICLES / "Prefabs")
ATTRIBUTION = ROOT / ".md" / "ATTRIBUTION.md"     # with the other project documents (user, 2026-12-03)
LOD_DISTANCES = (30, 90)
LICENCES = {"CC Attribution": ("CC BY 4.0", "https://creativecommons.org/licenses/by/4.0/")}

# prefab name -> the download (glb stem), its Sketchfab id, the real length (m), the yaw
# (degrees) that turns the source's nose to Blender's +Y, triangle targets per level,
# and optionally the mesh objects to take (a file holding several vehicles). Packs and
# scans, with their own options, follow the table.
MODELS = {
    "Taxi_CrownVic": dict(source="taxi_crown_victoria", uid="2429a825ff1646568e8e6e1453f9c501", length=5.385,
                          yaw=180, levels=(40000, 9000, 2200)),
    "Bus_Town": dict(source="town_bus", uid="14fe03d792914d51b6c6250b393c44fd", length=10.6, yaw=90,
                     levels=(40000, 10000, 2500)),
    "Wreck_Burnt_A": dict(source="burned_out_cars", uid="701066df6b914fd08318524c7ccd96a7", length=4.5, yaw=0,
                          levels=(4000, 1200, 500), objects=[0]),
    "Wreck_Burnt_B": dict(source="burned_out_cars", uid="701066df6b914fd08318524c7ccd96a7", length=4.5, yaw=0,
                          levels=(4000, 1200, 500), objects=[1]),
    # Everyday cars.
    "Sedan_CrownVic": dict(source="crown_victoria", uid="4796500e717b42949998bb94c00ea200", length=5.385, yaw=90,
                           levels=(30000, 8000, 2000)),
    "Wagon_84": dict(source="fairheaven_sw_84", uid="aa0becb6e854422596cac6b21bf79787", length=5.0, yaw=-90,
                     levels=(25000, 7000, 1800)),
    "Hatch_95": dict(source="milano_95", uid="122a22d210234596ad23623588d0d166", length=3.9, yaw=-90,
                     levels=(25000, 7000, 1800)),
    "SUV_07": dict(source="sigil_07", uid="22abe5284d4c4b55920b8462eb24a8c1", length=4.6, yaw=180,
                   levels=(25000, 7000, 1800)),
    "Van_92": dict(source="shvan_92", uid="09d718c9cf72401b8534d265a06a803f", length=5.2, yaw=-90,
                   levels=(25000, 7000, 1800)),
    "Pickup_Classic": dict(source="c10_pickup_63", uid="679354c151984747bb74310ec5af8995", length=4.75, yaw=180,
                           levels=(25000, 7000, 1800)),
    "Truck_Box_95": dict(source="lct3000_95", uid="663a0953c038434a918cb85725c88ffa", length=6.4, yaw=90,
                         levels=(25000, 7000, 1800)),
    "Truck_Box_07": dict(source="lct3000_07", uid="3be03b6a43aa41898c9ca806b8787052", length=6.8, yaw=-90,
                         levels=(25000, 7000, 1800)),
    # Already worn, abandoned or wrecked.
    "Sedan_Rusty": dict(source="small_price_car", uid="67c84e4d30ae42fda22c0a0c7526df26", length=4.48, yaw=0,
                        levels=(30000, 8000, 2000)),
    "SUV_Dusty": dict(source="jeep_cherokee", uid="a220a425d2da4d19915d08e9b81ccc70", length=4.24, yaw=180,
                      levels=(9000, 3000, 900)),
    "Pickup_Survivor": dict(source="zombie_pickup", uid="23708528454e43b58e02d78fd427c240", length=5.1, yaw=180,
                            levels=(12000, 4000, 1200)),
    "PickupVan_Dusty": dict(source="pirozhok_scan", uid="07bc48134b364d4f8a43d288b3a0282d", length=4.1, yaw=90,
                            levels=(9000, 3000, 900)),
    "Wreck_Sedan_Red": dict(source="car_wreck_lowpoly", uid="87cbb2ec7a994c2a9e7bd7a62f1f7ff3", length=4.3, yaw=0,
                            levels=(9000, 3000, 900)),
    "Wreck_Sedan_Modern": dict(source="modern_sedan_scan", uid="9f6d72adcc1a40c0aed1cc9496d8e40b", length=4.8,
                               yaw=180, levels=(9000, 3000, 900)),
}


def pack(source, uid, table, **more):
    """Entries for vehicles of one download holding several: {prefab: (cluster, length, yaw)}.
    `cluster` names the vehicle's node (--clusters lists them); every vehicle of a pack
    faces its own way, so its long side is turned to Y (`align`) and yaw is 0 or 180."""
    return {name: dict(source=source, uid=uid, cluster=cluster, align=True, length=length, yaw=yaw,
                       levels=(20000, 5000, 1500), **more)
            for name, (cluster, length, yaw) in table.items()}


# Everyday cars of one pack (its sports car is left out: not a car of these streets).
MODELS.update(pack("passenger_car_pack", "20f9af9b8a404d5cb022ac6fe87f21f5", {
    "Sedan_Pack_A": ("Sedan Body", 4.6, 0), "Coupe_Pack": ("Coupe Body", 4.3, 0),
    "Wagon_Pack": ("Wagon Body", 4.6, 0), "Hatch_Pack_A": ("Compact Body", 3.7, 0),
    "Hatch_Pack_B": ("Hatchback Body", 4.1, 180), "SUV_Pack": ("SUV Body", 4.8, 180),
    "Jeep_Pack": ("Offroad Body", 4.0, 0), "Pickup_Pack": ("Pickup Body", 5.3, 180),
    "Minivan_Pack": ("minivan body", 4.8, 180)}))
# Repainted from the pack's bright blues to everyday colours (user, 2026-12-08): cook's `paint`.
MODELS["Hatch_Pack_A"]["paint"] = dict(color=[165, 168, 170], hues=[170, 250])   # silver-grey
MODELS["Coupe_Pack"]["paint"] = dict(color=[72, 74, 78], hues=[195, 255])        # charcoal grey
# Service vehicles of one pack. `solid`: light bars and the destination sign, which the
# source draws with its glass materials.
MODELS.update(pack("civil_service_pack", "8ff2a13f30914932a70c7950cfa58465", {
    "Truck_Garbage": ("garbage_truck", 7.8, 180), "Bus_Transit": ("citybus", 10.6, 180),
    "Truck_Fire": ("fire_truck", 8.6, 180), "Bus_School": ("school_bus", 8.0, 180),
    "Truck_Tow": ("towtruck", 7.0, 0), "Truck_RoadService": ("rdservtruck", 5.6, 0),
    "Police_Car": ("police_sedan", 5.4, 0), "Ambulance_A": ("ambulance", 6.9, 180),
    "Van_Postal": ("postvan", 5.4, 0), "Taxi_Pack": ("taxi", 5.3, 0)}, solid=r"glass(_tex)?_0$"))
# Raw photogrammetry scans: `scan` takes the ground and loose pieces away (cut: the share
# of the vehicle's height removed above the ground) and re-bakes the scan onto the
# reduced mesh.
MODELS.update({
    "Wreck_Rusted_Sedan": dict(source="abandoned_euro_car", uid="b288c431e9a54e9b9c4c80ca466231ca", length=4.45,
                               yaw=180, align=True, levels=(30000, 8000, 2000), scan=dict(cut=0.05, rough=0.85)),
    "Van_Step_Rusted": dict(source="step_van", uid="37552782dca6402fabaac914e62e3783", length=4.5,
                            yaw=180, align=True, levels=(30000, 8000, 2000), scan=dict(cut=0.04, rough=0.85)),
    "Wreck_Burnt_SUV": dict(source="burnt_suv", uid="3aeb4275cbec4daba93af13a27993567", length=5.09,
                            yaw=180, align=True, levels=(30000, 8000, 2000), scan=dict(cut=0.04, rough=0.9)),
})
CHANGES = ("scaled to real size; materials re-baked into one texture atlas; glass split into its own part; "
           "detail levels by decimation")
PACK_CHANGES = "one vehicle taken from the pack; " + CHANGES
SCAN_CHANGES = ("ground and loose pieces removed; scaled to real size; reduced by decimation, with the scan's "
                "colour and surface detail re-baked onto the reduced mesh; detail levels by decimation")


def blender():
    base = Path("C:/Program Files/Blender Foundation")
    found = sorted(base.glob("Blender */blender.exe"), key=lambda p: [int(x) for x in p.parent.name.split()[1].split(".")]) \
        if base.exists() else []
    if found:
        return found[-1]
    on_path = shutil.which("blender")
    if on_path:
        return Path(on_path)
    raise SystemExit("Blender is not installed: install it (blender.org) or point PATH at it. Nothing was modelled.")


def catalogue():
    return json.loads((DOWNLOADS / "sketchfab_candidates.json").read_text(encoding="utf-8"))


def import_model(name, model, force):
    """Runs the Blender import when needed; returns its report."""
    source = DOWNLOADS / "glb" / f"{model['source']}.glb"
    job = {"source": source.as_posix(), "name": name, "out": (WORK / "meshes").as_posix(), "work": WORK.as_posix(),
           "length": model["length"], "yaw": model["yaw"], "levels": list(model["levels"]), "texture": 2048,
           "objects": model.get("objects")}
    job.update({key: model[key] for key in ("cluster", "align", "solid", "scan") if key in model})
    stamp = hashlib.sha1(json.dumps(job, sort_keys=True).encode()).hexdigest()
    report_path, stamp_path = WORK / f"{name}.json", WORK / f"{name}.stamp"
    fresh = (report_path.exists() and stamp_path.exists() and stamp_path.read_text() == stamp and
             report_path.stat().st_mtime >= source.stat().st_mtime)
    if force or not fresh:
        WORK.mkdir(parents=True, exist_ok=True)
        job_path = WORK / f"job_{name}.json"
        job_path.write_text(json.dumps(job, indent=1), encoding="utf-8")
        print(f"  Blender: importing {source.name}")
        result = subprocess.run([str(blender()), "--background", "--python",
                                 str(ROOT / "tools" / "blender" / "import_vehicle.py"), "--", str(job_path)],
                                capture_output=True, text=True)
        if "IMPORTED" not in result.stdout:
            raise SystemExit(f"{name}: Blender import failed\n{result.stdout[-3000:]}\n{result.stderr[-2000:]}")
        stamp_path.write_text(stamp)
    return json.loads(report_path.read_text(encoding="utf-8"))


def list_clusters(source):
    """Prints the vehicles Blender finds in a download holding several (a MODELS entry's
    `cluster` names one)."""
    WORK.mkdir(parents=True, exist_ok=True)
    job_path = WORK / "job_list.json"
    job_path.write_text(json.dumps({"source": (DOWNLOADS / "glb" / f"{source}.glb").as_posix(), "name": "list",
                                    "out": (WORK / "meshes").as_posix(), "work": WORK.as_posix(), "list": True}),
                        encoding="utf-8")
    result = subprocess.run([str(blender()), "--background", "--python",
                             str(ROOT / "tools" / "blender" / "import_vehicle.py"), "--", str(job_path)],
                            capture_output=True, text=True)
    line = next((l for l in result.stdout.splitlines() if l.startswith("CLUSTERS ")), None)
    if line is None:
        raise SystemExit(f"{source}: no clusters listed\n{result.stdout[-3000:]}\n{result.stderr[-2000:]}")
    for cluster in json.loads(line[len("CLUSTERS "):]):
        size = [high - low for low, high in zip(cluster["low"], cluster["high"])]
        print(f"  {cluster['name']!r}: {cluster['meshes']} meshes, {cluster['triangles']} triangles, "
              f"{size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} at ({cluster['low'][0]:.1f}, {cluster['low'][1]:.1f})")


def repaint(source, paint, target):
    """Writes `source` (a colour map) to `target` with its paint recoloured: pixels whose hue
    lies in paint["hues"] (degrees, soft 10 degree edges) and that are saturated take
    paint["color"] (sRGB 0-255), keeping their own shading (brightness relative to the
    paint's median, softened). For found models in loud colours (user, 2026-12-08: no bright blue)."""
    import numpy as np
    from PIL import Image
    image = np.asarray(Image.open(source).convert("RGBA")).astype(np.float32) / 255.0
    rgb = image[..., :3]
    high, low = rgb.max(-1), rgb.min(-1)
    chroma = high - low
    saturation = chroma / np.maximum(high, 1e-4)
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    safe = np.maximum(chroma, 1e-4)
    hue = np.where(high == r, ((g - b) / safe) % 6.0, np.where(high == g, (b - r) / safe + 2.0, (r - g) / safe + 4.0))
    hue = hue * 60.0
    first, last = paint["hues"]
    inside = np.clip(np.minimum(hue - first, last - hue) / 10.0 + 0.5, 0.0, 1.0)
    mask = inside * np.clip((saturation - 0.25) / 0.2, 0.0, 1.0) * np.clip((high - 0.08) / 0.1, 0.0, 1.0)
    # Shading from the brightness (HSV value): a saturated blue's luminance is low and
    # uneven, which turned panels white or the dark colour light.
    painted = mask > 0.5
    if not painted.any():
        raise SystemExit(f"{source}: no paint in hues {first}-{last}")
    reference = float(np.median(high[painted]))
    colour = np.array(paint["color"], dtype=np.float32) / 255.0
    shade = np.clip(1.0 + 0.7 * (high / max(reference, 1e-3) - 1.0), 0.0, 1.3)[..., None]
    recoloured = np.clip(colour * shade, 0.0, 1.0)
    rgb = rgb * (1.0 - mask[..., None]) + recoloured * mask[..., None]
    image[..., :3] = rgb
    Image.fromarray((image * 255.0 + 0.5).astype(np.uint8), "RGBA").save(target)
    return float(painted.mean())


def cook(name, maps, paint=None):
    tool = apocalypse_props.tool("TextureCook")
    TEXTURES.mkdir(parents=True, exist_ok=True)
    if paint:
        key = hashlib.sha1(json.dumps(paint, sort_keys=True).encode()).hexdigest()[:10]
        painted = WORK / f"{name}_color_painted_{key}.png"
        if not painted.exists() or painted.stat().st_mtime < Path(maps["color"]).stat().st_mtime:
            repaint(maps["color"], paint, painted)
        maps = dict(maps, color=str(painted))
    jobs = [("Color", ["--usage", "color", maps["color"]]), ("Normal", ["--usage", "normal", maps["normal"]]),
            ("ORM", ["--orm", maps["ao"], maps["rough"], maps["metal"], "--toksvig", maps["normal"]])]
    out = {}
    for suffix, arguments in jobs:
        target = TEXTURES / f"{name}_{suffix}.ktx2"
        newest = max(Path(p).stat().st_mtime for p in maps.values())
        if not target.exists() or target.stat().st_mtime < newest:
            subprocess.run([str(tool), "--max-size", "2048", *arguments, str(target)], check=True,
                           stdout=subprocess.DEVNULL)
        out[suffix] = wa.asset_path(target)
    return out


def collider(size):
    width, height, length = size
    return (
        '      <components:PrimitiveObjectCollider PrimitiveObjectCollider.collisionEnabled="true" '
        'PrimitiveObjectCollider.shape="Box" PrimitiveObjectCollider.bendGrass="false">\n'
        f'        <PrimitiveObjectCollider.center _arrayEncoding="spaceSeparatedNumbers">0 {height / 2:.4g} 0'
        '</PrimitiveObjectCollider.center>\n'
        f'        <PrimitiveObjectCollider.size _arrayEncoding="spaceSeparatedNumbers">{width:.4g} {height:.4g} '
        f'{length:.4g}</PrimitiveObjectCollider.size>\n'
        '      </components:PrimitiveObjectCollider>\n'
        '      <components:RigidBody RigidBody.bodyType="Static" RigidBody.mass="1" RigidBody.useGravity="false" '
        'RigidBody.friction="0.85" RigidBody.restitution="0" />')


def write_attribution():
    """Every third-party asset of the setting: vehicles (this table), scanned props
    (apocalypse_props.py) and texture sets."""
    entries = catalogue()
    lines = [
        "# Apocalypse setting: third-party assets and credits", "",
        "Written by `tools/apocalypse_vehicle_models.py`; do not edit by hand. Assets under CC BY must keep this",
        "credit wherever the game's credits are shown. Prefab paths are under `Engine/Core/Assets/Apocalypse/`.", "",
        "## Vehicles (CC BY 4.0: credit required)", "",
        "| Prefab | Title | Author | Licence | Source | Changes |", "|---|---|---|---|---|---|"]
    for name, model in MODELS.items():
        if not (PREFABS / f"{name}.prefab").exists():
            continue
        entry = entries[model["uid"]]
        licence, link = LICENCES.get(entry["lic"], (entry["lic"], ""))
        lines.append(f"| `Vehicles/Prefabs/{name}.prefab` | {entry['name']} | {entry['user']} (Sketchfab) | "
                     f"[{licence}]({link}) | https://sketchfab.com/3d-models/{model['uid']} | "
                     f"{SCAN_CHANGES if 'scan' in model else PACK_CHANGES if 'cluster' in model else CHANGES}"
                     f"{'; paint recoloured' if 'paint' in model else ''} |")
    lines += ["", "Downloaded from the Objaverse mirror of Sketchfab (allenai/objaverse on Hugging Face), which stores",
              "textures at 1024 px.", "",
              "## Street props (CC0 1.0: no credit required, given anyway)", "",
              "Scanned models from [Poly Haven](https://polyhaven.com); cooked by `tools/apocalypse_props.py`.", "",
              "| Prefab | Poly Haven asset |", "|---|---|"]
    for asset, (name, *_) in apocalypse_props.PROPS.items():
        lines.append(f"| `Props/Prefabs/{name}.prefab` | [{asset}](https://polyhaven.com/a/{asset}) |")
    lines += ["", "## Facade ivy (CC BY 4.0: credit required)", "",
              "Leaf atlas from \"Ivy\" by Daniel Gryningstjerna (dangry on Sketchfab), "
              "[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), "
              "https://sketchfab.com/3d-models/ivy-d8991bd2a8c84e96b15a721a833bd4c3; the pieces under "
              "`Overgrowth/Prefabs` are built from it by `tools/apocalypse_ivy.py`."]
    lines += ["", "## Map data", "",
              "Street and roof furniture locations (`tools/apocalypse_street_furniture.py`; datasets listed in its "
              "docstring and in `.local/city/street_furniture/sources.json`): NYC Open Data and New York State "
              "open data (MTA), public under the portals' terms of use; mailboxes, bollards and newspaper boxes "
              "from OpenStreetMap, (c) OpenStreetMap contributors, ODbL."]
    lines += ["", "## Texture sets (CC0 1.0)", "",
              "From [ambientCG](https://ambientcg.com): " +
              ", ".join(sorted(p.name for p in (wa.ASSETS / "Apocalypse" / "Textures" / "PBR").glob("*") if p.is_dir())) +
              " (none in use)." if not any((wa.ASSETS / "Apocalypse" / "Textures" / "PBR").glob("*")) else "", ""]
    ATTRIBUTION.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="comma-separated prefab names")
    parser.add_argument("--force", action="store_true", help="run the Blender import again")
    parser.add_argument("--clusters", metavar="SOURCE", help="list the vehicles of a download holding several, and stop")
    args = parser.parse_args()
    if args.clusters:
        list_clusters(args.clusters)
        return
    wanted = set(args.only.split(",")) if args.only else None
    for folder in (MESHES, MATERIALS, PREFABS):
        folder.mkdir(parents=True, exist_ok=True)
    # Dusty glass, seen through: one material for every vehicle.
    glass = wa.write_material(MATERIALS / "vehicle_glass_dusty.material", baseColor=[0.16, 0.17, 0.15], metallic=0.0,
                              roughness=0.22, baseColorAlpha=0.42, alphaMode="Blend", doubleSided=True,
                              useVertexColors=False, castsShadows=False, reflectionStrength=0.6)
    for name, model in MODELS.items():
        if wanted and name not in wanted:
            continue
        print(f"{name}:")
        report = import_model(name, model, args.force)
        textures = cook(name, report["maps"], model.get("paint"))
        material = wa.write_material(
            MATERIALS / f"{name}.material", baseColor=[1.0, 1.0, 1.0], baseColorTexture=textures["Color"],
            normalTexture=textures["Normal"], metallicRoughnessTexture=textures["ORM"],
            occlusionTexture=textures["ORM"], occlusionStrength=0.6, metallic=1.0, roughness=1.0, normalScale=1.0,
            useVertexColors=False, doubleSided=True, weathering=0.5)
        parts = []
        for part, counts in report["parts"].items():
            levels = []
            for level in range(len(counts)):
                mesh = MESHES / f"{name}_{part}_LOD{level}.mesh"
                shutil.copyfile(WORK / "meshes" / mesh.name, mesh)
                levels.append(wa.asset_path(mesh))
            parts.append(dict(name=part, mesh=levels[0], lods=levels[1:], lod1=LOD_DISTANCES[0], lod2=LOD_DISTANCES[1],
                              material=wa.engine_path(glass if part == "Glass" else material)))
        lod_policy.apply_parts(parts, max(report["size"]))      # levels and distances by the shared rule
        # Every vehicle carries an Impostor (baked by tools/bake_octahedral_impostors.py --all):
        # the road kit draws it past an item's impostor distance.
        wa.write_prefab(PREFABS / f"{name}.prefab", name, parts, collider(report["size"]) + "\n" +
                        wa.solid_impostor_component(name, "Assets/Apocalypse/Vehicles"))
        size = report["size"]
        print(f"  {size[2]:.2f} long, {size[0]:.2f} wide, {size[1]:.2f} high; "
              + "; ".join(f"{part} {' / '.join(str(c) for c in counts)}" for part, counts in report["parts"].items())
              + " triangles")
    write_attribution()
    print(f"credits: {ATTRIBUTION.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
