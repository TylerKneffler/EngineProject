#pragma once
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Core/UI/Gui/Gui.h"
#include <cstring>

namespace Engine::Editor::AnimationPropertySearch
{
template<class Document>
inline
bool AnimationPropertiesHeader(Document& document, const char* label,
    GuiTreeNodeFlags flags = 0)
{
    if (!document.drawingProperties) return Gui::CollapsingHeader(label, flags);
    const std::string filter = AnimationDocumentAccess::LowerText(
        document.propertiesSearch);
    const bool childMatch = std::strcmp(label, "Selected bone") == 0 &&
        (!filter.empty() && AnimationDocumentAccess::LowerText(
            "Two-bone IK").find(filter) != std::string::npos);
    if (!filter.empty() && AnimationDocumentAccess::LowerText(label).find(
            filter) == std::string::npos && !childMatch)
        return false;
    const bool jump = document.propertiesJumpTarget == label;
    const bool childJump = std::strcmp(label, "Selected bone") == 0 &&
        document.propertiesJumpTarget == "Two-bone IK";
    if (document.propertiesHeaderOverride >= 0 || !filter.empty() || jump || childJump)
        Gui::SetNextItemOpen(document.propertiesHeaderOverride >= 0
            ? document.propertiesHeaderOverride != 0 : true, GuiCond_Always);
    const bool open = Gui::CollapsingHeader(label, flags);
    if (jump)
    {
        Gui::SetScrollHereY(.15f);
        document.propertiesJumpTarget.clear();
    }
    return open;
}
}
