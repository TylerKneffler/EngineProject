#pragma once

#include "Core/Scene/Scene.h"

#include <glm/glm.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class SplinePath;
namespace Engine::Core { class Object; }

namespace Engine::Editor
{
class IEditorUi;
struct EditorUiViewportInput;

// Extension points through which a project's Engine/ overlay adds Scene View
// tools and Create menu entries without changing engine files. A project
// registers them in RegisterProjectEditorExtensions
// (Editor/ProjectEditorExtensions.cpp, which the project's overlay replaces),
// with its import formats (Importers/ImportExtensions.h).

// A Scene View tool that edits a selected object where it stands. Every Scene
// View makes its own instance. Runs each frame in Object mode while the path
// tool is off; the tools run in registration order until one is active, and an
// active tool hides the transform gizmo.
class ISceneObjectTool
{
public:
    struct Result
    {
        bool consumedClick = false;  // the gizmo must not see this click
        bool editActive = false;     // the scene changed this frame (undo step)
        Engine::Core::Object* select = nullptr; // the click selects this object
    };
    virtual ~ISceneObjectTool() = default;
    virtual Result Update(IEditorUi& ui, Engine::Scene::Scene& scene, Engine::Core::Object* selected,
        const EditorUiViewportInput& input, bool allowEdit) = 0;
    virtual bool IsActive(Engine::Core::Object* selected) const = 0;
    // Delete in the Scene View: removes what the tool has selected. False: the
    // next tool (then the ordinary delete) gets it.
    virtual bool DeleteSelected(Engine::Core::Object* selected) = 0;
    // The object a click on one of its runtime draw objects selects; null: not its own.
    virtual Engine::Core::Object* ResolvePick(Engine::Core::Object* /*picked*/) const { return nullptr; }
};

// An entry in the Create menus (Scene View, Hierarchy).
struct CreateObjectItem
{
    std::string menu;      // submenu; empty: the Create menu itself
    std::string label;
    std::string tooltip;
    std::string failure;   // logged when create returns null
    std::function<Engine::Core::Object*(Engine::Scene::Scene&)> create;
    bool editPath = false; // created in the Scene View: the path tool starts on
};

// How the paths of a project's component (a road) join each other in the path
// tool (SceneSplineTool).
class IPathJoints
{
public:
    // Another path's end point moving with a dragged one.
    struct Attachment
    {
        Engine::Scene::Scene::ObjectId point = 0;   // the other path's end point
        const Engine::Core::Object* path = nullptr; // its path object
        bool onCurve = false;                       // an end on the curve (else on the dragged point)
        float metres = 0.f;                         // along the curve from the anchor end (onCurve)
        bool fromStart = true;                      // the anchor: the path's first point, else its last
    };
    // Two ends that can become one path.
    struct EndJoin
    {
        Engine::Core::Object* other = nullptr;
        bool ownStart = false;     // this path's first point (else its last)
        bool otherStart = false;   // the other path's first point (else its last)
    };
    virtual ~IPathJoints() = default;
    virtual bool Handles(const SplinePath& path) const = 0;
    // The path tool's help line for these paths.
    virtual const char* HelpText() const = 0;
    // Moves position onto another path's end or line near it.
    virtual bool SnapEnd(Engine::Scene::Scene& scene, const SplinePath& path, glm::dvec3& position,
        const std::vector<const Engine::Core::Object*>* ignore = nullptr) const = 0;
    virtual std::vector<Attachment> FindAttachments(Engine::Scene::Scene& scene, const SplinePath& path,
        const Engine::Core::Object& dragged) const = 0;
    virtual void MoveAttachments(Engine::Scene::Scene& scene, const SplinePath& path,
        const std::vector<Attachment>& attachments, const glm::dvec3& position) const = 0;
    // reason: why the ends that meet there cannot join.
    virtual EndJoin FindEndJoin(Engine::Scene::Scene& scene, const SplinePath& path,
        const Engine::Core::Object& endPoint, std::string* reason = nullptr) const = 0;
    virtual bool Join(Engine::Scene::Scene& scene, SplinePath& path, const EndJoin& join) const = 0;
};

class EditorExtensions
{
public:
    using SceneToolFactory = std::function<std::unique_ptr<ISceneObjectTool>()>;
    static void RegisterSceneTool(SceneToolFactory factory);
    static void RegisterCreateItem(CreateObjectItem item);
    static void RegisterPathJoints(std::unique_ptr<IPathJoints> joints);

    static std::vector<std::unique_ptr<ISceneObjectTool>> CreateSceneTools();
    static const std::vector<CreateObjectItem>& CreateItems();
    // The joints of a path's component; null for a plain path.
    static const IPathJoints* FindPathJoints(const SplinePath& path);
};
}
