#include "Editor/UI/EditorUiPackages.h"

#include "Editor/UI/Base/Editor/BaseUiBackend.h"
#include <algorithm>
#include <cctype>

namespace Engine::Editor
{
const std::vector<EditorUiPackage>& EditorUiPackages()
{
    static const std::vector<EditorUiPackage> packages{
        { "Base", "Base", true, []() -> std::unique_ptr<IEditorUiBackend> { return std::make_unique<BaseUiBackend>(); } } };
    return packages;
}

const EditorUiPackage* FindEditorUiPackage(const std::string& name)
{
    for (const EditorUiPackage& package : EditorUiPackages())
    {
        const std::string known = package.name;
        if (known.size() == name.size() && std::equal(known.begin(), known.end(), name.begin(), [](unsigned char a, unsigned char b)
            { return std::tolower(a) == std::tolower(b); }))
            return &package;
    }
    return nullptr;
}

static const EditorUiPackage* g_running = nullptr;
const EditorUiPackage* RunningEditorUiPackage() { return g_running; }

std::unique_ptr<IEditorUiBackend> CreateEditorUiBackend(const std::string& name)
{
    const EditorUiPackage* package = FindEditorUiPackage(name);
    g_running = package ? package : &EditorUiPackages().front();
    return g_running->create();
}
}
