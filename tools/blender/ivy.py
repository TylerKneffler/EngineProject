"""Builds the facade ivy of the abandoned city inside Blender (.claude/rules/modelling-assets.md).
Driven by tools/apocalypse_ivy.py, which fetches the leaf photos, cooks what
this writes and holds the table of pieces.

Run: blender --background --python tools/blender/ivy.py -- build <leaf colour png> <leaf normal png> <work>
     blender --background --python tools/blender/ivy.py -- preview <work> <meshes folder>

build
  1. Leaf sprays are modelled from the four photographed ivy leaves of the source atlas
     (each leaf a cupped quad on a petiole, along stems that hang, climb or mat) and
     rendered from the front into one cluster atlas, 2 m across at 1024 px/m: colour
     under an even sky with a wall behind (so the layers shade each other), coverage
     in alpha, and the leaves' normals in the engine's tangent frame (red along +u,
     green along +v which is down the image, blue out of the card).
       top half      H0..H3  hanging strands, 0.5 x 1 m each (dense, medium, thin,
                             tapering ends)
       bottom left   P0      a dense mat with ragged edges, 1 x 1 m
       bottom right  C0..C3  0.5 m pieces: a climbing spray, a loose clump, a tendril,
                             a dense clump
  2. Each piece is laid out from those tiles as cards against a wall: sheets grow from
     roots at the ground (or the roof edge) as wandering, branching stems whose density
     decides where mats, clumps and sprays go; curtains are columns of hanging strands
     under a spill of clumps; ledge clumps are mounds with a few strands below. Cards
     are tilted and bulged, stand 4 to 35 cm off the wall, and carry dome normals and a
     tint.
       level 0  every card as a bulged 3 x 3 grid, plus sprays leaning out of the mats
       level 1  the same cards flat (two triangles each)
       level 2  a few large cards showing the piece's own front view, baked into a
                second atlas (colour, coverage, normals) and cut to its outline
  3. Writes <work>/Ivy_Clusters_{Color,Normal}.png, Ivy_Far_{Color,Normal}.png,
     pieces.json (every level's vertices in the engine's frame: x along the wall, y
     up, z out of it; uv with v = 0 at the top row) and ivy.blend (the leaf sprays and
     every piece, to open and refine by hand).

preview reads the cooked .mesh files back, stands them on a wall with the PNG sources as
their textures and renders <work>/preview_<view>.png, to check the result without the
engine.
"""

import json
import math
import random
import struct
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector, noise

ATLAS = 2048                 # both atlases, pixels
ATLAS_METRES = 2.0           # the cluster atlas's span: 1024 px/m
WALL_GAP = 0.04              # nearest a card comes to the wall
FAR_DEPTH = 0.12             # the far cards stand this far off the wall
DOME = 0.22                  # how far a card's corner normals lean outward

# Cluster tiles: x, z (from the atlas's bottom left, metres), width, height.
TILES = {
    "H0": (0.0, 1.0, 0.5, 1.0), "H1": (0.5, 1.0, 0.5, 1.0), "H2": (1.0, 1.0, 0.5, 1.0), "H3": (1.5, 1.0, 0.5, 1.0),
    "P0": (0.0, 0.0, 1.0, 1.0),
    "C0": (1.0, 0.5, 0.5, 0.5), "C1": (1.5, 0.5, 0.5, 0.5), "C2": (1.0, 0.0, 0.5, 0.5), "C3": (1.5, 0.0, 0.5, 0.5),
}

# The source atlas's leaves: the window each lies in, where the veins meet (the leaf's
# base) and its tip, in pixels from the top left of the 1024 px image; its share.
LEAVES = (
    ((0, 0, 480, 512), (315, 290), (20, 305), 0.06),
    ((480, 0, 1024, 566), (880, 275), (540, 320), 0.36),
    ((0, 512, 480, 1024), (305, 765), (10, 745), 0.36),
    ((480, 566, 1024, 1024), (830, 770), (530, 790), 0.18),
)

# Pieces: name -> kind, width, height (m), seed. Sheets stand on the ground; hanging
# sheets, curtains and clumps hang from the line they are placed on.
PIECES = {
    "IvySheet_S_A": ("sheet", 3.0, 4.0, 11), "IvySheet_S_B": ("sheet", 3.0, 4.0, 12),
    "IvySheet_M_A": ("sheet", 6.0, 8.0, 21), "IvySheet_M_B": ("sheet", 6.0, 8.0, 22),
    "IvySheet_L_A": ("sheet", 10.0, 15.0, 31), "IvySheet_L_B": ("sheet", 10.0, 15.0, 32),
    "IvyHang_M": ("hang", 6.0, 5.0, 41), "IvyHang_L": ("hang", 10.0, 8.0, 42),
    "VineCurtain_2m": ("curtain", 2.0, 2.0, 51), "VineCurtain_4m": ("curtain", 2.5, 4.0, 52),
    "VineCurtain_6m": ("curtain", 3.0, 6.0, 53),
    "LedgeClump_A": ("clump", 2.5, 1.0, 61), "LedgeClump_B": ("clump", 4.0, 1.2, 62),
}


# --- small helpers ------------------------------------------------------------

def smoothstep(low, high, x):
    t = min(max((x - low) / (high - low), 0.0), 1.0)
    return t * t * (3 - 2 * t)


def fbm(x, z, seed, octaves=3):
    """Smooth noise, about -0.6..0.6."""
    total = amplitude_sum = 0.0
    amplitude = 1.0
    for octave in range(octaves):
        scale = 2 ** octave
        total += amplitude * noise.noise(Vector((x * scale, z * scale, seed * 7.31 + octave * 13.7)))
        amplitude_sum += amplitude
        amplitude *= 0.5
    return total / amplitude_sum


def pixels_of(path):
    """An image file's pixels as stored (no colour conversion), row 0 at the top."""
    image = bpy.data.images.load(str(path), check_existing=False)
    image.colorspace_settings.name = "Non-Color"
    width, height = image.size
    data = np.empty(width * height * 4, np.float32)
    image.pixels.foreach_get(data)
    bpy.data.images.remove(image)
    return data.reshape(height, width, 4)[::-1].copy()


def save_pixels(path, data):
    """Writes HxWx{3,4} floats (row 0 at the top) as an 8-bit PNG, values as given."""
    height, width, channels = data.shape
    rgba = np.ones((height, width, 4), np.float32)
    rgba[..., :channels] = data
    image = bpy.data.images.new("save", width, height, alpha=channels == 4)
    image.colorspace_settings.name = "Non-Color"
    image.pixels.foreach_set(rgba[::-1].ravel())
    image.filepath_raw = str(path)
    image.file_format = "PNG"
    image.save()
    bpy.data.images.remove(image)


def make_mesh(name, vertices, triangles, uvs=None, tints=None, normals=None):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(np.asarray(vertices).tolist(), [], np.asarray(triangles).tolist())
    corners = np.asarray(triangles).reshape(-1)
    if uvs is not None:
        layer = mesh.uv_layers.new(name="UVMap")
        layer.data.foreach_set("uv", np.asarray(uvs, np.float32)[corners].ravel())
    if tints is not None:
        colours = np.ones((len(vertices), 4), np.float32)
        colours[:, :3] = tints
        mesh.color_attributes.new("tint", "FLOAT_COLOR", "POINT").data.foreach_set("color", colours.ravel())
    mesh.update()
    if normals is not None:
        mesh.polygons.foreach_set("use_smooth", np.ones(len(mesh.polygons), bool))
        mesh.normals_split_custom_set_from_vertices(np.asarray(normals).tolist())
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# --- materials -----------------------------------------------------------------

def nodes_of(name):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    tree.nodes.clear()
    return material, tree, tree.nodes.new("ShaderNodeOutputMaterial")


def image_node(tree, image):
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    return node


def tinted(tree, colour):
    tint = tree.nodes.new("ShaderNodeAttribute")
    tint.attribute_name = "tint"
    multiply = tree.nodes.new("ShaderNodeVectorMath")
    multiply.operation = "MULTIPLY"
    tree.links.new(colour, multiply.inputs[0])
    tree.links.new(tint.outputs["Color"], multiply.inputs[1])
    return multiply.outputs[0]


def cut_out(tree, shader, alpha, output):
    """shader where alpha is 1, see-through where it is 0."""
    clear = tree.nodes.new("ShaderNodeBsdfTransparent")
    mix = tree.nodes.new("ShaderNodeMixShader")
    tree.links.new(alpha, mix.inputs[0])
    tree.links.new(clear.outputs[0], mix.inputs[1])
    tree.links.new(shader, mix.inputs[2])
    tree.links.new(mix.outputs[0], output.inputs["Surface"])


def encoded_normal(tree, world_normal):
    """An emission of a world normal in the engine's card frame: the camera looks along
    +Y at cards in the XZ plane, so red = x, green = down (-z), blue = toward it (-y)."""
    split = tree.nodes.new("ShaderNodeSeparateXYZ")
    tree.links.new(world_normal, split.inputs[0])
    join = tree.nodes.new("ShaderNodeCombineXYZ")
    tree.links.new(split.outputs["X"], join.inputs["X"])
    tree.links.new(split.outputs["Z"], join.inputs["Y"])
    tree.links.new(split.outputs["Y"], join.inputs["Z"])
    scale = tree.nodes.new("ShaderNodeVectorMath")
    scale.operation = "MULTIPLY_ADD"
    tree.links.new(join.outputs[0], scale.inputs[0])
    scale.inputs[1].default_value = (0.5, -0.5, -0.5)
    scale.inputs[2].default_value = (0.5, 0.5, 0.5)
    emission = tree.nodes.new("ShaderNodeEmission")
    tree.links.new(scale.outputs[0], emission.inputs["Color"])
    return emission.outputs[0]


def mapped_normal(tree, image, engine_green):
    """The world normal of a tangent-space normal map on this surface. engine_green: the
    map's green runs down the image (the engine's frame); Blender's runs up."""
    texture = image_node(tree, image)
    colour = texture.outputs["Color"]
    if engine_green:
        split = tree.nodes.new("ShaderNodeSeparateColor")
        tree.links.new(colour, split.inputs[0])
        invert = tree.nodes.new("ShaderNodeMath")
        invert.operation = "SUBTRACT"
        invert.inputs[0].default_value = 1.0
        tree.links.new(split.outputs[1], invert.inputs[1])
        join = tree.nodes.new("ShaderNodeCombineColor")
        tree.links.new(split.outputs[0], join.inputs[0])
        tree.links.new(invert.outputs[0], join.inputs[1])
        tree.links.new(split.outputs[2], join.inputs[2])
        colour = join.outputs[0]
    node = tree.nodes.new("ShaderNodeNormalMap")
    node.uv_map = "UVMap"
    tree.links.new(colour, node.inputs["Color"])
    return node.outputs[0]


def leaf_materials(colour_image, normal_image):
    """(lit, normal) for the sprays' leaves and (lit, normal) for their stems."""
    lit, tree, output = nodes_of("IvyLeaf")
    texture = image_node(tree, colour_image)
    colour = tinted(tree, texture.outputs["Color"])
    diffuse = tree.nodes.new("ShaderNodeBsdfDiffuse")
    through = tree.nodes.new("ShaderNodeBsdfTranslucent")
    tree.links.new(colour, diffuse.inputs["Color"])
    tree.links.new(colour, through.inputs["Color"])
    both = tree.nodes.new("ShaderNodeMixShader")
    both.inputs[0].default_value = 0.25
    tree.links.new(diffuse.outputs[0], both.inputs[1])
    tree.links.new(through.outputs[0], both.inputs[2])
    cut_out(tree, both.outputs[0], texture.outputs["Alpha"], output)

    normal, tree, output = nodes_of("IvyLeafNormal")
    texture = image_node(tree, colour_image)
    cut_out(tree, encoded_normal(tree, mapped_normal(tree, normal_image, False)), texture.outputs["Alpha"], output)

    stem, tree, output = nodes_of("IvyStem")
    diffuse = tree.nodes.new("ShaderNodeBsdfDiffuse")
    grain = tree.nodes.new("ShaderNodeTexNoise")
    grain.inputs["Scale"].default_value = 60.0
    ramp = tree.nodes.new("ShaderNodeMixRGB") if hasattr(bpy.types, "ShaderNodeMixRGB") else None
    if ramp is not None:
        ramp.inputs[1].default_value = (0.10, 0.065, 0.04, 1)
        ramp.inputs[2].default_value = (0.23, 0.17, 0.10, 1)
        tree.links.new(grain.outputs[0], ramp.inputs[0])
        tree.links.new(ramp.outputs[0], diffuse.inputs["Color"])
    else:
        diffuse.inputs["Color"].default_value = (0.16, 0.11, 0.07, 1)
    tree.links.new(diffuse.outputs[0], output.inputs["Surface"])

    stem_normal, tree, output = nodes_of("IvyStemNormal")
    geometry = tree.nodes.new("ShaderNodeNewGeometry")
    tree.links.new(encoded_normal(tree, geometry.outputs["Normal"]), output.inputs["Surface"])
    return (lit, normal), (stem, stem_normal)


def card_materials(colour_image, normal_image):
    """(colour as stored, normal) for the pieces' cards when their far atlas is baked,
    and the lit material the .blend keeps on them."""
    flat, tree, output = nodes_of("IvyCardsFlat")
    texture = image_node(tree, colour_image)
    emission = tree.nodes.new("ShaderNodeEmission")
    tree.links.new(tinted(tree, texture.outputs["Color"]), emission.inputs["Color"])
    cut_out(tree, emission.outputs[0], texture.outputs["Alpha"], output)

    normal, tree, output = nodes_of("IvyCardsNormal")
    texture = image_node(tree, colour_image)
    cut_out(tree, encoded_normal(tree, mapped_normal(tree, normal_image, True)), texture.outputs["Alpha"], output)
    return flat, normal, lit_card_material("IvyCards", colour_image, normal_image, True)


def lit_card_material(name, colour_image, normal_image, use_tint, cutoff=0.4):
    material, tree, output = nodes_of(name)
    texture = image_node(tree, colour_image)
    shader = tree.nodes.new("ShaderNodeBsdfPrincipled")
    colour = tinted(tree, texture.outputs["Color"]) if use_tint else texture.outputs["Color"]
    tree.links.new(colour, shader.inputs["Base Color"])
    shader.inputs["Roughness"].default_value = 0.6
    tree.links.new(mapped_normal(tree, normal_image, True), shader.inputs["Normal"])
    clip = tree.nodes.new("ShaderNodeMath")
    clip.operation = "GREATER_THAN"
    clip.inputs[1].default_value = cutoff
    tree.links.new(texture.outputs["Alpha"], clip.inputs[0])
    cut_out(tree, shader.outputs[0], clip.outputs[0], output)
    return material


# --- rendering -------------------------------------------------------------------

def use_gpu(scene):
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


def front_camera(scene, centre_x, centre_z, span):
    """An orthographic camera looking along +Y at a square of the XZ plane."""
    camera = bpy.data.objects.new("BakeCamera", bpy.data.cameras.new("BakeCamera"))
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = span
    camera.data.clip_start, camera.data.clip_end = 0.1, 400.0
    camera.location = (centre_x, -100.0, centre_z)
    camera.rotation_euler = (math.radians(90), 0, 0)
    scene.collection.objects.link(camera)
    scene.camera = camera
    return camera


def render(scene, path, size, samples, raw, sky=None, denoise=False):
    scene.render.resolution_x, scene.render.resolution_y = size
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = sky is None or sky[1]
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_settings.view_transform = "Raw" if raw else "Standard"
    scene.view_settings.look = "None"
    scene.cycles.samples = samples
    scene.cycles.use_denoising = denoise
    scene.cycles.transparent_max_bounces = 32
    scene.cycles.filter_width = 1.0
    if scene.world is None:
        scene.world = bpy.data.worlds.new("Sky")
        scene.world.use_nodes = True
    background = scene.world.node_tree.nodes["Background"]
    background.inputs[0].default_value = (*(sky[0] if sky else (0, 0, 0)), 1)
    background.inputs[1].default_value = 1.0
    scene.render.filepath = str(path)
    bpy.ops.render.render(write_still=True)


def finish_normal(raw_path, colour_path, out_path):
    """A rendered normal pass as a normal map: unit length, flat where nothing was drawn."""
    data = pixels_of(raw_path)
    alpha = pixels_of(colour_path)[..., 3]
    vector = data[..., :3] * 2 - 1
    vector[alpha < 0.08] = (0, 0, 1)
    vector[..., 2] = np.maximum(vector[..., 2], 0.05)
    vector /= np.linalg.norm(vector, axis=2, keepdims=True)
    save_pixels(out_path, vector * 0.5 + 0.5)


# --- the leaf sprays (cluster atlas) ------------------------------------------------

class Sprays:
    """Leaves and stems of every tile, laid out as the atlas is: x, z in metres from its
    bottom left, y toward the camera negative."""

    def __init__(self, leaf_alpha, rng):
        self.rng = rng
        self.vertices, self.triangles, self.uvs, self.tints = [], [], [], []
        self.stems = []          # (points Nx3, radii N)
        size = leaf_alpha.shape[0]
        self.kinds, self.weights = [], []
        for (x0, y0, x1, y1), base, tip, weight in LEAVES:
            window = leaf_alpha[y0:y1, x0:x1] > 0.5
            rows, columns = np.nonzero(window.any(axis=1))[0], np.nonzero(window.any(axis=0))[0]
            left, right = x0 + columns[0] - 2, x0 + columns[-1] + 3
            top, bottom = y0 + rows[0] - 2, y0 + rows[-1] + 3
            axis = np.array([tip[0] - base[0], -(tip[1] - base[1])], float)
            length = np.linalg.norm(axis)
            axis /= length
            side = np.array([-axis[1], axis[0]])
            corners = [(left, bottom), (right, bottom), (right, top), (left, top)]
            corners.append(((left + right) / 2, (top + bottom) / 2))
            local, uv = [], []
            for px, py in corners:
                offset = np.array([px - base[0], -(py - base[1])], float)
                local.append((offset @ axis / length, offset @ side / length))
                uv.append((px / size, 1 - py / size))
            self.kinds.append((np.array(local), np.array(uv)))
            self.weights.append(weight)

    def leaf(self, tile, x, z, depth, heading, size, lift=None):
        """One leaf with its base at (x, z), its tip toward `heading` (radians in the
        wall's plane). False when it would leave the tile."""
        rng = self.rng
        local, uv = self.kinds[rng.choices(range(len(self.kinds)), self.weights)[0]]
        tip = np.array([math.cos(heading), 0.0, math.sin(heading)])
        out = np.array([0.0, -1.0, 0.0])
        side = np.cross(out, tip)
        pitch = math.radians(rng.uniform(-8, 30) if lift is None else lift)
        tip, out = tip * math.cos(pitch) + out * math.sin(pitch), out * math.cos(pitch) - tip * math.sin(pitch)
        roll = math.radians(rng.gauss(0, 16))
        side, out = side * math.cos(roll) + out * math.sin(roll), out * math.cos(roll) - side * math.sin(roll)
        mirror = -1.0 if rng.random() < 0.5 else 1.0
        origin = np.array([x, -depth, z])
        points = origin + size * (local[:, :1] * tip + mirror * local[:, 1:] * side)
        points[4] += out * size * rng.uniform(0.05, 0.14)
        x0, z0, width, height = TILES[tile]
        margin = 0.004
        if (points[:, 0].min() < x0 + margin or points[:, 0].max() > x0 + width - margin or
                points[:, 2].min() < z0 + margin or points[:, 2].max() > z0 + height - margin):
            return False
        points[:, 1] = np.minimum(points[:, 1], -0.003)
        first = len(self.vertices)
        self.vertices += points.tolist()
        self.uvs += uv.tolist()
        value = rng.uniform(0.8, 1.1)
        fate = rng.random()
        hue = (1.14, 1.04, 0.66) if fate < 0.07 else (1.12, 0.8, 0.55) if fate < 0.10 else \
            (rng.uniform(0.92, 1.06), 1.0, rng.uniform(0.9, 1.05))
        self.tints += [[value * c for c in hue]] * 5
        order = (0, 1, 2, 3) if np.cross(points[1] - points[0], points[2] - points[0])[1] < 0 else (3, 2, 1, 0)
        for k in range(4):
            self.triangles.append((first + order[k], first + order[(k + 1) % 4], first + 4))
        return True

    def strand(self, tile, path, depth, spacing, sizes, taper=False, radius=0.0022):
        """A stem along `path` ([(x, z)]) with leaves on petioles to either side."""
        rng = self.rng
        path = np.asarray(path, float)
        x0, z0, width, height = TILES[tile]
        path[:, 0] = np.clip(path[:, 0], x0 + 0.004, x0 + width - 0.004)
        path[:, 1] = np.clip(path[:, 1], z0 + 0.003, z0 + height - 0.003)
        lengths = np.concatenate([[0.0], np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))])
        total = lengths[-1]
        depths = depth + 0.012 * np.sin(lengths * 9 + rng.uniform(0, 6))
        points = np.stack([path[:, 0], -depths, path[:, 1]], axis=1)
        radii = radius * (1 - 0.6 * lengths / max(total, 1e-6)) if taper else np.full(len(path), radius)
        self.stems.append((points, radii))
        along, turn = rng.uniform(0, spacing), rng.choice((-1, 1))
        while along < total:
            k = min(np.searchsorted(lengths, along), len(path) - 1)
            direction = path[k] - path[max(k - 1, 0)] if k else path[1] - path[0]
            direction /= max(np.linalg.norm(direction), 1e-9)
            angle = math.atan2(direction[1], direction[0]) + turn * math.radians(rng.uniform(45, 85))
            stalk = np.array([math.cos(angle), math.sin(angle) - 0.35])
            stalk /= np.linalg.norm(stalk)
            reach = rng.uniform(0.018, 0.05)
            base = path[k] + stalk * reach
            size = rng.uniform(*sizes) * ((1 - 0.45 * along / total) if taper else 1.0)
            hang = stalk * 0.55 + np.array([0.0, -1.0])
            heading = math.atan2(hang[1], hang[0]) + math.radians(rng.gauss(0, 20))
            leaf_depth = depths[k] + rng.uniform(0.004, 0.02)
            if self.leaf(tile, base[0], base[1], leaf_depth, heading, size):
                self.stems.append((np.array([points[k], [base[0], -leaf_depth + 0.002, base[1]]]),
                                   np.array([0.0009, 0.0007])))
            along += spacing * rng.uniform(0.7, 1.3)
            turn = -turn

    def hanging(self, tile, count, spacing, sizes, ends=None):
        x0, z0, width, height = TILES[tile]
        rng = self.rng
        for k in range(count):
            centre = x0 + width * (0.16 + 0.68 * (k + rng.uniform(0.2, 0.8)) / count)
            end = 1.0 if ends is None else rng.uniform(*ends)
            sway, wave, phase = rng.uniform(0.012, 0.035), rng.uniform(5, 11), rng.uniform(0, 6)
            down = np.arange(0.0, height * end, 0.02)
            path = [(centre + sway * math.sin(wave * d + phase) + 0.5 * sway * math.sin(2.3 * wave * d + phase),
                     z0 + height - d) for d in down]
            self.strand(tile, path, rng.uniform(0.012, 0.08), spacing, sizes, taper=ends is not None)

    def wander(self, tile, start, heading, length, depth, spacing, sizes, bend=14.0, up=0.0):
        """A climbing stem: from `start` along `heading` (degrees), turning as it goes."""
        rng = self.rng
        path, position = [start], np.array(start, float)
        for _ in range(int(length / 0.02)):
            heading += rng.gauss(0, bend) + (90 - heading) * up
            position = position + 0.02 * np.array([math.cos(math.radians(heading)), math.sin(math.radians(heading))])
            path.append(tuple(position))
        self.strand(tile, path, depth, spacing, sizes, taper=True, radius=0.0026)

    def scatter(self, tile, step, passes, keep, sizes, seed):
        """Leaves on a jittered grid wherever keep(u, v) (the tile's 0..1 frame) allows."""
        rng = self.rng
        x0, z0, width, height = TILES[tile]
        for layer in range(passes):
            for iz in range(int(height / step)):
                for ix in range(int(width / step)):
                    x = x0 + (ix + rng.random()) * step
                    z = z0 + (iz + rng.random()) * step
                    if rng.random() > keep((x - x0) / width, (z - z0) / height):
                        continue
                    heading = math.radians(-90 + rng.gauss(0, 32))
                    self.leaf(tile, x, z, rng.uniform(0.008, 0.075), heading, rng.uniform(*sizes))

    def build(self):
        rng = self.rng
        leaf = (0.055, 0.095)
        self.hanging("H0", 6, 0.03, leaf)
        self.hanging("H1", 4, 0.032, leaf)
        self.hanging("H2", 2, 0.04, (0.05, 0.085))
        self.hanging("H3", 5, 0.032, leaf, ends=(0.3, 0.97))

        def mat(u, v):
            distance = (abs(2 * u - 1) ** 2.6 + abs(2 * v - 1) ** 2.6) ** (1 / 2.6)
            return 1.0 if (1 - distance) * 2.2 + 1.9 * fbm(u * 3.5, v * 3.5, 3) > 0.12 else 0.0
        for k in range(9):       # stems under the mat, seen at its ragged edges
            self.wander("P0", (rng.uniform(0.15, 0.85), rng.uniform(0.03, 0.3)), rng.uniform(60, 120),
                        rng.uniform(0.5, 0.8), 0.006, 0.05, leaf, bend=9, up=0.05)
        self.scatter("P0", 0.042, 2, mat, leaf, 3)

        x0, z0, width, height = TILES["C0"]     # sprays climbing out of the bottom middle
        for k in range(5):
            self.wander("C0", (x0 + width * rng.uniform(0.4, 0.6), z0 + 0.012), 90 + (k - 2) * 24 + rng.gauss(0, 8),
                        rng.uniform(0.3, 0.44), rng.uniform(0.01, 0.05), 0.03, leaf, bend=8, up=0.04)

        def clump(radius, density, seed):
            def keep(u, v):
                distance = math.hypot(u - 0.5, v - 0.5) / radius
                return density if (1 - distance) + 1.1 * fbm(u * 4, v * 4, seed) > 0.22 else 0.0
            return keep
        x0, z0, width, height = TILES["C1"]
        for k in range(3):
            self.wander("C1", (x0 + width * rng.uniform(0.3, 0.7), z0 + height * rng.uniform(0.15, 0.4)),
                        rng.uniform(40, 140), 0.25, 0.008, 0.035, leaf)
        self.scatter("C1", 0.045, 1, clump(0.4, 0.75, 11), leaf, 11)

        x0, z0, width, height = TILES["C2"]     # tendrils across the tile
        self.wander("C2", (x0 + 0.05, z0 + 0.04), 50, 0.55, 0.02, 0.045, (0.05, 0.085), bend=10)
        self.wander("C2", (x0 + 0.28, z0 + 0.03), 100, 0.4, 0.04, 0.05, (0.05, 0.085), bend=12)
        self.wander("C2", (x0 + 0.12, z0 + 0.2), 20, 0.3, 0.03, 0.05, (0.045, 0.08), bend=12)

        self.scatter("C3", 0.04, 2, clump(0.44, 0.95, 23), leaf, 23)

    def objects(self, leaf_material, stem_material):
        leaves = make_mesh("IvySprays", np.array(self.vertices), np.array(self.triangles), np.array(self.uvs),
                           np.array(self.tints))
        leaves.data.materials.append(leaf_material)
        curve = bpy.data.curves.new("IvySprayStems", "CURVE")
        curve.dimensions = "3D"
        curve.bevel_depth = 1.0
        curve.bevel_resolution = 1
        curve.resolution_u = 1
        for points, radii in self.stems:
            spline = curve.splines.new("POLY")
            spline.points.add(len(points) - 1)
            spline.points.foreach_set("co", np.concatenate([points, np.ones((len(points), 1))], axis=1).ravel())
            spline.points.foreach_set("radius", np.asarray(radii, float))
        stems = bpy.data.objects.new("IvySprayStems", curve)
        bpy.context.scene.collection.objects.link(stems)
        curve.materials.append(stem_material)
        return leaves, stems


# --- the pieces ----------------------------------------------------------------------

class Piece:
    """Cards against a wall in Blender's frame: x along it, z up, the wall at y = 0 and
    the street toward -y."""

    def __init__(self, name, seed):
        self.name, self.rng = name, random.Random(seed)
        self.cards = []          # (9 positions, 9 normals, 9 uvs, tint, level 0 only)

    def card(self, tile, x, z, depth, scale=1.0, turn=0.0, pitch=0.0, yaw=0.0, stretch=1.0, extra=False,
             bulge=None):
        """A tile centred on (x, z); angles in degrees: `turn` in the wall's plane,
        `pitch` leans the top out of the wall, `yaw` swings a side out."""
        rng = self.rng
        x0, z0, tile_width, tile_height = TILES[tile]
        width, height = tile_width * scale, tile_height * scale * stretch
        bulge = rng.uniform(0.03, 0.07) * min(scale, 1.2) if bulge is None else bulge
        t, p, w = math.radians(turn), math.radians(pitch), math.radians(yaw)
        in_plane = np.array([[math.cos(t), 0, -math.sin(t)], [0, 1, 0], [math.sin(t), 0, math.cos(t)]])
        lean = np.array([[1, 0, 0], [0, math.cos(p), -math.sin(p)], [0, math.sin(p), math.cos(p)]])
        swing = np.array([[math.cos(w), -math.sin(w), 0], [math.sin(w), math.cos(w), 0], [0, 0, 1]])
        rotation = swing @ lean @ in_plane
        mirror = rng.random() < 0.5
        positions, normals, uvs = [], [], []
        for b in (-1, 0, 1):
            for a in (-1, 0, 1):
                local = np.array([a * width / 2, -bulge if a == 0 and b == 0 else 0.0, b * height / 2])
                positions.append(rotation @ local + (x, -depth, z))
                normal = np.array([DOME * a, -1.0, DOME * b])
                normals.append(rotation @ (normal / np.linalg.norm(normal)))
                u = 0.5 - a * 0.5 if mirror else 0.5 + a * 0.5
                uvs.append(((x0 + u * tile_width) / ATLAS_METRES, (z0 + (0.5 + b * 0.5) * tile_height) / ATLAS_METRES))
        positions = np.array(positions)
        positions[:, 1] += min(0.0, -WALL_GAP - positions[:, 1].max())
        value = rng.uniform(0.84, 1.08)
        fate = rng.random()
        hue = (1.1, 1.03, 0.74) if fate < 0.1 else (1.12, 0.86, 0.66) if fate < 0.15 else (1.0, 1.0, 1.0)
        self.cards.append((positions, np.array(normals), np.array(uvs), [value * c for c in hue], extra))

    def level(self, detail):
        """positions, normals, uvs, tints, triangles of level 0 (bulged grids) or 1 (flat)."""
        positions, normals, uvs, tints, triangles = [], [], [], [], []
        for card_positions, card_normals, card_uvs, tint, extra in self.cards:
            if extra and detail:
                continue
            first = len(positions)
            keep = range(9) if detail == 0 else (0, 2, 6, 8)
            positions += [card_positions[k] for k in keep]
            normals += [card_normals[k] for k in keep]
            uvs += [card_uvs[k] for k in keep]
            tints += [tint] * len(keep)
            if detail == 0:
                for b in range(2):
                    for a in range(2):
                        corner = first + b * 3 + a
                        triangles += [(corner, corner + 1, corner + 4), (corner, corner + 4, corner + 3)]
            else:
                triangles += [(first, first + 1, first + 3), (first, first + 3, first + 2)]
        return np.array(positions), np.array(normals), np.array(uvs), np.array(tints), np.array(triangles)

    def recentre(self, x):
        for positions, *_ in self.cards:
            positions[:, 0] -= x

    # --- layouts ---

    def mat(self, x, z, depth=None, scale=None):
        rng = self.rng
        # Mats lie nearly in one plane, so neighbours read as one surface and not as plates.
        self.card("P0", x, z, rng.uniform(0.1, 0.14) if depth is None else depth,
                  rng.uniform(1.0, 1.25) if scale is None else scale, turn=rng.gauss(0, 20),
                  pitch=rng.uniform(-3, 3), yaw=rng.uniform(-3, 3))

    def fringe(self, x, z, reach, low=None):
        """A small card on a mat's rim, breaking its outline."""
        rng = self.rng
        angle = rng.uniform(0, 2 * math.pi)
        z = z + reach * math.sin(angle)
        self.small(x + reach * math.cos(angle), z if low is None else max(z, low), tiles=("C1", "C3", "C0"),
                   weights=(3, 2, 2))

    def small(self, x, z, tiles=("C1", "C3", "C0", "C2"), weights=(3, 3, 2, 1), scale=(1.0, 1.35), depth=None):
        rng = self.rng
        self.card(rng.choices(tiles, weights)[0], x, z, rng.uniform(0.07, 0.2) if depth is None else depth,
                  rng.uniform(*scale), turn=rng.gauss(0, 14), pitch=rng.uniform(-12, 12), yaw=rng.uniform(-14, 14))

    def leaning(self, x, z):
        """A clump hanging out of a mat: its top at the wall, its foot out (level 0 only)."""
        rng = self.rng
        self.card(rng.choice(("C1", "C3")), x, z, 0.2, rng.uniform(0.8, 1.0), turn=rng.gauss(0, 12),
                  pitch=-rng.uniform(26, 38), yaw=rng.uniform(-15, 15), extra=True)

    def strands(self, x, top, length, depth, thin=False):
        """A column of hanging tiles from `top` down `length`, ending in a tapering one."""
        rng = self.rng
        z = top
        while length > 0.3:
            last = length < 1.45
            tile = "H3" if last else rng.choice(("H1", "H2") if thin else ("H0", "H0", "H1"))
            scale = rng.uniform(1.0, 1.2)
            stretch = min(max(length / scale, 0.75), 1.25) if last else 1.0
            height = scale * stretch
            self.card(tile, x + rng.uniform(-0.05, 0.05), z - height / 2, depth + rng.uniform(-0.02, 0.02), scale,
                      turn=rng.gauss(0, 2.5), pitch=rng.uniform(-3, 5), yaw=rng.uniform(-18, 18), stretch=stretch,
                      bulge=rng.uniform(0.02, 0.05))
            z -= height * rng.uniform(0.72, 0.84)
            length -= height * 0.78
            if last:
                break

    def sheet(self, width, height, from_top):
        """Ivy grown from roots along the ground (or along the roof edge, downward)."""
        rng = self.rng
        seed = rng.randrange(1000)
        cell = 0.1
        columns, rows = int(width / cell) + 1, int(height / cell) + 1
        field = np.zeros((rows, columns))
        xs = np.arange(columns) * cell
        reach = np.array([0.6 + 1.1 * fbm(x / (width * 0.4) + 3.1, 0.0, seed) for x in xs])
        reach = np.clip(reach, 0.3, 1.0)
        reach /= reach.max()
        side = np.clip(np.minimum(xs, width - xs) / (0.2 * width), 0, 1)
        reach = reach * (0.4 + 0.6 * side ** 0.7) * height * 0.96
        grid_z, grid_x = np.mgrid[0:rows, 0:columns] * cell

        def splat(x, z, radius):
            field[...] += np.exp(-((grid_x - x) ** 2 + (grid_z - z) ** 2) / (2 * (radius / 2) ** 2))

        roots = max(3, round(width / 1.3))
        groups = [rng.uniform(0.15, 0.85) for _ in range(max(2, round(width / 3.5)))]
        walkers = [[width * min(max(rng.choice(groups) + rng.gauss(0, 0.11), 0.07), 0.93), 0.0, 90 + rng.gauss(0, 16)]
                   for _ in range(roots)]
        tips, walked = [], 0
        while walkers and walked < 500:
            x, z, heading = walkers.pop()
            walked += 1
            limit = rng.uniform(0.7, 1.02)
            while True:
                splat(x, z, 0.36 * (1 - 0.6 * z / height) + 0.1)
                heading += rng.gauss(0, 11) + (90 - heading) * 0.1
                x += 0.2 * math.cos(math.radians(heading))
                z += 0.2 * math.sin(math.radians(heading))
                if not 0.35 < x < width - 0.35 or z < 0 or z > reach[min(int(x / cell), columns - 1)] * limit:
                    tips.append((x, z, heading))
                    break
                if rng.random() < 0.075 and len(walkers) < 60:
                    walkers.append([x, z, heading + rng.choice((-1, 1)) * rng.uniform(25, 55)])
        for row in range(rows):           # bare patches higher up
            for column in range(columns):
                hole = fbm(column * cell / 2.2, row * cell / 2.2, seed + 5)
                gap = smoothstep(-0.2, 0.08, hole) if width > 4 else smoothstep(-0.34, -0.1, hole)
                field[row, column] *= 1 - (1 - gap) * smoothstep(0.04, 0.2, row * cell / height)

        def density(x, z):
            row, column = int(round(z / cell)), int(round(x / cell))
            return field[row, column] if 0 <= row < rows and 0 <= column < columns else 0.0

        def place(x, z):                  # growth space -> the piece's own frame
            return (x, -z) if from_top else (x, z)

        dense, sparse = 3.3, 0.42
        large = width > 7
        spacing = 0.8 if large else 0.62
        for iz in range(int(height / spacing) + 1):
            for ix in range(int(width / spacing) + 1):
                x, z = (ix + rng.uniform(0.2, 0.8)) * spacing, (iz + rng.uniform(0.2, 0.8)) * spacing
                if density(x, z) > dense:
                    x = min(max(x, 0.5), width - 0.5)
                    px, pz = place(x, z)
                    self.mat(px, max(pz, 0.42) if not from_top else pz, scale=rng.uniform(1.25, 1.55) if large else None)
                    for _ in range(1 if large or rng.random() < 0.5 else 2):
                        self.fringe(px, pz, rng.uniform(0.4, 0.62) * (1.25 if large else 1.0), None if from_top else 0.2)
                    if rng.random() < 0.14:
                        self.leaning(px + rng.uniform(-0.2, 0.2), pz + rng.uniform(-0.2, 0.2))
                    if rng.random() < (0.16 if from_top else 0.05):
                        self.strands(px, pz, rng.uniform(0.8, 2.2 if from_top else 1.2), rng.uniform(0.2, 0.26), thin=True)
        spacing = 0.36
        for iz in range(int(height / spacing) + 1):
            for ix in range(int(width / spacing) + 1):
                x, z = (ix + rng.uniform(0.1, 0.9)) * spacing, (iz + rng.uniform(0.1, 0.9)) * spacing
                if sparse < density(x, z) < dense * 1.15 and rng.random() < 0.9:
                    x = min(max(x, 0.3), width - 0.3)
                    px, pz = place(x, z)
                    if from_top and rng.random() < 0.45:
                        self.strands(px, pz + 0.3, rng.uniform(0.7, 1.6), rng.uniform(0.08, 0.2), thin=rng.random() < 0.5)
                    else:
                        self.small(px, pz if from_top else max(pz, 0.2))
        for x, z, heading in tips:
            x = min(max(x, 0.35), width - 0.35)
            px, pz = place(x, z)
            if from_top:
                self.strands(px, pz + 0.4, rng.uniform(0.8, 2.0), rng.uniform(0.08, 0.18), thin=rng.random() < 0.6)
            else:
                self.card("C0", px, pz, rng.uniform(0.07, 0.16), rng.uniform(1.1, 1.4), turn=(heading - 90) * 0.8,
                          pitch=rng.uniform(-8, 8), yaw=rng.uniform(-12, 12))
                if rng.random() < 0.5:
                    self.card("C2", px + rng.uniform(-0.25, 0.25), pz + 0.3, rng.uniform(0.06, 0.12),
                              rng.uniform(1.1, 1.4), turn=rng.gauss(0, 25))
        if from_top:
            self.spill(width, 0.35, width - 0.35)
        self.recentre(width / 2)

    def spill(self, width, left, right, lift=0.08):
        """Clumps along the edge a piece hangs from, hiding the line."""
        rng = self.rng
        x = left
        while x < right:
            if rng.random() < 0.3:
                self.small(x, lift - 0.12 + rng.uniform(-0.05, 0.05), tiles=("C3",), weights=(1,), scale=(1.5, 1.9))
            else:
                self.small(x, lift + rng.uniform(-0.1, 0.1), tiles=("C3", "C1"), weights=(3, 2), scale=(1.1, 1.5))
            x += rng.uniform(0.28, 0.45)

    def curtain(self, width, length):
        rng = self.rng
        for layer, depth in enumerate((0.09, 0.2)):
            x = 0.25 + layer * 0.14
            while x < width - 0.25:
                middle = 1 - abs(x / width * 2 - 1) ** 2
                reach = length * (0.25 + 0.75 * rng.random() ** 0.8) * (0.7 + 0.3 * middle)
                self.strands(x, rng.uniform(-0.1, 0.25), reach, depth, thin=rng.random() < 0.3)
                x += rng.uniform(0.24, 0.4)
        self.spill(width, 0.3, width - 0.3)
        self.recentre(width / 2)

    def clump(self, width, height):
        rng = self.rng
        x = 0.4
        while x < width - 0.4:
            middle = 1 - abs(x / width * 2 - 1) ** 2
            rise = height * (0.25 + 0.5 * middle) * rng.uniform(0.7, 1.0)
            self.card("C3", x, rise * 0.35, rng.uniform(0.12, 0.2), rng.uniform(1.5, 1.9), turn=rng.gauss(0, 15),
                      pitch=rng.uniform(-14, 6), yaw=rng.uniform(-12, 12), bulge=rng.uniform(0.07, 0.11))
            self.card("C1", x + rng.uniform(-0.3, 0.3), rise * 0.2, rng.uniform(0.06, 0.1), rng.uniform(1.4, 1.8),
                      turn=rng.gauss(0, 15))
            self.small(x + rng.uniform(-0.2, 0.2), rise * 0.8, tiles=("C3", "C1", "C0"), weights=(3, 2, 2),
                       scale=(1.1, 1.5))
            self.card(rng.choice(("C1", "C3")), x + rng.uniform(-0.2, 0.2), rise * 0.3, 0.2, rng.uniform(0.9, 1.1),
                      turn=rng.gauss(0, 12), pitch=-rng.uniform(25, 40), yaw=rng.uniform(-15, 15))
            if rng.random() < 0.6:
                self.strands(x + rng.uniform(-0.2, 0.2), 0.0, rng.uniform(0.5, 1.3), rng.uniform(0.1, 0.24), thin=True)
            x += rng.uniform(0.4, 0.6)
        self.recentre(width / 2)


def build_piece(name):
    kind, width, height, seed = PIECES[name]
    piece = Piece(name, seed)
    if kind == "sheet":
        piece.sheet(width, height, False)
    elif kind == "hang":
        piece.sheet(width, height, True)
    elif kind == "curtain":
        piece.curtain(width, height)
    else:
        piece.clump(width, height)
    return piece


def pack(sizes):
    """Shelf packing of (name, width, height) pixel rectangles into the far atlas."""
    placed, x, y, shelf = {}, 0, 0, 0
    for name, width, height in sorted(sizes, key=lambda s: -s[2]):
        if x + width > ATLAS:
            x, y, shelf = 0, y + shelf, 0
        placed[name] = (x, y, width, height)
        x, shelf = x + width, max(shelf, height)
    if y + shelf > ATLAS:
        raise SystemExit(f"the far atlas is full: {y + shelf} rows")
    return placed


def far_cards(alpha, rect, bounds, density):
    """A piece's far level: its front view cut into a few cells, each a quad trimmed to
    what it shows, empty ones dropped. bounds: (x min, z min, x max, z max) in metres."""
    rx, ry, rw, rh = rect
    pad = 4
    x_min, z_min, x_max, z_max = bounds
    span = max(x_max - x_min, z_max - z_min) / 4
    columns, rows = math.ceil((x_max - x_min) / span - 0.01), math.ceil((z_max - z_min) / span - 0.01)
    inner_w, inner_h = rw - 2 * pad, rh - 2 * pad
    positions, uvs, triangles = [], [], []
    for row in range(rows):
        for column in range(columns):
            left, right = rx + pad + inner_w * column // columns, rx + pad + inner_w * (column + 1) // columns
            top, bottom = ry + pad + inner_h * row // rows, ry + pad + inner_h * (row + 1) // rows
            window = alpha[top:bottom, left:right]
            if (window > 0.4).mean() < 0.015:
                continue
            filled = window > 0.15
            ys, xs = np.nonzero(filled.any(axis=1))[0], np.nonzero(filled.any(axis=0))[0]
            left, right = left + max(xs[0] - 1, 0), left + min(xs[-1] + 2, window.shape[1])
            top, bottom = top + max(ys[0] - 1, 0), top + min(ys[-1] + 2, window.shape[0])
            first = len(positions)
            for px, py in ((left, bottom), (right, bottom), (right, top), (left, top)):
                positions.append((x_min + (px - rx - pad) / density, -FAR_DEPTH, z_max - (py - ry - pad) / density))
                uvs.append((px / ATLAS, 1 - py / ATLAS))
            triangles += [(first, first + 1, first + 2), (first, first + 2, first + 3)]
    count = len(positions)
    return (np.array(positions), np.tile([0.0, -1.0, 0.0], (count, 1)), np.array(uvs), np.ones((count, 3)),
            np.array(triangles))


def engine_level(positions, normals, uvs, tints, triangles):
    """A level in the engine's frame (x along the wall, y up, z out of it; v = 0 at the
    top row) as plain lists."""
    turn = lambda v: np.stack([v[:, 0], v[:, 2], -v[:, 1]], axis=1)
    return {"positions": np.round(turn(positions), 4).tolist(), "normals": np.round(turn(normals), 4).tolist(),
            "uvs": np.round(np.stack([uvs[:, 0], 1 - uvs[:, 1]], axis=1), 5).tolist(),
            "colors": np.round(tints, 3).tolist(), "triangles": triangles.tolist()}


def build(leaf_colour, leaf_normal, work):
    work = Path(work)
    work.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    use_gpu(scene)

    # 1. The cluster atlas.
    colour_image = bpy.data.images.load(str(leaf_colour))
    normal_image = bpy.data.images.load(str(leaf_normal))
    normal_image.colorspace_settings.name = "Non-Color"
    sprays = Sprays(pixels_of(leaf_colour)[..., 3], random.Random(7))
    sprays.build()
    (leaf_lit, leaf_flat), (stem_lit, stem_flat) = leaf_materials(colour_image, normal_image)
    leaves, stems = sprays.objects(leaf_lit, stem_lit)
    print(f"sprays: {len(sprays.triangles) // 4} leaves, {len(sprays.stems)} stems")
    wall = make_mesh("BakeWall", [(-1, 0.004, -1), (3, 0.004, -1), (3, 0.004, 3), (-1, 0.004, 3)], [(0, 1, 2), (0, 2, 3)])
    wall_material, tree, output = nodes_of("BakeWall")
    diffuse = tree.nodes.new("ShaderNodeBsdfDiffuse")
    diffuse.inputs["Color"].default_value = (0.22, 0.2, 0.17, 1)
    tree.links.new(diffuse.outputs[0], output.inputs["Surface"])
    wall.data.materials.append(wall_material)
    wall.visible_camera = False
    camera = front_camera(scene, ATLAS_METRES / 2, ATLAS_METRES / 2, ATLAS_METRES)
    clusters_colour = work / "Ivy_Clusters_Color.png"
    render(scene, clusters_colour, (ATLAS, ATLAS), 160, False, sky=((1.25, 1.25, 1.25), True), denoise=True)
    leaves.data.materials[0], stems.data.materials[0] = leaf_flat, stem_flat
    wall.hide_render = True
    render(scene, work / "clusters_normal_raw.png", (ATLAS, ATLAS), 24, True)
    finish_normal(work / "clusters_normal_raw.png", clusters_colour, work / "Ivy_Clusters_Normal.png")
    leaves.data.materials[0], stems.data.materials[0] = leaf_lit, stem_lit
    leaves.hide_render = stems.hide_render = True

    # 2. The pieces, and their front views in the far atlas.
    cluster_colour_image = bpy.data.images.load(str(clusters_colour))
    cluster_normal_image = bpy.data.images.load(str(work / "Ivy_Clusters_Normal.png"))
    cluster_normal_image.colorspace_settings.name = "Non-Color"
    flat, normal, lit = card_materials(cluster_colour_image, cluster_normal_image)
    pieces, sizes, densities, bounds, objects = {}, [], {}, {}, {}
    for name in PIECES:
        piece = pieces[name] = build_piece(name)
        positions = piece.level(0)[0]
        low, high = positions.min(axis=0), positions.max(axis=0)
        bounds[name] = (low[0], low[2], high[0], high[2])
        width, height = high[0] - low[0], high[2] - low[2]
        densities[name] = min(96.0, 590.0 / height, 540.0 / width)
        sizes.append((name, math.ceil(width * densities[name]) + 8, math.ceil(height * densities[name]) + 8))
    rects = pack(sizes)
    cursor = 4.0
    for name, piece in pieces.items():
        positions, normals, uvs, tints, triangles = piece.level(0)
        obj = objects[name] = make_mesh(name, positions, triangles, uvs, tints, normals)
        obj.data.materials.append(flat)
        rx, ry, rw, rh = rects[name]
        x_min, z_min, x_max, z_max = bounds[name]
        scale = densities[name] * 0.01          # the far atlas is rendered at 100 px/m
        obj.scale = (scale, scale, scale)
        obj.location = ((rx + 4) * 0.01 - x_min * scale, 0, (ATLAS - ry - 4) * 0.01 - z_max * scale)
    camera.location = (ATLAS * 0.005, -100.0, ATLAS * 0.005)
    camera.data.ortho_scale = ATLAS * 0.01
    far_colour = work / "Ivy_Far_Color.png"
    render(scene, far_colour, (ATLAS, ATLAS), 24, False)
    for obj in objects.values():
        obj.data.materials[0] = normal
    render(scene, work / "far_normal_raw.png", (ATLAS, ATLAS), 24, True)
    finish_normal(work / "far_normal_raw.png", far_colour, work / "Ivy_Far_Normal.png")
    far_alpha = pixels_of(far_colour)[..., 3]

    # 3. The levels, and the .blend: the pieces in a row at their real size.
    out = {}
    for name, piece in pieces.items():
        kind, width, height, _ = PIECES[name]
        far = far_cards(far_alpha, rects[name], bounds[name], densities[name])
        levels = [piece.level(0), piece.level(1), far]
        low, high = levels[0][0].min(axis=0), levels[0][0].max(axis=0)
        out[name] = {
            "kind": kind, "nominal": [width, height],
            # Engine frame: x along the wall, y up, z out of the wall.
            "min": [round(float(v), 3) for v in (low[0], low[2], -high[1])],
            "max": [round(float(v), 3) for v in (high[0], high[2], -low[1])],
            "cards": len(piece.cards), "farPixelsPerMetre": round(densities[name], 1),
            "levels": [engine_level(*level) for level in levels],
        }
        obj = objects[name]
        obj.scale = (1, 1, 1)
        obj.location = (cursor - bounds[name][0], 0, 0)
        obj.data.materials[0] = lit
        cursor += bounds[name][2] - bounds[name][0] + 1.0
        print(f"{name}: {len(piece.cards)} cards, " + " / ".join(str(len(level[4])) for level in levels) + " triangles")
    (work / "pieces.json").write_text(json.dumps(out), encoding="utf-8")
    leaves.hide_render = stems.hide_render = False
    bpy.ops.wm.save_as_mainfile(filepath=str(work / "ivy.blend"))


# --- preview of the cooked meshes -------------------------------------------------------

def read_native(path):
    """positions, normals, uvs, colours, triangles of an engine .mesh (version 7:
    264-byte vertices, uint32 indices), turned into Blender's frame."""
    raw = Path(path).read_bytes()
    _, _, count, index_count = struct.unpack_from("<4I", raw, 0)
    data = np.frombuffer(raw, np.float32, count * 66, 16).reshape(count, 66)
    triangles = np.frombuffer(raw, np.uint32, index_count, 16 + count * 264).reshape(-1, 3)
    turn = lambda v: np.stack([v[:, 0], -v[:, 2], v[:, 1]], axis=1)
    uvs = np.stack([data[:, 6], 1 - data[:, 7]], axis=1)
    return turn(data[:, 0:3]), turn(data[:, 3:6]), uvs, data[:, 14:17], triangles


def preview(work, meshes):
    work, meshes = Path(work), Path(meshes)
    table = json.loads((work / "pieces.json").read_text(encoding="utf-8"))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    use_gpu(scene)
    images = {}
    for name in ("Ivy_Clusters_Color", "Ivy_Clusters_Normal", "Ivy_Far_Color", "Ivy_Far_Normal"):
        images[name] = bpy.data.images.load(str(work / f"{name}.png"))
        if name.endswith("Normal"):
            images[name].colorspace_settings.name = "Non-Color"
    near = lit_card_material("Near", images["Ivy_Clusters_Color"], images["Ivy_Clusters_Normal"], True)
    far = lit_card_material("Far", images["Ivy_Far_Color"], images["Ivy_Far_Normal"], False)

    brick, tree, output = nodes_of("Wall")
    shader = tree.nodes.new("ShaderNodeBsdfPrincipled")
    bricks = tree.nodes.new("ShaderNodeTexBrick")
    bricks.inputs["Color1"].default_value = (0.36, 0.17, 0.12, 1)
    bricks.inputs["Color2"].default_value = (0.3, 0.15, 0.11, 1)
    bricks.inputs["Mortar"].default_value = (0.45, 0.42, 0.38, 1)
    bricks.inputs["Scale"].default_value = 1.0
    bricks.inputs["Brick Width"].default_value = 0.22
    bricks.inputs["Row Height"].default_value = 0.075
    bricks.inputs["Mortar Size"].default_value = 0.008
    mapping = tree.nodes.new("ShaderNodeTexCoord")
    swap = tree.nodes.new("ShaderNodeSeparateXYZ")
    join = tree.nodes.new("ShaderNodeCombineXYZ")
    tree.links.new(mapping.outputs["Object"], swap.inputs[0])
    tree.links.new(swap.outputs["X"], join.inputs["X"])
    tree.links.new(swap.outputs["Z"], join.inputs["Y"])
    tree.links.new(join.outputs[0], bricks.inputs["Vector"])
    tree.links.new(bricks.outputs["Color"], shader.inputs["Base Color"])
    shader.inputs["Roughness"].default_value = 0.9
    tree.links.new(shader.outputs[0], output.inputs["Surface"])
    ground, tree, output = nodes_of("Ground")
    shader = tree.nodes.new("ShaderNodeBsdfPrincipled")
    shader.inputs["Base Color"].default_value = (0.2, 0.2, 0.2, 1)
    tree.links.new(shader.outputs[0], output.inputs["Surface"])

    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy, sun.data.angle = 3.5, math.radians(2)
    sun.rotation_euler = (math.radians(55), 0, math.radians(35))
    scene.collection.objects.link(sun)
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera

    def stage(names, level, tag, views):
        """The pieces side by side on a wall with a ledge at its top; one render per view:
        (suffix, eye as shares of the wall's width and height and a distance, lens)."""
        made, cursor, top = [], 0.0, 0.0
        for name in names:
            top = max(top, table[name]["max"][1] - table[name]["min"][1])
        top = max(top + 1.0, 4.0)
        for name in names:
            info = table[name]
            positions, normals, uvs, tints, triangles = read_native(meshes / f"{name}_LOD{level}.mesh")
            obj = make_mesh(f"{name}_{level}", positions, triangles, uvs, tints, normals)
            obj.data.materials.append(far if level == 2 else near)
            hangs = info["kind"] != "sheet"
            obj.location = (cursor - info["min"][0], 0, top if hangs else 0)
            cursor += info["max"][0] - info["min"][0] + 0.8
            made.append(obj)
        width = cursor - 0.8
        def box(name, low, high, material):
            corners = [(x, y, z) for z in (low[2], high[2]) for y in (low[1], high[1]) for x in (low[0], high[0])]
            obj = make_mesh(name, corners, [(0, 1, 5), (0, 5, 4), (1, 3, 7), (1, 7, 5), (3, 2, 6), (3, 6, 7),
                                            (2, 0, 4), (2, 4, 6), (4, 5, 7), (4, 7, 6), (0, 3, 1), (0, 2, 3)])
            obj.data.materials.append(material)
            made.append(obj)

        box("Wall", (-2, 0, 0), (width + 2, 1, top), brick)
        box("Storey", (-2, 0, top), (width + 2, 1, top + 1.5), brick)
        box("Ground", (-40, -60, -0.2), (width + 40, 2, 0), ground)
        for suffix, (ex, ez, distance), (tx, tz), lens in views:
            camera.data.lens = lens
            camera.data.clip_end = 2000
            eye = Vector((width * ex, -distance, top * ez))
            target = Vector((width * tx, 0, top * tz))
            camera.location = eye
            camera.rotation_euler = (target - eye).to_track_quat("-Z", "Y").to_euler()
            render(scene, work / f"preview_{tag}_{suffix}.png", (1600, 900), 48, False,
                   sky=((0.55, 0.62, 0.72), False), denoise=True)
        for obj in made:
            bpy.data.objects.remove(obj)

    sheets = [n for n in table if table[n]["kind"] == "sheet"]
    small, large = [n for n in sheets if table[n]["nominal"][0] <= 6], [n for n in sheets if table[n]["nominal"][0] > 6]
    hangs = [n for n in table if table[n]["kind"] == "hang"]
    rest = [n for n in table if table[n]["kind"] in ("curtain", "clump")]
    stage(small, 0, "sheets_small", [("front", (0.5, 0.5, 19), (0.5, 0.5), 28), ("along", (-0.12, 0.2, 5), (0.45, 0.4), 28),
                                     ("close", (0.12, 0.25, 2.2), (0.14, 0.3), 28)])
    stage(large, 0, "sheets_large", [("front", (0.5, 0.5, 26), (0.5, 0.5), 28), ("along", (-0.1, 0.12, 6), (0.5, 0.4), 24)])
    stage(hangs, 0, "hangs", [("front", (0.5, 0.5, 22), (0.5, 0.55), 28), ("up", (0.3, 0.15, 7), (0.4, 0.75), 24)])
    stage(rest, 0, "curtains", [("front", (0.5, 0.55, 20), (0.5, 0.6), 28), ("up", (0.2, 0.2, 5), (0.35, 0.8), 24)])
    for level in (1, 2):
        stage(small + rest, level, f"level{level}", [("front", (0.5, 0.5, 40), (0.5, 0.5), 35)])
    stage(large + hangs, 2, "level2_large", [("far", (0.5, 0.3, 150), (0.5, 0.5), 50)])


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:]
    if arguments[0] == "build":
        build(*arguments[1:4])
    else:
        preview(*arguments[1:3])
