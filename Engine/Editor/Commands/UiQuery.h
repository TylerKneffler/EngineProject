#pragma once

#include "Editor/UI/IUiAutomation.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Finds windows and widgets in a recorded frame by the names a person reads.
// Standard library only.
namespace Engine::Editor
{
using UiHash = std::function<uint32_t(const std::string& label, uint32_t parent)>;

// "Apply" for "Apply##2".
std::string VisibleLabel(const std::string& label);
const char* UiItemKindName(UiItemKind kind);
const char* UiWindowKindName(UiWindowKind kind);
// The title; for one without, its name in the code.
std::string UiWindowTitle(const UiWindow& window);

// By title or name, without case. "menubar" is the main menu bar, "popup" the
// innermost open popup or menu. Null with the reason in error.
const UiWindow* FindUiWindow(const UiSnapshot& snapshot, const std::string& typed, std::string& error);

// The widgets that fit best, in drawing order: by label, then without case (a
// trailing "..." may be left out), by tooltip, then by the code's labels with
// "/" between them ("Albedo/##X") or the ID ("#1a2b3c4d"). `under` limits them
// to what follows that header or tree node, up to the next one at its level.
std::vector<const UiItem*> FindUiItems(const UiSnapshot& snapshot, const UiWindow& window, const std::string& typed,
    const std::string& under, const UiHash& hash, bool texts = false);

// "[button] Apply  (disabled)"
std::string DescribeUiItem(const UiItem& item);
// How `name` in a command finds it again; empty when only its ID does.
std::string UiItemName(const UiItem& item);

// Where a panel is in the operating system window: "left", "bottom", "center"...
std::string UiArea(const UiRect& rect, const UiRect& viewport);
}
