# Todo

## Base UI

The editor's only UI since 2026-12-29. Parts and how to check it: `base_ui.md`.

- [ ] Look at it by hand: a long session, dragging panels between two monitors, one of them scaled to 125 or 150 %. The
  scaling is only tested without real monitors.

## Own physics engine

`Engine::Dynamics` runs 3D physics since 2026-12-30 (the default; Bullet can be chosen in Project Preferences). How it works, tests, times: `physics.md`.

- [ ] Play the projects' scenes on it (ragdolls and cloth of MMD, characters and dropped weapons of FPS).
- [ ] One cloth runs on one thread (several run side by side).
- [ ] Ragdolls that move are about a quarter slower than Bullet on one thread (twice as fast on all).
- [ ] LandscapeCity's own `GameApplication.cpp` does not read the setting yet: its game runs on Dynamics even when the project chooses Bullet.
- [ ] `Server.exe` moves no bodies in short runs: it computes frames faster than real time, and `Scene::UpdateWorldReadyGate`
  holds physics until half a second of real time has passed. Both engines alike.
- [ ] Remove Bullet. Only when the user says so.

## Control rigs from other programs

Characters rigged in Blender keep their own controls (2026-12-29, README and todo_history.md). Still open:

- [ ] Maya, through a script of its own that writes the same `.controlrig` file. Needs a PC with Maya to test on; this one has none.

## Rig types

Quadruped was the first type besides people (2026-12-29, README "Rig types"). Left out so far, as nobody asked for it yet:

- [ ] Motions from one animal to another by body part, as between people. They go by bone name for now.
- [ ] Choosing the bone of a body part by hand when it was found wrong. For people this is under "Humanoid animation mapping".
