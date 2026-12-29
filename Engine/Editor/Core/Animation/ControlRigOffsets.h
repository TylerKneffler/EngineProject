#pragma once
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/Model.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <utility>
#include <vector>

// A control rig adds to the bones after the clip has posed them. Whoever keys
// bones must key what is below, or the offset would be added to itself.
namespace Engine::Editor
{
template<class Document>
std::vector<Engine::Components::ControlRig*> ControlRigsOf(const Document& document)
{
    std::vector<Engine::Components::ControlRig*> rigs;
    for (const auto& track : document.tracks)
    {
        auto* model = track.poseSkeleton ? track.poseSkeleton->ResolveModel() : nullptr;
        auto* rig = model && model->Owner ? model->Owner->template GetComponent<Engine::Components::ControlRig>() : nullptr;
        if (rig && std::find(rigs.begin(), rigs.end(), rig) == rigs.end()) rigs.push_back(rig);
    }
    return rigs;
}

// The preview's bones without the offsets, until the end of the scope.
class ControlOffsetsRemoved
{
public:
    template<class Document> explicit ControlOffsetsRemoved(const Document& document)
    {
        for (auto* rig : ControlRigsOf(document))
            if (rig->HasOffsets()) { rig->RemoveOffsets(); m_scene = document.poseScene.get(); }
    }
    ~ControlOffsetsRemoved() { if (m_scene) m_scene->ApplyPoseConstraints(); }
    ControlOffsetsRemoved(const ControlOffsetsRemoved&) = delete;
    ControlOffsetsRemoved& operator=(const ControlOffsetsRemoved&) = delete;
private:
    Engine::Scene::Scene* m_scene = nullptr;
};

// Control rigs that drive nothing while the preview is sampled at many times.
class ControlOffsetsIdle
{
public:
    template<class Document> explicit ControlOffsetsIdle(const Document& document)
    { for (auto* rig : ControlRigsOf(document)) { m_rigs.emplace_back(rig, rig->influence); rig->influence = 0.f; } }
    ~ControlOffsetsIdle() { for (const auto& [rig, influence] : m_rigs) rig->influence = influence; }
    ControlOffsetsIdle(const ControlOffsetsIdle&) = delete;
    ControlOffsetsIdle& operator=(const ControlOffsetsIdle&) = delete;
private:
    std::vector<std::pair<Engine::Components::ControlRig*, float>> m_rigs;
};
}
