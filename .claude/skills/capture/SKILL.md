---
name: capture
description: Render a scene with `engine capture` and look at the image, or A/B two runs (before/after a change). Use to check any visual change (rendering, shaders, animation, particles). Arguments - scene (lighting_showcase, animation_showcase, particle_showcase, landscape_demo) and optionally "ab".
---

# Capture and look

Arguments: `$ARGUMENTS` (scene name, default `lighting_showcase`; `ab` for a before/after comparison).

## Rules

- Scenes, from the repo root: `Engine/Core/Assets/Scenes/Showcases/<name>.scene` for lighting_showcase,
  animation_showcase and particle_showcase; `Engine/Core/Assets/Scenes/terrain/landscape_demo.scene` (terrain, grass,
  trails, water, forests) with `--viewpoint ForestEdge` (or Vista, Trail, Cliffs).
- `capture` waits by itself until terrain, trees and textures have loaded (about a minute in landscape_demo) and fails, naming
  what is missing, when `--load-seconds` (default 300) pass. `--frames` only adds frames after that, for effects that settle.
- Use a headless editor of your own on Vulkan (DX11 compiles shaders for minutes). Never capture in the user's open
  editor: it changes their scene.

## Steps

1. **Build** in the background, also after shader edits: `cmake --build --preset devoptimized --target Editor --parallel`.
2. **Write the commands** to a file in the scratch folder, output under `.local/captures/<scene>-<label>/`:
   ```
   editor open --sandbox --new --headless --renderer Vulkan --scene <path>
   wait
   capture scene .local/captures/<scene>-<label>/scene.png --viewpoint <camera> --width 1280 --height 720 --frames 120 --yes
   play start
   play step --frames 120
   capture game .local/captures/<scene>-<label>/game.png --width 1280 --height 720 --yes
   problems --errors --fail
   editor close --discard
   ```
   `view viewpoints` lists the cameras. `play step` shows animation, particles and physics at the same moment every time;
   leave the play lines out for still content.
3. **Run** it in the background: `build/RelWithDebInfo/engine.exe run <file> --keep-going`, so that the last line still
   closes the editor after a failure. The exit code is the first failure's.
4. **Look**: open the PNGs with the Read tool and describe what you see.

## A/B (`ab`)

- Capture "before" first (build the current tree, or capture before editing; stash nothing), then "after" with the same
  file except for the label. `engine build --restart --background` builds and reopens an editor that is already open.
- `engine capture compare <before.png> <after.png> --output <difference.png>` prints the numbers and where they differ. It
  needs an open editor, so put it in the second file. Open all three images.
- Report: what changed and where, the difference numbers, and anything you could not check.

## When the editor is not enough

`GameBackendCapture` runs the game itself: for what only the game application does, scripted walks, validity checks of
all three renderers and timings. See `.claude/rules/tests.md`.

## Clean up

Delete your capture folder once the images are judged; keep "before" only while an A/B against it is pending. See
"Scratch output" in `AGENTS.md`.
