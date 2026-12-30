#include "pch.h"
#include "Editor/State/EditorViewState.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Editor/Core/Animation/AnimationPropertySearch.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/Animation/ControlRigOffsets.h"
#include "Editor/Core/Animation/ControlRigShapes.h"
#include "Editor/Core/Importers/ControlRigImport.h"
#include "Editor/Core/View/Views/AnimationView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRigBake.h"
#include "Core/Components/Animation/ControlRigBones.h"
#include "Core/Components/Animation/ControlRigBuilder.h"
#include "Core/Components/Animation/ControlSet.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/UI/Gui/Gui.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>

// The Animation Editor's side of ControlRig: boards and shapes in the view, the
// flat picker, the parameter panels and their keys.
namespace Engine::Editor
{
using namespace AnimationDocumentAccess;
using namespace AnimationTimelineVisuals;
using namespace AnimationPropertySearch;
using Engine::Components::ControlRig;
using Engine::Components::ControlShape;
using Kind = ControlRig::ControlKind;

namespace
{
ControlRig* SourceControls(const EditorState&, const Engine::Components::Skeleton* skeleton, bool add)
{
    auto* model = skeleton ? skeleton->ResolveModel() : nullptr;
    if (!model || !model->Owner) return nullptr;
    auto* rig = model->Owner->GetComponent<ControlRig>();
    return rig || !add ? rig : model->Owner->AddComponent<ControlRig>();
}
}

// ---- Edits -------------------------------------------------------------------
ControlRig* EditorState::AnimationControls(const AnimationDocument& document)
{
    auto* model = document.poseSkeleton ? document.poseSkeleton->ResolveModel() : nullptr;
    return model && model->Owner ? model->Owner->GetComponent<ControlRig>() : nullptr;
}

void EditorState::PrepareAnimationControls(AnimationDocument& document)
{
    const auto rigs = ControlRigsOf(document);
    const std::tuple<float, int, size_t> now{ document.playheadSeconds, document.clipIndex, document.rigIndex };
    const bool moved = now != document.controlValuesAt;
    document.controlValuesAt = now;
    for (auto* rig : rigs)
    {
        rig->keepEdits = true;
        if (moved) rig->ClearValues();
    }
}

void EditorState::SetAnimationControls(AnimationDocument& document, const std::vector<std::pair<std::string, float>>& given)
{
    auto* rig = AnimationControls(document);
    if (!rig || given.empty() || !document.poseScene) return;
    document.playing = false;
    document.controlValuesAt = { document.playheadSeconds, document.clipIndex, document.rigIndex };
    rig->keepEdits = true;
    auto values = given;
    if (document.controlsMirrored) ControlRigShapes::WithMirrors(*rig, values);
    for (const auto& [name, value] : values) rig->SetValue(name, value);
    document.poseScene->ApplyPoseConstraints();
    if (m_renderer) m_renderer->MarkDirty();
}

bool EditorState::KeyAnimationControls(AnimationDocument& document, const std::vector<std::string>& names)
{
    auto* rig = AnimationControls(document);
    if (!rig || names.empty()) return false;
    if (!document.sourceManager || document.clipIndex < 0 || document.clipIndex >= static_cast<int>(document.sourceManager->clips.size()))
    { document.error = "Choose or create an animation clip before keying controls."; return false; }
    auto before = document.sourceManager->clips;
    auto& clip = document.sourceManager->clips[document.clipIndex];
    const float time = AnimationLocalTime(document, document.rigIndex, document.clipIndex);
    std::vector<std::string> keyed;
    for (const auto& name : names)
        if (rig->FindParameter(name) && AnimationClipEditing::UpsertParameterKey(clip, name, time, rig->GetValue(name))) keyed.push_back(name);
    if (keyed.empty()) return false;
    for (const auto& name : keyed) rig->ClearValue(name);
    document.error.clear();
    RecordAnimationEdit(document, std::move(before));
    return true;
}

bool EditorState::DeleteAnimationControlKeys(AnimationDocument& document, const std::vector<std::string>& names)
{
    if (!document.sourceManager || document.clipIndex < 0 || document.clipIndex >= static_cast<int>(document.sourceManager->clips.size())) return false;
    auto before = document.sourceManager->clips;
    auto& clip = document.sourceManager->clips[document.clipIndex];
    const float time = AnimationLocalTime(document, document.rigIndex, document.clipIndex);
    bool removed = false;
    for (size_t index = 0; index < clip.rigParameters.size(); ++index)
        if (std::find(names.begin(), names.end(), clip.rigParameters[index].name) != names.end())
            removed = AnimationClipEditing::DeleteBoneKey(clip, AnimationClipEditing::ParameterNode(index), time) || removed;
    if (!removed) return false;
    document.selectedKeys.clear();
    RecordAnimationEdit(document, std::move(before));
    return true;
}

void EditorState::RestoreAnimationControls(AnimationDocument& document, const Engine::Serialization::JsonValue& controls)
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(), [&](const auto& item) { return item.index == document.rigIndex; });
    if (track == document.tracks.end()) return;
    for (const auto* skeleton : { track->sourceSkeleton, track->poseSkeleton })
        if (auto* rig = SourceControls(*this, skeleton, true)) rig->Deserialize(controls);
    track->rigConstraintsDirty = true;
    document.controlDrag = document.controlPickerDrag = {};
}

void EditorState::AnimationControlsChanged(AnimationDocument& document)
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(), [&](const auto& item) { return item.index == document.rigIndex; });
    auto* rig = AnimationControls(document);
    if (track == document.tracks.end() || !rig || !document.sourceManager) return;
    const auto* existing = SourceControls(*this, track->sourceSkeleton, false);
    auto before = existing ? existing->Serialize() : ControlRig().Serialize();
    if (auto* source = SourceControls(*this, track->sourceSkeleton, true)) source->Deserialize(rig->Serialize());
    track->rigConstraintsDirty = true;
    document.dirty = true;
    // A drag of a number is one step, not one for each frame.
    if (!document.controlSetupEditing)
    {
        RecordAnimationEdit(document, document.sourceManager->clips);
        if (!document.undo.empty()) document.undo.back().controlRig = std::move(before);
        document.controlSetupEditing = Gui::IsAvailable() && Gui::IsAnyItemActive();
    }
    else
    {
        RefreshAnimationDocumentTitle(document);
        SampleAnimationDocument(document);
    }
}

std::vector<Engine::Components::ControlSets::SetPointer> EditorState::FittingControlSets(AnimationDocument& document) const
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(), [&](const auto& item) { return item.index == document.rigIndex; });
    auto* model = track != document.tracks.end() && track->sourceSkeleton ? track->sourceSkeleton->ResolveModel() : nullptr;
    if (!model || !model->Owner) return {};
    return Engine::Components::ControlSets::Fitting(*model->Owner, &track->humanoid);
}

bool EditorState::BuildAnimationControls(AnimationDocument& document, const std::vector<std::string>& sets, std::string& message, const std::string& rigFile)
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(), [&](const auto& item) { return item.index == document.rigIndex; });
    auto* model = track != document.tracks.end() && track->sourceSkeleton ? track->sourceSkeleton->ResolveModel() : nullptr;
    if (!model || !model->Owner || !track->poseSkeleton || !document.sourceManager)
    { message = document.error = "Open a model with a rig first."; return false; }
    // Built on the source model, which stands at rest; the preview is posed.
    const bool had = model->Owner->GetComponent<ControlRig>() != nullptr;
    auto* source = SourceControls(*this, track->sourceSkeleton, true);
    auto before = source->Serialize();
    std::string failure;
    size_t added = 0;
    namespace Builder = Engine::Components::ControlRigBuilder;
    for (const auto& name : sets)
    {
        std::string problem;
        const auto set = Engine::Components::ControlSets::Find(name, problem);
        const auto built = set ? Engine::Components::ControlSets::Add(*source, *set, &track->humanoid) : Builder::Result{ false, 0, problem };
        added += built.added;
        auto& text = built.found ? message : failure;
        text += (text.empty() ? "" : " ") + built.message;
    }
    if (!rigFile.empty())
    {
        // Beside the character's other files, unless it is there or in the project already.
        std::string path = rigFile;
        try
        {
            std::error_code ignored;
            const auto folder = std::filesystem::path(track->sourceSkeleton->rigPath).parent_path();
            if (!folder.empty() && std::filesystem::is_directory(folder, ignored)) path = ControlRigImport::Copy(rigFile, folder).generic_string();
            const auto built = Builder::BuildFromFile(*source, path);
            added += built.found ? std::max<size_t>(built.added, 1) : 0;
            auto& text = built.found ? message : failure;
            text += (text.empty() ? "" : " ") + built.message;
        }
        catch (const std::exception& error) { failure += (failure.empty() ? "" : " ") + std::string(error.what()); }
    }
    if (!failure.empty()) message += (message.empty() ? "" : " ") + failure;
    document.error = failure;
    if (added)
    {
        const auto built = source->Serialize();
        if (auto* pose = SourceControls(*this, track->poseSkeleton, true)) pose->Deserialize(built);
        track->rigConstraintsDirty = true;
        RecordAnimationEdit(document, document.sourceManager->clips);
        if (!document.undo.empty()) document.undo.back().controlRig = std::move(before);
        document.controlsVisible = true;
    }
    else if (!had) SourceControls(*this, track->poseSkeleton, true);
    return failure.empty() || added;
}

bool EditorState::BakeAnimationControls(AnimationDocument& document, std::string& message)
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(), [&](const auto& item) { return item.index == document.rigIndex; });
    // Read from the source model, which stands at rest.
    const auto* source = track != document.tracks.end() ? SourceControls(*this, track->sourceSkeleton, false) : nullptr;
    if (!source || !document.sourceManager || document.clipIndex < 0 || document.clipIndex >= static_cast<int>(document.sourceManager->clips.size()))
    { message = document.error = "Baking controls needs a control rig and an animation with its keys."; return false; }
    auto before = document.sourceManager->clips;
    const auto result = Engine::Components::ControlRigBake::Bake(*source, document.sourceManager->clips[document.clipIndex], document.controlBakeRate, document.keyReduction);
    message = result.message;
    if (!result.done) { document.error = message; return false; }
    document.error.clear();
    document.selectedKeys.clear();
    if (auto* rig = AnimationControls(document)) rig->ClearValues();
    RecordAnimationEdit(document, std::move(before));
    return true;
}

bool EditorState::AddAnimationCorrective(AnimationDocument& document, const std::string& bone, const std::string& morph,
    std::optional<int> axis, std::optional<float> degrees, std::string& message)
{
    auto* rig = AnimationControls(document);
    if (!rig && document.poseSkeleton) rig = SourceControls(*this, document.poseSkeleton, true);
    if (!rig || !rig->FindBone(bone)) { message = document.error = "The model has no bone '" + bone + "'."; return false; }
    ControlRig::Driver driver;
    rig->Watch(driver, bone);
    driver.target = morph;
    const auto angle = [&](int around) { driver.sourceAxis = static_cast<ControlRig::AngleAxis>(around); return rig->SourceAngle(driver); };
    if (axis) angle(*axis);
    else
    {
        // The axis that has most of the turn, unless it is spread over several.
        const int bend = static_cast<int>(ControlRig::AngleAxis::Bend);
        int best = 0;
        for (int i = 1; i < 3; ++i) if (std::abs(angle(i)) > std::abs(angle(best))) best = i;
        angle(std::abs(angle(best)) > std::abs(angle(bend)) * .85f ? best : bend);
    }
    const float full = degrees.value_or(rig->SourceAngle(driver));
    if (!(std::abs(full) > .5f) || std::abs(full) > 180.f)
    { message = document.error = "Turn '" + bone + "' to the pose to correct first, or give its angle."; return false; }
    driver.keys = full > 0.f ? std::vector<glm::vec2>{ { 0.f, 0.f }, { full, 1.f } } : std::vector<glm::vec2>{ { full, 1.f }, { 0.f, 0.f } };
    rig->drivers.push_back(std::move(driver));
    rig->MarkConfigurationDirty();
    document.error.clear();
    AnimationControlsChanged(document);
    static constexpr const char* axes[]{ "around X", "around Y", "around Z", "any way" };
    char text[64];
    std::snprintf(text, sizeof(text), "%.1f degrees ", full);
    message = (morph.empty() ? "A new driver" : "'" + morph + "'") + " comes in as '" + bone + "' turns " + axes[static_cast<int>(rig->drivers.back().sourceAxis)] + ", in full at " + text + "from its bind pose.";
    return true;
}

void EditorState::SelectAnimationBone(AnimationDocument& document, const Engine::Core::Object* wanted)
{
    const auto& joints = document.poseSkeleton->ResolveJoints();
    const auto found = std::find(joints.begin(), joints.end(), wanted);
    if (!wanted || found == joints.end()) return;
    document.selectedBone = static_cast<int>(found - joints.begin());
    Engine::Editor::EditorViewState::For(*document.poseScene).SelectObject(*found);
    if (m_primaryHierarchy) m_primaryHierarchy->SetSelectedObject(*found);
    if (m_primaryProperties) m_primaryProperties->SetSelectedObject(*found);
}

// ---- The view ------------------------------------------------------------------
bool EditorState::DrawAnimationRigViewport(IEditorUi& ui, const EditorUiViewportInput& input, AnimationDocument& document)
{
    // The handles of the limbs come first; a control may lie behind one.
    const bool dragging = document.controlDrag.Active();
    const bool handles = !dragging && DrawAnimationRigHandles(ui, input, document);
    EditorUiViewportInput rest = input;
    if (handles) rest.leftClicked = false;
    const bool shapes = DrawAnimationControlShapes(ui, rest, document);
    // The character follows a control of its own rig at once, whether a shape, the gizmo or a number moved it.
    for (auto* rig : ControlRigsOf(document))
        if (rig->OwnRig() && rig->OwnRig()->HasEdits())
        {
            document.playing = false;
            rig->keepEdits = true;
            document.poseScene->ApplyPoseConstraints();
            if (m_renderer) m_renderer->MarkDirty();
        }
    return shapes || handles;
}

bool EditorState::DrawAnimationControlShapes(IEditorUi& ui, const EditorUiViewportInput& input, AnimationDocument& document)
{
    auto* rig = AnimationControls(document);
    const auto* camera = document.poseScene ? document.poseScene->editorCamera.GetComponent<Engine::Components::Camera>() : nullptr;
    if (!rig || !camera || !document.controlsVisible || input.available.x <= 1.f || input.available.y <= 1.f)
    { document.controlDrag = {}; return false; }
    const auto& joints = document.poseSkeleton->ResolveJoints();
    const auto* bone = document.selectedBone >= 0 && document.selectedBone < static_cast<int>(joints.size()) ? joints[document.selectedBone] : nullptr;
    document.controlDrag.turns = document.view && document.view->TurnsBones();
    auto result = ControlRigShapes::Update(ui, input, *rig, *camera, { document.controlSelected, bone ? bone->name : "" }, document.controlDrag);
    if (result.chosen)
    {
        document.playing = false;
        document.controlSelected = result.selection.control;
        if (!result.selection.bone.empty()) SelectAnimationBone(document, rig->FindBone(result.selection.bone));
    }
    // Recorded, and keyed at its end, as a drag of the view's own handles.
    if (document.view) document.view->SetControlDragging(document.controlDrag.bone >= 0);
    if (!result.values.empty()) SetAnimationControls(document, result.values);
    if (!result.finished.empty() && document.autoKey)
    {
        if (document.controlsMirrored)
            for (size_t i = 0, count = result.finished.size(); i < count; ++i)
                if (const auto* parameter = rig->FindParameter(result.finished[i]); parameter && !parameter->mirror.empty()) result.finished.push_back(parameter->mirror);
        KeyAnimationControls(document, result.finished);
    }
    return result.consumed;
}

// ---- The panel -------------------------------------------------------------------
void EditorState::DrawAnimationControls(IEditorUi& ui, AnimationDocument& document)
{
    if (!document.poseSkeleton || !AnimationPropertiesHeader(document, "Control rig", GuiTreeNodeFlags_DefaultOpen)) return;
    Gui::PushID("AnimationControls");
    if (!Gui::IsAnyItemActive()) document.controlSetupEditing = false;
    const auto log = [&](bool done, const std::string& message)
    { if (auto* console = GetConsole()) console->AddLog(done ? ConsoleView::Level::Info : ConsoleView::Level::Warning, "[Animation] " + message); };
    const auto buildButtons = [&]
    {
        std::string message;
        const auto sets = FittingControlSets(document);
        for (size_t i = 0; i < sets.size(); ++i)
        {
            if (i % 2) ui.SameLine();
            if (ui.Button(("Add " + sets[i]->name).c_str())) { const bool done = BuildAnimationControls(document, { sets[i]->path }, message); log(done, message); }
            ui.Tooltip(sets[i]->help.c_str());
        }
        if (sets.empty()) ui.DisabledLabel("No control set fits this model.");
        const auto* existing = AnimationControls(document);
        if (const std::string file = existing ? existing->FindRigFile() : std::string(); !file.empty())
        {
            if (ui.Button("Build from rig file")) { const bool done = BuildAnimationControls(document, {}, message, file); log(done, message); }
            ui.Tooltip(("The character's own controls, from " + file).c_str());
        }
    };
    auto* rig = AnimationControls(document);
    if (!rig || (!rig->OwnRig() && rig->parameters.empty() && rig->controls.empty() && rig->panels.empty()))
    {
        ui.DisabledLabel("Sliders, boards and shapes that pose the model.");
        buildButtons();
        Gui::PopID();
        return;
    }
    ui.Checkbox("Show in view", &document.controlsVisible);
    ui.Checkbox("Move both sides", &document.controlsMirrored);
    ui.Tooltip("A control takes the one of the other side along");
    if (!rig->SetValues().empty())
    {
        if (ui.Button(("Key " + std::to_string(rig->SetValues().size()) + " changed").c_str()))
        {
            std::vector<std::string> names;
            for (const auto& [name, value] : rig->SetValues()) names.push_back(name);
            KeyAnimationControls(document, names);
        }
        ui.Tooltip("Changed values go with the playhead unless they are keyed");
        ui.SameLine();
        if (ui.Button("Discard"))
        {
            rig->ClearValues();
            document.poseScene->ApplyPoseConstraints();
            if (m_renderer) m_renderer->MarkDirty();
        }
    }
    if (rig->OwnRig() && document.sourceManager && document.clipIndex >= 0 && document.clipIndex < static_cast<int>(document.sourceManager->clips.size()))
    {
        bool controls = document.sourceManager->clips[document.clipIndex].LeavesBonesToRig();
        if (!controls) Gui::TextWrapped("%s", "This clip moves the bones themselves, so the character's own controls do nothing in it.");
        if (!document.sourceManager->clips[document.clipIndex].channels.empty() && ui.Checkbox("Clip moves the rig's controls", &controls))
        {
            auto before = document.sourceManager->clips;
            document.sourceManager->clips[document.clipIndex].movesRigControls = controls;
            RecordAnimationEdit(document, std::move(before));
            rig = AnimationControls(document);
            if (!rig) { Gui::PopID(); return; }
        }
        ui.Tooltip("The rig then poses the character from the controls' keys; keys of other bones wait unused");
    }
    DrawAnimationControlPicker(document, *rig);
    DrawAnimationExpressions(ui, document, *rig);
    DrawAnimationControlParameters(ui, document, *rig);
    DrawAnimationCapture(ui, document);
    rig = AnimationControls(document);
    if (!rig) { Gui::PopID(); return; }
    if (Gui::TreeNode("Bake controls"))
    {
        ui.DisabledLabel("Turns the clip's control keys into bone, morph and IK switch keys.");
        Gui::SetNextItemWidth(Gui::Px(120.f));
        Gui::DragFloat("Samples per second", &document.controlBakeRate, .5f, 1.f, 240.f, "%.0f", GuiSliderFlags_AlwaysClamp);
        ui.Tooltip("Keys the motion does not need are left out, within the errors under Key editing");
        if (ui.Button("Bake controls to keys"))
        {
            std::string message;
            const bool done = BakeAnimationControls(document, message);
            log(done, message);
        }
        Gui::TreePop();
        // The rig may have gone with the edit.
        rig = AnimationControls(document);
        if (!rig) { Gui::PopID(); return; }
    }
    if (Gui::TreeNode("Set up control rig"))
    {
        if (!document.standaloneAssetPath.empty())
            ui.DisabledLabel("This is an animation file. Open the character's prefab to save the rig itself.");
        buildButtons();
        const auto& joints = document.poseSkeleton->ResolveJoints();
        const auto* joint = document.selectedBone >= 0 && document.selectedBone < static_cast<int>(joints.size()) ? joints[document.selectedBone] : nullptr;
        const auto driver = std::find_if(rig->drivers.begin(), rig->drivers.end(), [&](const auto& item)
            { return joint && item.kind == ControlRig::DriverTarget::Bone && item.target == joint->name; });
        if (driver != rig->drivers.end())
        {
            if (ui.Button(("Take pose of " + joint->name + " as '" + driver->parameter + "'").c_str()))
            {
                // Where the bone was moved to by hand, against where the clip has it.
                const auto read = [&]
                { return ControlRig::BoneTransform{ glm::vec3(joint->transform.position), joint->transform.rotation, joint->transform.scale }; };
                const auto posed = read();
                rig->ClearValues();
                SampleAnimationDocument(document);
                { const ControlOffsetsRemoved offsets(document); ControlRig::SetOffset(*driver, read(), posed); }
                rig->MarkConfigurationDirty();
                AnimationControlsChanged(document);
            }
            ui.Tooltip("Move the bone with the gizmo first: the driver then gives that pose at an amount of 1");
        }
        if (joint)
        {
            if (ui.Button(("Add corrective for " + joint->name).c_str()))
            {
                std::string message;
                const bool done = AddAnimationCorrective(document, joint->name, "", std::nullopt, std::nullopt, message);
                log(done, message + (done ? " Choose its morph under Drivers." : ""));
            }
            ui.Tooltip("Bend the bone first: a new driver then brings a morph or bone in fully at that angle");
        }
        if (rig->DrawProperties(ui)) AnimationControlsChanged(document);
        Gui::TreePop();
    }
    Gui::PopID();
}

void EditorState::DrawAnimationControlPicker(AnimationDocument& document, ControlRig& rig)
{
    std::vector<size_t> boards;
    for (size_t i = 0; i < rig.panels.size(); ++i) if (rig.panels[i].floating) boards.push_back(i);
    if (boards.empty()) return;
    if (boards.size() > 1 && Gui::BeginTabBar("##boards"))
    {
        for (size_t i = 0; i < boards.size(); ++i)
            if (Gui::BeginTabItem((rig.panels[boards[i]].name + "###board" + std::to_string(i)).c_str()))
            { document.controlPanelTab = static_cast<int>(i); Gui::EndTabItem(); }
        Gui::EndTabBar();
    }
    document.controlPanelTab = std::clamp(document.controlPanelTab, 0, static_cast<int>(boards.size()) - 1);
    const auto& panel = rig.panels[boards[document.controlPanelTab]];
    const glm::vec2 extent = glm::max(glm::vec2(panel.extent), glm::vec2(.01f));
    const float width = std::max(Gui::Px(80.f), std::min(Gui::GetContentRegionAvail().x, Gui::Px(420.f)));
    const float unit = width / (extent.x * 2.f);
    const GuiVec2 size(width, extent.y * 2.f * unit);
    Gui::InvisibleButton("##board", size);
    const GuiVec2 minimum = Gui::GetItemRectMin(), maximum = Gui::GetItemRectMax();
    const glm::vec2 middle((minimum.x + maximum.x) * .5f, (minimum.y + maximum.y) * .5f);
    const auto at = [&](const glm::vec2& place) { return GuiVec2(middle.x + place.x * unit, middle.y - place.y * unit); };
    auto* draw = Gui::GetWindowDrawList();
    draw->PushClipRect(minimum, maximum, true);
    draw->AddRectFilled(minimum, maximum, GUI_COL32(24, 27, 33, 255), Gui::Px(5.f));
    draw->AddRect(minimum, maximum, Gui::ColorConvertFloat4ToU32({ panel.color.r, panel.color.g, panel.color.b, .8f }), Gui::Px(5.f));
    const GuiVec2 cursor = Gui::GetIO().MousePos;
    const glm::vec2 mouse((cursor.x - middle.x) / unit, (middle.y - cursor.y) / unit);
    int hovered = -1;
    float closest = 1e9f;
    for (size_t i = 0; i < rig.controls.size(); ++i)
    {
        const auto& control = rig.controls[i];
        if (control.panel != panel.name || control.kind == Kind::Bone) continue;
        const float distance = glm::distance(mouse, glm::vec2(control.anchor.offset) + rig.HandlePlace(control));
        if (distance < std::max(control.size * 1.25f, Gui::Px(9.f) / unit) && distance < closest) { closest = distance; hovered = static_cast<int>(i); }
    }
    const bool active = Gui::IsItemActive();
    const int dragged = document.controlPickerDrag.control;
    if (!Gui::IsItemHovered() && !active) hovered = -1;
    if (active && dragged >= 0) hovered = dragged;
    Engine::Components::ControlStrokes own;
    for (size_t i = 0; i < rig.controls.size(); ++i)
    {
        const auto& control = rig.controls[i];
        if (control.panel != panel.name || control.kind == Kind::Bone) continue;
        const glm::vec2 place(control.anchor.offset), travel(control.travel), handle = place + rig.HandlePlace(control);
        const bool selected = document.controlSelected == control.name, under = static_cast<int>(i) == hovered;
        const glm::vec3 tint = selected ? ControlRigShapes::SelectedColor : under ? glm::mix(control.color, glm::vec3(1.f), .55f) : control.color;
        const GuiU32 color = Gui::ColorConvertFloat4ToU32({ tint.r, tint.g, tint.b, 1.f }), track = GUI_COL32(150, 160, 178, 120);
        const bool x = !control.xParameter.empty(), y = !control.yParameter.empty();
        if (control.kind == Kind::Slider)
        {
            if (x && y) draw->AddRect(at(place + glm::vec2(-travel.x, travel.y)), at(place + glm::vec2(travel.x, -travel.y)), track, Gui::Px(3.f));
            else if (x) draw->AddLine(at(place - glm::vec2(travel.x, 0.f)), at(place + glm::vec2(travel.x, 0.f)), track, Gui::Px(1.5f));
            else if (y) draw->AddLine(at(place - glm::vec2(0.f, travel.y)), at(place + glm::vec2(0.f, travel.y)), track, Gui::Px(1.5f));
        }
        const float turn = glm::radians(control.anchor.rotation.z);
        std::vector<GuiVec2> points;
        for (const auto& stroke : ControlRigShapes::Strokes(control, own))
        {
            points.clear();
            for (const auto& point : stroke)
                points.push_back(at(handle + glm::vec2(point.x * std::cos(turn) - point.y * std::sin(turn), point.x * std::sin(turn) + point.y * std::cos(turn)) * control.size));
            // Lines, since a polyline draws spikes at sharp corners.
            for (size_t p = 1; p < points.size(); ++p) draw->AddLine(points[p - 1], points[p], color, selected || under ? Gui::Px(2.6f) : Gui::Px(1.8f));
        }
        if (control.kind == Kind::Toggle)
            if (const auto* parameter = rig.FindParameter(control.xParameter); parameter && rig.GetValue(parameter->name) > parameter->minimum)
                draw->AddCircleFilled(at(handle), control.size * unit * .45f, color);
        const GuiVec2 text = Gui::CalcTextSize(control.name.c_str());
        // Below the shape where it is lowest, so that the name never lies on it.
        float lowest = 0.f;
        for (const auto& stroke : ControlRigShapes::Strokes(control, own)) for (const auto& point : stroke) lowest = std::min(lowest, point.y);
        const GuiVec2 below = at(place + glm::vec2(0.f, lowest * control.size - (control.kind == Kind::Slider && y ? travel.y : 0.f)));
        const float shrink = Gui::Px(12.f) / Gui::GetFontSize();
        draw->AddText(Gui::GetFont(), Gui::Px(12.f), { below.x - text.x * shrink * .5f, below.y + Gui::Px(2.f) },
            under || selected ? color : GUI_COL32(170, 176, 188, 220), control.name.c_str());
    }
    draw->PopClipRect();
    if (hovered >= 0 && !active)
    {
        const auto& control = rig.controls[hovered];
        std::string text = control.name;
        for (const auto* name : { &control.xParameter, &control.yParameter })
            if (const auto* parameter = rig.FindParameter(*name)) text += "\n" + parameter->name + ": " + ControlRigShapes::ValueLabel(rig, *parameter);
        Gui::SetTooltip("%s\nDouble-click: back to rest", text.c_str());
    }
    if (Gui::IsItemClicked() && hovered >= 0)
    {
        const auto control = rig.controls[hovered];
        document.controlSelected = control.name;
        std::vector<std::pair<std::string, float>> values;
        if (control.kind == Kind::Toggle) values = ControlRigShapes::Switched(rig, control);
        else if (Gui::IsMouseDoubleClicked(GuiMouseButton_Left)) values = ControlRigShapes::AtRest(rig, control);
        if (!values.empty())
        {
            SetAnimationControls(document, values);
            std::vector<std::string> names;
            for (const auto& [name, value] : values) names.push_back(name);
            if (document.autoKey) KeyAnimationControls(document, names);
        }
        else if (control.kind == Kind::Slider)
        {
            document.controlPickerDrag.control = hovered;
            document.controlPickerDrag.moved = false;
            document.controlPickerDrag.place = rig.HandlePlace(control);
        }
    }
    else if (active && dragged >= 0 && dragged < static_cast<int>(rig.controls.size()))
    {
        const auto& control = rig.controls[dragged];
        const GuiVec2 delta = Gui::GetIO().MouseDelta;
        if (delta.x != 0.f || delta.y != 0.f)
        {
            document.controlPickerDrag.place += glm::vec2(delta.x, -delta.y) / unit;
            document.controlPickerDrag.moved = true;
            SetAnimationControls(document, ControlRigShapes::ValuesAt(rig, control, glm::clamp(document.controlPickerDrag.place, -glm::vec2(control.travel), glm::vec2(control.travel))));
        }
    }
    if (Gui::IsItemDeactivated() && dragged >= 0 && dragged < static_cast<int>(rig.controls.size()))
    {
        document.controlPickerDrag.control = -1;
        if (document.controlPickerDrag.moved && document.autoKey)
        {
            auto values = ControlRigShapes::AtRest(rig, rig.controls[dragged]);
            if (document.controlsMirrored) ControlRigShapes::WithMirrors(rig, values);
            std::vector<std::string> names;
            for (const auto& [name, value] : values) names.push_back(name);
            KeyAnimationControls(document, names);
        }
    }
}

bool EditorState::FocusAnimationControls(AnimationDocument& document, const std::string& name)
{
    const auto* rig = AnimationControls(document);
    const auto* panel = rig ? rig->FindPanel(name) : nullptr;
    auto* camera = panel && document.poseScene ? document.poseScene->editorCamera.GetComponent<Engine::Components::Camera>() : nullptr;
    if (!camera) return false;
    std::vector<glm::vec3> points;
    glm::vec3 normal(0.f), up(0.f);
    const auto take = [&](const glm::mat4& matrix)
    {
        normal -= glm::normalize(glm::vec3(matrix[2])); // a panel's z points away from the viewer
        up += glm::normalize(glm::vec3(matrix[1]));
    };
    if (panel->floating)
    {
        const glm::mat4 board = rig->PanelMatrix(*panel);
        take(board);
        for (const float x : { -1.f, 1.f }) for (const float y : { -1.f, 1.f })
            points.push_back(glm::vec3(board * glm::vec4(panel->extent.x * x, panel->extent.y * y, 0.f, 1.f)));
        // The board controls what it floats beside, so that is in the picture too.
        ControlRig::Panel beside = *panel;
        beside.anchor.offset = glm::vec3(0.f);
        const glm::mat4 bone = rig->PanelMatrix(beside);
        for (const glm::vec2 corner : { glm::vec2(-1.f, 0.f), glm::vec2(1.f, 0.f), glm::vec2(0.f, panel->extent.y) })
            points.push_back(glm::vec3(bone * glm::vec4(corner, 0.f, 1.f)));
    }
    for (const auto& control : rig->controls)
    {
        if (control.panel != panel->name) continue;
        const glm::mat4 matrix = rig->ControlMatrix(control);
        if (!panel->floating && control.kind != Kind::Bone) take(matrix);
        const float size = std::max(control.size * rig->controlScale, glm::length(glm::vec2(control.travel)));
        for (const glm::vec2 corner : { glm::vec2(-size, 0.f), glm::vec2(size, 0.f), glm::vec2(0.f, -size), glm::vec2(0.f, size) })
            points.push_back(glm::vec3(matrix * glm::vec4(corner, 0.f, 1.f)));
    }
    if (points.empty()) return false;
    // Shapes around bones lie every way: look at them as at the rig's boards.
    if (glm::length(normal) < .01f)
        for (const auto& other : rig->panels) if (other.floating) take(rig->PanelMatrix(other));
    if (glm::length(normal) < .01f) { normal = glm::vec3(0.f, 0.f, -1.f); up = glm::vec3(0.f, 1.f, 0.f); }
    normal = glm::normalize(normal);
    up = std::abs(glm::dot(normal, glm::vec3(0.f, 1.f, 0.f))) < .95f ? glm::vec3(0.f, 1.f, 0.f) : glm::normalize(up);
    const glm::vec3 right = glm::normalize(glm::cross(normal, up)), above = glm::cross(right, normal);
    glm::vec3 low(1e9f), high(-1e9f);
    for (const auto& point : points)
    {
        const glm::vec3 place(glm::dot(point, right), glm::dot(point, above), glm::dot(point, normal));
        low = glm::min(low, place);
        high = glm::max(high, place);
    }
    const glm::vec3 middle = (low + high) * .5f, half = (high - low) * .5f;
    const float width = document.view ? static_cast<float>(document.view->GetWidth()) : 0.f, height = document.view ? static_cast<float>(document.view->GetHeight()) : 0.f;
    const float aspect = width > 0.f && height > 0.f ? width / height : 1.5f;
    const float distance = std::max(half.y, half.x / aspect) * 1.1f / std::tan(glm::radians(camera->fov) * .5f) + half.z;
    auto pose = camera->GetWorldPose();
    pose.target = glm::dvec3(right * middle.x + above * middle.y + normal * middle.z);
    pose.eye = pose.target + glm::dvec3(normal * std::max(distance, .05f));
    pose.up = up;
    EditorViewState::For(*document.poseScene).StopCameraFollow();
    camera->SetWorldPose(pose);
    if (m_renderer) m_renderer->MarkDirty();
    return true;
}

void EditorState::DrawAnimationControlParameters(IEditorUi& ui, AnimationDocument& document, ControlRig& rig)
{
    if (rig.parameters.size() > 12)
        ui.SearchInput("##controlSearch", document.controlSearch, sizeof(document.controlSearch), "Find parameter...");
    else document.controlSearch[0] = 0;
    const std::string filter = LowerText(document.controlSearch);
    const Engine::Model::AnimationClip* clip = document.sourceManager && document.clipIndex >= 0 &&
        document.clipIndex < static_cast<int>(document.sourceManager->clips.size()) ? &document.sourceManager->clips[document.clipIndex] : nullptr;
    const float time = clip ? AnimationLocalTime(document, document.rigIndex, document.clipIndex) : 0.f;
    std::vector<std::pair<std::string, float>> changed;
    std::vector<std::string> key, unkey;
    std::string focus;
    const auto row = [&](const ControlRig::Parameter& parameter)
    {
        Gui::PushID(parameter.name.c_str());
        const Engine::Model::AnimationClip::ComponentMorphTrack* track = nullptr;
        if (clip)
            for (const auto& item : clip->rigParameters) if (item.name == parameter.name && !item.times.empty()) track = &item;
        const bool keyed = track && std::any_of(track->times.begin(), track->times.end(), [&](float at) { return std::abs(at - time) <= 1e-4f; });
        // A diamond: filled on a key, an outline in an animated parameter.
        const float side = Gui::GetFrameHeight();
        if (Gui::InvisibleButton("##key", { side, side }) && clip) (keyed ? unkey : key).push_back(parameter.name);
        const GuiVec2 low = Gui::GetItemRectMin();
        const GuiVec2 middle(low.x + side * .5f, low.y + side * .5f);
        const float radius = side * .26f;
        const GuiU32 color = Gui::GetColorU32(rig.IsSet(parameter.name) ? GuiVec4(1.f, .62f, .3f, 1.f) : track ? GuiVec4(1.f, .85f, .45f, 1.f) : GuiVec4(.6f, .63f, .7f, .8f));
        const GuiVec2 points[]{ { middle.x, middle.y - radius }, { middle.x + radius, middle.y }, { middle.x, middle.y + radius }, { middle.x - radius, middle.y } };
        if (keyed) Gui::GetWindowDrawList()->AddConvexPolyFilled(points, 4, color);
        else Gui::GetWindowDrawList()->AddPolyline(points, 4, color, GuiDrawFlags_Closed, 1.4f);
        if (Gui::IsItemHovered())
            Gui::SetTooltip("%s", !clip ? "Choose a clip to key this parameter" : keyed ? "Remove the key here" : rig.IsSet(parameter.name) ? "Changed, not keyed: click to key it" : "Key it here");
        Gui::SameLine(0.f, Gui::Px(4.f));
        float value = rig.GetValue(parameter.name);
        const float before = value;
        const float labelWidth = std::min(Gui::Px(130.f), Gui::GetContentRegionAvail().x * .4f);
        const float left = Gui::GetCursorPosX();
        const GuiVec2 textAt = Gui::GetCursorScreenPos();
        Gui::AlignTextToFramePadding();
        Gui::PushClipRect(textAt, { textAt.x + labelWidth - Gui::Px(4.f), textAt.y + side }, true);
        Gui::TextUnformatted(parameter.name.c_str());
        Gui::PopClipRect();
        Gui::SameLine(left + labelWidth);
        Gui::SetNextItemWidth(-FLT_MIN);
        if (parameter.kind == ControlRig::ParameterKind::Toggle)
        {
            bool on = value > (parameter.minimum + parameter.maximum) * .5f;
            if (Gui::Checkbox("##value", &on)) value = on ? parameter.maximum : parameter.minimum;
        }
        else if (parameter.kind == ControlRig::ParameterKind::Choice && !parameter.choices.empty())
        {
            const int selected = std::clamp(static_cast<int>(value - parameter.minimum + .5f), 0, static_cast<int>(parameter.choices.size()) - 1);
            if (Gui::BeginCombo("##value", parameter.choices[selected].c_str()))
            {
                for (size_t i = 0; i < parameter.choices.size(); ++i)
                    if (Gui::Selectable((parameter.choices[i] + "###" + std::to_string(i)).c_str(), static_cast<int>(i) == selected))
                        value = parameter.minimum + static_cast<float>(i);
                Gui::EndCombo();
            }
        }
        else Gui::SliderFloat("##value", &value, parameter.minimum, parameter.maximum, "%.2f", GuiSliderFlags_AlwaysClamp);
        if (value != before) { changed.emplace_back(parameter.name, value); document.controlSelected = parameter.name; }
        if (Gui::IsItemDeactivatedAfterEdit() && document.autoKey && clip)
        {
            key.push_back(parameter.name);
            if (document.controlsMirrored && !parameter.mirror.empty()) key.push_back(parameter.mirror);
        }
        else if (value != before && document.autoKey && clip && parameter.kind != ControlRig::ParameterKind::Slider) key.push_back(parameter.name);
        if (Gui::BeginPopupContextItem("##parameter"))
        {
            if (Gui::MenuItem("Back to rest")) changed.emplace_back(parameter.name, parameter.value);
            if (track && Gui::MenuItem("Show curve"))
            {
                document.controlSelected = parameter.name;
                document.propertiesJumpTarget = "Curves";
            }
            if (track && Gui::MenuItem("Previous key"))
            {
                const auto found = std::lower_bound(track->times.begin(), track->times.end(), time - 1e-4f);
                if (found != track->times.begin()) { document.playheadSeconds += *(found - 1) - time; document.playing = false; SampleAnimationDocument(document); }
            }
            if (track && Gui::MenuItem("Next key"))
            {
                const auto found = std::upper_bound(track->times.begin(), track->times.end(), time + 1e-4f);
                if (found != track->times.end()) { document.playheadSeconds += *found - time; document.playing = false; SampleAnimationDocument(document); }
            }
            Gui::EndPopup();
        }
        Gui::PopID();
    };
    const auto group = [&](const std::string& name, bool known, ControlRig::Panel* panel)
    {
        std::vector<const ControlRig::Parameter*> members;
        for (const auto& parameter : rig.parameters)
            if ((known ? parameter.panel == name : !rig.FindPanel(parameter.panel)) &&
                (filter.empty() || LowerText(parameter.name).find(filter) != std::string::npos)) members.push_back(&parameter);
        const auto* own = panel ? rig.OwnRig() : nullptr;
        const bool ownShapes = own && std::any_of(own->Rig().bones.begin(), own->Rig().bones.end(), [&](const auto& bone)
        { const auto& in = bone.control.collections; return bone.isControl && std::find(in.begin(), in.end(), name) != in.end(); });
        const bool shapes = panel && std::any_of(rig.controls.begin(), rig.controls.end(), [&](const auto& control) { return control.panel == name; });
        if (members.empty() && ((!shapes && !ownShapes) || !filter.empty())) return;
        Gui::PushID(name.c_str());
        if (panel && (shapes || ownShapes || panel->floating))
        {
            // Shown or hidden is part of the rig, like a layer.
            if (Gui::Checkbox("##shown", &panel->visible)) AnimationControlsChanged(document);
            if (Gui::IsItemHovered()) Gui::SetTooltip("Show these controls in the view");
            Gui::SameLine();
            if (shapes)
            {
                if (Gui::SmallButton("View")) focus = name;
                if (Gui::IsItemHovered()) Gui::SetTooltip("Look at these controls from the front");
                Gui::SameLine();
            }
        }
        const std::string title = (name.empty() ? "Parameters" : name) + (members.empty() ? "" : " (" + std::to_string(members.size()) + ")") + "###group";
        if (!filter.empty()) Gui::SetNextItemOpen(true, GuiCond_Always);
        if (members.empty()) Gui::TextUnformatted(name.c_str());
        else if (Gui::TreeNodeEx(title.c_str(), members.size() <= 24 ? GuiTreeNodeFlags_DefaultOpen : 0))
        {
            for (const auto* parameter : members) row(*parameter);
            if (clip && Gui::SmallButton("Key all of these")) for (const auto* parameter : members) key.push_back(parameter->name);
            Gui::TreePop();
        }
        Gui::PopID();
    };
    // The selected control's own properties first, as Blender shows them.
    const auto& joints = document.poseSkeleton->ResolveJoints();
    if (const auto* joint = document.selectedBone >= 0 && document.selectedBone < static_cast<int>(joints.size()) ? joints[document.selectedBone] : nullptr; joint && filter.empty())
    {
        Gui::PushID("ofSelected");
        bool any = false;
        for (const auto& parameter : rig.parameters)
            if (!parameter.rigProperty.empty() && parameter.rigBone == joint->name)
            {
                if (!any) Gui::TextDisabled("%s", ("Of " + joint->name).c_str());
                any = true;
                row(parameter);
            }
        if (any) Gui::Separator();
        Gui::PopID();
    }
    for (size_t i = 0; i < rig.panels.size(); ++i) group(std::string(rig.panels[i].name), true, &rig.panels[i]);
    group("", false, nullptr);
    if (!focus.empty()) FocusAnimationControls(document, focus);
    if (!changed.empty()) SetAnimationControls(document, changed);
    if (!key.empty()) KeyAnimationControls(document, key);
    if (!unkey.empty()) DeleteAnimationControlKeys(document, unkey);
}
}
