#include "pch.h"
#include "Editor/Core/Animation/ControlRigShapes.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Core/UI/Gui/Gui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Engine::Editor
{
using Engine::Components::ControlRig;
using Engine::Components::ControlShape;
using Engine::Components::ControlStrokes;
using Kind = ControlRig::ControlKind;

namespace
{
float DistanceToLine(const glm::vec2& point, const glm::vec2& a, const glm::vec2& b)
{
    const glm::vec2 along = b - a;
    const float length = glm::dot(along, along);
    return glm::distance(point, a + along * (length > 1e-6f ? std::clamp(glm::dot(point - a, along) / length, 0.f, 1.f) : 0.f));
}

// A bone without a shape of its own, as Blender draws it: from the origin to y = 1.
const std::vector<std::vector<glm::vec3>>& BoneLines()
{
    static const std::vector<std::vector<glm::vec3>> lines = []
    {
        const glm::vec3 ring[]{ { .1f, .1f, 0.f }, { 0.f, .1f, .1f }, { -.1f, .1f, 0.f }, { 0.f, .1f, -.1f } };
        std::vector<std::vector<glm::vec3>> made{ { ring[0], ring[1], ring[2], ring[3], ring[0] } };
        for (const auto& corner : ring) made.push_back({ glm::vec3(0.f), corner, { 0.f, 1.f, 0.f } });
        return made;
    }();
    return lines;
}
}

std::string ControlRigShapes::ValueLabel(const ControlRig& rig, const ControlRig::Parameter& parameter)
{
    const float value = rig.GetValue(parameter.name);
    if (parameter.kind == ControlRig::ParameterKind::Toggle) return value > (parameter.minimum + parameter.maximum) * .5f ? "on" : "off";
    if (const size_t choice = static_cast<size_t>(std::max(0.f, value - parameter.minimum));
        parameter.kind == ControlRig::ParameterKind::Choice && choice < parameter.choices.size()) return parameter.choices[choice];
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", value);
    return text;
}

const ControlStrokes& ControlRigShapes::Strokes(const ControlRig::Control& control, ControlStrokes& own)
{
    if (control.shape != ControlShape::Custom || control.points.size() < 2) return ControlShapeStrokes(control.shape);
    own = { control.points };
    return own;
}

ControlRigShapes::Values ControlRigShapes::ValuesAt(const ControlRig& rig, const ControlRig::Control& control, glm::vec2 place)
{
    Values values;
    const auto add = [&](const std::string& name, float at, float travel, bool flipped)
    {
        if (const auto* parameter = rig.FindParameter(name); parameter && travel > 1e-6f)
            values.emplace_back(name, ControlRig::FromHandle(*parameter, at / travel * (flipped ? -1.f : 1.f)));
    };
    add(control.xParameter, place.x, control.travel.x, control.invertX);
    add(control.yParameter, place.y, control.travel.y, control.invertY);
    return values;
}

ControlRigShapes::Values ControlRigShapes::Switched(const ControlRig& rig, const ControlRig::Control& control)
{
    const auto* parameter = rig.FindParameter(control.xParameter.empty() ? control.yParameter : control.xParameter);
    if (!parameter) return {};
    const float value = rig.GetValue(parameter->name);
    if (parameter->kind == ControlRig::ParameterKind::Choice)
        return { { parameter->name, value + 1.f > parameter->maximum + .01f ? parameter->minimum : value + 1.f } };
    return { { parameter->name, value > (parameter->minimum + parameter->maximum) * .5f ? parameter->minimum : parameter->maximum } };
}

ControlRigShapes::Values ControlRigShapes::AtRest(const ControlRig& rig, const ControlRig::Control& control)
{
    Values values;
    for (const auto* name : { &control.xParameter, &control.yParameter })
        if (const auto* parameter = rig.FindParameter(*name)) values.emplace_back(*name, parameter->value);
    return values;
}

void ControlRigShapes::WithMirrors(const ControlRig& rig, Values& values)
{
    for (size_t i = 0, count = values.size(); i < count; ++i)
        if (const auto* parameter = rig.FindParameter(values[i].first); parameter && !parameter->mirror.empty() &&
            std::none_of(values.begin(), values.end(), [&](const auto& item) { return item.first == parameter->mirror; }))
            values.push_back(rig.Mirrored(values[i].first, values[i].second));
}

bool ControlRigShapes::DragBone(const ControlRig& rig, int bone, bool turn, const EditorUiViewportInput& input, const Engine::Components::Camera& camera)
{
    auto* object = rig.OwnRig()->BoneObject(bone);
    if (!object || (input.mouseDelta.x == 0.f && input.mouseDelta.y == 0.f)) return false;
    const auto& data = rig.OwnRig()->Rig().bones[bone];
    const auto locked = [](const auto& axes) { return axes[0] && axes[1] && axes[2]; };
    const bool moves = !data.connected && !locked(data.control.lockLocation), turns = !locked(data.control.lockRotation);
    if (!moves && !turns) return false;
    turn = turns && (turn || !moves);

    auto& transform = object->transform;
    const glm::dmat4 world = transform.GetWorldMatrixD();
    const glm::dmat4 parent = object->Parent ? object->Parent->transform.GetWorldMatrixD() : glm::dmat4(1.);
    const glm::dmat4 viewProjection = glm::dmat4(camera.GetProjectionMatrix(input.available.x / input.available.y)) * glm::dmat4(camera.GetViewMatrix());
    glm::dvec4 clip = viewProjection * world[3];
    if (clip.w <= 1e-4) return false;
    const glm::dvec2 step(input.mouseDelta.x, input.mouseDelta.y);
    if (!turn)
    {
        clip.x += step.x / input.available.x * 2. * clip.w;
        clip.y -= step.y / input.available.y * 2. * clip.w;
        const glm::dvec4 to = glm::inverse(viewProjection) * clip;
        transform.position = glm::dvec3(glm::affineInverse(parent) * glm::dvec4(glm::dvec3(to) / to.w, 1.));
        transform.NotifyEditorTransformChanged(Engine::Components::Transform::EditorPosition);
        return true;
    }
    const glm::dvec2 center((clip.x / clip.w * .5 + .5) * input.available.x, (.5 - clip.y / clip.w * .5) * input.available.y);
    const glm::dvec2 now = glm::dvec2(input.mousePosInViewport.x, input.mousePosInViewport.y) - center, before = now - step;
    if (glm::length(now) < 2. || glm::length(before) < 2.) return false;
    // Counterclockwise as seen, where the screen's y points down.
    const double angle = -std::atan2(before.x * now.y - before.y * now.x, glm::dot(before, now));
    glm::dmat3 axes(world), above(parent);
    for (int axis = 0; axis < 3; ++axis) { axes[axis] = glm::normalize(axes[axis]); above[axis] = glm::normalize(above[axis]); }
    const glm::dmat4 eye = glm::inverse(glm::dmat4(camera.GetViewMatrix()));
    glm::dvec3 toEye = glm::normalize(glm::dvec3(eye[3]) - glm::dvec3(world[3]));
    // A bone that turns about one axis turns about that one, whichever way it is looked at.
    int only = -1, open = 0;
    for (int axis = 0; axis < 3; ++axis) if (!data.control.lockRotation[axis]) { only = axis; ++open; }
    const glm::dvec3 about = open == 1 ? axes[only] * (glm::dot(axes[only], toEye) < 0. ? -1. : 1.) : toEye;
    const glm::dquat turned = glm::angleAxis(angle, about) * glm::normalize(glm::quat_cast(axes));
    transform.rotation = glm::eulerAngles(glm::normalize(glm::quat(glm::inverse(glm::quat_cast(above)) * turned)));
    transform.NotifyEditorTransformChanged(Engine::Components::Transform::EditorRotation);
    return true;
}

ControlRigShapes::Result ControlRigShapes::Update(IEditorUi& ui, const EditorUiViewportInput& input, const ControlRig& rig,
    const Engine::Components::Camera& camera, const Selection& selection, ControlRigDrag& drag)
{
    Result result;
    const auto names = [&](const ControlRig::Control& control)
    {
        std::vector<std::string> moved;
        for (const auto& [name, value] : AtRest(rig, control)) moved.push_back(name);
        return moved;
    };
    const glm::mat4 view = camera.GetViewMatrix();
    const glm::mat4 viewProjection = camera.GetProjectionMatrix(input.available.x / input.available.y) * view;
    const glm::mat3 cameraBasis(glm::inverse(view));
    const auto project = [&](const glm::vec3& world, glm::vec2& screen)
    {
        const glm::vec4 clip = viewProjection * glm::vec4(world, 1.f);
        if (clip.w <= .0001f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (ndc.z < 0.f || ndc.z > 1.f) return false;
        screen = { (ndc.x * .5f + .5f) * input.available.x, (.5f - ndc.y * .5f) * input.available.y };
        return true;
    };
    const auto color = [](const glm::vec3& value, float alpha) { return EditorUiColor{ value.r, value.g, value.b, alpha }; };
    // Names stay readable over the character and past the edge of their board.
    const auto write = [&](const EditorUiVec2& at, const char* text, const EditorUiColor& tint)
    {
        for (const glm::vec2 edge : { glm::vec2(-1.f, 0.f), glm::vec2(1.f, 0.f), glm::vec2(0.f, -1.f), glm::vec2(0.f, 1.f), glm::vec2(1.f, 1.f) })
            ui.DrawViewportText({ at.x + edge.x, at.y + edge.y }, text, { .03f, .04f, .06f, .8f });
        ui.DrawViewportText(at, text, tint);
    };
    const auto line = [&](const glm::mat4& matrix, const glm::vec3& a, const glm::vec3& b, const EditorUiColor& tint, float width)
    {
        glm::vec2 from, to;
        if (project(glm::vec3(matrix * glm::vec4(a, 1.f)), from) && project(glm::vec3(matrix * glm::vec4(b, 1.f)), to))
            ui.DrawViewportLine({ from.x, from.y }, { to.x, to.y }, tint, width);
    };
    const auto box = [&](const glm::mat4& matrix, float x, float y, const EditorUiColor& tint, float width)
    {
        const glm::vec3 corners[]{ { -x, -y, 0.f }, { x, -y, 0.f }, { x, y, 0.f }, { -x, y, 0.f } };
        for (int i = 0; i < 4; ++i) line(matrix, corners[i], corners[(i + 1) % 4], tint, width);
    };
    for (const auto& panel : rig.panels)
    {
        if (!panel.visible || !panel.floating || !panel.frame) continue;
        const glm::mat4 matrix = rig.PanelMatrix(panel, &cameraBasis);
        const float x = panel.extent.x, y = panel.extent.y;
        glm::vec2 corner[4];
        if (project(glm::vec3(matrix * glm::vec4(-x, -y, 0.f, 1.f)), corner[0]) && project(glm::vec3(matrix * glm::vec4(x, -y, 0.f, 1.f)), corner[1]) &&
            project(glm::vec3(matrix * glm::vec4(x, y, 0.f, 1.f)), corner[2]) && project(glm::vec3(matrix * glm::vec4(-x, y, 0.f, 1.f)), corner[3]))
        {
            const EditorUiColor back{ .05f, .06f, .08f, .45f };
            const auto point = [&](int i) { return EditorUiVec2{ corner[i].x, corner[i].y }; };
            ui.DrawViewportQuad({ point(0), point(1), point(2), point(3) }, back);
            write({ corner[3].x + 4.f, corner[3].y - 18.f }, panel.name.c_str(), color(panel.color, 1.f));
        }
        box(matrix, x, y, color(panel.color, .9f), 1.5f);
    }

    const glm::vec2 mouse(input.mousePosInViewport.x, input.mousePosInViewport.y);
    struct Shown { glm::mat4 matrix; glm::vec2 handle, screen; float distance; bool visible; };
    std::vector<Shown> shown(rig.controls.size());
    int hovered = -1;
    float closest = 9.f;
    ControlStrokes own;
    for (size_t i = 0; i < rig.controls.size(); ++i)
    {
        const auto& control = rig.controls[i];
        auto& item = shown[i];
        item.visible = rig.IsShown(control);
        if (!item.visible) continue;
        item.matrix = rig.ControlMatrix(control, &cameraBasis);
        item.handle = rig.HandlePlace(control);
        item.visible = project(glm::vec3(item.matrix * glm::vec4(item.handle, 0.f, 1.f)), item.screen);
        if (!item.visible) continue;
        item.distance = 1e9f;
        const float size = control.size * rig.controlScale;
        float radius = 0.f;
        for (const auto& stroke : Strokes(control, own))
        {
            glm::vec2 last;
            bool begun = false;
            for (const auto& point : stroke)
            {
                glm::vec2 at;
                const bool seen = project(glm::vec3(item.matrix * glm::vec4(glm::vec3(item.handle, 0.f) + point * size, 1.f)), at);
                if (seen) radius = std::max(radius, glm::distance(at, item.screen));
                if (seen && begun) item.distance = std::min(item.distance, DistanceToLine(mouse, last, at));
                last = at;
                begun = seen;
            }
        }
        // A handle is picked anywhere inside; a ring around a bone only on its line.
        if (control.kind != Kind::Bone && glm::distance(mouse, item.screen) < std::max(8.f, radius)) item.distance = std::min(item.distance, 2.f);
        if (item.distance < closest) { closest = item.distance; hovered = static_cast<int>(i); }
    }
    const bool dragged = drag.control >= 0 && drag.control < static_cast<int>(shown.size());
    if (dragged) hovered = drag.control;
    const bool held = dragged || drag.bone >= 0;

    // The controls of the character's own rig: a click on a line selects the bone, dragging moves it.
    const auto* ownRig = rig.OwnRig();
    int ownHovered = -1;
    if (ownRig)
    {
        const auto& file = ownRig->Rig();
        struct Outline { int bone; std::vector<glm::vec2> ends; }; // pairs
        static thread_local std::vector<Outline> outlines;
        size_t count = 0;
        for (size_t bone = 0; bone < file.bones.size(); ++bone)
        {
            if (!rig.IsOwnControlShown(static_cast<int>(bone))) continue;
            if (count == outlines.size()) outlines.emplace_back();
            auto& outline = outlines[count++];
            outline.bone = static_cast<int>(bone);
            outline.ends.clear();
            const glm::mat4 matrix = glm::scale(rig.OwnControlMatrix(outline.bone), glm::vec3(rig.controlScale));
            const int shape = file.bones[bone].control.shape;
            for (const auto& stroke : shape < 0 ? BoneLines() : file.shapes[shape].lines)
            {
                glm::vec2 last;
                bool begun = false;
                for (const auto& point : stroke)
                {
                    glm::vec2 at;
                    const bool seen = project(glm::vec3(matrix * glm::vec4(point, 1.f)), at);
                    if (seen && begun)
                    {
                        outline.ends.push_back(last);
                        outline.ends.push_back(at);
                        if (const float distance = DistanceToLine(mouse, last, at); !held && distance < closest)
                        { closest = distance; ownHovered = outline.bone; hovered = -1; }
                    }
                    last = at;
                    begun = seen;
                }
            }
        }
        for (size_t i = 0; i < count; ++i)
        {
            const auto& outline = outlines[i];
            const auto& bone = file.bones[outline.bone];
            const bool under = (outline.bone == ownHovered && input.hovered) || outline.bone == drag.bone, selected = selection.bone == bone.name;
            const glm::vec3 own = bone.control.colored ? bone.control.color : glm::vec3(.3f, .85f, .95f);
            const glm::vec3 tint = selected ? bone.control.colored ? bone.control.active : SelectedColor : under ? glm::mix(own, glm::vec3(1.f), .55f) : own;
            const float width = selected || under ? 2.6f : 1.4f;
            for (const bool edge : { true, false })
            {
                if (edge && !selected && !under) continue;
                for (size_t end = 0; end + 1 < outline.ends.size(); end += 2)
                    ui.DrawViewportLine({ outline.ends[end].x, outline.ends[end].y }, { outline.ends[end + 1].x, outline.ends[end + 1].y },
                        edge ? EditorUiColor{ .03f, .04f, .06f, .7f } : color(tint, 1.f), edge ? width + 2.f : width);
            }
            if ((under || rig.showNames) && !outline.ends.empty())
                write(under ? EditorUiVec2{ mouse.x + 14.f, mouse.y - 20.f } : EditorUiVec2{ outline.ends[0].x + 6.f, outline.ends[0].y - 16.f },
                    bone.name.c_str(), color(tint, 1.f));
        }
    }
    for (size_t i = 0; i < rig.controls.size(); ++i)
    {
        const auto& control = rig.controls[i];
        const auto& item = shown[i];
        if (!item.visible) continue;
        const bool under = static_cast<int>(i) == hovered && (input.hovered || dragged);
        const bool selected = control.kind == Kind::Bone ? !selection.bone.empty() && selection.bone == control.anchor.bone : selection.control == control.name;
        const glm::vec3 tint = selected ? SelectedColor : under ? glm::mix(control.color, glm::vec3(1.f), .55f) : control.color;
        if (control.kind == Kind::Slider)
        {
            const EditorUiColor track{ .75f, .8f, .88f, .55f };
            const bool x = !control.xParameter.empty(), y = !control.yParameter.empty();
            const glm::vec3& travel = control.travel;
            if (x && y) box(item.matrix, travel.x, travel.y, track, 1.f);
            else if (x) line(item.matrix, { -travel.x, 0.f, 0.f }, { travel.x, 0.f, 0.f }, track, 1.5f);
            else if (y) line(item.matrix, { 0.f, -travel.y, 0.f }, { 0.f, travel.y, 0.f }, track, 1.5f);
        }
        const float size = control.size * rig.controlScale;
        const float width = selected || under ? 2.8f : 1.8f;
        for (const bool edge : { true, false })
            for (const auto& stroke : Strokes(control, own))
                for (size_t p = 1; p < stroke.size(); ++p)
                    line(item.matrix, glm::vec3(item.handle, 0.f) + stroke[p - 1] * size, glm::vec3(item.handle, 0.f) + stroke[p] * size,
                        edge ? EditorUiColor{ .03f, .04f, .06f, .7f } : color(tint, 1.f), edge ? width + 2.f : width);
        if (control.kind == Kind::Toggle)
        {
            const auto* parameter = rig.FindParameter(control.xParameter);
            if (parameter && rig.GetValue(parameter->name) > parameter->minimum) ui.DrawViewportCircle({ item.screen.x, item.screen.y }, 4.f, color(tint, 1.f));
        }
        if (under || rig.showNames)
        {
            std::string label = control.name;
            if (under)
                for (const auto* name : { &control.xParameter, &control.yParameter })
                    if (const auto* parameter = rig.FindParameter(*name)) label += "  " + ValueLabel(rig, *parameter);
            write({ item.screen.x + 12.f, item.screen.y - 20.f }, label.c_str(), color(tint, 1.f));
        }
    }

    if (drag.bone >= 0)
    {
        if (!input.leftDown || !ownRig || drag.bone >= static_cast<int>(ownRig->Rig().bones.size())) drag.bone = -1;
        else result.boneMoved = DragBone(rig, drag.bone, drag.turns, input, camera);
        result.consumed = true;
        return result;
    }
    if (dragged)
    {
        const auto control = rig.controls[drag.control];
        if (input.leftDown && (input.mouseDelta.x != 0.f || input.mouseDelta.y != 0.f) && shown[drag.control].visible)
        {
            // How far a step along each axis of the control's plane goes on the screen.
            const auto& item = shown[drag.control];
            const float step = std::max({ control.travel.x, control.travel.y, 1e-4f }) * .1f;
            const auto along = [&](const glm::vec2& axis)
            {
                glm::vec2 at;
                return project(glm::vec3(item.matrix * glm::vec4(item.handle + axis * step, 0.f, 1.f)), at) ? (at - item.screen) / step : glm::vec2(0.f);
            };
            const glm::vec2 x = control.xParameter.empty() ? glm::vec2(0.f) : along({ 1.f, 0.f });
            const glm::vec2 y = control.yParameter.empty() ? glm::vec2(0.f) : along({ 0.f, 1.f });
            const glm::vec2 delta(input.mouseDelta.x, input.mouseDelta.y);
            const float determinant = x.x * y.y - x.y * y.x;
            glm::vec2 moved(0.f);
            if (std::abs(determinant) > 1e-3f * std::max(1.f, glm::length(x) * glm::length(y)))
                moved = { (delta.x * y.y - delta.y * y.x) / determinant, (x.x * delta.y - x.y * delta.x) / determinant };
            else
            {
                if (glm::dot(x, x) > 1e-4f) moved.x = glm::dot(delta, x) / glm::dot(x, x);
                if (glm::dot(y, y) > 1e-4f) moved.y = glm::dot(delta, y) / glm::dot(y, y);
            }
            drag.place += moved;
            drag.moved = true;
            result.values = ValuesAt(rig, control, glm::clamp(drag.place, -glm::vec2(control.travel), glm::vec2(control.travel)));
        }
        if (!input.leftDown)
        {
            drag.control = -1;
            if (drag.moved) result.finished = names(control);
        }
        result.consumed = true;
        return result;
    }
    if (input.leftClicked && ownHovered >= 0)
    {
        result.consumed = result.chosen = true;
        result.selection.bone = ownRig->Rig().bones[ownHovered].name;
        drag.bone = ownHovered;
        return result;
    }
    if (!input.leftClicked || hovered < 0) return result;
    const auto& control = rig.controls[hovered];
    result.consumed = result.chosen = true;
    if (control.kind == Kind::Bone)
    {
        result.selection.bone = control.anchor.bone;
        return result;
    }
    result.selection.control = control.name;
    if (control.kind == Kind::Toggle || Gui::IsMouseDoubleClicked(GuiMouseButton_Left))
    {
        result.rest = control.kind != Kind::Toggle;
        result.values = result.rest ? AtRest(rig, control) : Switched(rig, control);
        for (const auto& [name, value] : result.values) result.finished.push_back(name);
        return result;
    }
    drag.control = hovered;
    drag.moved = false;
    drag.place = rig.HandlePlace(control);
    return result;
}
}
