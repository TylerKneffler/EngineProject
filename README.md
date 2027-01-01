# EngineProject

A C++17 game engine with an editor for Windows x64. It includes scene editing and serialization, C++ gameplay scripts, physics, audio, animation, and DirectX 11, DirectX 12, Vulkan and WebGPU renderers. Games export to Windows, Linux, Web and Android ([build targets](#build-targets)). The editor can run the bundled Engine Sandbox or create a separate game project.

Skeletal animations are saved as individual `.anim` assets. A `.rig` records the skeleton and paths to the animations it can use; prefabs choose the active clip through `AnimationManager`. Double-click an animation asset, or select it and choose **Open Animation Editor**, to edit it with its preview rig. In the Animation Editor, use **Add to rig** to reference a compatible animation asset from another rig. Animation assets include a lightweight base skeleton without mesh weights for standalone asset previews.

A `ControlRig` component gives a character animator controls, saved with its prefab. Its controls come from **control sets**, and both the Animation Editor's **Control rig** panel and the component offer only those that fit the model: *Add Face* makes a floating board beside the head (brows, lids, gaze, mouth, visemes) from the model's morphs and eye and jaw bones, *Add Human Body* puts a shape on each main bone of a human, *Add Tail* makes a handle for a tail. Drag the shapes in the view, on the flat board in the panel, or use the sliders; auto key or the diamonds key them into the clip. Every parameter, panel, shape and driver can be changed under **Set up control rig**: a driver turns a parameter into a morph weight, a bone offset or an IK switch through a curve, and *Only with* limits it to a second parameter for combination shapes. Scripts set the same parameters with `ControlRig::SetValue`. `engine help animation controls` lists the commands.

What else a control rig does in the Animation Editor:

- **Add Human Hands** adds a board beside each hand: one slider curls each finger, one all of them, one spreads them.
- **Key easing:** keys are Linear, Smooth, Flat, Hold or Free (slopes of their own). **Curves** shows a parameter's or bone's keys with handles to drag. `engine animation key-ease Smooth --controls Jaw`.
- **Copy and paste** of control keys, also to the other side (`engine animation key-copy --mirror`).
- **Expressions** are named sets of parameters (smile, angry) saved on the rig: blend one in, mirror it, key it.
- **A bone's angle can be a driver's input**, for elbow and shoulder shapes that come in with the pose.
- **Bake controls** turns the clip's control keys into bone, morph and IK switch keys, which play without the control rig.
- **Lip sync** keys the mouth from a sound file by the sound of the voice; it does not read words. `engine animation lip-sync hello.wav`.
- **Face capture** listens to a phone (Live Link Face, iFacialMocap or an app that sends VMC), shows the face on the rig and records it into the clip, or reads a Live Link Face `.csv`. `engine animation face-capture`.

In the Scene View, a selected character shows its controls where it stands, outside Play too. Dragging one sets the parameters' own values, which the scene saves; clips play over them. **Character controls** in the view's overlay menu (`engine view display --no-control-rigs`) hides them. `engine animation scene-controls Hero "Smile=0.5"` sets them from the terminal.

**Control sets** (`.controlset`, JSON) hold what only some rigs have, so nothing about faces, hands or tails is compiled into the component. The engine's are in `Assets/ControlSets`: Face, Human Hands, Human Body, Quadruped Body, All Bones, Morph Sliders, Tail. A project adds its own in a `ControlSets` folder of its assets; one with the same file name takes the engine's place. `engine animation controls-build` lists the sets and says which fit, `engine animation controls-build Face Tail` adds some.

- The easy way to make one: set up the controls of one model by hand, then **Save as Control Set** on the component, or `engine animation controls-save "Dragon Wings"`. Models with bones and morphs of the same names are then offered it. Parts whose bones and morphs a model lacks are left out.
- By hand, a file has a `name`, a `help` text, `missing` (said when nothing is found), `panels` and `controls` as the component has them, and what to look for:
  - `parameters`: morph names for `up`, `down` or `both` ways, for each side with `sides`, and a bone to `turn` when there is no morph.
  - `bones`: a shape on each named bone, or on `each` bone.
  - `chains`: bones that follow each other, as fingers or a tail, that turn together.
  - `others`: the panel for sliders of all morphs that nothing else has taken.
  - `without`: components that bring such controls themselves; a model with one is not offered the set.
  - `type`: the rig types the set is for (`"Humanoid"`, `"Quadruped"`, or a list); without it, any.
- Bones are given by name, with `*` for any text (`*tail*`), or by the part of the body they are (`@head`, `@eye.L`, `@frontfoot.R`). `.L` and `.R` are the sides. Which parts there are depends on the rig type.

**Rig types** say what kind of body a rig is. The **Rig type** under **Rig details** in the Animation Editor is saved with the rig: *Automatic* goes by the bones, the others settle it by hand. Below it, **Body parts** lists which bone was found for which part; a click selects it. `engine animation rig-type` shows the same, `engine animation rig-type Quadruped` sets it.

- *Humanoid* and *Other* are built in. Only humanoids show **Humanoid animation mapping** and take motions of other rigs by body part. Between two animals, motions go by bone name only.
- All other types are files (`.rigtype`, JSON) in a folder `RigTypes` of the engine's or a project's assets, with the same rule about equal file names as control sets. The engine has Quadruped, for animals on four legs. A new or changed file counts at once.
- What a file holds: a `name`, a `help` text, and what a rig must have to be of the type: `feet`, the number that stand on the ground (always in pairs; 6 for an insect, 0 for a snake), and `parts` that are `needed`. If several types fit, the one that asks for most is taken. A person is looked for before any of them.
- Each entry of `parts` has a `name` ("Front Foot" is `@frontfoot` in a control set) and says where it is, tried in this order:
  - `between`: the bone a pair of legs hangs from; pairs count from the front, 1 is the foremost.
  - `leg` and `bone`: of which pair, and which bone from the body down (1, 2, …) or `"foot"`, the one that comes down to the ground. `names` go before the number; bones in `skip` are not counted, as shoulder blades.
  - `names`: patterns as in control sets, for each side with `sides`, without those in `skip`.
- Legs are found by where the bones are when the mesh was bound to them, not by their names, so it works for any naming and in any pose.

**Characters made of drawn layers** (2.5D, as VTuber models are) take the same controls, clips and Animation Editor. Put a `Sprite` for each layer below one object, named by what it shows (Face, Eye White L, Pupil L, Brow L, Nose, Mouth, Hair Front, Hair Back, Body; the head's parts below an object named Head), add a `LayeredCharacter` component to that object and press **Build Rig**, or run `engine sprite rig Hero`. L is the side that is on the right in the picture. A layer whose own name says nothing (Strand 2) goes by its group's (Hair). Each layer gets a `SpriteWarp`, a grid that bends the picture, and the board gets a pad that turns the head (Angle X and Y), its tilt, gaze, lids, brows, mouth, hair and breath. *Parts* of the component says how far each layer stands off the face, and which lie behind the head; **Rebuild Head Turn** makes the turn again after a change. To correct a shape by hand, select the layer and tick **Edit warp** in the Scene View. Save the character as a prefab to animate it in the Animation Editor.

**Layered drawings (`.psd`, `.psb`)** import as such a character: `engine import asset Hero.psd`, or **Import Asset** in the editor. Each layer becomes a sprite where it was drawn, in the same order; groups become objects, clipping masks stay clipping masks, layer masks and opacity are applied, and hidden layers come in switched off. All common blend modes are kept; the import says which layers use another one. Layers get names of their own, as clips and controls find them by name. Tick **Rig as a character** (`--options "--rig"`) to have it rigged at once. Layer effects and adjustment layers are not pixels: merge them in the drawing program first. Files need 8 or 16 bits a channel, in RGB or gray.

**Import Again**, on such a prefab in the Properties panel, takes over what you have changed in the drawing since: `engine import again Hero/Hero.prefab`, or with another file after it. The rig, clips and whatever you changed in the prefab stay. New layers get a bone, a warp and their place in the turning head; a layer that is gone is switched off, not deleted, as clips may use it. Layers are known by their name and groups, a renamed one by its number in the file. Close the prefab's own editors first.

**Blend modes**: *Blend* of a `Sprite` or `Tilemap` is Alpha, Additive, Multiply, Premultiplied, or one of Screen, Overlay, Soft Light, Hard Light, Darken, Lighten, Color Dodge, Color Burn and Difference, computed as drawing programs do. Those from Screen on read the picture below them, which is copied for every such sprite (once for a whole tilemap), so use them for a few layers and not for hundreds.

`Assets/Scenes/Showcases/layered_sprites_showcase.scene` shows masks, blend modes and a rigged character side by side, with labels. Its drawing, `Assets/Textures/Sprites/Layered/Pip.psd`, is there to try the import with.

**Clipping masks**: a `Sprite` with *Clip To* set shows only where another object's sprites are, those below it included; *Invert Clip* shows it only outside of them. A mask can bend, be clipped itself, and be invisible (Alpha 0). `engine sprite clip "Iris L" --to "Eye White L"` sets one, `engine sprite clip Hero` lists all.

When the character is rigged, irises, pupils and sparkles are clipped to the white of their eye. If the drawing has an upper and a lower lip and something behind them (teeth, tongue, inside of the mouth), the lips open and close over it. **Group Head** (`--head`) first puts the parts of the head below one object, which the tilt control needs.

**Characters rigged in Blender keep their own controls.** `.fbx` and `.gltf`/`.glb` files hold bones, skin, shape keys and baked motion, but no control shapes, constraints, drivers or bone properties. This script writes the model and, beside it, a `.controlrig` file with those (or open it in Blender's Text Editor and run it):

```
blender -b Hero.blend --python tools/blender/export_control_rig.py -- --out Hero.glb
```

- Import `Hero.glb` or `Hero.fbx` as usual with the `.controlrig` file beside it. The character gets a `ControlRig` with the same control names, shapes, colors and locks. Bone collections are panels, and bone properties such as `IK_FK` are parameters. For a character that was imported with all its bones, use **Control rig > Build from rig file** or `engine animation controls-build --file Hero.controlrig`.
- Moving a control runs the rig's own constraints, IK and drivers, in the editor and in Play. Drag a shape to move its control, or to turn it with the Rotate action or when it cannot move; auto key records it. Bones without shapes are drawn as outlines to drag.
- Blender's actions come in twice: baked as the model's own clips, and as "Walk (controls)" with the keys on the controls. Actions that the rig plays itself, through Action constraints, are parts of the rig and not clips (an FBX file still has them). Only clips that move the controls run the rig; **Clip moves the rig's controls** switches that for a clip, and *Use the rig* on the component for the character. **Bake controls** turns such a clip into one that plays without the rig.
- With squash and stretch, bones skew, which model files cannot hold. The import measures what a clip lost by that and then bakes its bones again from the rig, with the skew as keys of its own; the import message names the clip and how far off it was.
- Bendy bones bend the mesh: the script gives each of their segments a bone in the model (`DEF-spine.bend.3`), and splits the skin weights between them. The `.blend` file is not changed. Keys on a bone's own curve values become sliders of the bone, such as *Curve In X*.
- Shrinkwrap constraints work: the `.controlrig` file then holds the target mesh, which moves with its bones. What bends that mesh otherwise (its shape keys, or a driver on one of its modifiers) stays as it was at the export. The rig takes longer while such a constraint is on: 4 to 10 ms a pose instead of 1 ms for a character with 82 of them.
- Left out: drivers that read something outside the armature. The import and the Console list what a file has that the engine leaves out.
- glTF: Blender's own exporter loses parts of a mesh that has several materials and tiled (UDIM) images; the script warns, and FBX keeps them. Modifiers before the armature, such as Mirror, are applied; those after it (Subdivision) are not in a glTF file.
- Checked with characters made with Rigify, Auto-Rig Pro and CloudRig.

Without the `.controlrig` file the rig's own controls do not come along; build new ones as above. Rigify then keeps its deform bones (`DEF-`) in pieces that only constraints hold together. The importers connect them: shoulders to the chest, arms to the shoulders, legs to the hips, the face to the head and the lower lip to the jaw, with keys worked out again so that clips look the same. Then turning the chest takes the arms along, and the control builder uses these bones and passes over Rigify's helpers. For such an export use **Only Deform Bones** and, for FBX, no **Add Leaf Bones**. A character imported earlier has to be imported again for this.

Imported motion keeps only the keys it needs. VMD curves are sampled up to 120 times a second and FBX files without a mesh 60 times; a key on the line between its neighbours is then removed, and the file's own key times are kept first. The import dialog of `.fbx` and `.vmd` files sets the errors or keeps every key (`engine import asset walk.fbx --options "--keep-all-keys"`, `--rotation-error=0.1`). For a clip that is already imported, use **Key editing > Reduce Keys** in the Animation Editor or `engine animation reduce-keys`; undo brings the keys back.


## Start with a packaged build

1. Download the [Windows x64 ZIP (v1.0.0)](ReleaseBuilds/EngineProject-v1.0.0-windows-x64.zip?raw=1). It is from November 2026: much of what this page describes is newer and needs a build from source.
2. Extract the ZIP and keep the complete `v1.0.0` folder together.
3. Run `Editor.exe` inside that folder.

The packaged editor needs no compiler or CMake. DirectX 11 is the default. You can choose DirectX 12 or Vulkan in **File > Project Preferences > Rendering**; Vulkan needs a supported GPU and driver. The folder also contains `Game.exe` for the standalone sandbox. To build C++ project scripts, install the development tools below.

## Build from source

Requirements: Windows 10 or 11, Visual Studio 2022 with **Desktop development with C++** (including the Windows SDK), CMake 3.20+, Git, and network access for the first CMake configure. CMake downloads the third-party sources listed below.

```powershell
git clone https://github.com/TylerKneffler/EngineProject.git
cd EngineProject
cmake --preset debug
cmake --build --preset devoptimized --target Editor --parallel
.\build\RelWithDebInfo\Editor.exe
```

Opening the editor from the repository starts **Engine Sandbox** with `Engine/Core/Assets`. Use F5 to play the current scene. To open the Project Hub, choose **File > Project Hub** or run:

```powershell
.\build\RelWithDebInfo\Editor.exe --project-hub
```

The Project Hub creates or opens a project and provides a shortcut in each generated project folder. That folder owns its `Assets/` content and `.proj` file. From a generated project folder, you can also build and run manually:

```powershell
cmake --preset debug
cmake --build --preset devoptimized --target Editor --parallel
cmake --build --preset devoptimized --target Game --parallel
.\build\Debug\RelWithDebInfo\Editor.exe
.\build\Debug\RelWithDebInfo\Game.exe
```

### Projects in their own repositories

A larger project keeps its own git repository, named `EngineProject-<Name>`, and uses a checkout of this engine. EngineProject-LandscapeCity, EngineProject-NonEuclidean, EngineProject-MMD, EngineProject-CardGame and EngineProject-FPS are set up this way (checked out beside this repository):

| Path | What |
| --- | --- |
| `<Name>.proj`, `CMakeLists.txt`, `CMakePresets.json` | Project settings and build; `CMakeLists.txt` adds the engine with `add_subdirectory` |
| `Assets/` | The project's content and scripts. `Assets/...` paths resolve from the project first, then from the engine's `Engine/Core/Assets` |
| `Engine/` | Engine overlay, with the same layout as this repository's `Engine/` folder |
| `Engine/overrides.json` | The engine commit and hash of every engine file the overlay replaces |

`<EngineDirectory>` in `<Name>.proj` says where the engine is, relative to the project or absolute. The projects above use `../EngineProject`, so they share one engine checkout, and an engine change reaches each of them at its next build. When the folder is missing, configure stops with the `git clone` command (`<EngineRepository>`) and the engine commit the project was last tested with (`<EngineCommit>`).

`<Libraries>` says where the third-party libraries' sources come from (Project Preferences > Paths, or `engine settings set project.Libraries`): `Engine` (default, also without the element) uses the engine checkout's downloads in `build/_deps`, `Project` downloads a copy into the project's own build folder, and a folder path shares one between the projects that name it. Configure the engine once (`cmake --preset debug`) so that there is something to share; a library whose version does not match is downloaded for the project. Only sources are shared: every project compiles them itself. A change applies at the next build, which compiles everything again.

Overlay rules:
- A file under the project's `Engine/` that has the same path as an engine file replaces it in the build. Any other file is added to the engine targets.
- Includes in the engine and in overlays are rooted at `Engine/` (`"Core/Scene/Scene.h"`), so a replaced header is found first. `tools/normalize_engine_includes.py --check` finds sibling includes that would bypass an override.
- Shader files are merged into `build/MergedShaders` over the engine's shaders at configure time and before each shader build.
- Material shaders in a project's `Assets/` include engine shaders by a path from the shader root (`#include "Object/Object.hlsl"`) and engine material shaders by a path from the engine's asset root (`#include "Shaders/Foliage.hlsl"`), never by a relative path into the engine's folders.
- `pch.h` and `Core/Renderers/GpuFailureHook.h` cannot be replaced.

Extension points, so that a project rarely has to replace an engine file:
- Runtime features register in the project's `Core/ProjectEngineExtensions.cpp` (it replaces the engine's empty one): component types with `RegisterComponentType`, geometry prepared each frame with `EngineExtensions::RegisterContentPreparer` (`Core/EngineExtensions.h`), and objects streamed with the terrain's cells with `TerrainCellContent::Register` (`Core/Components/Terrain/TerrainCellContent.h`). A script registers its component type from its own `.cpp`.
- `EngineExtensions` also takes a project's scene settings (`RegisterSceneSetting`: saved with the scene and shown in its properties), shaders drawn as foliage (`RegisterFoliageShader`) and data that bends vertices near moving bodies (`SetVertexBendSource`, `Core/Rendering/VertexBendData.h`).
- Ground drawn and carved into the terrain (trails, roads) implements `TerrainGroundOverlay` (`Core/Components/Terrain/TerrainGroundOverlay.h`); its shading replaces `Core/Shaders/Object/ObjectGroundOverlay.hlsli`.
- Instances generated by a compute shader (grass blades) implement `GpuInstanceGenerator` (`Core/Rendering/Instancing/GpuInstanceGenerator.h`) and are set on a `Mesh`.
- Scene View tools, Create menu entries and paths that join each other register through `Editor/Core/EditorExtensions.h`, from the project's `Editor/ProjectEditorExtensions.cpp`.
- Import formats and motion retargeters register through `Editor/Core/Importers/ImportExtensions.h`, from the same file. The engine registers FBX (`AnimationKeySettings.cpp`), PMX and VMD (`MmdImportFormats.cpp`) itself.
- Terminal commands register with `RegisterEditorCommand` (`Editor/Commands/EditorCommandContext.h`), from the same file; one with an engine command's name replaces it.
- Extra Vulkan compute shaders go in the CMake list `ENGINE_PROJECT_VULKAN_COMPUTE_SHADERS`.

Asset features are self-contained feature code among the engine's assets: `Engine/Core/Assets/Grass` (ground cover, GPU grass blades, vegetation bending) and `Engine/Core/Assets/Trails` (trails carved into the terrain, road paint and junction shapes; `Grass` needs it). `Scenes/terrain/landscape_demo.scene` uses both.
- The engine's own build compiles all of them. A project names the ones it wants before adding the engine: `set(ENGINE_PROJECT_ASSET_FEATURES Grass Trails)`.
- A feature folder holds its sources, a `feature.cmake` (it may add compute shaders) and, in `EngineShaders/`, files merged over `Engine/Core/Shaders`. The project's own shaders win over a feature's.
- Scenes are opened from the project's own `Assets/`; only the files a scene names fall back to the engine's.
- The Project Hub copies the engine's assets into a new project, except the entries in `Engine/Core/Assets/not_in_new_projects.txt` (the landscape demo's content and these features).

`tools/engine_override.py` manages the overlay:
- `add <path>` copies an engine file into the overlay and records it.
- `status` lists overrides whose engine original changed since they were recorded. Configure prints the same warning.
- `merge <path>` merges the engine's change into the override.
- `refresh` re-records the hashes.

`tools/project_asset_paths.py` rewrites engine-rooted asset paths (`Engine/Core/Assets/...`) in content that moved into a project to portable `Assets/...` paths.

Executables of a project build land in `build/<config>/`, as in an engine build, or in `build/Debug/<config>/` with the presets of a generated project.

### Control the editor from a terminal

`engine.exe`, built beside `Editor.exe`, runs commands in an open editor. In the editor's Terminal panel it is found as `engine`.

```
engine editor open --scene Assets/Scenes/level.scene
engine scene open landscape_demo --save
engine play start
engine play step --frames 60 --keys W
engine component set "Directional Light" Light.intensity 2
engine capture scene before.png
engine edit undo
engine settings set scene.ambientColor 0.1,0.1,0.15
engine problems --errors
engine log --follow
```

- `engine help` lists the commands, `engine help scene open` explains one. The groups are `status`, `log`, `problems`, `wait`, `history`, `scene`, `edit`, `object`, `component`, `prefab`, `asset`, `material`, `view`, `capture`, `preview`, `play`, `build`, `settings`, `editor` and `hub`; for tools `job`, `import`, `lighting`, `landscape`, `impostor`, `foliage`, `tool`, `export` and `perf`; for detailed editing `terrain`, `path`, `decal`, `animation`, `mesh` and `skeleton`; for the window itself `ui` and `layout`.
- Edits to the scene are undone like any other edit; `engine edit history` lists them and `engine scene changes` shows what differs from the saved file. Commands that change files (`asset`, `material`, `prefab apply`) have no undo.
- Project components add buttons with `GetActions()`; each is also `engine component run <object> <component> <action>`.
- Long work (imports, bakes, exports) runs as a job: `engine job list` shows it, `engine job wait` and `engine job cancel` act on it.
- `--headless` runs a command without an open editor, for example `engine landscape settings --headless`. `engine help --json` marks the commands that need a window (`needsWindow`).
- `engine ui` uses the editor as a person does, by label: `engine ui menu Tools "Mesh boolean..."`, `engine ui tree Properties`, `engine ui set Properties Enabled off`, `engine ui screenshot`. Prefer a command that does the work itself where there is one.
- `engine run checks.txt` runs a file of commands, one a line (`#` starts a comment), and stops at the first that fails. With `--headless` one unseen editor runs them all; `engine run -` reads what is piped in.
- `engine build --restart` is for changes to the engine: it closes the editor, builds it and opens it again with the same scene. If the build fails, the old editor opens again. Scene scripts need no restart.
- A command waits until its work is done. `--no-wait` returns at once, `--timeout <seconds>` gives up, `--json` prints data for scripts.
- In the Scene View the mouse wheel zooms toward the focus point, in smaller steps the nearer it is. **Alt + wheel** flies straight ahead at a constant speed, the same distance for every step; set it under **Fly step (m)** in the toolbar's Scene View visuals menu or with `engine view fly --step 0.5`. `engine view fly 10` flies from a terminal, `engine ui wheel landscape_demo.scene --by 10 --alt` turns the wheel as the mouse would.
- A red dot shows where a command clicks or drags the mouse, such as `engine view pick` or `engine play input --pointer 0.5,0.5 --click`. Your own cursor does not move, and captures do not show the dot. Turn it off in **File > Project Preferences > Editor**.
- Commands that would lose unsaved changes stop unless you add `--save` or `--discard`; ones that overwrite a file need `--yes`.
- With several editors open, `engine editor list` shows them and `--instance <process id or project>` picks one. Inside a project folder its editor is used.
- Exit codes: 0 done, 1 failed, 2 wrong usage, 3 no editor, 4 timed out.
- Only programs of your own Windows user on this computer can connect. Turn it off in **File > Project Preferences > Editor**; `ENGINE_EDITOR_COMMANDS=0` or `1` overrides that for a run.

### Edit and debug scripts in VS Code

With VS Code and its Microsoft C/C++ extension installed, click **Code Editor** in the editor's top menu row to open the active project folder as a VS Code workspace. It also opens the last code file worked on in that workspace, including scripts outside Assets when the VS Code bridge is installed. If there is no remembered file or it was removed, it opens `.vscode/launch.json`. Double-click a code file in the Assets panel to open it and remember it for the shortcut. For manual debugging, set a breakpoint in the script, then select **Debug x64** (engine workspace) or **Debug <project name> Editor** (generated project) and press VS Code **F5**. In the running editor, press **F5** to play the scene and reach the breakpoint. VS Code pauses there; use **F10** to step over, **F11** to step into, **Shift+F11** to step out, and **F5** to continue. Without the auto attach bridge, the editor's Play button alone does not attach a debugger.

For automatic attach, run the VS Code task **Engine: Install VS Code Auto Attach** once, then reopen the VS Code workspace. On editor startup, the editor opens that workspace and requests a debugger attach. Every Play requests attach again if needed and waits up to four seconds before running scene `Start()`, so breakpoints in `Start()` can bind. If VS Code is unavailable, Play continues after the wait. The bridge uses a local VSIX package from `Engine/Editor/VSCodeBridge`; it does not publish anything.

For an editor already running, select **Attach to Editor** or **Attach to <project name> Editor**, press VS Code **F5**, and choose that `Editor.exe` process. Save script changes and return focus to the editor to trigger hot reload. Wait for **Scripts compiled and loaded** in the Console before pressing Play; breakpoints in the rebuilt script DLL bind when the new module loads. The `devoptimized` build steps through source lines as a Debug build does (C++ Dynamic Debugging, Visual Studio 2022 17.14 or newer).

Set `-DENGINE_ENABLE_VULKAN=OFF` on the configure command if you only need DirectX. `-DENGINE_ENABLE_DX12=OFF` and `-DENGINE_ENABLE_DX11=OFF` leave the DirectX renderers out of `Game`; the editor needs both. Build output and startup diagnostics are written to `project-build.log` and `editor-startup.log` in the project folder.

### Build targets

**File > Project Preferences > Build Targets** exports the game. Choose the system, which renderers the game contains and which it tries first, and its graphics profile, then **Export Game**. The result is in `Export/<target>` of the project; the build log is `export-build.log`. The settings are saved in the project file (`<BuildTargets>`), and a renderer that is not chosen is not compiled into the exported game.

Windows, Linux, Web and Android work today. iOS and macOS are listed with the renderers they will have, and can be exported once the engine builds for them (`.md/todo.md`).

In a terminal: `engine target list`, `engine export game --target Windows --yes`, `engine target run Windows`, and `engine settings set project.BuildTargets.Windows.Renderers "Vulkan;DirectX12" --save`.

**Window and Input** on the same page chooses what opens the game's window and reads keyboard, mouse, touch and controllers: `Win32` (default) or `SDL3` for Windows, `SDL3` for every other system. A Windows game without SDL3 does not contain it. In a terminal: `engine settings set project.BuildTargets.Windows.Window SDL3 --save`; `ENGINE_GAME_WINDOW=SDL3` or `Win32` overrides it for a run. The editor always uses Win32.

**Icon** is a square picture in the project folder (best 512 x 512 or larger); the export makes the sizes each system wants: the icon of the `.exe` on Windows, the tab's on the web. **App ID** (`com.mystudio.mygame`) and **Orientation** are for the phones. In a terminal: `engine settings set project.BuildTargets.Web.Icon Assets/Startup/Icon.png --save`.

A game with DirectX comes with its shaders compiled (`CompiledShaders/`), so a player's first start takes as long as the others.

**Linux** games are built by a Linux on this PC (WSL2): `wsl --install Ubuntu-24.04` once in a terminal, then `engine target setup Linux --yes` installs the compilers in it, and `engine target check Linux` says whether something is missing. Exporting works as for Windows; beside `Export/Linux` it writes `Export/<project>-Linux.tar.gz` for players, which keeps the mark that the game may be started. **Run Exported Game** opens it in a window on this desktop, slower than on a real Linux PC. `tools/build_linux.sh` is what builds; on a Linux computer it runs by hand (`--project <folder> --out <folder>`). Players need a graphics driver with Vulkan 1.3 and a system no older than the one that built it (glibc 2.39 with Ubuntu 24.04).

**Web** games run in the browser, drawn with WebGPU, and need a browser that has it (Chrome and Edge do; the page says so in others). They are built in WSL2 too: `engine target setup Web --yes` installs Emscripten there (about 2 GB), `tools/build_web.sh` builds. `Export/Web` is a folder for a web host: the page, the program and one file with all assets. **Run Exported Game** serves it to the default browser on this computer, until the editor closes; without the editor `python tools/serve_web.py <folder> --open` does. The game uses threads, which a browser allows only when the server sends two headers (`_headers` has them for hosts that read it); on other hosts the page adds them itself, after one reload. It needs `https`. Saved games stay in the player's browser, per address. A `Web` folder in the project adds files to the page or replaces its own (`Engine/Game/Web`: `index.html`, `isolation.js`). Arguments for the game go into the address: `?arg=--scene&arg=Assets/Scenes/Test.scene`.

A Windows or Linux game can be drawn with WebGPU as well (choose it among the target's renderers), to see on the desktop what a browser will show.

An exported game started without all its files names the missing part (project file, assets, first scene, shaders) and stops.

**Android** games are built in WSL2 as well: `engine target setup Android --yes` installs Java and Google's Android SDK and NDK there (3 GB; using them means accepting [their licence](https://developer.android.com/studio/terms)), Android Studio is not needed. `Export/Android/<project>.apk` holds the game for phones (64-bit ARM) and for the emulator and Chromebooks (x86_64); it needs Android 10 and Vulkan 1.1. The first start unpacks the assets into the app's own folder. A finger is the left mouse button, the back button is Escape, and sound and game time stop while the game is put aside. **Run Exported Game** installs and starts it on a phone that `adb` knows, else in the emulator (`engine target setup Android --emulator --yes`, 5 GB). The emulator draws on the processor, so it says nothing about speed. A phone on a USB cable is not visible in WSL2; use wireless debugging (`adb pair`, `adb connect` in WSL2; `adb` is in `~/.cache/engine-builds/android/platform-tools`). `adb logcat -s Game` shows the game's output.

The app is a test build until you give it a key of your own: a file `%LOCALAPPDATA%\Engine\AndroidSigning\<app id>.txt` with the lines `keystore=`, `alias=` and `password=` (`keytool -genkeypair` makes a keystore). Keep the keystore safe and out of git: without it nobody can publish an update. Google Play wants an `.aab`, which the export does not make yet; other shops and phones take the `.apk`. A test build also takes arguments and environment variables (`tools/build_android.sh --run <app> <app id> ENGINE_PERF_OVERLAY=1`). An `Android` folder in the project adds resources (`res`) and Java files, or replaces `AndroidManifest.xml` (`Engine/Game/Android`).

Linux, Web and Android tell `Assets/Sun.png` and `Assets/sun.png` apart. `engine asset check-paths` lists asset paths written in other upper or lower case than their files, `--fix` corrects them; every export checks too.

### Faster incremental builds

Keep the same `build` directory between builds (Debug, RelWithDebInfo and Release share it); CMake and MSBuild reuse unchanged objects and downloaded dependencies. Build only the executable you need, for example `cmake --build --preset devoptimized --target Editor --parallel`. Building `Editor` also builds its `ProjectScripts` dependency. A build without `--target` compiles the other applications too.

The engine, editor, game, and script targets use MSVC `/MP` to compile source files concurrently within each target. `--parallel` additionally runs independent targets concurrently. If a full build exhausts memory, limit target concurrency with `--parallel 2`.

## Engine graphs and game loop

### Startup appearance and Windows icons

Editor and Game show a native splash while their renderer, interface, and startup
scene initialize. The splash has a background, a dark text overlay, and a
progress bar that advances as startup stages finish. Without artwork it uses a
blue gradient. To customize the backgrounds, add these optional PNG files:

```text
Assets/Startup/Editor.png
Assets/Startup/Game.png
```

For the bundled Engine Sandbox, place them under `Engine/Core/Assets/Startup/`.
The images are stretched to the 640 × 360 splash canvas. The colors, overlay,
text, and progress bar are drawn in `Engine/Core/Startup/StartupSplash.cpp`.

The game's splash (Windows) has settings in **File > Project Preferences > Rendering**, saved in
the project file as `<StartupSplash>`; in a terminal `engine settings set project.StartupSplash.FillWindow true --save`:

- `Details` (default on): the dark panel with name and status. Off: only the picture and a thin bar.
- `FillWindow` (default off): as large as the game's picture and where its window will open, so that the
  game appears in place. The picture then fills it and is cut at the edges; pixel art stays sharp at a
  whole multiple of its size.
- `BarColor`, `BarBackColor`: the progress bar, as `#5fbced`.
- `FadeSeconds` (default 0): it fades out over the running game, which already gets all input.
- `WaitSeconds` (default 0): how long at most it stays until the scene is ready for play, with the game's
  window hidden behind it: what the scene's components wait for (`Component::IsReadyForPlay`, which a script
  can override) and its textures. Needs the scene's *Wait for world before play*. 0: until the first frame.

Set executable icons at configure time with `.ico` files (relative paths are
resolved from the top-level project directory):

```powershell
cmake --preset debug -DENGINE_EDITOR_ICON=Assets/Startup/Editor.ico -DENGINE_GAME_ICON=Assets/Startup/Game.ico
cmake --build --preset devoptimized --target Editor Game --parallel
```

The icon is embedded into each EXE and used by its native window. If an icon
path is omitted, Windows uses the default application icon. Reconfigure and
rebuild after changing an `.ico` file.

### Startup

```text
[Editor.exe / Game.exe]
          |
          v
[Load Project Settings]
          |
          v
[Create Window + Selected Renderer]
          |
          v
[Create / Load Scene]
          |
          v
[Game: Start Objects / Editor: Wait for Play]
          |
          v
[Enter Window::Run]
```

### Frame loop

```text
[Input Begin] -> [Drain Window Events] --> [Input End] -> [Apply Pending Resize]
                                                           |
                                                           v
                                               [OnUpdate: Calculate Delta Time]
                                                           |
                              +----------------------------+------------------+
                              |                                               |
                              v                                               v
                    [Game / Editor Play]                               [Editor Edit Mode]
                              |                                               |
                              v                                               v
                      [Scene::Update]                              [Editor Background Work]
                              |                                               |
                              +-----------------------+-----------------------+
                                                      |
                                                      v
                                        [Prepare and Render Frame]
                                                      |
                                                      v
                                        [Present / Wait if Editor Idle]
                                                      |
                                                      +----> back to [Input Begin]
```

The standalone game renders every frame. The editor updates the scene only in Play mode and renders when its frame is marked dirty.

### Scene update

```text
[Scene::Update(deltaTime)]
           |
           v
[Advance Scene Clock]
           |
           v
[Update Objects, Components, and Scripts]
           |
           v
[Update Scene Audio]
           |
           v
[Step Scene Physics]
           |
           v
[Flush Pending Object Changes]
```

### Render path

```text
[Prepare Scene Render Data]
           |
           v
     <Game or Editor?>
       |           |
      Game       Editor
       |           |
       v           v
[Select Camera] [Render Visible Scene / Game Panels]
       |           |
       v           v
[Render Scene] [Draw Editor UI]
       |           |
       +-----+-----+
             |
             v
     [Present Frame]
```

Core scene and component code lives in `Engine/Core/`; the editor, standalone game, and built-in demo scripts live in `Engine/Editor/`, `Engine/Game/`, and `Engine/Core/Assets/Scripts/`. See the [open work](.md/todo.md).

## Third-party libraries and includes

CMake retrieves these dependencies with `FetchContent`; their versions and options are defined in [CMakeLists.txt](CMakeLists.txt). No separate manual install is needed for the source build.

| Dependency | Used for |
| --- | --- |
| [GLM](https://github.com/g-truc/glm) | Math types and transforms |
| [pugixml](https://github.com/zeux/pugixml) | XML parsing |
| [fastgltf](https://github.com/spnda/fastgltf) and [Assimp](https://github.com/assimp/assimp) | glTF/GLB and FBX import |
| [stb_truetype](https://github.com/nothings/stb) | Reading fonts, for the text of the editor and of games |
| [stb_image](https://github.com/nothings/stb) (from Assimp), [TinyEXR](https://github.com/syoyo/tinyexr), and [KTX-Software](https://github.com/KhronosGroup/KTX-Software) | Texture decoding and KTX2/BasisU |
| [miniaudio](https://github.com/mackron/miniaudio) and its `stb_vorbis` extra | Audio playback, mixing, and decoding |
| [Box2D](https://github.com/erincatto/box2d) v3 | 2D physics (RigidBody2D, Collider2D) |
| [SDL3](https://github.com/libsdl-org/SDL) | Optional window and input of the game (`-DENGINE_ENABLE_SDL3=OFF` leaves it out) |
| [Manifold](https://github.com/elalish/manifold) | Editor mesh booleans (union, difference, intersect) |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers), [volk](https://github.com/zeux/volk), and [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler) | Optional Vulkan renderer and SPIR-V shaders |
| [Dawn and Tint](https://github.com/google/dawn) | Optional WebGPU renderer and its shaders (`cmake/WebGPU.cmake`), downloaded only when it is built |

The Windows SDK supplies Win32 and DirectX headers and libraries. The DirectX 11 and 12 renderers use those system libraries.
