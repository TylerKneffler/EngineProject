#include "pch.h"
#include "Editor/Export/AssetPaths.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <unordered_map>

namespace Engine::Editor
{
namespace fs = std::filesystem;

std::string LowerCaseText(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return text;
}

bool NamesAssets(const fs::path& file)
{
    static const char* const formats[] = { ".scene", ".prefab", ".rig", ".controlrig", ".material", ".gltf", ".spriteanim",
        ".spritesheet", ".tileset", ".json", ".anim", ".animpack", ".obj", ".mtl", ".hlsl", ".hlsli", ".cpp", ".h" };
    const std::string extension = LowerCaseText(file.extension().string());
    return std::any_of(std::begin(formats), std::end(formats), [&](const char* format) { return extension == format; });
}

void ForEachAssetPath(std::string_view text, const std::function<void(const std::string&, size_t, size_t)>& found)
{
    const auto inPath = [](char character)
    { return std::isalnum(static_cast<unsigned char>(character)) || std::strchr("_./\\ -+()", character); };
    for (size_t begin = 0; begin < text.size();)
    {
        size_t end = begin;
        while (end < text.size() && text[end] && inPath(text[end])) ++end;
        const size_t next = std::max(end, begin + 1);
        // Longer runs are data, not a path.
        if (end - begin >= 4 && end - begin <= 260 && text.find('.', begin) < end)
        {
            while (begin < end && text[begin] == ' ') ++begin;
            while (end > begin && text[end - 1] == ' ') --end;
            std::string name(text.substr(begin, end - begin));
            std::replace(name.begin(), name.end(), '\\', '/');
            for (size_t twice; (twice = name.find("//")) != std::string::npos;) name.erase(twice, 1);
            if (!name.empty()) found(name, begin, end - begin);
        }
        begin = next;
    }
}

namespace
{
// Lower-case relative path -> as the files are written.
using FileNames = std::unordered_map<std::string, std::string>;

FileNames FilesOf(const fs::path& folder)
{
    FileNames names;
    std::error_code error;
    for (fs::recursive_directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error))
        if (entry->is_regular_file())
        {
            const std::string relative = entry->path().lexically_relative(folder).generic_string();
            names.emplace(LowerCaseText(relative), relative);
        }
    return names;
}

std::string ReadWhole(const fs::path& file)
{
    std::ifstream input(file, std::ios::binary);
    return { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
}
}

std::vector<AssetCaseProblem> FindAssetCaseProblems(const std::vector<fs::path>& folders,
    const fs::path& projectAssets, const fs::path& engineAssets)
{
    std::vector<AssetCaseProblem> problems;
    std::vector<std::pair<fs::path, FileNames>> roots;
    for (const auto& root : { projectAssets, engineAssets })
        if (!root.empty()) roots.emplace_back(root, FilesOf(root));
    for (const fs::path& folder : folders)
    {
        std::error_code error;
        for (fs::recursive_directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error))
        {
            if (!entry->is_regular_file() || !NamesAssets(entry->path())) continue;
            const fs::path& file = entry->path();
            const std::string text = ReadWhole(file);
            ForEachAssetPath(text, [&](const std::string& name, size_t offset, size_t length)
            {
                // "Assets/Models/Tree.mesh", "Models/Tree.mesh", or beside the file.
                std::string rest = name, prefix;
                if (const size_t at = LowerCaseText(name).rfind("assets/"); at != std::string::npos && (at == 0 || name[at - 1] == '/'))
                {
                    prefix = name.substr(0, at + 7);
                    rest = name.substr(at + 7);
                }
                std::string actual;
                const auto look = [&](const std::string& relative, const FileNames& names, size_t beside)
                {
                    const auto known = names.find(LowerCaseText(relative));
                    if (known == names.end()) return false;
                    if (known->second == relative) return true;
                    // Only the written part can differ in case, and it has the same length.
                    if (actual.empty()) actual = known->second.substr(beside);
                    return false;
                };
                for (const auto& [root, names] : roots)
                {
                    if (look(rest, names, 0)) return;
                    const fs::path here = prefix.empty() ? file.parent_path().lexically_relative(root) : fs::path();
                    if (here.empty() || *here.begin() == "..") continue;
                    const std::string place = here == "." ? std::string() : here.generic_string() + "/";
                    if (rest.find("..") == std::string::npos && !place.empty() && look(place + rest, names, place.size())) return;
                }
                if (actual.empty() || actual.size() != rest.size() || prefix.size() + actual.size() != length) return;
                if (!prefix.empty()) prefix.replace(prefix.size() - 7, 7, "Assets/");
                AssetCaseProblem problem;
                problem.file = file;
                problem.offset = offset;
                problem.line = 1 + static_cast<size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(offset), '\n'));
                problem.written = text.substr(offset, length);
                problem.actual = prefix + actual;
                problems.push_back(std::move(problem));
            });
        }
    }
    return problems;
}

size_t FixAssetCaseProblems(const std::vector<AssetCaseProblem>& problems, std::string& error)
{
    std::map<fs::path, std::vector<const AssetCaseProblem*>> files;
    for (const auto& problem : problems) files[problem.file].push_back(&problem);
    size_t fixed = 0;
    for (const auto& [file, places] : files)
    {
        std::string text = ReadWhole(file);
        size_t here = 0;
        for (const auto* place : places)
        {
            if (text.compare(place->offset, place->written.size(), place->written) != 0) continue;
            // Backslashes stay as they are.
            for (size_t index = 0; index < place->actual.size(); ++index)
                if (text[place->offset + index] != '\\') text[place->offset + index] = place->actual[index];
            ++here;
        }
        if (!here) continue;
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        output << text;
        if (!output.good()) { error += file.string() + " could not be written. "; continue; }
        fixed += here;
    }
    return fixed;
}
}
