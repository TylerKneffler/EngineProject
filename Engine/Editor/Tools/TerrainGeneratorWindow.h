#pragma once
#include "Core/Components/Terrain/Editing/LandscapeGenerator.h"

#include <cstdint>
#include <string>

namespace Engine::Editor
{
class EditorState;

// Tools > Terrain generator: regenerates the map's base heights
// (LandscapeGenerator.h: size, relief, seed, erosion, water level, features)
// for the open scene's terrain (its TerrainManager's heightArchive), re-seats
// what stands on it, and reloads.
//
// The settings, features included (lakes, start, hills, escarpment), are the
// TerrainManager's generator block, saved with the scene: the window opens
// with the map's own values, edits go into the block as scene edits (undo,
// save), and the Scene View shows the features as handles while the window
// is open (SceneGeneratorGizmos). A scene without a block starts from the
// defaults, its archive's size and its lake plane's height.
//
// The scene is saved first; generation runs off the main thread; then the
// scene reloads from disk (never saved in between: it would write its copies
// of the old edits under the new cell data generation). A new map size is
// applied on the reloaded scene (the manager's procedural cells; the archive
// carries the extent), saved, and reloaded once more.
class TerrainGeneratorWindow
{
public:
    void Open(EditorState& state);
    // Every frame.
    void Draw(EditorState& state);

private:
    void Prefill(EditorState& state);
    // Keeps m_settings and the scene's generator block in step (edits out,
    // undo and reloads in).
    void SyncWithScene(EditorState& state);
    void DrawFeatures();
    // Offers to move the lake plane and the explorer's flight floor to the
    // water level (never done without the click).
    void DrawWaterOffer(EditorState& state);
    void Start(EditorState& state);

    bool m_open = false;
    uint64_t m_shownRun = 0;        // the last finished one this window has taken in
    Engine::Components::LandscapeGeneratorSettings m_settings;
    // What the scene's block holds as far as the window knows; m_fromBlock:
    // it came from (or went to) the block.
    Engine::Components::LandscapeGeneratorSettings m_written;
    bool m_fromBlock = false;
    const void* m_manager = nullptr;          // the TerrainManager prefilled from
    float m_keptWater = 1e30f, m_keptLake = 1e30f;   // "Keep" on the water offer
    Engine::Components::LandscapeGeneratorPaths m_paths;
    std::string m_status;
};
}
