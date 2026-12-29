#pragma once

#include "Core/Components/Animation/ControlRig.h"
#include "Core/Scene/Object.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <utility>
#include <vector>

// What the functions that build control rigs share (ControlRigBuilder.cpp,
// SpriteRigBuilder.cpp): it adds only what a rig does not have yet.
namespace Engine::Components::ControlRigBuilder::Parts
{
inline const glm::vec3 LeftColor(.35f, .65f, 1.f), RightColor(1.f, .45f, .4f), MiddleColor(1.f, .82f, .3f);
inline std::string Counted(size_t count, const char* what) { return std::to_string(count) + " " + what + (count == 1 ? "" : "s"); }

struct Builder
{
    ControlRig& rig;
    size_t added = 0;

    // False: a parameter with this name is there, and its drivers and controls with it.
    bool Parameter(const std::string& name, const char* panel, float minimum, float maximum, const std::string& mirror = {})
    {
        if (rig.FindParameter(name)) return false;
        ControlRig::Parameter parameter;
        parameter.name = name;
        parameter.panel = panel;
        parameter.minimum = minimum;
        parameter.maximum = maximum;
        parameter.mirror = mirror;
        rig.parameters.push_back(std::move(parameter));
        ++added;
        return true;
    }
    // A morph or a SpriteWarp's shape that comes in as the parameter goes from 0 to `full`.
    void Shape(const std::string& parameter, const std::string& morph, float full)
    {
        ControlRig::Driver driver;
        driver.parameter = parameter;
        driver.target = morph;
        driver.keys = full > 0.f ? std::vector<glm::vec2>{ { 0.f, 0.f }, { full, 1.f } } : std::vector<glm::vec2>{ { full, 1.f }, { 0.f, 0.f } };
        rig.drivers.push_back(std::move(driver));
    }
    // Moves and turns (degrees) a bone along its own axes, as far at `full` and the other way at -`full`.
    void Add(const std::string& parameter, const Engine::Core::Object& bone, const glm::vec3& position, const glm::vec3& rotation, float full)
    {
        ControlRig::Driver driver;
        driver.parameter = parameter;
        driver.kind = ControlRig::DriverTarget::Bone;
        driver.target = bone.name;
        driver.keys = { { -full, -1.f }, { full, 1.f } };
        driver.position = position;
        driver.rotation = rotation;
        rig.drivers.push_back(std::move(driver));
    }
    // Turns a bone about one of the model's axes, whichever way the bone lies.
    void Turn(const std::string& parameter, const Engine::Core::Object& bone, const glm::vec3& axis, float degrees)
    {
        glm::mat3 basis(glm::inverse(rig.Owner->transform.GetWorldMatrix()) * bone.transform.GetWorldMatrix());
        for (int i = 0; i < 3; ++i) basis[i] = glm::normalize(basis[i]);
        ControlRig::Driver driver;
        driver.parameter = parameter;
        driver.kind = ControlRig::DriverTarget::Bone;
        driver.target = bone.name;
        driver.keys = { { -1.f, -1.f }, { 1.f, 1.f } };
        driver.rotation = glm::degrees(glm::eulerAngles(glm::angleAxis(glm::radians(degrees), glm::normalize(glm::transpose(basis) * axis))));
        rig.drivers.push_back(std::move(driver));
    }
    void Panel(ControlRig::Panel panel)
    {
        if (!rig.FindPanel(panel.name)) rig.panels.push_back(std::move(panel));
    }
    void Control(ControlRig::Control control)
    {
        for (const auto& existing : rig.controls)
            if (existing.name == control.name && existing.panel == control.panel) return;
        rig.controls.push_back(std::move(control));
        ++added;
    }
    void OnBoard(const std::string& name, ControlShape shape, glm::vec2 place, glm::vec2 travel, float size,
        const std::string& x, const std::string& y, const glm::vec3& color, bool downward, bool mirrored, const char* board)
    {
        ControlRig::Control control;
        control.name = name;
        control.panel = board;
        control.shape = shape;
        control.anchor.offset = glm::vec3(place, 0.f);
        control.travel = glm::vec3(travel, 0.f);
        control.size = size;
        control.xParameter = x;
        control.yParameter = y;
        control.invertX = mirrored;
        control.invertY = downward;
        control.color = color;
        Control(std::move(control));
    }
};
}
