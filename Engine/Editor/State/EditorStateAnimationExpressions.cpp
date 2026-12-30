#include "pch.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Scene.h"
#include "Core/UI/Gui/Gui.h"
#include <cstdio>

// Named sets of control rig values: saved with the rig, blended with sliders and
// keyed as ordinary parameter keys.
namespace Engine::Editor
{
using namespace AnimationTimelineVisuals;
using Engine::Components::ControlRig;

bool EditorState::SaveAnimationExpression(AnimationDocument& document, const std::string& name)
{
    auto* rig = AnimationControls(document);
    if (!rig) return false;
    if (!rig->SaveExpression(name))
    {
        document.error = name.empty() ? "Give the expression a name." : "Every parameter is at rest, so there is no expression to save.";
        return false;
    }
    document.error.clear();
    AnimationControlsChanged(document);
    return true;
}

bool EditorState::MirrorAnimationExpression(AnimationDocument& document, const std::string& name, const std::string& mirrored)
{
    auto* rig = AnimationControls(document);
    const auto* source = rig ? rig->FindExpression(name) : nullptr;
    if (!source || mirrored.empty() || rig->FindExpression(mirrored)) return false;
    ControlRig::Expression copy;
    copy.name = mirrored;
    for (const auto& [parameter, value] : source->values) copy.values.push_back(rig->Mirrored(parameter, value));
    rig->expressions.push_back(std::move(copy));
    AnimationControlsChanged(document);
    return true;
}

bool EditorState::RenameAnimationExpression(AnimationDocument& document, const std::string& name, const std::string& renamed)
{
    auto* rig = AnimationControls(document);
    auto* expression = rig ? rig->FindExpression(name) : nullptr;
    if (!expression || renamed.empty() || rig->FindExpression(renamed)) return false;
    rig->SetExpression(name, 0.f);
    expression->name = renamed;
    AnimationControlsChanged(document);
    return true;
}

bool EditorState::RemoveAnimationExpression(AnimationDocument& document, const std::string& name)
{
    auto* rig = AnimationControls(document);
    if (!rig || !rig->SetExpression(name, 0.f)) return false;
    rig->expressions.erase(std::remove_if(rig->expressions.begin(), rig->expressions.end(), [&](const auto& item) { return item.name == name; }), rig->expressions.end());
    AnimationControlsChanged(document);
    return true;
}

bool EditorState::SetAnimationExpression(AnimationDocument& document, const std::string& name, float amount)
{
    auto* rig = AnimationControls(document);
    if (!rig || !document.poseScene || !rig->SetExpression(name, amount)) return false;
    document.playing = false;
    document.controlValuesAt = { document.playheadSeconds, document.clipIndex, document.rigIndex };
    rig->keepEdits = true;
    document.poseScene->ApplyPoseConstraints();
    if (m_renderer) m_renderer->MarkDirty();
    return true;
}

bool EditorState::KeyAnimationExpression(AnimationDocument& document, const std::string& name)
{
    auto* rig = AnimationControls(document);
    const auto* expression = rig ? rig->FindExpression(name) : nullptr;
    if (!expression) return false;
    // At 0 its parameters are free; the key then holds them at rest.
    std::vector<std::string> names;
    for (const auto& [parameterName, value] : expression->values)
        if (const auto* parameter = rig->FindParameter(parameterName))
        {
            if (!rig->IsSet(parameterName) && rig->GetExpression(name) == 0.f) rig->SetValue(parameterName, parameter->value);
            names.push_back(parameterName);
        }
    return KeyAnimationControls(document, names);
}

void EditorState::DrawAnimationExpressions(IEditorUi& ui, AnimationDocument& document, ControlRig& rig)
{
    const std::string title = "Expressions" + (rig.expressions.empty() ? std::string() : " (" + std::to_string(rig.expressions.size()) + ")") + "###Expressions";
    if (!Gui::TreeNodeEx(title.c_str(), rig.expressions.empty() ? 0 : GuiTreeNodeFlags_DefaultOpen)) return;
    const bool clip = document.sourceManager && document.clipIndex >= 0 && document.clipIndex < static_cast<int>(document.sourceManager->clips.size());
    const auto freeName = [&](const std::string& wanted)
    {
        std::string name = wanted;
        for (int number = 2; rig.FindExpression(name); ++number) name = wanted + " " + std::to_string(number);
        return name;
    };
    // The list may change only after it was drawn.
    std::function<void()> edit;
    for (const auto& expression : rig.expressions)
    {
        const std::string name = expression.name;
        Gui::PushID(name.c_str());
        float amount = rig.GetExpression(name);
        const float labelWidth = std::min(Gui::Px(130.f), Gui::GetContentRegionAvail().x * .4f), left = Gui::GetCursorPosX();
        Gui::AlignTextToFramePadding();
        const GuiVec2 textAt = Gui::GetCursorScreenPos();
        Gui::PushClipRect(textAt, { textAt.x + labelWidth - Gui::Px(4.f), textAt.y + Gui::GetFrameHeight() }, true);
        Gui::TextUnformatted(name.c_str());
        Gui::PopClipRect();
        Gui::SameLine(left + labelWidth);
        Gui::SetNextItemWidth(clip ? -Gui::CalcTextSize("Key").x - Gui::GetStyle().FramePadding.x * 2.f - Gui::GetStyle().ItemSpacing.x : -FLT_MIN);
        // Ctrl+click types a number, also one past the ends for more than was saved.
        if (Gui::SliderFloat("##amount", &amount, 0.f, 1.f, "%.2f")) SetAnimationExpression(document, name, amount);
        const bool done = Gui::IsItemDeactivatedAfterEdit();
        if (Gui::BeginPopupContextItem("##expression"))
        {
            if (Gui::MenuItem("Replace with the values of now")) edit = [&, name] { SaveAnimationExpression(document, name); };
            if (Gui::MenuItem("Add mirrored copy")) edit = [&, name] { MirrorAnimationExpression(document, name, freeName(name + " mirrored")); };
            if (Gui::MenuItem("Rename to the name below", nullptr, false, document.expressionName[0] != 0 && !rig.FindExpression(document.expressionName)))
                edit = [&, name] { if (RenameAnimationExpression(document, name, document.expressionName)) document.expressionName[0] = 0; };
            Gui::Separator();
            if (Gui::MenuItem("Delete")) edit = [&, name] { RemoveAnimationExpression(document, name); };
            Gui::EndPopup();
        }
        else if (Gui::IsItemHovered(GuiHoveredFlags_DelayNormal)) Gui::SetTooltip("%zu values. Amounts of several expressions add up.\nRight-click: replace, mirror, rename, delete", expression.values.size());
        if (clip)
        {
            Gui::SameLine();
            if (Gui::Button("Key") || (done && document.autoKey)) edit = [&, name] { KeyAnimationExpression(document, name); };
            if (Gui::IsItemHovered()) Gui::SetTooltip("Keys this expression's parameters at the playhead");
        }
        Gui::PopID();
    }
    Gui::SetNextItemWidth(-Gui::CalcTextSize("Save expression").x - Gui::GetStyle().FramePadding.x * 2.f - Gui::GetStyle().ItemSpacing.x);
    Gui::InputTextWithHint("##expressionName", "Name", document.expressionName, sizeof(document.expressionName));
    Gui::SameLine();
    if (ui.Button("Save expression"))
        edit = [&]
        {
            const std::string name = document.expressionName[0] ? document.expressionName : freeName("Expression");
            const bool saved = SaveAnimationExpression(document, name);
            if (saved) document.expressionName[0] = 0;
            if (auto* console = GetConsole())
                console->AddLog(saved ? ConsoleView::Level::Info : ConsoleView::Level::Warning, "[Animation] " + (saved ? "Saved the expression '" + name + "'." : document.error));
        };
    ui.Tooltip("Saves every value that is not at rest. An expression of the same name is replaced");
    Gui::TreePop();
    if (edit) edit();
}
}
