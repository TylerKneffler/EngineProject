#include "Editor/Core/View/Templates/EditModes/ViewportModeTemplate.h"
#include "Editor/UI/IEditorUi.h"
#include <algorithm>

namespace Engine::Editor
{
ViewportModeControl DrawViewportModeControl(IEditorUi& ui, int& mode)
{
    const float available = ui.AvailableContentWidth();
    const bool compact = available < 125.f;
    const bool showSave = available >= 175.f;
    ui.SetNextItemWidth(std::max(48.f,
        available - (compact ? 0.f : 47.f) - (showSave ? 56.f : 0.f)));
    const char* choices[]{ "Object", "Mesh", "Skeleton", "Terrain" };
    const bool changed = ui.Combo(compact ? "##Mode" : "Mode",
        &mode, choices, 4);
    if (compact) ui.Tooltip("Editor mode");
    return { changed, showSave };
}
}
