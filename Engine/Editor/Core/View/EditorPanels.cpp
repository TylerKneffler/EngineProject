#include "pch.h"
#include "Editor/Core/View/EditorPanels.h"

#include "Editor/Core/View/ViewFactory.h"
#include "Editor/State/EditorState.h"

namespace Engine::Editor
{
const std::vector<std::string>& EditorPanelTypes()
{
    static const std::vector<std::string> types{ "Scene", "Game", "Hierarchy", "Properties", "Assets", "Console",
        "Animation Timeline", "Problems", "Terminal", "Performance" };
    return types;
}

IEditorPanel* OpenEditorPanel(EditorState& state, const std::string& type, bool& existing, std::string& error)
{
    existing = false;
    ViewFactory* factory = state.GetViewFactory();
    if (!factory) { error = "The editor's panels are not ready yet."; return nullptr; }
    if (ViewFactory::IsSingleton(type))
        for (const auto& panel : state.GetPanels())
            if (panel && (panel->IsOpen() || panel->KeepWhenClosed()) && panel->GetTitle() == type)
            {
                existing = panel->IsOpen();
                panel->SetOpen(true);
                return panel.get();
            }
    auto panel = factory->Create(type);
    if (!panel)
    {
        error = (type == "Scene" || type == "Game") && !factory->CanCreate3DView()
            ? "No more Scene or Game views can be opened. Close one first." : "There is no panel type '" + type + "'.";
        return nullptr;
    }
    state.GetPanels().push_back(std::move(panel));
    return state.GetPanels().back().get();
}
}
