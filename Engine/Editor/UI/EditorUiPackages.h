#pragma once

#include <memory>
#include <string>
#include <vector>

namespace Engine::Editor
{
class IEditorUiBackend;

// The UI packages the editor can run with. Each implements IEditorUiBackend (window, input, rendering, the panels'
// IEditorUi) and Gui.h; no other code knows which one runs. The project setting EditorUi names it,
// --editor-ui <name> does for one run ("engine editor open --ui <name>"); a change needs a restart.
struct EditorUiPackage
{
    const char* name;           // as in the project file and on the command line
    const char* label;          // as in Preferences
    bool scales;                // draws sharp at any display scaling; without it Windows enlarges the whole window
    std::unique_ptr<IEditorUiBackend> (*create)();
};

const std::vector<EditorUiPackage>& EditorUiPackages();
// Null for an unknown name. Upper and lower case do not matter.
const EditorUiPackage* FindEditorUiPackage(const std::string& name);
// The first package for an empty or unknown name.
std::unique_ptr<IEditorUiBackend> CreateEditorUiBackend(const std::string& name);
// The one made last, so the one this editor runs on. Null before that.
const EditorUiPackage* RunningEditorUiPackage();
}
