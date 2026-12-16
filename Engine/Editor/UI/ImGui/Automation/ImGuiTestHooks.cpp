// Part of the ImGui library (CMakeLists.txt), without the engine's headers.
#include "Editor/UI/ImGui/Automation/ImGuiTestHooks.h"

namespace Engine::Editor::ImGuiTestHooks
{
namespace { Listener* current = nullptr; }

void SetListener(Listener* listener) { current = listener; }
Listener* GetListener() { return current; }
}

using Engine::Editor::ImGuiTestHooks::GetListener;

void ImGuiTestEngineHook_ItemAdd(ImGuiContext*, ImGuiID id, const ImRect& rect, const ImGuiLastItemData* data)
{
    if (GetListener()) GetListener()->ItemAdded(id, rect, data);
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext*, ImGuiID id, const char* label, ImGuiItemStatusFlags flags)
{
    if (GetListener()) GetListener()->ItemDescribed(id, label, flags);
}

// Only ImGui's own debug windows use these two.
void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) { return nullptr; }
