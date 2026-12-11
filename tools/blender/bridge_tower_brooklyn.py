"""The Brooklyn Bridge's granite suspension tower, modelled in Blender (.claude/rules/modelling-assets.md;
.md/bridges_plan.md "Brooklyn Bridge dimensions").

Dimensions from the HAER NY-18 measured sheet (1985): 276 ft 6 in (84.3 m) over the waterline;
140 ft (42.7 m) across the bridge by 59 ft (18 m) along it at the waterline, battered (inclined
courses) towards the top; two pointed roadway arches 33 ft 9 in (10.3 m) wide, 117 ft (35.7 m) from
the roadway to the vault, the pointed heads 36 ft high on a 46 ft radius; the roadway through them
159 ft (48.5 m) under the top. The look from the HAER photographs in
.local/reference-images/bridges/brooklyn/ (sources.md there): three piers, each with a buttress
running up the arch faces to the cornice; corner pilasters on the narrow faces; string courses
at the roadway and at the arches' springing; a deep stepped reveal round each arch; a cornice
stepping up into a cap over each pier, with a sunk panel in each cap. Below the roadway the
tower is solid down to the river; a plinth course of blue limestone at the waterline.

Frame (Blender, z up): x across the bridge, y along it (the roadways run along y through the
arches), z up from mean high water; the tower centred on x = y = 0. Exported OBJ (forward -Z,
up Y) reaches the engine as x across, y up, z = -Blender y (the tower is symmetric).

Run: blender --background --python tools/blender/bridge_tower_brooklyn.py -- [--preview]
Writes .local/apocalypse/blender/brooklyn_tower.blend and brooklyn_tower.obj, and with --preview
renders brooklyn_tower_{front,three_quarter,side}.png there from the references' angles.
"""

import math
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / ".local" / "apocalypse" / "blender"
FT = 0.3048

TOP = 276.5 * FT               # 84.3 m over mean high water
ROAD = TOP - 159.0 * FT        # the roadway through the arches (35.8 m)
VAULT = ROAD + 117.0 * FT      # arch crown (71.5 m)
ARCH_HALF = 33.75 * FT / 2     # 5.14 m
ARCH_RADIUS = 46.0 * FT        # pointed head on 14 m arcs
CENTRE_PIER = 17.5 * FT        # between the arches (85 ft floor less the two arches)
ARCH_X = CENTRE_PIER / 2 + ARCH_HALF
BASE = -6.0                    # below the water (the river hides it)
HALF_X0, HALF_Y0 = 140.0 * FT / 2, 59.0 * FT / 2   # at the waterline
HALF_X1, HALF_Y1 = HALF_X0 - 1.0, HALF_Y0 - 0.9   # at the top (battered about 1 in 85)
BUTTRESS = 1.6                 # buttresses stand proud of the arch faces
PILASTER = 0.8                 # corner pilasters on the narrow faces
CAP_RISE = 2.4                 # pier caps over the cornice between them


def half_x(z):
    t = max(0.0, min(1.0, z / TOP))
    return HALF_X0 + (HALF_X1 - HALF_X0) * t


def half_y(z):
    t = max(0.0, min(1.0, z / TOP))
    return HALF_Y0 + (HALF_Y1 - HALF_Y0) * t


def solid(name, bottom, z0, top, z1):
    """A closed prism between two outlines (counter-clockwise from above) at z0 and z1."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    lo = [bm.verts.new((x, y, z0)) for x, y in bottom]
    hi = [bm.verts.new((x, y, z1)) for x, y in top]
    n = len(lo)
    bm.faces.new(list(reversed(lo)))
    bm.faces.new(hi)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((lo[i], lo[j], hi[j], hi[i]))
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def rect(x0, x1, y0, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]


def block(name, x0, x1, y0, y1, z0, z1, top=None):
    """A box; `top` (x0, x1, y0, y1) battered to another rectangle at z1."""
    return solid(name, rect(x0, x1, y0, y1), z0, rect(*(top or (x0, x1, y0, y1))), z1)


def pointed(half, spring, radius, steps=14):
    """A pointed arch's outline in (x, z) about x = 0: up the left jamb from far below the
    springing, over the two arcs, down the right jamb (counter-clockwise seen from -y)."""
    centre_offset = radius - half              # each arc's centre past the far jamb
    apex = math.sqrt(radius * radius - centre_offset * centre_offset)
    left = []
    for i in range(steps + 1):
        # The left arc: centred at (+centre_offset, spring), from the jamb (-half) to the apex.
        a0 = math.pi
        a1 = math.atan2(apex, -centre_offset)
        a = a0 + (a1 - a0) * i / steps
        left.append((centre_offset + radius * math.cos(a), spring + radius * math.sin(a)))
    right = [(-x, z) for x, z in reversed(left[:-1])]
    return left + right, spring + apex


def arch_cutter(name, cx, half, floor, spring, radius, y0, y1):
    """A prism along y from y0 to y1 whose section is the pointed arch over [floor, crown]."""
    outline, _ = pointed(half, spring, radius)
    section = [(cx - half, floor)] + [(cx + x, z) for x, z in outline] + [(cx + half, floor)]
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()
    a = [bm.verts.new((x, y0, z)) for x, z in section]
    b = [bm.verts.new((x, y1, z)) for x, z in section]
    bm.faces.new(a)
    bm.faces.new(list(reversed(b)))
    n = len(section)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((a[j], a[i], b[i], b[j]))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def cut(target, cutters):
    for cutter in cutters:
        modifier = target.modifiers.new("cut", "BOOLEAN")
        modifier.operation = "DIFFERENCE"
        modifier.solver = "EXACT"
        modifier.object = cutter
        bpy.context.view_layer.objects.active = target
        bpy.ops.object.modifier_apply(modifier=modifier.name)


def build():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    parts = []

    # The body: battered from the waterline to the top.
    body = block("body", -HALF_X0, HALF_X0, -HALF_Y0, HALF_Y0, BASE, TOP - 2.6,
                 (-half_x(TOP - 2.6), half_x(TOP - 2.6), -half_y(TOP - 2.6), half_y(TOP - 2.6)))
    # Bands round the body: under the roadway and at the arches' springing.
    spring = VAULT - math.sqrt(ARCH_RADIUS ** 2 - (ARCH_RADIUS - ARCH_HALF) ** 2)
    bands = []
    for z0, z1, proud in ((ROAD - 1.6, ROAD - 0.4, 0.35), (spring - 0.5, spring + 0.6, 0.3)):
        hx, hy = half_x(z1) + proud, half_y(z1) + proud
        bands.append(block(f"band {z0:.0f}", -hx, hx, -hy, hy, z0, z1))
    # Arches through the tower, and their stepped reveals in both faces.
    cutters = []
    for side, cx in (("west", -ARCH_X), ("east", ARCH_X)):
        cutters.append(arch_cutter(f"arch {side}", cx, ARCH_HALF, ROAD, spring, ARCH_RADIUS, -20, 20))
        for face in (-1, 1):
            outer = HALF_Y0 + BUTTRESS + 1.0
            inner = half_y(ROAD) - 1.1
            y0, y1 = sorted((face * outer, face * inner))
            cutters.append(arch_cutter(f"reveal {side} {face}", cx, ARCH_HALF + 0.9, ROAD, spring,
                                       ARCH_RADIUS + 0.9, y0, y1))
    cut(body, cutters)
    for band in bands:
        cut(band, cutters)
    parts += [body] + bands

    # Buttresses up the arch faces (one per pier), and the corner pilasters on the narrow faces.
    outer0 = ARCH_X + ARCH_HALF + 0.9          # the outer piers start past the arches' reveals
    for face in (-1, 1):
        for x0, x1 in ((-HALF_X0 + 0.4, -outer0), (-CENTRE_PIER / 2 + 0.25, CENTRE_PIER / 2 - 0.25),
                       (outer0, HALF_X0 - 0.4)):
            z1 = TOP - 2.6
            y_in0, y_in1 = face * (HALF_Y0 - 0.5), face * (half_y(z1) - 0.5)
            y_out0, y_out1 = face * (HALF_Y0 + BUTTRESS), face * (half_y(z1) + BUTTRESS)
            shrink = HALF_X0 - half_x(z1)
            top_x0 = x0 + (shrink if x0 < 0 and abs(x0) > 10 else 0.0)
            top_x1 = x1 - (shrink if x1 > 0 and abs(x1) > 10 else 0.0)
            bottom = rect(x0, x1, *sorted((y_in0, y_out0)))
            top = rect(top_x0, top_x1, *sorted((y_in1, y_out1)))
            parts.append(solid("buttress", bottom, BASE, top, z1))
            # String courses carried round the buttress.
            for z0, zb, proud in ((ROAD - 1.6, ROAD - 0.4, 0.3), (spring - 0.5, spring + 0.6, 0.25)):
                t = zb / TOP
                bx0 = x0 + (top_x0 - x0) * t - proud
                bx1 = x1 + (top_x1 - x1) * t + proud
                by = face * (HALF_Y0 + BUTTRESS + (half_y(z1) - HALF_Y0) * t + proud)
                parts.append(block("buttress band", bx0, bx1, *sorted((face * (HALF_Y0 - 0.5), by)), z0, zb))
    for side in (-1, 1):
        for face in (-1, 1):
            y0, y1 = sorted((face * (HALF_Y0 - 3.6), face * (HALF_Y0 + 0.4)))
            z1 = TOP - 2.6
            xi0, xo0 = side * (HALF_X0 - 0.5), side * (HALF_X0 + PILASTER)
            xi1, xo1 = side * (half_x(z1) - 0.5), side * (half_x(z1) + PILASTER)
            parts.append(solid("pilaster", rect(*sorted((xi0, xo0)), y0, y1), BASE,
                               rect(*sorted((xi1, xo1)), y0 + face * -0.0, y1), z1))

    # Plinth course at the waterline (blue limestone below it).
    parts.append(block("plinth", -HALF_X0 - PILASTER - 0.6, HALF_X0 + PILASTER + 0.6,
                       -HALF_Y0 - BUTTRESS - 0.6, HALF_Y0 + BUTTRESS + 0.6, BASE, 1.8))

    # Cornice: bed mould, corona and the coping between the caps; a cap over each pier.
    hx, hy = half_x(TOP - 2.6) + PILASTER, half_y(TOP - 2.6) + BUTTRESS
    parts.append(block("bed mould", -hx - 0.35, hx + 0.35, -hy - 0.35, hy + 0.35, TOP - 3.4, TOP - 2.6))
    parts.append(block("corona", -hx - 1.0, hx + 1.0, -hy - 1.0, hy + 1.0, TOP - 2.6, TOP - 1.7))
    parts.append(block("coping", -hx - 0.6, hx + 0.6, -hy - 0.6, hy + 0.6, TOP - 1.7, TOP - CAP_RISE))
    caps = []
    for x0, x1 in ((-hx - 0.6, -outer0 + 0.6), (-CENTRE_PIER / 2 - 0.3, CENTRE_PIER / 2 + 0.3),
                   (outer0 - 0.6, hx + 0.6)):
        cap = block("cap", x0, x1, -hy - 0.6, hy + 0.6, TOP - CAP_RISE - 0.1, TOP)
        panels = []
        for face in (-1, 1):
            w = min(2.2, (x1 - x0) * 0.3)
            for px in ((x0 + x1) / 2 - w / 2,) if x1 - x0 < 8 else ((x0 + x1) / 2 - 2.6 - w / 2, (x0 + x1) / 2 + 2.6 - w / 2):
                y0, y1 = sorted((face * (hy + 0.9), face * (hy + 0.3)))
                panels.append(block("panel", px, px + w, y0, y1, TOP - 1.25, TOP - 0.35))
        cut(cap, panels)
        for panel in panels:
            bpy.data.objects.remove(panel)
        caps.append(cap)
    parts += caps
    for cutter in cutters:
        bpy.data.objects.remove(cutter)

    # One object, flat shaded, triangulated.
    bpy.ops.object.select_all(action="DESELECT")
    for obj in parts:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    tower = bpy.context.view_layer.objects.active
    tower.name = "brooklyn_tower"
    bm = bmesh.new()
    bm.from_mesh(tower.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.001)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    bm.to_mesh(tower.data)
    bm.free()
    for polygon in tower.data.polygons:
        polygon.use_smooth = False
    # UVs (the engine material maps the granite triplanar; PropCook wants a UV set).
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.cube_project(cube_size=5.0)
    bpy.ops.object.mode_set(mode="OBJECT")
    material = bpy.data.materials.new("granite")
    material.diffuse_color = (0.58, 0.54, 0.46, 1.0)
    tower.data.materials.append(material)
    return tower


def preview(tower):
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "MATERIAL"
    scene.display.shading.show_cavity = True
    scene.render.resolution_x, scene.render.resolution_y = 1200, 1400
    water = bpy.data.meshes.new("water")
    bm = bmesh.new()
    bmesh.ops.create_grid(bm, x_segments=1, y_segments=1, size=200)
    bm.to_mesh(water)
    bm.free()
    water_obj = bpy.data.objects.new("water", water)
    water_material = bpy.data.materials.new("water")
    water_material.diffuse_color = (0.08, 0.1, 0.12, 1)
    water.materials.append(water_material)
    scene.collection.objects.link(water_obj)
    camera = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
    camera.data.lens = 40
    scene.collection.objects.link(camera)
    scene.camera = camera
    views = {"front": (0, -170, 40), "three_quarter": (110, -130, 70), "side": (170, 0, 40)}
    for name, eye in views.items():
        camera.location = Vector(eye)
        direction = Vector((0, 0, 42)) - camera.location
        camera.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
        scene.render.filepath = str(OUT / f"brooklyn_tower_{name}.png")
        bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(water_obj)
    bpy.data.objects.remove(camera)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    tower = build()
    tris = len(tower.data.polygons)
    low = Vector((min(v.co.x for v in tower.data.vertices), min(v.co.y for v in tower.data.vertices),
                  min(v.co.z for v in tower.data.vertices)))
    high = Vector((max(v.co.x for v in tower.data.vertices), max(v.co.y for v in tower.data.vertices),
                   max(v.co.z for v in tower.data.vertices)))
    print(f"TOWER {tris} triangles, {high.x - low.x:.2f} x {high.y - low.y:.2f} x {high.z - low.z:.2f} m, "
          f"roadway {ROAD:.2f}, vault {VAULT:.2f}, top {TOP:.2f}")
    if "--preview" in sys.argv:
        preview(tower)
    bpy.ops.object.select_all(action="DESELECT")
    tower.select_set(True)
    bpy.ops.wm.obj_export(filepath=str(OUT / "brooklyn_tower.obj"), export_selected_objects=True,
                          export_materials=False, export_normals=True, export_uv=True,
                          forward_axis="NEGATIVE_Z", up_axis="Y")
    bpy.ops.wm.save_as_mainfile(filepath=str(OUT / "brooklyn_tower.blend"))


main()
