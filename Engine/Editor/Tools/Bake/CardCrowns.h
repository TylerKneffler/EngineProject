#pragma once

#include <string>
#include <vector>

// Card crowns: a tree's far mesh level. The leaves of LOD0 are grouped into
// patches, and each patch becomes two crossed alpha-tested cards in its own
// plane, textured with a render of that patch. The cards sit where the leaves
// were, so nothing changes as the view moves round the tree, which an impostor
// level would (Impostor.h: only for far blocks, as a prefab of its own).
namespace Engine::Editor::Bake
{
class Context;

struct CardCrownSettings
{
    // Off: <Tree>_Cards, the level after the last mesh, for trees whose last mesh
    // is heavy. On: <Tree>_FarCards, the last level, which far blocks draw past
    // the loaded cells: a few big patches, with the trunk on two cards.
    bool farLevel = false;
    int farPatches = 6;
    bool farWithoutNear = false;    // also trees without near cards (conifers)
    int atlasSize = 0;              // 0: 1024 near, 256 far
    int minimumVertices = 1000;     // a lighter last mesh stays the far level
    bool dryRun = false;            // only report
    // With a folder: LOD0 (top) beside the cards (bottom) as <Tree>_Cards.png.
    std::string previewFolder;
};

// Writes meshes, materials and textures beside the tree's own and puts the
// level into the prefab; baking again replaces it. The cutoff is chosen so that
// the cards cover what LOD0 does. Returns the summary.
std::string BakeCardCrowns(Context& context, const std::vector<std::string>& prefabs, const CardCrownSettings& settings);
}
