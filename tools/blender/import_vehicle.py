"""Turns a downloaded vehicle model into engine meshes and baked textures, inside Blender
(.claude/rules/modelling-assets.md). Driven by tools/apocalypse_vehicle_models.py, which
holds the table of models and cooks what this writes.

Run: blender --background --python tools/blender/import_vehicle.py -- <job.json>
job: source (glb), name, out (folder for <name>_<Part>_LOD<k>.mesh), work (folder for
     the baked PNGs, the .blend and <name>.json), length (metres, nose to tail), yaw
     (degrees about Z that turn the source's nose to +Y), objects (optional: only the
     mesh objects whose index, in name order, is listed: a file holding several
     vehicles), levels (triangle targets), texture (bake size).
     Optional, for a pack of vehicles in one file:
       cluster  the vehicle to take, by the name of its node (vehicle_clusters below;
                "list": true prints the file's clusters and stops);
       align    true: the footprint's long side is turned to Y before `yaw`, which is
                then 0 or 180 (each vehicle of a pack faces its own way);
       solid    a pattern of material names that stay in the body though they read as
                glass (light bars, destination signs).
     Optional, for a raw photogrammetry scan (one unlit material, a dense mesh, ground
     around the vehicle):
       scan     {"cut": share of the vehicle's height cut off above the ground,
                 "rough": the flat roughness}: see clean_scan and transfer below.
     Optional, for things that are not vehicles (tools/apocalypse_street_models.py);
     without them nothing changes:
       height / width  the real size (metres) to scale to, up or across (x), instead
                of `length`;
       names    a pattern: only the mesh objects whose name, or a parent's, matches;
       drop     a pattern: mesh objects whose name, or a parent's, matches are left out;
       rotate   [x, y, z] degrees, applied before `yaw` (a model lying down);
       crop     {"low": [x, y, z], "high": [x, y, z]} as shares of the turned model's
                bounds: what lies outside is cut away (one thing out of a joined set);
       origin   "base": the origin is under the foot (the middle of the lowest 4 % of
                the height), not under the middle of the bounds (a pole with an arm);
                or [x, y] shares of the bounds;
       sink     metres the scaled model is lowered by (stairs that go below the ground);
       glass    false: glass stays in the body and is baked with it;
       shape_keys  "apply": meshes with shape keys keep the shape they are shown in
                (a bent pole), the keys themselves go (they stop decimation).

Steps
  1. import; join the meshes (of the chosen cluster); turn the nose to +Y, scale to the
     real length, stand it on Z = 0 over the origin;
  2. the glass (blended or clear materials, or named glass / window) becomes its own part;
  3. everything else gets one new UV atlas and its materials are baked into it: base
     colour, metalness, roughness, tangent normals, ambient occlusion: one material
     and one draw, whatever the source had. Alpha-textured materials (lettering on
     quads over the body) are baked as seen: over what lies behind them;
  4. detail levels by edge-collapse decimation of the atlas-mapped mesh;
  5. native .mesh files in the engine's frame (x right, y up, the nose toward +z) and a
     report of sizes and triangle counts.
A scan replaces 2 and 3: the ground is levelled and cut away, loose pieces dropped, the
mesh reduced to the first level's triangle count, and the scan's colour and surface
detail baked from the dense mesh onto the reduced one's new atlas (a scan's own UV map
is thousands of scraps that do not survive decimation).
"""

import json
import math
import re
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector
from mathutils.geometry import convex_hull_2d
from mathutils.kdtree import KDTree

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import woodland_assets as wa  # noqa: E402

GLASS_NAME = re.compile(r"glass|window|windshield|windscreen|vitre|verre", re.I)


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


def vehicle_clusters(meshes):
    """The vehicles of a file holding several: {name: [mesh objects]}.
    Meshes are grouped by the node under their deepest shared ancestor (a pack's
    "Sedan Body", "fire_truck"); a file without such nodes is grouped by overlapping
    footprints. Flat groups (a ground disc) are dropped, and small groups (wheels kept
    as their own nodes) join the vehicle whose surface is nearest."""
    chains = {}
    for mesh in meshes:
        chain, node = [], mesh
        while node:
            chain.append(node)
            node = node.parent
        chains[mesh] = chain[::-1]
    shared = 0
    while (all(len(chain) > shared + 1 for chain in chains.values())
           and len({chain[shared] for chain in chains.values()}) == 1):
        shared += 1
    groups = {}
    for mesh in meshes:
        groups.setdefault(chains[mesh][min(shared, len(chains[mesh]) - 1)], []).append(mesh)
    groups = [(key.name, members) for key, members in groups.items()]
    if all(len(members) == 1 for _, members in groups):
        # No vehicle nodes: meshes whose footprints overlap are one vehicle.
        boxes = [box_of(members) for _, members in groups]
        owner = list(range(len(groups)))

        def find(i):
            while owner[i] != i:
                owner[i] = owner[owner[i]]
                i = owner[i]
            return i
        for i in range(len(groups)):
            for j in range(i):
                (a0, a1), (b0, b1) = boxes[i], boxes[j]
                if a0.x <= b1.x and b0.x <= a1.x and a0.y <= b1.y and b0.y <= a1.y:
                    owner[find(i)] = find(j)
        merged = {}
        for i, (name, members) in enumerate(groups):
            merged.setdefault(find(i), []).extend(members)
        groups = [(max(members, key=triangle_count).name, members) for members in merged.values()]
    spans = {}
    for name, members in groups:
        low, high = box_of(members)
        span = max(high.x - low.x, high.y - low.y)
        if high.z - low.z >= 0.02 * span:          # not a ground plane
            spans[name] = span
    largest = max(spans.values())
    main = {name: members for name, members in groups if spans.get(name, 0.0) >= 0.35 * largest}
    points = []
    for name, members in main.items():
        for obj in members:
            step = max(len(obj.data.vertices) // 2000, 1)
            points += [(obj.matrix_world @ obj.data.vertices[i].co, name)
                       for i in range(0, len(obj.data.vertices), step)]
    tree = KDTree(len(points))
    for index, (point, _) in enumerate(points):
        tree.insert(point, index)
    tree.balance()
    for name, members in groups:
        if name in spans and name not in main:
            low, high = box_of(members)
            main[points[tree.find((low + high) / 2)[1]][1]] += members
    return {name: sorted(members, key=lambda o: o.name) for name, members in sorted(main.items())}


def long_side_yaw(obj):
    """Degrees about Z that lay the long side of obj's footprint along Y: the tightest
    box around the footprint, turned by less than a quarter turn either way."""
    count = len(obj.data.vertices)
    co = np.zeros(count * 3)
    obj.data.vertices.foreach_get("co", co)
    xy = (co.reshape(-1, 3) @ np.array(obj.matrix_world)[:3, :3].T)[::max(count // 200000, 1), :2]
    hull = xy[convex_hull_2d([Vector(p) for p in xy.tolist()])]
    best = None
    for a, b in zip(hull, np.roll(hull, -1, axis=0)):
        turn = -math.atan2(b[1] - a[1], b[0] - a[0])
        c, s = math.cos(turn), math.sin(turn)
        x, y = hull[:, 0] * c - hull[:, 1] * s, hull[:, 0] * s + hull[:, 1] * c
        width, length = x.max() - x.min(), y.max() - y.min()
        if best is None or width * length < best[0]:
            best = (width * length, turn + (math.pi / 2 if width > length else 0.0))
    degrees = math.degrees(best[1]) % 180.0
    return degrees - 180.0 if degrees > 90.0 else degrees


def ground_of(mesh):
    """(ground height, vehicle top, the ground's plane as (a, b): z = a x + b y + c) of a
    scan standing on its ground: the low tenth of its up-facing area is ground."""
    count = len(mesh.polygons)
    centre, normal, area = np.zeros(count * 3), np.zeros(count * 3), np.zeros(count)
    mesh.polygons.foreach_get("center", centre)
    mesh.polygons.foreach_get("normal", normal)
    mesh.polygons.foreach_get("area", area)
    centre, normal = centre.reshape(-1, 3), normal.reshape(-1, 3)
    up = normal[:, 2] > 0.8
    order = np.argsort(centre[up, 2])
    total = np.cumsum(area[up][order])
    ground = centre[up, 2][order][np.searchsorted(total, 0.1 * total[-1])]
    z = np.zeros(len(mesh.vertices) * 3)
    mesh.vertices.foreach_get("co", z)
    top = np.percentile(z[2::3], 99.5)
    band = up & (np.abs(centre[:, 2] - ground) < 0.04 * (top - ground))
    weight = np.sqrt(area[band])
    system = np.column_stack([centre[band, 0], centre[band, 1], np.ones(band.sum())]) * weight[:, None]
    (a, b, _), *_ = np.linalg.lstsq(system, centre[band, 2] * weight, rcond=None)
    return ground, top, (a, b)


def clean_scan(obj, cut):
    """A raw scan down to its vehicle: the ground levelled, everything below `cut` (a
    share of the vehicle's height) above it removed, and of what is left the largest
    connected piece kept, with sizeable pieces standing inside its footprint (a loose
    door or wheel); stray scan fragments, and whatever stood beside it, go."""
    mesh = obj.data
    ground, top, (a, b) = ground_of(mesh)
    normal = Vector((-a, -b, 1.0)).normalized()
    if normal.angle(Vector((0, 0, 1))) < math.radians(12):
        mesh.transform(normal.rotation_difference(Vector((0, 0, 1))).to_matrix().to_4x4())
        mesh.update()
        ground, top, _ = ground_of(mesh)
    activate(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_mode(type="VERT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.bisect(plane_co=(0, 0, ground + cut * (top - ground)), plane_no=(0, 0, 1), clear_inner=True)
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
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
    sizes = np.bincount(label, minlength=count)
    largest = sizes.argmax()
    inside = co[label == largest]
    low, high = inside.min(axis=0), inside.max(axis=0)
    keep = label == largest
    for piece in np.nonzero(sizes >= 0.02 * sizes[largest])[0]:
        centre = co[label == piece].mean(axis=0)
        if piece != largest and np.all(centre[:2] > low[:2]) and np.all(centre[:2] < high[:2]):
            keep |= label == piece
    mesh.vertices.foreach_set("select", ~keep)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.delete(type="VERT")
    bpy.ops.object.mode_set(mode="OBJECT")
    return {"pieces": int((sizes > 0).sum()), "kept_vertices": int(keep.sum()), "of_vertices": int(count)}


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


def transfer(high, target, work, name, size, rough):
    """A dense scan reduced to `target` triangles with the scan's look baked onto it: a
    new atlas, the colour and the surface detail (tangent normals) taken from the dense
    mesh, occlusion of the reduced one, flat roughness and no metal (a scan has neither).
    Returns the reduced object and {map: png path}."""
    scene = cycles_scene()
    low = decimated(high, target)
    low.name = name
    for layer_name in [layer.name for layer in low.data.uv_layers]:
        low.data.uv_layers.remove(low.data.uv_layers[layer_name])
    for obj in (high, low):
        obj.data.polygons.foreach_set("use_smooth", [True] * len(obj.data.polygons))
    new_atlas(low)
    # The dense mesh shows its texture as plain emission (a scan's material is unlit,
    # switched by ray type).
    for slot in high.material_slots:
        tree = slot.material.node_tree
        output = next(n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output)
        emission = next((n for n in tree.nodes if n.type == "EMISSION"), None)
        if emission is None:
            emission = tree.nodes.new("ShaderNodeEmission")
            colour = principled(slot.material).inputs["Base Color"]
            if colour.is_linked:
                tree.links.new(colour.links[0].from_socket, emission.inputs["Color"])
            else:
                emission.inputs["Color"].default_value = colour.default_value
        tree.links.new(emission.outputs[0], output.inputs["Surface"])
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    node = material.node_tree.nodes.new("ShaderNodeTexImage")
    material.node_tree.nodes.active = node
    low.data.materials.clear()
    low.data.materials.append(material)
    reach = 0.012 * max(high.dimensions)          # the reduced surface strays this far from the scan's

    def run(kind, tag, colour_space, samples, from_scan):
        image = bpy.data.images.new(f"{name}_{tag}", size, size, alpha=False)
        image.colorspace_settings.name = colour_space
        node.image = image
        scene.cycles.samples = samples
        high.hide_render = not from_scan
        activate(low)
        high.select_set(from_scan)
        if from_scan:
            bpy.ops.object.bake(type=kind, margin=8, use_clear=True, use_selected_to_active=True,
                                cage_extrusion=reach, max_ray_distance=reach * 2.5)
        else:
            bpy.ops.object.bake(type=kind, margin=8, use_clear=True)
        return save_png(image, Path(work) / f"{name}_{tag}.png")

    def flat(tag, value):
        image = bpy.data.images.new(f"{name}_{tag}", size, size, alpha=False)
        image.colorspace_settings.name = "Non-Color"
        image.pixels.foreach_set(np.tile(np.array([value, value, value, 1.0], dtype=np.float32), size * size))
        return save_png(image, Path(work) / f"{name}_{tag}.png")

    maps = {
        "color": run("EMIT", "color", "sRGB", 1, True),
        "normal": run("NORMAL", "normal", "Non-Color", 1, True),
        "ao": run("AO", "ao", "Non-Color", 48, False),
        "rough": flat("rough", rough),
        "metal": flat("metal", 0.0),
    }
    return low, maps


def bake(obj, work, name, size):
    """One atlas for the whole object; its materials baked into colour, metal, roughness,
    normal and occlusion images. Returns {map: png path}."""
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
    through = any(principled(mat) and principled(mat).inputs["Alpha"].is_linked for mat, _, _ in surfaces)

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


def decimated(obj, target):
    """A copy of obj reduced to about `target` triangles (obj itself when it has fewer)."""
    have = triangle_count(obj)
    copy = obj.copy()
    copy.data = obj.data.copy()
    bpy.context.scene.collection.objects.link(copy)
    if have > target * 1.05:
        modifier = copy.modifiers.new("Decimate", "DECIMATE")
        modifier.ratio = target / have
        modifier.use_collapse_triangulate = True
        activate(copy)
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    return copy


def main():
    job = json.loads(Path(sys.argv[sys.argv.index("--") + 1]).read_text(encoding="utf-8"))
    name, work, out = job["name"], Path(job["work"]), Path(job["out"])
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=job["source"])
    meshes = sorted((o for o in bpy.context.scene.objects if o.type == "MESH"), key=lambda o: o.name)
    keep = None
    if job.get("list") or job.get("cluster"):
        clusters = vehicle_clusters(meshes)
        wanted = (job.get("cluster") or "").lower()
        match = [n for n in clusters if n.lower() == wanted] or [n for n in clusters if wanted and wanted in n.lower()]
        if job.get("list") or len(match) != 1:
            listing = []
            for cluster, members in clusters.items():
                low, high = box_of(members)
                listing.append({"name": cluster, "meshes": len(members),
                                "triangles": sum(triangle_count(o) for o in members),
                                "low": [round(v, 2) for v in low], "high": [round(v, 2) for v in high]})
            print("CLUSTERS", json.dumps(listing))
            if job.get("list"):
                return
            raise SystemExit(f"cluster {job['cluster']!r}: {len(match)} matches")
        keep = clusters[match[0]]
    elif job.get("objects") is not None:
        keep = [meshes[i] for i in job["objects"]]
    if job.get("names") or job.get("drop"):
        names = re.compile(job["names"], re.I) if job.get("names") else None
        drop = re.compile(job["drop"], re.I) if job.get("drop") else None

        def lineage(obj):
            while obj:
                yield obj.name
                obj = obj.parent
        keep = [o for o in (meshes if keep is None else keep)
                if (names is None or any(names.search(n) for n in lineage(o)))
                and not (drop and any(drop.search(n) for n in lineage(o)))]
        if not keep:
            print("OBJECTS", json.dumps([" < ".join(lineage(o)) for o in meshes]))
            raise SystemExit("names / drop: no mesh object is left")
    if keep is not None:
        for obj in meshes:
            if obj not in keep:
                bpy.data.objects.remove(obj, do_unlink=True)
        meshes = keep
    if job.get("shape_keys") == "apply":
        depsgraph = bpy.context.evaluated_depsgraph_get()
        for obj in meshes:
            if obj.data.shape_keys:
                shown = [vertex.co.copy() for vertex in obj.evaluated_get(depsgraph).data.vertices]
                obj.shape_key_clear()
                for vertex, co in zip(obj.data.vertices, shown):
                    vertex.co = co
    activate(meshes[0])
    for obj in meshes:
        obj.select_set(True)
    if len(meshes) > 1:
        bpy.ops.object.join()
    body = bpy.context.active_object
    body.name = name
    bpy.ops.object.parent_clear(type="CLEAR_KEEP_TRANSFORM")
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    scan, cleaned = job.get("scan"), None
    if scan is not None:
        # A scan arrives in chunks split along every UV seam: weld it before looking for
        # its connected pieces.
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.mesh.remove_doubles(threshold=1e-6 * max(body.dimensions))
        bpy.ops.object.mode_set(mode="OBJECT")
        cleaned = clean_scan(body, scan.get("cut", 0.04))
        activate(body)
    # Nose to +Y, real length, on the ground over the origin.
    if job.get("rotate"):
        turn = Matrix.Identity(4)
        for angle, axis in zip(job["rotate"], "XYZ"):
            turn = Matrix.Rotation(math.radians(angle), 4, axis) @ turn
        body.matrix_world = turn @ body.matrix_world
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    yaw = job.get("yaw", 0.0) + (long_side_yaw(body) if job.get("align") else 0.0)
    body.matrix_world = Matrix.Rotation(math.radians(yaw), 4, "Z") @ body.matrix_world
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    low, high = bounds([body])
    if job.get("crop"):
        span = high - low
        crop_low = [low[i] + job["crop"]["low"][i] * span[i] for i in range(3)]
        crop_high = [low[i] + job["crop"]["high"][i] * span[i] for i in range(3)]
        co = np.zeros(len(body.data.vertices) * 3)
        body.data.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        outside = np.any((co < np.array(crop_low)) | (co > np.array(crop_high)), axis=1)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_mode(type="VERT")
        bpy.ops.mesh.select_all(action="DESELECT")
        bpy.ops.object.mode_set(mode="OBJECT")
        body.data.vertices.foreach_set("select", outside)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.delete(type="VERT")
        bpy.ops.object.mode_set(mode="OBJECT")
        low, high = bounds([body])
    if job.get("height"):
        scale = job["height"] / (high.z - low.z)
    elif job.get("width"):
        scale = job["width"] / (high.x - low.x)
    else:
        scale = job["length"] / (high.y - low.y)
    centre = (low + high) / 2
    if job.get("origin") == "base":
        co = np.zeros(len(body.data.vertices) * 3)
        body.data.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        foot = co[co[:, 2] <= low.z + 0.04 * (high.z - low.z)]
        centre = Vector(((foot[:, 0].min() + foot[:, 0].max()) / 2, (foot[:, 1].min() + foot[:, 1].max()) / 2, 0.0))
    elif job.get("origin"):
        centre = Vector((low.x + job["origin"][0] * (high.x - low.x), low.y + job["origin"][1] * (high.y - low.y), 0.0))
    body.matrix_world = Matrix.Scale(scale, 4) @ Matrix.Translation((-centre.x, -centre.y, -low.z)) @ body.matrix_world
    if job.get("sink"):
        body.matrix_world = Matrix.Translation((0.0, 0.0, -job["sink"])) @ body.matrix_world
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    activate(body)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.remove_doubles(threshold=0.0002)
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
    source_triangles = triangle_count(body)
    if scan is not None:
        dense, glass = body, None
        body, maps = transfer(dense, job["levels"][0], work, name, job.get("texture", 2048), scan.get("rough", 0.85))
        bpy.data.objects.remove(dense, do_unlink=True)      # the .blend keeps the reduced, baked model
    else:
        solid = re.compile(job["solid"], re.I) if job.get("solid") else None
        for slot in body.material_slots:
            # A solid part's alpha is the source's glass effect: it is baked opaque.
            shader = principled(slot.material)
            if solid and shader and solid.search(slot.material.name):
                for link in list(shader.inputs["Alpha"].links):
                    slot.material.node_tree.links.remove(link)
                shader.inputs["Alpha"].default_value = 1.0
        glass = separate_glass(body, solid) if job.get("glass", True) else None
        maps = bake(body, work, name, job.get("texture", 2048))
    low, high = bounds([body] + ([glass] if glass and job.get("origin") else []))
    report = {"name": name, "size": [high.x - low.x, high.z - low.z, high.y - low.y], "maps": maps,
              "parts": {"Body": []}, "source_triangles": source_triangles,
              "materials": [slot.material.name for slot in body.material_slots if slot.material],
              "glass_materials": [slot.material.name for slot in glass.material_slots if slot.material] if glass else []}
    if cleaned:
        report["scan"] = cleaned
    if job.get("align"):
        report["yaw"] = yaw
    if job.get("origin"):
        # Engine frame (x right, y up, z front): the bounds about the chosen origin.
        report["low"], report["high"] = [low.x, low.z, low.y], [high.x, high.z, high.y]
    full = triangle_count(body)
    for level, target in enumerate(job["levels"]):
        piece = decimated(body, target)
        report["parts"]["Body"].append(write_mesh(piece, out / f"{name}_Body_LOD{level}.mesh"))
        bpy.data.objects.remove(piece, do_unlink=True)
        if glass:
            share = max(target / max(full, 1), 0.05)
            piece = decimated(glass, max(int(triangle_count(glass) * min(share * 2, 1.0)), 40))
            report["parts"].setdefault("Glass", []).append(write_mesh(piece, out / f"{name}_Glass_LOD{level}.mesh"))
            bpy.data.objects.remove(piece, do_unlink=True)
    bpy.ops.wm.save_as_mainfile(filepath=str(work / f"{name}.blend"))
    (work / f"{name}.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    print("IMPORTED", json.dumps({k: report[k] for k in ("name", "size", "parts", "source_triangles")}))


if __name__ == "__main__":
    main()
