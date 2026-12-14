#pragma once
#include "Core/Components/Script.h"

// ---------------------------------------------------------------------------
// BuildingReview: keys for the building stand-in review scene
// (.md/building_impostor_plan.md, Scenes/Buildings/building_impostor_review.scene).
// While the scene plays it sets the scene's BuildingFarMeshes::standInMode:
//
//   0  Auto: by distance (each row keeps its own BuildingStandIn)
//   1  every building draws its parts ("none")
//   2  every building draws far level 0
//   3  every building draws far level 1
//   4  every building draws far level 2
//   T  toggles between parts and the last stand-in chosen (A/B)
//
// Stopping Play restores the authored mode.
// ---------------------------------------------------------------------------
class BuildingReview : public Engine::Core::Script
{
public:
    BuildingReview();

    // The mode T switches to from parts (1-3: far level 0-2).
    int toggleMode = 3;

    void Start() override;
    void Update() override;
    void Disabled() override;

private:
    void Apply(int mode);
    int m_authored = -1;
    bool m_started = false;
    bool m_keys[7]{};
};
