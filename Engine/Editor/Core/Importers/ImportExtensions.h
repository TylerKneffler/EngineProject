#pragma once

#include "Core/Model/AssetData.h"
#include "Core/Model/ImportedModel.h"
#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Model/Animation/AnimationPackAsset.h"
#include <functional>
#include <string>
#include <vector>

namespace Engine::Components { class AnimationManager; }

namespace Engine::Editor
{
// Extension points through which a project's Engine/ overlay adds editor
// import support (file formats, motion retargeting) without changing engine
// files. The engine registers MMD's formats itself (MmdImportFormats.h); a
// project registers its extensions in RegisterProjectEditorExtensions
// (Editor/ProjectEditorExtensions.cpp, which the project's overlay replaces).

struct ImportRequest
{
    std::string sourcePath;
    std::string assetsDirectory;
    Engine::Model::AssetImportSettings settings;
    // The import dialog's "as prefab" choice (scene-track formats).
    bool asPrefab = false;
};

// A motion file to put on a character prefab.
struct MotionBindRequest
{
    std::string prefabPath;
    std::string motionPath;
    std::string sourcePack;     // the animation pack the import wrote, when there is one
    Engine::Model::AssetImportSettings settings;
};

struct ImportFormat
{
    std::string extension;    // lower case with the dot: ".pmx"
    std::string description;  // file dialog and inspector label
    bool model = true;        // a 3D model: Models filter, opens in the Model Editor
    // Motion formats: the import dialog offers a reference character, and the
    // imported motion is bound to that character's prefab (bindToPrefab).
    bool motion = false;
    std::string inspectorNote;   // shown in the asset inspector for this file type
    std::string options;         // what parseArgument reads, for 'engine import formats'

    std::function<Engine::Model::ModelImportResult(const ImportRequest&)> import;
    // Takes later changes of the source file over into a prefab that import made, keeping what was done to the prefab.
    // The request's source is empty for the file it came from.
    std::function<Engine::Model::ModelImportResult(const ImportRequest&, const std::string& prefabPath)> update;
    std::function<Engine::Model::AssetImportSettings()> defaultSettings;
    // Import dialog section (ImGui); edits settings in place.
    std::function<void(Engine::Model::AssetImportSettings&)> drawSettings;
    // Empty when the settings are valid, otherwise the message to show.
    std::function<std::string(const Engine::Model::AssetImportSettings&)> validateSettings;
    // Command-line import: parse one format argument ("--pmx-physics-high").
    std::function<bool(const std::wstring&, Engine::Model::AssetImportSettings&)> parseArgument;
    // Motion formats: bind a motion file to a character prefab. The message is
    // why it failed, or what it did.
    std::function<bool(const MotionBindRequest&, std::string& message)> bindToPrefab;
};

// Rebuilds motion for one character prefab: a motion file or a pack whose
// clips do not fit the prefab. `handled` stays false when the retargeter does
// not know the motion; then the next one is asked.
struct MotionRetargeter
{
    std::string name;
    std::function<bool(const std::string& prefabPath, const std::string& motionPath,
        Engine::Model::AnimationPackAsset& pack, std::string& error, bool& handled,
        const Engine::Model::AssetImportSettings& settings)> buildForPrefab;
    // An .anim that no longer loads on its own (older imports that kept their
    // tracks in a pack or the source motion): rebuild it for the prefab.
    std::function<bool(const std::string& prefabPath, const std::string& animationPath,
        Engine::Model::AnimationClipAsset& asset, bool& rebound, std::string& error)> rebindClip;
};

class ImportExtensions
{
public:
    static void RegisterFormat(ImportFormat format);
    static void RegisterRetargeter(MotionRetargeter retargeter);

    // extension in any case, with or without the dot.
    static const ImportFormat* FindFormat(const std::string& extension);
    static const std::vector<ImportFormat>& Formats();
    static const std::vector<MotionRetargeter>& Retargeters();

    // Built-in model formats plus the registered ones.
    static bool IsModelSource(const std::string& extension);
    // Files the import dialog handles: model sources, motion formats, .obj and .spriteanim.
    static bool IsImportDialogSource(const std::string& extension);
    // "*.pmx;*.vmd" for the registered formats (empty when none), for file dialogs.
    static std::wstring DialogPatterns(bool modelsOnly);

    static std::string NormalizeExtension(const std::string& extension);

    // Registers the engine's formats, then the project's, once.
    static void EnsureRegistered();
};

// Defined in Editor/ProjectEditorExtensions.cpp; a project overlay replaces that file.
void RegisterProjectEditorExtensions();
}
