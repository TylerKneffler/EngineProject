#include "pch.h"
#include "Editor/Core/AssetReferences.h"

#include "Core/Serialization/Json.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>

namespace fs = std::filesystem;

namespace Engine::Editor::AssetReferences
{
namespace
{
bool Contains(const std::string& text, const std::vector<std::string>& spellings)
{
    return std::any_of(spellings.begin(), spellings.end(),
        [&](const std::string& spelling) { return FindPath(text, spelling) != std::string::npos; });
}

bool Contains(const Engine::Serialization::JsonValue& value, const std::vector<std::string>& spellings)
{
    if (value.IsString()) return Contains(value.AsString(), spellings);
    if (value.IsArray())
        for (size_t index = 0; index < value.ArraySize(); ++index)
            if (Contains(value.ArrayAt(index), spellings)) return true;
    if (value.IsObject())
        for (size_t index = 0; index < value.ObjectSize(); ++index)
            if (Contains(value.ObjectValue(index), spellings)) return true;
    return false;
}

void AddBothSlashes(std::vector<std::string>& spellings, const fs::path& path)
{
    spellings.push_back(path.generic_string());
    spellings.push_back(fs::path(path).make_preferred().string());
}
}

bool CanReference(const fs::path& file)
{
    std::string extension = file.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    static constexpr std::array<const char*, 9> types{ ".scene", ".prefab", ".rig", ".anim", ".animation",
        ".material", ".spriteanim", ".spritesheet", ".xml" };
    return std::find(types.begin(), types.end(), extension) != types.end();
}

std::vector<std::string> Spellings(const std::string& path, const fs::path& assetsDirectory)
{
    std::vector<std::string> spellings;
    AddBothSlashes(spellings, path);
    const fs::path relative = fs::path(path).lexically_relative(assetsDirectory.parent_path());
    if (!relative.empty() && *relative.begin() != "..") AddBothSlashes(spellings, relative);
    return spellings;
}

size_t FindPath(const std::string& text, const std::string& path, size_t position)
{
    if (path.empty()) return std::string::npos;
    while ((position = text.find(path, position)) != std::string::npos)
    {
        const size_t end = position + path.size();
        const bool embeddedBefore = position > 0 &&
            (std::isalnum(static_cast<unsigned char>(text[position - 1])) ||
                text[position - 1] == '_');
        const bool embeddedAfter = end < text.size() &&
            (std::isalnum(static_cast<unsigned char>(text[end])) ||
                text[end] == '_' || text[end] == '.' ||
                text[end] == '-' || text[end] == ' ');
        if (!embeddedBefore && !embeddedAfter) return position;
        position = end;
    }
    return std::string::npos;
}

std::vector<std::string> Find(const std::string& path, const fs::path& assetsDirectory)
{
    std::vector<std::string> found;
    const std::vector<std::string> spellings = Spellings(path, assetsDirectory);
    std::error_code error;
    for (fs::recursive_directory_iterator entry(assetsDirectory,
            fs::directory_options::skip_permission_denied, error), end; !error && entry != end; entry.increment(error))
    {
        std::error_code ignored;
        if (!entry->is_regular_file(ignored) || !CanReference(entry->path()) ||
            entry->path().generic_string() == path) continue;
        std::ifstream input(entry->path(), std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        std::vector<std::string> here = spellings;
        const fs::path local = fs::path(path).lexically_relative(entry->path().parent_path());
        if (!local.empty()) AddBothSlashes(here, local);
        bool named = false;
        if (contents.compare(0, 4, "EBIN") == 0)
            try { named = Contains(Engine::Serialization::AssetParseFile(entry->path().string()), here); }
            catch (const std::exception&) {}
        else named = Contains(contents, here);
        if (named) found.push_back(entry->path().generic_string());
    }
    std::sort(found.begin(), found.end());
    return found;
}
}
