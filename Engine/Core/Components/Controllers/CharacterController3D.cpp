#include "Core/Components/Controllers/CharacterController3D.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <algorithm>
#include <cmath>

namespace Engine::Components
{
namespace
{
constexpr glm::vec3 kUp{0.f, 1.f, 0.f};

glm::vec3 Horizontal(const glm::vec3& value) { return {value.x, 0.f, value.z}; }

glm::vec3 NormalizedOr(const glm::vec3& value, const glm::vec3& fallback)
{
    const float length = glm::length(value);
    return length > 1e-5f ? value / length : fallback;
}

glm::vec3 Approach(const glm::vec3& from, const glm::vec3& to, float step)
{
    const glm::vec3 difference = to - from;
    const float length = glm::length(difference);
    return length <= step || length < 1e-6f ? to : from + difference * (step / length);
}

float Approach(float from, float to, float step)
{
    return from < to ? std::min(from + step, to) : std::max(from - step, to);
}
}

CharacterController3D::CharacterController3D()
{
    SetTypeName(COMPONENT_TYPE_NAME(CharacterController3D));
    singlecomponent = true;
    RegisterField("radius", radius, "Shape");
    RegisterField("standingHeight", standingHeight, "Shape");
    RegisterField("crouchingHeight", crouchingHeight, "Shape");
    RegisterField("proneHeight", proneHeight, "Shape");
    RegisterField("skinWidth", skinWidth, "Shape");
    RegisterField("crouchSeconds", crouchSeconds, "Stance");
    RegisterField("proneSeconds", proneSeconds, "Stance");
    RegisterField("groundAcceleration", groundAcceleration, "Movement");
    RegisterField("groundDeceleration", groundDeceleration, "Movement");
    RegisterField("airAcceleration", airAcceleration, "Movement");
    RegisterField("gravity", gravity, "Movement");
    RegisterField("maximumFallSpeed", maximumFallSpeed, "Movement");
    RegisterField("jumpSpeed", jumpSpeed, "Movement");
    RegisterField("stepHeight", stepHeight, "Ground");
    RegisterField("slopeLimit", slopeLimit, "Ground");
    RegisterField("snapDistance", snapDistance, "Ground");
    RegisterField("rideMovingBodies", rideMovingBodies, "Ground");
    RegisterField("leanDistance", leanDistance, "Lean");
    RegisterField("leanSeconds", leanSeconds, "Lean");
    RegisterField("vaultEnabled", vaultEnabled, "Vault");
    RegisterField("vaultReach", vaultReach, "Vault");
    RegisterField("vaultMaximumHeight", vaultMaximumHeight, "Vault");
    RegisterField("vaultSecondsPerMetre", vaultSecondsPerMetre, "Vault");
    RegisterField("pushStrength", pushStrength, "Interaction");
    RegisterField("collisionMask", collisionMask, "Interaction");
    RegisterFieldTooltip("skinWidth", "Gap kept between the capsule and surfaces (m).");
    RegisterFieldTooltip("jumpSpeed", "Upward speed of a jump (m/s): 3.1 rises about 0.5 m.");
    RegisterFieldTooltip("stepHeight", "Highest step walked up without jumping (m).");
    RegisterFieldTooltip("slopeLimit", "Steepest ground that can be stood on (degrees).");
    RegisterFieldTooltip("snapDistance", "Stays on the ground over drops up to this (m), as when walking down stairs.");
    RegisterFieldTooltip("leanDistance", "How far the head moves sideways at full lean (m); walls shorten it.");
    RegisterFieldTooltip("vaultMaximumHeight", "Highest edge that can be climbed (m above the feet).");
    RegisterFieldTooltip("pushStrength", "How hard dynamic bodies are pushed when walked into; 0: not at all.");
    RegisterFieldTooltip("collisionMask", "Collision layers the character is stopped by (-1: all).");
}

void CharacterController3D::Start()
{
    m_velocity = m_wanted = glm::vec3(0.f);
    m_stance = Stance::Standing;
    m_stanceAmount = 0.f;
    m_height = StanceHeight(0.f);
    m_lean = m_leanWanted = m_landing = m_stepOffset = 0.f;
    m_grounded = m_jumped = m_vaulting = m_headroomBlocked = false;
    m_groundObject = nullptr;
    m_groundId = 0;
}

void CharacterController3D::Update()
{
    if (Owner && Owner->GetScene()) Simulate(Owner->GetScene()->GetDeltaTime());
}

float CharacterController3D::StanceHeight(float amount) const
{
    const float low = 2.f * radius;
    const float standing = std::max(standingHeight, low), crouching = std::max(crouchingHeight, low),
        prone = std::max(proneHeight, low);
    return amount <= 1.f ? glm::mix(standing, crouching, amount) : glm::mix(crouching, prone, amount - 1.f);
}

void CharacterController3D::SetLean(float amount, const glm::vec3& worldRight)
{
    m_leanWanted = std::clamp(amount, -1.f, 1.f);
    m_leanRight = NormalizedOr(Horizontal(worldRight), m_leanRight);
}

bool CharacterController3D::Jump()
{
    if (!m_grounded || m_vaulting || m_stanceAmount > 1.05f || jumpSpeed <= 0.f) return false;
    m_velocity.y = jumpSpeed;
    m_grounded = false;
    m_jumped = true;
    return true;
}

void CharacterController3D::Teleport(const glm::dvec3& feet)
{
    if (!Owner) return;
    Owner->transform.position = Owner->Parent
        ? glm::dvec3(glm::inverse(Owner->Parent->transform.GetWorldMatrixD()) * glm::dvec4(feet, 1.0)) : feet;
    m_velocity = glm::vec3(0.f);
    m_grounded = m_vaulting = false;
    m_groundObject = nullptr;
    m_groundId = 0;
    m_stepOffset = 0.f;
}

float CharacterController3D::ConsumeLanding()
{
    const float landing = m_landing;
    m_landing = 0.f;
    return landing;
}

bool CharacterController3D::Ignores(const Engine::Physics::Physics::RaycastHit& hit) const
{
    if (hit.rigidBody && hit.rigidBody->isTrigger) return true;
    for (const Engine::Core::Object* object = hit.object; object; object = object->Parent)
        if (object == Owner) return true;
    return false;
}

std::optional<CharacterController3D::Hit> CharacterController3D::SweepSphere(const glm::vec3& center,
    const glm::vec3& direction, float distance) const
{
    // Swept with a core smaller by the skin, so that a capsule resting against a surface does not start inside it
    // (a sweep that starts overlapping has no usable normal).
    const float skin = std::min(skinWidth, radius * .5f);
    const float reach = distance + 2.f * skin;
    std::optional<Hit> nearest;
    for (const auto& hit : Owner->GetScene()->GetPhysics().SweepSphereAll(center, direction, reach, radius - skin,
             static_cast<uint32_t>(collisionMask)))
    {
        const float facing = -glm::dot(hit.normal, direction);
        if (!(facing > 1e-3f) || Ignores(hit)) continue;
        // The core stops where the full sphere touches: the skin, measured along the sweep.
        const float free = hit.distance - skin / std::max(facing, .2f);
        if (free > distance || (nearest && free >= nearest->distance)) continue;
        nearest = Hit{free, hit.normal, hit.point, hit.object, hit.rigidBody};
    }
    return nearest;
}

std::optional<CharacterController3D::Hit> CharacterController3D::SweepCapsule(const glm::vec3& feet, float height,
    const glm::vec3& direction, float distance) const
{
    const float span = std::max(height - 2.f * radius, 0.f);
    const int gaps = span > 1e-3f ? static_cast<int>(std::ceil(span / std::max(radius, .05f))) : 0;
    std::optional<Hit> nearest;
    for (int index = 0; index <= gaps; ++index)
    {
        const float up = radius + (gaps ? span * static_cast<float>(index) / static_cast<float>(gaps) : 0.f);
        const auto hit = SweepSphere(feet + kUp * up, direction, distance);
        if (hit && (!nearest || hit->distance < nearest->distance)) nearest = hit;
    }
    return nearest;
}

std::optional<Engine::Physics::Physics::RaycastHit> CharacterController3D::Ray(const glm::vec3& origin,
    const glm::vec3& direction, float distance) const
{
    for (const auto& hit : Owner->GetScene()->GetPhysics().RaycastAll(origin, direction, distance,
             static_cast<uint32_t>(collisionMask)))
        if (!Ignores(hit)) return hit;
    return std::nullopt;
}

bool CharacterController3D::IsWalkable(const glm::vec3& normal) const
{
    return normal.y >= std::cos(glm::radians(std::clamp(slopeLimit, 0.f, 89.f))) - 1e-4f;
}

bool CharacterController3D::StandsOn(const Hit& hit, const glm::vec3& forward) const
{
    if (IsWalkable(hit.normal)) return true;
    // A sphere on a step's edge gets a slanted normal; the face beyond the edge says what is stood on.
    const glm::vec3 inward = NormalizedOr(-Horizontal(hit.normal), NormalizedOr(Horizontal(forward), glm::vec3(0.f)));
    const auto face = Ray(hit.point + inward * .02f + kUp * .1f, -kUp, .2f);
    return face && IsWalkable(face->normal);
}

void CharacterController3D::Push(const Hit& hit, const glm::vec3& direction)
{
    if (!hit.body || hit.body->bodyType != "Dynamic" || pushStrength <= 0.f) return;
    const float speed = glm::length(Horizontal(m_velocity));
    hit.body->AddImpulse(NormalizedOr(Horizontal(direction), glm::vec3(0.f)) * (pushStrength * speed * m_seconds));
}

bool CharacterController3D::TryStep(glm::vec3& feet, const glm::vec3& motion)
{
    const glm::vec3 level = Horizontal(motion);
    const float length = glm::length(level);
    if (stepHeight <= 0.f || length < 1e-5f) return false;
    const glm::vec3 forward = level / length;

    float rise = stepHeight;
    if (const auto ceiling = SweepCapsule(feet, m_height, kUp, rise)) rise = std::max(ceiling->distance, 0.f);
    if (rise < .02f) return false;
    const glm::vec3 raised = feet + kUp * rise;
    // At least far enough for the lower sphere to rest on the edge; a frame's motion alone can be millimetres.
    float advance = std::max(length, .03f);
    if (const auto wall = SweepCapsule(raised, m_height, forward, advance)) advance = wall->distance;
    if (advance < std::min(length, .03f) * .5f) return false;
    const glm::vec3 over = raised + forward * advance;
    const auto ground = SweepCapsule(over, m_height, -kUp, rise + skinWidth);
    if (!ground || !StandsOn(*ground, forward)) return false;
    const glm::vec3 landed = over - kUp * std::max(ground->distance, 0.f);
    if (landed.y < feet.y + 1e-3f) return false;
    m_stepOffset += landed.y - feet.y;
    feet = landed;
    return true;
}

glm::vec3 CharacterController3D::Slide(glm::vec3 feet, glm::vec3 motion, bool allowStep)
{
    const glm::vec3 wanted = motion;
    std::optional<glm::vec3> firstWall;
    for (int iteration = 0; iteration < 5; ++iteration)
    {
        const float length = glm::length(motion);
        if (length < 1e-6f) break;
        const glm::vec3 direction = motion / length;
        const auto hit = SweepCapsule(feet, m_height, direction, length);
        if (!hit) { feet += motion; break; }

        // Negative: nearer than the skin. Then it is moved out along the normal instead.
        if (hit->distance > 0.f) feet += direction * hit->distance;
        else feet += hit->normal * std::min(-hit->distance * -glm::dot(hit->normal, direction), skinWidth * .5f);
        glm::vec3 rest = motion - direction * std::max(hit->distance, 0.f);
        Push(*hit, direction);

        // The edge of a step gives a slanted normal even once the sphere rests on it, so steps are tried first.
        const bool slope = IsWalkable(hit->normal);
        if (!slope && allowStep && m_grounded && TryStep(feet, rest)) break;

        glm::vec3 normal = hit->normal;
        const bool edge = !slope && StandsOn(*hit, direction);
        if (m_grounded && !slope && !edge && normal.y > 0.f)
            normal = NormalizedOr(Horizontal(normal), normal);   // a steep face is a wall, not a ramp
        rest -= normal * glm::dot(rest, normal);
        if (firstWall && glm::dot(rest, *firstWall) < 0.f)
        {
            // Between two walls: only along the line where they meet.
            const glm::vec3 crease = glm::cross(*firstWall, normal);
            const float creaseLength = glm::length(crease);
            if (creaseLength < 1e-3f) break;
            rest = crease / creaseLength * glm::dot(rest, crease / creaseLength);
        }
        if (!firstWall) firstWall = normal;
        if (glm::dot(rest, wanted) <= 0.f) break;                // never back against the wanted way
        motion = rest;
        const float into = glm::dot(m_velocity, normal);
        if (into < 0.f && !slope && !edge) m_velocity -= normal * into;
    }
    return feet;
}

void CharacterController3D::UpdateStance(glm::vec3& feet, float seconds)
{
    const float wanted = static_cast<float>(static_cast<int>(m_stance));
    const bool low = m_stanceAmount > 1.f || (m_stanceAmount == 1.f && wanted > 1.f);
    float amount = Approach(m_stanceAmount, wanted, seconds / std::max(low ? proneSeconds : crouchSeconds, .01f));
    const float height = StanceHeight(amount);
    m_headroomBlocked = false;
    if (height > m_height)
        if (const auto ceiling = SweepSphere(feet + kUp * (m_height - radius), kUp, height - m_height))
            if (ceiling->distance < height - m_height - 1e-4f) { m_headroomBlocked = true; return; }
    m_stanceAmount = amount;
    m_height = height;
}

void CharacterController3D::UpdateLean(const glm::vec3& feet, float seconds)
{
    float wanted = m_vaulting || m_stanceAmount > 1.5f ? 0.f : m_leanWanted;
    if (std::abs(wanted) > 1e-3f && leanDistance > 0.f)
    {
        const float side = wanted < 0.f ? -1.f : 1.f;
        const auto wall = SweepSphere(feet + kUp * (m_height - radius), m_leanRight * side, leanDistance * std::abs(wanted));
        if (wall) wanted = side * std::max(wall->distance, 0.f) / leanDistance;
    }
    m_lean = Approach(m_lean, wanted, seconds / std::max(leanSeconds, .01f));
}

void CharacterController3D::RideGround(glm::vec3& feet)
{
    if (!m_grounded || !m_groundId || !rideMovingBodies) return;
    Engine::Core::Object* ground = Owner->GetScene()->FindObjectById(m_groundId);
    if (!ground) { m_groundObject = nullptr; m_groundId = 0; return; }
    const glm::dmat4 world = ground->transform.GetWorldMatrixD();
    if (world == m_groundWorld) return;
    const glm::dvec3 local = glm::dvec3(glm::inverse(m_groundWorld) * glm::dvec4(glm::dvec3(feet), 1.0));
    const glm::vec3 moved = glm::vec3(glm::dvec3(world * glm::dvec4(local, 1.0)) - glm::dvec3(feet));
    m_groundWorld = world;
    // A jump this long is the object being placed elsewhere, not a ride.
    if (glm::length(moved) > 2.f) return;
    feet.y += moved.y;
    const bool grounded = m_grounded;
    feet = Slide(feet, Horizontal(moved), false);
    m_grounded = grounded;
}

void CharacterController3D::FindGround(glm::vec3& feet, float seconds)
{
    const bool wasGrounded = m_grounded;
    const float falling = -m_velocity.y;
    m_grounded = false;
    m_groundObject = nullptr;
    m_groundId = 0;
    if (m_velocity.y > .01f && (m_jumped || !wasGrounded)) return;   // rising

    const float reach = wasGrounded ? std::max(snapDistance, skinWidth) : skinWidth;
    const auto hit = SweepSphere(feet + kUp * radius, -kUp, reach);
    if (!hit) return;
    if (!StandsOn(*hit, m_velocity))
    {
        // Too steep: slides down it.
        const glm::vec3 down = NormalizedOr(-kUp + hit->normal * hit->normal.y, -kUp);
        m_velocity += down * (gravity * hit->normal.y * seconds);
        return;
    }
    const float drop = hit->distance;
    feet.y -= drop;
    if (wasGrounded && drop > .02f) m_stepOffset -= drop;
    m_grounded = true;
    m_jumped = false;
    m_groundNormal = IsWalkable(hit->normal) ? hit->normal : kUp;
    m_groundObject = hit->object;
    if (hit->object)
    {
        m_groundId = Owner->GetScene()->GetObjectId(hit->object);
        m_groundWorld = hit->object->transform.GetWorldMatrixD();
    }
    if (!wasGrounded) m_landing = std::max(m_landing, falling);
    m_velocity.y = 0.f;
}

bool CharacterController3D::TryVault(const glm::vec3& worldDirection)
{
    if (!Owner || !Owner->GetScene() || !vaultEnabled || m_vaulting || m_stanceAmount > 1.05f) return false;
    const glm::vec3 forward = NormalizedOr(Horizontal(worldDirection), glm::vec3(0.f));
    if (glm::dot(forward, forward) < .5f) return false;
    const glm::vec3 feet = glm::vec3(Owner->transform.GetWorldPositionD());

    // The nearest face in front, at any height an edge could be below.
    std::optional<Engine::Physics::Physics::RaycastHit> face;
    for (float up = stepHeight + .05f; up < vaultMaximumHeight; up += .2f)
        if (const auto hit = Ray(feet + kUp * up, forward, radius + vaultReach))
            if (hit->normal.y < .5f && (!face || hit->distance < face->distance)) face = hit;
    if (!face || glm::dot(Horizontal(face->normal), forward) > -.4f) return false;

    // Its top edge, seen from above and a little inside it.
    const float above = vaultMaximumHeight + .1f;
    const glm::vec3 inside = feet + forward * (face->distance + .08f);
    const auto top = Ray(inside + kUp * above, -kUp, above - stepHeight);
    if (!top || !IsWalkable(top->normal)) return false;
    const float edge = top->point.y - feet.y;
    if (edge <= stepHeight || edge > vaultMaximumHeight) return false;

    // Room to rise here and to crouch on top.
    const float low = StanceHeight(1.f);
    const glm::vec3 raised = feet + kUp * (edge + 2.f * skinWidth);
    if (const auto ceiling = SweepCapsule(feet, std::min(m_height, low), kUp, raised.y - feet.y))
        if (ceiling->distance < raised.y - feet.y - skinWidth) return false;
    const float across = face->distance + radius + .1f;
    if (SweepCapsule(raised, low, forward, across)) return false;

    m_vaulting = true;
    m_vaultTime = 0.f;
    m_vaultSeconds = std::max(.25f, vaultSecondsPerMetre * (edge + across * .5f));
    m_vaultFrom = feet;
    m_vaultTo = raised + forward * across;
    m_vaultExit = forward * std::min(glm::length(Horizontal(m_velocity)), 2.5f);
    m_stanceAmount = std::max(m_stanceAmount, 1.f);
    m_height = StanceHeight(m_stanceAmount);
    m_grounded = false;
    m_groundObject = nullptr;
    m_groundId = 0;
    return true;
}

void CharacterController3D::UpdateVault(glm::vec3& feet, float seconds)
{
    m_vaultTime = std::min(1.f, m_vaultTime + seconds / m_vaultSeconds);
    // Up first, then across.
    const float up = glm::smoothstep(0.f, .65f, m_vaultTime), across = glm::smoothstep(.4f, 1.f, m_vaultTime);
    const glm::vec3 before = feet;
    feet = glm::vec3(glm::mix(m_vaultFrom.x, m_vaultTo.x, across), glm::mix(m_vaultFrom.y, m_vaultTo.y, up),
        glm::mix(m_vaultFrom.z, m_vaultTo.z, across));
    m_velocity = seconds > 1e-5f ? (feet - before) / seconds : glm::vec3(0.f);
    if (m_vaultTime < 1.f) return;
    m_vaulting = false;
    m_velocity = m_vaultExit;
}

void CharacterController3D::Simulate(float seconds)
{
    if (!Owner || !Owner->GetScene() || seconds <= 0.f) return;
    m_seconds = std::min(seconds, .1f);
    const glm::vec3 start = glm::vec3(Owner->transform.GetWorldPositionD());
    glm::vec3 feet = start;
    m_stepOffset *= std::exp(-12.f * m_seconds);

    if (m_vaulting) UpdateVault(feet, m_seconds);
    else
    {
        // Long frames in parts, so that a fall or a sprint is not one long sweep round corners.
        const int parts = std::clamp(static_cast<int>(std::ceil(m_seconds / .02f)), 1, 5);
        const float part = m_seconds / static_cast<float>(parts);
        RideGround(feet);
        for (int index = 0; index < parts; ++index)
        {
            UpdateStance(feet, part);
            const glm::vec3 level = Horizontal(m_velocity);
            const bool slowing = glm::dot(m_wanted, m_wanted) < glm::dot(level, level);
            const glm::vec3 next = Approach(level, m_wanted,
                part * (m_grounded ? slowing ? groundDeceleration : groundAcceleration : airAcceleration));
            m_velocity.x = next.x;
            m_velocity.z = next.z;
            if (!m_grounded) m_velocity.y = std::max(m_velocity.y - gravity * part, -maximumFallSpeed);

            glm::vec3 motion = m_velocity * part;
            if (m_grounded)
            {
                // Along the slope at the same level speed.
                const glm::vec3 levelMotion = Horizontal(motion);
                motion = levelMotion;
                motion.y = -glm::dot(levelMotion, m_groundNormal) / std::max(m_groundNormal.y, .2f);
            }
            const float height = feet.y;
            feet = Slide(feet, motion, true);
            if (!m_grounded && m_velocity.y > 0.f && feet.y - height < motion.y * .5f) m_velocity.y = 0.f;   // ceiling
            FindGround(feet, part);
        }
    }
    UpdateLean(feet, m_seconds);
    m_stepOffset = std::clamp(m_stepOffset, -stepHeight * 1.5f, stepHeight * 1.5f);

    const glm::dvec3 moved = Owner->transform.GetWorldPositionD() + glm::dvec3(feet - start);
    Owner->transform.position = Owner->Parent
        ? glm::dvec3(glm::inverse(Owner->Parent->transform.GetWorldMatrixD()) * glm::dvec4(moved, 1.0)) : moved;
}
}
