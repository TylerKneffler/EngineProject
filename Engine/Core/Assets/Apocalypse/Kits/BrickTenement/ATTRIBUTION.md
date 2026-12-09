# Brick tenement kit (modelled): sources

Modelled by script in Blender (`tools/blender/kit_tenement.py`, run by `tools/apocalypse_kit_tenement.py`) against reference photos of New York tenements (`.local/reference-images/buildings/tenement/sources.md`: looked at only, nothing copied). No found model is used in the kit's geometry.

## Textures (all CC0 1.0, [ambientCG](https://ambientcg.com))

| Use | Set | Licence |
|---|---|---|
| Wall brick (world-space projection, 1.8 m a repeat) | [Bricks101](https://ambientcg.com/a/Bricks101) | CC0 1.0 |
| Trim sheet: stone (sills, lintels, stoop, door surround, base course) | [Concrete034](https://ambientcg.com/a/Concrete034) | CC0 1.0 |
| Trim sheet: painted wood (sashes, frames, doors, shopfronts) | [PaintedWood005](https://ambientcg.com/a/PaintedWood005) | CC0 1.0 |
| Trim sheet: painted metal flaking to rust (cornice, pilasters, roll-down gate) | [PaintedMetal006](https://ambientcg.com/a/PaintedMetal006) | CC0 1.0 |
| Trim sheet: rusted iron (fire escape, railings, tank stand) | [Rust004](https://ambientcg.com/a/Rust004) | CC0 1.0 |
| Trim sheet: weathered boards (water tank) | [Planks012](https://ambientcg.com/a/Planks012) | CC0 1.0 |

## Found models looked at and not used

Rendered with `tools/blender/preview_model.py` (previews in `.local/apocalypse/kit_tenement/found/`).

| Model | Source, licence | Why not |
|---|---|---|
| modular_fire_escape | [Poly Haven](https://polyhaven.com/a/modular_fire_escape), CC0 | 11,322 triangles in 7 loose pieces on two texture sets of its own: fitted to the kit's two-bay, 3.0 m balcony it would be 5,000+ triangles and two more draws for each floor of each building; modelled on the kit's grid on the trim sheet instead (its bar sizes were a reference) |
| rollershutter_door, rollershutter_window_01 | [Poly Haven](https://polyhaven.com/a/rollershutter_door), CC0 | a flat slab with painted-on slats, 3.1 m and 5.1 m wide, clean white; the kit's gate is 1.66 m and takes real slat ridges on the trim sheet |
| modular_urban_apartments_facade | [Poly Haven](https://polyhaven.com/a/modular_urban_apartments_facade), CC0 | 270,045 triangles; plastered European apartment pieces on their own grid, not New York brick |
| large_iron_gate | [Poly Haven](https://polyhaven.com/a/large_iron_gate), CC0 | an estate gate; no place in this kit |
