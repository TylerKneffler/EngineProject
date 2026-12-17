#pragma once

#include <string>

namespace Engine::Scene { class Scene; }

namespace Engine::Editor::TerrainSnapshots
{
    // A terrain keeps its cells' edits in files of their own, written with every snapshot the
    // editor takes of the scene. Both functions work on snapshots of this scene.

    // Undo and redo. When the snapshots differ only in which object files their terrains list
    // (a moved, added or removed placement), puts just those back and returns true: the scene,
    // its streamed cells and the selection stay. False: nothing done, load the snapshot.
    bool RestoreObjects(Engine::Scene::Scene& scene, const std::string& current, const std::string& target);

    // The scene's unsaved changes are dropped, and the scene with them: puts the terrains'
    // files back as they were with the saved snapshot. The terrains are left unloaded.
    void DiscardFiles(Engine::Scene::Scene& scene, const std::string& saved);
}
