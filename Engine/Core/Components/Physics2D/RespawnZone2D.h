#pragma once

#include "Core/Components/ComponentReference.h"
#include "Core/Components/Script.h"
#include <glm/glm.hpp>
#include <string>

namespace Engine::Components
{
// On an object with a trigger Collider2D (a pit, water, the level's lower edge): a dynamic RigidBody2D that enters
// it is put back at the spawn point (Spawn Point's object, else Respawn At) and stopped. With Snap Camera the game
// camera's CameraFollow2D jumps there instead of sweeping across the level. Each respawn is logged as [Physics2D].
class RespawnZone2D final : public Engine::Core::Script
{
public:
    RespawnZone2D();

    PROPERTY(Inspector, EditAnywhere, Category = "Respawn Zone 2D")
    Engine::Core::ComponentReference spawnPoint { "Transform" };
    PROPERTY(Inspector, EditAnywhere, Category = "Respawn Zone 2D")
    glm::vec3 respawnAt { 0.f, 0.f, 0.f };
    PROPERTY(Inspector, EditAnywhere, Category = "Respawn Zone 2D")
    bool snapCamera = true;

    void Start() override;
    void OnTriggerEnter2D(const Engine::Physics2D::Contact2D& contact) override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    int respawns = 0;
    std::string last;
};
}
