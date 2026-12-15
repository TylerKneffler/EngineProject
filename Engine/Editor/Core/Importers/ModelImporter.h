#pragma once

#include "Core/Model/ImportedModel.h"
#include "Core/Model/AssetData.h"
#include <string>

namespace Engine::Editor
{
class ModelImporter
{
public:
    static bool SupportsExtension(const std::string& extension);
    static Engine::Model::ModelImportResult Import(const std::string& sourcePath,
        const std::string& assetsDirectory,
        const Engine::Model::AssetImportSettings& settings = {}, bool asPrefab = false);
};
}
