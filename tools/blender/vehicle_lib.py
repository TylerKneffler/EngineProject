"""Shared Blender helpers for modelling the setting's vehicles (.claude/rules/modelling-assets.md).
Run inside Blender (blender --background --python tools/blender/<vehicle>.py);
each vehicle script holds its own shapes and calls these for the common operations.

Blender frame: X right, Y forward (the nose at +Y), Z up, metres, the ground at Z = 0.
"""

import math
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / ".local" / "apocalypse" / "blender"


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def material(name, colour, roughness=0.5, metallic=0.0, alpha=1.0):
    """A plain principled material; `colour` is linear rgb."""
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*colour, 1.0)
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Alpha"].default_value = alpha
    mat["params"] = [*colour, roughness, metallic, alpha]
    return mat


def new_object(name, mesh=None):
    obj = bpy.data.objects.new(name, mesh or bpy.data.meshes.new(name))
    bpy.context.scene.collection.objects.link(obj)
    return obj


def activate(obj):
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def apply_modifiers(obj):
    activate(obj)
    for modifier in list(obj.modifiers):
        bpy.ops.object.modifier_apply(modifier=modifier.name)


def shade_smooth(obj, angle=40.0):
    activate(obj)
    bpy.ops.object.shade_smooth()
    try:
        bpy.ops.object.shade_auto_smooth(angle=math.radians(angle))
    except Exception:
        pass


def loft(name, stations, materials, face_material, creases=None, subdivisions=2):
    """A half body lofted through `stations` (each: y and a ring of (x, z) from the bottom
    centre line up and over to the top centre line), mirrored in X and subdivided.
    face_material(i, j) -> slot of the quad between stations i, i+1 and ring points j, j+1.
    creases: {('ring', j): w} along the body at ring point j; {('station', i): w} round
    station i. The ends are capped."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    grid = [[bm.verts.new((x, y, z)) for x, z in ring] for y, ring in stations]
    for i in range(len(grid) - 1):
        for j in range(len(grid[i]) - 1):
            face = bm.faces.new((grid[i][j], grid[i + 1][j], grid[i + 1][j + 1], grid[i][j + 1]))
            face.material_index = face_material(i, j)
    bm.faces.new(grid[0]).material_index = face_material(0, 3)
    bm.faces.new(grid[-1][::-1]).material_index = face_material(len(grid) - 2, 3)
    bm.edges.ensure_lookup_table()
    layer = bm.edges.layers.float.get("crease_edge") or bm.edges.layers.float.new("crease_edge")
    for (kind, index), weight in (creases or {}).items():
        if kind == "ring":
            for i in range(len(grid) - 1):
                edge = bm.edges.get((grid[i][index], grid[i + 1][index]))
                if edge:
                    edge[layer] = max(edge[layer], weight)
        else:
            for j in range(len(grid[index]) - 1):
                edge = bm.edges.get((grid[index][j], grid[index][j + 1]))
                if edge:
                    edge[layer] = max(edge[layer], weight)
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    obj = new_object(name, mesh)
    for mat in materials:
        obj.data.materials.append(mat)
    mirror = obj.modifiers.new("Mirror", "MIRROR")
    mirror.use_axis = (True, False, False)
    mirror.use_clip = True
    mirror.merge_threshold = 0.0005
    subdivision = obj.modifiers.new("Subdivision", "SUBSURF")
    subdivision.levels = subdivision.render_levels = subdivisions
    apply_modifiers(obj)
    return obj


def separate_material(obj, slot, name):
    """The faces of a material slot as their own object."""
    activate(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="DESELECT")
    bpy.ops.object.mode_set(mode="OBJECT")
    for polygon in obj.data.polygons:
        polygon.select = polygon.material_index == slot
    bpy.ops.object.mode_set(mode="EDIT")
    before = set(bpy.data.objects)
    bpy.ops.mesh.separate(type="SELECTED")
    bpy.ops.object.mode_set(mode="OBJECT")
    piece = (set(bpy.data.objects) - before).pop()
    piece.name = name
    return piece


def cut(obj, cutters):
    """Boolean difference of obj with each cutter object (removed afterwards)."""
    for cutter in cutters:
        modifier = obj.modifiers.new("Cut", "BOOLEAN")
        modifier.operation = "DIFFERENCE"
        modifier.object = cutter
        modifier.solver = "EXACT"
    apply_modifiers(obj)
    for cutter in cutters:
        bpy.data.objects.remove(cutter, do_unlink=True)


def cylinder_x(name, radius, x0, x1, y, z, segments=32, mat=None, ends=True):
    """A cylinder along X."""
    bpy.ops.mesh.primitive_cylinder_add(vertices=segments, radius=radius, depth=abs(x1 - x0),
                                        end_fill_type="NGON" if ends else "NOTHING",
                                        location=((x0 + x1) / 2, y, z), rotation=(0, math.pi / 2, 0))
    obj = bpy.context.active_object
    obj.name = name
    bpy.ops.object.transform_apply(rotation=True)
    if mat:
        obj.data.materials.append(mat)
    return obj


def box(name, low, high, mat=None, bevel=0.0, segments=2, subdivide=0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=[(a + b) / 2 for a, b in zip(low, high)])
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = [abs(b - a) for a, b in zip(low, high)]
    bpy.ops.object.transform_apply(scale=True)
    if bevel:
        modifier = obj.modifiers.new("Bevel", "BEVEL")
        modifier.width, modifier.segments = bevel, segments
    if subdivide:
        modifier = obj.modifiers.new("Subdivision", "SUBSURF")
        modifier.levels = modifier.render_levels = subdivide
    apply_modifiers(obj)
    if mat:
        obj.data.materials.append(mat)
    return obj


def lathe_x(name, profile, x_face, y, z, segments, mats, inward=-1.0):
    """A solid of revolution about an X axis through (y, z). profile: (radius, depth
    inward from x_face, material slot) from the centre of the outer face round to the
    centre of the inner face."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    rings = []
    for radius, depth, _ in profile:
        x = x_face + inward * depth
        if radius < 1e-6:
            rings.append([bm.verts.new((x, y, z))])
        else:
            rings.append([bm.verts.new((x, y + radius * math.cos(2 * math.pi * k / segments),
                                        z + radius * math.sin(2 * math.pi * k / segments))) for k in range(segments)])
    for (a, b), (_, _, slot) in zip(zip(rings, rings[1:]), profile):
        for k in range(segments):
            n = (k + 1) % segments
            if len(a) == 1 and len(b) == 1:
                continue
            if len(a) == 1:
                face = bm.faces.new((a[0], b[k], b[n]))
            elif len(b) == 1:
                face = bm.faces.new((a[k], b[0], a[n]))
            else:
                face = bm.faces.new((a[k], b[k], b[n], a[n]))
            face.material_index = slot
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    obj = new_object(name, mesh)
    for mat in mats:
        obj.data.materials.append(mat)
    return obj


def mirrored_copy(obj):
    """A copy of obj mirrored in X (applied)."""
    copy = obj.copy()
    copy.data = obj.data.copy()
    bpy.context.scene.collection.objects.link(copy)
    copy.scale.x = -1
    activate(copy)
    bpy.ops.object.transform_apply(scale=True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.flip_normals()
    bpy.ops.object.mode_set(mode="OBJECT")
    return copy


def join(objects, name):
    activate(objects[0])
    for obj in objects:
        obj.select_set(True)
    bpy.ops.object.join()
    joined = bpy.context.active_object
    joined.name = name
    return joined


def preview(path, views, target=(0, 0, 0.7), samples=48, size=(1280, 720)):
    """Renders the scene from each (name, eye) with a sky and a sun: <path>_<name>.png."""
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
        print("GPU render not available:", failure)
    scene.cycles.samples = samples
    scene.render.resolution_x, scene.render.resolution_y = size
    world = bpy.data.worlds.new("Sky")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (0.55, 0.6, 0.68, 1)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.9
    scene.world = world
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 3.5
    sun.rotation_euler = (math.radians(52), 0, math.radians(35))
    scene.collection.objects.link(sun)
    bpy.ops.mesh.primitive_plane_add(size=60)
    ground = bpy.context.active_object
    ground.data.materials.append(material("PreviewGround", (0.16, 0.16, 0.16), 0.9))
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    camera.data.lens = 50
    scene.collection.objects.link(camera)
    scene.camera = camera
    for name, eye, *aim in views:
        camera.location = eye
        direction = Vector(aim[0] if aim else target) - Vector(eye)
        camera.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
        scene.render.filepath = f"{path}_{name}.png"
        bpy.ops.render.render(write_still=True)
    for obj in (sun, ground, camera):
        bpy.data.objects.remove(obj, do_unlink=True)


def tilt(obj, degrees, pivot):
    """Turns obj about an X axis through pivot (y, z): positive leans its top back (-Y)."""
    angle = math.radians(degrees)
    for vertex in obj.data.vertices:
        y, z = vertex.co.y - pivot[0], vertex.co.z - pivot[1]
        vertex.co.y = pivot[0] + y * math.cos(angle) - z * math.sin(angle)
        vertex.co.z = pivot[1] + y * math.sin(angle) + z * math.cos(angle)
    obj.data.update()


def seam(source, plane_point, plane_normal, keep, radius, mat, name="Seam"):
    """A thin dark bead where a plane cuts `source`, kept where keep(point) is true: a
    panel gap (a door's edge, the hood's outline). Half sunk in the surface. None when
    the plane misses."""
    mesh = source.data.copy()
    bm = bmesh.new()
    bm.from_mesh(mesh)
    geometry = bm.verts[:] + bm.edges[:] + bm.faces[:]
    bmesh.ops.bisect_plane(bm, geom=geometry, plane_co=plane_point, plane_no=plane_normal, clear_inner=True,
                           clear_outer=True)
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if not keep(v.co)], context="VERTS")
    edges = len(bm.edges)
    bm.to_mesh(mesh)
    bm.free()
    obj = new_object(name, mesh)
    if not edges:
        bpy.data.objects.remove(obj, do_unlink=True)
        return None
    activate(obj)
    bpy.ops.object.convert(target="CURVE")
    obj = bpy.context.active_object
    obj.data.bevel_depth = radius
    obj.data.bevel_resolution = 0
    bpy.ops.object.convert(target="MESH")
    obj = bpy.context.active_object
    obj.data.materials.clear()
    obj.data.materials.append(mat)
    return obj


def torus(name, major, minor, location, rotation, mat, segments=(28, 8)):
    bpy.ops.mesh.primitive_torus_add(major_radius=major, minor_radius=minor, major_segments=segments[0],
                                     minor_segments=segments[1], location=location, rotation=rotation)
    obj = bpy.context.active_object
    obj.name = name
    bpy.ops.object.transform_apply(rotation=True)
    obj.data.materials.append(mat)
    return obj


def taper(obj, z_from, scale_x, scale_y, centre):
    """Scales the vertices above z_from toward centre (x, y): a wedge from a box."""
    for vertex in obj.data.vertices:
        if vertex.co.z > z_from:
            vertex.co.x = centre[0] + (vertex.co.x - centre[0]) * scale_x
            vertex.co.y = centre[1] + (vertex.co.y - centre[1]) * scale_y
    obj.data.update()


def triangles(objects):
    total = 0
    for obj in objects:
        obj.data.calc_loop_triangles()
        total += len(obj.data.loop_triangles)
    return total
