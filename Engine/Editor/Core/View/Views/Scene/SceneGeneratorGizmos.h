#pragma once

#include "Engine/Editor/UI/IEditorUi.h"

namespace Engine::Scene { class Scene; }
namespace Engine::Components { struct LandscapeGeneratorSettings; }

namespace Engine::Editor
{
// Scene View handles for the terrain generator's features while Tools >
// Terrain generator is open (todo.md "Landscape demo" step 6): lake circles
// (centre and radius), the start with its lowland ring, the hills' rings, and
// the escarpment's line with its facing arrow and back edge. Dragging a handle
// edits the settings the window shows; the window writes them to the
// TerrainManager's generator block (undo and save go through the scene).
//
// Positions are map metres, the terrain manager's local X/Z (cell (0, 0)
// spans 0..128 m). Outlines drape over loaded cells and lie at the water level
// beyond them, so a lake kilometres away still shows.
class SceneGeneratorGizmos
{
public:
    // The window publishes the settings it edits each frame while it is open
    // and idle; null hides the gizmos. A publication not renewed for a few
    // frames lapses, so a closed window leaves nothing behind.
    static void Publish(Engine::Scene::Scene* scene, Engine::Components::LandscapeGeneratorSettings* settings);

    struct Result
    {
        bool consumedClick = false;  // the click went to a handle (no selection)
        bool editing = false;        // a handle is being dragged
    };
    // Draws the features over the viewport and drags the handle under the
    // mouse. The scene must be the one published.
    static Result Draw(Engine::Scene::Scene& scene, const EditorUiViewportInput& input);
};
}
