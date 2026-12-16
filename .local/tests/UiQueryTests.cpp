#include "Editor/Commands/UiQuery.h"

#include <cstdio>

using namespace Engine::Editor;

static int failures = 0;
#define CHECK(condition) \
    do { if (!(condition)) { ++failures; std::printf("FAILED %s:%d  %s\n", __FILE__, __LINE__, #condition); } } while (false)

// Any hash of the parent and the label will do.
static uint32_t Hash(const std::string& label, uint32_t parent)
{
    uint32_t hash = 2166136261u ^ parent * 31u;
    for (const unsigned char character : label) hash = (hash ^ character) * 16777619u;
    return hash ? hash : 1u;
}

static UiItem Item(UiItemKind kind, const std::string& label, int window, std::vector<uint32_t> path)
{
    UiItem item;
    item.kind = kind;
    item.label = label;
    item.window = window;
    item.id = kind == UiItemKind::Text ? 0 : Hash(label, path.back());
    item.path = std::move(path);
    return item;
}

int main()
{
    UiSnapshot snapshot;
    const auto window = [&](const std::string& name, UiWindowKind kind, bool front)
    {
        UiWindow entry;
        entry.name = name;
        entry.kind = kind;
        entry.id = Hash(name, 0);
        entry.front = front;
        snapshot.windows.push_back(entry);
        return entry.id;
    };
    const uint32_t bar = window("##MainMenuBar", UiWindowKind::MenuBar, true);
    const uint32_t properties = window("Properties", UiWindowKind::Window, true);
    window("Scene###Scene", UiWindowKind::Window, false);
    window("##Combo_00", UiWindowKind::Popup, true);
    window("level.scene *###Document", UiWindowKind::Window, true);

    std::string error;
    CHECK(FindUiWindow(snapshot, "properties", error) == &snapshot.windows[1]);
    CHECK(FindUiWindow(snapshot, "Scene", error) == &snapshot.windows[2]);
    CHECK(FindUiWindow(snapshot, "menubar", error) == &snapshot.windows[0]);
    CHECK(FindUiWindow(snapshot, "level.scene", error) == &snapshot.windows[4]);
    CHECK(!FindUiWindow(snapshot, "popup", error) && !error.empty());
    snapshot.popups = { 3 };
    CHECK(FindUiWindow(snapshot, "popup", error) == &snapshot.windows[3]);
    error.clear();
    CHECK(!FindUiWindow(snapshot, "Prop", error) && error.find("Properties") != std::string::npos);

    const uint32_t light = Hash("Light", properties), color = Hash("Color", light), mesh = Hash("Mesh", properties);
    snapshot.items = {
        Item(UiItemKind::Menu, "Tools", 0, { bar }),
        Item(UiItemKind::Tree, "Light", 1, { properties }),
        Item(UiItemKind::Checkbox, "Cast shadow", 1, { properties, light }),
        Item(UiItemKind::Field, "Color##X", 1, { properties, light, color }),
        Item(UiItemKind::Field, "##value", 1, { properties, light, Hash("Range", light) }),
        Item(UiItemKind::Tree, "Mesh", 1, { properties }),
        Item(UiItemKind::Text, "Cast shadow", 1, { properties, mesh }),
        Item(UiItemKind::Checkbox, "Cast shadow", 1, { properties, mesh }),
        Item(UiItemKind::Button, "Optimize...", 1, { properties, mesh }) };
    snapshot.items[8].tooltip = "Make it smaller";

    const UiWindow& panel = snapshot.windows[1];
    const auto find = [&](const std::string& typed, const std::string& under = {}, bool texts = false)
    { return FindUiItems(snapshot, panel, typed, under, Hash, texts); };
    CHECK(find("Cast shadow").size() == 2);
    CHECK(find("Cast shadow", {}, true).size() == 3);
    CHECK(find("cast shadow", "Mesh").size() == 1 && find("cast shadow", "Mesh")[0] == &snapshot.items[7]);
    CHECK(find("Cast shadow", "Light").size() == 1 && find("Cast shadow", "Light")[0] == &snapshot.items[2]);
    CHECK(find("optimize").size() == 1 && find("Make it smaller").size() == 1);
    CHECK(find("Color").size() == 1);
    CHECK(find("Range").size() == 1 && find("Range")[0] == &snapshot.items[4]);
    CHECK(find("Range/##value").size() == 1 && find("Light/Range/##value").size() == 1);
    CHECK(find("Mesh/Range").empty() && find("Tools").empty() && find("nothing").empty());
    char id[16];
    std::snprintf(id, sizeof(id), "#%08x", snapshot.items[8].id);
    CHECK(find(id).size() == 1 && find(id)[0] == &snapshot.items[8]);

    UiItem combo = Item(UiItemKind::Combo, "Operation", 1, { properties });
    combo.value = "Union";
    CHECK(DescribeUiItem(combo) == "[combo] Operation = Union");
    combo.enabled = false;
    CHECK(DescribeUiItem(combo) == "[combo] Operation = Union  (disabled)");
    CHECK(DescribeUiItem(snapshot.items[1]) == "[tree] Light  (closed)");
    CHECK(VisibleLabel("Apply##2") == "Apply" && VisibleLabel("##x").empty());

    const UiRect screen{ 0.f, 0.f, 1000.f, 800.f };
    CHECK(UiArea({ 0.f, 0.f, 200.f, 800.f }, screen) == "left");
    CHECK(UiArea({ 200.f, 600.f, 700.f, 800.f }, screen) == "bottom");
    CHECK(UiArea({ 800.f, 600.f, 1000.f, 800.f }, screen) == "bottom right");
    CHECK(UiArea({ 200.f, 0.f, 800.f, 550.f }, screen) == "center");

    if (!failures) std::printf("UiQuery tests passed\n");
    return failures ? 1 : 0;
}
