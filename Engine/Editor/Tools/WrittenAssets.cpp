#include "pch.h"
#include "Editor/Tools/WrittenAssets.h"

#include "Core/Components/Materials/Texture.h"
#include "Editor/Core/View/ViewFactory.h"
#include "Editor/State/EditorState.h"

#include <cctype>

namespace Engine::Editor
{
size_t ReloadWrittenAssets(EditorState& state, const std::vector<std::filesystem::path>& files,
    const std::filesystem::path& assetsRoot, bool succeeded)
{
    size_t textures = 0;
    std::error_code error;
    for (const auto& path : files)
    {
        std::string extension = path.extension().string();
        for (auto& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (extension != ".ktx2" && extension != ".png" && extension != ".jpg" &&
            extension != ".dds" && extension != ".tga") continue;
        Engine::Components::Texture::Invalidate(path.string());
        const auto relative = std::filesystem::relative(path, assetsRoot, error);
        if (!error) Engine::Components::Texture::Invalidate("Assets/" + relative.generic_string());
        ++textures;
    }
    if (succeeded && !files.empty())
        if (auto* views = state.GetViewFactory(); views && views->OnAssetContentsChanged)
            views->OnAssetContentsChanged(assetsRoot.string());
    return textures;
}
}
