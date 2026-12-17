#pragma once

#include <string>
#include <vector>

// What trees cover, measured from their meshes as they are drawn.
namespace Engine::Editor::Bake
{
class Context;

// The crown radius (the horizontal distance from the trunk's axis that 95 % of
// the leaf vertices are within) and the area the tree covers seen from straight
// above, from LOD0 at scale 1, into the table TerrainManager::canopyCrownTable
// names: the far terrain draws its canopy from it. Trees the table has and these
// prefabs do not stay in it. A tree's key is its path below the table's folder,
// without the extension. Returns the summary.
std::string MeasureTreeCrowns(Context& context, const std::vector<std::string>& prefabs, const std::string& table);

struct LevelCoverageSettings
{
    float tolerance = .005f;    // how far from LOD0's coverage a level may stay
    bool dryRun = false;
};

// Scales the leaf cards of LOD1 and LOD2 (connected pieces of the alpha-masked
// meshes) about their own centres until the level covers what LOD0 does, seen
// from four sides and above: a level that lets more through shows a far viewer
// what a near one cannot see. Lowering the alpha cutoff instead turns leaves
// into solid rectangles. Writes the meshes in place; one that matches is left
// alone. Trunks and meshes LOD0 shares are not changed. Returns the summary.
std::string MatchLevelCoverage(Context& context, const std::vector<std::string>& prefabs, const LevelCoverageSettings& settings);
}
