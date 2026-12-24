#include "pch.h"
#include "Editor/Commands/EditorCommandScene.h"

#include "Core/Component.h"
#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Components/Terrain/Volume/VolumeTerrain.h"
#include "Core/Components/Transform.h"
#include "Core/Rendering/Textures/TextureResidency.h"
#include "Core/Runtime/Game.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Editor/Commands/EditorCommandText.h"
#include "Editor/Core/View/Views/AssetsExplorerView.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/SceneView.h"
#include "Editor/GameBuildManager.h"
#include "Editor/State/EditorState.h"

#include <algorithm>
#include <cstdlib>

namespace Engine::Editor
{
using namespace Engine::Commands;
using Engine::Core::Component;
using Engine::Core::Object;

namespace
{
std::vector<Object*> Siblings(const Object& object)
{
    if (object.Parent) return object.Parent->Children;
    std::vector<Object*> roots;
    if (object.GetScene())
        for (const auto& candidate : object.GetScene()->GetObjects())
            if (candidate && !candidate->Parent) roots.push_back(candidate.get());
    return roots;
}

std::string ShownName(const Object& object) { return object.name.empty() ? "(unnamed)" : object.name; }

// "Lamp[2]" -> "Lamp", 2. Without a number, 0.
std::pair<std::string, int> SplitNumber(const std::string& text)
{
    const size_t open = text.rfind('[');
    if (open == std::string::npos || open == 0 || text.back() != ']') return { text, 0 };
    char* end = nullptr;
    const long number = std::strtol(text.c_str() + open + 1, &end, 10);
    if (*end != ']' || number < 1) return { text, 0 };
    return { text.substr(0, open), static_cast<int>(number) };
}

bool EndsWith(const std::string& text, const std::string& ending)
{
    return text.size() >= ending.size() && text.compare(text.size() - ending.size(), ending.size(), ending) == 0;
}

std::string PathLines(const std::vector<Object*>& objects)
{
    std::string text;
    for (size_t index = 0; index < objects.size() && index < 12; ++index) text += "\n  " + ObjectPath(*objects[index]);
    if (objects.size() > 12) text += "\n  and " + std::to_string(objects.size() - 12) + " more";
    return text;
}
}

Engine::Scene::Scene* CommandScene(const EditorCommandContext& context, std::string& error)
{
    if (context.state.IsSceneLoadPending())
    {
        error = "A scene is still loading. 'engine wait' waits for it.";
        return nullptr;
    }
    Engine::Scene::Scene* scene = context.state.GetActiveDocumentScene();
    if (!scene) error = "No scene is open.";
    return scene;
}

std::string LoadingStatus(const EditorCommandContext& context)
{
    const PlayState play = context.build.GetPlayState();
    if (play == PlayState::Playing || play == PlayState::Paused)
    {
        auto* game = context.game ? context.game() : nullptr;
        return game && game->GetScene().ScriptsHeld() ? "the world, before scripts start" : std::string();
    }
    std::string error;
    const auto* scene = CommandScene(context, error);
    if (!scene) return {};
    for (const auto& object : scene->GetObjects())
    {
        if (!object || !object->IsEnabledInHierarchy()) continue;
        for (const auto* component : object->Components)
        {
            if (!component) continue;
            // Its IsReadyForPlay is about the game's camera.
            if (const auto* terrain = dynamic_cast<const Engine::Components::TerrainManager*>(component))
            {
                if (std::string status = terrain->EditorLoadingStatus(); !status.empty()) return status;
            }
            // A terrain without a manager: its ground is meshed on workers.
            else if (const auto* volume = dynamic_cast<const Engine::Components::VolumeTerrain*>(component);
                volume && !volume->HasManager() && !volume->ChunksReady())
                return ObjectPath(*object) + ": terrain meshes";
            else if (!component->IsReadyForPlay())
            {
                const std::string reason = component->NotReadyReason();
                return ObjectPath(*object) + (reason.empty() ? std::string() : ": " + reason);
            }
        }
    }
    return {};
}

bool LoadingWait::IsDone(EditorCommandContext& context)
{
    const auto now = Clock::now();
    const uint64_t uploads = Engine::Rendering::TextureResidency::Snapshot().uploads;
    m_status = LoadingStatus(context);
    if (m_status.empty() && uploads != m_uploads) m_status = "textures";
    m_uploads = uploads;
    if (!m_status.empty()) m_quietSince = now;
    // Also covers the frames a camera that just moved needs to ask for its surroundings.
    if (now - m_quietSince >= std::chrono::milliseconds(500)) return true;
    if (now - m_shown >= std::chrono::seconds(5) && !m_status.empty())
    {
        m_shown = now;
        context.progress = "Loading " + m_status;
    }
    return false;
}

double LoadingWait::Seconds() const
{
    return std::chrono::duration<double>(Clock::now() - m_start).count();
}

SceneView* CommandSceneView(const EditorCommandContext& context, std::string& error)
{
    Engine::Scene::Scene* scene = CommandScene(context, error);
    if (!scene) return nullptr;
    for (const auto& panel : context.state.GetPanels())
        if (auto* view = dynamic_cast<SceneView*>(panel.get()); view && view->GetScene() == scene)
        {
            view->SetOpen(true);
            return view;
        }
    error = "This document has no Scene View.";
    return nullptr;
}

void ShowPointer(const EditorCommandContext& context, const View& view, float x, float y, bool down, bool click)
{
    const PreferencesView* preferences = context.state.GetPreferences();
    if (preferences && !preferences->GetSettings().commandPointer) return;
    const View::ScreenRect& rect = view.GetScreenRect();
    if (!view.IsRenderVisible() || rect.right <= rect.left) return;
    const CommandPointer::Point position{ rect.left + x * (rect.right - rect.left), rect.top + y * (rect.bottom - rect.top) };
    CommandPointer& pointer = context.state.GetCommandPointer();
    if (click) pointer.Click(position);
    if (!click || down) pointer.Update(position, down);
}

std::string ResolveAsset(const EditorCommandContext& context, const std::string& typed,
    const std::string& callerDirectory, std::string& error)
{
    namespace fs = std::filesystem;
    std::error_code ignored;
    const fs::path assets = context.state.GetAssets() ? fs::path(context.state.GetAssets()->GetAssetsPath()) : fs::path();
    fs::path found = fs::path(context.ResolvePath(typed, callerDirectory));
    if (!fs::exists(found, ignored) && !assets.empty())
    {
        fs::path relative = fs::u8path(typed).lexically_normal();
        if (!relative.is_absolute() && !relative.empty() && Lower(relative.begin()->string()) == "assets")
            relative = relative.lexically_relative(*relative.begin());
        found = assets / relative;
    }
    if (typed.empty() || !fs::exists(found, ignored))
    {
        error = "Asset not found: " + typed + ". 'engine asset find <name>' searches for one.";
        return {};
    }
    if (assets.empty()) return found.string();
    const fs::path inside = fs::weakly_canonical(found, ignored).lexically_relative(fs::weakly_canonical(assets, ignored));
    if (inside.empty() || *inside.begin() == "..") return found.string();
    return inside == "." ? assets.string() : (assets / inside).lexically_normal().string();
}

std::string AssetReference(const EditorCommandContext& context, const std::string& path)
{
    namespace fs = std::filesystem;
    if (path.empty() || !context.state.GetAssets()) return path;
    std::error_code ignored;
    const fs::path inside = fs::weakly_canonical(path, ignored).lexically_relative(
        fs::weakly_canonical(context.state.GetAssets()->GetAssetsPath(), ignored));
    return inside.empty() || *inside.begin() == ".." ? path : (fs::path("Assets") / inside).generic_string();
}

std::string ObjectPath(const Object& object)
{
    std::string path = ShownName(object);
    int number = 0, count = 0;
    for (const Object* sibling : Siblings(object))
    {
        if (!sibling || sibling->name != object.name) continue;
        ++count;
        if (sibling == &object) number = count;
    }
    if (count > 1) path += "[" + std::to_string(number) + "]";
    return object.Parent ? ObjectPath(*object.Parent) + "/" + path : path;
}

Object* FindObject(Engine::Scene::Scene& scene, const std::string& name, std::string& error)
{
    if (name.size() > 1 && name[0] == '#')
    {
        Object* object = scene.FindObjectById(std::strtoull(name.c_str() + 1, nullptr, 10));
        if (!object) error = "No object has the id " + name + ". Ids change when a scene loads and after an undo.";
        return object;
    }
    std::vector<Object*> named, similar;
    const std::string wanted = Lower(name);
    const std::string last = wanted.substr(wanted.rfind('/') + 1);
    const std::string lastName = SplitNumber(last).first;
    for (const auto& object : scene.GetObjects())
    {
        if (!object) continue;
        const std::string candidate = Lower(ShownName(*object));
        // A path costs a walk over the siblings, so it is built only for names that fit.
        if (candidate == last || candidate == lastName || EndsWith(wanted, candidate))
        {
            const std::string path = ObjectPath(*object);
            if (path == name) return object.get();
            const std::string lower = Lower(path);
            if (candidate == wanted || lower == wanted || EndsWith(lower, "/" + wanted)) named.push_back(object.get());
        }
        else if (similar.size() < 12 && !last.empty() && candidate.find(last) != std::string::npos)
            similar.push_back(object.get());
    }
    if (named.size() == 1) return named.front();
    if (named.empty())
        error = "No object '" + name + "'." + (similar.empty() ? " 'engine object list' shows them."
            : " Similar:" + PathLines(similar));
    else error = "'" + name + "' could be several objects:" + PathLines(named);
    return nullptr;
}

std::vector<Object*> FindObjects(Engine::Scene::Scene& scene, const std::vector<std::string>& names, std::string& error)
{
    std::vector<Object*> objects;
    for (const auto& name : names)
    {
        Object* object = FindObject(scene, name, error);
        if (!object) return {};
        if (std::find(objects.begin(), objects.end(), object) == objects.end()) objects.push_back(object);
    }
    return objects;
}

Component* FindComponent(Object& object, const std::string& name, std::string& error)
{
    const auto [type, number] = SplitNumber(name);
    const std::string wanted = Lower(type);
    if (wanted == "transform") return &object.transform;
    std::vector<std::string> types;
    int count = 0;
    for (Component* component : object.Components)
    {
        if (!component) continue;
        types.push_back(ComponentName(object, *component));
        if (Lower(component->GetTypeName()) == wanted && ++count == std::max(number, 1)) return component;
    }
    error = ObjectPath(object) + " has no " + name + " component. It has " +
        (types.empty() ? std::string("only a Transform.") : "Transform, " + Joined(types) + ".");
    return nullptr;
}

std::string ComponentName(const Object& object, const Component& component)
{
    const std::string type = component.GetTypeName();
    int number = 0, count = 0;
    for (const Component* candidate : object.Components)
    {
        if (!candidate || candidate->GetTypeName() != type) continue;
        ++count;
        if (candidate == &component) number = count;
    }
    return count > 1 ? type + "[" + std::to_string(number) + "]" : type;
}

bool SplitField(const std::string& text, std::string& component, std::string& field)
{
    const size_t dot = text.find('.');
    component = text.substr(0, dot);
    field = dot == std::string::npos ? std::string() : text.substr(dot + 1);
    return !component.empty() && !field.empty();
}

std::string SetComponentField(const EditorCommandContext& context, Component& component,
    const std::string& path, const std::string& text, std::string& error)
{
    const std::string type = component.GetTypeName();
    JsonValue data = component.Serialize();
    std::string field = path;
    const JsonValue* current = FindJsonPath(data, field);
    if (!current)
    {
        // The end of one field's path is enough.
        std::vector<std::pair<std::string, JsonValue>> leaves;
        FlattenJson(data, "", leaves);
        std::vector<std::string> matches, all;
        for (const auto& [leaf, value] : leaves)
        {
            if (EndsWith(Lower(leaf), "." + Lower(path))) matches.push_back(leaf);
            if (leaf != "type") all.push_back(leaf);
        }
        if (matches.size() != 1)
        {
            const std::string similar = Similar(all, path);
            error = type + " has no field '" + path + "'." + (!similar.empty() ? similar
                : all.size() <= 24 ? " It has " + Joined(all) + "."
                : " 'engine component get <object> " + type + "' shows its fields.");
            return {};
        }
        field = matches.front();
        current = FindJsonPath(data, field);
    }
    const JsonValue before = *current;
    JsonValue value;
    if (Lower(field) == "type") { error = "A component's type cannot be changed."; return {}; }
    if (!ConvertToTypeOf(before, text, value, error)) return {};
    if (!SetJsonPath(data, field, value)) { error = "Could not set " + field + "."; return {}; }

    Object* owner = component.Owner;
    component.Deserialize(data);
    component.MarkConfigurationDirty();
    PropertiesView& properties = *context.state.GetProperties();
    using Engine::Components::Transform;
    if (auto* transform = dynamic_cast<Transform*>(&component); transform && owner)
    {
        const std::string channel = Lower(field.substr(0, field.find('.')));
        properties.NotifyTransformEdited(*owner, static_cast<uint8_t>(channel == "position" ? Transform::EditorPosition
            : channel == "rotation" ? Transform::EditorRotation : Transform::EditorScale));
    }
    else if (owner) properties.NotifyEdited(*owner);

    const JsonValue written = component.Serialize();
    const JsonValue* after = FindJsonPath(written, field);
    const std::string now = ValueText(after ? *after : value);
    return type + "." + field + " = " + now + "  (was " + ValueText(before) + ")" +
        (now == ValueText(Tidy(value)) ? "" : "  [" + ValueText(value) + " was adjusted]");
}

bool ParsePoints(const std::vector<std::string>& texts, std::vector<glm::vec3>& points, std::string& error)
{
    for (const auto& text : texts)
    {
        glm::dvec3 point;
        if (!ParseVector(text, point)) { error = "'" + text + "' is not a point. Write x,y,z in the mesh's space."; return false; }
        points.emplace_back(point);
    }
    return true;
}

bool ReadRanges(const std::vector<std::string>& texts, size_t count, std::vector<uint32_t>& ids, std::string& error)
{
    for (const auto& text : texts)
    {
        char* end = nullptr;
        const unsigned long first = std::strtoul(text.c_str(), &end, 10);
        unsigned long last = first;
        bool valid = end != text.c_str();
        if (valid && *end == '-')
        {
            const char* second = end + 1;
            last = std::strtoul(second, &end, 10);
            valid = end != second;
        }
        if (!valid || *end || last < first) { error = "'" + text + "' is not a number or a range like 4-9."; return false; }
        if (last >= count) { error = "There is no element " + std::to_string(last) + "; the last is " + std::to_string(count ? count - 1 : 0) + "."; return false; }
        for (unsigned long id = first; id <= last; ++id) ids.push_back(static_cast<uint32_t>(id));
    }
    return true;
}

CommandOutcome FinishEdit(EditorCommandContext& context, std::string text, JsonValue data)
{
    const PlayState play = context.build.GetPlayState();
    if (play == PlayState::Playing || play == PlayState::Paused)
        return CommandResult::Success(text + "\nPlay mode is on: the change is lost when it stops.", std::move(data));
    // The panels take the edit over when they draw; then a job compares the scenes.
    const uint64_t start = context.frame;
    return CommandOutcome::Poll([&context, start, text, data]() -> std::optional<CommandResult>
    {
        const uint64_t frames = context.frame - start;
        if (frames < 3 || (frames < 600 && !context.state.IsSceneEditSettled())) return std::nullopt;
        JsonValue result = data;
        result.Set("unsaved", JsonValue(context.state.HasActiveDocumentUnsavedChanges()));
        return CommandResult::Success(text, std::move(result));
    });
}

CommandOutcome SaveAfter(EditorCommandContext& context, CommandOutcome outcome, bool save)
{
    if (!save) return outcome;
    // The save runs on a worker: the answer waits for it.
    const auto done = std::make_shared<std::optional<CommandResult>>();
    const auto before = std::make_shared<uint64_t>(0);
    return CommandOutcome::Poll([&context, outcome = std::move(outcome), done, before]() -> std::optional<CommandResult>
    {
        EditorState& state = context.state;
        if (!*done)
        {
            *done = outcome.result ? outcome.result : outcome.poll();
            if (!*done || !(*done)->Ok()) return *done;
            if (state.GetCurrentScenePath().empty())
                return CommandResult::Failure("Done, but the scene has no file yet. Use 'engine scene save-as <path>'.");
            *before = state.GetLastSceneSave().serial;
            if (!state.SaveMainSceneNow()) return CommandResult::Failure("Done, but the scene could not be saved.");
        }
        const auto& save = state.GetLastSceneSave();
        if (save.serial == *before || state.IsSceneSaveRunning()) return std::nullopt;
        if (!save.succeeded) return CommandResult::Failure("Done, but the scene could not be saved: " + save.message);
        (*done)->text += "\nSaved " + save.path;
        return *done;
    });
}

JsonValue ObjectPaths(const std::vector<Object*>& objects)
{
    JsonValue paths = JsonValue::MakeArray();
    for (const Object* object : objects) paths.Push(JsonValue(ObjectPath(*object)));
    JsonValue data = JsonValue::MakeObject();
    data.Set("objects", std::move(paths));
    return data;
}

std::string ListNames(const std::vector<Object*>& objects)
{
    std::vector<std::string> names;
    for (size_t index = 0; index < objects.size() && index < 6; ++index) names.push_back(ObjectPath(*objects[index]));
    if (objects.size() > 6) names.push_back("and " + std::to_string(objects.size() - 6) + " more");
    return Joined(names);
}

JsonValue Vector(const glm::dvec3& value)
{
    JsonValue vector = JsonValue::MakeArray();
    vector.Push(JsonValue(value.x)).Push(JsonValue(value.y)).Push(JsonValue(value.z));
    return Tidy(vector);
}

JsonValue Degrees(const glm::vec3& radians)
{
    return Vector(glm::round(glm::degrees(glm::dvec3(radians)) * 1e4) / 1e4);
}

bool ParseVector(const std::string& text, glm::dvec3& value)
{
    JsonValue parsed;
    std::string error;
    if (!ConvertToTypeOf(Vector(glm::dvec3(0.)), text, parsed, error) || parsed.ArraySize() != 3) return false;
    value = { parsed.ArrayAt(0).AsDouble(), parsed.ArrayAt(1).AsDouble(), parsed.ArrayAt(2).AsDouble() };
    return true;
}

CommandArgument ObjectArgument(bool required)
{
    return { "object", ArgumentType::String, "a path (Parent/Child), a name only one object has, or #id", required, true };
}
}
