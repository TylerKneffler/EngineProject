#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/Importers/AnimationKeySettings.h"
#include "Editor/Core/Importers/MmdImportFormats.h"
#include "Editor/Core/Importers/PsdImporter.h"
#include <algorithm>
#include <cctype>

namespace Engine::Editor
{
namespace
{
std::vector<ImportFormat>& FormatStore()
{
    static std::vector<ImportFormat> formats;
    return formats;
}

std::vector<MotionRetargeter>& RetargeterStore()
{
    static std::vector<MotionRetargeter> retargeters;
    return retargeters;
}

bool IsBuiltInModel(const std::string& extension)
{
    return extension == ".gltf" || extension == ".glb";
}
}

std::string ImportExtensions::NormalizeExtension(const std::string& extension)
{
    std::string normalized = extension;
    if (normalized.empty() || normalized.front() != '.') normalized.insert(normalized.begin(), '.');
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return normalized;
}

void ImportExtensions::RegisterFormat(ImportFormat format)
{
    format.extension = NormalizeExtension(format.extension);
    auto& formats = FormatStore();
    const auto existing = std::find_if(formats.begin(), formats.end(),
        [&](const ImportFormat& candidate) { return candidate.extension == format.extension; });
    if (existing != formats.end()) *existing = std::move(format);
    else formats.push_back(std::move(format));
}

void ImportExtensions::RegisterRetargeter(MotionRetargeter retargeter)
{
    RetargeterStore().push_back(std::move(retargeter));
}

const ImportFormat* ImportExtensions::FindFormat(const std::string& extension)
{
    EnsureRegistered();
    const std::string normalized = NormalizeExtension(extension);
    for (const auto& format : FormatStore())
        if (format.extension == normalized) return &format;
    return nullptr;
}

const std::vector<ImportFormat>& ImportExtensions::Formats()
{
    EnsureRegistered();
    return FormatStore();
}

const std::vector<MotionRetargeter>& ImportExtensions::Retargeters()
{
    EnsureRegistered();
    return RetargeterStore();
}

bool ImportExtensions::IsModelSource(const std::string& extension)
{
    const std::string normalized = NormalizeExtension(extension);
    if (IsBuiltInModel(normalized)) return true;
    const auto* format = FindFormat(normalized);
    return format && format->import;
}

bool ImportExtensions::IsImportDialogSource(const std::string& extension)
{
    const std::string normalized = NormalizeExtension(extension);
    return IsModelSource(normalized) || normalized == ".obj" || normalized == ".spriteanim";
}

std::wstring ImportExtensions::DialogPatterns(bool modelsOnly)
{
    std::wstring patterns;
    for (const auto& format : Formats())
    {
        if (modelsOnly && !format.model) continue;
        if (!patterns.empty()) patterns += L";";
        patterns += L"*" + std::wstring(format.extension.begin(), format.extension.end());
    }
    return patterns;
}

void ImportExtensions::EnsureRegistered()
{
    // The project registers last: a format with the same extension replaces the engine's.
    static const bool registered = []
    {
        RegisterFbxImportFormat();
        RegisterMmdImportFormats();
        RegisterPsdImportFormats();
        RegisterProjectEditorExtensions();
        return true;
    }();
    (void)registered;
}
}
