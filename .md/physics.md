# 3D physics

Scenes run on the engine's own simulation, `Engine::Dynamics`. The user's order: correct first, stability before speed,
only what the engine uses. 2D physics is Box2D and not part of this. The library used before it was removed on
2026-12-30; how the two compared is in `todo_history.md`.

## Where things are

- `Core/Physics/Dynamics`: the simulation. No scenes, components or other engine types in it. `World.h` is its interface.
- `Core/Physics/Backend`: `PhysicsBackend.h` is what components call; `DynamicsBackend.cpp` connects it to the simulation.
- `Core/Physics/Adapters/ScenePhysicsAdapter`: steps a scene.

## Things to know before changing the simulation

- 8 substeps a step; the result is the same on any number of threads.
- Triangle meshes have two sides. Which one a body is on is decided once for a connected surface, from the point nearest
  to the body's middle and from where the last step pushed it; a single triangle's plane gives the wrong answer past ridges.
- Contact edges between triangles push only where the surface stands out (`EdgeStandsOut`): no bumps on flat ground.
- Animated meshes and hulls are refitted, the body and its joints stay.
- A body stands on its shape itself, without a margin around it.
- `BodyDescription::family` and `massShape` are for bodies in pieces (portals in NonEuclidean): pieces of one family never
  touch, and a piece keeps the mass of the whole. Without the latter a body wobbles while it is cut.

## Tests

- `DynamicsTests [section]`: known physics; a row fails when its error is over the limit. `DynamicsTests Soak <first> <last>`
  runs a part of the random scenes.
- `PhysicsSceneRecorder --check`: every joint, bones, cloth, ropes, meshes and queries in one scene.
  `PhysicsSceneRecorder <file> <steps> <scene>...` writes where everything is, to compare builds.
- `DynamicsBenchmark [name]`: times. Take a turn in the shared queue first.
- `StaticObjectBatchTests` can not run twice at the same time (one prefab file).

## Times (Release, 2026-12-30, ms a step at rest)

| | one thread | all threads |
| --- | --- | --- |
| 1000 mixed bodies on a box | 7.28 | 1.85 |
| 1000 mixed bodies on hills | 10.41 | 2.45 |
| 100 ragdolls (moving) | 3.55 | 1.45 |
| cloth 40 x 40 on a ball | 0.95 | 0.94 |
