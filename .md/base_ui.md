# Base UI

The editor and in-game UI of the engine, written from scratch (user request, 2026-12-29). It was called Custom while Dear
ImGui was still the default and the baseline to compare with; ImGui was removed the same day (user decision). Open work is
in `todo.md`, "Base UI".

## Another UI for the editor

Base is the only UI package. The way to add one is kept: `Editor/UI/EditorUiPackages.cpp` lists the packages. With more than
one, **File > Project Preferences > Editor > Editor UI** offers the choice (`<EditorUi>` in the project file, used from the next
start), and `engine editor open --ui <name>` takes one for a run. An unknown name, such as ImGui in an old project, starts
Base and says so in the startup log. `engine status` says which one runs.

## Parts

| Folder in `Engine` | Holds |
| --- | --- |
| `Core/UI/Gui/` | `Gui::`, what editor code calls. The names and call shapes follow Dear ImGui, with own types, passed on to the running `IGuiBackend`. |
| `Core/UI/Kit/` | The toolkit, `Engine::UiKit`. It needs the standard library, `Core/UI/Gui/` and the single-file font reader stb_truetype. |
| `Editor/UI/Shell/` | Panels, menus and toolbar, the same for every UI. |
| `Editor/UI/EditorUiPackages.cpp` | The list of UI packages. One is an `IEditorUiBackend` with an `IGuiBackend` and an `IUiAutomation` (for `engine ui`). |
| `Editor/UI/Base/Rendering/` | One small renderer each for DX11, DX12 and Vulkan, all with `Core/Shaders/UiKit/UiKit.hlsl`. |
| `Editor/UI/Base/Editor/` | The toolkit as an editor UI: window input, text input, clipboard, layout file, outside windows, automation. |

The toolkit was moved out of the editor folder on 2026-12-29 (user decision), so that games can link it.

How the toolkit draws: shapes are quads with a distance function in the pixel shader, so corners, borders and shadows
are smooth at every size. Glyphs are rasterized when first used. Each window has its own draw list, in pixels from the
top left of the editor window.

A panel dragged past the edge of the main window becomes a window of the operating system (`UiWindows`), and so do menus
that do not fit.

Floating windows can hold several panels, as tabs or beside each other: drop one panel on another floating one. The title
bar moves them all, also back into the main window. When one panel is left, it floats by itself again. In the code this is
a `DockFrame`, a dock tree of its own (`Kit/ContextDocking.cpp`), and in the layout file a `[Dock][Frame <n>]` section.

The dock layout is saved to `.local/editor/ui_layout.txt` in the project folder. Layouts from ImGui's time (`imgui.ini`) are not read.
`ENGINE_EDITOR_PROFILE_LAYOUT=<file>` names another one for a run; hidden editors never write it.

### Size

- **File > Project Preferences > Editor > Editor UI Size** (`<EditorUiScale>`, `settings set project.EditorUiScale 1.5`) goes
  from 75 to 200 % and is multiplied by the scaling of the monitor that a window is on. A window dragged to a monitor with another
  scaling changes its size when it is let go. The layout file has all sizes without scaling. The font is drawn at that size, not
  stretched.
- A fixed pixel size in editor code goes through `Gui::Px(...)`, which gives the size at the present scale. Sizes taken from
  the font, the style or the space left are scaled already.

### Themes

Graphite, Midnight and Paper are in `Kit/Theme.cpp`. All others are `.uitheme` files in `Editor/UI/Base/Themes`: lines such as
`accent = #2FA4C7` or `rowHeight = 26`, on top of the built-in theme that `base` names. A file with a built-in theme's name
replaces it until the file is deleted.

- **File > Project Preferences > Editor > Edit Theme** changes every colour and size while you watch, and saves or deletes the file.
- The same from the command line: `engine layout theme-value [name] [value]`, `theme-save [name]` and `theme-delete <name> --yes`.

### Pictures

`engine ui screenshot` asks the renderer for the finished window first (Vulkan), because Windows has no picture of a Vulkan
window that others cover. Elsewhere it asks Windows, and again if the picture has a single colour.

A new `Gui::` function must be implemented by every package: `IGuiBackend` has no default bodies except `Scale`, so
the build says what is missing.

## Compared with ImGui, before it was removed

The same 40 steps (`.local/base_ui/scenario.txt`: fields, undo, menus, drag and drop, docking, saving and loading the
layout, typing, scrolling) gave the same results on both. Pictures of both: `.local/base_ui/compare/index.html`.

| | ImGui | Base |
| --- | --- | --- |
| Everything the editor calls | yes | yes |
| Docking, tabs, saved layouts | yes | yes |
| Panels outside the main window | yes, several docked together | yes, several docked together |
| Size | stretched by Windows, blurred | drawn at each monitor's scaling and the user's own size |
| Themes | files | three built in, and files edited in Preferences |
| Smooth corners, shadows and icons at every size | no | yes |
| Too many tabs for the strip | shorten | shorten, then scroll |
| Frame in the landscape demo, same panels (2026-12-29, DX12, RTX 4090) | 9.1 ms | 9.7 ms |
| ImGui's debug windows | available, not used by the editor | no |

## In-game UI

Games have Canvas, UIText, UIButton and the other components of `Core/Components/UI`, drawn by `UIRenderer` from a
`UIDrawList` with `UI.hlsl`, `UIFont.hlsl` and `UIShape.hlsl`. Saved scenes look and behave as before.

- **UI Shape** is a component beside a UIImage, UIButton, UISlider or another drawn element: round corners (each can be switched off), a second
  tint for a gradient, a border and a shadow. Without it an element is the plain rectangle it was.
- **UI List**, **UI Dropdown** and **UI Tabs** choose one of several things. A list or drop-down goes beside a UIButton (its box) and a UIText
  (its rows' font and colour), with its rows in `items`, separated by `|`. Dragging scrolls the rows, letting go without a drag
  chooses one. An open drop-down list is over all other UI. UI Tabs goes on the parent of
  a row of buttons, and shows one child of the object named in `pages` for each. They work with the mouse and its wheel, the arrow keys and a
  gamepad (`UI/UIOptionInput.cpp`, `UIFocus`); scripts use `Select` and `AddOnSelectionChanged`.
- A parent with a UI Shape that clips its children (**Clip Children** or a UI Scroll View) clips them to its round corners, texts included. With several
  such parents, only the nearest one's corners count. Clicks go by the rectangle.
- What covers what: the canvas's **Sorting Order**, then **Z Order**. A widget with a Z Order raises all its children and texts with it
  (below 0: puts them behind), and a child's Z Order counts only inside its parent. So a popup needs one Z Order, on its top object. Without one, a
  canvas is drawn as before: images, then buttons, then texts. The pointer goes by the same order (`UILayout`, `UiLayerTests`).
- Text is UTF-8. A letter that the element's font lacks comes from the fonts of Windows, and languages without spaces wrap between
  letters (`Core/UI/UITextFlow`).
- `Scenes/Showcases/ui_shapes.scene` and `ui_options.scene` show all of it. `engine gameui status` lists the shapes and what is wrong with them.

## Checking it

- `UiKitTests` runs the toolkit without a window or a graphics device, and draws a picture in software.
- `UiWindowTests` opens real windows and sends them the messages of a mouse, a keyboard and an input method: dragging a tab out and
  back, menus in windows of their own, typing Japanese and emoji. It takes no focus.
- `.local/base_ui/uicheck.sh <tag> [renderer]` records what a hidden editor draws; `uilook.sh` runs the lines in
  `STEPS` in a background window and takes pictures.
