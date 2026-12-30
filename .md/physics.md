# 3D physics: two engines behind one interface

Scenes run on the engine's own simulation, `Engine::Dynamics` (the default, user decision of 2026-12-30), or on Bullet.
The user's order: correct first, stability before speed, only what the engine uses. It replaces Bullet later: do not
remove Bullet without a yes. 2D physics is Box2D and not part of this.

## Choosing

- Project Preferences > Rendering > Physics Engine, `engine settings set project.PhysicsEngine Bullet [--save]`,
  or `<PhysicsEngine>` in the `.proj`. Open scenes change at their next step and start their bodies anew; the Console says so.
- `ENGINE_PHYSICS=bullet|dynamics` overrides it for a run. `Physics::SetEngine` fixes one scene's own choice.

## Where things are

- `Core/Physics/Dynamics`: the simulation. No Bullet and no engine types in it. `World.h` is its interface.
- `Core/Physics/Backend`: `PhysicsBackend.h` is what components call; `BulletBackend.cpp` is the only file that
  includes Bullet, `DynamicsBackend.cpp` the other side. To remove Bullet: delete that file and its lines in CMake.
- `Core/Physics/Adapters/ScenePhysicsAdapter`: steps a scene on either one. `BulletPhysicsAdapter.h` is only its old name.

## Things to know before changing the simulation

- 8 substeps a step; the result is the same on any number of threads.
- Triangle meshes have two sides. Which one a body is on is decided once for a connected surface, from the point nearest
  to the body's middle and from where the last step pushed it; a single triangle's plane gives the wrong answer past ridges.
- Contact edges between triangles push only where the surface stands out (`EdgeStandsOut`): no bumps on flat ground.
- Animated meshes and hulls are refitted, the body and its joints stay.
- A body stands on its shape itself. Bullet keeps hulls 4 cm (its margin) above the ground.
- `BodyDescription::family` and `massShape` are for bodies in pieces (portals in NonEuclidean): pieces of one family never
  touch, and a piece keeps the mass of the whole. Without the latter a body wobbles while it is cut.

## Tests

- `DynamicsTests [section]`: known physics, both engines side by side; a row fails when ours is over its limit.
- `PhysicsSceneRecorder --check`: every joint, bones, cloth, ropes, meshes and queries in one scene, on both engines and
  changing between them. `PhysicsSceneRecorder <file> <steps> <scene>...` writes where everything is, to compare builds.
- `DynamicsBenchmark [name]`: times. Take a turn in the shared queue first.
- Other tests run on both with `ENGINE_PHYSICS`. `StaticObjectBatchTests` can not run twice at the same time (one prefab file).

## Times (Release, 2026-12-30, ms a step at rest: Bullet / ours on one thread / ours on all)

| | Bullet | ours | threads |
| --- | --- | --- | --- |
| 1000 mixed bodies on a box | 9.83 | 7.28 | 1.85 |
| 1000 mixed bodies on hills | 13.95 | 10.41 | 2.45 |
| 100 ragdolls (moving) | 2.84 | 3.55 | 1.45 |
| cloth 40 x 40 on a ball | 1.02 | 0.95 | 0.94 |
