#include "pch.h"
#include "Editor/Core/Animation/ControlRigShapes.h"
#include "Core/Components/Camera/Camera.h"
#include "imgui.h"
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
            ui.DrawViewportText({ corner[3].x + 4.f, corner[3].y - 18.f }, panel.name.c_str(), color(panel.color, 1.f));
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
            ui.DrawViewportText({ item.screen.x + 12.f, item.screen.y - 20.f }, label.c_str(), color(tint, 1.f));
        }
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
    if (!input.leftClicked || hovered < 0) return result;
    const auto& control = rig.controls[hovered];
    result.consumed = result.chosen = true;
    if (control.kind == Kind::Bone)
    {
        result.selection.bone = control.anchor.bone;
        return result;
    }
    result.selection.control = control.name;
    if (control.kind == Kind::Toggle || ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        result.rest = control.kind != Kind::Toggle;
        result.values = result.rest ? AtRest(rig, control) : Switched(rig, control);
        for (const auto& [name, value] : result.values) result.finished.push_back(name);
        return result;
    }
    drag = { hovered, false, rig.HandlePlace(control) };
    return result;
}
}
