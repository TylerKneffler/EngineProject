"""Interior furniture and fittings: found models turned into engine meshes and baked
textures, inside Blender (.claude/rules/modelling-assets.md). Driven by
tools/apocalypse_interiors.py, which holds the table of models and cooks what this writes.

Run: blender --background --python tools/blender/interiors.py -- <job.json>

job "mode":
  "import" (default)  one model -> <out>/<name>_<Part>_LOD<k>.mesh, baked PNGs, a .blend
                      and <work>/<name>.json:
      source   a .glb or .gltf;  name;  out;  work;
      levels   triangle targets per level;  texture  the atlas size;
      names / drop   patterns: only (or not) the mesh objects whose name, or a parent's,
               matches;  objects  indices in name order;
      rotate   [x, y, z] degrees (a model lying down);  yaw  degrees about Z that turn
               the source's front to Blender's +Y (the engine's +z);
      crop     {"low": [x, y, z], "high": [x, y, z]} shares of the turned bounds kept;
      size     {"height" | "width" | "depth": metres}: the real size the model is scaled
               to (none: the source's own scale, right for Poly Haven);
      glass    true: glass materials become their own part (a display case's panes);
      cutout   true: alpha-textured materials are cut-outs (leaves): an alpha map is baked;
      flat     roughness of a model without materials worth baking (not used otherwise).
    The model ends in the floor kits' prop frame: its back at engine z = 0, facing +z,
    centred on x, standing on y = 0.
    Steps: join, turn, scale, place; weld; reduce to the first level's triangle count;
    one new UV atlas with every material baked into it (colour, metal, roughness,
    tangent normals, occlusion: tools/blender/import_vehicle.py's bake); further levels
    by decimation of the atlas-mapped mesh; native meshes (Blender (x, y, z) -> engine
    (x, z, y), winding reversed).
  "preview"           candidates before use: for each of "sources" [[path, out png], ...]
      one render in a fixed frame (camera at Blender -Y, a red wedge on the floor at the
      -Y side, an orange 1.8 m figure beside) and a MODEL line with size, triangles and
      mesh objects.
  "render"            finished props from their engine meshes: "scenes": [{"out": png,
      "props": [{"meshes": {part: mesh path}, "maps": {...}, "at": [x, z], "yaw": deg}],
      "figure": [x, z] or null, "room": [x0, z0, x1, z1] or null, "eye": [x, y, z],
      "target": [x, y, z], "size": [w, h]}], all in the engine's frame.
"""

import json
import math
import re
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import woodland_assets as wa  # noqa: E402

GLASS_NAME = re.compile(r"glass|window|vitre|verre", re.I)


# --- helpers copied from tools/blender/import_vehicle.py (the vehicles' importer), so
# this script does not move when that one does ----------------------------------------

def activate(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def principled(mat):
    if not mat or not mat.use_nodes:
        return None
    return next((n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)


def is_glass(mat):
    if mat is None:
        return False
    if GLASS_NAME.search(mat.name):
        return True
    node = principled(mat)
    if node is None:
        return False
    alpha = node.inputs["Alpha"]
    transmission = node.inputs.get("Transmission Weight") or node.inputs.get("Transmission")
    if not alpha.is_linked and alpha.default_value < 0.9:
        return True
    return bool(transmission and not transmission.is_linked and transmission.default_value > 0.5)


def bounds(objects):
    low, high = Vector((1e9,) * 3), Vector((-1e9,) * 3)
    for obj in objects:
        for vertex in obj.data.vertices:
            p = obj.matrix_world @ vertex.co
            low, high = Vector(map(min, low, p)), Vector(map(max, high, p))
    return low, high


def triangle_count(obj):
    obj.data.calc_loop_triangles()
    return len(obj.data.loop_triangles)


def box_of(objects):
    """World bounds of objects from their bounding boxes."""
    low, high = Vector((1e9,) * 3), Vector((-1e9,) * 3)
    for obj in objects:
        for corner in obj.bound_box:
            p = obj.matrix_world @ Vector(corner)
            low, high = Vector(map(min, low, p)), Vector(map(max, high, p))
    return low, high


def separate_glass(obj, solid=None):
    slots = [i for i, slot in enumerate(obj.material_slots)
             if is_glass(slot.material) and not (solid and solid.search(slot.material.name))]
    if not slots:
        return None
    for polygon in obj.data.polygons:
        polygon.select = polygon.material_index in slots
    if not any(p.select for p in obj.data.polygons):
        return None
    if all(p.select for p in obj.data.polygons):
        return None      # an all-glass source is not a vehicle body: leave it
    activate(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_mode(type="FACE")
    before = set(bpy.data.objects)
    bpy.ops.mesh.separate(type="SELECTED")
    bpy.ops.object.mode_set(mode="OBJECT")
    glass = (set(bpy.data.objects) - before).pop()
    glass.name = "Glass"
    return glass


def cycles_scene():
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        preferences.compute_device_type = "OPTIX"
        preferences.get_devices()
        for device in preferences.devices:
            device.use = True
        scene.cycles.device = "GPU"
    except Exception as failure:
        print("baking on the CPU:", failure)
    return scene


def new_atlas(obj):
    """A new UV layer "Atlas" on obj, unwrapped and active (the layer baked into)."""
    obj.data.uv_layers.new(name="Atlas")
    obj.data.uv_layers.active = obj.data.uv_layers["Atlas"]
    activate(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.003)
    bpy.ops.object.mode_set(mode="OBJECT")
    obj.data.uv_layers.active = obj.data.uv_layers["Atlas"]


def save_png(image, path):
    image.filepath_raw = str(path)
    image.file_format = "PNG"
    image.save()
    return str(path)


def bake(obj, work, name, size, cutout=False):
    """One atlas for the whole object; its materials baked into colour, metal, roughness,
    normal and occlusion images. Returns {map: png path}. `cutout`: alpha-textured
    materials are cut-outs (leaves, wire baskets): their alpha is baked as its own map
    instead of the colour being baked as seen through them."""
    scene = cycles_scene()
    mesh = obj.data
    # The atlas is the layer baked into (the active one); the materials go on reading
    # the source's layer (the render one). Layers are looked up by name each time: the
    # references do not survive a mode switch.
    source_uv = mesh.uv_layers.active.name if mesh.uv_layers.active else None
    new_atlas(obj)
    mesh = obj.data
    if source_uv:
        mesh.uv_layers[source_uv].active_render = True

    targets, surfaces = [], []
    for slot in obj.material_slots:
        mat = slot.material
        if mat is None:
            continue
        mat.use_nodes = True
        tree = mat.node_tree
        node = tree.nodes.new("ShaderNodeTexImage")
        tree.nodes.active = node
        targets.append(node)
        output = next((n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
        surfaces.append((mat, output, output.inputs["Surface"].links[0].from_socket
                         if output and output.inputs["Surface"].is_linked else None))

    # Alpha-textured materials (lettering on quads laid over the body): the colour is
    # baked as seen, the quad's clear parts showing the body behind them.
    through = not cutout and any(principled(mat) and principled(mat).inputs["Alpha"].is_linked
                                 for mat, _, _ in surfaces)

    def run(kind, tag, colour_space, samples, emit_input=None, see_through=False):
        image = bpy.data.images.new(f"{name}_{tag}", size, size, alpha=False)
        image.colorspace_settings.name = colour_space
        for node in targets:
            node.image = image
        added = []
        if emit_input:
            for mat, output, _ in surfaces:
                shader = principled(mat)
                if not (shader and output):
                    continue
                nodes, links = mat.node_tree.nodes, mat.node_tree.links
                emission = nodes.new("ShaderNodeEmission")
                socket = shader.inputs[emit_input]
                if socket.is_linked:
                    links.new(socket.links[0].from_socket, emission.inputs["Color"])
                else:
                    value = socket.default_value
                    emission.inputs["Color"].default_value = (tuple(value)[:3] + (1.0,) if hasattr(value, "__len__")
                                                              else (value, value, value, 1.0))
                added.append((mat, emission))
                alpha = shader.inputs["Alpha"]
                if see_through and alpha.is_linked:
                    clear, mix = nodes.new("ShaderNodeBsdfTransparent"), nodes.new("ShaderNodeMixShader")
                    links.new(alpha.links[0].from_socket, mix.inputs[0])
                    links.new(clear.outputs[0], mix.inputs[1])
                    links.new(emission.outputs[0], mix.inputs[2])
                    links.new(mix.outputs[0], output.inputs["Surface"])
                    added += [(mat, clear), (mat, mix)]
                else:
                    links.new(emission.outputs[0], output.inputs["Surface"])
        scene.cycles.samples = samples
        activate(obj)
        if see_through:
            denoise, scene.cycles.use_denoising = scene.cycles.use_denoising, False
            bpy.ops.object.bake(type="COMBINED", margin=8, use_clear=True)
            scene.cycles.use_denoising = denoise
        else:
            bpy.ops.object.bake(type=kind, margin=8, use_clear=True)
        for (mat, output, original), _ in zip(surfaces, range(len(surfaces))):
            if emit_input and output and original:
                mat.node_tree.links.new(original, output.inputs["Surface"])
        for mat, node in added:
            mat.node_tree.nodes.remove(node)
        return save_png(image, Path(work) / f"{name}_{tag}.png")

    maps = {
        "color": run("EMIT", "color", "sRGB", 8 if through else 1, "Base Color", through),
        "metal": run("EMIT", "metal", "Non-Color", 1, "Metallic"),
        "rough": run("ROUGHNESS", "rough", "Non-Color", 1),
        "normal": run("NORMAL", "normal", "Non-Color", 1),
        "ao": run("AO", "ao", "Non-Color", 48),
    }
    if cutout:
        maps["alpha"] = run("EMIT", "alpha", "Non-Color", 1, "Alpha")
    # The atlas is the mesh's one UV map from here on.
    for layer_name in [l.name for l in mesh.uv_layers if l.name != "Atlas"]:
        mesh.uv_layers.remove(mesh.uv_layers[layer_name])
    mesh.uv_layers.active = mesh.uv_layers["Atlas"]
    return maps


def write_mesh(obj, path):
    """The object as a native .mesh in the engine's frame."""
    mesh = obj.data
    mesh.calc_loop_triangles()
    world = np.array(obj.matrix_world)
    count = len(mesh.loops)
    positions = np.zeros(len(mesh.vertices) * 3)
    mesh.vertices.foreach_get("co", positions)
    positions = positions.reshape(-1, 3) @ world[:3, :3].T + world[:3, 3]
    loop_vertex = np.zeros(count, dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_vertex)
    normals = np.zeros(count * 3)
    mesh.corner_normals.foreach_get("vector", normals)
    normals = normals.reshape(-1, 3) @ world[:3, :3].T
    uvs = np.zeros(count * 2)
    if mesh.uv_layers.active:
        mesh.uv_layers.active.data.foreach_get("uv", uvs)
    uvs = uvs.reshape(-1, 2)
    triangles = np.zeros(len(mesh.loop_triangles) * 3, dtype=np.int64)
    mesh.loop_triangles.foreach_get("loops", triangles)
    p, n = positions[loop_vertex], wa.normalize(normals)
    # Blender (x right, y forward, z up; right-handed) -> engine (x right, y up, the nose
    # toward +z; left-handed: lettering came out mirrored with the right-handed mapping),
    # so the triangles' winding is reversed below.
    p = np.stack([p[:, 0], p[:, 2], p[:, 1]], axis=1)
    n = np.stack([n[:, 0], n[:, 2], n[:, 1]], axis=1)
    uv = np.stack([uvs[:, 0], 1.0 - uvs[:, 1]], axis=1)
    rows = np.round(np.concatenate([p, n, uv], axis=1), 5)
    unique, inverse = np.unique(rows, axis=0, return_inverse=True)
    mb = wa.MeshBuilder()
    mb.p = [tuple(r) for r in unique[:, 0:3].tolist()]
    mb.n = [tuple(r) for r in unique[:, 3:6].tolist()]
    mb.uv = [tuple(r) for r in unique[:, 6:8].tolist()]
    mb.c = [(1.0, 1.0, 1.0, 1.0)] * len(unique)
    mb.t = [None] * len(unique)
    mb.idx = [tuple(r) for r in inverse.reshape(-1)[triangles].reshape(-1, 3)[:, ::-1].tolist()]
    mb.write_native(Path(path))
    return len(mb.idx)


def lineage(obj):
    while obj:
        yield obj.name
        obj = obj.parent


def load(source):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(source))
    return sorted((o for o in bpy.context.scene.objects if o.type == "MESH"), key=lambda o: o.name)


def smooth_by_angle(obj, degrees=38.0):
    """Shading normals from the faces: smooth, split where faces meet sharper than `degrees`."""
    mesh = obj.data
    activate(obj)
    if mesh.has_custom_normals:
        bpy.ops.mesh.customdata_custom_splitnormals_clear()
    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
    mesh.set_sharp_from_angle(angle=math.radians(degrees))
    mesh.update()


def reduced(obj, target):
    """A copy of obj at about `target` triangles (a plain copy when it has no more)."""
    have = triangle_count(obj)
    copy = obj.copy()
    copy.data = obj.data.copy()
    bpy.context.scene.collection.objects.link(copy)
    if have > target * 1.08:
        collapse(copy, target)
        # A model of many small closed pieces (keys, bolts, rollers) stalls: edge collapse
        # leaves each piece its last few triangles. The smallest loose pieces go, in steps,
        # until the rest reduces.
        for share in (0.008, 0.016, 0.03, 0.05):
            if triangle_count(copy) <= target * 1.25:
                break
            drop_small_pieces(copy, share * max(copy.dimensions))
            collapse(copy, target)
        smooth_by_angle(copy)
    return copy


def collapse(obj, target):
    have = triangle_count(obj)
    if have <= target * 1.08:
        return
    modifier = obj.modifiers.new("Decimate", "DECIMATE")
    modifier.ratio = target / have
    modifier.use_collapse_triangulate = True
    activate(obj)
    bpy.ops.object.modifier_apply(modifier=modifier.name)


def drop_small_pieces(obj, limit):
    """Removes the connected pieces of obj's mesh whose bounds are smaller than `limit`
    across (never the largest piece)."""
    mesh = obj.data
    count = len(mesh.vertices)
    edges = np.zeros(len(mesh.edges) * 2, dtype=np.int64)
    mesh.edges.foreach_get("vertices", edges)
    e0, e1 = edges[0::2], edges[1::2]
    label = np.arange(count)
    while True:                                   # connected pieces: the lowest vertex index spreads
        low = np.minimum(label[e0], label[e1])
        spread = label.copy()
        np.minimum.at(spread, e0, low)
        np.minimum.at(spread, e1, low)
        for _ in range(6):
            spread = spread[spread]
        if np.array_equal(spread, label):
            break
        label = spread
    co = np.zeros(count * 3)
    mesh.vertices.foreach_get("co", co)
    co = co.reshape(-1, 3)
    low = np.full((count, 3), np.inf)
    high = np.full((count, 3), -np.inf)
    np.minimum.at(low, label, co)
    np.maximum.at(high, label, co)
    across = np.linalg.norm(high - low, axis=1)[label]
    small = across < limit
    small[label == np.bincount(label).argmax()] = False
    if not small.any():
        return
    activate(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_mode(type="VERT")
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
    mesh.vertices.foreach_set("select", small)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.delete(type="VERT")
    bpy.ops.object.mode_set(mode="OBJECT")


def import_model(job):
    name, work, out = job["name"], Path(job["work"]), Path(job["out"])
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    meshes = load(job["source"])
    keep = meshes
    if job.get("objects") is not None:
        keep = [meshes[i] for i in job["objects"]]
    if job.get("names") or job.get("drop"):
        names = re.compile(job["names"], re.I) if job.get("names") else None
        drop = re.compile(job["drop"], re.I) if job.get("drop") else None
        keep = [o for o in keep if (names is None or any(names.search(n) for n in lineage(o)))
                and not (drop and any(drop.search(n) for n in lineage(o)))]
    if not keep:
        raise SystemExit("no mesh object is left: " + json.dumps([" < ".join(lineage(o)) for o in meshes]))
    for obj in meshes:
        if obj not in keep:
            bpy.data.objects.remove(obj, do_unlink=True)
    # One UV map per object under one name, so the join keeps one layer (differently named
    # layers pile up, and at eight there is no room for the atlas).
    for obj in keep:
        layers = obj.data.uv_layers
        if len(layers):
            used = (layers.active or layers[0]).name
            for other in [layer.name for layer in layers if layer.name != used]:
                layers.remove(layers[other])
            layers[0].name = "UVMap"
    activate(keep[0])
    for obj in keep:
        obj.select_set(True)
    if len(keep) > 1:
        bpy.ops.object.join()
    body = bpy.context.active_object
    body.name = name
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    turn = Matrix.Identity(4)
    for angle, axis in zip(job.get("rotate") or (0, 0, 0), "XYZ"):
        turn = Matrix.Rotation(math.radians(angle), 4, axis) @ turn
    body.matrix_world = Matrix.Rotation(math.radians(job.get("yaw", 0.0)), 4, "Z") @ turn @ body.matrix_world
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    low, high = bounds([body])
    if job.get("crop"):
        span = high - low
        crop_low = np.array([low[i] + job["crop"]["low"][i] * span[i] for i in range(3)])
        crop_high = np.array([low[i] + job["crop"]["high"][i] * span[i] for i in range(3)])
        co = np.zeros(len(body.data.vertices) * 3)
        body.data.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        outside = np.any((co < crop_low) | (co > crop_high), axis=1)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_mode(type="VERT")
        bpy.ops.mesh.select_all(action="DESELECT")
        bpy.ops.object.mode_set(mode="OBJECT")
        body.data.vertices.foreach_set("select", outside)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.delete(type="VERT")
        bpy.ops.object.mode_set(mode="OBJECT")
        low, high = bounds([body])
    size = job.get("size") or {}
    scale = (size["height"] / (high.z - low.z) if "height" in size else
             size["width"] / (high.x - low.x) if "width" in size else
             size["depth"] / (high.y - low.y) if "depth" in size else job.get("scale", 1.0))
    # The prop frame: centred on x, the back (lowest Blender y) on 0, standing on the floor.
    body.matrix_world = (Matrix.Scale(scale, 4) @ Matrix.Translation((-(low.x + high.x) / 2, -low.y, -low.z))
                         @ body.matrix_world)
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    activate(body)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.remove_doubles(threshold=0.0002)
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
    source_triangles = triangle_count(body)
    if not any(slot.material for slot in body.material_slots):
        plain = bpy.data.materials.new(name)
        plain.use_nodes = True
        principled(plain).inputs["Roughness"].default_value = job.get("flat", 0.7)
        body.data.materials.clear()
        body.data.materials.append(plain)
    levels = job["levels"]
    first = reduced(body, levels[0])
    bpy.data.objects.remove(body, do_unlink=True)
    body = first
    body.name = name
    glass = separate_glass(body) if job.get("glass") else None
    maps = bake(body, work, name, job.get("texture", 1024), bool(job.get("cutout")))
    low, high = bounds([body] + ([glass] if glass else []))
    report = {"name": name, "size": [high.x - low.x, high.z - low.z, high.y - low.y],
              "low": [low.x, low.z, low.y], "high": [high.x, high.z, high.y], "maps": maps,
              "parts": {"Body": []}, "source_triangles": source_triangles,
              "materials": [slot.material.name for slot in body.material_slots if slot.material]}
    full = triangle_count(body)
    for level, target in enumerate(levels):
        piece = body if level == 0 else reduced(body, target)
        report["parts"]["Body"].append(write_mesh(piece, out / f"{name}_Body_LOD{level}.mesh"))
        if piece is not body:
            bpy.data.objects.remove(piece, do_unlink=True)
        if glass:
            share = min(target / max(full, 1), 1.0)
            piece = reduced(glass, max(int(triangle_count(glass) * share), 12))
            report["parts"].setdefault("Glass", []).append(
                write_mesh(piece, out / f"{name}_Glass_LOD{level}.mesh"))
            bpy.data.objects.remove(piece, do_unlink=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(work / f"{name}.blend"))
    (work / f"{name}.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    print("IMPORTED", json.dumps({k: report[k] for k in ("name", "size", "parts", "source_triangles")}))


# --- looking at things ----------------------------------------------------------------

def stage(width, height, samples=24):
    scene = cycles_scene()
    scene.cycles.samples = samples
    scene.render.resolution_x, scene.render.resolution_y = width, height
    world = bpy.data.worlds.new("Sky")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (0.62, 0.65, 0.7, 1)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.9
    scene.world = world
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 3.0
    sun.data.angle = math.radians(8)
    sun.rotation_euler = (math.radians(52), 0, math.radians(-28))
    scene.collection.objects.link(sun)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    return scene, camera


def plain(name, colour, rough=0.8):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    shader = principled(material)
    shader.inputs["Base Color"].default_value = (*colour, 1.0)
    shader.inputs["Roughness"].default_value = rough
    return material


def box(name, low, high, material):
    """An axis-aligned box in Blender's frame."""
    bpy.ops.mesh.primitive_cube_add(size=1.0)
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = [max(h - l, 1e-4) for l, h in zip(low, high)]
    obj.location = [(l + h) / 2 for l, h in zip(low, high)]
    obj.data.materials.append(material)
    return obj


def figure(x, y):
    """A 1.8 m stand-in for a person at Blender (x, y): legs, torso, head."""
    orange = plain("Figure", (0.9, 0.4, 0.08))
    box("legs", (x - 0.17, y - 0.1, 0.0), (x + 0.17, y + 0.1, 0.9), orange)
    box("torso", (x - 0.23, y - 0.12, 0.9), (x + 0.23, y + 0.12, 1.52), orange)
    box("head", (x - 0.09, y - 0.1, 1.56), (x + 0.09, y + 0.1, 1.8), orange)


def look(camera, eye, target, lens=35.0):
    camera.location = eye
    camera.rotation_euler = (Vector(target) - Vector(eye)).to_track_quat("-Z", "Y").to_euler()
    camera.data.lens = lens
    camera.data.clip_start, camera.data.clip_end = 0.05, 500.0


def preview(job):
    for source, out in job["sources"]:
        try:
            meshes = load(source)
        except Exception as failure:
            print(f"MODEL {source}: FAILED {failure}")
            continue
        low, high = box_of(meshes) if meshes else (Vector((0, 0, 0)), Vector((1, 1, 1)))
        size, centre = high - low, (low + high) / 2
        triangles = sum(triangle_count(o) for o in meshes)
        listing = []
        for obj in meshes[:job.get("list", 30)]:
            a, b = box_of([obj])
            listing.append(f"{' < '.join(lineage(obj))} [{triangle_count(obj)}t "
                           f"{b.x - a.x:.2f} {b.y - a.y:.2f} {b.z - a.z:.2f} @ {(a.x + b.x) / 2:.2f} {(a.y + b.y) / 2:.2f}]")
        images = sorted({(i.size[0], i.size[1]) for i in bpy.data.images if i.size[0]})
        print(f"MODEL {Path(source).stem}: {size.x:.3f} x {size.y:.3f} x {size.z:.3f} (x y z), {triangles} tris, "
              f"{len(meshes)} meshes, {len(bpy.data.materials)} materials, textures {images}")
        for line in listing:
            print("   ", line.encode("ascii", "replace").decode())
        scene, camera = stage(640, 480, 16)
        span = max(size)
        red = plain("Front", (0.9, 0.05, 0.05))
        # A red wedge on the floor at the -Y side, pointing away from the model.
        mesh = bpy.data.meshes.new("wedge")
        w = 0.12 * span
        mesh.from_pydata([(centre.x - w, low.y - 0.3 * w, low.z), (centre.x + w, low.y - 0.3 * w, low.z),
                          (centre.x, low.y - 2.3 * w, low.z)], [], [(0, 1, 2)])
        wedge = bpy.data.objects.new("wedge", mesh)
        wedge.data.materials.append(red)
        scene.collection.objects.link(wedge)
        eye = centre + Vector((0.75, -1.25, 0.55)) * span * 1.15
        look(camera, eye, centre)
        camera.data.clip_start, camera.data.clip_end = span * 0.01, span * 30.0   # sources come in any unit
        scene.render.filepath = str(out)
        bpy.ops.render.render(write_still=True)


def engine_object(name, path, material):
    """A native .mesh as a Blender object (engine (x, y, z) -> Blender (x, z, y))."""
    p, n, uv, _, idx = wa.read_native_mesh(Path(path))
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(p[:, [0, 2, 1]].tolist(), [], idx[:, ::-1].tolist())
    layer = mesh.uv_layers.new(name="UV")
    loops = np.zeros(len(mesh.loops), dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loops)
    layer.data.foreach_set("uv", np.stack([uv[loops, 0], 1.0 - uv[loops, 1]], axis=1).reshape(-1))
    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))
    mesh.normals_split_custom_set_from_vertices(n[:, [0, 2, 1]].tolist())
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def baked_material(name, maps):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree, shader = material.node_tree, principled(material)

    def image(key, colour_space):
        node = tree.nodes.new("ShaderNodeTexImage")
        node.image = bpy.data.images.load(maps[key], check_existing=True)
        node.image.colorspace_settings.name = colour_space
        return node
    tree.links.new(image("color", "sRGB").outputs["Color"], shader.inputs["Base Color"])
    tree.links.new(image("rough", "Non-Color").outputs["Color"], shader.inputs["Roughness"])
    tree.links.new(image("metal", "Non-Color").outputs["Color"], shader.inputs["Metallic"])
    bump = tree.nodes.new("ShaderNodeNormalMap")
    tree.links.new(image("normal", "Non-Color").outputs["Color"], bump.inputs["Color"])
    tree.links.new(bump.outputs["Normal"], shader.inputs["Normal"])
    if "alpha" in maps:
        tree.links.new(image("alpha", "Non-Color").outputs["Color"], shader.inputs["Alpha"])
    return material


def render(job):
    for shot in job["scenes"]:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        width, height = shot.get("size", (1280, 720))
        scene, camera = stage(width, height, shot.get("samples", 32))
        glass = plain("Glass", (0.5, 0.56, 0.55), 0.1)
        principled(glass).inputs["Alpha"].default_value = 0.3
        materials = {}
        for index, prop in enumerate(shot["props"]):
            key = prop["maps"]["color"]
            if key not in materials:
                materials[key] = baked_material(f"m{index}", prop["maps"])
            for part, path in prop["meshes"].items():
                obj = engine_object(f"p{index}_{part}", path, glass if part == "Glass" else materials[key])
                obj.location = (prop["at"][0], prop["at"][1], prop.get("y", 0.0))
                obj.rotation_euler = (0, 0, -math.radians(prop.get("yaw", 0.0)))
        if shot.get("figure"):
            figure(*shot["figure"])
        floor = plain("Floor", tuple(shot.get("floor", (0.42, 0.4, 0.37))), 0.9)
        room = shot.get("room")
        if room:
            x0, z0, x1, z1 = room
            box("floor", (x0, z0, -0.05), (x1, z1, 0.0), floor)
            wall = plain("Wall", (0.72, 0.7, 0.66), 0.95)
            for side in shot.get("walls", "back,left").split(","):
                if side == "back":
                    box("wall", (x0, z0 - 0.12, 0.0), (x1, z0, 2.7), wall)
                elif side == "left":
                    box("wall", (x0 - 0.12, z0, 0.0), (x0, z1, 2.7), wall)
                elif side == "right":
                    box("wall", (x1, z0, 0.0), (x1 + 0.12, z1, 2.7), wall)
        else:
            box("floor", (-40, -40, -0.05), (40, 40, 0.0), floor)
        eye, target = shot["eye"], shot["target"]
        look(camera, (eye[0], eye[2], eye[1]), (target[0], target[2], target[1]), shot.get("lens", 35.0))
        scene.render.filepath = shot["out"]
        bpy.ops.render.render(write_still=True)
        print("RENDERED", shot["out"])


if __name__ == "__main__":
    job = json.loads(Path(sys.argv[sys.argv.index("--") + 1]).read_text(encoding="utf-8"))
    {"import": import_model, "preview": preview, "render": render}[job.get("mode", "import")](job)
