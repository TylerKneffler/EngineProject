#include "Editor/Commands/SceneChanges.h"

#include "Core/Commands/CommandRegistry.h"
#include "Editor/Commands/EditorCommandText.h"

#include <algorithm>
#include <map>
#include <utility>

namespace Engine::Editor
{
using Engine::Serialization::JsonValue;

namespace
{
std::string Short(const JsonValue& value)
{
    std::string text = ValueText(value);
    if (text.size() > 60) text = text.substr(0, 57) + "...";
    return text.empty() ? "\"\"" : text;
}

bool Same(const JsonValue& left, const JsonValue& right)
{
    return Engine::Serialization::JsonWriteCompact(left) == Engine::Serialization::JsonWriteCompact(right);
}

void DescribeFields(const JsonValue& before, const JsonValue& after, const std::string& prefix,
    std::vector<std::string>& changes)
{
    std::vector<std::pair<std::string, JsonValue>> left, right;
    Engine::Commands::FlattenJson(before, "", left);
    Engine::Commands::FlattenJson(after, "", right);
    std::map<std::string, const JsonValue*> old;
    for (const auto& [path, value] : left) old[path] = &value;
    for (const auto& [path, value] : right)
    {
        const auto found = old.find(path);
        if (found == old.end()) { changes.push_back(prefix + path + " set to " + Short(value)); continue; }
        if (!Same(*found->second, value))
            changes.push_back(prefix + path + " " + Short(*found->second) + " -> " + Short(value));
        old.erase(found);
    }
    for (const auto& [path, value] : old) changes.push_back(prefix + path + " removed (was " + Short(*value) + ")");
}

struct Pair { int before = -1, after = -1; };   // -1: no partner

// Entries with the same label, in order.
std::vector<Pair> Match(const std::vector<std::string>& before, const std::vector<std::string>& after)
{
    std::vector<Pair> pairs;
    std::vector<bool> used(before.size());
    for (size_t index = 0; index < after.size(); ++index)
    {
        Pair pair{ -1, static_cast<int>(index) };
        for (size_t candidate = 0; candidate < before.size() && pair.before < 0; ++candidate)
            if (!used[candidate] && before[candidate] == after[index]) pair.before = static_cast<int>(candidate);
        if (pair.before >= 0) used[pair.before] = true;
        pairs.push_back(pair);
    }
    // One gone and one new at the same place among as many siblings: renamed.
    if (before.size() == after.size())
        for (Pair& pair : pairs)
            if (pair.before < 0 && !used[pair.after]) { pair.before = pair.after; used[pair.after] = true; }
    for (size_t index = 0; index < before.size(); ++index)
        if (!used[index]) pairs.push_back({ static_cast<int>(index), -1 });
    return pairs;
}

std::vector<std::string> Labels(const JsonValue& list, const char* key)
{
    std::vector<std::string> labels;
    for (size_t index = 0; index < list.ArraySize(); ++index)
    {
        const JsonValue& item = list.ArrayAt(index);
        std::string label = item[key].AsString();
        // A prefab instance that keeps its prefab's name has none of its own.
        if (label.empty())
        {
            label = item["prefab"].AsString();
            label = label.substr(label.find_last_of("/\\") + 1);
            label = label.substr(0, label.rfind('.'));
        }
        labels.push_back(label.empty() ? "(unnamed)" : label);
    }
    return labels;
}

// A prefab instance stores its overrides as a list of { path, value }; by path
// they compare field by field.
void NameOverrides(JsonValue& object)
{
    const JsonValue patches = std::as_const(object)["prefabOverrides"];
    if (!patches.IsArray()) return;
    JsonValue named = JsonValue::MakeObject();
    for (size_t index = 0; index < patches.ArraySize(); ++index)
    {
        const JsonValue& patch = patches.ArrayAt(index);
        std::string name;
        for (size_t step = 0; step < patch["path"].ArraySize(); ++step)
        {
            const JsonValue& part = patch["path"].ArrayAt(step);
            name += (name.empty() ? "" : ".") + (part.Has("key") ? part["key"].AsString() : ValueText(part["index"]));
        }
        named.Set(name, patch.Has("value") ? patch["value"] : JsonValue("(removed)"));
    }
    object.Erase("prefabOverrides");
    object.Set("override", std::move(named));
}

void DescribeObjects(const JsonValue& before, const JsonValue& after, const std::string& parent,
    std::vector<std::string>& changes);

void DescribeObject(const JsonValue& before, const JsonValue& after, const std::string& path,
    std::vector<std::string>& changes)
{
    if (Same(before, after)) return;
    const std::string oldPrefab = before["prefab"].AsString(), newPrefab = after["prefab"].AsString();
    if (oldPrefab.empty() != newPrefab.empty())
    {
        // Everything else only moves between the object and the prefab file.
        changes.push_back(path + (oldPrefab.empty() ? ": became an instance of " + newPrefab : ": unpacked from " + oldPrefab));
        return;
    }
    JsonValue left = before, right = after;
    for (const char* nested : { "components", "children" }) { left.Erase(nested); right.Erase(nested); }
    NameOverrides(left);
    NameOverrides(right);
    DescribeFields(left, right, path + ": ", changes);
    const JsonValue& oldComponents = before["components"];
    const JsonValue& newComponents = after["components"];
    const auto oldTypes = Labels(oldComponents, "type"), newTypes = Labels(newComponents, "type");
    int previous = -1;
    bool reordered = false;
    for (const Pair& pair : Match(oldTypes, newTypes))
    {
        if (pair.before >= 0 && pair.after >= 0 && oldTypes[pair.before] == newTypes[pair.after])
        {
            reordered = reordered || pair.before < previous;
            previous = pair.before;
            DescribeFields(oldComponents.ArrayAt(pair.before), newComponents.ArrayAt(pair.after),
                path + ": " + newTypes[pair.after] + ".", changes);
            continue;
        }
        if (pair.before >= 0) changes.push_back(path + ": removed component " + oldTypes[pair.before]);
        if (pair.after >= 0) changes.push_back(path + ": added component " + newTypes[pair.after]);
    }
    if (reordered) changes.push_back(path + ": components reordered");
    DescribeObjects(before["children"], after["children"], path + "/", changes);
}

void DescribeObjects(const JsonValue& before, const JsonValue& after, const std::string& parent,
    std::vector<std::string>& changes)
{
    const auto oldNames = Labels(before, "name"), newNames = Labels(after, "name");
    int previous = -1;
    bool reordered = false;
    for (const Pair& pair : Match(oldNames, newNames))
    {
        if (pair.before < 0) changes.push_back("Added " + parent + newNames[pair.after]);
        else if (pair.after < 0) changes.push_back("Removed " + parent + oldNames[pair.before]);
        else
        {
            reordered = reordered || pair.before < previous;
            previous = pair.before;
            DescribeObject(before.ArrayAt(pair.before), after.ArrayAt(pair.after), parent + newNames[pair.after], changes);
        }
    }
    if (reordered) changes.push_back("Reordered the objects " +
        (parent.empty() ? std::string("of the scene") : "in " + parent.substr(0, parent.size() - 1)));
}
}

std::vector<std::string> DescribeSceneChanges(const JsonValue& before, const JsonValue& after)
{
    std::vector<std::string> changes;
    DescribeObjects(before["objects"], after["objects"], "", changes);
    JsonValue left = before, right = after;
    left.Erase("objects");
    right.Erase("objects");
    DescribeFields(left, right, "Scene: ", changes);
    return changes;
}
}
