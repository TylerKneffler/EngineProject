# NPC notes: zombie crowds in the city scene

Goal (user, 2026-12-07): fill the city scene with hundreds of zombie NPCs that roam, chase and attack the
player. The city is already over its frame budget (see todo.md "Performance: the frame as a pipeline").

Answer in short: workable, but not as hundreds of ordinary scene objects. It needs a crowd system that keeps
zombies as data (arrays), with level of detail in animation, rendering, AI and physics.

## Where the engine stands (checked 2026-12-07)

- **Bones are scene objects.** `SkinnedMesh::BuildPalette()` (`Engine/Core/Components/Animation/SkinnedMesh.cpp`)
  reads each joint's world matrix from a scene `Object` transform. A zombie rig has ~50-70 bones, so 300
  zombies add ~15-20k transform objects that update, the hierarchy and scene prepare walk every frame. This
  is the main blocker.
- **GPU skinning exists.** Palettes go into a per-frame bone buffer (`SceneFramePreparation.cpp`,
  `Shaders/SkinDeformation.hlsli`). The `BuildPalette(jointSkinMatrices)` overload already takes matrices
  directly: the hook for poses that are not stored on objects.
- **No navigation.** No navmesh, pathfinding or crowd avoidance in the engine.
- **The frame is a serial chain.** City at ~16 ms: update 3.3 + prepare 4.9 + recording 9.0 ms on one
  thread while 30 of 32 hardware threads wait (todo.md, 2026-12-06). Every per-zombie cost adds to that chain
  until the pipeline work (A-D) lets stages overlap.

## What it takes

1. **Crowd system, zombies as arrays.** One manager component owns position, velocity, state and animation
   time per zombie. Only zombies near the player or in combat are promoted to full objects (hit boxes, IK,
   ragdoll). Pool everything, spawn out of view, despawn by distance. Density, budgets and radii are
   properties (editor-first rule). Reusable mechanics in `Engine/Core/Components`; zombie content and tuned
   presets in `Engine/Core/Assets/Scripts`.
2. **Data-only animation poses.** Sample clips into a local pose array per zombie, as jobs, then feed
   `BuildPalette(jointSkinMatrices)`. Animation LOD: every frame near; 1/2 or 1/4 rate mid; far zombies share
   ~16 animation slots played at time offsets; farthest use vertex-animation textures with no skeleton.
3. **Instanced skinned rendering.** 300 zombies x 2-3 materials x (main + shadow cascades) is ~3-4k draws,
   too many with recording already at 9 ms. One instanced draw per mesh x LOD with a per-instance bone-buffer
   offset. Mesh LODs (~10k / 2k / 500 triangles). Limit shadow casters by distance. With many passes, skin
   once per frame in a compute pass.
4. **Navigation.** Most zombies only chase the player: a flow field on the street grid is cheap (one field
   per update, every agent reads it). Recast/Detour (navmesh + crowd avoidance) where real paths are needed
   (inside buildings, around wrecks). Separation through a spatial hash. Staggered AI ticks: ~10 Hz near,
   ~1 Hz far.
5. **Physics.** No Bullet rigid body per zombie: ground snap by ray or height query, zombie-zombie collision
   in the crowd code. Per-bone hit boxes only on promoted zombies. Ragdoll only on death, pooled, a few at a
   time (`Assets/Scripts/Physics/FoxRagdollBlend` exists as a starting point).
6. **Frame pipeline first.** Crowd update, pose sampling and palette building are job-friendly and can use
   the idle threads, but only once update, prepare and recording overlap.

## Estimate (from general experience, not measured in this engine)

Instanced and jobbed: 300 animated zombies ~1-2 ms CPU spread across workers on the target machine, plus GPU
time driven mostly by mesh LODs and shadow passes. The current path (object bones, one draw per mesh per
pass) would likely cost tens of milliseconds.

## Plan

- [ ] Prerequisite: frame pipeline stages A/B (todo.md).
- [ ] Crowd manager component: zombie arrays, pooling, spawn/despawn radii, density and budgets as
  properties; draw zombies as simple capsules first.
- [ ] Instanced skinned draws: per-instance bone-buffer offset, one draw per mesh x LOD, shadow-caster limit.
- [ ] Zombie mesh with LODs (~10k / 2k / 500 triangles) and clips (idle, walk, run, attack, hit, death).
- [ ] Data-only poses: clip sampling into pose arrays as jobs, palette through
  `BuildPalette(jointSkinMatrices)`; animation LOD (rate by distance, shared slots).
- [ ] Vertex-animation textures for the farthest band.
- [ ] Flow field toward the player on the street grid; spatial-hash separation; staggered AI ticks.
- [ ] Recast/Detour for paths the flow field cannot handle (interiors, blocked streets).
- [ ] Promotion to full objects near the player: per-bone hit boxes, attack logic, IK, pooled death ragdolls.
- [ ] Test scene: a city excerpt with a crowd at 100 / 300 / 500 zombies for captures and A/B runs.
