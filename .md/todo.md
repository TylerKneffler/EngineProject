# Todo

## 2D engine (review of 2026-12-17, in the suggested order)

### 1. Make sprites work again (fixed 2026-12-17, see `todo_history.md`; check with `Showcases/sprite_showcase.scene`)
- [ ] A sprite whose animation, sheet or image cannot be loaded says so in the Console, once, with the path.

### 2. Sprite basics (done 2026-12-17, see todo_history.md; what is left)
- [ ] Nearest filtering for mesh materials and UI images (sprites have `Sprite.filter`; every sampler is still linear).
- [ ] Pixel Perfect in the editor's overlays: the gizmos and picking use the camera's own zoom, not the rounded one.

### 3. Sprite performance
- [ ] Batch sprites that share a texture and layer (one draw each today).
- [ ] Cull sprites outside the view.

### 4. Tilemaps and sprite tools
- [ ] Tileset asset and tilemap component, drawn in chunks.
- [ ] Tile painting in the editor (brush, fill, erase, pick) with undo, and commands for it.
- [ ] Auto-tiling rules, animated tiles.
- [ ] Sprite sheet slicer (grid and automatic); the inspector only shows counts.
- [ ] Frame timeline for sprite animations.
- [ ] Named sorting layers.

### 5. 2D physics
- [ ] 2D bodies and colliders (box, circle, capsule, polygon, edge) in components of their own. Proposed: Box2D;
  `IPhysicsAdapter` is tied to 3D bodies, cloth and IK.
- [ ] Tilemap collision, with merged edges.
- [ ] 2D queries, collision and trigger callbacks (overlaps are polled today), one-way platforms, joint components.
- [ ] 2D character controller.

### 6. Animation, camera and input
- [ ] Play a clip by name; changing clips starts at frame 0; finished and frame events.
- [ ] Use the sheet's own `loop` flag (read, then ignored).
- [ ] Speed, loop and autoplay per object: editing them in the inspector rewrites the shared `.spriteanim`.
- [ ] Sprite animation state machine.
- [ ] 2D camera: follow, dead zone, bounds, shake, rotation (ignored in 2D today), parallax layers.
- [ ] Input: gamepad, action mapping, mouse wheel, touch.

### 7. Lighting, particles and UI
- [ ] 2D lights, normal-mapped sprites (always unlit today), 2D shadows.
- [ ] Particles: sorting layer (drawn after all sprites today), sprite sheet frames.
- [ ] UI: slider, text field, scroll view, 9-slice and atlas images, world-space canvas, gamepad focus.
