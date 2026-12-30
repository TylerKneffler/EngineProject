#include "pch.h"
#include "Editor/State/EditorState.h"
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/Animation/AnimationPropertySearch.h"
#include "Editor/Diagnostics/FrameActivity.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationClipMapping.h"
#include "Editor/Core/Animation/AnimationRigSelection.h"
#include "Editor/Core/Animation/AnimationEditorSource.h"
#include "Editor/Core/Importers/AnimationPrefabBinder.h"
#include "Editor/Core/View/ViewFactory.h"
#include "Editor/Core/View/Views/AnimationView.h"
#include "Editor/Core/View/Views/GameView.h"
#include "Editor/Core/View/Views/HierarchyView.h"
#include "Editor/Core/View/Views/PropertiesView.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/UI/EditorIcons.h"
#include "Editor/Core/Animation/SkeletonBindPose.h"
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/RigConstraints.h"
#include "Core/Components/Animation/TwoBoneIK.h"
#include "Core/Components/Animation/ChainIK.h"
#include "Core/Model/Animation/AnimationControlSpace.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Transform.h"
#include "Core/Serialization/SceneSerializer.h"
#include "Core/Serialization/Json.h"
#include "Core/Components/ComponentReference.h"
#include "Core/Model/Animation/RigAsset.h"
#include "Core/Model/Animation/PoseAsset.h"
#include "Core/Model/Animation/AnimationClipAsset.h"
#include "Core/Model/Animation/AnimationPackAsset.h"
#include "Core/Model/Animation/AnimationRigMapping.h"
#include "Core/Scene/Object.h"
#include "Core/Prefab/PrefabAsset.h"
#include "Core/UI/Gui/Gui.h"
#include "Editor/State/EditorStateDocuments.h"
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>
#include <cstring>

namespace Engine::Editor
{
using namespace AnimationDocumentAccess;
using namespace AnimationTimelineVisuals;
using namespace AnimationPropertySearch;

void EditorState::DrawAnimationProperties(IEditorUi& ui,
    AnimationDocument& document)
{
    if (!document.sourceManager)
    {
        ui.DisabledLabel("Drop a prefab, scene object, or .anim onto the Animation Editor.");
        if (!document.error.empty()) ui.ColoredLabel(
            document.error.c_str(), { 1.f, .5f, .35f, 1.f });
        return;
    }
    Gui::PushID(&document);
    document.drawingProperties = true;
    struct FinishProperties
    {
        AnimationDocument& document;
        ~FinishProperties()
        {
            document.drawingProperties = false;
            document.propertiesHeaderOverride = -1;
            Gui::PopID();
        }
    } finishProperties{document};
    const char* sections[]{"Rig details", "Key editing", "Curves", "Control rig", "Model rig constraints",
        "Humanoid animation mapping", "Viewport rig controls", "Pose controller keys",
        "Pose library and symmetry", "Chain and full-body IK", "Model animations",
        "Repair bone mappings", "Selected bone", "Two-bone IK"};
    const auto setExpanded = [&](bool open)
    {
        document.propertiesHeaderOverride = open ? 1 : 0;
        document.propertiesSearch[0] = '\0';
        document.propertiesJumpTarget.clear();
        // Set hidden descendants too, so reopening Selected bone after
        // Collapse all does not reveal an IK section left expanded earlier.
        for (const char* section : sections)
            Gui::SetItemOpen(section, open);
        if (m_primaryProperties) m_primaryProperties->SetComponentHeadersOpen(open);
    };
    if (ui.Button(document.propertiesOutlineOpen
            ? "List <##animationOutline" : "List >##animationOutline", Gui::Px(48.f)))
        document.propertiesOutlineOpen = !document.propertiesOutlineOpen;
    ui.Tooltip("Show or hide the animation section outline");
    ui.SameLine();
    if (ui.Button("-##collapseAnimationProperties", Gui::Px(24.f)))
        setExpanded(false);
    ui.Tooltip("Collapse all animation sections and selected bone components");
    ui.SameLine();
    if (ui.Button("+##expandAnimationProperties", Gui::Px(24.f)))
        setExpanded(true);
    ui.Tooltip("Expand all animation sections and selected bone components");
    ui.SameLine();
    ui.SearchInput("##animationPropertiesSearch", document.propertiesSearch,
        sizeof(document.propertiesSearch), "Find animation section...");
    if (document.propertiesOutlineOpen)
    {
        if (ui.BeginChildRegion("animationSectionOutline", Gui::Px(112.f)))
        {
            for (const char* section : sections)
                if ((std::strcmp(section, "Humanoid animation mapping") || IsAnimationRigHumanoid(document)) && ui.Selectable(section))
                {
                    document.propertiesJumpTarget = section;
                    document.propertiesSearch[0] = '\0';
                }
        }
        ui.EndChild();
    }
    ui.Separator();
    if (AnimationPropertiesHeader(document, "Rig details"))
    {
        const std::string rigLabel = document.rigName + " / " +
            std::filesystem::path(document.path).filename().string();
        ui.ValueLabel("Rig", rigLabel.c_str());
        ui.ValueLabel("Rig asset", document.rigPath.empty()
            ? "Created when the clip is saved" : document.rigPath.c_str());
        DrawAnimationRigType(ui, document);
        if (document.boundMeshNames.empty())
            ui.DisabledLabel("No skinned meshes are bound to this skeleton.");
        else
            for (size_t index = 0; index < document.boundMeshNames.size(); ++index)
                ui.ValueLabel(index == 0 ? "Bound meshes" : "",
                    document.boundMeshNames[index].c_str());
    }
    if (AnimationPropertiesHeader(document, "Key editing"))
    {
        DrawAnimationKeyTools(ui, document);
        Gui::SetNextItemWidth(Gui::Px(160.f));
        Gui::SliderFloat("Timeline zoom", &document.timelinePixelsPerSecond,
            35.f, 3200.f, "%.0f px/s", GuiSliderFlags_Logarithmic);
    }
    DrawAnimationCurves(ui, document);
    DrawAnimationControls(ui, document);
    DrawAnimationRigConstraints(ui, document);
    DrawAnimationRigControls(ui, document);
    if (AnimationPropertiesHeader(document, "Pose controller keys"))
    {
        using Space = Engine::Model::AnimationClip::ControllerKey::Space;
        ui.ValueLabel("New key target space",
            document.controllerSpace == Space::Body ? "Body" : "World");
        if (ui.Button("Body##ControllerSpace"))
            document.controllerSpace = Space::Body;
        ui.SameLine();
        if (ui.Button("World##ControllerSpace"))
            document.controllerSpace = Space::World;
        ui.DisabledLabel("Body follows the model root; World stays in scene space.");
        if (ui.Button("Bake IK and controllers to bone keys (30 fps)"))
            BakeAnimationLimbs(document);
    }
    DrawAnimationPoseLibrary(ui, document);
    DrawAnimationChainIK(ui, document);
    ui.Separator();
    if (AnimationPropertiesHeader(document, "Model animations", GuiTreeNodeFlags_DefaultOpen))
        DrawAnimationLayerTools(ui, document);
    DrawAnimationMappingRepair(ui, document);
    const std::string saveLabel = std::string(Icons::Save) +
        (document.sourceObject ? " Apply Animation to Object" :
            !document.standaloneAssetPath.empty() ? " Save Animation" : " Save Selected Rigs");
    if (ui.Button(saveLabel.c_str()))
        SaveAnimationRigs(document);
    if (!document.error.empty()) ui.ColoredLabel(document.error.c_str(),
        { 1.f, .5f, .35f, 1.f });

    if (!AnimationPropertiesHeader(document, "Selected bone", GuiTreeNodeFlags_DefaultOpen)) return;
    const auto& joints = document.poseSkeleton->ResolveJoints();
    if (document.selectedBone < 0 ||
        document.selectedBone >= static_cast<int>(joints.size()) ||
        !joints[document.selectedBone]) return;
    auto* joint = joints[document.selectedBone];
    auto* bone = joint->GetComponent<Engine::Components::AnimationBone>();
    if (!bone && document.selectedBone >= static_cast<int>(
            document.poseSkeleton->jointNodes.size())) return;
    const unsigned nodeIndex = bone ? bone->nodeIndex :
        document.poseSkeleton->jointNodes[document.selectedBone];
    ui.Separator();
    const std::string boneInfo = joint->name + " (node " +
        std::to_string(nodeIndex) + ")";
    ui.ValueLabel("Selected bone", boneInfo.c_str());
    auto& transform = joint->transform;
    const glm::dvec3 oldPosition = transform.position;
    const glm::vec3 oldRotation = transform.rotation;
    const glm::vec3 oldScale = transform.scale;
    float angles[]{ glm::degrees(oldRotation.x),
        glm::degrees(oldRotation.y), glm::degrees(oldRotation.z) };
    glm::vec3 editedPosition(transform.position);
    const bool positionChanged = ui.DragFloat3("Pose position",
        &editedPosition.x, .01f);
    if (positionChanged) transform.position = glm::dvec3(editedPosition);
    const bool rotationChanged = ui.DragFloat3("Pose rotation (degrees)",
        angles, .5f);
    if (rotationChanged)
        transform.rotation = { glm::radians(angles[0]),
            glm::radians(angles[1]), glm::radians(angles[2]) };
    const bool scaleChanged = ui.DragFloat3("Pose scale",
        &transform.scale.x, .01f);
    uint8_t channels = 0;
    if (positionChanged && transform.position != oldPosition)
        channels |= Engine::Components::Transform::EditorPosition;
    if (rotationChanged && transform.rotation != oldRotation)
        channels |= Engine::Components::Transform::EditorRotation;
    if (scaleChanged && transform.scale != oldScale)
        channels |= Engine::Components::Transform::EditorScale;
    if (channels)
    {
        document.playing = false;
        transform.NotifyEditorTransformChanged(channels);
        document.poseControlEditPending = true;
        if (m_renderer) m_renderer->MarkDirty();
    }
    if (document.poseControlEditPending && !ui.IsAnyItemActive())
    {
        document.poseControlEditPending = false;
        if (document.autoKey) AddAnimationKey(document);
    }
    // A selected tip and its two parents form an authoring IK chain.
    auto* lower = joint->Parent;
    auto* upper = lower ? lower->Parent : nullptr;
    const bool validChain = upper && lower &&
        std::find(joints.begin(), joints.end(), upper) != joints.end() &&
        std::find(joints.begin(), joints.end(), lower) != joints.end();
    if (validChain && AnimationPropertiesHeader(document, "Two-bone IK"))
    {
        if (document.ikControlTip != document.selectedBone ||
            document.ikControlTime != document.playheadSeconds)
        {
            ReadAnimationLimbControls(document, *upper, *lower, *joint, nodeIndex);
        }
        ui.ValueLabel("Chain", (upper->name + " / " + lower->name +
            " / " + joint->name).c_str());
        using ControlSpace = Engine::Model::AnimationClip::LimbKey::Space;
        const auto switchSpace = [&](ControlSpace space,
            const Engine::Core::ComponentReference* prop = nullptr)
        {
            const auto& reference = prop ? *prop : document.ikPropReference;
            if (document.ikSpace == space &&
                (space != ControlSpace::Prop ||
                    (document.ikPropReference.objectPath == reference.objectPath &&
                     document.ikPropReference.objectName == reference.objectName))) return;
            const auto oldSpace = document.ikSpace;
            const int oldNode = document.ikSpaceNode;
            const auto oldProp = document.ikPropReference;
            document.ikSpace = space;
            document.ikSpaceNode = -1;
            if (prop) document.ikPropReference = *prop;
            if (!AddAnimationLimbKey(document, *upper, *lower, *joint, false))
            {
                document.ikSpace = oldSpace;
                document.ikSpaceNode = oldNode;
                document.ikPropReference = oldProp;
            }
        };
        ui.ValueLabel("Control space", document.ikSpace == ControlSpace::Local
            ? "Local" : document.ikSpace == ControlSpace::World ? "World"
            : document.ikSpace == ControlSpace::Prop ? "Prop" : "Body");
        if (ui.Button("Local##IKSpace")) switchSpace(ControlSpace::Local);
        Gui::SameLine();
        if (ui.Button("World##IKSpace")) switchSpace(ControlSpace::World);
        Gui::SameLine();
        if (ui.Button("Body##IKSpace")) switchSpace(ControlSpace::Body);
        Gui::SameLine();
        if (ui.Button("Prop##IKSpace") && document.ikPropReference.IsAssigned())
            switchSpace(ControlSpace::Prop);
        if (document.poseScene)
        {
            const char* propName = document.ikPropReference.IsAssigned()
                ? document.ikPropReference.objectName.c_str() : "Choose prop";
            if (Gui::BeginCombo("Prop reference", propName))
            {
                size_t index = 0;
                for (const auto& object : document.poseScene->GetObjects())
                {
                    auto* candidate = object.get();
                    if (!candidate) continue;
                    bool inChain = false;
                    for (auto* parent = candidate; parent; parent = parent->Parent)
                        if (parent == upper) { inChain = true; break; }
                    if (inChain) continue;
                    const auto reference = Engine::Core::CaptureComponentReference(
                        &candidate->transform, "Transform");
                    Gui::PushID(static_cast<int>(index++));
                    if (Gui::Selectable(candidate->name.c_str(),
                            document.ikSpace == ControlSpace::Prop &&
                            document.ikPropReference.objectPath == reference.objectPath))
                        switchSpace(ControlSpace::Prop, &reference);
                    Gui::PopID();
                }
                Gui::EndCombo();
            }
        }
        bool changed = ui.DragFloat3("IK target (world)",
            &document.ikTarget.x, .01f);
        changed = ui.DragFloat3("IK pole (world)",
            &document.ikPole.x, .01f) || changed;
        float targetAngles[]{ glm::degrees(document.ikTargetRotation.x),
            glm::degrees(document.ikTargetRotation.y),
            glm::degrees(document.ikTargetRotation.z) };
        if (ui.DragFloat3("IK target rotation (degrees)", targetAngles, .5f))
        {
            document.ikTargetRotation = glm::radians(glm::vec3(
                targetAngles[0], targetAngles[1], targetAngles[2]));
            changed = true;
        }
        changed = ui.DragFloat("IK position weight",
            &document.ikPositionWeight, .01f, 0.f, 1.f) || changed;
        changed = ui.DragFloat("IK rotation weight",
            &document.ikRotationWeight, .01f, 0.f, 1.f) || changed;
        if (ui.Button("Switch to IK (match pose)"))
        {
            document.ikBlend = 1.f;
            AddAnimationLimbKey(document, *upper, *lower, *joint, true);
        }
        if (ui.Button("Switch to FK (match pose)"))
        {
            document.ikBlend = 0.f;
            AddAnimationLimbKey(document, *upper, *lower, *joint, true);
        }
        if (ui.DragFloat("FK / IK blend", &document.ikBlend, .01f, 0.f, 1.f))
        {
            document.ikBlend = std::clamp(document.ikBlend, 0.f, 1.f);
            changed = true;
        }
        if (changed)
        {
            const glm::mat4 targetWorld = glm::translate(glm::mat4(1.f),
                document.ikTarget) * glm::mat4_cast(
                    glm::quat(document.ikTargetRotation));
            if (Engine::Components::TwoBoneIK::Solve(*upper, *lower, *joint,
                    document.ikTarget, document.ikPole,
                    document.ikPositionWeight, document.ikRotationWeight,
                    &targetWorld))
            {
                upper->transform.NotifyEditorTransformChanged(
                    Engine::Components::Transform::EditorRotation);
                lower->transform.NotifyEditorTransformChanged(
                    Engine::Components::Transform::EditorRotation);
                joint->transform.NotifyEditorTransformChanged(
                    Engine::Components::Transform::EditorRotation);
                document.ikControlEditPending = true;
                if (m_renderer) m_renderer->MarkDirty();
            }
        }
        if (document.ikControlEditPending && !ui.IsAnyItemActive())
        {
            document.ikControlEditPending = false;
            if (document.autoKey)
                AddAnimationLimbKey(document, *upper, *lower, *joint, false);
        }
        if (ui.Button("Key FK/IK controls"))
            AddAnimationLimbKey(document, *upper, *lower, *joint, false);
        if (ui.Button("Key current IK pose to bones"))
            AddAnimationIKKeys(document, *upper, *lower, *joint);
        if (ui.Button("Bake IK and controllers to bone keys (30 fps)"))
            BakeAnimationLimbs(document);
    }
}


}
