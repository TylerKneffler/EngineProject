# Apocalypse overgrowth: sources

Facade ivy written by `tools/apocalypse_ivy.py` (built in Blender by `tools/blender/ivy.py`); do not
edit by hand. The leaves are the photographed leaf atlas (colour, alpha, normal map) of the model
below, which is under CC BY: the credit must be kept wherever the game's credits are shown.

| Title | Author | Licence | Source | Changes |
|---|---|---|---|---|
| Ivy | Daniel Gryningstjerna (dangry on Sketchfab) | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | https://sketchfab.com/3d-models/ivy-d8991bd2a8c84e96b15a721a833bd4c3 | only its four-leaf texture atlas is used: the leaves are re-modelled as sprays, rendered into new cluster and far atlases (`Textures/Ivy_*.ktx2`) and laid out as new card meshes |

Downloaded from the Objaverse mirror of Sketchfab (allenai/objaverse on Hugging Face) into
`.local/apocalypse/models/glb/` (not kept in git).

| Prefab | Attaches to | Size (m): width x height x depth | Cards | Triangles per level | Level distances (m) |
|---|---|---|---|---|---|
| `Prefabs/IvySheet_S_A.prefab` | ground | 3.3 x 4.2 x 0.35 | 78 | 624 / 152 / 28 | 20 / 60 |
| `Prefabs/IvySheet_S_B.prefab` | ground | 3.1 x 3.7 x 0.27 | 45 | 360 / 90 / 28 | 20 / 60 |
| `Prefabs/IvySheet_M_A.prefab` | ground | 5.4 x 7.0 x 0.43 | 123 | 984 / 236 / 30 | 30 / 90 |
| `Prefabs/IvySheet_M_B.prefab` | ground | 6.0 x 6.7 x 0.33 | 105 | 840 / 210 / 28 | 30 / 90 |
| `Prefabs/IvySheet_L_A.prefab` | ground | 10.3 x 15.3 x 0.40 | 853 | 6824 / 1680 / 22 | 45 / 140 |
| `Prefabs/IvySheet_L_B.prefab` | ground | 10.3 x 13.0 x 0.41 | 761 | 6088 / 1506 / 32 | 45 / 140 |
| `Prefabs/IvyHang_M.prefab` | roof | 5.5 x 6.2 x 0.39 | 133 | 1064 / 256 / 26 | 30 / 90 |
| `Prefabs/IvyHang_L.prefab` | roof | 9.9 x 9.2 x 0.34 | 344 | 2752 / 686 / 32 | 45 / 140 |
| `Prefabs/VineCurtain_2m.prefab` | ledge | 2.0 x 2.3 x 0.33 | 22 | 176 / 44 / 30 | 15 / 45 |
| `Prefabs/VineCurtain_4m.prefab` | ledge | 2.7 x 4.2 x 0.32 | 40 | 320 / 80 / 24 | 20 / 60 |
| `Prefabs/VineCurtain_6m.prefab` | ledge | 3.2 x 6.1 x 0.33 | 74 | 592 / 148 / 24 | 30 / 90 |
| `Prefabs/LedgeClump_A.prefab` | ledge | 2.7 x 2.0 x 0.46 | 19 | 152 / 38 / 22 | 15 / 45 |
| `Prefabs/LedgeClump_B.prefab` | ledge | 4.2 x 2.2 x 0.43 | 34 | 272 / 68 / 24 | 20 / 60 |
