"""Writes a Blender character with its rig controls for the engine: the model and, beside it, a .controlrig file.

FBX and glTF hold bones, skin, shape keys and baked motion, but no control shapes, constraints, drivers or
custom properties. The .controlrig file holds those, so the engine can move the character by the same controls,
and the keys that actions have on the controls, beside the baked clips in the model.
Import the model as usual; the engine finds the .controlrig file by its name.

From a terminal:
    blender -b character.blend --python tools/blender/export_control_rig.py -- --out Character.glb
In Blender: open this file in the Text Editor and run it; it writes beside the .blend file.

Options (after "--"):
    --out FILE          the model to write (.glb, .gltf or .fbx); the rig goes beside it under the same name
    --armature NAME     which armature; without it the one with the most control shapes
    --rig-only          only the .controlrig file, for a model that is already exported with all its bones
    --no-animation      neither clips nor baked motion
"""
import argparse
import json
import math
import os
import re
import sys

import bpy
from mathutils import Euler, Matrix, Quaternion, Vector

VERSION = 1

# What a constraint of each type is written with, beside its name, influence, spaces and target.
CONSTRAINT_FIELDS = {
    'COPY_LOCATION': ('head_tail', 'use_bbone_shape', 'use_x', 'use_y', 'use_z', 'invert_x', 'invert_y', 'invert_z', 'use_offset'),
    'COPY_ROTATION': ('use_x', 'use_y', 'use_z', 'invert_x', 'invert_y', 'invert_z', 'euler_order', 'mix_mode'),
    'COPY_SCALE': ('use_x', 'use_y', 'use_z', 'power', 'use_make_uniform', 'use_offset', 'use_add'),
    'COPY_TRANSFORMS': ('head_tail', 'use_bbone_shape', 'mix_mode', 'remove_target_shear'),
    'LIMIT_LOCATION': ('use_min_x', 'use_min_y', 'use_min_z', 'use_max_x', 'use_max_y', 'use_max_z',
                       'min_x', 'min_y', 'min_z', 'max_x', 'max_y', 'max_z', 'use_transform_limit'),
    'LIMIT_ROTATION': ('use_limit_x', 'use_limit_y', 'use_limit_z', 'min_x', 'min_y', 'min_z', 'max_x', 'max_y', 'max_z',
                       'euler_order', 'use_transform_limit', 'use_legacy_behavior'),
    'LIMIT_SCALE': ('use_min_x', 'use_min_y', 'use_min_z', 'use_max_x', 'use_max_y', 'use_max_z',
                    'min_x', 'min_y', 'min_z', 'max_x', 'max_y', 'max_z', 'use_transform_limit'),
    'LIMIT_DISTANCE': ('head_tail', 'use_bbone_shape', 'distance', 'limit_mode', 'use_transform_limit'),
    'FLOOR': ('floor_location', 'offset', 'use_rotation'),
    'SHRINKWRAP': ('shrinkwrap_type', 'wrap_mode', 'distance', 'project_axis_space', 'project_limit', 'use_project_opposite', 'cull_face',
                   'use_invert_cull', 'use_track_normal', 'track_axis'),
    'DAMPED_TRACK': ('head_tail', 'use_bbone_shape', 'track_axis'),
    'LOCKED_TRACK': ('head_tail', 'use_bbone_shape', 'track_axis', 'lock_axis'),
    'TRACK_TO': ('head_tail', 'use_bbone_shape', 'track_axis', 'up_axis', 'use_target_z'),
    'STRETCH_TO': ('head_tail', 'use_bbone_shape', 'rest_length', 'bulge', 'use_bulge_min', 'use_bulge_max', 'bulge_min', 'bulge_max',
                   'bulge_smooth', 'volume', 'keep_axis'),
    'IK': ('chain_count', 'use_tail', 'use_stretch', 'use_location', 'use_rotation', 'weight', 'orient_weight', 'pole_angle', 'iterations'),
    'ARMATURE': ('use_deform_preserve_volume', 'use_current_location'),
    'CHILD_OF': ('use_location_x', 'use_location_y', 'use_location_z', 'use_rotation_x', 'use_rotation_y', 'use_rotation_z',
                 'use_scale_x', 'use_scale_y', 'use_scale_z'),
    'MAINTAIN_VOLUME': ('mode', 'free_axis', 'volume'),
    'TRANSFORM': ('map_from', 'map_to', 'map_to_x_from', 'map_to_y_from', 'map_to_z_from', 'use_motion_extrapolate',
                  'from_rotation_mode', 'to_euler_order', 'mix_mode', 'mix_mode_rot', 'mix_mode_scale',
                  *(f'{side}_{bound}_{axis}{what}' for side in ('from', 'to') for bound in ('min', 'max')
                    for axis in 'xyz' for what in ('', '_rot', '_scale'))),
    'ACTION': ('mix_mode', 'transform_channel', 'frame_start', 'frame_end', 'min', 'max', 'use_eval_time', 'eval_time'),
}
# What shapes a bendy bone, in the order the file has it.
BEND_VALUES = ('curveinx', 'curveinz', 'curveoutx', 'curveoutz', 'rollin', 'rollout', 'easein', 'easeout', 'scalein', 'scaleout')
TARGETLESS = {'LIMIT_LOCATION', 'LIMIT_ROTATION', 'LIMIT_SCALE', 'MAINTAIN_VOLUME'}


def plain(value):
    """A Blender value as JSON: seven digits are what its floats hold."""
    if isinstance(value, bool) or isinstance(value, (int, str)):
        return value
    if isinstance(value, float):
        return float(f'{value:.7g}') if math.isfinite(value) else 0.0
    return [plain(item) for item in value]


class Exporter:
    def __init__(self, armature):
        self.rig = armature
        self.data = armature.data
        self.names = [bone.name for bone in self.data.bones]
        self.index = {name: i for i, name in enumerate(self.names)}
        self.notes = {}
        self.shapes = {}
        self.properties = []
        self.actions = {}  # those that Action constraints play: name -> bone -> its keys
        self.played = set()  # the names of these actions in Blender
        self.surfaces = []  # the meshes that Shrinkwrap constraints put bones on

    def note(self, what, where):
        self.notes.setdefault(what, []).append(where)

    # ---- Bones ------------------------------------------------------------------
    def bone(self, bone):
        pose = self.rig.pose.bones[bone.name]
        rest = bone.matrix_local
        out = {'name': bone.name, 'parent': self.index[bone.parent.name] if bone.parent else -1, 'length': plain(bone.length),
               # The bone's X, Y and Z axis and its head, in the armature.
               'rest': [plain(rest[row][column]) for column in range(4) for row in range(3)]}
        for key, value, usual in (
                ('deform', bone.use_deform, False), ('connected', bone.use_connect, False),
                ('inheritRotation', bone.use_inherit_rotation, True), ('inheritScale', bone.inherit_scale, 'FULL'),
                ('localLocation', bone.use_local_location, True), ('relativeParent', bone.use_relative_parent, False),
                ('rotationMode', pose.rotation_mode, 'QUATERNION'), ('ikStretch', plain(pose.ik_stretch), 0.0)):
            if value != usual:
                out[key] = value
        locks = [pose.lock_ik_x, pose.lock_ik_y, pose.lock_ik_z]
        limited = [pose.use_ik_limit_x, pose.use_ik_limit_y, pose.use_ik_limit_z]
        if any(locks):
            out['ikLock'] = locks
        if any(limited):
            out['ikLimited'] = limited
            out['ikMinimum'] = plain([pose.ik_min_x, pose.ik_min_y, pose.ik_min_z])
            out['ikMaximum'] = plain([pose.ik_max_x, pose.ik_max_y, pose.ik_max_z])
        stiffness = plain([pose.ik_stiffness_x, pose.ik_stiffness_y, pose.ik_stiffness_z])
        if any(stiffness):
            out['ikStiffness'] = stiffness
        constraints = [written for written in (self.constraint(pose, c) for c in pose.constraints) if written]
        if constraints:
            out['constraints'] = constraints
        if bone.bbone_segments > 1:
            out['bend'] = self.bend(bone, pose)
        if pose.custom_shape:
            control = self.control(bone, pose)
            if control:
                out['control'] = control
        return out

    def bend(self, bone, pose):
        """A bendy bone: its curve at rest, what the pose adds, and the bones that give it its directions."""
        def values(owner):
            out = []
            for name in BEND_VALUES:
                value = getattr(owner, 'bbone_' + name)
                out.extend(value if hasattr(value, '__len__') else (value,))
            return plain(out)
        out = {'segments': bone.bbone_segments, 'rest': values(bone), 'moved': values(pose)}
        following = [child for child in bone.children if child.use_connect]
        for end, beside in (('start', bone.parent if bone.use_connect else None), ('end', following[-1] if following else None)):
            kind = getattr(bone, 'bbone_handle_type_' + end)
            handle = beside if kind == 'AUTO' else getattr(pose, 'bbone_custom_handle_' + end)
            if handle:
                out[end] = {'kind': kind, 'bone': self.index[handle.name]}
                if any(getattr(bone, 'bbone_handle_use_scale_' + end)):
                    out[end]['scale'] = list(getattr(bone, 'bbone_handle_use_scale_' + end))
                if getattr(bone, 'bbone_handle_use_ease_' + end):
                    out[end]['ease'] = True
        if bone.use_endroll_as_inroll:
            out['endRollAsStart'] = True
        if bone.use_scale_easing:
            out['easeWithScale'] = True
        return out

    # ---- Constraints --------------------------------------------------------------
    def target(self, target, subtarget, where):
        """The target bone's index, -1 for the armature itself, or None for what cannot be written."""
        if target is None:
            return None
        if target != self.rig:
            self.note('targets outside the armature', f'{where} -> {target.name}')
            return None
        if not subtarget:
            return -1
        if subtarget not in self.index:
            self.note('targets that are missing', f'{where} -> {subtarget}')
            return None
        return self.index[subtarget]

    def constraint(self, pose, constraint):
        kind, where = constraint.type, f'{pose.name}: {constraint.name}'
        if kind not in CONSTRAINT_FIELDS:
            self.note(f'constraints of type {kind}', where)
            return None
        out = {'name': constraint.name, 'type': kind, 'influence': plain(constraint.influence)}
        if constraint.mute or not constraint.enabled:
            out['mute'] = True
        for key, space, other, other_bone in (
                ('ownerSpace', constraint.owner_space, constraint.space_object, constraint.space_subtarget),
                ('targetSpace', constraint.target_space, constraint.space_object, constraint.space_subtarget)):
            if space != 'WORLD':
                out[key] = space
            if space == 'CUSTOM':
                found = self.target(other, other_bone, where)
                if found is None:
                    return None
                out['space'] = found
        if kind == 'ARMATURE':
            out['targets'] = []
            for target in constraint.targets:
                found = self.target(target.target, target.subtarget, where)
                # Kept in its place: drivers name targets by number.
                out['targets'].append({'bone': found if found is not None else -1, 'weight': plain(target.weight) if found is not None else 0.0})
        elif kind == 'SHRINKWRAP':
            mesh = constraint.target
            if mesh is None:
                return None
            if mesh.type != 'MESH':
                self.note('Shrinkwrap constraints on something else than a mesh', f'{where} -> {mesh.name}')
                return None
            out['surface'] = next((i for i, surface in enumerate(self.surfaces) if surface.item == mesh), len(self.surfaces))
            if out['surface'] == len(self.surfaces):
                self.surfaces.append(Surface(self, mesh))
            self.surfaces[out['surface']].normals |= constraint.use_track_normal or constraint.wrap_mode == 'ABOVE_SURFACE'
            axis = Vector([(-1.0 if 'NEG' in constraint.project_axis else 1.0) * (constraint.project_axis[-1] == name) for name in 'XYZ'])
            out['rayAxis'] = plain(self.rig.matrix_world.to_3x3().inverted() @ axis if constraint.project_axis_space == 'WORLD' else axis)
        elif kind not in TARGETLESS:
            found = self.target(constraint.target, constraint.subtarget, where)
            if found is None and kind == 'ACTION' and constraint.use_eval_time:
                found = -1  # a slider plays it
            if found is None and kind != 'IK':
                return None
            if found is None:
                self.note('inverse kinematics without a target (moved by hand in Blender only)', where)
                return None
            out['target'] = found
        if kind == 'IK':
            if constraint.pole_target:
                found = self.target(constraint.pole_target, constraint.pole_subtarget, where)
                if found is None:
                    return None
                out['pole'] = found
            if self.data.pose_position == 'POSE' and getattr(self.rig.pose, 'ik_solver', 'LEGACY') != 'LEGACY':
                self.note('the iTaSC solver (the standard one is used)', where)
        if kind == 'ACTION':
            if constraint.action is None:
                return None
            if constraint.use_bone_object_action:
                self.note('Action constraints that use the motion of the object', where)
                return None
            out['action'] = self.part_name(constraint)
            self.play(constraint, pose)
        if kind == 'STRETCH_TO' and not constraint.rest_length:
            # Blender takes the length that it finds first.
            found = self.rig.evaluated_get(bpy.context.evaluated_depsgraph_get()).pose.bones[pose.name].constraints.get(constraint.name)
            out['restLength'] = plain(found.rest_length if found else 0.0)
        if kind == 'CHILD_OF':
            out['inverse'] = [plain(constraint.inverse_matrix[row][column]) for column in range(4) for row in range(3)]
        for field in CONSTRAINT_FIELDS[kind]:
            if hasattr(constraint, field):
                words = field.split('_')
                out.setdefault(words[0] + ''.join(word.capitalize() for word in words[1:]), plain(getattr(constraint, field)))
        return out

    @staticmethod
    def part_name(constraint):
        """One action may hold many motions, each in a slot of its own."""
        action, slot = constraint.action, getattr(constraint, 'action_slot', None)
        return f'{action.name}: {slot.name_display}' if slot is not None and len(action.slots) > 1 else action.name

    def play(self, constraint, pose):
        """How the action of an Action constraint moves the bone: keys that are straight between each other."""
        action, bones = constraint.action, self.actions.setdefault(self.part_name(constraint), {})
        self.played.add(action.name)
        first, last = sorted((constraint.frame_start, constraint.frame_end))
        path = f'pose.bones["{bpy.utils.escape_identifier(pose.name)}"].'
        curves = {(curve.data_path[len(path):], curve.array_index): curve
                  for curve in self.curves(action, getattr(constraint, 'action_slot', None))[1] if curve.data_path.startswith(path)}
        rotation = {'QUATERNION': 'rotation_quaternion', 'AXIS_ANGLE': 'rotation_axis_angle'}.get(pose.rotation_mode, 'rotation_euler')
        usual = {'location': (0, 0, 0), 'scale': (1, 1, 1), 'rotation_euler': (0, 0, 0), 'rotation_quaternion': (1, 0, 0, 0), 'rotation_axis_angle': (0, 0, 1, 0)}

        def at(frame):
            def values(name):
                return [curves[(name, i)].evaluate(frame) if (name, i) in curves else value for i, value in enumerate(usual[name])]
            turn = values(rotation)
            if rotation == 'rotation_quaternion':
                turn = Quaternion(turn).normalized()
            elif rotation == 'rotation_axis_angle':
                turn = Quaternion(Vector(turn[1:]).normalized(), turn[0])
            else:
                turn = Euler(turn, pose.rotation_mode).to_quaternion()
            return [frame, *values('location'), *turn, *values('scale')]
        frames = [at(first + i / 8) for i in range((last - first) * 8 + 1)] if curves else [at(first)]
        for before, after in zip(frames, frames[1:]):
            if sum(a * b for a, b in zip(before[4:8], after[4:8])) < 0:
                after[4:8] = [-value for value in after[4:8]]
        kept, start = [frames[0]], 0
        while start < len(frames) - 1:
            end = start + 1
            while end + 1 < len(frames) and all(abs(a + (c - a) * (middle - start) / (end + 1 - start) - b) < 1e-5
                                                for middle in range(start + 1, end + 1)
                                                for a, b, c in zip(frames[start], frames[middle], frames[end + 1])):
                end += 1
            kept.append(frames[end])
            start = end
        # Two constraints may use other parts of one action.
        whole = {key[0]: key for key in bones.get(pose.name, {}).get('keys', ())}
        whole.update({key[0]: plain(key) for key in kept})
        bones[pose.name] = {'bone': self.index[pose.name], 'keys': [whole[frame] for frame in sorted(whole)]}

    # ---- What a control looks like ---------------------------------------------------
    def shape(self, shape):
        """Its edges as lines, once for all bones that use it."""
        if shape.name in self.shapes:
            return True
        if shape.type not in {'MESH', 'CURVE', 'FONT', 'SURFACE'}:
            self.note(f'control shapes of type {shape.type}', shape.name)
            return False
        mesh = shape.data if shape.type == 'MESH' else shape.to_mesh()
        beside = {}
        for edge in mesh.edges:
            a, b = edge.vertices
            beside.setdefault(a, set()).add(b)
            beside.setdefault(b, set()).add(a)
        lines = []
        # Lines start at ends and forks, then what is left are rings.
        for start in sorted(beside, key=lambda vertex: (len(beside[vertex]) == 2, vertex)):
            while beside[start]:
                line = [start]
                while beside[line[-1]]:
                    following = min(beside[line[-1]])
                    beside[line[-1]].discard(following)
                    beside[following].discard(line[-1])
                    line.append(following)
                    if len(beside[following]) > 1:
                        break
                lines.append([value for vertex in line for value in plain(mesh.vertices[vertex].co)])
        self.shapes[shape.name] = lines
        if shape.type != 'MESH':
            shape.to_mesh_clear()
        return bool(lines)

    def control(self, bone, pose):
        if not self.shape(pose.custom_shape):
            return None
        out = {'shape': pose.custom_shape.name}
        size = pose.custom_shape_scale_xyz * (bone.length if pose.use_custom_shape_bone_size else 1.0)
        out['size'] = plain(size)
        if pose.use_custom_shape_bone_size:
            out['unit'] = plain(bone.length)
        if any(pose.custom_shape_translation):
            out['offset'] = plain(pose.custom_shape_translation)
        if any(pose.custom_shape_rotation_euler):
            out['turn'] = plain([math.degrees(angle) for angle in pose.custom_shape_rotation_euler])
        if pose.custom_shape_transform:
            out['at'] = self.index[pose.custom_shape_transform.name]
        colors = self.colors(pose.color) or self.colors(bone.color)
        if colors:
            out['color'], out['selectedColor'], out['activeColor'] = colors
        if any(pose.lock_location):
            out['lockLocation'] = list(pose.lock_location)
        if any(pose.lock_rotation) or (pose.lock_rotations_4d and pose.lock_rotation_w):
            out['lockRotation'] = list(pose.lock_rotation)
        if any(pose.lock_scale):
            out['lockScale'] = list(pose.lock_scale)
        if bone.collections:
            out['collections'] = [collection.name for collection in bone.collections]
        if getattr(pose, 'hide', False) or bone.hide:
            out['hidden'] = True
        return out

    @staticmethod
    def colors(color):
        if color.palette == 'DEFAULT':
            return None
        found = color.custom if color.palette == 'CUSTOM' else \
            bpy.context.preferences.themes[0].bone_color_sets[int(color.palette[-2:]) - 1]
        return [plain(found.normal), plain(found.select), plain(found.active)]

    # ---- Properties and drivers -------------------------------------------------------
    def collect_properties(self):
        owners = [('', self.rig), ('', self.data)] + [(pose.name, pose) for pose in self.rig.pose.bones]
        for bone, owner in owners:
            for name in owner.keys():
                value = owner[name]
                if isinstance(value, bool):
                    kind, value = 'bool', int(value)
                elif isinstance(value, int):
                    kind = 'int'
                elif isinstance(value, float):
                    kind = 'float'
                else:
                    if bone and not name.startswith(('rigify', '_')) and not isinstance(value, str) and not hasattr(value, 'keys'):
                        self.note('properties that are not a number', f'{bone}: {name}')
                    continue
                if name.startswith('_') or name in {'cycles', 'cycles_visibility'}:
                    continue
                try:
                    ui = owner.id_properties_ui(name).as_dict()
                except TypeError:
                    ui = {}
                low, high = ui.get('soft_min', ui.get('min')), ui.get('soft_max', ui.get('max'))
                if low is None or high is None or high - low > 1e6:
                    low, high = min(0, value), max(1, value)
                written = {'bone': bone, 'name': name, 'type': kind, 'value': plain(value), 'minimum': plain(low), 'maximum': plain(high)}
                for key, limit in (('lowest', ui.get('min')), ('highest', ui.get('max'))):
                    if kind != 'bool' and limit is not None and abs(limit) < 1e9:
                        written[key] = plain(limit)
                if ui.get('description'):
                    written['description'] = ui['description']
                items = ui.get('items')
                if items:
                    written['items'] = [[item[4] if len(item) > 4 else i, item[1]] for i, item in enumerate(items)]
                self.properties.append(written)

    BONE = r'pose\.bones\["((?:[^"\\]|\\.)*)"\]'

    def source(self, variable, where):
        """A driver variable: a property, a bone's own channel, or its evaluated transform."""
        target = variable.targets[0]
        if target.id not in (self.rig, self.data):
            self.note('drivers that read something outside the armature', where)
            return None
        if variable.type == 'SINGLE_PROP':
            path = target.data_path
            if found := re.fullmatch(self.BONE + r'\.?\["((?:[^"\\]|\\.)*)"\]', path):
                return {'property': [found[1], found[2]]}
            if found := re.fullmatch(r'\["((?:[^"\\]|\\.)*)"\]', path):
                return {'property': ['', found[1]]}
            if found := re.fullmatch(self.BONE + r'\.(location|scale|rotation_euler|rotation_quaternion)(?:\.([xyzw])|\[(\d)\])', path):
                axis = int(found[4]) if found[4] else ('wxyz' if found[2] == 'rotation_quaternion' else 'xyz').index(found[3])
                return {'bone': self.index[found[1]], 'channel': found[2], 'axis': axis}
            if found := re.fullmatch(self.BONE + r'\.length', path):
                return {'bone': self.index[found[1]], 'length': True}
        elif variable.type == 'TRANSFORMS' and target.bone_target in self.index:
            return {'bone': self.index[target.bone_target], 'transform': target.transform_type, 'space': target.transform_space,
                    'mode': target.rotation_mode}
        elif variable.type in {'ROTATION_DIFF', 'LOC_DIFF'}:
            other = variable.targets[1]
            if other.id == self.rig and target.bone_target in self.index and other.bone_target in self.index:
                return {'bone': self.index[target.bone_target], 'other': self.index[other.bone_target], 'difference': variable.type,
                        'space': target.transform_space, 'otherSpace': other.transform_space}
        self.note('driver variables of a kind that is not supported', where)
        return None

    def sink(self, curve):
        """What a driver sets, or None when the engine has no use for it."""
        path = curve.data_path
        if found := re.fullmatch(self.BONE + r'\.constraints\["((?:[^"\\]|\\.)*)"\]\.(influence|mute|enabled|pole_angle|eval_time|distance|rest_length|bulge|use_bulge_min|use_bulge_max|bulge_min|bulge_max|bulge_smooth|(?:from|to)_(?:min|max)_[xyz](?:_rot|_scale)?|targets\[(\d+)\]\.weight)', path):
            out = {'bone': self.index.get(found[1]), 'constraint': found[2], 'value': 'weight' if found[4] else found[3]}
            if found[4]:
                out['index'] = int(found[4])
            return out
        if found := re.fullmatch(self.BONE + r'\.(location|scale|rotation_euler|rotation_quaternion)', path):
            return {'bone': self.index.get(found[1]), 'value': found[2], 'index': curve.array_index}
        # Of the pose, or of the bone itself: that changes its rest as well.
        if found := re.fullmatch(self.BONE + r'\.bbone_(\w+)', path) or re.fullmatch(r'bones\["((?:[^"\\]|\\.)*)"\]\.bbone_(\w+)', path):
            if found[2] not in BEND_VALUES:
                return None
            at = BEND_VALUES.index(found[2])
            return {'bone': self.index.get(found[1]), 'value': 'bend' if path.startswith('pose') else 'bendRest', 'index': at if at < 8 else 8 + 3 * (at - 8) + curve.array_index}
        if found := re.fullmatch(self.BONE + r'\["((?:[^"\\]|\\.)*)"\]', path):
            return {'property': [found[1], found[2]]}
        if found := re.fullmatch(self.BONE + r'\.custom_shape_scale_xyz', path):
            return {'bone': self.index.get(found[1]), 'value': 'shapeSize', 'index': curve.array_index}
        if found := re.fullmatch(self.BONE + r'\.ik_stretch', path):
            return {'bone': self.index.get(found[1]), 'value': 'ik_stretch'}
        if found := re.fullmatch(self.BONE + r'\.hide', path) or re.fullmatch(r'bones\["((?:[^"\\]|\\.)*)"\]\.hide', path):
            return {'bone': self.index.get(found[1]), 'value': 'hidden'}
        if found := re.fullmatch(r'collections(?:_all)?\["((?:[^"\\]|\\.)*)"\]\.is_visible', path):
            return {'collection': found[1], 'value': 'visible'}
        return None

    def drivers(self):
        out = []
        for owner in (self.rig, self.data):
            for curve in owner.animation_data.drivers if owner.animation_data else ():
                driver, where = curve.driver, curve.data_path
                if curve.mute:
                    continue
                target = self.sink(curve)
                if target is None or target.get('bone', 0) is None:
                    self.note('drivers of something else than constraints, bones and properties', where)
                    continue
                variables = [(variable.name, self.source(variable, where)) for variable in driver.variables]
                if any(found is None for _, found in variables):
                    continue
                written = {'set': target, 'type': driver.type, 'variables': [{'name': name, **found} for name, found in variables]}
                if driver.type == 'SCRIPTED':
                    written['expression'] = driver.expression
                keys = [plain(key.co) for key in curve.keyframe_points]
                polynomial = limits = None
                for modifier in curve.modifiers:
                    if modifier.mute:
                        continue
                    if modifier.type == 'GENERATOR' and modifier.mode == 'POLYNOMIAL' and not modifier.use_additive and polynomial is None:
                        polynomial = plain(modifier.coefficients)
                    elif modifier.type == 'CYCLES' and modifier.mode_before == modifier.mode_after == 'REPEAT' and not modifier.cycles_before and not modifier.cycles_after:
                        written['cycle'] = True
                    elif modifier.type == 'LIMITS' and not modifier.use_min_x and not modifier.use_max_x:
                        limits = modifier
                    else:
                        self.note('driver curve modifiers', where)
                if limits:
                    written.update({key: plain(getattr(limits, name)) for key, name, use in (('minimum', 'min_y', limits.use_min_y), ('maximum', 'max_y', limits.use_max_y)) if use})
                if polynomial:
                    written['polynomial'] = polynomial
                elif keys and (written.get('cycle') or any(abs(key[0] - key[1]) > 1e-6 for key in keys)):
                    if any(key.interpolation == 'BEZIER' for key in curve.keyframe_points):
                        first, last = keys[0][0], keys[-1][0]
                        steps = 32 * max(1, len(keys) - 1)
                        keys = [plain((at, curve.evaluate(at))) for at in (first + (last - first) * i / steps for i in range(steps + 1))]
                    written['keys'] = keys
                    if curve.extrapolation == 'LINEAR':
                        written['extend'] = True
                out.append(written)
        return out

    def bend_name(self, key):
        """What the slider of a keyed curve value is called: 'Curve In X', 'Scale Out Y'."""
        words = {'curveinx': 'Curve In X', 'curveinz': 'Curve In Z', 'curveoutx': 'Curve Out X', 'curveoutz': 'Curve Out Z', 'rollin': 'Roll In', 'rollout': 'Roll Out',
                 'easein': 'Ease In', 'easeout': 'Ease Out', 'scalein': 'Scale In', 'scaleout': 'Scale Out'}[key[1][6:]]
        name = f'{words} {"XYZ"[key[2]]}' if 'scale' in key[1] else words
        return f'{name} (bend)' if name in self.rig.pose.bones[key[0]] else name

    def bend_property(self, key, value, curve):
        """A curve value that an action keys becomes a slider of the bone that drives it, so clips and people can move it.
        False where a driver of the file sets it: that wins over keys in Blender as well."""
        bone, what, axis = key
        at = BEND_VALUES.index(what[6:])
        target = {'bone': self.index[bone], 'value': 'bend', 'index': at if at < 8 else 8 + 3 * (at - 8) + axis}
        name = self.bend_name(key)
        own = next((item for item in self.properties if item['bone'] == bone and item['name'] == name), None)
        if own is None:
            if any(driver['set'] == target for driver in self.driven):
                return False
            reach = math.pi if 'roll' in what else 2.0
            own = {'bone': bone, 'name': name, 'type': 'float', 'value': plain(value), 'minimum': 0.0 if 'scale' in what else -reach, 'maximum': plain(reach),
                   'description': 'How the bendy bone curves'}
            self.properties.append(own)
            self.driven.append({'set': target, 'type': 'SUM', 'variables': [{'name': 'value', 'property': [bone, name]}]})
        points = [point.co[1] for point in curve.keyframe_points]
        own['minimum'], own['maximum'] = plain(min(own['minimum'], *points)), plain(max(own['maximum'], *points))
        return True

    # ---- Clips: what the keys of each action do to bones and properties --------------------
    def curves(self, action, wanted=None):
        """The action's curves for this armature, with the slot that holds them."""
        if hasattr(action, 'layers') and not getattr(action, 'is_action_legacy', False):
            for slot in action.slots:
                if slot.target_id_type not in ('OBJECT', 'UNSPECIFIED') or (wanted is not None and slot != wanted):
                    continue
                found = [curve for layer in action.layers for strip in layer.strips
                         for bag in [strip.channelbag(slot)] if bag for curve in bag.fcurves]
                if any(curve.data_path.startswith('pose.bones[') for curve in found):
                    return slot, found
            return None, []
        return None, [curve for curve in action.fcurves if curve.data_path.startswith('pose.bones[')]

    def clips(self):
        scene, out = bpy.context.scene, []
        frame, holder = scene.frame_current, self.rig.animation_data
        pose_bones = self.rig.pose.bones
        # Playing an action leaves its values behind: everything goes back afterwards.
        before = {pose.name: (pose.location.copy(), pose.rotation_quaternion.copy(), pose.rotation_euler.copy(),
                              tuple(pose.rotation_axis_angle), pose.scale.copy()) for pose in pose_bones}
        properties = {(item['bone'], item['name']): item for item in self.properties if item['bone']}
        values = {key: pose_bones[key[0]][key[1]] for key in properties}
        bends = {}  # (bone, name in Blender, which number of it) -> its value now
        current = (holder.action, getattr(holder, 'action_slot', None), holder.use_nla) if holder else None
        rate = scene.render.fps / scene.render.fps_base

        def put_back():
            for key, value in values.items():
                pose_bones[key[0]][key[1]] = value
            for (name, what, axis), value in bends.items():
                if hasattr(getattr(pose_bones[name], what), '__len__'):
                    getattr(pose_bones[name], what)[axis] = value
                else:
                    setattr(pose_bones[name], what, value)

        for action in bpy.data.actions:
            if action.name in self.played:
                continue  # a part of the rig, not a motion
            slot, curves = self.curves(action)
            channels, keyed, authored = {}, set(), set()
            for curve in curves:
                match = re.match(r'pose\.bones\["((?:[^"\\]|\\.)*)"\](.*)$', curve.data_path)
                name = bpy.utils.unescape_identifier(match.group(1)) if match else ''
                if name not in self.index:
                    continue
                what = match.group(2)
                custom = re.match(r'\["((?:[^"\\]|\\.)*)"\]$', what)
                if custom:
                    key = (name, bpy.utils.unescape_identifier(custom.group(1)))
                    if key not in properties:
                        continue
                    keyed.add(key)
                elif what in ('.location', '.scale') or what.startswith('.rotation'):
                    channels.setdefault(name, set()).add('rotation' if 'rotation' in what else what[1:])
                elif what[7:] in BEND_VALUES and what.startswith('.bbone_'):
                    owner = pose_bones[name]
                    if owner.bone.bbone_segments < 2:
                        continue
                    key = (name, what[1:], curve.array_index)
                    value = getattr(owner, key[1])
                    # Keying everything keys these too: a value that stays as it is needs no keys.
                    usual = value[curve.array_index] if hasattr(value, '__len__') else value
                    if key not in bends and all(abs(point.co[1] - usual) < 1e-5 for point in curve.keyframe_points):
                        continue
                    if not self.bend_property(key, usual, curve):
                        continue
                    bends.setdefault(key, usual)
                    keyed.add(key)
                else:
                    self.note('keys of something else than bones and their properties', f'{action.name}: {curve.data_path}')
                    continue
                authored.update(key.co[0] for key in curve.keyframe_points)
            if not authored:
                continue
            # Before the first key and after the last one nothing changes.
            first, last = min(authored), max(authored)
            if holder is None:
                holder = self.rig.animation_data_create()
            holder.use_nla = False
            holder.action = None
            # What this action has no keys for, one axis of a location for example, is not what the last one left.
            for pose in pose_bones:
                pose.location, pose.scale, pose.rotation_euler = (0, 0, 0), (1, 1, 1), (0, 0, 0)
                pose.rotation_quaternion, pose.rotation_axis_angle = (1, 0, 0, 0), (0, 0, 1, 0)
            put_back()
            holder.action = action
            if slot is not None:
                holder.action_slot = slot
            frames = sorted({float(at) for at in range(math.ceil(first), math.floor(last) + 1)} | authored)
            clip = {'name': action.name, 'length': plain((last - first) / rate), 'times': plain([(at - first) / rate for at in frames]),
                    'authored': plain([(at - first) / rate for at in sorted(authored)]), 'bones': [], 'properties': []}
            bones = {name: {what: [] for what in sorted(kinds)} for name, kinds in channels.items()}
            tracks = {key: [] for key in sorted(keyed)}
            for at in frames:
                scene.frame_set(math.floor(at), subframe=at - math.floor(at))
                for name, kinds in bones.items():
                    pose = pose_bones[name]
                    location, rotation, scale = pose.matrix_basis.decompose()
                    for what, samples in kinds.items():
                        samples.extend(plain(pose.location if what == 'location' else pose.scale if what == 'scale' else
                                             (rotation.x, rotation.y, rotation.z, rotation.w)))
                for key, samples in tracks.items():
                    value = pose_bones[key[0]][key[1]] if len(key) == 2 else getattr(pose_bones[key[0]], key[1])
                    samples.append(plain(float(value[key[2]] if hasattr(value, '__len__') else value)))
            clip['bones'] = [{'bone': self.index[name], **kinds} for name, kinds in bones.items()]
            clip['properties'] = [{'bone': key[0], 'name': key[1] if len(key) == 2 else self.bend_name(key), 'values': samples} for key, samples in tracks.items()]
            self.keyed.update(bones)
            out.append(clip)
        if current:
            holder.action = current[0]
            if current[1] is not None and current[0] is not None:
                holder.action_slot = current[1]
            holder.use_nla = current[2]
        for name, (location, quaternion, euler, axis_angle, scale) in before.items():
            pose = pose_bones[name]
            pose.location, pose.rotation_quaternion, pose.rotation_euler, pose.scale = location, quaternion, euler, scale
            pose.rotation_axis_angle = axis_angle
        put_back()
        scene.frame_set(frame)
        return out

    # ---- All of it -----------------------------------------------------------------------
    def write(self, clips=True):
        self.collect_properties()
        bones = [self.bone(bone) for bone in self.data.bones]
        collections = [{'name': collection.name, 'parent': collection.parent.name if collection.parent else '',
                        'visible': bool(collection.is_visible)} for collection in self.data.collections_all]
        self.driven = drivers = self.drivers()
        surfaces = [surface.write() for surface in self.surfaces]
        self.keyed = set()
        made = self.clips() if clips else []
        for bone in bones:
            if bone['name'] in self.keyed and 'control' not in bone:
                bone['keyed'] = True
        return {'format': 'controlrig', 'version': VERSION, 'source': f'Blender {bpy.app.version_string}', 'armature': self.rig.name,
                'bones': bones, 'actions': {name: list(moved.values()) for name, moved in self.actions.items()}, 'surfaces': surfaces, 'shapes': self.shapes, 'collections': collections, 'properties': self.properties,
                'drivers': drivers, 'clips': made, 'notes': self.noted()}

    def noted(self):
        return [{'what': what, 'where': where} for what, where in self.notes.items()]


def find_armature(name):
    armatures = [item for item in bpy.context.scene.objects if item.type == 'ARMATURE']
    if name:
        armatures = [item for item in armatures if item.name == name]
    if not armatures:
        raise SystemExit(f'No armature named "{name}" in the scene.' if name else 'The scene has no armature.')
    return max(armatures, key=lambda item: (sum(1 for pose in item.pose.bones if pose.custom_shape), len(item.data.bones)))


class Surface:
    """A mesh that Shrinkwrap constraints put bones on, at rest and with what moves it: one bone, or each vertex by several.
    A subdivision after the armature adds up vertices that bones have moved, so what each bone makes of a vertex is
    subdivided by itself, and the engine gets exactly Blender's surface without subdividing."""
    MOVING = {'ARMATURE', 'HOOK', 'MESH_DEFORM', 'SURFACE_DEFORM', 'LATTICE', 'CURVE', 'SHRINKWRAP', 'CLOTH', 'SOFT_BODY', 'NODES'}

    def __init__(self, exporter, item):
        self.item, self.rig, self.note, self.index, self.normals = item, exporter.rig, exporter.note, exporter.index, False

    def carrier(self):
        """The bone that the mesh as a whole goes with."""
        item = self.item
        while item and item != self.rig:
            for constraint in item.constraints:
                if constraint.mute or constraint.influence == 0.0:
                    continue
                targets = list(constraint.targets) if constraint.type == 'ARMATURE' else [constraint] if hasattr(constraint, 'target') else []
                if not any(target.target == self.rig for target in targets):
                    continue
                if constraint.type in {'ARMATURE', 'CHILD_OF', 'COPY_TRANSFORMS'} and len(targets) == 1 and targets[0].subtarget in self.index:
                    return self.index[targets[0].subtarget]
                self.note('meshes of Shrinkwrap constraints that move in a way that is not written (they stand still)', f'{self.item.name}: {constraint.name}')
            if item.parent == self.rig and item.parent_type == 'BONE':
                return self.index[item.parent_bone]
            if item.parent == self.rig and item.parent_type.startswith('VERTEX'):
                break
            item = item.parent
        return -1

    def evaluated(self, modifiers, mesh=None):
        """The mesh with only some of its modifiers: a new one."""
        copy = self.item.copy()
        try:
            copy.animation_data_clear()
            copy.parent = None  # it could bring an armature of its own
            if mesh:
                copy.data = mesh
            for modifier in list(copy.modifiers):
                if modifier.name not in modifiers:
                    copy.modifiers.remove(modifier)
            bpy.context.scene.collection.objects.link(copy)
            graph = bpy.context.evaluated_depsgraph_get()
            return bpy.data.meshes.new_from_object(copy.evaluated_get(graph), preserve_all_data_layers=True, depsgraph=graph)
        finally:
            bpy.data.objects.remove(copy)

    @staticmethod
    def places(mesh):
        numbers = [0.0] * (3 * len(mesh.vertices))
        mesh.vertices.foreach_get('co', numbers)
        return numbers

    def write(self):
        position, self.rig.data.pose_position = self.rig.data.pose_position, 'REST'
        try:
            bpy.context.view_layer.update()
            return self.at_rest()
        finally:
            self.rig.data.pose_position = position
            bpy.context.view_layer.update()

    def at_rest(self):
        item, shown = self.item, [modifier for modifier in self.item.modifiers if modifier.show_viewport]
        for driver in item.animation_data.drivers if item.animation_data else []:
            if driver.data_path.startswith('modifiers['):
                self.note('drivers of modifiers on a mesh of Shrinkwrap constraints (they keep their present value)', f'{item.name}: {driver.data_path}')
        graph = bpy.context.evaluated_depsgraph_get()
        place = self.rig.matrix_world.inverted() @ item.evaluated_get(graph).matrix_world
        bone = self.carrier()
        out = {'name': item.name, 'place': None}
        if bone >= 0:
            out['bone'] = bone
        carried = self.rig.data.bones[bone].matrix_local.inverted() @ place if bone >= 0 else place
        out['place'] = [plain(carried[row][column]) for column in range(4) for row in range(3)]
        armature = next((modifier for modifier in shown if modifier.type == 'ARMATURE' and modifier.object == self.rig), None)
        whole = bpy.data.meshes.new_from_object(item.evaluated_get(graph), preserve_all_data_layers=True, depsgraph=graph)
        try:
            self.describe(whole, out)
            inherits = item.parent == self.rig and item.parent_type == 'ARMATURE'
            if armature or inherits:
                at = shown.index(armature) if armature else -1
                self.skin(place, armature, [modifier.name for modifier in shown[:max(at, 0)]], shown[at + 1:], whole, out)
            for modifier in shown:
                if modifier.type in self.MOVING and modifier != armature:
                    self.note('modifiers that move a mesh of Shrinkwrap constraints (it keeps the shape they give it at rest)', f'{item.name}: {modifier.name}')
            keys = item.data.shape_keys
            if keys and keys.animation_data and (keys.animation_data.action or len(keys.animation_data.drivers)):
                self.note('shape keys that move on a mesh of Shrinkwrap constraints (they stay as they are)', item.name)
        finally:
            bpy.data.meshes.remove(whole)
        return out

    def describe(self, mesh, out):
        mesh.calc_loop_triangles()
        out['vertices'] = plain(self.places(mesh))
        out['faces'] = [list(face.vertices) for face in mesh.polygons]
        out['triangles'] = [number for triangle in mesh.loop_triangles for number in (*triangle.vertices, triangle.polygon_index)]
        if self.normals:
            # As Blender's constraint has it: once any face is marked, only the marked ones count as smooth.
            marks = mesh.attributes.get('sharp_face')
            flat = [i for i, mark in enumerate(marks.data) if not mark.value] if marks else []
            if flat:
                out['flat'] = flat
        custom = mesh.attributes.get('custom_normal')
        if custom and custom.data_type != 'INT16_2D':
            self.note('custom normals that do not follow the faces, on a mesh of Shrinkwrap constraints (its own are used)', self.item.name)
            custom = None
        if custom or (self.normals and mesh.normals_domain == 'CORNER'):
            out['fans'] = self.fans(mesh, custom)
            if custom:
                out['customNormals'] = True

    @staticmethod
    def fans(mesh, custom):
        """Which corners around a vertex have one normal: those between two hard edges, or all of them. Each is written as
        whether it goes all around, how a normal made by hand leans from the one that the faces give, and its corners in
        order. That is how Blender keeps such normals, so they follow the faces when the mesh moves."""
        corners, uses, hard = [], {}, {tuple(sorted(edge.vertices)) for edge in mesh.edges if edge.use_edge_sharp}
        for face in mesh.polygons:
            around = list(face.vertices)
            for i, vertex in enumerate(around):
                following = around[(i + 1) % len(around)]
                edge = tuple(sorted((vertex, following)))
                uses[edge] = uses.get(edge, 0) + 1
                if not face.use_smooth:
                    hard.add(edge)
                corners.append((vertex, following, around[i - 1]))
        loops = [loop for face in mesh.polygons for loop in face.loop_indices]
        ahead = {(vertex, following): i for i, (vertex, following, _) in enumerate(corners)}

        def across(corner):
            vertex, _, before = corners[corner]
            edge = tuple(sorted((vertex, before)))
            return ahead.get((vertex, before)) if uses[edge] == 2 and edge not in hard else None
        follows = [across(corner) for corner in range(len(corners))]
        inner, seen, out = {corner for corner in follows if corner is not None}, set(), []
        for corner in [*(i for i in range(len(corners)) if i not in inner), *range(len(corners))]:
            if corner in seen:
                continue
            fan = []
            while corner is not None and corner not in seen:
                seen.add(corner)
                fan.append(corner)
                corner = follows[corner]
            leans = [tuple(custom.data[loops[i]].value) for i in fan] if custom else [(0, 0)]
            out.append([int(corner is not None), *(plain(sum(lean[i] for lean in leans) / len(leans) / 32767) for i in (0, 1)), *fan])
        return out

    def skin(self, place, armature, before, after, whole, out):
        """Splits every vertex into what each bone makes of it."""
        item, rig = self.item, self.rig
        if armature and (armature.use_deform_preserve_volume or armature.use_bone_envelopes or armature.vertex_group or not armature.use_vertex_groups):
            self.note('armature modifiers with other settings than the usual on a mesh of Shrinkwrap constraints', item.name)
        base = self.evaluated(before)
        made = []
        try:
            pose = rig.evaluated_get(bpy.context.evaluated_depsgraph_get()).pose.bones
            groups = {group.index: group.name for group in item.vertex_groups if group.name in self.index and rig.data.bones[group.name].use_deform}
            cage, movers = self.places(base), {}  # (bone, joint) -> vertex -> weight
            for vertex in base.vertices:
                weights = [(groups[element.group], element.weight) for element in vertex.groups if element.group in groups and element.weight > 0.0]
                total = sum(weight for _, weight in weights)
                if total <= 1e-4:
                    movers.setdefault((-1, -1), {})[vertex.index] = 1.0
                    continue
                for name, weight in weights:
                    if rig.data.bones[name].bbone_segments > 1:
                        joint, following = pose[name].bbone_segment_index(place @ vertex.co)
                        shares = ((joint, 1.0 - following), (joint + 1, following))
                    else:
                        shares = ((-1, 1.0),)
                    for joint, share in shares:
                        of = movers.setdefault((self.index[name], joint), {})
                        of[vertex.index] = of.get(vertex.index, 0.0) + share * weight / total
            keys = sorted(movers)
            parts = []
            if after:
                names, positions = [modifier.name for modifier in after], base.copy()
                made.append(positions)

                def through(numbers):
                    positions.vertices.foreach_set('co', numbers)
                    positions.update()
                    mesh = self.evaluated(names, positions)
                    try:
                        return self.places(mesh)
                    finally:
                        bpy.data.meshes.remove(mesh)
            else:
                def through(numbers):
                    return numbers
            places, shares = {}, {}
            for key in keys:
                numbers = [0.0] * len(cage)
                for vertex, weight in movers[key].items():
                    numbers[3 * vertex:3 * vertex + 3] = [weight * value for value in cage[3 * vertex:3 * vertex + 3]]
                places[key] = through(numbers)
            for first in range(0, len(keys), 3):
                numbers = [0.0] * len(cage)
                for axis, key in enumerate(keys[first:first + 3]):
                    for vertex, weight in movers[key].items():
                        numbers[3 * vertex + axis] = weight
                numbers = through(numbers)
                for axis, key in enumerate(keys[first:first + 3]):
                    shares[key] = numbers[axis::3]
            # It only holds for modifiers that add up vertices: then the parts give the mesh at rest.
            rest = self.places(whole)
            size = max(max(rest[axis::3]) - min(rest[axis::3]) for axis in range(3)) or 1.0
            count = len(whole.vertices)
            if any(len(numbers) != len(rest) for numbers in places.values()) or \
                    any(abs(sum(places[key][i] for key in keys) - rest[i]) > 1e-4 * size for i in range(len(rest))) or \
                    any(abs(sum(shares[key][i] for key in keys) - 1.0) > 1e-3 for i in range(count)):
                self.note('modifiers after the armature that cannot be followed on a mesh of Shrinkwrap constraints (it keeps its shape)', item.name)
                return
            for number, key in enumerate(keys):
                for i in range(count):
                    if shares[key][i] > 1e-6 or max(abs(value) for value in places[key][3 * i:3 * i + 3]) > 1e-6 * size:
                        parts.extend((i, number, *plain(places[key][3 * i:3 * i + 3]), plain(shares[key][i])))
            out['movers'], out['parts'] = [list(key) for key in keys], parts
        finally:
            for mesh in [base, *made]:
                bpy.data.meshes.remove(mesh)


def moved_meshes(rig):
    return [item for item in bpy.context.scene.objects if item.type == 'MESH' and
            (item.parent == rig or any(modifier.type == 'ARMATURE' and modifier.object == rig for modifier in item.modifiers))]


class BendJoints:
    """Model files know only straight bones. While the model is written, each bendy bone that moves skin has a bone at
    every joint of its curve, and the skin's weights are split between the two joints beside it, as Blender blends them.
    `with` puts the armature and the meshes back as they were."""

    def __init__(self, exporter):
        self.rig, self.note, self.index = exporter.rig, exporter.note, exporter.index
        self.meshes, self.names, self.bones = [], [], []

    def __enter__(self):
        try:
            self.split()
        except BaseException:
            self.__exit__()
            raise
        return self

    def split(self):
        rig = self.rig
        bendy = {bone.name: bone for bone in rig.data.bones if bone.bbone_segments > 1 and bone.use_deform}
        if not bendy:
            return
        if rig.data.library or rig.library:
            self.note('bendy bones of a linked armature (they move the mesh as one straight bone)', rig.name)
            return
        if bpy.context.object and bpy.context.object.mode != 'OBJECT':
            bpy.ops.object.mode_set(mode='OBJECT')
        rig.hide_set(False)
        bpy.context.view_layer.objects.active = rig
        used = {}  # bone name -> its joints that move something
        pose = rig.evaluated_get(bpy.context.evaluated_depsgraph_get()).pose.bones
        for item in moved_meshes(rig):
            groups = {group.index: group.name for group in item.vertex_groups if group.name in bendy}
            if not groups:
                continue
            if item.library or item.data.library:
                self.note('bendy bones on linked meshes (they move them as one straight bone)', item.name)
                continue
            own, item.data = item.data, item.data.copy()
            self.meshes.append((item, own))
            to_rig = rig.matrix_world.inverted() @ item.matrix_world
            split = {}
            for vertex in item.data.vertices:
                place = None
                for element in vertex.groups:
                    name = groups.get(element.group)
                    if name is None or element.weight <= 0.0:
                        continue
                    place = place or to_rig @ vertex.co
                    joint, following = pose[name].bbone_segment_index(place)
                    for at, share in ((joint, 1.0 - following), (joint + 1, following)):
                        if share * element.weight > 1e-6:
                            split.setdefault((name, at), []).append((vertex.index, share * element.weight))
            for name in groups.values():
                item.vertex_groups[name].remove(range(len(item.data.vertices)))
            for (name, at), weights in split.items():
                group = item.vertex_groups.new(name=self.joint(name, at))
                for vertex, weight in weights:
                    group.add((vertex,), weight, 'REPLACE')
                used.setdefault(name, set()).add(at)
        if not used:
            return
        places = {name: [pose[name].bbone_segment_matrix(at, rest=True).to_translation() if bendy[name].bbone_mapping_mode == 'CURVED' else
                         (0.0, bendy[name].length * at / bendy[name].bbone_segments, 0.0) for at in range(bendy[name].bbone_segments + 1)] for name in used}
        mirrored, rig.data.use_mirror_x = rig.data.use_mirror_x, False
        bpy.ops.object.mode_set(mode='EDIT')
        for parent in [bone.name for bone in rig.data.edit_bones if bone.name in used]:
            bone = rig.data.edit_bones[parent]
            for at in sorted(used[parent]):
                new = rig.data.edit_bones.new(self.joint(parent, at))
                self.names.append((new.name, parent, at))
                new.head, new.tail = (0, 0, 0), (0, bone.length / bone.bbone_segments, 0)
                new.matrix = bone.matrix @ Matrix.Translation(places[parent][at])
                new.parent, new.use_connect, new.use_deform = bone, False, True
        bpy.ops.object.mode_set(mode='OBJECT')
        rig.data.use_mirror_x = mirrored
        # For the baked motion: back to rest, without what the bone inherits, then along the curve as skin follows it.
        for name, parent, _ in self.names:
            constraints = rig.pose.bones[name].constraints
            for what, limits in (('ROTATION', ('use_limit_{}',)), ('SCALE', ('use_min_{}', 'use_max_{}')), ('LOCATION', ('use_min_{}', 'use_max_{}'))):
                rest = constraints.new('LIMIT_' + what)
                rest.owner_space = 'LOCAL_WITH_PARENT'
                for axis in 'xyz':
                    for limit in limits:
                        setattr(rest, limit.format(axis), True)
                    if what == 'SCALE':
                        setattr(rest, 'min_' + axis, 1.0)
                        setattr(rest, 'max_' + axis, 1.0)
            target = constraints.new('ARMATURE').targets.new()
            target.target, target.subtarget = rig, parent
        for name, parent, at in self.names:
            bone = rig.data.bones[name]
            self.bones.append({'name': name, 'parent': self.index[parent], 'length': plain(bone.length), 'deform': True, 'segment': at,
                               'rest': [plain(bone.matrix_local[row][column]) for column in range(4) for row in range(3)]})

    @staticmethod
    def joint(bone, at):
        return f'{bone}.bend.{at}'

    def __exit__(self, *_):
        for item, own in self.meshes:
            copy, item.data = item.data, own
            bpy.data.meshes.remove(copy)
        if self.names:
            bpy.context.view_layer.objects.active = self.rig
            if self.rig.mode != 'OBJECT':
                bpy.ops.object.mode_set(mode='OBJECT')
            mirrored, self.rig.data.use_mirror_x = self.rig.data.use_mirror_x, False
            bpy.ops.object.mode_set(mode='EDIT')
            for name, _, _ in self.names:
                if name in self.rig.data.edit_bones:
                    self.rig.data.edit_bones.remove(self.rig.data.edit_bones[name])
            bpy.ops.object.mode_set(mode='OBJECT')
            self.rig.data.use_mirror_x = mirrored
        return False


class AtRest:
    """While an FBX file is written: bones without skin are stored as they stand now, which has to be their rest, also where
    constraints move them at once. The actions are baked all the same: the pose is back while the exporter reads them."""
    def __init__(self, rig):
        self.rig = rig

    def __enter__(self):
        data = self.rig.animation_data
        self.slot = getattr(data, 'action_slot', None) if data else None
        self.action = data.action if data else None
        if self.action:
            data.action = None
        self.moved = {bone.name: bone.matrix_basis.copy() for bone in self.rig.pose.bones}
        for bone in self.rig.pose.bones:
            bone.matrix_basis = Matrix()
        self.position, self.rig.data.pose_position = self.rig.data.pose_position, 'REST'
        self.exporter = self.bake = None
        try:
            from io_scene_fbx import export_fbx_bin
            self.exporter, self.bake = export_fbx_bin, export_fbx_bin.fbx_animations
        except (ImportError, AttributeError):  # another exporter: the actions matter more
            self.rig.data.pose_position = self.position
        else:
            def posed(*arguments, **named):
                self.rig.data.pose_position = 'POSE'
                bpy.context.view_layer.update()
                try:
                    return self.bake(*arguments, **named)
                finally:
                    self.rig.data.pose_position = 'REST'
                    bpy.context.view_layer.update()
            export_fbx_bin.fbx_animations = posed
        bpy.context.view_layer.update()

    def __exit__(self, *_):
        if self.exporter:
            self.exporter.fbx_animations = self.bake
        self.rig.data.pose_position = self.position
        for bone in self.rig.pose.bones:
            bone.matrix_basis = self.moved[bone.name]
        if self.action:
            self.rig.animation_data.action = self.action
            if self.slot:
                self.rig.animation_data.action_slot = self.slot
        bpy.context.view_layer.update()
        return False


class Shown:
    """Blender cannot edit or export an armature that is hidden, by itself or by its collection."""
    def __init__(self, rig):
        self.rig = rig

    def __enter__(self):
        self.hidden, self.collection = self.rig.hide_viewport, None
        self.rig.hide_viewport = False
        if self.rig.name in bpy.context.view_layer.objects:
            self.rig.hide_set(False)
        bpy.context.view_layer.update()
        if not self.rig.visible_get():
            self.collection = bpy.data.collections.new('Control rig export')
            bpy.context.scene.collection.children.link(self.collection)
            self.collection.objects.link(self.rig)
            bpy.context.view_layer.update()
            self.rig.hide_set(False)

    def __exit__(self, *_):
        if self.collection:
            bpy.data.collections.remove(self.collection)
        self.rig.hide_viewport = self.hidden
        return False


class Shaped:
    """What modifiers make of a mesh before the armature moves it (a Mirror's other half) is part of the model. glTF files are
    written without modifiers, and the weights of bendy bones have to be split after them."""
    def __init__(self, rig, note):
        self.rig, self.note, self.meshes = rig, note, []

    def __enter__(self):
        try:
            for item in moved_meshes(self.rig):
                self.shape(item)
        except BaseException:
            self.__exit__()
            raise

    def shape(self, item):
        kinds = [modifier.type for modifier in item.modifiers]
        if 'ARMATURE' not in kinds or item.library or item.data.library:
            return
        ahead = [modifier for modifier in list(item.modifiers)[:kinds.index('ARMATURE')] if modifier.show_viewport]
        if not ahead:
            return
        if item.data.shape_keys:
            self.note('modifiers before the armature on meshes with shape keys', f'{item.name}: {", ".join(m.name for m in ahead)}')
            return
        names = [modifier.name for modifier in ahead]
        copy = item.copy()
        try:
            copy.animation_data_clear()  # a driver could switch modifiers back on
            for modifier in list(copy.modifiers):
                if modifier.name not in names:
                    copy.modifiers.remove(modifier)
            bpy.context.scene.collection.objects.link(copy)
            graph = bpy.context.evaluated_depsgraph_get()
            shaped = bpy.data.meshes.new_from_object(copy.evaluated_get(graph), preserve_all_data_layers=True, depsgraph=graph)
        finally:
            bpy.data.objects.remove(copy)
        self.meshes.append((item, item.data, names))
        item.data = shaped
        for name in names:
            item.modifiers[name].show_viewport = False

    def __exit__(self, *_):
        for item, own, names in self.meshes:
            shaped, item.data = item.data, own
            bpy.data.meshes.remove(shaped)
            for name in names:
                item.modifiers[name].show_viewport = True
        return False


class OnlyMotions:
    """Actions that the rig's own constraints play are parts of it, such as an open mouth, and no motions. Blender's glTF
    exporter would bake each as a clip, one for every slot."""
    def __init__(self, parts):
        self.parts = [action for action in bpy.data.actions if action.name in parts]
        self.made, self.changed = False, []

    def __enter__(self):
        item = getattr(sys.modules.get('io_scene_gltf2'), 'GLTF2_filter_action', None)
        if not self.parts or not item:
            return
        scene = bpy.data.scenes[0]  # where the exporter looks
        if not hasattr(scene, 'gltf_action_filter'):
            bpy.types.Scene.gltf_action_filter = bpy.props.CollectionProperty(type=item)
            bpy.types.Scene.gltf_action_filter_active = bpy.props.IntProperty()
            self.made = True
        for action in self.parts:
            entry = next((entry for entry in scene.gltf_action_filter if entry.action == action), None)
            if entry is None:
                entry = scene.gltf_action_filter.add()
                entry.action, entry.keep = action, True
            self.changed.append((action, entry.keep))
            entry.keep = False

    def __exit__(self, *_):
        scene = bpy.data.scenes[0]
        if self.made:
            scene.gltf_action_filter.clear()
            del bpy.types.Scene.gltf_action_filter
            del bpy.types.Scene.gltf_action_filter_active
            return False
        for action, keep in self.changed:
            for entry in scene.gltf_action_filter:
                if entry.action == action:
                    entry.keep = keep
        return False


def export_model(rig, path, animation, note, parts=()):
    """The model with all its bones, and the meshes that the armature moves."""
    moved = []
    for item in moved_meshes(rig):
        if item.name in bpy.context.view_layer.objects:
            item.hide_set(False)
        if item.visible_get():
            moved.append(item)
        else:
            note('meshes that are hidden, or in a hidden collection', item.name)
    if bpy.context.object and bpy.context.object.mode != 'OBJECT':
        bpy.ops.object.mode_set(mode='OBJECT')
    bpy.ops.object.select_all(action='DESELECT')
    for item in [rig, *moved]:
        item.select_set(True)
    bpy.context.view_layer.objects.active = rig
    if path.lower().endswith('.fbx'):
        with AtRest(rig):
            bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={'ARMATURE', 'MESH'}, add_leaf_bones=False,
                                     bake_anim=animation, bake_anim_use_nla_strips=False,  # the strips play the same actions once more
                                     path_mode='COPY', embed_textures=True)
    else:
        for item in moved:
            slots = [slot.material for slot in item.material_slots if slot.material and slot.material.node_tree]
            if len(slots) > 1 and any(node.type == 'TEX_IMAGE' and node.image and node.image.source == 'TILED' for material in slots for node in material.node_tree.nodes):
                note('parts of meshes with several materials and tiled (UDIM) images may be missing, as Blender\'s glTF exporter loses them; FBX keeps them', item.name)
        with OnlyMotions(parts):
            bpy.ops.export_scene.gltf(filepath=path, use_selection=True, export_format='GLTF_SEPARATE' if path.lower().endswith('.gltf') else 'GLB',
                                      export_animations=animation, export_force_sampling=True, export_morph=True, export_influence_nb=8,
                                      export_anim_slide_to_zero=True)
    return moved


def main():
    arguments = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    parser = argparse.ArgumentParser(prog='export_control_rig.py')
    parser.add_argument('--out', default=os.path.splitext(bpy.data.filepath)[0] + '.glb' if bpy.data.filepath else '')
    parser.add_argument('--armature', default='')
    parser.add_argument('--rig-only', action='store_true')
    parser.add_argument('--no-animation', action='store_true')
    options = parser.parse_args(arguments)
    if not options.out:
        raise SystemExit('Save the .blend file first, or name the model to write with --out.')
    if not options.out.lower().endswith(('.glb', '.gltf', '.fbx')):
        raise SystemExit('--out must end in .glb, .gltf or .fbx.')
    rig = find_armature(options.armature)
    exporter = Exporter(rig)
    written = exporter.write(not options.no_animation)
    path = os.path.abspath(options.out)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    rig_path = os.path.splitext(path)[0] + '.controlrig'
    def write():
        written['notes'] = exporter.noted()
        with open(rig_path, 'w', encoding='utf-8') as file:
            json.dump(written, file, ensure_ascii=False, separators=(',', ':'))
    if options.rig_only:
        write()
    else:
        with Shown(rig), Shaped(rig, exporter.note), BendJoints(exporter) as joints:
            written['bones'] += joints.bones
            moved = export_model(rig, path, not options.no_animation, exporter.note, exporter.played)
            write()
        print(f'[Control rig] {path}: {len(moved)} meshes on "{rig.name}"' +
              (f', {len(joints.bones)} joints for its bendy bones.' if joints.bones else '.'))
    count = sum(len(bone.get('constraints', ())) for bone in written['bones'])
    print(f'[Control rig] {rig_path}: {len(written["bones"])} bones, {sum(1 for bone in written["bones"] if "control" in bone)} controls, '
          f'{count} constraints, {len(written["drivers"])} drivers, {len(written["properties"])} properties, '
          f'{len(written["clips"])} clips.')
    for what, where in exporter.notes.items():
        print(f'[Control rig] Left out: {what}: {len(where)} ({", ".join(where[:4])}{", ..." if len(where) > 4 else ""})')


if __name__ == '__main__':
    main()
