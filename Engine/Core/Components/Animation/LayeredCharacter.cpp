#include "Core/Components/Animation/LayeredCharacter.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/SpriteRigBuilder.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cmath>

namespace Engine::Components
{
LayeredCharacter::LayeredCharacter()
{
    SetTypeName(COMPONENT_TYPE_NAME(LayeredCharacter));
    RegisterField("turnDegrees", turnDegrees);
    RegisterField("turnRoundness", turnRoundness);
    singlecomponent = true;
}

LayeredCharacter::Part* LayeredCharacter::FindPart(const std::string& name)
{
    const auto found = std::find_if(parts.begin(), parts.end(), [&](const auto& part) { return part.name == name; });
    return found == parts.end() ? nullptr : &*found;
}

ControlRig* LayeredCharacter::Rig()
{
    if (!Owner) return nullptr;
    auto* rig = Owner->GetComponent<ControlRig>();
    return rig ? rig : Owner->AddComponent<ControlRig>();
}

LayeredCharacter::JsonValue LayeredCharacter::Serialize() const
{
    JsonValue value = Component::Serialize(), list = JsonValue::MakeArray();
    for (const auto& part : parts)
    {
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("name", JsonValue(part.name)).Set("depth", JsonValue(part.depth)).Set("behind", JsonValue(part.behind));
        list.Push(std::move(entry));
    }
    value.Set("parts", std::move(list));
    return value;
}

void LayeredCharacter::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    parts.clear();
    for (size_t i = 0; i < value["parts"].ArraySize(); ++i)
    {
        const auto& entry = value["parts"].ArrayAt(i);
        // Scene XML reads text such as "1" back as a number.
        auto& part = parts.emplace_back();
        part.name = entry["name"].IsNumber() ? std::to_string(entry["name"].AsInt()) : entry["name"].AsString();
        if (const float depth = entry["depth"].AsFloat(); std::isfinite(depth)) part.depth = depth;
        part.behind = entry["behind"].AsBool();
    }
    MarkConfigurationDirty();
}

bool LayeredCharacter::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    ui.DisabledLabel("Sprites below this object, named by what they show: Face, Eye L, Hair Front, Body.");
    bool changed = DrawAction(ui, "Group Head");
    ui.SameLine();
    changed = DrawAction(ui, "Build Rig") || changed;
    changed = DrawAction(ui, "Rebuild Head Turn") || changed;
    changed = ui.DragFloat("Head turn", &turnDegrees, .5f, 1.f, 80.f) || changed;
    if (ui.IsItemHovered()) ui.Tooltip("Degrees the drawn head turns to each side. The buttons above read it.");
    changed = ui.DragFloat("Head roundness", &turnRoundness, .01f, 0.f, 1.f) || changed;
    if (ui.IsItemHovered()) ui.Tooltip("1: the head turns like a ball. 0: like a card.");
    if (!parts.empty() && ui.CollapsingHeader(("Depth of the parts (" + std::to_string(parts.size()) + ")###parts").c_str(), false))
    {
        ui.DisabledLabel("How far each stands off the head, in head radii. 'Rebuild Head Turn' takes changes over.");
        for (auto& part : parts)
        {
            ui.PushId(part.name.c_str());
            changed = ui.DragFloat(part.name.c_str(), &part.depth, .01f, -2.f, 4.f) || changed;
            changed = ui.Checkbox("Behind the head", &part.behind) || changed;
            ui.PopId();
        }
    }
    if (changed) MarkConfigurationDirty();
    return changed;
}

std::vector<LayeredCharacter::Action> LayeredCharacter::GetActions()
{
    std::vector<Action> actions;
    const auto add = [&](const char* name, const char* help, SpriteRigBuilder::Result (*build)(ControlRig&, const SpriteRigBuilder::SizeOf&))
    {
        Action action;
        action.name = name;
        action.help = help;
        action.run = [this, build]
        {
            ActionResult result;
            const bool had = Owner && Owner->GetComponent<ControlRig>();
            auto* rig = Rig();
            if (!rig) { result.failed = true; result.message = "The component is on no object."; return result; }
            const auto built = build(*rig, {});
            result.changed = built.added != 0 || !had;
            result.failed = !built.found;
            result.message = built.message;
            return result;
        };
        actions.push_back(std::move(action));
    };
    add("Group Head", "Before the character is rigged: puts the parts of its head below an object named Head, so a control can tilt it. "
        "Nothing moves, and the order stays.", &SpriteRigBuilder::GroupHead);
    add("Build Rig", "Bones, Sprite Warps and a board that turns the head, in the Control Rig. Keeps what is there.", &SpriteRigBuilder::Build);
    add("Rebuild Head Turn", "Makes the turning head's shapes again, after a part moved or a depth changed.", &SpriteRigBuilder::RebuildTurn);
    return actions;
}
}
