#pragma once

#include "Core/Components/Animation/ControlRig.h"
#include "Editor/UI/IEditorUi.h"
#include <string>
#include <utility>
#include <vector>

namespace Engine::Components { class Camera; }

namespace Engine::Editor
{
// A control being dragged: by its place in ControlRig::controls.
struct ControlRigDrag
{
    int control = -1;
    bool moved = false;
    glm::vec2 place { 0.f };            // the handle, not held to its travel
    // One of the character's own rig instead: by its place in the rig file.
    int bone = -1;
    bool turns = false;                 // the caller's tool: turn it instead of moving it
    bool Active() const { return control >= 0 || bone >= 0; }
};

// A control rig's boards and shapes over a view, and what the mouse does with
// them. The Animation Editor keys what comes back, the Scene View saves it.
class ControlRigShapes
{
public:
    using ControlRig = Engine::Components::ControlRig;
    using Values = std::vector<std::pair<std::string, float>>;
    struct Selection
    {
        std::string control;
        std::string bone;
    };
    struct Result
    {
        bool consumed = false;          // the mouse belongs to a control
        bool chosen = false;            // a click chose the control or bone in `selection`
        Selection selection;
        Values values;                  // to set now
        bool rest = false;              // they are the parameters' own
        std::vector<std::string> finished; // the parameters whose change is complete
        bool boneMoved = false;         // the dragged bone's object has a new place
    };
    static Result Update(IEditorUi& ui, const EditorUiViewportInput& input, const ControlRig& rig,
        const Engine::Components::Camera& camera, const Selection& selection, ControlRigDrag& drag);

    // Moves the bone of a control of the character's own rig with the mouse, in the
    // plane of the view, or turns it about the line of sight. A control that may
    // only do one of them does that; what is locked stays.
    static bool DragBone(const ControlRig& rig, int bone, bool turn, const EditorUiViewportInput& input, const Engine::Components::Camera& camera);

    static constexpr glm::vec3 SelectedColor { 1.f, 1.f, .65f };
    static std::string ValueLabel(const ControlRig& rig, const ControlRig::Parameter& parameter);
    static const Engine::Components::ControlStrokes& Strokes(const ControlRig::Control& control, Engine::Components::ControlStrokes& own);
    // What a handle's place makes of the control's parameters.
    static Values ValuesAt(const ControlRig& rig, const ControlRig::Control& control, glm::vec2 place);
    // The next value of a toggle or choice.
    static Values Switched(const ControlRig& rig, const ControlRig::Control& control);
    static Values AtRest(const ControlRig& rig, const ControlRig::Control& control);
    // Mirrors are written beside what was moved, unless both were.
    static void WithMirrors(const ControlRig& rig, Values& values);
};
}
