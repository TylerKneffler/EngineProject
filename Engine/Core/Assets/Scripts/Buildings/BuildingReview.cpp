#include "Scripts/Buildings/BuildingReview.h"
#include "Core/Components/Buildings/BuildingFarMeshes.h"
#include "Core/Components/Buildings/BuildingStandIn.h"
#include "Core/Input/NativeInputSnapshot.h"
#include "Core/Scene/Scene.h"
#include "Core/Serialization/SceneSerializer.h"
#include <algorithm>
#include <cstdio>

namespace
{
struct BuildingReviewRegistration
{
    BuildingReviewRegistration() { Engine::Serialization::RegisterComponentType<BuildingReview>("BuildingReview"); }
};
BuildingReviewRegistration g_buildingReviewRegistration;

Engine::Components::BuildingFarMeshes* FarMeshes(Engine::Scene::Scene* scene)
{
    if (!scene) return nullptr;
    for (auto* component : scene->GetComponents<Engine::Components::BuildingFarMeshes>())
        if (component) return component;
    return nullptr;
}
}

BuildingReview::BuildingReview()
{
    SetTypeName(COMPONENT_TYPE_NAME(BuildingReview));
    RegisterField("toggleMode", toggleMode);
    RegisterFieldTooltip("toggleMode", "The stand-in T switches to from parts: 1-3 far level 0-2, 4 the facade shell (when baked).");
}

void BuildingReview::Start()
{
    auto* farMeshes = FarMeshes(Owner ? Owner->GetScene() : nullptr);
    m_authored = farMeshes ? farMeshes->standInMode : -1;
    m_started = true;
    std::printf("[BuildingReview] keys: 0 auto, 1 parts, 2-4 far level 0-2, 5 facade shell, T parts <-> mode %d\n",
        std::clamp(toggleMode, 1, 4) + 1);
    std::fflush(stdout);
}

void BuildingReview::Apply(int mode)
{
    auto* farMeshes = FarMeshes(Owner ? Owner->GetScene() : nullptr);
    if (!farMeshes || farMeshes->standInMode == mode) return;
    farMeshes->standInMode = mode;
    const int label = std::clamp(mode, int(Engine::Components::StandInAuto), int(Engine::Components::StandInShell)) + 1;
    std::printf("[BuildingReview] every building: %s\n", Engine::Components::BuildingStandInModeLabels()[label]);
    std::fflush(stdout);
}

void BuildingReview::Update()
{
    const auto pressed = [&](int index, int key) {
        const bool down = (Engine::Core::ReadNativeKeyState(key) & 0x8000) != 0;
        const bool edge = down && !m_keys[index];
        m_keys[index] = down;
        return edge;
    };
    // 0: Auto (-1), 1: parts (0), 2-4: far level 0-2 (1-3), 5: facade shell (4).
    for (int digit = 0; digit <= 5; ++digit)
        if (pressed(digit, '0' + digit)) Apply(digit - 1);
    if (pressed(6, 'T'))
    {
        auto* farMeshes = FarMeshes(Owner ? Owner->GetScene() : nullptr);
        const int toggle = std::clamp(toggleMode, 1, 4);
        Apply(farMeshes && farMeshes->standInMode == Engine::Components::StandInParts ? toggle
            : int(Engine::Components::StandInParts));
    }
}

void BuildingReview::Disabled()
{
    if (!m_started) return;
    if (auto* farMeshes = FarMeshes(Owner ? Owner->GetScene() : nullptr)) farMeshes->standInMode = m_authored;
    m_started = false;
}
