#pragma once

#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Model/Animation/AnimationPackAsset.h"
#include "Core/Model/AssetData.h"
#include <string>

namespace Engine::Components { class AnimationManager; }

namespace Engine::Editor
{
// Attaches animation assets (.anim, .animpack, or a motion file a registered
// MotionRetargeter knows) to a character prefab's AnimationManager. Motion that
// does not fit the prefab is rebuilt through the registered retargeters
// (ImportExtensions), so format-specific retargeting stays out of this class.
class AnimationPrefabBinder
{
public:
    static bool LoadClipForPrefab(const std::string& prefabPath,
        const std::string& animationPath, Engine::Model::AnimationClipAsset& asset,
        bool& rebound, std::string& error);
    static bool AddClipForPrefab(const std::string& prefabPath,
        const std::string& animationPath, Engine::Components::AnimationManager& manager,
        std::string& error);
    // Prefer the saved tracks, then rebuild incompatible motion for the
    // selected prefab. The original pack and prefab remain untouched.
    static bool ApplyForPrefab(const std::string& prefabPath,
        const std::string& motionPath, Engine::Components::AnimationManager& manager,
        std::string& error);
    // Bake one motion track onto the prefab as a standalone .anim.
    static bool ExportTrackAnimation(const std::string& trackPath,
        const std::string& prefabPath, const std::string& outputPath,
        std::string& error, const Engine::Model::AssetImportSettings& settings = {});
    // Rebuild motion for the prefab through the registered retargeters.
    static bool BuildForPrefab(const std::string& prefabPath,
        const std::string& motionPath, Engine::Model::AnimationPackAsset& pack,
        std::string& error, const Engine::Model::AssetImportSettings& settings = {});
};
}
