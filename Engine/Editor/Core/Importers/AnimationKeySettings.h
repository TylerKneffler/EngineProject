#pragma once

#include "Core/Model/Animation/AnimationKeyReduction.h"
#include "Core/Model/AssetData.h"
#include "Core/Model/ImportedModel.h"
#include <string>

namespace Engine::Editor
{
// The key reduction of imported motion as import settings, for the formats that
// sample curves (.fbx, .vmd): the dialog section, the command options, and what
// is kept in the asset record.
struct AnimationKeySettings
{
    using Settings = Engine::Model::AssetImportSettings;
    using Reduction = Engine::Model::AnimationKeyReduction;

    static Settings Defaults();
    static Reduction Read(const Settings& settings);
    static void Write(const Reduction& reduction, Settings& settings);
    // The import dialog's section.
    static void Draw(Settings& settings);
    // The three errors, also in the Animation Editor. True when one changed.
    static bool DrawErrors(Reduction& reduction);
    // Empty when the errors can be used, otherwise what is wrong.
    static std::string Problem(const Reduction& reduction);
    // --keep-all-keys, --rotation-error=<degrees>, --position-error=<percent>, --value-error=<percent>
    static bool ParseArgument(const std::wstring& argument, Settings& settings);
    static const char* OptionsHelp();

    // Reduces every animation of a decoded model.
    static Reduction::Count Reduce(Engine::Model::ImportedModel& model, const Reduction& reduction);
    static std::vector<Reduction::RestNode> RestNodes(const Engine::Model::ImportedModel& model);
    static std::string Describe(const Reduction& reduction, const Reduction::Count& count);
};

// FBX files, with these settings.
void RegisterFbxImportFormat();
}
