#pragma once

#include "Core/Components/UI/UIOptions.h"

namespace Engine::Components
{
// Rows of text to choose one from, in the box of the UIButton on the same object. A click chooses a row, the mouse wheel or a drag
// scrolls, and with the focus the up and down keys (or the d-pad) go from row to row.
class UIList final : public UIOptions
{
public:
    UIList();
    std::string Describe() const;
};
}
