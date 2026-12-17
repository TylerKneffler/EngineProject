#pragma once

#include "Editor/Tools/Bake/CardCrowns.h"
#include "Editor/Tools/Bake/FoliageLighting.h"
#include "Editor/Tools/Bake/TreeCoverage.h"

#include <string>
#include <vector>

namespace Engine::Editor
{
class EditorState;

enum class TreeTool { Lighting, Crowns, Coverage, Cards };

struct TreeToolSettings
{
    std::vector<std::string> prefabs;       // "Assets/..."
    Bake::FoliageLightingSettings lighting;
    std::string crownTable = "Assets/Prefabs/Woodland/tree_crowns.json";
    Bake::LevelCoverageSettings coverage;
    Bake::CardCrownSettings cards;
};

// Runs one of them as the editor's AssetBake. False with the reason in error.
bool StartTreeTool(EditorState& state, TreeTool tool, const TreeToolSettings& settings, std::string& error);

// Tools > Tree tools: what a tree's or bush's prefab needs after its models
// changed, in the order to run it. The `foliage` commands do the same.
class TreeToolsWindow
{
public:
    void Open() { m_open = true; }
    void Draw(EditorState& state);

private:
    bool m_open = false, m_dryRun = false;
    char m_source[260] = "Assets/Prefabs/Woodland/Oaks";
    char m_table[260] = "Assets/Prefabs/Woodland/tree_crowns.json";
    TreeToolSettings m_settings;
    std::string m_message;
};
}
