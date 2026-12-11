"""Interior furniture and fittings for the abandoned city's buildings (.claude/rules/modelling-assets.md,
.md/buildings_notes.md "Floor kits"): found models turned into
game-ready prefabs in the floor kits' prop frame, with draft floor kits that use them.

Sources: Poly Haven models (CC0; the glTF and its 1K maps, into .local/polyhaven/<id>/gltf)
and Sketchfab models under CC Attribution or CC0 (from the Objaverse mirror, into
.local/apocalypse/models/glb/int_<name>.glb; sources.md there lists them). For each row of
ASSETS this
  1. downloads the source when missing;
  2. runs tools/blender/interiors.py in Blender (headless): the model turned so its front
     faces +z, scaled to its real size (Sketchfab models; Poly Haven's are real size),
     its back on z = 0, centred on x, on the floor; reduced to the first level's triangle
     count; every material baked into one atlas; two further levels; native meshes
     (skipped while its outputs are newer than the source and the row is unchanged);
  3. cooks the baked maps to KTX2 (colour, normal, occlusion/roughness/metal mask) at the
     class's size;
  4. writes the material and the prefab (levels, a box collider, a static body) under
     Assets/Apocalypse/Interiors/<Set>/;
and then writes, under Assets/Apocalypse/Interiors:
  pieces.json       every prefab: set, category, size, triangles per level, anchor, paths;
  FloorKits/<Kit>/floorkit.json   draft floor kits in the schema of
                    Assets/Buildings/FloorKits (tools/building_kit.py), their props these
                    prefabs (see FLOOR_KITS for what the engine's assembler still lacks);
  ATTRIBUTION.md    title, author, licence and page of every source.

Classes (triangles per level, texture size):
  small    1200 /  400 / 100    512   clutter, lamps, small appliances
  chair    1800 /  600 / 150    512   swivel chairs, stools, plants (thin parts)
  large    2500 /  800 / 200   1024   furniture
  fixture  4000 / 1200 / 300   1024   fittings with fine detail (shelving, counters, carts)

Blender is required (the newest under C:/Program Files/Blender Foundation, or on PATH), and
the cook tools:  cmake --build build --config RelWithDebInfo --target TextureCook

Usage: python tools/apocalypse_interiors.py [--only name,...] [--set Housing,...] [--force]
       python tools/apocalypse_interiors.py --render [lineups|rooms]   (looks: .local/apocalypse/interiors/renders)
       python tools/apocalypse_interiors.py --kits                    (pieces.json, floor kits and credits only)
       python tools/apocalypse_interiors.py --floor-kits              (floor kits only, from pieces.json)
"""

import argparse
import gzip
import hashlib
import json
import math
import shutil
import struct
import subprocess
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lod_policy  # noqa: E402
import woodland_assets as wa  # noqa: E402
import apocalypse_interior_surfaces as interior_surfaces  # noqa: E402

ROOT = wa.ROOT
POLYHAVEN = ROOT / ".local" / "polyhaven"
DOWNLOADS = ROOT / ".local" / "apocalypse" / "models"
WORK = ROOT / ".local" / "apocalypse" / "interiors" / "work"
RENDERS = ROOT / ".local" / "apocalypse" / "interiors" / "renders"
INTERIORS = wa.ASSETS / "Apocalypse" / "Interiors"
SCRIPT = ROOT / "tools" / "blender" / "interiors.py"
AGENT = {"User-Agent": "asset-fetch/1.0"}
OBJAVERSE = "https://huggingface.co/datasets/allenai/objaverse/resolve/main/"
LICENCES = {"CC Attribution": ("CC BY 4.0", "https://creativecommons.org/licenses/by/4.0/"),
            "CC0 Public Domain": ("CC0 1.0", "https://creativecommons.org/publicdomain/zero/1.0/"),
            "CC0": ("CC0 1.0", "https://creativecommons.org/publicdomain/zero/1.0/")}
CLASSES = {
    # triangles per level, texture size
    "small": ((1200, 400, 100), 512),
    "chair": ((1800, 600, 150), 512),
    "large": ((2500, 800, 200), 1024),
    "fixture": ((4000, 1200, 300), 1024),
}
IMPORT_KEYS = ("names", "drop", "objects", "rotate", "crop", "glass", "cutout")


def row(name, set_, category, source, size, anchor, cls="large", yaw=180, **options):
    """One asset. source: "ph:<Poly Haven id>" or "sf:<download>:<Sketchfab uid>"; size: the
    real size it is scaled to, ("height" | "width" | "depth", metres), or None for the
    source's own scale; anchor: how it stands in a room ("back": its back to a wall,
    "free": free standing, "counter": on or against a counter, "wall": hung on a wall,
    "floor": lies on the floor); yaw: degrees about the vertical that turn the source's
    front to the prop frame's +z (Blender's +Y)."""
    return dict(name=name, set=set_, category=category, source=source, size=size, anchor=anchor, cls=cls, yaw=yaw,
                **options)


# Every asset: prefab name, set, category, source id, real size, anchor, class, options
# (yaw, and the importer's: names / drop / objects to take one thing out of a file,
# rotate, crop, glass, cutout; levels and texture override the class's; cluster: the
# further levels by vertex clustering). Sizes are those of the real object the model shows.
ASSETS = [
    # --- Housing ---------------------------------------------------------------------
    row("Sofa_Fabric", "Housing", "sofa", "ph:Sofa_01", None, "back"),
    row("Sofa_Leather_Old", "Housing", "sofa", "ph:sofa_03", None, "back"),
    row("Armchair_Classic", "Housing", "armchair", "ph:ArmChair_01", None, "back"),
    row("Armchair_Modern", "Housing", "armchair", "ph:modern_arm_chair_01", None, "back"),
    row("Armchair_Lounge", "Housing", "armchair", "ph:mid_century_lounge_chair", None, "back"),
    row("Ottoman", "Housing", "ottoman", "ph:Ottoman_01", None, "free", "small"),
    row("CoffeeTable_Wood", "Housing", "coffee_table", "ph:CoffeeTable_01", None, "free"),
    row("CoffeeTable_Modern", "Housing", "coffee_table", "ph:modern_coffee_table_01", None, "free", yaw=90),
    row("CoffeeTable_Round", "Housing", "coffee_table", "ph:coffee_table_round_01", None, "free"),
    row("LowTable_Rustic", "Housing", "coffee_table", "ph:WoodenTable_01", None, "free"),
    row("DiningTable_Plain", "Housing", "dining_table", "ph:dining_table", None, "free"),
    row("DiningTable_Painted", "Housing", "dining_table", "ph:painted_wooden_table", None, "free"),
    row("DiningTable_Round", "Housing", "dining_table", "ph:round_wooden_table_01", None, "free"),
    row("DiningChair_Wood", "Housing", "dining_chair", "ph:dining_chair_02", None, "free", "small"),
    row("DiningChair_Painted", "Housing", "dining_chair", "ph:painted_wooden_chair_01", None, "free", "small"),
    row("Chair_Green", "Housing", "dining_chair", "ph:GreenChair_01", None, "free", "small"),
    row("Stool_Wood", "Housing", "stool", "ph:wooden_stool_01", None, "free", "small"),
    row("Nightstand_Classic", "Housing", "nightstand", "ph:ClassicNightstand_01", None, "back", "small"),
    row("Nightstand_Painted", "Housing", "nightstand", "ph:painted_wooden_nightstand", None, "back", "small"),
    row("Chest_Drawers_Vintage", "Housing", "dresser", "ph:vintage_wooden_drawer_01", None, "back"),
    row("Cabinet_Painted", "Housing", "cabinet", "ph:painted_wooden_cabinet", None, "back"),
    row("SideTable", "Housing", "side_table", "ph:side_table_01", None, "back", "small"),
    row("Dresser_Drawers", "Housing", "dresser", "ph:drawer_cabinet", None, "back"),
    row("Cabinet_Vintage", "Housing", "cabinet", "ph:vintage_cabinet_01", None, "back"),
    row("Sideboard_Modern", "Housing", "sideboard", "ph:modern_wooden_cabinet", None, "back"),
    row("Console_Classic", "Housing", "console", "ph:ClassicConsole_01", None, "back"),
    row("Bookshelf_Worn", "Housing", "bookshelf", "ph:wooden_bookshelf_worn", None, "back"),
    row("DisplayShelves_Wood", "Housing", "bookshelf", "ph:wooden_display_shelves_01", None, "back", yaw=90),
    row("DayBed_Vintage", "Housing", "bed_single", "ph:vintage_day_bed", None, "back"),
    row("Television_CRT", "Housing", "television", "ph:Television_01", None, "counter", "small"),
    row("Television_Retro", "Housing", "television", "ph:television_02", None, "counter", "small"),
    row("Microwave_Vintage", "Housing", "microwave", "ph:vintage_microwave", ("width", 0.56), "counter", "small"),
    row("Stove_Electric", "Housing", "stove", "ph:electric_stove", None, "back"),
    row("Mirror_Ornate", "Housing", "mirror", "ph:ornate_mirror_01", None, "wall", "small"),
    row("CardboardBox_Open", "Housing", "clutter_box", "ph:cardboard_box_01", None, "free", "small"),
    row("Suitcase_Vintage", "Housing", "clutter", "ph:vintage_suitcase", None, "free", "small"),
    row("Books_Encyclopedia", "Housing", "clutter", "ph:book_encyclopedia_set_01", None, "counter", "small"),
    row("Pillows", "Housing", "clutter", "ph:throw_pillows_01", None, "counter", "small"),
    # --- Offices ---------------------------------------------------------------------
    row("Desk_Metal", "Offices", "desk_drawers", "ph:metal_office_desk", None, "free"),
    row("SchoolDesk", "Offices", "desk", "ph:SchoolDesk_01", None, "free", "small"),
    row("SchoolChair", "Offices", "chair_visitor", "ph:SchoolChair_01", None, "free", "small"),
    row("Shelves_SteelFrame_A", "Offices", "shelf_storage", "ph:steel_frame_shelves_01", ("height", 2.1), "back"),
    row("Shelves_SteelFrame_B", "Offices", "shelf_storage", "ph:steel_frame_shelves_03", None, "back"),
    row("Rack_Metal_Worn", "Offices", "shelf_storage", "ph:worn_metal_rack", None, "back"),
    row("WallClock", "Offices", "wall_clock", "ph:wall_clock", None, "wall", "small"),
    row("DeskLamp_Arm", "Offices", "desk_lamp", "ph:desk_lamp_arm_01", None, "counter", "small"),
    row("Laptop_Classic", "Offices", "computer", "ph:classic_laptop", None, "counter", "small"),
    row("Bench_Wood", "Offices", "bench", "ph:painted_wooden_bench", None, "back"),
    row("FireExtinguisher", "Offices", "fire_extinguisher", "ph:korean_fire_extinguisher_01", None, "wall", "small"),
    row("WetFloorSign", "Offices", "sign", "ph:WetFloorSign_01", None, "free", "small"),
    # --- Grocery ---------------------------------------------------------------------
    row("CashRegister", "Grocery", "register", "ph:CashRegister_01", None, "counter", "small"),
    row("Crate_Plastic_A", "Grocery", "crate", "ph:plastic_crate_01", None, "free", "small"),
    row("Crate_Plastic_B", "Grocery", "crate", "ph:plastic_crate_02", None, "free", "small"),
    row("FoodCans", "Grocery", "stock", "ph:russian_food_cans_01", None, "counter", "small"),
    row("FoodTins_LongLife", "Grocery", "stock", "ph:long_life_food", None, "counter", "small"),
    row("Chalkboard_Standing", "Grocery", "sign", "ph:standing_chalkboard_01", None, "free", "small"),
    # --- Business --------------------------------------------------------------------
    row("BarberChair", "Business", "barber_chair", "ph:BarberShopChair_01", None, "free"),
    row("CoffeeCart", "Business", "coffee_cart", "ph:CoffeeCart_01", None, "free", "fixture"),
    row("BarStool_Round", "Business", "bar_stool", "ph:bar_chair_round_01", None, "counter", "small"),
    row("Stool_Metal", "Business", "stool", "ph:metal_stool_01", None, "free", "small"),
    row("ToolChest_Metal", "Business", "tool_chest", "ph:metal_tool_chest", None, "back"),
    row("ToolCart", "Business", "tool_cart", "ph:tool_cart", None, "free"),
    row("StorageCart_Industrial", "Business", "cart", "ph:industrial_storage_cart", None, "free"),
    row("MedicalBox", "Business", "clutter", "ph:medical_box", None, "counter", "small"),
    # Housing: Sketchfab
    row("Fridge_Grey", "Housing", "refrigerator", "sf:fridge_grey:2071bda681b642218b6829b82e4fd93b", ("height", 1.7),
        "back"),
    row("Fridge_Old_White", "Housing", "refrigerator", "sf:fridge_old:68d69bbf7a454a09a2536ac0762532f3",
        ("height", 1.45), "back", "large", yaw=90),
    row("Fridge_White", "Housing", "refrigerator", "sf:fridge_white:5adb3486557b46eaab0e1ab643709a9c",
        ("height", 1.65), "back"),
    row("Fridge_Steel_FrenchDoor", "Housing", "refrigerator", "sf:fridge_french:ebe62ed6dd9b446a9c9b7d7d6a8086e7",
        ("height", 1.78), "back"),
    row("Bed_Double_Wood", "Housing", "bed_double", "sf:bed_double_floral:e7cbcb10bd2843cf97786ee8266a3ddc",
        ("width", 1.65), "back"),
    row("Bed_Single_Pine", "Housing", "bed_single", "sf:bed_single_sample:b547d81073b64d3e97200fd3ae9a74af",
        ("width", 0.98), "back"),
    row("Bed_Single_Plaid", "Housing", "bed_single", "sf:bed_single_plaid:81ada0e24e1647d8a0d6d0708a696f84",
        ("width", 1.0), "back"),
    row("Bed_Twin_Mattress", "Housing", "bed_single", "sf:bed_twin:88be8ad75f274c7b8da4a54fef3aaac9", ("width", 1.0),
        "back", "large", yaw=90),
    row("Bed_Metal_Frame", "Housing", "bed_single", "sf:bed_metal_mattress:9e5b6d391e2a43128d39449b2b66bce1",
        ("width", 0.92), "back", "large", yaw=90),
    row("Bed_Iron_Old", "Housing", "bed_single", "sf:hospital_bed0:f8c13a19e84343e7b644c19f7b9488d3", ("depth", 1.9),
        "back", "large", yaw=90),
    row("Bed_Metal_Stained", "Housing", "bed_single", "sf:bed_old_metal:6251708b41514ee6b4fec0e3955c4b69",
        ("width", 0.9), "back"),
    row("Mattress_Bare", "Housing", "mattress", "sf:mattress:c7e0c3672f314e29ae55f457e300d7cc", ("width", 0.95),
        "floor", "large", yaw=0),
    row("Toilet_Clean", "Housing", "toilet", "sf:toilet_clean:132a8ee2af3a40d39d270fbed3d3666c", ("depth", 0.7),
        "back"),
    row("Toilet_Dirty", "Housing", "toilet", "sf:toilet_dirty:389d5427a1f344c4aa4883ec5a6aaf05", ("depth", 0.72),
        "back", "large", yaw=-90),
    row("Toilet_Old", "Housing", "toilet", "sf:toilet_old:868beb5a0e6840d7a1d647a42a5e5a8c", ("depth", 0.72), "back"),
    row("Bathtub_Old", "Housing", "bathtub", "sf:bathtub_old:2f1706233a3248cf9a74586fc2e7120c", ("width", 1.6),
        "back", "large", yaw=90),
    row("Bathtub_Builtin", "Housing", "bathtub", "sf:bathtub_builtin:32bdf029c02f454397846763caa8037f",
        ("width", 1.6), "back"),
    row("Bathtub_Shower", "Housing", "bathtub", "sf:bath_shower:22e187363dd14bc3a3e1b4611830236a", ("height", 2.1),
        "back", "large", yaw=90),
    row("ShowerCabin", "Housing", "shower", "sf:shower_cabin:e2c6a8dd490e4e4398378e1f6c9121a8", ("height", 2.1),
        "back", "large", glass=True),
    row("Washer_Front", "Housing", "washing_machine", "sf:washer_whirl:0e0f28026fec40da8c0f1dfd7a8dd45f",
        ("height", 0.85), "back"),
    row("Washer_Old", "Housing", "washing_machine", "sf:washer_old:a27aa928a6664473a0ebfbe2c7f72b23",
        ("height", 0.85), "back", "large", yaw=-90),
    row("Kitchen_Unit_Oven", "Housing", "kitchen_counter", "sf:kitchen_small:e783d6d64f8c453ab534bdde715b210d",
        ("width", 1.8), "back", "fixture"),
    row("Kitchen_SinkCabinet", "Housing", "kitchen_counter", "sf:kitchen_sinkcab:a6792027730c4ac6bf13accc31f717f8",
        ("width", 0.9), "back"),
    row("Kitchen_Wall_Sink", "Housing", "kitchen_counter", "sf:kitchen_cabinet13:bc547563aace4159bb24a5ddb30823d9",
        ("height", 2.1), "back", "fixture"),
    row("Stove_Gas_Rusty", "Housing", "stove", "sf:stove_gas_old:056ccf898f9e49acb6e3e370deabf184", ("height", 0.9),
        "back"),
    row("Stove_Gas_Black", "Housing", "stove", "sf:stove_gas_old2:d98dd28d47424d7aaedfd33685af0427", ("width", 0.76),
        "back"),
    row("Wardrobe_Dark", "Housing", "wardrobe", "sf:wardrobe_dark:e48bb01993c7464ea09a02465c87d25d", ("height", 2.0),
        "back"),
    row("Wardrobe_Wood", "Housing", "wardrobe", "sf:wardrobe_wood:bc15229716ac48b6865d4f80c78b1f6f", ("height", 2.1),
        "back"),
    row("Wardrobe_Mahogany", "Housing", "wardrobe", "sf:wardrobe_wood3:8d2a40bb2f3940d3a8d050391327a2de",
        ("height", 1.9), "back", "large", yaw=0),
    row("Wardrobe_White", "Housing", "wardrobe", "sf:wardrobe_white:47270ac8a40c4af8bb55d076b159122a",
        ("height", 1.95), "back"),
    row("Wardrobe_Antique", "Housing", "wardrobe", "sf:wardrobe_antique:a3c221e5504d40a8ba019f8f1bf5ab0e",
        ("height", 1.9), "back"),
    row("Dresser_Oak", "Housing", "dresser", "sf:dresser_light:25134a84c07e420b93cae181731fd7a0", ("width", 1.4),
        "back"),
    row("Dresser_Worn", "Housing", "dresser", "sf:dresser_postapoc:f307352dc4a54b669f9d9cd3c93115c2",
        ("height", 0.85), "back"),
    row("Dresser_White", "Housing", "dresser", "sf:dresser_8:15562ed7b1d24a7a842d971f6555216e", ("width", 1.6),
        "back", "large", yaw=90),
    row("Sink_Vanity_Wood", "Housing", "bathroom_sink", "sf:sink_cabinet:e5cf10304ffb4c11bc7841b584ccd706",
        ("height", 0.88), "back"),
    row("Sink_Vanity_White", "Housing", "bathroom_sink", "sf:sink_pedestal_cab:e7c2bddaebe94dd0a28fd89981de5195",
        ("width", 0.6), "back"),
    row("Sink_Vanity_Drawers", "Housing", "bathroom_sink", "sf:sink_cabinet_a:3d4824436000452f9d31f5a77fa43e0b",
        ("width", 0.8), "back"),
    row("Sofa_Grey", "Housing", "sofa", "sf:sofa_light:80edec2de8c04a4fb335a48b550a2336", ("width", 2.2), "back"),
    row("Sofa_Leather_Brown", "Housing", "sofa", "sf:couch_old:443d9bb95e944afe8ebc4ff489e2886c", ("width", 1.9),
        "back"),
    row("Sofa_Leather_Worn", "Housing", "sofa", "sf:sofa_old_leather:3fe7ed15c42e48b8820792e8cef64f93",
        ("width", 1.8), "back"),
    row("Armchair_Leather", "Housing", "armchair", "sf:sofa_single:60e77ca11d414831a2c9b4e934021ec9", ("width", 0.95),
        "back"),
    row("FloorLamp_Pleated", "Housing", "floor_lamp", "sf:floor_lamp:1ea7bb08894243f5b1f1200ee35fb40a",
        ("height", 1.6), "free", "small"),
    row("FloorLamp_Torchiere", "Housing", "floor_lamp", "sf:floor_lamp_torch:0143e8771329468aa3a37746bbe7d62a",
        ("height", 1.8), "free", "small", names="StandingLamp1"),
    row("FloorLamp_Iron", "Housing", "floor_lamp", "sf:floor_lamp_17:0751b0e2de4c42ba9b74fa371ea6eb4a",
        ("height", 1.6), "free", "small"),
    row("Rug_Tabriz", "Housing", "rug", "sf:rug_tabriz:0ce2fc1e54724cb79cbb08ab2182760a", ("width", 2.9), "floor",
        "small", texture=1024),
    row("Rug_Qashqai", "Housing", "rug", "sf:rug_qashqai:fa968bf5d57a4265bedb233293870dc2", ("width", 2.45), "floor",
        "small", texture=1024),
    row("Rug_Donegal", "Housing", "rug", "sf:rug_donegal:74f230202c9c4d64aabc4a22624ab815", ("width", 2.4), "floor",
        "small", texture=1024),
    row("TVStand_Retro", "Housing", "tv_stand", "sf:tv_stand_retro:cdfffbaf58ea4779893266811cf1a124", ("width", 1.6),
        "back"),
    row("Television_Wood", "Housing", "television", "sf:tv_old:86c2567eddd0460cb3127be05cc66450", ("width", 0.62),
        "counter", "small"),
    row("Bookcase_Books", "Housing", "bookshelf", "sf:bookcase_books:1aec9a9fbc9e490d9431afb98c89e062",
        ("height", 1.9), "back"),
    row("DiningSet_Checkered", "Housing", "dining_set", "sf:dining_set:5847113c458f4a2483aedd663376c7de",
        ("height", 1.0), "free", "fixture", yaw=90),
    row("Bin_Pedal", "Housing", "wastebasket", "sf:bin_pedal:d4bed4900def46e7b2f098b0a9ec6209", ("height", 0.45),
        "free", "small"),
    row("PaperCardboard_Pile", "Housing", "clutter", "sf:paper_cardboard:72a4804f8a4d4de18e59abb60b81c54f",
        ("width", 1.6), "floor", "large", names="Object_2"),
    # Offices: Sketchfab
    row("Chair_Office_Leather", "Offices", "chair_office", "sf:chair_office_modern:675f34f7304e4d92812a41e9750539aa",
        ("height", 1.0), "free", "chair"),
    row("Chair_Office_Grey", "Offices", "chair_office", "sf:chair_office_grey:b228a29fa84544c2be501c295653ffe7",
        ("height", 1.0), "free", "chair"),
    row("Chair_Office_Worn", "Offices", "chair_office", "sf:chair_office_used:29c10eb4b62e464caae5d62ac7dd19f8",
        ("height", 0.98), "free", "chair", yaw=90),
    row("Chair_Visitor_Blue", "Offices", "chair_visitor", "sf:chair_conference:d1efe442fb95425c8cef9faf2e0ff187",
        ("height", 0.82), "free", "chair", names="_chair_0$"),
    row("Filing_Rusty", "Offices", "filing_cabinet", "sf:filing_rusty:619484b78fbe449ea5c0cdb68e8f2bd6",
        ("height", 1.32), "back"),
    row("Filing_Grey", "Offices", "filing_cabinet", "sf:filing_4:f0742791a0ea432db1f432c24de83867", ("height", 1.32),
        "back"),
    row("Filing_Dark", "Offices", "filing_cabinet", "sf:filing_closed:2a542407ee1e4c9d94d466777082c89a",
        ("height", 1.32), "back"),
    row("Filing_Open", "Offices", "filing_cabinet", "sf:filing_5:e7fec8b453ef4105ace383dde017485c", ("height", 1.0),
        "back", "large", yaw=90),
    row("Cabinet_Steel", "Offices", "cabinet", "sf:cabinet_metal:d16736e243904210b938590a42c8ea88", ("height", 1.8),
        "back", "large", drop="Icosphere"),
    row("Desk_Metal_Old", "Offices", "desk_drawers", "sf:desk_metal_old:92a14c8d231b4812bc7b97d03da6ddd9",
        ("height", 0.76), "free", "large", yaw=90),
    row("Desk_Steel_Blue", "Offices", "desk_drawers", "sf:desk_blue:6378e0c1ca9a4a4aa2ed638419eb6fde",
        ("height", 0.75), "free"),
    row("Desk_Wood_Drawers", "Offices", "desk_drawers", "sf:desk_wood_drawers:bf2f5c812068489c92188cde9932ef0d",
        ("width", 1.4), "free"),
    row("Desk_Plain", "Offices", "desk", "sf:desk_140:9262f311271c4c4390341e526d3fe103", ("width", 1.4), "free"),
    row("Reception_Curved", "Offices", "reception_desk", "sf:reception_curved:d23cfdf8128345d7b886ebb9affad2e8",
        ("height", 1.05), "free", "large", yaw=-90),
    row("Reception_White", "Offices", "reception_desk", "sf:reception_logo:042944a01116450193ee3b037038f81f",
        ("width", 2.0), "free", "large", yaw=-90),
    row("Cubicle_L", "Offices", "cubicle", "sf:cubicle_v2:7c176cd6bdec4a9ea5eafdb915b502c3", ("height", 1.5), "free",
        "fixture"),
    row("Cubicle_Partition", "Offices", "cubicle_partition", "sf:cubicle_362:01949b54397b49e890c236a1c8f0f983",
        ("height", 1.5), "free", "large", yaw=0),
    row("Partition_Screen", "Offices", "cubicle_partition", "sf:partition_5:0f244a4985134d38ae4dec414499ccee",
        ("height", 1.8), "free", "small"),
    row("Computer_Flat", "Offices", "computer", "sf:computer_desktop:561abc2fc95941609fc7bc6f232895c2",
        ("width", 0.56), "counter", "small"),
    row("Computer_Tower_Set", "Offices", "computer", "sf:computer_set25:072e7111ef104bc4a62bd66dc9edf42d",
        ("width", 0.95), "counter", "large", drop="klaviatura_B", yaw=-90),
    row("Computer_CRT", "Offices", "computer", "sf:computer_crt:e6332b415ccd4a61acdff22b4636ce16", ("width", 0.46),
        "counter"),
    row("Computer_Tower", "Offices", "computer", "sf:pc_office_tower:69188a48a0b04b18aa015719b0551eaa",
        ("height", 0.43), "free", "small", yaw=0),
    row("Copier", "Offices", "copier", "sf:copier_mfp:d55f6fca7c3d45c883bbff770672970d", ("height", 1.15), "back"),
    row("WaterCooler", "Offices", "water_cooler", "sf:water_cooler:4b88c4c4e94c497ca39f831f374e89fc",
        ("height", 1.35), "back", "chair"),
    row("Whiteboard_Mobile", "Offices", "whiteboard", "sf:whiteboard_wheels:999f7b6bb4a44a6e933aeb59e68c38ef",
        ("height", 1.9), "free", "small", texture=1024, yaw=90),
    row("Whiteboard_Wall", "Offices", "whiteboard", "sf:whiteboard_written:d0b05bd140734a799666f0a29e1fe1bb",
        ("width", 1.8), "wall", "small", texture=1024),
    row("MeetingTable_Long", "Offices", "meeting_table", "sf:conf_table_rec:1ba845e95a964809a9437c2a92ac59ab",
        ("height", 0.74), "free"),
    row("MeetingTable_Oval", "Offices", "meeting_table", "sf:conf_table_2000:ddd26ed5df3246d8bc842310fbb812be",
        ("width", 2.0), "free"),
    row("Locker_Blue_Triple", "Offices", "locker", "sf:locker_blue:41f55ae53fca41c3b861cebe5244b5dd", ("height", 1.8),
        "back", "large", crop=dict(low=[0.38, 0, 0], high=[1, 1, 1])),
    row("Locker_Numbered", "Offices", "locker", "sf:locker_10:6ab96c76558f43a3b0e1442bc0065f68", ("height", 1.8),
        "back"),
    row("Locker_Orange", "Offices", "locker", "sf:locker_steel:7a3386def79e4c728f077907a9a27a71", ("height", 1.8),
        "back"),
    row("Bench_Slat", "Offices", "bench", "sf:bench_locker:14a60c19ae654f7aaf75902fb6363029", ("height", 0.45),
        "back", "small"),
    row("Plant_Tall_White", "Offices", "plant", "sf:plant_tall:9d67ee5efd7e414ebf81a3dcc6bf7ada", ("height", 1.2),
        "free", "chair", cutout=True),
    row("Plant_Red_Pot", "Offices", "plant", "sf:plant_13:1a68fc8877b847c6834ea29a7e65de7a", ("height", 1.0), "free",
        "chair", cutout=True),
    row("Plant_Clay_Pot", "Offices", "plant", "sf:plant_7:9c6eccd1a8eb434981317bf3e66ec2bb", ("height", 0.75), "free",
        "small", cutout=True),
    # Grocery: Sketchfab
    row("Gondola_Single", "Grocery", "shelf_gondola", "sf:gondola_etagere:ef66dd1df6884157ad19f58c73de389a",
        ("height", 1.9), "back", "fixture", yaw=0),
    row("Gondola_Dirty", "Grocery", "shelf_gondola", "sf:gondola_dirty:861f6f8ce49046bc9c0dfd5b3db3ccc8",
        ("height", 1.5), "free", "fixture", yaw=90),
    row("Gondola_Green", "Grocery", "shelf_gondola", "sf:shelves_store3:8406794ee19b4af49e0ccc02d1132915",
        ("height", 1.4), "free", "fixture", yaw=90, names="grocery_shelf_001$"),
    row("Gondola_Pegboard", "Grocery", "shelf_gondola", "sf:shelves_modular:ae4e079225ee4982b61b048ea4c1081a",
        ("height", 1.66), "back", "fixture", names="shelf_Base_Expo004"),
    row("Shelving_Stocked", "Grocery", "shelf_stocked", "sf:shelves_stocked:4aeb9d62cde942a9804172af11321d2c",
        ("height", 2.0), "back", "fixture"),
    row("Shelf_Stocked_Jars", "Grocery", "shelf_stocked", "sf:shelf_convenience:15db5f6f195c4995898af1b0ce431f80",
        ("height", 1.8), "back", "fixture"),
    row("Fridge_Showcase", "Grocery", "fridge_display", "sf:showcase_fridge:9079bf17aacf4570a0c2b2587104c5ab",
        ("height", 2.0), "back", "fixture", glass=True),
    row("Fridge_OpenChiller", "Grocery", "fridge_display", "sf:display_case_green:2b777f898a3d4ee9bf124390f0440b31",
        ("height", 1.95), "back", "fixture", yaw=90),
    row("Fridge_GlassDoor_Double", "Grocery", "fridge_glass_door",
        "sf:cooler_double_door:e90f4bad0b6f45a7894147ab6d61f7f2", ("height", 2.0), "back", "fixture", glass=True),
    row("Deli_Display", "Grocery", "display_case", "sf:deli_display:867570f94d654385bb9750248849892b",
        ("height", 1.3), "free", "fixture", cutout=True),
    row("Deli_Display_Worn", "Grocery", "display_case", "sf:display_deli_dirty:e15d0e48656f4bd8a0efe7fedffd24b4",
        ("height", 1.25), "free", "fixture"),
    row("Freezer_Island_Worn", "Grocery", "freezer_chest", "sf:freezer_retro:02db5309fbb24c3888841b483c85f485",
        ("height", 0.85), "free"),
    row("Freezer_Chest", "Grocery", "freezer_chest", "sf:freezer_market:93231b2844174815b02705cde27f2abf",
        ("height", 0.88), "free", "large", yaw=90),
    row("Freezer_Ice", "Grocery", "freezer_chest", "sf:freezer_ice:ef3e64b3f227470495fc836f1ff451e8", ("height", 1.6),
        "back"),
    row("Checkout_Double", "Grocery", "checkout", "sf:checkout_supermarket:e750d80c13be46dca46d1eb8412770b3",
        ("height", 1.6), "free", "fixture", levels=(16000, 4000, 900), cluster=True),
    row("Cart_Shopping", "Grocery", "shopping_cart", "sf:cart_shopping:b96f896453b240ae804d0399f1faf027",
        ("height", 1.0), "free", "fixture", levels=(2400, 1500, 700)),
    row("Basket_Rolling", "Grocery", "hand_basket", "sf:basket_rolling:760c06d6a8224eed895d55dfefed8f05", None,
        "free", "fixture"),
    row("Pallet_Boxes", "Grocery", "pallet", "sf:pallet_boxes:8e6f2678753c4f4c9b20f273ce2872ba", ("width", 1.2),
        "free", "small", texture=1024),
    row("Pallet_Box_Single", "Grocery", "pallet", "sf:pallet_box:8d371a0afc9e40bf9f71f3b506c4d7f4", ("width", 1.2),
        "free", "small", texture=1024, yaw=90),
    row("Crate_Pears", "Grocery", "produce_crate", "sf:crate_pears:f4c3ab39ce8b429082a6f0f598e6b2cf", ("width", 0.5),
        "free", "small"),
    row("Crate_Peppers", "Grocery", "produce_crate", "sf:crate_pepper:690b5725419e4b05938f9a00ce818e78",
        ("width", 0.5), "free", "small"),
    row("Crates_Plastic_Blue", "Grocery", "crate", "sf:crate_plastic:7be25030234349508f50e43f1a41abfb",
        ("height", 0.7), "free", "small"),
    row("Crate_Wood_Worn", "Grocery", "produce_crate", "sf:crates_veg:3cd5e9c8e7e4438db89169445afd7ccd",
        ("width", 0.5), "free", "small"),
    row("ProduceCrates_Pile", "Grocery", "produce_stand", "sf:fruit_seller:3020e2e3f8b442c6b34cc93a1d8a51e3",
        ("width", 2.4), "back"),
    row("ProduceTable", "Grocery", "produce_stand", "sf:display_table_case:41a8f8d7c1a04ee5a0d90b4a82535351",
        ("width", 1.5), "free"),
    row("AntiTheftGate", "Grocery", "gate", "sf:antitheft_gate:b8ea867a4f1c474c9b05eade3310b118", ("height", 1.55),
        "free", "small"),
    # Business: Sketchfab
    row("Diner_Booth_Red", "Business", "diner_booth", "sf:diner_booth_table:2f1e2720bfc3478a9378012d6f882197",
        ("depth", 1.1), "back"),
    row("Diner_Booth_Striped", "Business", "diner_booth", "sf:diner_booth:00110b996d944a658db8f24c6ccf36ec",
        ("depth", 1.1), "back"),
    row("Diner_Booth_Worn", "Business", "diner_booth", "sf:diner_booth4:c976b6f9406d4fc0af94a4fb60270ed6",
        ("height", 1.05), "back"),
    row("Diner_Seat", "Business", "diner_seat", "sf:diner_seat:5c66f61e9e5d45f6b0fc2a71b5c9dbcf", ("height", 1.05),
        "back", "large", yaw=-90),
    row("Table_Pedestal", "Business", "restaurant_table", "sf:table_pedestal:ebe332e891cc485eb79f15c6f49ab261",
        ("height", 0.75), "free", "small"),
    row("Table_HighTop", "Business", "restaurant_table", "sf:table_hightop:e49e5780b5724c4d9dc747b6f0b0ad0e",
        ("height", 1.05), "free", "small"),
    row("Table_Trestle_White", "Business", "restaurant_table", "sf:table_mainstreet:6948a41b1dd449b891bc45179c713617",
        ("height", 0.75), "free", "small"),
    row("BarStool_Chrome", "Business", "bar_stool", "sf:stool_chrome:aaf556f40f634719bc80a331d2799e4f",
        ("height", 0.76), "counter", "chair"),
    row("BarStool_Diner", "Business", "bar_stool", "sf:stool_diner:319fcb56afe845caae5464b129c99633", ("height", 0.7),
        "counter", "chair"),
    row("BarStool_Wood", "Business", "bar_stool", "sf:stool_wood:518fe01989904bf48a4a04980bc578af", ("height", 0.76),
        "counter", "small"),
    row("Bar_Counter_Pub", "Business", "bar_counter", "sf:pub_counter:e3fe5390541649a0bb4dee299e3b07e7",
        ("height", 1.1), "free", "fixture", yaw=0),
    row("Bar_Counter_Panel", "Business", "bar_counter", "sf:bar_counter:1bf163160fa34a2bac8c9c6218675478",
        ("height", 1.1), "free"),
    row("Bar_BackShelf", "Business", "bar_back_shelf", "sf:pub_backshelf:38e46e2adbab4542a4af0bd922a2bd83",
        ("height", 2.2), "back", "large", yaw=0),
    row("Counter_Rustic", "Business", "counter", "sf:counter_top:76e0d92cd8fd489d9b097e243326591e", ("height", 0.95),
        "free", "small", texture=1024),
    row("Counter_Rustic_Hatch", "Business", "counter", "sf:counter_hatch:cab7ddf5f4914f6ab9c72e9716c43c15",
        ("height", 0.95), "free", "small", texture=1024),
    row("Counter_Display_Marble", "Business", "display_counter",
        "sf:display_glass_counter:af12adc1ee524aefabd58cb0b3c4a953", ("height", 1.0), "free"),
    row("Display_Bakery", "Business", "display_case", "sf:display_bakery:50e0f0f7e37b4a80a6b809a8831835c2",
        ("height", 1.2), "free", "large", glass=True),
    row("Range_Commercial_Rusted", "Business", "kitchen_range",
        "sf:range_big_rusted:dd490f0219074655a8b08a97452b8b28", ("width", 1.5), "back", "large", yaw=0),
    row("Bank_Counter", "Business", "teller_counter", "sf:desk_bank_teller:a5c7f6dfcea747c38f59ba7746d06209",
        ("height", 1.0), "free"),
    row("ATM_Grey", "Business", "atm", "sf:atm_1:22ca75eb5e0d4ee0a02c5b5100a55006", ("height", 1.6), "back"),
    row("ATM_Black", "Business", "atm", "sf:atm_6:b90a744d75e54dc194c592200a8d56f6", ("height", 1.6), "back"),
    row("Vending_Snack", "Business", "vending_machine", "sf:vending_90s:94c002a46f7f4ac498b294e69e4e62cf",
        ("height", 1.83), "back", "large", cutout=True),
    row("Vending_Coffee", "Business", "vending_machine", "sf:vending_coffee:eb605bea59574e43a6abc4109798d36d",
        ("height", 1.75), "back"),
    row("Vending_Dark", "Business", "vending_machine", "sf:vending_dark:fb0516c9c6954e5dbeb420aaa48059c0",
        ("height", 1.83), "back", "large", yaw=0),
    row("Vending_ColdDrinks", "Business", "vending_machine", "sf:vending_cold:c217b91b31874729af7bbac5524c4b64",
        ("height", 1.83), "back", "large", yaw=-90),
    row("Washer_TopLoad_80s", "Business", "laundry_washer", "sf:washer_top80:0c08beede3244763a0553ce50ecbc128",
        ("height", 1.08), "back", "large", yaw=90),
    row("Washer_TopLoad", "Business", "laundry_washer", "sf:washer_top:75879a749a554ec4803082bdcc1af670",
        ("height", 1.08), "back"),
    row("Dryer_Front", "Business", "laundry_dryer", "sf:washer_dryer:8358b47f171d43e98f473083ce55b36e",
        ("height", 0.85), "back", "large", yaw=90),
    row("ClothesRack", "Business", "clothes_rack", "sf:clothes_rack:f797e187b19c45e89c87ce8826421f90",
        ("height", 1.6), "free", "small"),
    row("Mannequin_Torso", "Business", "mannequin", "sf:mannequin_store_b:4862c3f975244d1c98dba46c4ff2df4c",
        ("height", 1.6), "free", "chair"),
    row("DressForm", "Business", "mannequin", "sf:dress_form:edce03ca9ee8410b8e0485504597389b", ("height", 1.6),
        "free", "chair"),
    row("Workbench_Pegboard", "Business", "workbench", "sf:workbench_pegboard:9634d6a81a494925a909512c8048f446",
        ("height", 1.75), "back", "fixture"),
    row("Workbench_Old", "Business", "workbench", "sf:workbench_old:9fbc30ba31a546fe9370e6de2dcc0707",
        ("height", 1.9), "back", "fixture", yaw=90),
    row("Workbench_Wood", "Business", "folding_table", "sf:workbench_570:b43527005e6b4ae1b3e83663688a7531",
        ("height", 0.85), "free", "small", texture=1024, yaw=90),
    row("Shelving_Metal_Empty", "Business", "shelf_store", "sf:shelf_empty_metal:e0298fb40d2947999f7341083ec2f06e",
        ("height", 1.8), "back"),
    row("Shelf_Factory", "Business", "shelf_store", "sf:shelf_factory:0d486c9016424c6e8688777a013e8205",
        ("height", 2.0), "back"),
    row("Cabinet_Glass_Lab", "Business", "medical_cabinet", "sf:cabinet_lab:6c5d3bde09dd4f55ad973d8429441190",
        ("height", 1.8), "back", "large", glass=True),
    row("Cabinet_Medical", "Business", "medical_cabinet", "sf:medical_cabinet:3c200586e8604d8e974915b19f5f0b02",
        ("height", 1.8), "back", "large", glass=True),
    row("HospitalBed", "Business", "exam_bed", "sf:hospital_bed25:96533ccd19084992959df08ec06424aa", ("width", 0.95),
        "back", "large", yaw=90),
    row("HospitalBed_Iron", "Business", "exam_bed", "sf:hospital_bed2:f2b3a71f48d040069fb144f76a1180d9",
        ("depth", 1.95), "back", "large", yaw=90),
    row("Stretcher", "Business", "exam_bed", "sf:stretcher:a74239ec0dfe454a906c339071855d87", ("width", 1.9), "back",
        "large", yaw=0),
    row("ExamTable", "Business", "exam_bed", "sf:exam_table:e3544806eddf4c83867d0a32fd7090e3", ("width", 1.9), "back",
        "small", yaw=90),
    row("Medicines", "Business", "clutter", "sf:pharmacy_medicines:1c9c9d66258a4ee9a0ec0cb2f4a164fa", ("width", 0.4),
        "counter", "small"),
]

# The draft floor kits (FloorKits/<Kit>/floorkit.json), in building_kit.FLOOR_KITS' form:
# corridor kits: room types with props (prop, anchor, along); open kits: items (prop, at,
# offset or spacing). The props are prefab names of ASSETS. What the engine's assembler
# (BuildingAssembler.cpp, LoadBuildingFloorKit; BuildingAssembly::Build) still needs for
# them is in write_floor_kits' docstring.
FLOOR_KITS = {
    # --- furnished versions of the base kits ---------------------------------------------
    "Apartments": {
        "name": "Apartments (furnished)", "use": "residential", "layout": "corridor",
        "corridor": 1.5, "roomWidth": 3.8, "roomDepth": 6.5, "minDepth": 2.4,
        "rooms": [
            {"name": "Bedroom", "weight": 3, "minWidth": 2.9, "minDepth": 3.0,
             "props": [("Bed_Double_Wood", "back", 0.5), ("Nightstand_Classic", "back", 0.04),
                       ("Wardrobe_Wood", "left", 0.35), ("Dresser_Oak", "front", 0.8),
                       ("FloorLamp_Pleated", "back", 0.98)]},
            {"name": "Small bedroom", "weight": 2, "minWidth": 2.2, "minDepth": 2.8,
             "props": [("Bed_Single_Pine", "back", 0.15), ("Nightstand_Painted", "back", 0.75),
                       ("Wardrobe_White", "left", 0.2), ("Chest_Drawers_Vintage", "right", 0.3)]},
            {"name": "Bedroom, stripped", "weight": 1, "minWidth": 2.2, "minDepth": 2.6,
             "props": [("Bed_Metal_Stained", "back", 0.3), ("Dresser_Worn", "left", 0.4),
                       ("PaperCardboard_Pile", "front", 0.8), ("Mattress_Bare", "right", 0.6)]},
            {"name": "Living room", "weight": 3, "minWidth": 3.0, "minDepth": 3.2,
             "props": [("Sofa_Grey", "back", 0.5), ("CoffeeTable_Wood", "centre", 0.5), ("TVSet_Retro", "front", 0.7),
                       ("Armchair_Classic", "right", 0.5), ("Bookcase_Books", "left", 0.7),
                       ("FloorLamp_Iron", "back", 0.98)]},
            {"name": "Living room, leather", "weight": 2, "minWidth": 2.8, "minDepth": 3.0,
             "props": [("Sofa_Leather_Worn", "back", 0.5), ("CoffeeTable_Round", "centre", 0.5),
                       ("Console_Classic", "front", 0.7), ("Armchair_Leather", "left", 0.5),
                       ("Bookshelf_Worn", "right", 0.6)]},
            {"name": "Kitchen", "weight": 2, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("Kitchen_Wall_Sink", "back", 0.0), ("Fridge_Grey", "back", 1.0),
                       ("Stove_Gas_Rusty", "left", 0.7),
                       ("DiningSet_Cloth", "centre", 0.5)]},
            {"name": "Kitchenette", "weight": 2, "minWidth": 2.2, "minDepth": 2.4,
             "props": [("Kitchen_Unit_Oven", "back", 0.0), ("Fridge_Old_White", "back", 1.0),
                       ("DiningSet_Small", "centre", 0.5), ("Bin_Pedal", "left", 0.9)]},
            {"name": "Bathroom", "weight": 2, "minWidth": 1.8, "minDepth": 2.0,
             "props": [("Bathtub_Builtin", "back", 0.5), ("Toilet_Clean", "left", 0.35),
                       ("Sink_Vanity_White", "right", 0.35), ("Washer_Front", "front", 0.9)]},
            {"name": "Bathroom, worn", "weight": 1, "minWidth": 1.6, "minDepth": 2.0,
             "props": [("ShowerCabin", "back", 0.0), ("Toilet_Dirty", "left", 0.3),
                       ("Sink_Vanity_Wood", "right", 0.3)]},
        ],
        # Elevators beside the stair door where the core is a tower's (a walk-up's is too narrow).
        "items": [("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0))],
    },
    "Offices": {
        "name": "Offices (furnished)", "use": "office", "layout": "corridor",
        "corridor": 1.8, "roomWidth": 4.2, "roomDepth": 7.0, "minDepth": 2.6,
        "rooms": [
            {"name": "Office", "weight": 4, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("DeskSet_Steel", "back", 0.5), ("Bookshelf_Worn", "left", 0.3), ("Filing_Grey", "front", 0.9),
                       ("Plant_Tall_White", "right", 0.9), ("Chair_Visitor_Blue", "right", 0.3)]},
            {"name": "Office, old", "weight": 2, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("DeskSet_Metal", "back", 0.5), ("Filing_Rusty", "left", 0.2), ("Filing_Dark", "left", 0.45),
                       ("Cabinet_Steel", "front", 0.85), ("PaperCardboard_Pile", "right", 0.8)]},
            {"name": "Meeting room", "weight": 2, "minWidth": 3.6, "minDepth": 3.8,
             "props": [("MeetingSet", "centre", 0.5), ("Whiteboard_Mobile", "back", 0.5),
                       ("Plant_Red_Pot", "front", 0.95)]},
            {"name": "Copy room", "weight": 1, "minWidth": 2.2, "minDepth": 2.4,
             "props": [("Copier", "back", 0.25), ("WaterCooler", "back", 0.9), ("Filing_Grey", "left", 0.4),
                       ("Shelves_SteelFrame_A", "right", 0.5)]},
            {"name": "Storage", "weight": 1, "minWidth": 2.0, "minDepth": 2.4,
             "props": [("Shelves_SteelFrame_B", "back", 0.5), ("Rack_Metal_Worn", "left", 0.5),
                       ("Locker_Numbered", "right", 0.5)]},
        ],
        "items": [("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0))],
    },
    "OpenOffice": {
        "name": "Open office (furnished)", "use": "office", "layout": "open",
        "items": [("Reception_Curved", "core", (4.2, 2.6)), ("Plant_Tall_White", "front", (6.0, 0.0)),
                  ("Copier", "rows", (14.0, 7.2)), ("Cubicle_L", "rows", (2.2, 3.6)), ("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0))],
    },
    # A high-rise office floor (the tower kits' upper floors, .md/buildings_notes.md "Default
    # interiors"): rooms behind the core's front line (meeting rooms, restrooms, offices, a
    # pantry, a copy room) opening onto the open floor in front: rows of desks and cubicles
    # behind plants along the windows; elevators either side of the stair door.
    "OfficeTower": {
        "name": "Office tower floor (furnished)", "use": "office", "layout": "open",
        "corridor": 1.8, "roomWidth": 4.4, "roomDepth": 7.0, "minDepth": 2.6,
        "rooms": [
            {"name": "Meeting room", "weight": 3, "minWidth": 4.9, "minDepth": 3.9,
             "props": [("MeetingSet_Long", "centre", 0.5), ("Whiteboard_Wall", "back", 0.5),
                       ("Plant_Tall_White", "front", 0.95)]},
            {"name": "Small meeting room", "weight": 2, "minWidth": 3.0, "minDepth": 3.0,
             "props": [("MeetingSet", "centre", 0.5), ("Whiteboard_Mobile", "back", 0.5)]},
            {"name": "Restrooms", "weight": 3, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("Toilet_Clean", "back", 0.1), ("Toilet_Clean", "back", 0.5), ("Toilet_Clean", "back", 0.9),
                       ("Sink_Vanity_White", "left", 0.35), ("Sink_Vanity_White", "left", 0.75)]},
            {"name": "Office", "weight": 2, "minWidth": 2.6, "minDepth": 3.0,
             "props": [("DeskSet_Wood", "back", 0.5), ("Filing_Grey", "left", 0.2), ("Bookshelf_Worn", "right", 0.5),
                       ("Plant_Clay_Pot", "front", 0.9)]},
            {"name": "Pantry", "weight": 1, "minWidth": 2.6, "minDepth": 2.6,
             "props": [("Kitchen_Unit_Oven", "back", 0.15), ("Fridge_Steel_FrenchDoor", "back", 0.95),
                       ("Vending_Coffee", "left", 0.5), ("DiningSet_Small", "centre", 0.5)]},
            {"name": "Copy room", "weight": 1, "minWidth": 2.2, "minDepth": 2.4,
             "props": [("Copier", "back", 0.25), ("WaterCooler", "back", 0.9), ("Filing_Grey", "left", 0.4),
                       ("Shelves_SteelFrame_A", "right", 0.5)]},
        ],
        "items": [("Plant_Tall_White", "front", (7.0, 0.0)), ("DeskSet_Steel", "rows", (2.8, 7.2)),
                  ("Cubicle_L", "rows", (2.0, 3.6)), ("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0))],
    },
    # A tower's ground floor: the security desk before the core, elevators either side of the
    # stair door, benches along the glass, seating groups and plants on the floor.
    "TowerLobby": {
        "name": "Tower lobby (furnished)", "use": "lobby", "layout": "open",
        "items": [("Reception_White", "core", (4.0, 3.0)), ("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0)),
                  ("Bench_Slat", "front", (5.0, 0.0)), ("LoungeSet", "rows", (9.0, 7.0)),
                  ("Plant_Tall_White", "rows", (6.0, 7.0))],
    },
    "Lobby": {
        "name": "Lobby (furnished)", "use": "lobby", "layout": "open",
        "items": [("Reception_White", "core", (4.0, 3.0)), ("Bench_Slat", "front", (4.5, 0.0)),
                  ("Vending_Snack", "front", (9.0, 0.0)), ("Plant_Red_Pot", "rows", (9.0, 8.0)), ("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0))],
    },
    # --- businesses (all open floors; the sparse items come first, the fill after) ---------
    "Grocery": {
        "name": "Grocery", "use": "retail", "layout": "open",
        "items": [("Checkout_Double", "core", (-4.5, 2.6)), ("ProduceCrates_Pile", "front", (7.0, 0.0)),
                  ("Cart_Shopping", "front", (5.0, 0.0)), ("Freezer_Chest", "rows", (9.0, 7.2)),
                  ("Fridge_Showcase", "rows", (12.0, 9.6)), ("Gondola_Green", "rows", (1.2, 2.4))],
    },
    "Convenience": {
        "name": "Convenience store", "use": "retail", "layout": "open",
        "items": [("CounterSet_Register", "core", (-3.0, 1.8)), ("Vending_ColdDrinks", "front", (6.0, 0.0)),
                  ("Fridge_GlassDoor_Double", "rows", (7.0, 6.0)), ("Shelf_Stocked_Jars", "rows", (5.0, 4.8)),
                  ("Gondola_Dirty", "rows", (4.0, 2.4))],
    },
    "Diner": {
        "name": "Diner", "use": "food", "layout": "open",
        "items": [("Bar_Counter_Panel", "core", (-3.0, 1.6)), ("Diner_Booth_Red", "front", (2.4, 0.0)),
                  ("Range_Commercial_Rusted", "rows", (30.0, 30.0)), ("Diner_Booth_Worn", "rows", (4.0, 6.0)),
                  ("Table_Pedestal", "rows", (2.4, 2.4))],
    },
    "Bar": {
        "name": "Bar", "use": "food", "layout": "open",
        "items": [("Bar_Counter_Pub", "core", (-3.5, 1.8)), ("Bar_BackShelf", "front", (8.0, 0.0)),
                  ("Vending_Dark", "front", (12.0, 0.0)), ("Table_HighTop", "rows", (2.4, 2.6))],
    },
    "Laundromat": {
        "name": "Laundromat", "use": "service", "layout": "open",
        "items": [("Workbench_Wood", "core", (-3.0, 1.8)), ("Dryer_Front", "front", (0.7, 0.0)),
                  ("Vending_Coffee", "rows", (20.0, 20.0)), ("Bench_Slat", "rows", (6.0, 6.0)),
                  ("Washer_TopLoad_80s", "rows", (0.75, 3.0))],
    },
    "Pharmacy": {
        "name": "Pharmacy", "use": "retail", "layout": "open",
        "items": [("Counter_Display_Marble", "core", (-3.0, 1.8)), ("Cabinet_Medical", "front", (3.0, 0.0)),
                  ("Shelving_Stocked", "rows", (8.0, 4.8)), ("Shelving_Metal_Empty", "rows", (2.6, 2.4))],
    },
    "Barber": {
        "name": "Barber shop", "use": "service", "layout": "open",
        "items": [("CounterSet_Register", "core", (-3.0, 1.8)), ("Bench_Wood", "front", (3.0, 0.0)),
                  ("BarberChair", "rows", (2.2, 3.2))],
    },
    "Clinic": {
        "name": "Clinic", "use": "medical", "layout": "corridor",
        "corridor": 1.8, "roomWidth": 3.6, "roomDepth": 6.0, "minDepth": 2.6,
        "rooms": [
            {"name": "Examination room", "weight": 3, "minWidth": 2.6, "minDepth": 2.8,
             "props": [("Stretcher", "back", 0.5), ("Cabinet_Medical", "left", 0.3), ("DeskSet_Steel", "right", 0.6),
                       ("Stool_Metal", "centre", 0.3)]},
            {"name": "Ward", "weight": 2, "minWidth": 3.2, "minDepth": 3.0,
             "props": [("HospitalBed", "back", 0.15), ("HospitalBed_Iron", "back", 0.85),
                       ("Cabinet_Glass_Lab", "left", 0.8),
                       ("Chair_Visitor_Blue", "right", 0.8)]},
            {"name": "Waiting room", "weight": 2, "minWidth": 2.4, "minDepth": 2.6,
             "props": [("Bench_Slat", "back", 0.5), ("Bench_Wood", "left", 0.5), ("WaterCooler", "right", 0.2),
                       ("Plant_Clay_Pot", "front", 0.95)]},
            {"name": "Dispensary", "weight": 1, "minWidth": 2.0, "minDepth": 2.4,
             "props": [("Cabinet_Medical", "back", 0.3), ("Cabinet_Glass_Lab", "back", 0.9),
                       ("Filing_Grey", "left", 0.5),
                       ("Fridge_White", "right", 0.5)]},
        ],
        "items": [("ElevatorDoors", "coreWall", (1.3, 0.0)), ("ElevatorDoors", "coreWall", (2.7, 0.0))],
    },
    "Bank": {
        "name": "Bank", "use": "service", "layout": "open",
        "items": [("Bank_Counter", "core", (-3.5, 2.0)), ("ATM_Grey", "front", (3.0, 0.0)),
                  ("DeskSet_Wood", "rows", (5.0, 5.0)), ("Bench_Slat", "rows", (7.0, 7.0))],
    },
    "Clothing": {
        "name": "Clothing shop", "use": "retail", "layout": "open",
        "items": [("CounterSet_Register", "core", (-3.0, 1.8)), ("Mannequin_Torso", "front", (2.5, 0.0)),
                  ("ProduceTable", "rows", (6.0, 4.4)), ("ClothesRack", "rows", (2.2, 2.2))],
    },
    "Hardware": {
        "name": "Hardware store", "use": "retail", "layout": "open",
        "items": [("CounterSet_Register", "core", (-3.0, 1.8)), ("Workbench_Pegboard", "front", (5.0, 0.0)),
                  ("ToolCart", "rows", (9.0, 4.8)), ("Shelf_Factory", "rows", (2.6, 2.4))],
    },
}

# Groups: props made of several prefabs, laid as one (name -> pieces (prefab, x, z, yaw[, on]);
# x and z are the piece's back's middle in the group's frame, yaw turns it (0: faces +z),
# `on` stands it on that piece's top). A desk's sitter is on its +z side.
GROUPS = {
    "DeskSet_Steel": [("Desk_Steel_Blue", 0.0, 0.0, 0), ("Chair_Office_Grey", 0.0, 1.7, 180),
                      ("Computer_Flat", 0.25, 0.12, 0, "Desk_Steel_Blue")],
    "DeskSet_Metal": [("Desk_Metal_Old", 0.0, 0.0, 0), ("Chair_Office_Worn", 0.1, 1.5, 180),
                      ("Computer_CRT", -0.3, 0.08, 0, "Desk_Metal_Old")],
    "DeskSet_Wood": [("Desk_Wood_Drawers", 0.0, 0.0, 0), ("Chair_Office_Leather", 0.0, 1.5, 180),
                     ("Computer_Tower_Set", 0.0, 0.0, 0, "Desk_Wood_Drawers")],
    "MeetingSet": [("MeetingTable_Oval", 0.0, 0.7, 0),
                   ("Chair_Visitor_Blue", -0.5, 0.0, 0), ("Chair_Visitor_Blue", 0.5, 0.0, 0),
                   ("Chair_Visitor_Blue", -0.5, 2.35, 180), ("Chair_Visitor_Blue", 0.5, 2.35, 180)],
    "DiningSet_Small": [("Table_Trestle_White", 0.0, 0.42, 0), ("DiningChair_Painted", -0.3, 0.0, 0),
                        ("DiningChair_Wood", 0.3, 1.85, 180)],
    "DiningSet_Cloth": [("DiningTable_Plain", 0.0, 0.4, 0),
                        ("DiningChair_Painted", -0.5, 0.0, 0), ("DiningChair_Wood", 0.5, 0.0, 0),
                        ("DiningChair_Wood", -0.5, 2.2, 180), ("DiningChair_Painted", 0.5, 2.2, 180)],
    "TVSet_Retro": [("TVStand_Retro", 0.0, 0.0, 0), ("Television_Wood", 0.0, 0.0, 0, "TVStand_Retro")],
    "CounterSet_Register": [("Counter_Rustic", 0.0, 0.0, 0), ("CashRegister", 0.4, 0.66, 180, "Counter_Rustic")],
    # A boardroom table with three chairs a side.
    "MeetingSet_Long": [("MeetingTable_Long", 0.0, 0.6, 0),
                        ("Chair_Office_Leather", -1.4, 0.0, 0), ("Chair_Office_Leather", 0.0, 0.0, 0),
                        ("Chair_Office_Leather", 1.4, 0.0, 0),
                        ("Chair_Office_Leather", -1.4, 2.68, 180), ("Chair_Office_Leather", 0.0, 2.68, 180),
                        ("Chair_Office_Leather", 1.4, 2.68, 180)],
    # A lobby's seating: a sofa, a low table and two armchairs facing it.
    "LoungeSet": [("Sofa_Leather_Brown", 0.0, 0.0, 0), ("CoffeeTable_Modern", 0.0, 1.3, 0),
                  ("Armchair_Modern", -0.6, 3.25, 180), ("Armchair_Modern", 0.6, 3.25, 180)],
}

# Floor kit props that are architectural pieces, generated like the door frame (no found model
# fits a flat landing door): name -> its mesh, footprint (width, depth) and height. Drawn on the
# facade kit's material (vertex colours, textures masked off).
ELEVATOR_DOORS = "Assets/Apocalypse/Interiors/Pieces/elevator_doors.mesh"
PIECE_PROPS = {"ElevatorDoors": {"mesh": ELEVATOR_DOORS, "size": [1.3, 0.12], "height": 2.35}}


def blender():
    base = Path("C:/Program Files/Blender Foundation")
    found = sorted(base.glob("Blender */blender.exe"),
                   key=lambda p: [int(x) for x in p.parent.name.split()[1].split(".")]) if base.exists() else []
    if found:
        return found[-1]
    on_path = shutil.which("blender")
    if on_path:
        return Path(on_path)
    raise SystemExit("Blender is not installed: install it (blender.org) or point PATH at it. Nothing was made.")


def tool(name):
    for config in ("RelWithDebInfo", "Release", "Debug"):
        path = ROOT / "build" / config / f"{name}.exe"
        if path.exists():
            return path
    raise SystemExit(f"{name} is not built: cmake --build build --config RelWithDebInfo --target {name}")


def download(url, path):
    if path.exists() and path.stat().st_size > 0:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    print(f"  downloading {path.name}", flush=True)
    with urllib.request.urlopen(urllib.request.Request(url, headers=AGENT), timeout=600) as response:
        data = response.read()
    path.write_bytes(data)


def catalogue():
    return json.loads((DOWNLOADS / "sketchfab_candidates.json").read_text(encoding="utf-8"))


_paths = None


def fetch(asset):
    """The asset's source file (.gltf or .glb), downloaded when missing."""
    global _paths
    kind, _, rest = asset["source"].partition(":")
    if kind == "ph":
        folder = POLYHAVEN / rest / "gltf"
        listing = folder / "files.json"
        download("https://api.polyhaven.com/files/" + rest, listing)
        entry = json.loads(listing.read_text(encoding="utf-8"))["gltf"]["1k"]["gltf"]
        source = folder / Path(entry["url"]).name
        download(entry["url"], source)
        for relative, include in entry["include"].items():
            download(include["url"], folder / relative)
        return source
    stem, uid = rest.split(":")
    source = DOWNLOADS / "glb" / f"int_{stem}.glb"
    if not source.exists():
        if _paths is None:
            _paths = json.load(gzip.open(DOWNLOADS / "object-paths.json.gz"))
        download(OBJAVERSE + _paths[uid], source)
    return source


def folders(asset):
    base = INTERIORS / asset["set"]
    return base / "Meshes", base / "Textures", base / "Materials", base / "Prefabs"


def import_model(asset, force):
    """Runs the Blender import when needed; returns its report."""
    name = asset["name"]
    source = fetch(asset)
    levels, texture = CLASSES[asset["cls"]]
    job = {"mode": "import", "source": source.as_posix(), "name": name, "out": (WORK / "meshes").as_posix(),
           "work": WORK.as_posix(), "yaw": asset["yaw"], "levels": list(asset.get("levels", levels)),
           "texture": asset.get("texture", texture)}
    if asset["size"]:
        job["size"] = {asset["size"][0]: asset["size"][1]}
    job.update({key: asset[key] for key in IMPORT_KEYS if key in asset})
    stamp = hashlib.sha1(json.dumps(job, sort_keys=True).encode()).hexdigest()
    report_path, stamp_path = WORK / f"{name}.json", WORK / f"{name}.stamp"
    fresh = (report_path.exists() and stamp_path.exists() and stamp_path.read_text() == stamp and
             report_path.stat().st_mtime >= source.stat().st_mtime)
    if force or not fresh:
        WORK.mkdir(parents=True, exist_ok=True)
        job_path = WORK / f"job_{name}.json"
        job_path.write_text(json.dumps(job, indent=1), encoding="utf-8")
        result = subprocess.run([str(blender()), "--background", "--python", str(SCRIPT), "--", str(job_path)],
                                capture_output=True, text=True, encoding="utf-8", errors="replace")
        if "IMPORTED" not in result.stdout:
            raise RuntimeError(f"{name}: Blender import failed\n{result.stdout[-2500:]}\n{result.stderr[-1500:]}")
        stamp_path.write_text(stamp)
    return json.loads(report_path.read_text(encoding="utf-8"))


def cook(asset, maps, textures):
    cooker = tool("TextureCook")
    textures.mkdir(parents=True, exist_ok=True)
    size = asset.get("texture", CLASSES[asset["cls"]][1])
    colour = ["--usage", "color", maps["color"]]
    newest = max(Path(p).stat().st_mtime for p in maps.values())
    if "alpha" in maps:
        # Cut-outs (leaves): the baked alpha goes into the colour's alpha channel, cooked with
        # coverage-preserving mips.
        from PIL import Image
        merged = Path(maps["color"]).with_name(f"{asset['name']}_color_alpha.png")
        if not merged.exists() or merged.stat().st_mtime < newest:
            image = Image.open(maps["color"]).convert("RGB")
            image.putalpha(Image.open(maps["alpha"]).convert("L"))
            image.save(merged)
        colour = ["--usage", "color", "--alpha-cutoff", "0.5", str(merged)]
    jobs = [("Color", colour), ("Normal", ["--usage", "normal", maps["normal"]]),
            ("ORM", ["--orm", maps["ao"], maps["rough"], maps["metal"], "--toksvig", maps["normal"]])]
    out = {}
    for suffix, arguments in jobs:
        target = textures / f"{asset['name']}_{suffix}.ktx2"
        if not target.exists() or target.stat().st_mtime < newest:
            subprocess.run([str(cooker), "--max-size", str(size), *arguments, str(target)], check=True,
                           stdout=subprocess.DEVNULL)
        out[suffix] = wa.asset_path(target)
    return out


# Copied from tools/apocalypse_props.py (the scanned props' cook), so this tool does not move
# when that one does.
def cluster_level(source, target_path, target):
    """A detail level by vertex clustering, for models PropCook cannot reduce (hard-surface
    models are many small UV islands, and its simplifier never collapses across a seam):
    vertices in one grid cell become the one nearest the cell's mean, with its normal and
    uv; the cell size is searched so about `target` triangles are left. Coarser than edge
    collapse and the texture smears across seams, which is fine at the 20-60 m and beyond
    these levels are drawn at. Returns the triangle count."""
    raw = Path(source).read_bytes()
    magic, version, count, index_count = struct.unpack_from("<4I", raw, 0)
    stride = wa.VERTEX_FLOATS * 4
    vertices = np.frombuffer(raw, np.uint8, count * stride, 16).reshape(count, stride)
    indices = np.frombuffer(raw, np.uint32, index_count, 16 + count * stride).reshape(-1, 3).astype(np.int64)
    positions = np.frombuffer(vertices[:, :12].tobytes(), np.float32).reshape(count, 3).astype(np.float64)
    low = positions.min(axis=0)

    def clustered(cell):
        keys = np.floor((positions - low) / cell).astype(np.int64)
        _, group = np.unique(keys, axis=0, return_inverse=True)
        group = group.reshape(-1)
        groups = group.max() + 1
        mean = np.stack([np.bincount(group, positions[:, k], groups) for k in range(3)], axis=1)
        mean /= np.bincount(group, minlength=groups)[:, None]
        distance = np.linalg.norm(positions - mean[group], axis=1)
        order = np.lexsort((distance, group))            # per group, the nearest first
        first = np.ones(len(order), bool)
        first[1:] = group[order][1:] != group[order][:-1]
        representative = order[first]                    # one vertex per group, in group order
        triangles = group[indices]
        keep = (triangles[:, 0] != triangles[:, 1]) & (triangles[:, 1] != triangles[:, 2])
        keep &= triangles[:, 0] != triangles[:, 2]
        triangles = triangles[keep]
        _, unique = np.unique(np.sort(triangles, axis=1), axis=0, return_index=True)
        return representative, triangles[np.sort(unique)]

    size = float((positions.max(axis=0) - low).max())
    small, large = size / 512, size / 2
    for _ in range(18):
        cell = (small * large) ** 0.5
        representative, triangles = clustered(cell)
        if len(triangles) > target:
            small = cell
        else:
            large = cell
    representative, triangles = clustered(large)
    used, remap = np.unique(triangles.reshape(-1), return_inverse=True)
    Path(target_path).write_bytes(struct.pack("<4I", magic, version, len(used), triangles.size) +
                                  vertices[representative[used]].tobytes() + remap.astype(np.uint32).tobytes())
    return len(triangles)


def collider(low, high):
    centre = [(a + b) / 2 for a, b in zip(low, high)]
    size = [max(b - a, 0.02) for a, b in zip(low, high)]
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
    """Where the second and third levels take over, by the prop's largest side: indoors a
    prop is seen from a few metres, and from across a floor or through a window beyond."""
    largest = max(size)
    return (round(min(max(5.0 * largest, 6.0), 14.0)), round(min(max(14.0 * largest, 16.0), 40.0)))


# The power is off: screens and lit panels painted into a model's baked colour (a desktop on a
# monitor, an ATM's welcome screen, a vending machine's lit front, a fan's LEDs) are made dark,
# dusty glass. name -> boxes [x0, y0, x1, y1] of its colour map (0..1 from the top left); inside a
# box every bright or coloured pixel is the screen. Every built prop's colour map was looked at
# (2026-12-11, 221 props); these are the ones that showed light.
SCREENS = {
    "Computer_Flat": [[0.33, 0.46, 0.67, 1.0]],
    "Computer_Tower_Set": [[0.48, 0.22, 0.655, 0.495]],
    "Computer_Tower": [[0.725, 0.04, 0.81, 0.13]],
    "ATM_Black": [[0.905, 0.875, 0.985, 1.0]],
    "ATM_Grey": [[0.86, 0.2, 0.935, 0.385]],
    "Vending_Dark": [[0.57, 0.12, 0.745, 0.445], [0.89, 0.11, 0.925, 0.24]],
    "Checkout_Double": [[0.25, 0.12, 0.31, 0.2], [0.82, 0.24, 0.87, 0.32]],
}


def screens_off(name, maps):
    """Paints the screens of SCREENS out of a prop's baked maps (colour: near black under dust;
    roughness: glass under dust; metal: none), in place; a map already done has nothing bright
    left in its boxes and is left alone. True when a map changed."""
    boxes = SCREENS.get(name)
    if not boxes:
        return False
    from PIL import Image
    colour = np.asarray(Image.open(maps["color"]).convert("RGB"), dtype=np.float64) / 255.0
    height, width = colour.shape[:2]
    mask = np.zeros((height, width), dtype=bool)
    for x0, y0, x1, y1 in boxes:
        box = np.zeros_like(mask)
        box[int(y0 * height):int(np.ceil(y1 * height)), int(x0 * width):int(np.ceil(x1 * width))] = True
        lit = (colour.max(axis=2) - colour.min(axis=2) > 0.1) | (colour.max(axis=2) > 0.5)
        mask |= box & lit
    if mask.mean() < 1e-5:
        return False
    # Grown by a pixel or two, so no lit rim is left round the glass.
    grown = mask.copy()
    for shift in ((0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (-1, -1), (1, -1), (-1, 1)):
        grown |= np.roll(np.roll(mask, shift[0], axis=0), shift[1], axis=1)
    dust = interior_surfaces.noise(max(height, width), 1.3, 11)[:height, :width]
    dust = dust * dust
    glass = np.array([0.022, 0.024, 0.028]) + dust[..., None] * np.array([0.1, 0.095, 0.085])
    colour[grown] = glass[grown]
    Image.fromarray(np.clip(colour * 255.0 + 0.5, 0, 255).astype(np.uint8)).save(maps["color"])
    for key, value in (("rough", 0.3 + 0.6 * dust), ("metal", np.zeros_like(dust))):
        image = Image.open(maps[key])
        pixels = np.asarray(image.convert("L"), dtype=np.float64) / 255.0
        if pixels.shape != dust.shape:
            continue
        pixels[grown] = value[grown]
        Image.fromarray(np.clip(pixels * 255.0 + 0.5, 0, 255).astype(np.uint8)).convert(image.mode).save(maps[key])
    return True


def build(asset, force, glass_material):
    """One asset through import, cook, material and prefab; returns its pieces.json entry."""
    name = asset["name"]
    meshes, textures, materials, prefabs = folders(asset)
    for folder in (meshes, materials, prefabs):
        folder.mkdir(parents=True, exist_ok=True)
    report = import_model(asset, force)
    screens_off(name, report["maps"])
    cooked = cook(asset, report["maps"], textures)
    material = wa.write_material(
        materials / f"{name}.material", baseColor=[1.0, 1.0, 1.0], baseColorTexture=cooked["Color"],
        normalTexture=cooked["Normal"], metallicRoughnessTexture=cooked["ORM"], occlusionTexture=cooked["ORM"],
        occlusionStrength=0.6, metallic=1.0, roughness=1.0, normalScale=1.0, useVertexColors=False, doubleSided=True,
        **interior_surfaces.LIGHT,
        **(dict(alphaMode="Mask", alphaCutoff=0.5) if "alpha" in report["maps"] else {}))
    size = report["size"]
    distances = level_distances(size)
    parts, level_paths = [], {}
    for part, counts in report["parts"].items():
        levels = []
        for level in range(len(counts)):
            mesh = meshes / f"{name}_{part}_LOD{level}.mesh"
            shutil.copyfile(WORK / "meshes" / mesh.name, mesh)
            # A level the decimation left well above its target (a model of many separate
            # pieces), and every further level of a `cluster` row (boxy models that edge
            # collapse tears into shards): vertex-clustered from the level before.
            target = asset.get("levels", CLASSES[asset["cls"]][0])[level]
            if part == "Body" and level and (counts[level] > 1.6 * target or asset.get("cluster")):
                counts[level] = cluster_level(meshes / f"{name}_{part}_LOD{level - 1}.mesh", mesh, target)
            levels.append(wa.asset_path(mesh))
        level_paths[part] = levels
        parts.append(dict(name=part, mesh=levels[0], lods=levels[1:], lod1=distances[0], lod2=distances[1],
                          material=wa.engine_path(glass_material if part == "Glass" else material)))
    kept, distances = lod_policy.apply_parts(parts, max(size))      # levels and distances by the shared rule
    level_paths = {part["name"]: [part["mesh"]] + part["lods"] for part in parts}
    prefab = wa.write_prefab(prefabs / f"{name}.prefab", name, parts, collider(report["low"], report["high"]))
    entry = {
        "set": asset["set"], "category": asset["category"], "anchor": asset["anchor"],
        "size": [round(v, 3) for v in size],
        "triangles": report["parts"]["Body"],
        "prefab": wa.asset_path(prefab), "mesh": level_paths["Body"][0], "lods": level_paths["Body"][1:],
        "material": wa.asset_path(material), "lodDistances": list(distances), "source": asset["source"],
    }
    if "Glass" in report["parts"]:
        entry["glass"] = {"triangles": report["parts"]["Glass"], "mesh": level_paths["Glass"][0],
                          "lods": level_paths["Glass"][1:], "material": wa.asset_path(glass_material)}
    (WORK / f"{name}.done.json").write_text(json.dumps({**entry, "maps": report["maps"]}, indent=1), encoding="utf-8")
    return entry


def done_entries():
    """name -> its pieces.json entry (with the baked maps' paths), for every built asset."""
    out = {}
    for asset in ASSETS:
        path = WORK / f"{asset['name']}.done.json"
        prefab = folders(asset)[3] / f"{asset['name']}.prefab"
        if path.exists() and prefab.exists():
            out[asset["name"]] = json.loads(path.read_text(encoding="utf-8"))
    return out


# --- catalogue, floor kits, credits --------------------------------------------------

def write_pieces(done):
    pieces = {}
    for name, entry in done.items():
        pieces[name] = {key: value for key, value in entry.items() if key != "maps"}
    text = json.dumps({"frame": "back at z = 0, facing +z, centred on x, on the floor (y = 0); size is "
                                "[width x, height y, depth z] in metres",
                       "pieces": pieces}, indent=1)
    (INTERIORS / "pieces.json").write_text(text + "\n", encoding="utf-8", newline="\n")


# --- interior doors, the door frame, wrecked floors -------------------------------------

DOORS = INTERIORS / "Doors"
DOOR_SCRIPT = ROOT / "tools" / "blender" / "kit_doors.py"
KIT_DOOR_TRIM = "Engine/Core/Assets/Apocalypse/Kits/Doors/Materials/door_trim.material"   # the kits' trim sheet
# The interior leaves' own copy of it: the same sheet, lit as a room is (write_lighting).
DOOR_TRIM = "Engine/Core/Assets/Apocalypse/Interiors/Doors/Materials/door_trim_interior.material"
GLASS = {"baseColor": [0.2, 0.22, 0.2], "metallic": 0.0, "roughness": 0.2, "baseColorAlpha": 0.35,
         "alphaMode": "Blend", "doubleSided": True, "useVertexColors": False, "castsShadows": False,
         **dict(interior_surfaces.LIGHT, reflectionStrength=0.15)}


def write_lighting(done):
    """The power is off: every furnishing material is lit as the rooms' surfaces are
    (apocalypse_interior_surfaces.LIGHT: little of the sky's light, no ambient of its own, hardly
    a reflection), so a prop does not glow in a dark room. Patches the built props' materials in
    place (build writes the same fields), the props' dusty glass, and writes the interior door
    leaves' copy of the kits' trim material, to which their prefabs are pointed."""
    light = interior_surfaces.LIGHT
    changed = 0
    for entry in done.values():
        path = wa.ASSETS.parent / entry["material"]
        material = json.loads(path.read_text(encoding="utf-8"))
        if any(material.get(key) != value for key, value in light.items()):
            material.update(light)
            path.write_text(json.dumps(material, indent=4) + "\n", encoding="utf-8", newline="\n")
            changed += 1
    wa.write_material(INTERIORS / "Materials" / "interior_glass_dusty.material", **GLASS)
    trim = json.loads((ROOT / KIT_DOOR_TRIM).read_text(encoding="utf-8"))
    trim.update(light)
    target = ROOT / DOOR_TRIM
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(trim, indent=4) + "\n", encoding="utf-8", newline="\n")
    for prefab in sorted(DOORS.glob("*.prefab")):
        text = prefab.read_bytes().decode("utf-8")
        if KIT_DOOR_TRIM in text:
            prefab.write_bytes(text.replace(KIT_DOOR_TRIM, DOOR_TRIM).encode("utf-8"))
            changed += 1
    return changed
# Interior door leaves (tools/blender/kit_doors.py types), modelled to fit the floor kits' frame
# (1.0 x 2.1 m outside, 0.05 m posts): name, type, width, height, hinge.
INTERIOR_DOORS = [("PanelInteriorCream_89x204_L", "PanelInteriorCream", 0.89, 2.04, "left"),
                  ("PanelInteriorBrown_89x204_L", "PanelInteriorBrown", 0.89, 2.04, "left"),
                  ("FlushInteriorOak_89x204_L", "FlushInteriorOak", 0.89, 2.04, "left")]
# A floor kit's door leaf by its use (residential: painted four-panel doors; offices and clinics:
# flush oak; shops' back rooms: dark four-panel).
DOOR_BY_USE = {"residential": "PanelInteriorCream_89x204_L", "office": "FlushInteriorOak_89x204_L",
               "medical": "FlushInteriorOak_89x204_L"}
DOOR_DEFAULT = "PanelInteriorBrown_89x204_L"
# The leaf's hinge in the frame (x: the post's inner face and a gap, z: the leaf centred in the
# partition) and its swing (negative: into the room the frame faces, +z).
DOOR_HINGE, DOOR_SWING = [0.055, 0.0, 0.02], -90.0
FRAME = "Assets/Apocalypse/Interiors/Pieces/door_frame.mesh"
# Wrecked floors (BuildingAssembly.ruin 1 damaged, 2 partly collapsed; the engine's WreckFloor):
# shares of props removed, knocked over, pushed; partitions broken out; leaves gone; debris per
# 10 m2 of floor.
DAMAGE = {"damaged": {"removed": 0.15, "tipped": 0.2, "shifted": 0.35, "walls": 0.04, "doors": 0.2, "debris": 0.6,
                      "shift": 0.6},
          "partlyCollapsed": {"removed": 0.3, "tipped": 0.3, "shifted": 0.3, "walls": 0.2, "doors": 0.45,
                              "debris": 1.6, "shift": 0.9},
          # A standing building left to itself and gone through (BuildingAssembly.disarray scales
          # these, 1: as written): no walls broken; "debris" is litter here (LITTER).
          "abandoned": {"removed": 0.2, "tipped": 0.3, "shifted": 0.4, "walls": 0.0, "doors": 0.25,
                        "debris": 1.3, "shift": 0.8}}
# Debris strewn over a wrecked floor: the ruin set's small pieces and interior clutter.
DEBRIS_RUINS = ["Bricks_Loose_A", "Bricks_Loose_B", "Chunk_Concrete_S_A", "Chunk_Concrete_S_B", "Chunk_Concrete_S_C",
                "Glass_Shards_A", "Glass_Shards_B", "CinderBlock_A"]
DEBRIS_CLUTTER = ["PaperCardboard_Pile", "CardboardBox_Open", "Books_Encyclopedia", "Pillows", "Suitcase_Vintage"]
# What lies about an abandoned floor (damage "litter"): papers, boxes, bedding, tins, crates, a
# few shards under the windows and fallen plaster (names of the interior set, then the ruin set's;
# those repeated lie about more often).
LITTER = ["PaperCardboard_Pile", "PaperCardboard_Pile", "PaperCardboard_Pile", "CardboardBox_Open", "CardboardBox_Open",
          "Books_Encyclopedia", "Books_Encyclopedia", "Pillows", "Suitcase_Vintage", "FoodCans", "FoodCans",
          "FoodTins_LongLife", "Crate_Plastic_A", "Crate_Wood_Worn", "Medicines", "Bin_Pedal", "Stool_Wood",
          "Glass_Shards_A", "Glass_Shards_B", "Chunk_Concrete_S_A"]


def write_interior_doors():
    """The interior door leaves (INTERIOR_DOORS), modelled in Blender by tools/blender/kit_doors.py
    (the facade kits' door script, its interior types) into Assets/Apocalypse/Interiors/Doors:
    meshes, doors.json and a prefab each (pivot on the hinge at the leaf's foot, closed, a box
    collider). Returns doors.json."""
    import apocalypse_kit_tenement as kit
    specs = [{"name": name, "type": kind, "width": w, "height": h, "hinge": hinge}
             for name, kind, w, h, hinge in INTERIOR_DOORS]
    kit.run_blender({"mode": "doors", "out": str(DOORS), "work": str(WORK / "doors"), "sheet": kit.SHEET,
                     "doors": specs}, "interior_doors", DOOR_SCRIPT, WORK / "doors")
    report = json.loads((DOORS / "doors.json").read_text(encoding="utf-8"))
    for name, door in report.items():
        width, height = door["width"], door["height"]
        low, high = np.array([0.0, 0.0, -0.045]), np.array([width, height, 0.0])
        near, far = door["lodDistances"]
        parts = [dict(name=part["part"], mesh=part["mesh"], lods=part["lods"], material=DOOR_TRIM, lod1=near, lod2=far)
                 for part in door["parts"]]
        wa.write_prefab(DOORS / f"{name}.prefab", name, parts,
                        extra_root_components=kit.box_collider((low + high) / 2, high - low))
    (DOORS / "ATTRIBUTION.md").write_text(
        "# Interior door leaves: sources\n\nModelled by script in Blender (`tools/blender/kit_doors.py`, interior "
        "types, run by `tools/apocalypse_interiors.py --doors`) to the common sizes of New York interior doors "
        "(four-panel painted doors of walk-ups, flush office doors); no found model is used. Textures: the kits' "
        "shared trim sheet (`Assets/Apocalypse/Kits/BrickTenement/Textures`, CC0 sets from ambientCG, credited in "
        "`../../Kits/BrickTenement/ATTRIBUTION.md`).\n", encoding="utf-8", newline="\n")
    return report


def write_door_frame():
    """The floor kits' door frame (Pieces/door_frame.mesh): a painted casing round a 1.0 x 2.1 m
    opening in a partition's thickness, no leaf (the leaf is an object of its own)."""
    import building_kit as bk
    mb = wa.MeshBuilder()
    t, f, w, h = 0.06 + 0.012, 0.05, 1.0, 2.1
    bk.box(mb, 0.0, f, 0.0, h, -t, t, bk.FRAME_WHITE, skip={"-y"})
    bk.box(mb, w - f, w, 0.0, h, -t, t, bk.FRAME_WHITE, skip={"-y"})
    bk.box(mb, f, w - f, h - f, h, -t, t, bk.FRAME_WHITE)
    for z0, z1 in ((t, t + 0.015), (-t - 0.015, -t)):   # casing on both faces
        bk.box(mb, -0.07, f, 0.0, h + 0.07, z0, z1, bk.FRAME_WHITE, skip={"-y"})
        bk.box(mb, w - f, w + 0.07, 0.0, h + 0.07, z0, z1, bk.FRAME_WHITE, skip={"-y"})
        bk.box(mb, f, w - f, h - f, h + 0.07, z0, z1, bk.FRAME_WHITE)
    path = wa.ASSETS / FRAME.removeprefix("Assets/")
    path.parent.mkdir(parents=True, exist_ok=True)
    bk.mask_textured(mb, ())
    mb.write_native(path)


def write_elevator_doors():
    """The floor kits' elevator landing doors (Pieces/elevator_doors.mesh, PIECE_PROPS): a steel
    frame round two closed leaves, a floor indicator and a call button, generated as the
    generated kits' (building_kit.elevator_doors), textures masked off."""
    import building_kit as bk
    mb = wa.MeshBuilder()
    bk.elevator_doors(mb)
    path = wa.ASSETS / ELEVATOR_DOORS.removeprefix("Assets/")
    path.parent.mkdir(parents=True, exist_ok=True)
    bk.mask_textured(mb, ())
    mb.write_native(path)


def catalogue_entries():
    """name -> its pieces.json entry, for writing the floor kits where the built prefabs' work
    files (.local) are not at hand: what pieces.json lists is what was built."""
    data = json.loads((INTERIORS / "pieces.json").read_text(encoding="utf-8"))
    return data["pieces"]


def prefab_parts(prefab):
    """A prefab's drawn parts as the floor kits list them: mesh, lods, material, lodDistances."""
    import re
    text = (wa.ASSETS / prefab.removeprefix("Assets/")).read_text(encoding="utf-8")
    parts = []
    for match in re.finditer(r'<components:Mesh Mesh\.file="([^"]+)"[^>]*?Mesh\.gpuLod1Distance="([^"]+)" '
                             r'Mesh\.gpuLod2Distance="([^"]+)"\s*(/>|>(.*?)</components:Mesh>)\s*'
                             r'<components:Material Material\.materialAsset="([^"]+)"', text, re.S):
        mesh, near, far, _, levels, material = match.groups()
        lods = re.findall(r"<item>([^<]+)</item>", levels or "")
        while lods and lods[-1] == (lods[-2] if len(lods) > 1 else mesh):   # a level repeating the one before
            lods.pop()
        parts.append({"mesh": mesh, "lods": lods, "material": material.removeprefix("Engine/Core/"),
                      "lodDistances": [float(near), float(far)]})
    return parts


def write_floor_kits(done):
    """FloorKits/<Kit>/floorkit.json in the schema LoadBuildingFloorKit reads (name, use,
    layout, corridor, roomWidth, roomDepth, minDepth, partition, door, modules, rooms or
    items, props). A prop's "mesh" is the prefab's first level and "size" its footprint,
    as the assembler expects; the keys it does not read yet are written beside them:
    "prefab", "material", "lods", "lodDistances", "height", and "glass" (a second part).
    A group (GROUPS: a desk with its chair and computer, a table with its chairs) is one
    prop whose "parts" list its pieces with their offsets in the prop's frame; its "mesh"
    is its first piece's, so the assembler as it is would lay only that.
    Until BuildingAssembly::Build draws a floor kit prop on its own material with its own
    levels (today every placement is drawn on the facade kit's material, with levels only
    from the facade kit's "lods" table), these kits load and lay out but would draw the
    props untextured."""
    pieces = {"partition": "Assets/Buildings/FloorKits/Pieces/partition.mesh",
              "door": "Assets/Buildings/FloorKits/Pieces/door.mesh"}
    written = []
    for folder, spec in FLOOR_KITS.items():
        kit = {key: value for key, value in spec.items() if key not in ("rooms", "items")}
        kit.update({"partition": 0.12, "door": [1.0, 2.1], "modules": dict(pieces, door=FRAME)})
        # Its own floor, wall and ceiling materials (tools/apocalypse_interior_surfaces.py); the
        # ceiling is a face drawn under each slab.
        surfaces = interior_surfaces.kit_surfaces(folder)
        if surfaces:
            kit["modules"]["ceiling"] = interior_surfaces.CEILING
            kit["surfaces"] = surfaces
        leaf = DOOR_BY_USE.get(spec.get("use"), DOOR_DEFAULT)
        kit["doorLeaf"] = {"prefab": f"Assets/Apocalypse/Interiors/Doors/{leaf}.prefab",
                           "parts": prefab_parts(f"Assets/Apocalypse/Interiors/Doors/{leaf}.prefab"),
                           "hinge": DOOR_HINGE, "swing": DOOR_SWING}
        used, missing = [], set()

        def use(prop):
            if prop in PIECE_PROPS:
                if prop not in used:
                    used.append(prop)
                return True
            if prop in GROUPS:
                lacking = [name for name, *_ in GROUPS[prop] if name not in done]
                missing.update(lacking)
                if lacking:
                    return False
            elif prop not in done:
                missing.add(prop)
                return False
            if prop not in used:
                used.append(prop)
            return True
        if "rooms" in spec:
            kit["rooms"] = []
            for room in spec["rooms"]:
                entry = {key: value for key, value in room.items() if key != "props"}
                entry["props"] = [{"prop": prop, "at": at, "along": along} for prop, at, along in room["props"]
                                  if use(prop)]
                if entry["props"]:
                    kit["rooms"].append(entry)
        if "items" in spec:
            kit["items"] = [{"prop": prop, "at": at, ("offset" if at in ("core", "coreWall") else "spacing"): list(spacing)}
                            for prop, at, spacing in spec["items"] if use(prop)]
        kit["props"] = {}

        def describe(entry):
            # Levels switch by size on screen (tools/lod_policy.py), never nearer than its floor.
            out = {"mesh": entry["mesh"], "height": round(entry["size"][1], 2), "prefab": entry["prefab"],
                   "material": entry["material"], "lods": entry["lods"],
                   "lodDistances": [round(v, 1) for v in lod_policy.distances(max(entry["size"]))]}
            if "glass" in entry:
                out["glass"] = entry["glass"]
            return out
        for prop in sorted(used):
            if prop in PIECE_PROPS:
                kit["props"][prop] = dict(PIECE_PROPS[prop])
                continue
            if prop in GROUPS:
                members = group_members(done, prop)
                width, depth = group_size(done, prop)
                first = describe(done[members[0][0]])
                kit["props"][prop] = {
                    "mesh": first["mesh"], "size": [round(width + 0.04, 2), round(depth + 0.02, 2)],
                    "parts": [{"prop": name, "offset": [round(x, 3), round(y, 3), round(z, 3)], "yaw": yaw,
                               **describe(done[name])} for name, x, z, yaw, y in members]}
                continue
            entry = done[prop]
            # The footprint: a hair over the mesh so neighbours do not touch.
            kit["props"][prop] = {"mesh": entry["mesh"],
                                  "size": [round(entry["size"][0] + 0.04, 2), round(entry["size"][2] + 0.02, 2)],
                                  **{key: value for key, value in describe(entry).items() if key != "mesh"}}
        # Wrecked floors: the damage shares and the debris (ruin set pieces and clutter) as props.
        ruins = json.loads((wa.ASSETS / "Apocalypse" / "Ruins" / "pieces.json").read_text(encoding="utf-8"))
        debris = []
        for name in DEBRIS_RUINS:
            piece = ruins.get(name)
            if not piece:
                continue
            parts = prefab_parts(piece["prefab"])
            if not parts:
                continue
            kit["props"][name] = {"mesh": parts[0]["mesh"], "size": [round(piece["width"], 2), round(piece["depth"], 2)],
                                  "height": round(piece["height"], 2), "prefab": piece["prefab"], "parts": parts}
            debris.append(name)
        for name in dict.fromkeys(DEBRIS_CLUTTER + LITTER):
            if name in done and name not in GROUPS:
                if name not in kit["props"]:
                    entry = done[name]
                    kit["props"][name] = {"mesh": entry["mesh"],
                                          "size": [round(entry["size"][0] + 0.04, 2), round(entry["size"][2] + 0.02, 2)],
                                          **{key: value for key, value in describe(entry).items() if key != "mesh"}}
                if name in DEBRIS_CLUTTER:
                    debris.append(name)
        kit["damage"] = dict(DAMAGE, props=debris, litter=[name for name in LITTER if name in kit["props"]])
        if missing:
            print(f"  floor kit {folder}: not built, left out: {', '.join(sorted(missing))}")
        out = INTERIORS / "FloorKits" / folder / "floorkit.json"
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(kit, indent=2) + "\n", encoding="utf-8", newline="\n")
        written.append(folder)
    return written


def changes(asset):
    notes = []
    if any(key in asset for key in ("names", "drop", "objects", "crop")):
        notes.append("one object taken from the set")
    if asset["size"]:
        notes.append("scaled to real size")
    notes.append("reduced; materials re-baked into one texture atlas; detail levels by decimation")
    return "; ".join(notes)


def write_attribution(done):
    entries = catalogue()
    lines = ["# Interiors: third-party models and credits", "",
             "Written by `tools/apocalypse_interiors.py`; do not edit by hand. Models under CC BY must keep this",
             "credit wherever the game's credits are shown. Poly Haven models are downloaded from polyhaven.com;",
             "Sketchfab models from the Objaverse mirror (allenai/objaverse on Hugging Face). Prefab paths are",
             "under `Engine/Core/Assets/Apocalypse/Interiors/`.", "",
             "| Prefab | Title | Author | Licence | Page | Changes |", "|---|---|---|---|---|---|"]
    sources_md = DOWNLOADS / "sources.md"
    listed = sources_md.read_text(encoding="utf-8")
    added = []
    index = json.loads((POLYHAVEN / "models_index.json").read_text(encoding="utf-8"))
    for asset in ASSETS:
        if asset["name"] not in done:
            continue
        kind, _, rest = asset["source"].partition(":")
        prefab = f"`{asset['set']}/Prefabs/{asset['name']}.prefab`"
        if kind == "ph":
            info = index.get(rest, {})
            authors = ", ".join(info.get("authors", {}).keys()) or "Poly Haven"
            licence, link = LICENCES["CC0"]
            lines.append(f"| {prefab} | {info.get('name', rest)} | {authors} (Poly Haven) | [{licence}]({link}) | "
                         f"https://polyhaven.com/a/{rest} | {changes(asset)} |")
        else:
            stem, uid = rest.split(":")
            entry = entries[uid]
            licence, link = LICENCES[entry["lic"]]          # only the licences listed above are accepted
            title = entry["name"].replace("|", "/")
            lines.append(f"| {prefab} | {title} | {entry['user']} (Sketchfab) | [{licence}]({link}) | "
                         f"https://sketchfab.com/3d-models/{uid} | {changes(asset)} |")
            line = (f"| glb/int_{stem}.glb | {title} | {entry['user']} | {entry['lic']} | "
                    f"https://sketchfab.com/3d-models/{uid} |")
            if f"glb/int_{stem}.glb" not in listed and line not in added:
                added.append(line)
    lines += ["", "## Surface textures", "",
              "Floor, wall and ceiling materials (`tools/apocalypse_interior_surfaces.py`).", "",
              "| Textures (materials) | Title | Author | Licence | Page | Changes |", "|---|---|---|---|---|---|"]
    lines += interior_surfaces.write_attribution_rows()
    (INTERIORS / "ATTRIBUTION.md").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    if added:
        sources_md.write_text(listed.rstrip("\n") + "\n" + "\n".join(added) + "\n", encoding="utf-8", newline="\n")


# --- looking at the results ----------------------------------------------------------

def placed(done, name, x, z, yaw=0.0, y=0.0):
    entry = done[name]
    meshes = {"Body": str(wa.ASSETS.parent / entry["mesh"])}
    if "glass" in entry:
        meshes["Glass"] = str(wa.ASSETS.parent / entry["glass"]["mesh"])
    return {"meshes": meshes, "maps": entry["maps"], "at": [x, z], "yaw": yaw, "y": y}


def group_members(done, group):
    """A group's pieces as (prefab, x, z, yaw, y) in the group's frame: `on` (a piece's
    name) stands the piece on that one's top."""
    out = []
    for name, x, z, yaw, *on in GROUPS[group]:
        out.append((name, x, z, yaw, done[on[0]]["size"][1] if on else 0.0))
    return out


def footprint(done, name, x, z, yaw):
    """(x0, z0, x1, z1) of a prefab placed at (x, z) (its back's middle), turned yaw."""
    w, d = done[name]["size"][0], done[name]["size"][2]
    s, c = math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
    corners = [(x + px * c + pz * s, z - px * s + pz * c) for px in (-w / 2, w / 2) for pz in (0.0, d)]
    return (min(p[0] for p in corners), min(p[1] for p in corners), max(p[0] for p in corners),
            max(p[1] for p in corners))


def group_size(done, group):
    boxes = [footprint(done, name, x, z, yaw) for name, x, z, yaw, _ in group_members(done, group)]
    return 2 * max(max(-b[0], b[2]) for b in boxes), max(b[3] for b in boxes)


def expand(done, name, x, z, yaw=0.0, y=0.0):
    """Placements of a prefab or of a group's pieces at (x, z), turned yaw."""
    if name not in GROUPS:
        return [placed(done, name, x, z, yaw, y)] if name in done else []
    s, c = math.sin(math.radians(yaw)), math.cos(math.radians(yaw))
    return [placed(done, member, x + mx * c + mz * s, z - mx * s + mz * c, yaw + myaw, y + my)
            for member, mx, mz, myaw, my in group_members(done, name) if member in done]


def lineups(done):
    """Each set's prefabs in rows of about 9 m, fronts to the camera, beside a 1.8 m figure."""
    scenes = []
    for set_ in sorted({entry["set"] for entry in done.values()}):
        names = [asset["name"] for asset in ASSETS if asset["set"] == set_ and asset["name"] in done]
        rows, current, width = [], [], 0.0
        for name in names:
            w = done[name]["size"][0]
            if current and width + w > 9.0:
                rows.append(current)
                current, width = [], 0.0
            current.append(name)
            width += w + 0.35
        if current:
            rows.append(current)
        for index, names_in_row in enumerate(rows):
            x, props = 0.7, []
            for name in names_in_row:
                w = done[name]["size"][0]
                props.append(placed(done, name, x + w / 2, 0.0))
                x += w + 0.35
            depth = max(done[name]["size"][2] for name in names_in_row)
            scenes.append({"out": str(RENDERS / f"lineup_{set_}_{index + 1:02d}.png"), "props": props,
                           "figure": [0.2, 0.3], "room": [-0.4, 0.0, x + 0.2, depth + 2.5], "walls": "back",
                           "eye": [x * 0.5 - 0.6, 2.2, depth + 1.6 + x * 0.78], "target": [x * 0.5 - 0.1, 0.8, 0.3],
                           "size": [1600, 760], "names": names_in_row})
    return scenes


# Furnished rooms for a look at the prefabs together (--render rooms): props are
# (prefab or group, x, z, yaw[, y]) with the room's back wall on z = 0 and its left wall
# on x = 0; yaw 0 faces +z (out of the back wall), 90 faces +x, -90 faces -x.
ROOMS = {
    "studio": {
        "room": [0.0, 0.0, 6.0, 5.0], "walls": "back,left,right", "figure": [3.3, 3.9],
        "floor": (0.36, 0.27, 0.19),
        "props": [
            ("Bed_Double_Wood", 1.1, 0.0, 0), ("Nightstand_Classic", 2.3, 0.0, 0),
            ("FloorLamp_Pleated", 2.95, 0.05, 0),
            ("Wardrobe_Wood", 0.0, 3.2, 90), ("Dresser_Oak", 0.0, 4.6, 90),
            ("Sofa_Grey", 4.6, 0.0, 0), ("Rug_Qashqai", 4.6, 0.75, 0), ("CoffeeTable_Round", 4.6, 1.05, 0),
            ("Armchair_Classic", 3.1, 1.6, 55),
            ("Kitchen_Unit_Oven", 6.0, 3.3, -90), ("Fridge_Grey", 6.0, 4.6, -90),
            ("Microwave_Vintage", 5.95, 3.7, -90, 0.92),
            ("DiningSet_Small", 2.6, 3.0, 90), ("CardboardBox_Open", 1.0, 4.4, 20),
            ("Suitcase_Vintage", 1.6, 2.2, 160),
            ("Bookcase_Books", 6.0, 1.3, -90),
        ],
        "views": [((3.2, 2.5, 9.6), (3.0, 0.9, 1.6)), ((0.5, 1.7, 4.8), (4.6, 0.8, 0.9))],
    },
    "office": {
        "room": [0.0, 0.0, 7.0, 5.0], "walls": "back,left,right", "figure": [4.2, 3.4],
        "floor": (0.3, 0.32, 0.34),
        "props": [
            ("DeskSet_Steel", 1.2, 0.0, 0), ("DeskSet_Metal", 3.2, 0.0, 0), ("Filing_Grey", 4.5, 0.0, 0),
            ("Filing_Rusty", 5.0, 0.0, 0), ("Bookshelf_Worn", 6.1, 0.0, 0),
            ("Cabinet_Steel", 0.0, 2.6, 90), ("Copier", 0.0, 3.9, 90), ("WaterCooler", 7.0, 1.6, -90),
            ("Whiteboard_Wall", 7.0, 3.3, -90, 0.9), ("Plant_Tall_White", 6.5, 4.5, 0),
            ("Cubicle_L", 2.4, 4.9, 180), ("Chair_Visitor_Blue", 5.6, 2.2, -120), ("Bin_Pedal", 4.1, 0.3, 0),
            ("PaperCardboard_Pile", 5.0, 3.0, 30),
        ],
        "views": [((3.6, 2.6, 9.8), (3.4, 0.9, 1.5)), ((6.4, 1.7, 4.6), (1.6, 0.8, 0.8))],
    },
    "grocery": {
        "room": [0.0, 0.0, 10.0, 8.0], "walls": "back,left", "figure": [5.6, 5.4],
        "floor": (0.5, 0.5, 0.47),
        "props": [
            ("Fridge_Showcase", 1.6, 0.0, 0), ("Fridge_GlassDoor_Double", 4.0, 0.0, 0),
            ("Fridge_OpenChiller", 5.6, 0.0, 0),
            ("Shelving_Stocked", 7.4, 0.0, 0), ("Freezer_Chest", 9.0, 0.0, 0),
            ("Gondola_Green", 1.6, 2.2, 0), ("Gondola_Green", 2.6, 2.2, 0), ("Gondola_Green", 3.6, 2.2, 0),
            ("Gondola_Green", 4.6, 2.2, 0), ("Gondola_Dirty", 7.6, 2.2, 0),
            ("Gondola_Single", 0.0, 2.6, 90), ("ProduceCrates_Pile", 0.0, 5.4, 90), ("ProduceTable", 2.2, 4.4, 0),
            ("Crate_Pears", 2.0, 4.6, 0, 0.8), ("Crate_Peppers", 2.6, 4.6, 0, 0.8),
            ("Checkout_Double", 7.2, 4.6, 0), ("Cart_Shopping", 4.2, 5.2, 200), ("Cart_Shopping", 3.4, 6.4, 150),
            ("Basket_Rolling", 5.0, 6.6, 40), ("Pallet_Boxes", 9.2, 2.6, 0), ("AntiTheftGate", 5.0, 7.6, 90),
            ("Freezer_Island_Worn", 4.5, 4.4, 0),
        ],
        "views": [((5.0, 3.4, 14.5), (5.0, 0.9, 2.4)), ((1.0, 1.7, 7.4), (6.0, 0.9, 2.0))],
    },
}


def rooms(done):
    scenes = []
    for name, room in ROOMS.items():
        props = [p for prop, x, z, yaw, *rest in room["props"] for p in expand(done, prop, x, z, yaw, *rest)]
        missing = [prop for prop, *_ in room["props"] if prop not in done and prop not in GROUPS]
        if missing:
            print(f"  room {name}: not built: {', '.join(sorted(set(missing)))}")
        for index, (eye, target) in enumerate(room["views"]):
            scenes.append({"out": str(RENDERS / f"room_{name}_{index + 1}.png"), "props": props,
                           "figure": room.get("figure"), "room": room["room"],
                           "walls": room.get("walls", "back,left"),
                           "eye": eye, "target": target, "size": [1600, 900], "lens": room.get("lens", 24.0),
                           "floor": room.get("floor", (0.42, 0.4, 0.37))})
    return scenes


def render(which, done):
    RENDERS.mkdir(parents=True, exist_ok=True)
    scenes = lineups(done) if which in ("all", "lineups") else []
    scenes += rooms(done) if which in ("all", "rooms") else []
    job_path = WORK / "job_render.json"
    job_path.write_text(json.dumps({"mode": "render", "scenes": scenes}, indent=1), encoding="utf-8")
    result = subprocess.run([str(blender()), "--background", "--python", str(SCRIPT), "--", str(job_path)],
                            capture_output=True, text=True, encoding="utf-8", errors="replace")
    made = [line for line in result.stdout.splitlines() if line.startswith("RENDERED")]
    if len(made) != len(scenes):
        print(result.stdout[-3000:], result.stderr[-2000:])
    for scene in scenes:
        if "names" in scene:
            print(f"{Path(scene['out']).name}: {', '.join(scene['names'])}")
        else:
            print(Path(scene["out"]).name)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="comma-separated prefab names")
    parser.add_argument("--set", dest="sets", help="comma-separated sets")
    parser.add_argument("--force", action="store_true", help="run the Blender import again")
    parser.add_argument("--jobs", type=int, default=4, help="Blender imports at a time")
    parser.add_argument("--kits", action="store_true", help="pieces.json, floor kits and credits only")
    parser.add_argument("--floor-kits", action="store_true", help="the floor kits only, from pieces.json (no "
                        ".local work files needed), and the generated elevator doors")
    parser.add_argument("--doors", action="store_true", help="model the interior door leaves and the door frame "
                        "(Blender), then the floor kits")
    parser.add_argument("--render", nargs="?", const="all", choices=("all", "lineups", "rooms"),
                        help="render the built prefabs (lineups by set, furnished rooms) and stop")
    args = parser.parse_args()
    if args.render:
        done = done_entries()
        if args.sets and args.render == "lineups":
            done = {name: entry for name, entry in done.items() if entry["set"] in args.sets.split(",")}
        render(args.render, done)
        return
    if args.floor_kits:
        write_elevator_doors()
        changed = write_lighting(catalogue_entries())
        kits = write_floor_kits(catalogue_entries())
        print(f"floor kits: {', '.join(kits)}; lighting written to {changed} materials and prefabs")
        return
    names = [asset["name"] for asset in ASSETS]
    if len(set(names)) != len(names):
        raise SystemExit("ASSETS: a prefab name is used twice")
    if args.doors:
        report = write_interior_doors()
        write_door_frame()
        print(f"interior doors: {', '.join(report)}; frame {FRAME}")
    if not args.kits and not args.doors:
        wanted = set(args.only.split(",")) if args.only else None
        sets = set(args.sets.split(",")) if args.sets else None
        todo = [asset for asset in ASSETS
                if (not wanted or asset["name"] in wanted) and (not sets or asset["set"] in sets)]
        glass = wa.write_material(INTERIORS / "Materials" / "interior_glass_dusty.material", **GLASS)

        def one(asset):
            try:
                entry = build(asset, args.force, glass)
                print(f"{asset['name']}: {entry['size'][0]:.2f} wide, {entry['size'][1]:.2f} high, "
                      f"{entry['size'][2]:.2f} deep; {' / '.join(str(c) for c in entry['triangles'])} triangles",
                      flush=True)
            except Exception as failure:
                print(f"{asset['name']}: FAILED {str(failure)[-1500:]}", flush=True)
        with ThreadPoolExecutor(max(args.jobs, 1)) as pool:
            list(pool.map(one, todo))
    done = done_entries()
    write_pieces(done)
    write_elevator_doors()
    write_lighting(done)
    kits = write_floor_kits(done)
    write_attribution(done)
    print(f"{len(done)} of {len(ASSETS)} prefabs; floor kits: {', '.join(kits) or 'none'}; "
          f"pieces.json and ATTRIBUTION.md under {INTERIORS.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
