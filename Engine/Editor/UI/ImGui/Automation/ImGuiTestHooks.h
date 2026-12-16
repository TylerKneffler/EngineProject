#pragma once

#include "imgui.h"
#include "imgui_internal.h"

// Dear ImGui's test hooks (IMGUI_ENABLE_TEST_ENGINE), passed on to a listener.
// Compiled into the ImGui library, which calls them, so every program that
// links it has them; not part of the Editor's own sources. Nothing is called
// while ImGuiContext::TestEngineHookItems is off.
namespace Engine::Editor::ImGuiTestHooks
{
class Listener
{
public:
    virtual ~Listener() = default;
    // `data` is null for a window itself.
    virtual void ItemAdded(ImGuiID id, const ImRect& rect, const ImGuiLastItemData* data) = 0;
    virtual void ItemDescribed(ImGuiID id, const char* label, ImGuiItemStatusFlags flags) = 0;
    virtual void ItemTooltip(ImGuiID id, const char* text) = 0;
    virtual void RegionNamed(const char* label, const ImRect& rect) = 0;
};
void SetListener(Listener* listener);
Listener* GetListener();

// For widgets that draw their own text: names the last item, or an area that
// tests the mouse itself.
inline void NameItem(const char* label)
{
    if (ImGui::GetCurrentContext()->TestEngineHookItems && GetListener())
        GetListener()->ItemDescribed(ImGui::GetItemID(), label, 0);
}
inline void NameRegion(const char* label, const ImVec2& minimum, const ImVec2& maximum)
{
    if (ImGui::GetCurrentContext()->TestEngineHookItems && GetListener())
        GetListener()->RegionNamed(label, ImRect(minimum, maximum));
}
inline void DescribeItem(const char* tooltip)
{
    if (ImGui::GetCurrentContext()->TestEngineHookItems && GetListener())
        GetListener()->ItemTooltip(ImGui::GetItemID(), tooltip);
}
}
