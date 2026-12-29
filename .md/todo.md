# Todo

## Control rigs from Blender (user request, 2026-12-29)

Goal: a character rigged in Blender keeps its own controls in the engine, as close to the original as possible: the same
control names, shapes, places, colors and limits, and moving one does what it does in Blender. FBX and glTF files hold
none of this, so a script writes it beside the model.

Measured on Blender 5.2's Rigify human: 706 bones (160 move the mesh), 533 constraints of ten types (Copy Transforms 168,
Stretch To 144, Copy Location 82, Copy Scale 45, Damped Track 34, Copy Rotation 33, Armature 9, IK 8, Limit Rotation 6,
Limit Distance 4), 114 drivers (constraint weights, influence, mute, a few rotations; also what hides controls), 220 control
shapes of which only 82 are a single line, 23 bone collections, 51 bone properties such as `IK_FK`.

- [ ] **Export script** (`tools/blender/export_control_rig.py`, run in Blender or with `blender -b`): the model with all its
  bones, and beside it a `.controlrig` file with, for each control bone, its shape as lines (with its scale, offset, rotation
  and the bone it is drawn at), color, bone collection, locks, rotation order and limits; the constraints in their order with
  targets, spaces and influence; bone properties with their ranges; drivers. It lists what it could not write.
- [ ] **Constraints in the engine:** evaluate those ten types on helper bones in Blender's order and spaces, driven by control
  bones, in the editor and in Play. `RigConstraints` has IK chains and append rules to build on. Turns the helper bones the
  importers now ignore back into working ones. Check: the pose of every deform bone against Blender's for posed controls
  (first aim: within 1 mm), and the cost of one character a frame.
- [ ] **Drivers and properties:** `IK_FK`, parent switches and the like as `ControlRig` parameters that set constraint influence.
  Sums and simple expressions; others are reported.
- [ ] **Shapes:** `ControlShape::Custom` is one line; allow several, with the control bone's own transform, and color by state.
  Bone collections become panels that can be hidden; locks and limits hold while dragging.
- [ ] **Import:** a `.controlrig` file beside the model builds the `ControlRig` (dialog, `engine import asset`, and a command to
  build it on a character that is already imported). A list of what was left out goes to the Console.
- [ ] **Animation:** clips made in Blender also come in as keys on the controls, not only baked on the deform bones, so they can
  be edited here with the same controls; baking them must give the clip Blender exports.
- [ ] Other rigs after that: a plain Blender armature with hand-made controls, Auto-Rig Pro, Maya through its own script.
