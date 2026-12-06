#include "Core/Components/Buildings/Door.h"

#include "Core/Components/Buildings/BuildingAssembly.h"
#include "Core/Inspection/IInspectorUi.h"
#include "Core/Scene/Object.h"

#include <algorithm>

namespace Engine::Components
{
Door::Door()
{
    SetTypeName(COMPONENT_TYPE_NAME(Door));
    singlecomponent = true;
    RegisterField("open", open, "Door");
    RegisterFieldTooltip("open", "How far it stands open: 0 closed, 1 fully open. A building's door saves it "
        "with the building (its door states).");
    RegisterField("swing", swing, "Door");
    RegisterFieldTooltip("swing", "Degrees it turns about its hinge (the object's pivot) at open = 1; the sign "
        "is the way it opens.");
    RegisterField("lift", lift, "Door");
    RegisterFieldTooltip("lift", "A roll gate: how far it rolls up at open = 1 (m). 0: a hinged leaf.");
}

void Door::SetClosedPose(const glm::vec3& position, const glm::vec3& rotation, const glm::vec3& scale)
{
    m_position = position;
    m_rotation = rotation;
    m_scale = scale;
    m_hasPose = true;
}

void Door::SetOpen(float amount)
{
    open = std::clamp(amount, 0.f, 1.f);
    Apply();
    // A building's door: the building keeps its state and, running, draws its leaf.
    if (!key.empty() && Owner)
        if (auto* building = Owner->GetComponentInParent<BuildingAssembly>(false))
            building->SetDoorState(key, open);
}

void Door::Apply()
{
    if (!Owner) return;
    if (!m_hasPose)
        SetClosedPose(glm::vec3(Owner->transform.position), Owner->transform.rotation, Owner->transform.scale);
    const float amount = std::clamp(open, 0.f, 1.f);
    glm::vec3 position = m_position, rotation = m_rotation, scale = m_scale;
    if (lift > 0.f)
    {
        // Rolled up into its head: raised and shortened toward its top (a sliver stays showing).
        const float rolled = amount * .95f;
        position.y += lift * rolled * m_scale.y;
        scale.y = m_scale.y * (1.f - rolled);
    }
    else
        rotation.y += glm::radians(swing * amount);
    Owner->transform.position = glm::dvec3(position);
    Owner->transform.rotation = rotation;
    Owner->transform.scale = scale;
    Owner->transform.MarkDirty();
}

void Door::Start()
{
    Apply();
}

bool Door::DrawProperties(Engine::Core::IInspectorUi& ui)
{
    const bool changed = Component::DrawProperties(ui);
    if (!changed) return false;
    // A door placed by hand keeps its saved (closed) pose in the editor and opens when the scene
    // runs; a spawned one (its closed pose given) shows the change at once.
    if (m_hasPose) Apply();
    // A building's door: its state belongs to the building (saved with it).
    if (!key.empty() && Owner)
        if (auto* building = Owner->GetComponentInParent<BuildingAssembly>(false))
            building->SetDoorState(key, open);
    return true;
}
}
