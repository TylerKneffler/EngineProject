#include "Editor/Core/Importers/AnimationPrefabBinder.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Core/AssetRecord.h"
#include "Core/Components/ComponentReference.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Model/Animation/AnimationRigMapping.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cctype>
#include <filesystem>

namespace Engine::Editor
{
namespace fs = std::filesystem;

bool AnimationPrefabBinder::BuildForPrefab(const std::string& prefabPath,
    const std::string& motionPath, Engine::Model::AnimationPackAsset& pack,
    std::string& error, const Engine::Model::AssetImportSettings& settings)
{
    error.clear();
    for (const auto& retargeter : ImportExtensions::Retargeters())
    {
        if (!retargeter.buildForPrefab) continue;
        bool handled = false;
        const bool built = retargeter.buildForPrefab(prefabPath, motionPath, pack, error, handled, settings);
        if (handled) return built;
        error.clear();
    }
    error = "No importer can rebuild this motion for the character: " + motionPath;
    return false;
}

bool AnimationPrefabBinder::LoadClipForPrefab(const std::string& prefabPath,
    const std::string& animationPath, Engine::Model::AnimationClipAsset& asset,
    bool& rebound, std::string& error)
{
    auto loaded = Engine::Model::AnimationClipAsset::Load(animationPath);
    asset = loaded ? std::move(*loaded) : Engine::Model::AnimationClipAsset{};
    rebound = false;
    // Valid .anim files are self-contained. Missing matches are assigned in
    // the timeline; source motion and importer metadata are not prerequisites.
    if (loaded) { error.clear(); return true; }
    for (const auto& retargeter : ImportExtensions::Retargeters())
    {
        if (!retargeter.rebindClip) continue;
        if (!retargeter.rebindClip(prefabPath, animationPath, asset, rebound, error)) return false;
        if (rebound) { error.clear(); return true; }
    }
    error = "Could not load animation asset: " + animationPath;
    return false;
}

bool AnimationPrefabBinder::AddClipForPrefab(const std::string& prefabPath,
    const std::string& animationPath, Engine::Components::AnimationManager& manager,
    std::string& error)
{
    Engine::Model::AnimationClipAsset asset;
    bool rebound = false;
    if (!LoadClipForPrefab(prefabPath, animationPath, asset, rebound, error)) return false;
    if (!rebound) return manager.AddAnimationAsset(animationPath, error);
    auto* model = manager.modelReference.IsAssigned()
        ? Engine::Core::ResolveComponentReference<Engine::Components::Model>(manager.Owner, manager.modelReference)
        : nullptr;
    if (!manager.modelReference.IsAssigned())
        for (auto* owner = manager.Owner; owner && !model; owner = owner->Parent)
            model = owner->GetComponent<Engine::Components::Model>();
    if (!model) { error = "Assign a Model or skeleton hierarchy before attaching an animation."; return false; }
    asset.clip = Engine::Model::AnimationRigMapping::Map(asset, *model,
        Engine::Model::RigAsset::ForModel(*model), asset.previewPrefab == prefabPath).clip;
    std::vector<Engine::Model::AnimationClip> clips;
    for (const auto* clip : manager.GetAvailableClips()) if (clip) clips.push_back(*clip);
    const auto found = std::find_if(clips.begin(), clips.end(),
        [&](const auto& clip) { return clip.clipName == asset.clip.clipName; });
    const auto name = asset.clip.clipName;
    if (found == clips.end()) clips.push_back(std::move(asset.clip));
    else *found = std::move(asset.clip);
    manager.InstallEmbeddedClips(std::move(clips));
    manager.clip = name;
    manager.baseAnimationEnabled = true;
    manager.timelinePlayback = false;
    manager.time = 0.f;
    manager.MarkConfigurationDirty();
    manager.Start();
    error.clear();
    return true;
}

bool AnimationPrefabBinder::ApplyForPrefab(const std::string& prefabPath,
    const std::string& motionPath, Engine::Components::AnimationManager& manager,
    std::string& error)
{
    error.clear();
    std::string extension = fs::path(motionPath).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".animpack")
    {
        auto input = Engine::Model::AnimationPackAsset::Load(motionPath, error);
        if (!input) return false;
        if (input->Apply(manager, error)) return true;
    }
    const std::string originalError = error;
    Engine::Model::AnimationPackAsset rebound;
    std::string bindError;
    if (prefabPath.empty() || !BuildForPrefab(prefabPath, motionPath, rebound, bindError) ||
        !rebound.Apply(manager, bindError))
    {
        error = originalError;
        if (!error.empty()) error += ". Could not rebind motion: ";
        error += prefabPath.empty() ? "Select an imported character prefab to rebind this motion." : bindError;
        return false;
    }
    error.clear();
    return true;
}

bool AnimationPrefabBinder::ExportTrackAnimation(const std::string& trackPath,
    const std::string& prefabPath, const std::string& outputPath, std::string& error,
    const Engine::Model::AssetImportSettings& settings)
{
    error.clear();
    try
    {
        if (fs::path(outputPath).extension() != ".anim")
        { error = "Choose an output filename ending in .anim."; return false; }
        if (fs::exists(outputPath))
        { error = "That file already exists. Choose another animation filename."; return false; }
        Engine::Model::AnimationPackAsset pack;
        if (!BuildForPrefab(prefabPath, trackPath, pack, error, settings)) return false;
        if (pack.clips.size() != 1)
        { error = "The motion track did not produce one character animation."; return false; }
        Engine::Model::AnimationClipAsset asset;
        asset.clip = std::move(pack.clips.front());
        asset.clip.clipName = fs::path(outputPath).stem().string();
        asset.bindSkeleton = std::move(pack.bindSkeleton);
        asset.baseSkeleton = asset.bindSkeleton;
        asset.humanoid = std::move(pack.humanoid);
        asset.previewPrefab = prefabPath;
        if (!asset.Save(outputPath))
        { error = "Could not save animation: " + outputPath; return false; }
        Engine::Core::AssetRecord::Ensure(outputPath, trackPath,
            {{"importer", std::string("track-animation")}, {"targetPrefab", prefabPath}});
        return true;
    }
    catch (const std::exception& exception) { error = exception.what(); return false; }
}
}
