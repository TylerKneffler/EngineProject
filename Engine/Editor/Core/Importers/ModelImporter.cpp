#include "Editor/Core/Importers/ModelImporter.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/GltfImporter.h"
#include "Editor/Core/Importers/ImportExtensions.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace Engine::Editor
{
namespace
{
std::string LowerExtension(const std::string& value)
{
    std::string result = std::filesystem::path(value).extension().string();
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}
}

bool ModelImporter::SupportsExtension(const std::string& extension)
{
    return ImportExtensions::IsModelSource(extension);
}

Engine::Model::ModelImportResult ModelImporter::Import(const std::string& sourcePath,
    const std::string& assetsDirectory, const Engine::Model::AssetImportSettings& settings,
    bool asPrefab)
{
    AssetJobCheckpoint(0.02f);
    const std::string extension = LowerExtension(sourcePath);
    if (extension == ".gltf" || extension == ".glb")
    {
        return GltfImporter::Import(sourcePath, assetsDirectory);
    }
    if (const auto* format = ImportExtensions::FindFormat(extension); format && format->import)
        return format->import({ sourcePath, assetsDirectory, settings, asPrefab });
    return { false, {}, {}, {}, "Unsupported model format: " + extension };
}
}
