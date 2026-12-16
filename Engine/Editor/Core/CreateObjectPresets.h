#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Engine::Core { class Object; }
namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
struct CreateObjectItem;
struct EditorUiContextMenuResult;

// What the Create menus and `engine object create` can make: an empty object,
// primitives, 2D, particles, lighting, and the project's items (EditorExtensions.h).
struct CreateObjectPreset
{
    std::string name;
    std::string menu;     // the submenu it is in; empty: the Create menu itself
    std::string failure;  // why create returned null
    std::function<Engine::Core::Object*(Engine::Scene::Scene&)> create;
    bool editPath = false; // its points are placed with the Scene View's path tool
};

std::vector<CreateObjectPreset> CreateObjectPresets();
// Ignores case, spaces and dashes: "light-probe" finds "Light Probe".
// Null with the reason in error.
Engine::Core::Object* CreateObjectFromPreset(Engine::Scene::Scene& scene,
    std::string_view name, std::string& error, bool* editPath = nullptr);
// The preset picked in a Create menu; empty when none was.
std::string PresetFromMenu(const EditorUiContextMenuResult& menu);
// The engine's own entries in the project item list (the lights).
std::vector<CreateObjectItem> BuiltInCreateItems();
}
