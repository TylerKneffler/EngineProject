#pragma once

#include "Editor/Commands/EditorCommandContext.h"

#include <chrono>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace Engine::Core { class Component; class Object; }
namespace Engine::Scene { class Scene; }
namespace Engine::Editor { class SceneView; class View; }

// What the commands that edit a scene share: naming objects and components, and
// finishing an edit the way the inspector does.
namespace Engine::Editor
{
// The scene to act on: the focused document's. Null with the reason in error.
Engine::Scene::Scene* CommandScene(const EditorCommandContext& context, std::string& error);

// What streams in around the Scene View's camera, or holds the running game's
// scripts (SceneSettings::waitForWorldBeforePlay); empty when nothing does.
std::string LoadingStatus(const EditorCommandContext& context);
// Waits for that, and for half a second without texture uploads: loading runs by
// the clock, so a number of frames says nothing about it. One per command.
class LoadingWait
{
public:
    // Once a frame. Shows the progress in the terminal every few seconds.
    bool IsDone(EditorCommandContext& context);
    double Seconds() const;
    const std::string& Status() const { return m_status; }
private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point m_start = Clock::now(), m_quietSince = m_start, m_shown = m_start;
    uint64_t m_uploads = 0;
    std::string m_status;
};

// The Scene View that shows it, opened when its panel was closed. Null with the
// reason in error.
SceneView* CommandSceneView(const EditorCommandContext& context, std::string& error);
// Puts the command pointer on a view's image, from 0,0 at its top left to 1,1.
// Nothing while the panel is hidden or the setting is off.
void ShowPointer(const EditorCommandContext& context, const View& view, float x, float y, bool down, bool click = false);

// A file or folder of the project: as typed (EditorCommandContext::ResolvePath)
// or below the assets folder, with "Assets/" or without. Spelled the way the
// Assets panel does when it is in there. Empty with the reason in error.
std::string ResolveAsset(const EditorCommandContext& context, const std::string& typed,
    const std::string& callerDirectory, std::string& error);
// That file the way scenes and assets should refer to it, "Assets/...", which
// holds on another computer. A file outside the project stays as it is.
std::string AssetReference(const EditorCommandContext& context, const std::string& path);

// "Parent/Child"; a sibling with the same name gets its number, "Child[2]".
std::string ObjectPath(const Engine::Core::Object& object);
// By path, by name when only one object has it, or by id ("#42").
// Null with the reason, and the candidates, in error.
Engine::Core::Object* FindObject(Engine::Scene::Scene& scene, const std::string& name, std::string& error);
// All of them, or none and the first error.
std::vector<Engine::Core::Object*> FindObjects(Engine::Scene::Scene& scene,
    const std::vector<std::string>& names, std::string& error);

// "Light", or "Light[2]" for an object's second one. "Transform" is every object's.
Engine::Core::Component* FindComponent(Engine::Core::Object& object, const std::string& name, std::string& error);
std::string ComponentName(const Engine::Core::Object& object, const Engine::Core::Component& component);
// Splits "Light.intensity" (or "Light[2].layers.0.weight") into the component and its field.
bool SplitField(const std::string& text, std::string& component, std::string& field);

// Sets one field the way the inspector does: the component is written out, changed
// and read back. `path` may be the end of a field's path. Returns what changed,
// empty with the reason in error.
std::string SetComponentField(const EditorCommandContext& context, Engine::Core::Component& component,
    const std::string& path, const std::string& text, std::string& error);

// Answers once the edit is a step in the undo history.
Engine::Commands::CommandOutcome FinishEdit(EditorCommandContext& context, std::string text,
    Engine::Commands::JsonValue data = Engine::Commands::JsonValue::MakeObject());
// Saves the main scene once the work has succeeded, when asked to.
Engine::Commands::CommandOutcome SaveAfter(EditorCommandContext& context, Engine::Commands::CommandOutcome outcome, bool save);
Engine::Commands::JsonValue ObjectPaths(const std::vector<Engine::Core::Object*>& objects);
std::string ListNames(const std::vector<Engine::Core::Object*>& objects);

// Positions as [x, y, z] and rotations in degrees, rounded so that 45 does not
// come back as 44.9999962.
Engine::Commands::JsonValue Vector(const glm::dvec3& value);
Engine::Commands::JsonValue Degrees(const glm::vec3& radians);
// "1,2,3" or "[1, 2, 3]"
bool ParseVector(const std::string& text, glm::dvec3& value);
// Points in a mesh's space, "1,2,3" each. False with the reason in error.
bool ParsePoints(const std::vector<std::string>& texts, std::vector<glm::vec3>& points, std::string& error);
// Element numbers below `count`, as "3" or "4-9". False with the reason in error.
bool ReadRanges(const std::vector<std::string>& texts, size_t count, std::vector<uint32_t>& ids, std::string& error);

// The argument the commands name an object with.
Engine::Commands::CommandArgument ObjectArgument(bool required = true);
}
