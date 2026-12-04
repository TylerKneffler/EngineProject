# Apocalypse ruins: sources and credits

Written by `tools/apocalypse_ruins.py`; do not edit by hand. Assets under CC BY must keep this credit
wherever the game's credits are shown. Prefab paths are under `Engine/Core/Assets/Apocalypse/Ruins/Prefabs`.

## Scans and models (CC BY 4.0: credit required)

| Prefab | Title | Author | Licence | Source | Changes |
|---|---|---|---|---|---|
| `Rubble_Mixed_M_A.prefab` | Low Poly Heap of construction debris bricks | .arthur (Sketchfab) | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | https://sketchfab.com/3d-models/042bc78e7d1d4275b3cd87e97f35d11c | scaled to real size; ground and stray fragments removed; reduced by decimation with the scan's colour and surface detail re-baked onto a new atlas; detail levels |
| `Chunk_Concrete_Scan_A.prefab` | Set of 4 Concrete rubble chunks | matousekfoto (Sketchfab) | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | https://sketchfab.com/3d-models/0d654a6e33624665ad20c5191f5d9d95 | scaled to real size; ground and stray fragments removed; reduced by decimation with the scan's colour and surface detail re-baked onto a new atlas; detail levels |

Downloaded from the Objaverse mirror of Sketchfab (allenai/objaverse on Hugging Face), which stores
textures at 1024 px.

## Texture sets (CC0 1.0: no credit required, given anyway)

From [ambientCG](https://ambientcg.com), used by the shared materials of the modelled pieces:

| Material | Set |
|---|---|
| `Materials/ruin_concrete.material` | [Concrete044C](https://ambientcg.com/a/Concrete044C) |
| `Materials/ruin_break.material` | [Concrete018](https://ambientcg.com/a/Concrete018) |
| `Materials/ruin_brick.material` | [Bricks097](https://ambientcg.com/a/Bricks097) |
| `Materials/ruin_plaster.material` | [PaintedPlaster006](https://ambientcg.com/a/PaintedPlaster006) |
| `Materials/ruin_steel.material` | [Rust004](https://ambientcg.com/a/Rust004) |
| `Materials/ruin_rubble.material` | [Ground107](https://ambientcg.com/a/Ground107) |

## Modelled here

Every other prefab is modelled by `tools/blender/ruins.py` (source of record: `.local/apocalypse/ruins/work/ruins.blend`); the example prefabs are assembled from the pieces.
