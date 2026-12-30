#pragma once

#include "Core/Model/AssetData.h"
#include "Core/Model/ImportedModel.h"
#include <string>

namespace Engine::Editor
{
// Layered drawings (.psd, .psb) as a prefab: a Sprite for each layer, placed and stacked as it was drawn, groups as
// objects, clipping masks as Sprite clips. Settings are in the import dialog, the command and the asset record.
struct PsdImporter
{
    using Settings = Engine::Model::AssetImportSettings;
    struct Options
    {
        float pixelsPerUnit = 100.f;
        bool hidden = true;     // hidden layers come in switched off; false leaves them out
        bool rig = false;       // SpriteRigBuilder, with a Head

        static Options From(const Settings& settings);
        Settings Save() const;
    };
    static Engine::Model::ModelImportResult Import(const std::string& source, const std::string& assetsDirectory, const Options& options);
    // Takes what changed in the drawing over into the prefab an earlier import made of it (its own source file if none is
    // named). Objects, bones, warps, controls and clips stay, and so does what was changed in the prefab and not in the
    // drawing. A layer that is gone is only switched off.
    static Engine::Model::ModelImportResult Update(const std::string& prefabPath, const std::string& source);
};

void RegisterPsdImportFormats();
}
