"""The setting's street furniture from found models (.claude/rules/modelling-assets.md):
freely licensed models of what stands on a New York street (street lights, signals,
signs, subway entrances, shelters, mailboxes, bins, benches, sheds, roof tanks) turned
into engine prefabs under Assets/Apocalypse/Street.

The models are Sketchfab downloads under CC Attribution or CC0 (from the Objaverse mirror,
in .local/apocalypse/models/glb; sources.md there lists them). Each goes through the
vehicles' importer (tools/blender/import_vehicle.py, with its options for things that are
not vehicles: scaled by height, an origin under the foot, one object out of a set):
  1. Blender, headless: real size, front toward +z, standing on y = 0; glass as its own
     part; the other materials baked into one atlas sized to the object; three detail
     levels with triangle counts suited to its size; native meshes;
  2. the baked maps cooked to KTX2 (colour, normal, occlusion/roughness/metal);
  3. material, prefab (levels, distances by size, a box collider and a static body);
and then writes pieces.json (category -> prefabs with sizes and triangle counts, read by
the placement tools) and ATTRIBUTION.md beside the prefabs.

Blender is required (the newest under C:/Program Files/Blender Foundation, or on PATH).

Usage: python tools/apocalypse_street_models.py [--only name,...] [--force]
       python tools/apocalypse_street_models.py --objects <glb stem>   (a download's mesh objects)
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
import apocalypse_vehicle_models as vehicles  # noqa: E402
import lod_policy  # noqa: E402
import woodland_assets as wa  # noqa: E402

ROOT = wa.ROOT
DOWNLOADS = vehicles.DOWNLOADS
WORK = ROOT / ".local" / "apocalypse" / "street_work"
STREET = wa.ASSETS / "Apocalypse" / "Street"
MESHES, TEXTURES, MATERIALS, PREFABS = (STREET / "Meshes", STREET / "Textures", STREET / "Materials",
                                        STREET / "Prefabs")
LICENCES = dict(vehicles.LICENCES)
LICENCES["CC0 Public Domain"] = ("CC0 1.0", "https://creativecommons.org/publicdomain/zero/1.0/")
IMPORT_KEYS = ("height", "width", "length", "objects", "cluster", "align", "solid", "scan", "names", "drop",
               "rotate", "crop", "origin", "glass", "shape_keys", "sink")

# prefab name -> category (a pieces.json key), the download (glb stem) and its Sketchfab
# id, the real size to scale to (height, width or length, metres), the yaw (degrees) that
# turns the source's front to Blender's +Y (the engine's +z), triangle targets per level,
# the atlas size, and the importer's options. `collider`: (width, height, depth) of a box
# on the origin where the bounds would be wrong (a pole with an arm: the pole only).
SMALL, MEDIUM, LARGE = (1500, 500, 150), (4000, 1200, 350), (9000, 2800, 800)


def model(category, source, uid, **options):
    options.setdefault("levels", MEDIUM)
    return dict(category=category, source=source, uid=uid, **options)


MODELS = {
    # Lights, signals and signs: the origin is under the pole, arms reach toward +z.
    "StreetLight_Cobra": model("street_light", "sl_stone_ael113", "72ad07e3388d4096b4d0d907010e3115", height=9.2,
                               yaw=180, origin="base", collider=(0.3, 9.2, 0.3)),
    "StreetLight_Davit": model("street_light", "sl_city3", "39a2fb5aff7c49979cc0a7f71f9299ac", height=10.0, yaw=180,
                               origin="base", collider=(0.3, 10.0, 0.3)),
    "StreetLight_Bent": model("street_light", "sl_impact_damage", "72c0e7419ce346caae720dd42b8e93c1", height=8.0,
                              yaw=-90, origin="base", shape_keys="apply", collider=(0.3, 8.0, 0.3)),
    "TrafficSignal_MastArm": model("traffic_signal", "ts_worn", "93f2afaf987d43f8ab1cf4b1e9f31fdf", height=6.5, yaw=-90,
                                   origin="base", glass=False, levels=LARGE, texture=2048, collider=(0.4, 6.5, 0.4)),
    "TrafficSignal_Post": model("traffic_signal", "ts_rusted", "ba5769116fe34c1ea2712242c4f2ca98", height=4.2, yaw=180,
                                origin="base", glass=False, collider=(0.5, 4.2, 0.5)),
    "TrafficSignal_Pedestal": model("traffic_signal", "ts_american", "525722b75cca448ea57df110a9d5df84", height=4.4,
                                    yaw=-90, origin="base", glass=False, collider=(0.5, 4.4, 0.5)),
    "PedestrianSignal_Post": model("pedestrian_signal", "ped_asa21", "2f720ea69cb2407ba8598c02305ce524", height=3.2,
                                   yaw=180, origin="base", glass=False, levels=SMALL, collider=(0.3, 3.2, 0.3)),
    "Sign_Stop": model("sign_stop", "sign_rusty_stop", "2225bb40891b4ed083a75bd17e447dd0", height=2.7, yaw=180,
                       levels=(2500, 1200, 1200), texture=512),
    "Sign_OneWay": model("sign_one_way", "signs_regulation", "d195a258a20c4b67bd95822e86f4495d", height=2.8, yaw=90,
                         objects=[24, 39], levels=SMALL, texture=512),
    "Sign_StreetName": model("sign_street_name", "street_city_props", "27a6775c51e44bfda8e1ac8725eb3e9e", height=3.4,
                             yaw=0, objects=[6], levels=SMALL, texture=512),
    "Sign_Parking_A": model("sign_parking", "sign_noparking_big", "f150e9e0ddd148e8b0e1f2a9a14084b1", height=2.5,
                            yaw=0, levels=SMALL, texture=512),
    "Sign_Parking_B": model("sign_parking", "sign_noparking_small", "e9711685eaf84b78aaff96427871ef54", height=2.2,
                            yaw=0, levels=SMALL, texture=512),
    # A covered escalator entrance of the newer kind. Its ground level is y = 0 and the
    # escalators go 5 m below it (the terrain needs a hole there); no collider.
    "SubwayEntrance_Canopy": model("subway_entrance", "subway_whisper", "35c02eee93ea4a2f80af8acb84351d8c",
                                   width=4.66, yaw=180, drop="^(Ground|Black|Terminal.*)$", sink=4.96,
                                   origin=[0.5, 0.777], collider=None, levels=LARGE, texture=2048,
                                   note="ground level at y = 0, escalators reach 5 m below it; no collider"),
    # Shelters, kiosks, carts, phones.
    "BusShelter_Abandoned": model("bus_shelter", "bus_abandoned", "ccf5a5e803d041c4b8dde747cbfea088", height=2.7,
                                  yaw=180, texture=2048, levels=(4000, 1500, 700)),
    "BusShelter_Glass": model("bus_shelter", "bus_mentailst", "f0e7ff79b95d461bb69f5e927b5db062", height=2.6, yaw=0,
                              drop="^(Plane|Circle)$", texture=2048),
    "Mailbox_Blue": model("mailbox", "mail_large_raffey", "d3efdb58cce44aa78446f8c620e49738", height=1.32, yaw=180,
                          levels=SMALL),
    "NewspaperBox_Blue": model("newspaper_box", "news_rusty", "29cca5a8e99e438c8fb644d1aea3587e", height=1.25, yaw=90,
                               levels=SMALL, glass=False),
    "NewspaperBox_Red": model("newspaper_box", "news_caboose", "a523551bcaf84aa8bdf63150a629b6a2", height=1.25, yaw=180,
                              names="^group2$", levels=SMALL, glass=False),
    "NewspaperBox_Navy": model("newspaper_box", "news_withmat", "e4dd34bb4e384dee82d80889fa3742b9", height=1.25,
                               yaw=90, levels=SMALL, glass=False),
    "Kiosk_Rusty": model("newsstand", "kiosk_rusty", "882bfc1b677f48eb82d6dc9f7516c299", height=2.9, yaw=-90,
                         texture=2048),
    "FoodCart_HotDog": model("food_cart", "cart_hotdog_ny", "d363905ab6db442789acf06e031e2b21", height=2.3, yaw=90,
                             glass=False),
    "PhoneBooth_Glass": model("phone_booth", "phone_booth_yj", "f52615a329da4908a42f5fae1d0f37d1", height=2.25,
                              yaw=0),
    "Payphone_Pedestal": model("phone_booth", "phone_bumstrum", "9b930054c78b4f8f8b50fe0f81507bf8", height=1.6,
                               yaw=180, levels=SMALL, glass=False),
    # Photogrammetry scans of the real things (`scan`: ground cut away, re-baked).
    "Newsstand_Graffiti": model("newsstand", "kiosk_nyc_scan", "371f674635104444825c7c43ed9afef8", height=2.7,
                                yaw=0, scan=dict(cut=0.03, rough=0.85), levels=(8000, 2500, 800), texture=2048),
    "Planter_Overgrown": model("planter", "planter_brutal", "bb5479d56cb849728eb3af77046571e6", height=0.75, yaw=0,
                               scan=dict(cut=0.12, rough=0.9), levels=(6000, 2000, 600)),
    # Bins.
    "LitterBasket_Slatted": model("litter_basket", "litter_green_raffey", "c5d23e21daef4fc2a62704149f5f9af6",
                                  height=0.95, yaw=0, levels=(3000, 1800, 1200)),
    "LitterBasket_Domed": model("litter_basket", "litter_city_tempus", "f336a10e46084212ab33de0ff811bd78",
                                height=1.05, yaw=0, levels=(3000, 1800, 1200)),
    "Dumpster_Teal": model("dumpster", "dumpster_weathered", "15e01b41d44f412a842cf393d4eb73ca", height=1.9, yaw=0),
    "Dumpster_Graffiti": model("dumpster", "dumpster_old", "5e5dbdc9bc25410792f8d25904ba674d", height=1.45, yaw=0),
    "Dumpster_Green": model("dumpster", "dumpster_yj", "989ea7f01b924859b3484ee27103e8d9", height=1.25, yaw=0,
                            names="^4Y$"),
    "Dumpster_Black": model("dumpster", "dumpster_yj", "989ea7f01b924859b3484ee27103e8d9", height=1.55, yaw=0,
                            names="^6Y$"),
    "WheeledBin_Black": model("wheeled_bin", "bin_garbage_dk", "9044ac8d545747e3959278fbe36fce8b", height=1.07,
                              yaw=0, levels=(3000, 1500, 1500)),
    "WheeledBin_Blue": model("wheeled_bin", "bin_longtail", "f61aeec14ff441abb0f6add5485a2e90", height=1.1, yaw=0,
                             names="^TrashCan_Blue$", levels=SMALL),
    "WheeledBin_Green": model("wheeled_bin", "bin_longtail", "f61aeec14ff441abb0f6add5485a2e90", height=1.1, yaw=0,
                              names="^TrashCan_Green$", levels=SMALL),
    # Sidewalk furniture.
    "Bench_Park": model("bench", "bench_rbg", "2ee2bc87756d4bf0932d83ab860ddb8f", height=0.8, yaw=0, levels=(1500, 800, 400)),
    "Bench_Park_Iron": model("bench", "bench_dutra", "84426d6537ac4cdc837d602ccabe7036", height=0.88, yaw=0, levels=(6000, 3000, 1800)),
    "Bench_Metal": model("bench", "bench_victorhugo", "8b60d8c189274a1cac07fa3f4b066e1f", height=0.85, yaw=0,
                         levels=(3000, 1000, 300)),
    "BikeRack_Wave": model("bike_rack", "bike_rack_sam", "bb71ca627c5c44aba68c610fbfa24cd2", height=0.85, yaw=0,
                           levels=(1500, 800, 400), texture=512),
    "BikeRack_Hoops": model("bike_rack", "bike_stand_plaggy", "597656d383f94bca8fa098905a126ee1", height=0.6, yaw=0,
                            levels=(3000, 1000, 300), texture=512),
    "Bollard_Iron": model("bollard", "bollard_fame", "9b9db79ae21c4e118423efae658e7fb7", height=1.0, yaw=0,
                          levels=(800, 300, 150), texture=512),
    "Bollard_Stone": model("bollard", "bollard_concrete_scan", "f475b7954bae4acdb00183171744aece", height=0.9, yaw=0,
                           levels=(800, 300, 100), texture=512),
    "ParkingMeter_A": model("parking_meter", "meter_archer", "a1932b57521c4aa1b0148d1e6ad6b7aa", height=1.45, yaw=0,
                            levels=SMALL, glass=False),
    "ParkingMeter_B": model("parking_meter", "meter_raffey", "cfaf0f457ca244e59c746ebdd6f3ad6c", height=1.45, yaw=0,
                            levels=SMALL, glass=False),
    # Construction.
    "SidewalkShed": model("sidewalk_shed", "scaffold_newyork", "a73967fe00f6418d838f8b57e69e7b43", height=3.7, yaw=0,
                          texture=2048),
    "Scaffolding_Planks": model("scaffolding", "scaffold_gunnar", "56c63eb16e5b479883cf3189932b38c9", height=3.8,
                                yaw=0, levels=LARGE, texture=2048),
    "Barrier_RoadClosed": model("barrier", "barrier_road_closed", "a991c728eedb4f11b675f47039512151", height=1.5,
                                yaw=0, levels=(1500, 600, 300), glass=False),
    "Barrier_Crowd": model("barrier", "barrier_fence_pt34", "cecaa44a38374162b79b0c8b4e64f987", height=1.1, yaw=0,
                           levels=SMALL, texture=512),
    "Barrier_Sawhorse": model("barrier", "barrier_collection", "bbc824137db540cabcccb0091fcd3222", height=1.0, yaw=90,
                              names="^WoodenBarrier$", levels=SMALL),
    "Barrier_Plastic": model("barrier", "barrier_cone_pack", "23c4dfca76a24bf0b21894847867af2a", height=0.9, yaw=0,
                             objects=[14], levels=SMALL),
    "Barrier_Jersey_Tagged": model("barrier", "barrier_jersey", "b52246c9611a42a99a03b425535a0237", height=0.81,
                                   yaw=90, levels=SMALL, note="carries a police department's lettering"),
    "TrafficCone_Worn": model("cone", "cone_worn", "1cbffb4169684e5a84ba186882bd55d7", height=0.7, yaw=0,
                              levels=(700, 250, 80), texture=512),
    "TrafficBarrel": model("traffic_barrel", "drum_levi", "64dd39c135584f169550d0e17b8f023f", height=1.0, yaw=0,
                           levels=(1000, 500, 250), texture=512),
    # Roofs.
    "WaterTower_Roof": model("water_tower", "wt_alshareef", "e5b70b26a4fc4c19a610497f6a925661", height=9.0, yaw=0,
                             levels=(15000, 6000, 2800), texture=2048),
    "RoofAC_Unit": model("roof_ac", "hvac_kubassa", "0bf1acaa6f1d4a9bb38cfc91fd115f9c", height=1.3, yaw=0,
                         drop="^Icosphere$"),
    "RoofAC_Condenser": model("roof_ac", "ac_industrial", "82797367c2b94fb1981e556577a3c898", height=1.0, yaw=0,
                              drop="^Icosphere$",
                              levels=(1500, 700, 400)),
    "RoofAC_Cooler": model("roof_ac", "ac_old", "dd16906812c243efb345fb9953cd084b", height=1.0, yaw=0,
                           levels=(5000, 2500, 1500)),
}
CHANGES = "scaled to real size; materials re-baked into one texture atlas; detail levels by decimation"


def import_model(name, model, force):
    """Runs the Blender import when needed; returns its report."""
    source = DOWNLOADS / "glb" / f"{model['source']}.glb"
    job = {"source": source.as_posix(), "name": name, "out": (WORK / "meshes").as_posix(), "work": WORK.as_posix(),
           "yaw": model.get("yaw", 0), "levels": list(model["levels"]), "texture": model.get("texture", 1024)}
    job.update({key: model[key] for key in IMPORT_KEYS if key in model})
    stamp = hashlib.sha1(json.dumps(job, sort_keys=True).encode()).hexdigest()
    report_path, stamp_path = WORK / f"{name}.json", WORK / f"{name}.stamp"
    fresh = (report_path.exists() and stamp_path.exists() and stamp_path.read_text() == stamp and
             report_path.stat().st_mtime >= source.stat().st_mtime)
    if force or not fresh:
        WORK.mkdir(parents=True, exist_ok=True)
        job_path = WORK / f"job_{name}.json"
        job_path.write_text(json.dumps(job, indent=1), encoding="utf-8")
        print(f"  Blender: importing {source.name}", flush=True)
        result = subprocess.run([str(vehicles.blender()), "--background", "--python",
                                 str(ROOT / "tools" / "blender" / "import_vehicle.py"), "--", str(job_path)],
                                capture_output=True, text=True, encoding="utf-8", errors="replace")
        if "IMPORTED" not in result.stdout:
            raise RuntimeError(f"Blender import failed\n{result.stdout[-1500:]}\n{result.stderr[-1500:]}")
        stamp_path.write_text(stamp)
    return json.loads(report_path.read_text(encoding="utf-8"))


def list_objects(source):
    """Prints a download's mesh objects with their parents (for `names`, `drop`, `cluster`)."""
    WORK.mkdir(parents=True, exist_ok=True)
    job_path = WORK / "job_list.json"
    job_path.write_text(json.dumps({"source": (DOWNLOADS / "glb" / f"{source}.glb").as_posix(), "name": "list",
                                    "out": (WORK / "meshes").as_posix(), "work": WORK.as_posix(),
                                    "names": "^no such object$"}), encoding="utf-8")
    result = subprocess.run([str(vehicles.blender()), "--background", "--python",
                             str(ROOT / "tools" / "blender" / "import_vehicle.py"), "--", str(job_path)],
                            capture_output=True, text=True, encoding="utf-8", errors="replace")
    line = next((l for l in result.stdout.splitlines() if l.startswith("OBJECTS ")), None)
    if line is None:
        raise SystemExit(f"{source}: nothing listed\n{result.stdout[-3000:]}\n{result.stderr[-2000:]}")
    for entry in json.loads(line[len("OBJECTS "):]):
        print("  " + entry.encode("ascii", "replace").decode())


def cook(name, maps, size):
    tool = apocalypse_props.tool("TextureCook")
    TEXTURES.mkdir(parents=True, exist_ok=True)
    jobs = [("Color", ["--usage", "color", maps["color"]]), ("Normal", ["--usage", "normal", maps["normal"]]),
            ("ORM", ["--orm", maps["ao"], maps["rough"], maps["metal"], "--toksvig", maps["normal"]])]
    out = {}
    newest = max(Path(p).stat().st_mtime for p in maps.values())
    for suffix, arguments in jobs:
        target = TEXTURES / f"{name}_{suffix}.ktx2"
        if not target.exists() or target.stat().st_mtime < newest:
            subprocess.run([str(tool), "--max-size", str(size), *arguments, str(target)], check=True,
                           stdout=subprocess.DEVNULL)
        out[suffix] = wa.asset_path(target)
    return out


def collider(centre, size):
    return (
        '      <components:PrimitiveObjectCollider PrimitiveObjectCollider.collisionEnabled="true" '
        'PrimitiveObjectCollider.shape="Box" PrimitiveObjectCollider.bendGrass="false">\n'
        '        <PrimitiveObjectCollider.center _arrayEncoding="spaceSeparatedNumbers">'
        f'{centre[0]:.4g} {centre[1]:.4g} {centre[2]:.4g}</PrimitiveObjectCollider.center>\n'
        '        <PrimitiveObjectCollider.size _arrayEncoding="spaceSeparatedNumbers">'
        f'{size[0]:.4g} {size[1]:.4g} {size[2]:.4g}</PrimitiveObjectCollider.size>\n'
        '      </components:PrimitiveObjectCollider>\n'
        '      <components:RigidBody RigidBody.bodyType="Static" RigidBody.mass="1" RigidBody.useGravity="false" '
        'RigidBody.friction="0.85" RigidBody.restitution="0" />')


def level_distances(size):
    """Where the second and third levels take over: by the object's largest side."""
    largest = max(size)
    return (round(min(max(6.0 * largest, 12.0), 60.0)), round(min(max(18.0 * largest, 36.0), 180.0)))


def changes(model):
    notes = []
    if any(key in model for key in ("names", "drop", "cluster", "objects", "crop")):
        notes.append("one object taken from the set")
    if "scan" in model:
        notes.append("ground and loose pieces removed; reduced, with the scan's colour and detail re-baked")
    notes.append(CHANGES)
    if model.get("note"):
        notes.append(model["note"])
    return "; ".join(notes)


def write_attribution(done):
    entries = vehicles.catalogue()
    lines = ["# Street furniture: third-party models and credits", "",
             "Written by `tools/apocalypse_street_models.py`; do not edit by hand. Models under CC BY must keep",
             "this credit wherever the game's credits are shown. Downloaded from the Objaverse mirror of Sketchfab",
             "(allenai/objaverse on Hugging Face).", "",
             "| Prefab | Title | Author | Licence | Page | Changes |", "|---|---|---|---|---|---|"]
    for name in done:
        model = MODELS[name]
        entry = entries[model["uid"]]
        licence, link = LICENCES[entry["lic"]]          # only the licences listed above are accepted
        lines.append(f"| `Prefabs/{name}.prefab` | {entry['name']} | {entry['user']} (Sketchfab) | "
                     f"[{licence}]({link}) | https://sketchfab.com/3d-models/{model['uid']} | {changes(model)} |")
    (STREET / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    # The downloads' own list.
    sources = DOWNLOADS / "sources.md"
    text = sources.read_text(encoding="utf-8")
    added = []
    for name in done:
        model = MODELS[name]
        entry = entries[model["uid"]]
        row = (f"| glb/{model['source']}.glb | {entry['name']} | {entry['user']} | {entry['lic']} | "
               f"https://sketchfab.com/3d-models/{model['uid']} |")
        if f"glb/{model['source']}.glb" not in text and row not in added:
            added.append(row)
    if added:
        sources.write_text(text.rstrip("\n") + "\n" + "\n".join(added) + "\n", encoding="utf-8", newline="\n")


# Models seen from far down an avenue: they carry an Impostor (baked by
# tools/bake_octahedral_impostors.py --all), which the road kit draws past an item's
# impostor distance.
IMPOSTORS = {"StreetLight_Cobra", "TrafficSignal_MastArm"}
# Small kit furniture: 64 px views.
SMALL_IMPOSTORS = {"LitterBasket_Slatted", "Sign_Stop", "Sign_StreetName", "Sign_Parking_A"}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="comma-separated prefab names")
    parser.add_argument("--force", action="store_true", help="run the Blender import again")
    parser.add_argument("--objects", metavar="SOURCE", help="list a download's mesh objects, and stop")
    args = parser.parse_args()
    if args.objects:
        list_objects(args.objects)
        return
    wanted = set(args.only.split(",")) if args.only else None
    for folder in (MESHES, MATERIALS, PREFABS):
        folder.mkdir(parents=True, exist_ok=True)
    glass = wa.write_material(MATERIALS / "street_glass_dusty.material", baseColor=[0.16, 0.17, 0.15], metallic=0.0,
                              roughness=0.22, baseColorAlpha=0.42, alphaMode="Blend", doubleSided=True,
                              useVertexColors=False, castsShadows=False, reflectionStrength=0.6)
    failed = []
    for name, model in MODELS.items():
        if wanted and name not in wanted:
            continue
        print(f"{name}:", flush=True)
        try:
            report = import_model(name, model, args.force)
        except RuntimeError as failure:          # the others still go through
            failed.append(name)
            print(f"  FAILED: {failure}".encode("ascii", "replace").decode(), flush=True)
            continue
        textures = cook(name, report["maps"], model.get("texture", 1024))
        material = wa.write_material(
            MATERIALS / f"{name}.material", baseColor=[1.0, 1.0, 1.0], baseColorTexture=textures["Color"],
            normalTexture=textures["Normal"], metallicRoughnessTexture=textures["ORM"],
            occlusionTexture=textures["ORM"], occlusionStrength=0.6, metallic=1.0, roughness=1.0, normalScale=1.0,
            useVertexColors=False, doubleSided=True, weathering=0.5)
        size = report["size"]
        low = report.get("low", [-size[0] / 2, 0.0, -size[2] / 2])
        high = report.get("high", [size[0] / 2, size[1], size[2] / 2])
        distances = level_distances(size)
        parts = []
        for part, counts in report["parts"].items():
            levels = []
            for level in range(len(counts)):
                mesh = MESHES / f"{name}_{part}_LOD{level}.mesh"
                shutil.copyfile(WORK / "meshes" / mesh.name, mesh)
                levels.append(wa.asset_path(mesh))
            parts.append(dict(name=part, mesh=levels[0], lods=levels[1:], lod1=distances[0], lod2=distances[1],
                              material=wa.engine_path(glass if part == "Glass" else material)))
        if model.get("collider", True) is None:      # walked into (a stair down): no box
            centre, box = (0.0, 0.0, 0.0), (0.0, 0.0, 0.0)
        elif "collider" in model:
            box = model["collider"]
            centre, box = (0.0, box[1] / 2, 0.0), box
        else:
            centre, box = [(a + b) / 2 for a, b in zip(low, high)], size
        _, distances = lod_policy.apply_parts(parts, max(size))      # levels and distances by the shared rule
        extra = collider(centre, box) if any(box) else ""
        if name in IMPOSTORS | SMALL_IMPOSTORS:
            extra += ("\n" if extra else "") + wa.solid_impostor_component(
                name, "Assets/Apocalypse/Street", view_size=64 if name in SMALL_IMPOSTORS else 128)
        wa.write_prefab(PREFABS / f"{name}.prefab", name, parts, extra)
        report.update(low=low, high=high, collider=list(box), distances=distances)
        (WORK / f"{name}.done.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
        print(f"  {size[0]:.2f} wide, {size[1]:.2f} high, {size[2]:.2f} deep; "
              + "; ".join(f"{part} {' / '.join(str(c) for c in counts)}" for part, counts in report["parts"].items())
              + " triangles", flush=True)
    # The catalogue and the credits cover every model whose prefab exists.
    pieces, done = {}, []
    for name, model in MODELS.items():
        record = WORK / f"{name}.done.json"
        if not ((PREFABS / f"{name}.prefab").exists() and record.exists()):
            continue
        report = json.loads(record.read_text(encoding="utf-8"))
        done.append(name)
        counts = [sum(levels[k] for levels in report["parts"].values()) for k in range(len(model["levels"]))]
        pieces.setdefault(model["category"], []).append({
            "prefab": wa.asset_path(PREFABS / f"{name}.prefab"), "name": name,
            "width": round(report["size"][0], 3), "height": round(report["size"][1], 3),
            "depth": round(report["size"][2], 3), "triangles": counts,
            # The bounds about the prefab's origin (x right, y up, z front): a pole's origin
            # is under its foot, so its arm makes these lopsided.
            "min": [round(v, 3) for v in report["low"]], "max": [round(v, 3) for v in report["high"]],
            "collider": [round(v, 3) for v in report["collider"]], "lod_distances": list(report["distances"]),
            **({"note": model["note"]} if model.get("note") else {})})
    (STREET / "pieces.json").write_text(json.dumps(pieces, indent=1) + "\n", encoding="utf-8", newline="\n")
    write_attribution(done)
    print(f"{len(done)} prefabs in {len(pieces)} categories: {(STREET / 'pieces.json').relative_to(ROOT)}; "
          f"credits: {(STREET / 'ATTRIBUTION.md').relative_to(ROOT)}")
    if failed:
        raise SystemExit("failed: " + ", ".join(failed))


if __name__ == "__main__":
    main()
