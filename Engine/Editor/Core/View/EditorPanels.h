#pragma once

#include <string>
#include <vector>

// Opening panels by type, for the Views menu and the layout commands.
namespace Engine::Editor
{
class EditorState;
class IEditorPanel;

// The types of the Views menu that ViewFactory creates.
const std::vector<std::string>& EditorPanelTypes();

// Opens a panel ("Console", "Scene"). Of a type that exists once, the open one
// is returned with `existing` set. Null with the reason in error.
IEditorPanel* OpenEditorPanel(EditorState& state, const std::string& type, bool& existing, std::string& error);
}
