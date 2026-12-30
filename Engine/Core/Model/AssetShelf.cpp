#include "Core/Model/AssetShelf.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/ComponentInspector.h"
#include <cctype>
#include <unordered_set>

#ifndef ENGINE_ASSETS_PATH
#define ENGINE_ASSETS_PATH "Engine/Core/Assets/"
#endif

namespace Engine::Model
{
namespace fs = std::filesystem;

std::string ShelfRoot() { return Engine::Core::ComponentInspector::GetAssetDirectory(); }
void ShelfWarning(const std::string& text) { Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Warning, "[Rig] " + text); }

std::vector<ShelfFile> ShelfFiles(const std::string& folder, const std::string& extension)
{
    const auto lower = [](std::string text)
    {
        for (char& c : text) if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };
    std::vector<ShelfFile> files;
    std::unordered_set<std::string> names;
    for (const fs::path& root : { fs::path(ShelfRoot()), fs::path("Assets"), fs::path(ENGINE_ASSETS_PATH) })
    {
        if (root.empty()) continue;
        std::error_code ignored;
        for (const auto& entry : fs::directory_iterator(root / folder, ignored))
            if (lower(entry.path().extension().string()) == extension && names.insert(lower(entry.path().filename().string())).second)
                files.push_back({ entry.path().generic_string(), entry.last_write_time(ignored) });
    }
    return files;
}
}
