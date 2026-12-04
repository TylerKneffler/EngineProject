"""Renders a downloaded model for a look before it is used (.claude/rules/modelling-assets.md).

Run: blender --background --python tools/blender/preview_model.py -- <model.glb> <out prefix>
Prints its size, triangle count, materials and textures; writes <out prefix>_a.png (front
three-quarter) and <out prefix>_b.png (rear three-quarter), framed to the model.
"""

import math
import sys

import bpy
from mathutils import Vector

source, out = sys.argv[sys.argv.index("--") + 1:][:2]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=source)
meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
low, high = Vector((1e9,) * 3), Vector((-1e9,) * 3)
triangles = 0
for obj in meshes:
    obj.data.calc_loop_triangles()
    triangles += len(obj.data.loop_triangles)
    for corner in obj.bound_box:
        p = obj.matrix_world @ Vector(corner)
        low, high = Vector(map(min, low, p)), Vector(map(max, high, p))
size, centre = high - low, (low + high) / 2
images = sorted({(i.name, i.size[0], i.size[1]) for i in bpy.data.images if i.size[0]})
print(f"MODEL {source}: {size.x:.2f} x {size.y:.2f} x {size.z:.2f} (x y z), {triangles} triangles, "
      f"{len(meshes)} meshes, {len(bpy.data.materials)} materials, textures {images}")

scene = bpy.context.scene
scene.render.engine = "CYCLES"
try:
    preferences = bpy.context.preferences.addons["cycles"].preferences
    preferences.compute_device_type = "OPTIX"
    preferences.get_devices()
    for device in preferences.devices:
        device.use = True
    scene.cycles.device = "GPU"
except Exception:
    pass
scene.cycles.samples = 32
scene.render.resolution_x, scene.render.resolution_y = 1280, 720
world = bpy.data.worlds.new("Sky")
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.6, 0.64, 0.7, 1)
scene.world = world
sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
sun.data.energy = 3.0
sun.rotation_euler = (math.radians(50), 0, math.radians(30))
scene.collection.objects.link(sun)
camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
scene.collection.objects.link(camera)
scene.camera = camera
reach = max(size) * 1.25
for tag, angle in (("a", 35), ("b", 215)):
    eye = centre + Vector((math.cos(math.radians(angle)) * reach, math.sin(math.radians(angle)) * reach, reach * 0.35))
    camera.location = eye
    camera.rotation_euler = (centre - eye).to_track_quat("-Z", "Y").to_euler()
    camera.data.clip_end = reach * 10
    scene.render.filepath = f"{out}_{tag}.png"
    bpy.ops.render.render(write_still=True)
