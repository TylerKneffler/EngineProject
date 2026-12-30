# Todo

## The engine's own UI

Runs the whole editor beside Dear ImGui since 2026-12-29 (`--ui Custom`). Parts, comparison and plan: `custom_ui.md`.

- [ ] Look at it by hand: a long session, dragging panels between two monitors, one of them scaled to 125 or 150 %.
- [ ] Outside windows: dock several panels in one, and give each window the scaling of its own monitor (now the main window's).
- [ ] The animation timeline still has fixed pixel sizes that do not follow the UI size (`Gui::Px`).
- [ ] Themes as files, edited in Preferences.
- [ ] In-game UI: controls of the toolkit (lists, tabs, drop-downs) as components; clip children to round corners; a translucent
  UI Shape shows its own shadow through itself.
- [ ] NonEuclidean's own `PreferencesView.cpp` calls ImGui's theme manager and its `ProjectLoader.cpp` does not read `<EditorUi>`; both
  overrides are stale. FPS's own `UIInteraction.cpp` has a fix that is now in the engine.
- [ ] Make it the default once the points above are settled.

## Layered (2.5D) and cut-out (2D) characters

From tests with free models (2026-12-29, todo_history.md). In this order:

- [ ] **Clipping masks**: a `Sprite` that only shows inside another one. VTuber models need them: the inside of the mouth is drawn
  whole and shows only between the lips, the iris only in the eye white, a shadow only on the face. Without them such a model
  has dark shapes around its mouth.
- [ ] **PSD import**: each layer a Sprite where it was drawn, groups as objects, hidden layers off. Free VTuber models are PSD files;
  in the tests a script outside the repository made 61 and 51 layers. Names have to differ, as clips find parts by name.
- [ ] Multiply as a blend mode of `Sprite`, for shadow layers.
- [ ] Mouth shapes that close lips over what is behind them (needs the masks).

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
