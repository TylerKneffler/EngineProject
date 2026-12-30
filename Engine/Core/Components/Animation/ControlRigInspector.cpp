#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlSet.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/ComponentInspector.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace Engine::Components
{
namespace
{
using Ui = Engine::Core::IInspectorUi;

bool EditText(Ui& ui, const char* label, std::string& text)
{
    char buffer[256]{};
    std::snprintf(buffer, sizeof(buffer), "%s", text.c_str());
    if (!ui.InputText(label, buffer, sizeof(buffer))) return false;
    text = buffer;
    return true;
}
// Names are used elsewhere, so they change when the edit ends.
bool EditName(Ui& ui, const char* label, const std::string& name, std::string& renamed)
{
    char buffer[256]{};
    std::snprintf(buffer, sizeof(buffer), "%s", name.c_str());
    if (!ui.InputTextSubmit(label, buffer, sizeof(buffer)) || name == buffer) return false;
    renamed = buffer;
    return true;
}
template<class Enum, size_t Count> bool EditEnum(Ui& ui, const char* label, Enum& value, const char* const (&names)[Count])
{
    int selected = static_cast<int>(value);
    if (!ui.Combo(label, &selected, names, static_cast<int>(Count))) return false;
    value = static_cast<Enum>(selected);
    return true;
}
// One of the names, or none. A name that no longer exists stays visible.
bool EditChoice(Ui& ui, const char* label, std::string& value, const std::vector<std::string>& names, const char* none = "(none)")
{
    std::vector<const char*> items{ none };
    int selected = 0;
    const std::string missing = value + " (missing)";
    for (const auto& name : names)
    {
        if (name == value && !selected) selected = static_cast<int>(items.size());
        items.push_back(name.empty() ? "(no name)" : name.c_str());
    }
    if (!value.empty() && !selected) { selected = static_cast<int>(items.size()); items.push_back(missing.c_str()); }
    if (!ui.Combo(label, &selected, items.data(), static_cast<int>(items.size()))) return false;
    if (selected > static_cast<int>(names.size())) return false;
    value = selected ? names[selected - 1] : std::string();
    return true;
}
bool EditDegrees(Ui& ui, const char* label, glm::vec3& degrees) { return ui.DragFloat3(label, &degrees.x, .5f); }

bool EditAnchor(Ui& ui, const ControlRig& rig, ControlRig::Anchor& anchor, const std::vector<std::string>& bones, bool onBoard)
{
    bool changed = false;
    if (!onBoard)
    {
        std::string bone = anchor.bone;
        if (EditChoice(ui, "Bone", bone, bones, "(the model)")) { rig.Attach(anchor, bone); changed = true; }
        bool follow = anchor.followRotation;
        if (ui.Checkbox("Turn with bone", &follow))
        {
            anchor.followRotation = follow;
            if (follow) rig.Attach(anchor, anchor.bone);
            changed = true;
        }
    }
    changed = ui.DragFloat3(onBoard ? "Place on panel" : "Offset", &anchor.offset.x, .005f) || changed;
    changed = EditDegrees(ui, "Rotation (degrees)", anchor.rotation) || changed;
    return changed;
}
}

bool ControlRig::DrawProperties(Ui& ui)
{
    bool changed = false;
    // The Animation Editor, whose preview this is then, has buttons of its own.
    if (!keepEdits)
    {
        ui.DisabledLabel("Parameters drive morphs and bones. Move the controls in the Scene View, or key them in the Animation Editor.");
        if (ui.CollapsingHeader("Add controls", parameters.empty() && controls.empty()))
        {
            // Only the control sets that find something in this model.
            const auto sets = Owner ? ControlSets::Fitting(*Owner) : std::vector<ControlSets::SetPointer>();
            for (size_t i = 0; i < sets.size(); ++i)
            {
                if (i % 2) ui.SameLine();
                changed = DrawAction(ui, ("Add " + sets[i]->name).c_str()) || changed;
            }
            if (sets.empty()) ui.DisabledLabel("No control set fits this model. Add parameters and controls below.");
            std::string other;
            if (Engine::Core::ComponentInspector::DrawAssetPathPicker(ui, this, "controlSet", "From a file", "controlSet", other) && !other.empty())
            {
                std::string message;
                const auto set = ControlSets::Find(other, message);
                if (set) { const auto built = ControlSets::Add(*this, *set); changed = built.added || changed; message = built.message; }
                Engine::Core::EngineLog(set ? Engine::Core::EngineLogLevel::Info : Engine::Core::EngineLogLevel::Warning, "[Rig] " + message);
            }
            if (!FindRigFile().empty()) changed = DrawAction(ui, "Build From Rig File") || changed;
            changed = DrawAction(ui, "Save as Control Set") || changed;
        }
    }
    changed = EditText(ui, "Rig file", rigFile) || changed;
    if (ui.IsItemHovered()) ui.Tooltip("The character's own rig from Blender (.controlrig), written by tools/blender/export_control_rig.py.");
    if (!rigFile.empty())
    {
        static constexpr const char* uses[]{ "With clips of its controls", "Always", "Never" };
        changed = EditEnum(ui, "Use the rig", rigUse, uses) || changed;
        if (ui.IsItemHovered()) ui.Tooltip("With clips of its controls: a clip that moves the bones themselves, such as a baked one, plays without the rig.");
        if (const auto* own = OwnRig())
        {
            size_t count = 0;
            for (const auto& bone : own->Rig().bones) count += bone.isControl;
            ui.DisabledLabel((std::to_string(count) + " controls on " + std::to_string(own->Rig().bones.size()) + " bones, from " + own->Rig().source + ".").c_str());
        }
        if (ui.CollapsingHeader("How the rig lies in the model", false))
        {
            changed = ui.DragFloat3("Rig position", &rigPosition.x, .001f) || changed;
            changed = EditDegrees(ui, "Rig rotation (degrees)", rigRotation) || changed;
            changed = ui.DragFloat("Rig scale", &rigScale, .001f, .0001f, 10000.f) || changed;
        }
        // What poses the character in the scene; in the Animation Editor the panel has these.
        if (!keepEdits && ui.CollapsingHeader("Rig properties", true))
            for (auto& item : parameters)
            {
                if (item.rigProperty.empty()) continue;
                ui.PushId(item.name.c_str());
                if (item.kind == ParameterKind::Toggle)
                {
                    bool on = item.value > (item.minimum + item.maximum) * .5f;
                    if (ui.Checkbox(item.name.c_str(), &on)) { item.value = on ? item.maximum : item.minimum; changed = true; }
                }
                else if (item.kind == ParameterKind::Choice && !item.choices.empty())
                {
                    std::vector<const char*> names;
                    for (const auto& choice : item.choices) names.push_back(choice.c_str());
                    int selected = std::clamp(static_cast<int>(item.value - item.minimum + .5f), 0, static_cast<int>(names.size()) - 1);
                    if (ui.Combo(item.name.c_str(), &selected, names.data(), static_cast<int>(names.size()))) { item.value = item.minimum + static_cast<float>(selected); changed = true; }
                }
                else changed = ui.DragFloat(item.name.c_str(), &item.value, .01f, item.minimum, item.maximum) || changed;
                ui.PopId();
            }
    }
    changed = ui.DragFloat("Influence", &influence, .01f, 0.f, 1.f) || changed;
    changed = ui.Checkbox("Keep morphs within 0 and 1", &clampMorphs) || changed;
    changed = ui.DragFloat("Control size", &controlScale, .01f, .1f, 10.f) || changed;
    changed = ui.Checkbox("Show control names", &showNames) || changed;
    if (const auto problems = Problems(); !problems.empty())
        for (size_t i = 0; i < std::min<size_t>(problems.size(), 8); ++i)
            ui.ColoredLabel(problems[i].c_str(), { 1.f, .6f, .35f, 1.f });

    std::vector<std::string> parameterNames, panelNames;
    for (const auto& item : parameters) parameterNames.push_back(item.name);
    for (const auto& item : panels) panelNames.push_back(item.name);
    const auto bones = BoneNames();
    const auto freeName = [](const std::string& wanted, const std::vector<std::string>& used)
    {
        std::string name = wanted;
        for (int number = 2; std::find(used.begin(), used.end(), name) != used.end(); ++number) name = wanted + " " + std::to_string(number);
        return name;
    };
    // A list of folded entries with buttons to copy and remove each.
    const auto list = [&](const char* title, auto& items, const auto& label, const auto& edit, const auto& copy)
    {
        const std::string header = std::string(title) + " (" + std::to_string(items.size()) + ")###" + title;
        if (!ui.CollapsingHeader(header.c_str(), false)) return;
        ui.PushId(title);
        size_t remove = items.size(), duplicate = items.size();
        for (size_t i = 0; i < items.size(); ++i)
        {
            ui.PushId(std::to_string(i).c_str());
            if (ui.CollapsingHeader((label(items[i]) + "###entry").c_str(), false))
            {
                ui.Indent(8.f);
                changed = edit(items[i]) || changed;
                if (ui.Button("Duplicate")) duplicate = i;
                ui.SameLine();
                if (ui.Button("Remove")) remove = i;
                ui.Unindent(8.f);
            }
            ui.PopId();
        }
        if (duplicate < items.size())
        {
            auto entry = items[duplicate];
            copy(entry);
            items.insert(items.begin() + duplicate + 1, std::move(entry));
            changed = true;
        }
        else if (remove < items.size())
        {
            if constexpr (std::is_same_v<std::decay_t<decltype(items[0])>, Parameter>) RemoveParameter(std::string(items[remove].name));
            else items.erase(items.begin() + remove);
            changed = true;
        }
        if (ui.Button((std::string("Add###add") + title).c_str()))
        {
            auto& entry = items.emplace_back();
            copy(entry);
            changed = true;
        }
        ui.PopId();
    };

    static constexpr const char* parameterKinds[]{ "Slider", "Toggle", "Choice" };
    std::pair<std::string, std::string> renaming;
    list("Parameters", parameters, [](const Parameter& item) { return item.name; }, [&](Parameter& item)
    {
        bool edited = false;
        std::string renamed;
        if (EditName(ui, "Name (Enter)", item.name, renamed)) renaming = { item.name, renamed };
        edited = EditChoice(ui, "Panel", item.panel, panelNames) || edited;
        edited = EditEnum(ui, "Kind", item.kind, parameterKinds) || edited;
        if (item.kind == ParameterKind::Choice)
        {
            std::string choices;
            for (const auto& choice : item.choices) choices += (choices.empty() ? "" : ", ") + choice;
            if (EditText(ui, "Choices (a, b, c)", choices))
            {
                item.choices.clear();
                for (size_t start = 0; start <= choices.size();)
                {
                    const size_t end = std::min(choices.find(',', start), choices.size());
                    std::string choice = choices.substr(start, end - start);
                    choice.erase(0, std::min(choice.find_first_not_of(' '), choice.size()));
                    if (!choice.empty() || end < choices.size()) item.choices.push_back(choice);
                    start = end + 1;
                }
                item.minimum = 0.f;
                item.maximum = static_cast<float>(std::max<size_t>(item.choices.size(), 2) - 1);
                edited = true;
            }
        }
        else
        {
            edited = ui.DragFloat("Minimum", &item.minimum, .01f) || edited;
            edited = ui.DragFloat("Maximum", &item.maximum, .01f) || edited;
        }
        edited = ui.DragFloat("Value at rest", &item.value, .01f, item.minimum, std::max(item.maximum, item.minimum + 1e-4f)) || edited;
        edited = EditChoice(ui, "Mirrored by", item.mirror, parameterNames) || edited;
        edited = ui.Checkbox("Turns around when mirrored", &item.mirrorFlips) || edited;
        return edited;
    }, [&](Parameter& item) { item.name = freeName(item.name.empty() ? "Parameter" : item.name, parameterNames); item.mirror.clear(); });
    if (!renaming.first.empty()) changed = RenameParameter(renaming.first, renaming.second) || changed;

    std::pair<std::string, std::string> panelRenaming;
    list("Panels", panels, [](const Panel& item) { return item.name + (item.floating ? "  (board)" : ""); }, [&](Panel& item)
    {
        bool edited = false;
        std::string renamed;
        if (EditName(ui, "Name (Enter)", item.name, renamed) && !renamed.empty() && !FindPanel(renamed)) panelRenaming = { item.name, renamed };
        edited = ui.Checkbox("Shown", &item.visible) || edited;
        edited = ui.Checkbox("Floating board", &item.floating) || edited;
        if (!item.floating) return edited;
        edited = EditAnchor(ui, *this, item.anchor, bones, false) || edited;
        edited = ui.DragFloat("Size", &item.size, .005f, .001f, 1000.f) || edited;
        float half[3]{ item.extent.x, item.extent.y, 0.f };
        if (ui.DragFloat3("Half width, height", half, .01f, 0.f, 100.f)) { item.extent = { half[0], half[1], 0.f }; edited = true; }
        edited = ui.Checkbox("Face the camera", &item.faceCamera) || edited;
        edited = ui.Checkbox("Frame", &item.frame) || edited;
        edited = ui.ColorEdit3("Color", &item.color.x) || edited;
        return edited;
    }, [&](Panel& item) { item.name = freeName(item.name.empty() ? "Panel" : item.name, panelNames); });
    if (!panelRenaming.first.empty())
    {
        const auto rename = [&](std::string& name) { if (name == panelRenaming.first) name = panelRenaming.second; };
        for (auto& item : panels) rename(item.name);
        for (auto& item : parameters) rename(item.panel);
        for (auto& item : controls) rename(item.panel);
        changed = true;
    }

    static constexpr const char* controlKinds[]{ "Slider", "Toggle", "Bone" };
    list("Controls", controls, [](const Control& item) { return item.name; }, [&](Control& item)
    {
        bool edited = EditText(ui, "Name", item.name);
        edited = EditChoice(ui, "Panel", item.panel, panelNames) || edited;
        edited = EditEnum(ui, "Kind", item.kind, controlKinds) || edited;
        int shape = static_cast<int>(item.shape);
        if (ui.Combo("Shape", &shape, ControlShapeNames().data(), static_cast<int>(ControlShapeNames().size())))
        { item.shape = static_cast<ControlShape>(shape); edited = true; }
        if (item.shape == ControlShape::Custom)
        {
            ui.DisabledLabel("One line through these points, from -1 to 1:");
            size_t remove = item.points.size();
            for (size_t i = 0; i < item.points.size(); ++i)
            {
                ui.PushId(std::to_string(i).c_str());
                edited = ui.DragFloat3("Point", &item.points[i].x, .01f, -1.f, 1.f) || edited;
                if (ui.Button("Remove point")) remove = i;
                ui.PopId();
            }
            if (remove < item.points.size()) { item.points.erase(item.points.begin() + remove); edited = true; }
            if (ui.Button("Add point")) { item.points.push_back(item.points.empty() ? glm::vec3(0.f) : item.points.back()); edited = true; }
        }
        const auto* panel = FindPanel(item.panel);
        const bool onBoard = panel && panel->floating && item.kind != ControlKind::Bone;
        edited = EditAnchor(ui, *this, item.anchor, bones, onBoard) || edited;
        edited = ui.DragFloat("Size", &item.size, .002f, .0001f, 1000.f) || edited;
        edited = ui.ColorEdit3("Color", &item.color.x) || edited;
        if (item.kind == ControlKind::Bone) { ui.DisabledLabel("A click selects the bone; the gizmo then moves it."); return edited; }
        if (item.kind == ControlKind::Toggle) return EditChoice(ui, "Parameter", item.xParameter, parameterNames) || edited;
        edited = EditChoice(ui, "Sideways", item.xParameter, parameterNames) || edited;
        edited = EditChoice(ui, "Up and down", item.yParameter, parameterNames) || edited;
        float travel[3]{ item.travel.x, item.travel.y, 0.f };
        if (ui.DragFloat3("Travel", travel, .005f, 0.f, 1000.f)) { item.travel = { travel[0], travel[1], 0.f }; edited = true; }
        edited = ui.Checkbox("Flip sideways", &item.invertX) || edited;
        edited = ui.Checkbox("Flip up and down", &item.invertY) || edited;
        return edited;
    }, [&](Control& item)
    {
        std::vector<std::string> names;
        for (const auto& control : controls) names.push_back(control.name);
        item.name = freeName(item.name.empty() ? "Control" : item.name, names);
        if (item.panel.empty() && !panels.empty()) item.panel = panels.front().name;
    });

    list("Expressions", expressions, [](const Expression& item) { return item.name + " (" + std::to_string(item.values.size()) + ")"; }, [&](Expression& item)
    {
        bool edited = EditText(ui, "Name", item.name);
        size_t remove = item.values.size();
        for (size_t i = 0; i < item.values.size(); ++i)
        {
            auto& [name, value] = item.values[i];
            const auto* parameter = FindParameter(name);
            ui.PushId(std::to_string(i).c_str());
            edited = EditChoice(ui, "Parameter", name, parameterNames) || edited;
            edited = ui.DragFloat("Value", &value, .01f, parameter ? parameter->minimum : -1.f, parameter ? parameter->maximum : 1.f) || edited;
            if (ui.Button("Remove value")) remove = i;
            ui.PopId();
        }
        if (remove < item.values.size()) { item.values.erase(item.values.begin() + remove); edited = true; }
        if (ui.Button("Add value")) { item.values.emplace_back(parameters.empty() ? "" : parameters.front().name, 0.f); edited = true; }
        return edited;
    }, [&](Expression& item)
    {
        std::vector<std::string> names;
        for (const auto& expression : expressions) names.push_back(expression.name);
        item.name = freeName(item.name.empty() ? "Expression" : item.name, names);
    });

    static constexpr const char* targets[]{ "Morph", "Bone", "IK switch" };
    static constexpr const char* sources[]{ "Parameter", "Bone angle" };
    static constexpr const char* axes[]{ "Around X", "Around Y", "Around Z", "Any way" };
    std::vector<std::string> morphs;
    list("Drivers", drivers, [](const Driver& item)
        { return (item.source == DriverSource::BoneAngle ? item.sourceBone + " angle" : item.parameter) + " > " + item.target; }, [&](Driver& item)
    {
        if (morphs.empty()) morphs = MorphNames();
        bool edited = EditEnum(ui, "Driven by", item.source, sources);
        if (item.source == DriverSource::BoneAngle)
        {
            if (edited && (item.keys.empty() || item.keys.back().x <= 1.f)) item.keys = { { 0.f, 0.f }, { 90.f, 1.f } };
            std::string bone = item.sourceBone;
            if (EditChoice(ui, "Watched bone", bone, bones)) { Watch(item, bone); edited = true; }
            edited = EditEnum(ui, "Angle", item.sourceAxis, axes) || edited;
            char now[64];
            std::snprintf(now, sizeof(now), "Now at %.1f degrees", SourceAngle(item));
            ui.DisabledLabel(now);
            if (const auto* watched = FindBone(item.sourceBone))
            {
                if (ui.Button("This pose is 0")) { item.sourceRest = glm::normalize(glm::quat(watched->transform.rotation)); edited = true; }
                ui.SameLine();
                if (ui.Button("Full at this pose") && std::abs(SourceAngle(item)) > .1f) { item.keys = { { 0.f, 0.f }, { SourceAngle(item), 1.f } }; edited = true; }
            }
        }
        else edited = EditChoice(ui, "Parameter", item.parameter, parameterNames) || edited;
        edited = EditChoice(ui, "Only with", item.gate, parameterNames) || edited;
        edited = EditEnum(ui, "Drives", item.kind, targets) || edited;
        edited = EditChoice(ui, item.kind == DriverTarget::Morph ? "Morph" : "Bone name", item.target,
            item.kind == DriverTarget::Morph ? morphs : bones) || edited;
        if (item.kind == DriverTarget::IkSwitch) ui.DisabledLabel("Turns the rig constraint of this IK controller on from an amount of 0.5.");
        ui.DisabledLabel(item.source == DriverSource::BoneAngle ? "Curve: degrees and amount" : "Curve: parameter value and amount");
        size_t remove = item.keys.size();
        for (size_t i = 0; i < item.keys.size(); ++i)
        {
            ui.PushId(std::to_string(i).c_str());
            float key[3]{ item.keys[i].x, item.keys[i].y, 0.f };
            if (ui.DragFloat3("Value, amount", key, .01f)) { item.keys[i] = { key[0], key[1] }; edited = true; }
            if (item.keys.size() > 1 && ui.Button("Remove key")) remove = i;
            ui.PopId();
        }
        if (remove < item.keys.size()) { item.keys.erase(item.keys.begin() + remove); edited = true; }
        if (ui.Button("Add key")) { item.keys.push_back(item.keys.empty() ? glm::vec2(0.f) : item.keys.back() + glm::vec2(.5f, 0.f)); edited = true; }
        if (edited) std::stable_sort(item.keys.begin(), item.keys.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
        if (item.kind == DriverTarget::Bone)
        {
            ui.DisabledLabel("At an amount of 1, along the bone's axes:");
            edited = ui.DragFloat3("Move", &item.position.x, .002f) || edited;
            edited = EditDegrees(ui, "Turn (degrees)", item.rotation) || edited;
            edited = ui.DragFloat3("Scale", &item.scale.x, .005f) || edited;
        }
        return edited;
    }, [&](Driver& item) { if (item.parameter.empty() && !parameters.empty()) item.parameter = parameters.front().name; });

    if (changed) MarkConfigurationDirty();
    return changed;
}
}
