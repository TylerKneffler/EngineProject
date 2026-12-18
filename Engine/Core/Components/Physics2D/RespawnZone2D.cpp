#include "Core/Components/Physics2D/RespawnZone2D.h"
#include "Core/Components/Camera/Camera.h"
#include "Core/Components/Camera/CameraFollow2D.h"
#include "Core/Components/Physics2D/Collider2D.h"
#include "Core/Components/Physics2D/RigidBody2D.h"
#include "Core/Components/Transform.h"
#include "Core/Diagnostics/EngineLog.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Physics2D/Contact2D.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <cstdio>

namespace Engine::Components
{
RespawnZone2D::RespawnZone2D()
{
    SetTypeName(COMPONENT_TYPE_NAME(RespawnZone2D));
    RegisterField("spawnPoint", spawnPoint);
    RegisterFieldTooltip("spawnPoint", "An object marking where bodies come back (an Empty at the level's start). Empty: Respawn At.");
    RegisterField("respawnAt", respawnAt);
    RegisterFieldTooltip("respawnAt", "Where bodies come back when no Spawn Point is set (x,y, world).");
    RegisterField("snapCamera", snapCamera);
    RegisterFieldTooltip("snapCamera", "The game camera's CameraFollow2D jumps to the body instead of sweeping across the level.");
}

void RespawnZone2D::Start()
{
    respawns = 0;
    last.clear();
    bool trigger = false;
    if (Owner)
        for (const auto* component : Owner->Components)
            if (const auto* collider = dynamic_cast<const Collider2D*>(component); collider && collider->isTrigger) trigger = true;
    if (Owner && !trigger)
        Engine::Core::EngineLogOnce(Engine::Core::EngineLogLevel::Warning, "respawn-zone:" + Owner->name,
            "[Physics2D] " + Owner->name + ": RespawnZone2D needs a Collider2D with Is Trigger on its object.");
}

void RespawnZone2D::OnTriggerEnter2D(const Engine::Physics2D::Contact2D& contact)
{
    RigidBody2D* body = contact.otherBody;
    if (!body || !body->Owner || body->GetType() != RigidBody2D::Type::Dynamic) return;
    glm::vec2 at(respawnAt);
    if (spawnPoint.IsAssigned())
        if (auto* point = Engine::Core::ResolveComponentReference<Transform>(Owner, spawnPoint); point && point->Owner)
            at = glm::vec2(point->Owner->transform.GetWorldPosition());
    body->Teleport(at, 0.f);
    body->SetVelocity(glm::vec2(0.f));
    body->SetAngularVelocity(0.f);
    ++respawns;
    char text[256];
    std::snprintf(text, sizeof(text), "[Physics2D] %s fell into %s: back at %.2f,%.2f (%d so far)", body->Owner->name.c_str(),
        Owner ? Owner->name.c_str() : "?", at.x, at.y, respawns);
    last = text;
    Engine::Core::EngineLog(Engine::Core::EngineLogLevel::Info, text);
    if (snapCamera && Owner && Owner->GetScene())
        if (Camera* camera = Owner->GetScene()->FindGameCamera(); camera && camera->Owner)
            if (auto* follow = camera->Owner->GetComponent<CameraFollow2D>()) follow->SnapToTarget();
}

bool RespawnZone2D::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    bool changed = DrawReferenceProperty(ui, "spawnPoint", "Spawn Point", spawnPoint);
    float at[3] = { respawnAt.x, respawnAt.y, 0.f };
    if (ui.DragFloat3("Respawn At", at, 0.05f)) { respawnAt = { at[0], at[1], 0.f }; changed = true; }
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("respawnAt"));
    changed = ui.Checkbox("Snap Camera", &snapCamera) || changed;
    if (ui.IsItemHovered()) ui.Tooltip(FindEditorFieldTooltip("snapCamera"));
    const std::string count = std::to_string(respawns) + (last.empty() ? "" : ": " + last);
    ui.ValueLabel("Respawns", count.c_str());
    return changed;
}
}
