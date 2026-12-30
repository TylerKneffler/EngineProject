# Todo

## Base UI

The editor's only UI since 2026-12-29. Parts and how to check it: `base_ui.md`.

- [ ] Look at it by hand: a long session, dragging panels between two monitors, one of them scaled to 125 or 150 %. The
  scaling is only tested without real monitors.

## Control rigs from other programs

Characters rigged in Blender keep their own controls (2026-12-29, README and todo_history.md). Still open:

- [ ] Maya, through a script of its own that writes the same `.controlrig` file. Needs a PC with Maya to test on; this one has none.
- [ ] Clips baked to bones lose skew, as a bone's key holds only place, turn and size. With strong squash and stretch the skin of a
  clip from **Bake controls** was up to 31 mm off (1.7 mm on average), the model's own clip from Blender's exporter up to 0.4 m.
  Clips on the controls are not affected. First step: replace the model's own clip by the engine's bake on import.
- [ ] Shrinkwrap constraints. They need the shape of a mesh, which the solver does not have.
- [ ] Keys on a bendy bone's own curve values (`bbone_curveinx` and so on). Drivers on them work.
- [ ] IK chains with angle limits or stretch whose bones are also scaled unevenly: up to 0.25 m off in random stress poses. No
  character tried so far does this.
- [ ] A clip saved in the Animation Editor stores the pose its prefab was saved in as the bind pose, if the rig file has none. Another rig that plays the
  same clip is then turned wrongly: after saving Fox.prefab unchanged, the fox of `fox_procedural_walk.scene`, which shares its clips, walks nose down.
  First step: take bind poses from the skeleton's inverse bind matrices, as the rig types do (`BindPose` in `ControlSet.cpp`).

## Rig types

Quadruped was the first type besides people (2026-12-29, README "Rig types"). Left out so far, as nobody asked for it yet:

- [ ] Motions from one animal to another by body part, as between people. They go by bone name for now.
- [ ] Choosing the bone of a body part by hand when it was found wrong. For people this is under "Humanoid animation mapping".
