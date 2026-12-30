#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/ControlRigParts.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Mesh/Mesh.h"
#include <algorithm>
#include <cmath>

// A ControlRig from the rig a character was made with (tools/blender/export_control_rig.py).
namespace Engine::Components::ControlRigBuilder
{
namespace
{
using Engine::Model::BoneRig;

std::string ParameterName(const BoneRig& rig, const BoneRig::Property& property)
{ return property.bone < 0 ? property.name : property.name + " (" + rig.bones[property.bone].name + ")"; }

// "hand_ik.L.001" and "hand_ik.R.001"; empty: it has no other side.
std::string OtherSide(const std::string& name)
{
    for (const char separator : { '.', '_', '-', ' ' })
        for (const auto& [from, to] : { std::pair{ 'L', 'R' }, std::pair{ 'R', 'L' }, std::pair{ 'l', 'r' }, std::pair{ 'r', 'l' } })
            for (size_t at = name.find({ separator, from }); at != std::string::npos; at = name.find({ separator, from }, at + 1))
                if (at + 2 == name.size() || std::string(". _-").find(name[at + 2]) != std::string::npos)
                {
                    std::string other = name;
                    other[at + 1] = to;
                    return other;
                }
    return {};
}
}

Result BuildFromFile(ControlRig& rig, const std::string& path)
{
    Result result;
    std::string error;
    const auto file = BoneRig::Load(Mesh::ResolveFilePath(path), error);
    if (!file) { result.message = error; return result; }
    if (!rig.Owner) { result.message = "The control rig is on no object."; return result; }
    const auto* model = rig.Owner->GetComponent<Model>();
    // The bones as the model has them, without what a rig put on them.
    rig.RemoveOffsets();
    ControlRigBones::Space space;
    if (!ControlRigBones::FindSpace(*file, *rig.Owner, model, space, error)) { result.message = error; return result; }

    rig.rigFile = path;
    rig.rigPosition = glm::vec3(space.position);
    rig.rigRotation = glm::degrees(glm::eulerAngles(glm::quat(space.rotation)));
    rig.rigScale = static_cast<float>(space.scale);
    Parts::Builder build{ rig };
    const auto isUsed = [&](const std::string& collection)
    {
        return std::any_of(file->bones.begin(), file->bones.end(), [&](const auto& bone)
        { return bone.isControl && std::find(bone.control.collections.begin(), bone.control.collections.end(), collection) != bone.control.collections.end(); });
    };
    size_t panels = 0;
    for (const auto& collection : file->collections)
    {
        if (rig.FindPanel(collection.name) || !isUsed(collection.name)) continue;
        ControlRig::Panel panel;
        panel.name = collection.name;
        panel.visible = collection.visible;
        rig.panels.push_back(std::move(panel));
        ++panels;
    }
    size_t controls = 0, whole = 0;         // whole: without the joints of bending bones
    for (const auto& bone : file->bones) { controls += bone.isControl; whole += bone.segment < 0; }
    for (const auto& property : file->properties)
    {
        const std::string name = ParameterName(*file, property);
        const auto* bone = property.bone >= 0 ? &file->bones[property.bone] : nullptr;
        const std::string panel = bone && !bone->control.collections.empty() ? bone->control.collections.front() : "Rig";
        float minimum = static_cast<float>(property.minimum), maximum = static_cast<float>(property.maximum);
        for (const auto& [value, label] : property.items) maximum = std::max(maximum, static_cast<float>(value));
        if (!build.Parameter(name, panel.c_str(), minimum, maximum)) continue;
        auto& parameter = rig.parameters.back();
        parameter.value = static_cast<float>(property.value);
        parameter.rigBone = bone ? bone->name : std::string();
        parameter.rigProperty = property.name;
        if (property.kind == BoneRig::PropertyKind::Bool) parameter.kind = ControlRig::ParameterKind::Toggle;
        else if (property.kind == BoneRig::PropertyKind::Int && maximum - minimum < 32.f)
        {
            parameter.kind = ControlRig::ParameterKind::Choice;
            for (int value = static_cast<int>(std::lround(minimum)); value <= static_cast<int>(std::lround(maximum)); ++value)
            {
                const auto item = std::find_if(property.items.begin(), property.items.end(), [&](const auto& entry) { return entry.first == value; });
                parameter.choices.push_back(item == property.items.end() ? std::to_string(value) : item->second);
            }
        }
        if (parameter.panel == "Rig" && !rig.FindPanel("Rig")) { ControlRig::Panel own; own.name = "Rig"; rig.panels.push_back(std::move(own)); }
    }
    for (auto& parameter : rig.parameters)
        if (parameter.mirror.empty() && !parameter.rigProperty.empty())
            if (const std::string other = OtherSide(parameter.rigBone); !other.empty())
                if (const std::string name = parameter.rigProperty + " (" + other + ")"; rig.FindParameter(name)) parameter.mirror = name;
    rig.MarkConfigurationDirty();
    result.found = true;
    result.added = build.added + controls;
    result.message = "The character's own rig: " + (rig.OwnRig() && !rig.OwnRig()->HasShapes() ?
        std::to_string(whole) + " bones without shapes, each a control" : Parts::Counted(controls, "control")) + ", " + std::to_string(file->properties.size()) + " of their properties" + ", " +
        Parts::Counted(panels, "new panel") + ".";
    const auto problems = rig.Problems();
    for (const auto& problem : problems) result.message += "\n" + problem;
    for (const auto& note : file->notes) result.message += "\nLeft out: " + note;
    return result;
}
}
