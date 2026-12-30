#include "Core/Physics/Physics.h"
#include "Core/Physics/IPhysicsAdapter.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Components/Animation/SkinnedMesh.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include "Core/Physics/Internal/PhysicsInternal.h"
#include "Core/Inspection/IInspectorUi.h"
#include <glm/gtc/quaternion.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace Engine::Components
{
struct Engine::Components::RigidBody::Impl final : Engine::Physics::PhysicsComponentState
{
    Engine::Scene::Scene* scene = nullptr;
    uint64_t configurationRevision = 0;
    uint64_t bodyGeneration = 0;
    glm::vec3 worldScale{};
    std::vector<std::pair<const Engine::Components::Collider*, uint64_t>> colliders;
    const Engine::Components::Mesh* ownerMesh = nullptr;
    uint64_t ownerMeshRevision = 0;
    const Engine::Components::Mesh* animatedMesh = nullptr;
    uint64_t animatedMeshRevision = 0;
    std::vector<glm::vec3> animatedVertices;
    const Engine::Components::Skeleton* colliderSkeleton = nullptr;
    uint64_t colliderSkeletonRevision = 0;
    uint64_t syncedWorldRevision = 0;
    // EnsureBodyIfChanged: the inputs of the last successful check.
    bool checkedValid = false;
    std::vector<Engine::Core::Component*> checkedComponents;
    // A body whose primitive colliders make no shape (collision off): kept
    // as "no body" while its colliders and own settings stay the same.
    bool checkedEmpty = false;
    uint64_t emptyConfigurationRevision = 0;
    std::vector<std::pair<const Engine::Components::Collider*, uint64_t>> emptyColliders;
    RigidBody::EnsureStamp checkedStep;
    uint64_t checkedWorldRevision = 0;
    const Engine::Core::Object* checkedParent = nullptr;
    std::unique_ptr<Engine::Physics::BackendBody> body;
};

std::unique_ptr<Engine::Physics::PhysicsComponentState>
Engine::Components::RigidBody::MakePhysicsState()
{
    return std::make_unique<Impl>();
}

void Engine::Components::RigidBody::BindPhysicsState(
    Engine::Physics::PhysicsComponentState* state)
{
    m_impl = static_cast<Impl*>(state);
}

Engine::Components::RigidBody::RigidBody()
{
    SetTypeName("RigidBody");
    singlecomponent = true;
    RegisterField("bodyType", bodyType, "Body");
    RegisterField("mass", mass, "Body");
    RegisterField("useGravity", useGravity, "Forces");
    RegisterField("gravityScale", gravityScale, "Forces");
    RegisterField("gravityDirection", gravityDirection, "Forces");
    RegisterField("linearDamping", linearDamping, "Forces");
    RegisterField("angularDamping", angularDamping, "Forces");
    RegisterField("friction", friction, "Material");
    RegisterField("restitution", restitution, "Material");
    RegisterField("isTrigger", isTrigger, "Collision");
    RegisterField("continuousCollision", continuousCollision, "Collision");
    RegisterField("initialLinearVelocity", initialLinearVelocity, "Initial Velocity", false);
    RegisterField("initialAngularVelocity", initialAngularVelocity, "Initial Velocity", false);
    RegisterField("freezePositionX", freezePositionX, "Constraints", false);
    RegisterField("freezePositionY", freezePositionY, "Constraints", false);
    RegisterField("freezePositionZ", freezePositionZ, "Constraints", false);
    RegisterField("freezeRotationX", freezeRotationX, "Constraints", false);
    RegisterField("freezeRotationY", freezeRotationY, "Constraints", false);
    RegisterField("freezeRotationZ", freezeRotationZ, "Constraints", false);
    RegisterField("collisionLayer", collisionLayer, "Filtering", false);
    RegisterField("collisionMask", collisionMask, "Filtering", false);
    RegisterField("collisionIdentifier", collisionIdentifier, "Filtering", false);
}

bool Engine::Components::RigidBody::IsOverlapping(const RigidBody* other) const
{
    if (!other)
        return false;
    return m_currentOverlaps.find(other) != m_currentOverlaps.end();
}

bool Engine::Components::RigidBody::DidBeginOverlap(const RigidBody* other) const
{
    if (!other)
        return false;
    return m_currentOverlaps.find(other) != m_currentOverlaps.end() &&
        m_previousOverlaps.find(other) == m_previousOverlaps.end();
}

bool Engine::Components::RigidBody::DidEndOverlap(const RigidBody* other) const
{
    if (!other)
        return false;
    return m_currentOverlaps.find(other) == m_currentOverlaps.end() &&
        m_previousOverlaps.find(other) != m_previousOverlaps.end();
}

std::vector<Engine::Components::RigidBody*> Engine::Components::RigidBody::GetOverlappingBodies() const
{
    std::vector<Engine::Components::RigidBody*> overlaps;
    overlaps.reserve(m_currentOverlaps.size());
    for (const Engine::Components::RigidBody* body : m_currentOverlaps)
        overlaps.push_back(const_cast<Engine::Components::RigidBody*>(body));
    return overlaps;
}

void Engine::Components::RigidBody::BeginOverlapFrame()
{
    // Swapped, not copied: this runs for every body each physics step.
    std::swap(m_previousOverlaps, m_currentOverlaps);
    m_currentOverlaps.clear();
}

void Engine::Components::RigidBody::RegisterOverlap(const RigidBody* other)
{
    if (!other || other == this)
        return;
    m_currentOverlaps.insert(other);
}

Engine::Components::RigidBody::~RigidBody()
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->GetPhysics().DestroyRigidBody(*this);
    else DestroyBody();
}

void Engine::Components::RigidBody::SetCollisionSuspended(bool suspended)
{
    if (m_collisionSuspended == suspended) return;
    m_collisionSuspended = suspended;
    if(Owner && Owner->GetScene()) Owner->GetScene()->NotifyPhysicsActivityChanged();
    if (suspended && m_impl)
    {
        if (Owner && Owner->GetScene()) Owner->GetScene()->GetPhysics().DestroyRigidBody(*this);
        else DestroyBody();
    }
}

int Engine::Components::RigidBody::CheckBodyUnchanged(const EnsureStamp& step) const
{
    if (!m_impl) return -1;
    const Impl& impl = *m_impl;
    const bool live = !m_collisionSuspended && Owner && Owner->GetScene() && Owner->IsEnabledInHierarchy();
    if (!live && !impl.body) return 0;
    if (!live) return -1;
    const bool sameInputs = step == impl.checkedStep && impl.checkedParent == Owner->Parent &&
        impl.checkedComponents.size() == Owner->Components.size() &&
        std::equal(impl.checkedComponents.begin(), impl.checkedComponents.end(), Owner->Components.begin()) &&
        impl.checkedWorldRevision == Owner->transform.GetWorldRevision();
    if (!sameInputs) return -1;
    const auto sameColliders = [](const std::vector<std::pair<const Collider*, uint64_t>>& colliders)
    {
        for (const auto& [collider, revision] : colliders)
            if (collider->GetConfigurationRevision() != revision) return false;
        return true;
    };
    if (impl.checkedEmpty && !impl.body &&
        impl.emptyConfigurationRevision == GetConfigurationRevision() && sameColliders(impl.emptyColliders))
        return 0;
    if (impl.checkedValid && impl.body &&
        impl.configurationRevision == GetConfigurationRevision() &&
        (!impl.ownerMesh || impl.ownerMeshRevision == impl.ownerMesh->GetConfigurationRevision()) &&
        (!impl.colliderSkeleton ||
            impl.colliderSkeletonRevision == impl.colliderSkeleton->GetConfigurationRevision()) &&
        sameColliders(impl.colliders))
        return 1;
    return -1;
}

bool Engine::Components::RigidBody::NeedsTransformSync() const
{
    return m_impl && m_impl->body && Owner && m_impl->syncedWorldRevision != Owner->transform.GetWorldRevision();
}

bool Engine::Components::RigidBody::EnsureBodyIfChanged(const EnsureStamp& step)
{
    if (!m_impl) return EnsureBody();
    Impl& impl = *m_impl;
    const bool live = !m_collisionSuspended && Owner && Owner->GetScene() && Owner->IsEnabledInHierarchy();
    // Disabled (or suspended) with no body left: nothing to tear down.
    if (!live && !impl.body) return false;
    // The owner's component list first: while it holds the same pointers,
    // the colliders and mesh recorded below are alive and still its own (a
    // replaced component also brings a new, unique configuration revision).
    const auto sameInputs = [&]
    {
        return step == impl.checkedStep && impl.checkedParent == Owner->Parent &&
            impl.checkedComponents.size() == Owner->Components.size() &&
            std::equal(impl.checkedComponents.begin(), impl.checkedComponents.end(), Owner->Components.begin()) &&
            impl.checkedWorldRevision == Owner->transform.GetWorldRevision();
    };
    const auto sameColliders = [](const std::vector<std::pair<const Collider*, uint64_t>>& colliders) -> bool
    {
        for (const auto& [collider, revision] : colliders)
            if (collider->GetConfigurationRevision() != revision) return false;
        return true;
    };
    if (live && impl.checkedEmpty && !impl.body && sameInputs() &&
        impl.emptyConfigurationRevision == GetConfigurationRevision() &&
        sameColliders(impl.emptyColliders))
        return false;
    if (live && impl.checkedValid && impl.body && sameInputs() &&
        impl.configurationRevision == GetConfigurationRevision() &&
        (!impl.ownerMesh || impl.ownerMeshRevision == impl.ownerMesh->GetConfigurationRevision()) &&
        (!impl.colliderSkeleton ||
            impl.colliderSkeletonRevision == impl.colliderSkeleton->GetConfigurationRevision()) &&
        sameColliders(impl.colliders))
        return true;
    const bool ready = EnsureBody();
    // Animated collision geometry changes without any of these inputs.
    impl.checkedValid = ready && impl.body && !impl.animatedMesh;
    impl.checkedEmpty = false;
    if (!ready && live && !impl.body)
    {
        // Only primitive colliders: a mesh collider's mesh can arrive later
        // without any revision changing.
        impl.emptyColliders.clear();
        bool primitiveOnly = true;
        for (Engine::Core::Component* component : Owner->Components)
            if (const auto* collider = dynamic_cast<const Collider*>(component))
            {
                primitiveOnly &= dynamic_cast<const PrimitiveObjectCollider*>(collider) != nullptr;
                impl.emptyColliders.emplace_back(collider, collider->GetConfigurationRevision());
            }
        bool skeleton = false;
        for (Engine::Core::Object* ancestor = Owner; ancestor && !skeleton; ancestor = ancestor->Parent)
            skeleton = ancestor->GetComponent<Skeleton>() != nullptr;
        impl.checkedEmpty = primitiveOnly && !skeleton;
        impl.emptyConfigurationRevision = GetConfigurationRevision();
    }
    if (impl.checkedValid || impl.checkedEmpty)
    {
        impl.checkedStep = step;
        impl.checkedParent = Owner->Parent;
        impl.checkedComponents.assign(Owner->Components.begin(), Owner->Components.end());
        impl.checkedWorldRevision = Owner->transform.GetWorldRevision();
    }
    return ready;
}

std::shared_ptr<void> Engine::Components::RigidBody::PrepareTriangleShape(const std::vector<glm::vec3>& points,
    const std::vector<uint32_t>& indices, const glm::vec3& scale)
{
    return PrepareBoxesAndTriangles({}, points, indices, scale);
}

std::shared_ptr<void> Engine::Components::RigidBody::PrepareBoxesAndTriangles(const std::vector<PreparedBox>& boxes,
    const std::vector<glm::vec3>& points, const std::vector<uint32_t>& indices, const glm::vec3& scale)
{
    using Engine::Physics::ShapePart;
    std::vector<ShapePart> parts;
    parts.reserve(boxes.size() + 1);
    // Uniform by contract (the caller checked): one factor for centres and sizes.
    const float factor = scale.x;
    for (const PreparedBox& box : boxes)
    {
        ShapePart part;
        part.half = glm::max(box.halfExtents * factor, glm::vec3(1e-3f));
        part.margin = std::min({ 0.04f, part.half.x, part.half.y, part.half.z });
        glm::mat3 axes = box.axes;
        if (glm::determinant(axes) < 0.f) axes[0] = -axes[0];   // the same box
        part.pose = { box.center * factor, glm::normalize(glm::quat_cast(axes)) };
        parts.push_back(std::move(part));
    }
    ShapePart mesh;
    mesh.kind = ShapePart::Kind::Triangles;
    mesh.indices.reserve(indices.size());
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
        if (indices[i] < points.size() && indices[i + 1] < points.size() && indices[i + 2] < points.size())
            mesh.indices.insert(mesh.indices.end(), { indices[i], indices[i + 1], indices[i + 2] });
    if (!mesh.indices.empty())
    {
        mesh.points.reserve(points.size());
        for (const glm::vec3& point : points) mesh.points.push_back(point * scale);
        parts.push_back(std::move(mesh));
    }
    if (parts.empty()) return nullptr;
    // For the engine scenes run on; one that runs on the other converts it.
    return std::static_pointer_cast<void>(Engine::Physics::BuildCollisionShape(
        Engine::Physics::DefaultPhysicsEngine(), parts, !boxes.empty()));
}

glm::vec3 Engine::Components::RigidBody::BodyScale(const Engine::Core::Object& object)
{
    return Engine::Physics::WorldScale(object);
}

bool Engine::Components::RigidBody::EnsureBody()
{
    if (m_collisionSuspended) return false;
    if (!Owner || !Owner->GetScene() || !Owner->IsEnabledInHierarchy())
    {
        DestroyBody();
        return false;
    }
    const glm::vec3 scale = Engine::Physics::WorldScale(*Owner);
    // A mesh-collider Skeleton uses the selected MeshObjectCollider as one
    // collision surface. Dynamic bodies use a convex hull of its current pose.
    const MeshObjectCollider* selectedMeshCollider = nullptr;
    const MeshObjectCollider* animatedCollider = nullptr;
    const Skeleton* colliderSkeleton = nullptr;
    const Mesh* animatedMesh = nullptr;
    std::vector<Mesh::Vertex> animatedStream;
    std::vector<glm::vec3> animatedPositions;
    for (Object* ancestor = Owner; ancestor && !colliderSkeleton;
        ancestor = ancestor->Parent)
        if (auto* skeleton = ancestor->GetComponent<Skeleton>())
        {
            auto* selected = skeleton->ResolveMeshCollider();
            if (selected && selected->Owner == Owner)
            {
                colliderSkeleton = skeleton;
                selectedMeshCollider = selected;
                if (skeleton->UsesMeshCollider() &&
                    selected->collisionEnabled)
                    animatedCollider = selected;
            }
        }
    // Component references may point outside the skeleton's object subtree.
    if (!colliderSkeleton && Owner->GetComponent<MeshObjectCollider>())
        for (auto* skeleton : Owner->GetScene()->GetComponents<Skeleton>())
            if (skeleton->meshColliderReference.IsAssigned())
            {
                auto* selected = skeleton->ResolveMeshCollider();
                if (!selected || selected->Owner != Owner) continue;
                colliderSkeleton = skeleton;
                selectedMeshCollider = selected;
                if (skeleton->UsesMeshCollider() &&
                    selected->collisionEnabled)
                    animatedCollider = selected;
                break;
            }
    if (animatedCollider)
    {
        if (animatedCollider->meshReference.IsAssigned())
        {
            animatedMesh = Engine::Core::ResolveComponentReference<Mesh>(
                Owner, animatedCollider->meshReference);
            if (!animatedMesh && animatedCollider->meshPath.empty())
                animatedMesh = Owner->GetComponent<Mesh>();
        }
        else if (animatedCollider->meshPath.empty())
            animatedMesh = Owner->GetComponent<Mesh>();
        if (animatedMesh && animatedMesh->Owner &&
            !animatedMesh->GetVertices().empty())
        {
            const auto* skin = animatedMesh->Owner->GetComponent<SkinnedMesh>();
            const std::vector<glm::mat4>* palette = skin
                ? &skin->BuildPalette() : nullptr;
            animatedStream = animatedMesh->BuildPosedTriangleStream(palette);
            const glm::mat4 meshToBody = glm::inverse(
                Owner->transform.GetWorldMatrix()) *
                animatedMesh->Owner->transform.GetWorldMatrix();
            animatedPositions.reserve(animatedStream.size());
            for (const Mesh::Vertex& vertex : animatedStream)
                animatedPositions.emplace_back(meshToBody * glm::vec4(
                    vertex.pos[0], vertex.pos[1], vertex.pos[2], 1.f));
        }
    }
    bool usesOwnerMeshCollider = false;
    for (Engine::Core::Component* component : Owner->Components)
    {
        const auto* meshCollider = dynamic_cast<
            const Engine::Components::MeshObjectCollider*>(component);
        if (meshCollider && !meshCollider->meshReference.IsAssigned() &&
            meshCollider->meshPath.empty())
        {
            usesOwnerMeshCollider = true;
            break;
        }
    }
    const Engine::Components::Mesh* ownerMesh = usesOwnerMeshCollider
        ? Owner->GetComponent<Engine::Components::Mesh>() : nullptr;
    const bool animatedGeometryMatches =
        m_impl->animatedVertices.size() == animatedPositions.size() &&
        std::equal(m_impl->animatedVertices.begin(),
            m_impl->animatedVertices.end(), animatedPositions.begin(),
            Engine::Physics::SameVector);
    const auto sameScale = [](float first, float second)
    {
        return std::abs(first - second) <= 1e-6f *
            std::max({ 1.f, std::abs(first), std::abs(second) });
    };
    const bool worldScaleMatches = sameScale(m_impl->worldScale.x, scale.x) &&
        sameScale(m_impl->worldScale.y, scale.y) &&
        sameScale(m_impl->worldScale.z, scale.z);
    bool configurationMatches = m_impl->body &&
        m_impl->configurationRevision == GetConfigurationRevision() &&
        worldScaleMatches &&
        m_impl->ownerMesh == ownerMesh &&
        m_impl->ownerMeshRevision ==
            (ownerMesh ? ownerMesh->GetConfigurationRevision() : 0) &&
        m_impl->animatedMesh == animatedMesh &&
        m_impl->animatedMeshRevision == (animatedMesh
            ? animatedMesh->GetConfigurationRevision() : 0) &&
        m_impl->colliderSkeleton == colliderSkeleton &&
        m_impl->colliderSkeletonRevision == (colliderSkeleton
            ? colliderSkeleton->GetConfigurationRevision() : 0);
    size_t colliderIndex = 0;
    for (Engine::Core::Component* component : Owner->Components)
    {
        const auto* collider =
            dynamic_cast<const Engine::Components::Collider*>(component);
        if (!collider)
            continue;
        if (colliderIndex >= m_impl->colliders.size() ||
            m_impl->colliders[colliderIndex].first != collider ||
            m_impl->colliders[colliderIndex].second !=
                collider->GetConfigurationRevision())
        {
            configurationMatches = false;
        }
        ++colliderIndex;
    }
    configurationMatches = configurationMatches &&
        colliderIndex == m_impl->colliders.size();
    if (configurationMatches)
    {
        if (animatedGeometryMatches) return true;
        // An animated mesh or hull changes every fixed step: the body, its
        // speed and its joints stay, the shape follows.
        if (animatedCollider && !animatedPositions.empty() &&
            (Engine::Physics::IsKinematic(*this) || Engine::Physics::IsDynamic(*this)))
        {
            std::vector<glm::vec3> points;
            points.reserve(animatedPositions.size());
            for (const glm::vec3& point : animatedPositions) points.push_back(point * scale);
            if (m_impl->body->Refit(points, std::max(0.001f, mass)))
            {
                m_impl->animatedVertices = std::move(animatedPositions);
                return true;
            }
        }
    }

    // Runtime mesh cuts and collider edits rebuild the body. Preserve
    // its live kinematics rather than restoring authoring-time initial values.
    const bool preserveKinematics = m_impl->body != nullptr;
    const glm::vec3 preservedLinearVelocity = preserveKinematics
        ? m_impl->body->LinearVelocity()
        : glm::vec3(0.f);
    const glm::vec3 preservedAngularVelocity = preserveKinematics
        ? m_impl->body->AngularVelocity()
        : glm::vec3(0.f);
    DestroyBody();

    m_impl->scene = Owner->GetScene();
    auto& backend = Engine::Physics::BackendFor(m_impl->scene);
    using Engine::Physics::ShapePart;
    std::vector<ShapePart> parts;

    for (Engine::Core::Component* component : Owner->Components)
    {
        Engine::Components::Collider* collider = dynamic_cast<Engine::Components::Collider*>(component);
        if (!collider || !collider->collisionEnabled) continue;
        if (colliderSkeleton && colliderSkeleton->UsesMeshCollider() &&
            selectedMeshCollider && collider != selectedMeshCollider) continue;
        if (collider == selectedMeshCollider && colliderSkeleton &&
            !colliderSkeleton->UsesMeshCollider()) continue;
        ShapePart part;
        part.pose.p = collider->center * scale;
        const auto prepared = [&](const MeshObjectCollider& mesh)
        {
            part.kind = ShapePart::Kind::Prepared;
            part.prepared = std::static_pointer_cast<Engine::Physics::CollisionShape>(mesh.m_preparedShape);
            parts.push_back(std::move(part));
        };
        if (auto* primitive = dynamic_cast<PrimitiveObjectCollider*>(collider))
        {
            const std::string kind = Engine::Physics::Lower(primitive->shape);
            const glm::vec3 size = glm::max(glm::abs(primitive->size * scale), glm::vec3(0.001f));
            if (kind == "sphere" || kind == "circle")
            {
                part.kind = ShapePart::Kind::Sphere;
                part.radius = std::max(0.001f, primitive->radius *
                    std::max({ std::abs(scale.x), std::abs(scale.y), std::abs(scale.z) }));
            }
            else if (kind == "capsule")
            {
                part.kind = ShapePart::Kind::Capsule;
                part.radius = std::max(0.001f, primitive->radius *
                    std::max(std::abs(scale.x), std::abs(scale.z)));
                const float totalHeight = std::max(part.radius * 2.f,
                    primitive->height * std::abs(scale.y));
                part.halfHeight = (totalHeight - part.radius * 2.f) * 0.5f;
            }
            else if (kind == "cylinder")
            {
                part.kind = ShapePart::Kind::Cylinder;
                part.radius = std::max(0.001f, primitive->radius *
                    std::max(std::abs(scale.x), std::abs(scale.z)));
                part.halfHeight = std::max(0.001f, primitive->height * std::abs(scale.y) * 0.5f);
            }
            else
                part.half = size * 0.5f;
        }
        else if (auto* meshCollider = dynamic_cast<MeshObjectCollider*>(collider))
        {
            std::unique_ptr<Engine::Components::Mesh> loadedMesh;
            const Engine::Components::Mesh* mesh = nullptr;
            if (meshCollider->meshReference.IsAssigned())
            {
                mesh = Engine::Core::ResolveComponentReference<Engine::Components::Mesh>(Owner, meshCollider->meshReference);
                if (!mesh && meshCollider->meshPath.empty())
                    mesh = Owner->GetComponent<Engine::Components::Mesh>();
            }
            else if (!meshCollider->meshPath.empty())
            {
                loadedMesh = std::make_unique<Engine::Components::Mesh>();
                try { loadedMesh->LoadFromFile(meshCollider->meshPath); }
                catch (...) { loadedMesh.reset(); }
                mesh = loadedMesh.get();
            }
            else
                mesh = Owner->GetComponent<Engine::Components::Mesh>();
            const bool useAnimated = meshCollider == animatedCollider &&
                !animatedPositions.empty();
            const bool indexedTerrain = mesh &&
                mesh->UsesTerrainVertexFormat() &&
                !mesh->GetTerrainVertices().empty() &&
                !mesh->GetIndices().empty();
            // A prepared shape made without a mesh (boxes only, e.g. a terrain layer's
            // compound of placement colliders): taken as it is at the scale it was made for.
            if (!mesh && !useAnimated && meshCollider->m_preparedShape && !meshCollider->m_preparedMesh &&
                meshCollider->m_preparedScale == scale)
            {
                prepared(*meshCollider);
                continue;
            }
            if (!mesh || (mesh->GetVertices().empty() && !indexedTerrain))
                continue;

            const bool convex = (meshCollider->convex && !useAnimated) ||
                Engine::Physics::IsDynamic(*this);
            if (convex)
            {
                part.kind = ShapePart::Kind::Hull;
                if (useAnimated)
                    for (const glm::vec3& vertex : animatedPositions) part.points.push_back(vertex * scale);
                else if (indexedTerrain)
                    for (const Engine::Model::TerrainVertex& vertex : mesh->GetTerrainVertices())
                        part.points.push_back(glm::vec3(vertex.pos[0], vertex.pos[1], vertex.pos[2]) * scale);
                else
                    for (const Engine::Model::AnimationVertex& vertex : mesh->GetVertices())
                        part.points.push_back(glm::vec3(vertex.pos[0], vertex.pos[1], vertex.pos[2]) * scale);
            }
            else if (!useAnimated && meshCollider->m_preparedShape && meshCollider->m_preparedMesh == mesh &&
                meshCollider->m_preparedRevision == mesh->GetAuthoredGeometryRevision() &&
                meshCollider->m_preparedScale == scale)
            {
                // Built off the scene thread from these triangles at this scale.
                prepared(*meshCollider);
                continue;
            }
            else
            {
                part.kind = ShapePart::Kind::Triangles;
                if (useAnimated)
                    for (const glm::vec3& vertex : animatedPositions) part.points.push_back(vertex * scale);
                else
                {
                    const auto points = [&part, &scale](const auto& vertices)
                    {
                        part.points.reserve(vertices.size());
                        for (const auto& vertex : vertices)
                            part.points.push_back(glm::vec3(vertex.pos[0], vertex.pos[1], vertex.pos[2]) * scale);
                    };
                    if (indexedTerrain) points(mesh->GetTerrainVertices());
                    else points(mesh->GetVertices());
                    const auto& indices = mesh->GetIndices();
                    const std::size_t indexEnd = mesh->collisionIndexCount
                        ? std::min(mesh->collisionIndexCount, indices.size()) : indices.size();
                    for (std::size_t i = 0; i + 2 < indexEnd; i += 3)
                        if (indices[i] < part.points.size() && indices[i + 1] < part.points.size() &&
                            indices[i + 2] < part.points.size())
                            part.indices.insert(part.indices.end(), { indices[i], indices[i + 1], indices[i + 2] });
                    // Without indices every three vertices are a triangle.
                    if (indexedTerrain && part.indices.empty()) continue;
                }
            }
        }
        parts.push_back(std::move(part));
    }

    Engine::Physics::BodyDescription description;
    if (!parts.empty())
        description.shape = Engine::Physics::BuildCollisionShape(backend.Kind(), parts);
    if (!description.shape)
    {
        DestroyBody();
        return false;
    }

    description.owner = this;
    description.motion = Engine::Physics::IsDynamic(*this) ? Engine::Physics::Motion::Dynamic
        : Engine::Physics::IsKinematic(*this) ? Engine::Physics::Motion::Kinematic : Engine::Physics::Motion::Static;
    description.mass = std::max(0.001f, mass);
    description.pose = Engine::Physics::ObjectWorldPose(*Owner);
    description.trigger = isTrigger;
    description.layer = static_cast<uint32_t>(collisionLayer);
    description.mask = static_cast<uint32_t>(collisionMask);
    description.linearDamping = std::max(0.f, linearDamping);
    description.angularDamping = std::max(0.f, angularDamping);
    description.friction = std::clamp(friction, 0.f, 1.f);
    description.restitution = std::clamp(restitution, 0.f, 1.f);
    description.gravity = useGravity ? GetGravityDirection() * (9.81f * gravityScale) : glm::vec3(0.f);
    description.linearVelocity = preserveKinematics ? preservedLinearVelocity : initialLinearVelocity;
    description.angularVelocity = preserveKinematics ? preservedAngularVelocity : initialAngularVelocity;
    m_impl->body = backend.CreateBody(description);
    if (!m_impl->body)
    {
        DestroyBody();
        return false;
    }
    ++m_impl->bodyGeneration;
    ApplyBodySettings();
    m_impl->configurationRevision = GetConfigurationRevision();
    m_impl->syncedWorldRevision = Owner->transform.GetWorldRevision();
    m_impl->worldScale = scale;
    m_impl->ownerMesh = ownerMesh;
    m_impl->ownerMeshRevision = ownerMesh
        ? ownerMesh->GetConfigurationRevision() : 0;
    m_impl->animatedMesh = animatedMesh;
    m_impl->animatedMeshRevision = animatedMesh
        ? animatedMesh->GetConfigurationRevision() : 0;
    m_impl->animatedVertices = std::move(animatedPositions);
    m_impl->colliderSkeleton = colliderSkeleton;
    m_impl->colliderSkeletonRevision = colliderSkeleton
        ? colliderSkeleton->GetConfigurationRevision() : 0;
    m_impl->colliders.clear();
    for (Engine::Core::Component* component : Owner->Components)
        if (const auto* collider =
            dynamic_cast<const Engine::Components::Collider*>(component))
            m_impl->colliders.emplace_back(
                collider, collider->GetConfigurationRevision());
    return true;
}

void Engine::Components::RigidBody::DestroyBody()
{
    m_currentOverlaps.clear();
    m_previousOverlaps.clear();
    m_isColliding = false;
    m_isGrounded = false;
    if (!m_impl) return;
    if (m_impl->body && m_impl->scene)
        m_impl->scene->GetPhysics().GetAdapter().BeforeRigidBodyDestroyed(*this);
    m_impl->body.reset();
    m_impl->scene = nullptr;
    m_impl->configurationRevision = 0;
    m_impl->syncedWorldRevision = 0;
    m_impl->checkedValid = false;
    m_impl->worldScale = {};
    m_impl->colliders.clear();
    m_impl->ownerMesh = nullptr;
    m_impl->animatedMesh = nullptr;
    m_impl->animatedMeshRevision = 0;
    m_impl->animatedVertices.clear();
    m_impl->colliderSkeleton = nullptr;
    m_impl->colliderSkeletonRevision = 0;
    m_impl->ownerMeshRevision = 0;
}

void Engine::Components::RigidBody::ApplyBodySettings()
{
    if (!m_impl || !m_impl->body) return;
    m_impl->body->SetDamping(std::max(0.f, linearDamping), std::max(0.f, angularDamping));
    m_impl->body->SetSurface(std::clamp(friction, 0.f, 1.f), std::clamp(restitution, 0.f, 1.f));
    m_impl->body->SetGravity(useGravity ? GetGravityDirection() * (9.81f * gravityScale) : glm::vec3(0.f));
    m_impl->body->SetFrozen({ freezePositionX, freezePositionY, freezePositionZ },
        { freezeRotationX, freezeRotationY, freezeRotationZ });
    m_impl->body->SetContinuous(continuousCollision);
}

Engine::Physics::BackendBody* Engine::Components::RigidBody::GetBackendBody() const
{
    return m_impl && m_impl->body ? m_impl->body.get() : nullptr;
}

bool Engine::Components::RigidBody::NativeGetWorldCollisionBounds(
    glm::vec3& minimum, glm::vec3& maximum) const
{
    if (!m_impl || !m_impl->body) return false;
    m_impl->body->Bounds(minimum, maximum);
    return std::isfinite(minimum.x) && std::isfinite(minimum.y) &&
        std::isfinite(minimum.z) && std::isfinite(maximum.x) &&
        std::isfinite(maximum.y) && std::isfinite(maximum.z);
}

bool Engine::Components::RigidBody::NativeGetWorldMeshHullVertex(
    size_t index, glm::vec3& position) const
{
    return m_impl && m_impl->body && m_impl->body->HullPoint(index, position);
}

uint64_t Engine::Components::RigidBody::NativeGetPhysicsBodyGeneration() const
{
    return m_impl ? m_impl->bodyGeneration : 0;
}

void Engine::Components::RigidBody::SyncBodyFromTransform()
{
    if (!m_impl || !m_impl->body || !Owner) return;
    const uint64_t worldRevision = Owner->transform.GetWorldRevision();
    if (m_impl->syncedWorldRevision == worldRevision)
        return;
    m_impl->body->SetPose(Engine::Physics::ObjectWorldPose(*Owner));
    m_impl->syncedWorldRevision = worldRevision;
}

void Engine::Components::RigidBody::NativeNotifyEditorTransformChanged()
{
    m_editorTransformChanged = true;
    if (EnsureBody())
        SyncBodyFromTransform();
}

void Engine::Components::RigidBody::SyncTransformFromBody()
{
    if (!m_impl || !m_impl->body || !Owner) return;
    const Engine::Physics::Pose pose = m_impl->body->GetPose();
    glm::mat4 world = glm::mat4_cast(pose.q);
    world[3] = glm::vec4(pose.p, 1.f);
    const glm::mat4 parent = Owner->Parent
        ? Owner->Parent->transform.GetWorldMatrix() : glm::mat4(1.f);
    const glm::mat4 local = glm::inverse(parent) * world;
    glm::vec3 scale, translation, skew;
    glm::vec4 perspective;
    glm::quat rotation;
    if (glm::decompose(local, scale, rotation, translation, skew, perspective))
    {
        Owner->transform.position = translation;
        Owner->transform.rotation = glm::eulerAngles(glm::normalize(rotation));
        // Observe the direct field writes so all later systems see the new
        // revision, while recording that the body already owns this transform.
        m_impl->syncedWorldRevision = Owner->transform.GetWorldRevision();
    }
}

void Engine::Components::RigidBody::Start() {}
void Engine::Components::RigidBody::Update() {}
void Engine::Components::RigidBody::Enabled() {}
void Engine::Components::RigidBody::Disabled()
{
    if (Owner && Owner->GetScene())
        Owner->GetScene()->GetPhysics().DestroyRigidBody(*this);
    else DestroyBody();
}
void Engine::Components::RigidBody::OnDestroy() { Disabled(); }

namespace
{
Engine::Physics::Physics* PhysicsFor(
    const Engine::Components::RigidBody& body)
{
    return body.Owner && body.Owner->GetScene()
        ? &body.Owner->GetScene()->GetPhysics() : nullptr;
}
}

void Engine::Components::RigidBody::AddForce(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::AddForce, value, {});
    else NativeAddForce(value);
}
void Engine::Components::RigidBody::AddTorque(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::AddTorque, value, {});
    else NativeAddTorque(value);
}
void Engine::Components::RigidBody::AddImpulse(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::AddImpulse, value, {});
    else NativeAddImpulse(value);
}
void Engine::Components::RigidBody::AddAngularImpulse(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::AddAngularImpulse, value, {});
    else NativeAddAngularImpulse(value);
}
void Engine::Components::RigidBody::SetWorldPosition(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::SetWorldPosition, value, {});
    else NativeSetWorldPosition(value);
}
void Engine::Components::RigidBody::SetWorldPose(
    const glm::vec3& value, const glm::quat& rotation)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::SetWorldPose, value, rotation);
    else NativeSetWorldPose(value, rotation);
}
void Engine::Components::RigidBody::SetLinearVelocity(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::SetLinearVelocity, value, {});
    else NativeSetLinearVelocity(value);
}
void Engine::Components::RigidBody::SetAngularVelocity(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::SetAngularVelocity, value, {});
    else NativeSetAngularVelocity(value);
}
void Engine::Components::RigidBody::StopMotion()
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::StopMotion, {}, {});
    else NativeStopMotion();
}
void Engine::Components::RigidBody::SetGravityDirection(const glm::vec3& value)
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->ApplyRigidBodyAction(*this,
            Engine::Physics::RigidBodyAction::SetGravityDirection, value, {});
    else NativeSetGravityDirection(value);
}
glm::vec3 Engine::Components::RigidBody::GetLinearVelocity() const
{
    if (auto* adapter = PhysicsFor(*this))
        return adapter->ReadRigidBodyVector(*this,
            Engine::Physics::RigidBodyVector::LinearVelocity);
    return NativeGetLinearVelocity();
}
glm::vec3 Engine::Components::RigidBody::GetAngularVelocity() const
{
    if (auto* adapter = PhysicsFor(*this))
        return adapter->ReadRigidBodyVector(*this,
            Engine::Physics::RigidBodyVector::AngularVelocity);
    return NativeGetAngularVelocity();
}

bool Engine::Components::RigidBody::GetWorldCollisionBounds(
    glm::vec3& minimum, glm::vec3& maximum) const
{
    if (auto* adapter = PhysicsFor(*this))
        return adapter->GetRigidBodyBounds(*this, minimum, maximum);
    return NativeGetWorldCollisionBounds(minimum, maximum);
}
bool Engine::Components::RigidBody::GetWorldMeshHullVertex(
    size_t index, glm::vec3& position) const
{
    if (auto* adapter = PhysicsFor(*this))
        return adapter->GetRigidBodyHullVertex(*this, index, position);
    return NativeGetWorldMeshHullVertex(index, position);
}
uint64_t Engine::Components::RigidBody::GetPhysicsBodyGeneration() const
{
    if (auto* adapter = PhysicsFor(*this))
        return adapter->GetRigidBodyGeneration(*this);
    return NativeGetPhysicsBodyGeneration();
}
void Engine::Components::RigidBody::NotifyEditorTransformChanged()
{
    if (auto* adapter = PhysicsFor(*this))
        adapter->NotifyRigidBodyTransformChanged(*this);
    else NativeNotifyEditorTransformChanged();
}

void Engine::Components::RigidBody::NativeAddForce(const glm::vec3& force)
{
    if (EnsureBody()) m_impl->body->AddForce(force);
}
void Engine::Components::RigidBody::NativeAddTorque(const glm::vec3& torque)
{
    if (EnsureBody()) m_impl->body->AddTorque(torque);
}
void Engine::Components::RigidBody::NativeAddImpulse(const glm::vec3& impulse)
{
    if (EnsureBody()) m_impl->body->AddImpulse(impulse);
}
void Engine::Components::RigidBody::NativeAddAngularImpulse(const glm::vec3& impulse)
{
    if (EnsureBody()) m_impl->body->AddAngularImpulse(impulse);
}
void Engine::Components::RigidBody::NativeSetWorldPosition(const glm::vec3& worldPosition)
{
    if (!Owner)
        return;

    if (EnsureBody())
        m_impl->body->SetPose({ worldPosition, m_impl->body->GetPose().q });

    if (Owner->Parent)
    {
        const glm::mat4 parentWorld = Owner->Parent->transform.GetWorldMatrix();
        Owner->transform.position = glm::vec3(glm::inverse(parentWorld) *
            glm::vec4(worldPosition, 1.f));
    }
    else
    {
        Owner->transform.position = worldPosition;
    }

    m_impl->syncedWorldRevision = Owner->transform.GetWorldRevision();
}
void Engine::Components::RigidBody::NativeSetWorldPose(const glm::vec3& worldPosition,
    const glm::quat& worldRotation)
{
    if (!Owner)
        return;

    const glm::quat normalizedWorldRotation = glm::normalize(worldRotation);
    if (EnsureBody())
        m_impl->body->SetPose({ worldPosition, normalizedWorldRotation });

    glm::mat4 world = glm::mat4_cast(normalizedWorldRotation);
    world[3] = glm::vec4(worldPosition, 1.f);
    const glm::mat4 parentWorld = Owner->Parent
        ? Owner->Parent->transform.GetWorldMatrix() : glm::mat4(1.f);
    const glm::mat4 local = glm::inverse(parentWorld) * world;
    glm::vec3 scale, translation, skew;
    glm::vec4 perspective;
    glm::quat localRotation;
    if (glm::decompose(local, scale, localRotation, translation, skew, perspective))
    {
        Owner->transform.position = translation;
        Owner->transform.rotation = glm::eulerAngles(glm::normalize(localRotation));
    }

    m_impl->syncedWorldRevision = Owner->transform.GetWorldRevision();
}
void Engine::Components::RigidBody::NativeSetLinearVelocity(const glm::vec3& velocity)
{
    if (EnsureBody()) m_impl->body->SetLinearVelocity(velocity);
}
void Engine::Components::RigidBody::NativeSetAngularVelocity(const glm::vec3& velocity)
{
    if (EnsureBody()) m_impl->body->SetAngularVelocity(velocity);
}
void Engine::Components::RigidBody::NativeStopMotion()
{
    if (EnsureBody()) m_impl->body->Stop();
}
void Engine::Components::RigidBody::NativeSetGravityDirection(const glm::vec3& direction)
{
    const float lengthSquared = glm::dot(direction, direction);
    gravityDirection = std::isfinite(lengthSquared) && lengthSquared > 1e-8f
        ? direction / std::sqrt(lengthSquared)
        : glm::vec3(0.f, -1.f, 0.f);
    if (m_impl && m_impl->body)
    {
        m_impl->body->SetGravity(useGravity ? gravityDirection * (9.81f * gravityScale) : glm::vec3(0.f));
        m_impl->body->Wake();
    }
}
glm::vec3 Engine::Components::RigidBody::NativeGetLinearVelocity() const
{
    return m_impl && m_impl->body ? m_impl->body->LinearVelocity() : glm::vec3(0.f);
}
glm::vec3 Engine::Components::RigidBody::NativeGetAngularVelocity() const
{
    return m_impl && m_impl->body ? m_impl->body->AngularVelocity() : glm::vec3(0.f);
}
glm::vec3 Engine::Components::RigidBody::GetGravityDirection() const
{
    const float lengthSquared = glm::dot(gravityDirection, gravityDirection);
    return std::isfinite(lengthSquared) && lengthSquared > 1e-8f
        ? gravityDirection / std::sqrt(lengthSquared)
        : glm::vec3(0.f, -1.f, 0.f);
}

float Engine::Components::RigidBody::ResolveFrictionFor(const RigidBody* other) const
{
    const auto matches = [other](const FrictionBehavior& behavior)
    {
        if (!behavior.enabled || !other)
            return false;
        const std::string mode = Engine::Physics::Lower(behavior.match);
        if (mode == "name")
            return other->Owner && other->Owner->name == behavior.target;
        if (mode == "identifier")
            return !behavior.target.empty() &&
                other->collisionIdentifier == behavior.target;
        return false;
    };
    for (const FrictionBehavior& behavior : frictionBehaviors)
        if (matches(behavior))
            return std::clamp(behavior.friction, 0.f, 1.f);
    for (const FrictionBehavior& behavior : frictionBehaviors)
        if (behavior.enabled && Engine::Physics::Lower(behavior.match) == "all")
            return std::clamp(behavior.friction, 0.f, 1.f);
    return std::clamp(friction, 0.f, 1.f);
}

Engine::Components::RigidBody::JsonValue
Engine::Components::RigidBody::Serialize() const
{
    JsonValue result = Component::Serialize();
    JsonValue behaviors = JsonValue::MakeArray();
    for (const FrictionBehavior& behavior : frictionBehaviors)
    {
        JsonValue entry = JsonValue::MakeObject();
        entry.Set("match", JsonValue(behavior.match));
        entry.Set("target", JsonValue(behavior.target));
        entry.Set("friction", JsonValue(behavior.friction));
        entry.Set("enabled", JsonValue(behavior.enabled));
        behaviors.Push(std::move(entry));
    }
    result.Set("frictionBehaviors", std::move(behaviors));
    return result;
}

void Engine::Components::RigidBody::Deserialize(const JsonValue& value)
{
    Component::Deserialize(value);
    if (!value.Has("frictionBehaviors"))
        return;
    frictionBehaviors.clear();
    const JsonValue& behaviors = value["frictionBehaviors"];
    if (!behaviors.IsArray())
        return;
    for (std::size_t index = 0; index < behaviors.ArraySize(); ++index)
    {
        const JsonValue& entry = behaviors.ArrayAt(index);
        if (!entry.IsObject())
            continue;
        FrictionBehavior behavior;
        if (entry.Has("match") && entry["match"].IsString())
            behavior.match = entry["match"].AsString();
        if (entry.Has("target") && entry["target"].IsString())
            behavior.target = entry["target"].AsString();
        if (entry.Has("friction") && entry["friction"].IsNumber())
            behavior.friction = std::clamp(entry["friction"].AsFloat(), 0.f, 1.f);
        if (entry.Has("enabled") && entry["enabled"].IsBool())
            behavior.enabled = entry["enabled"].AsBool();
        frictionBehaviors.push_back(std::move(behavior));
    }
}

bool Engine::Components::RigidBody::DrawProperties(
    Engine::Core::IInspectorUi& ui)
{
    bool changed = Component::DrawProperties(ui);
    ui.Separator();
    if (ui.PropertyGroupHeader("Friction Behaviors", false))
    {
        ui.Indent(12.f);
        ui.DisabledLabel("Specific Name/Identifier rules override the All fallback.");
        std::size_t removeIndex = frictionBehaviors.size();
        static const char* modes[] = { "All", "Name", "Identifier" };
        for (std::size_t index = 0; index < frictionBehaviors.size(); ++index)
        {
            FrictionBehavior& behavior = frictionBehaviors[index];
            ui.PushId(&behavior);
            int selected = Engine::Physics::Lower(behavior.match) == "name" ? 1
                : Engine::Physics::Lower(behavior.match) == "identifier" ? 2 : 0;
            if (ui.Combo("Match", &selected, modes, 3))
            {
                behavior.match = modes[selected];
                changed = true;
            }
            char target[256]{};
            std::strncpy(target, behavior.target.c_str(), sizeof(target) - 1);
            ui.BeginDisabled(selected == 0);
            if (ui.InputText("Target", target, sizeof(target)))
            {
                behavior.target = target;
                changed = true;
            }
            ui.EndDisabled();
            if (ui.DragFloat("Friction", &behavior.friction, 0.01f, 0.f, 1.f))
            {
                behavior.friction = std::clamp(behavior.friction, 0.f, 1.f);
                changed = true;
            }
            if (ui.Checkbox("Enabled", &behavior.enabled))
                changed = true;
            if (ui.Button("Remove"))
                removeIndex = index;
            ui.Separator();
            ui.PopId();
        }
        if (removeIndex < frictionBehaviors.size())
        {
            frictionBehaviors.erase(frictionBehaviors.begin() + removeIndex);
            changed = true;
        }
        if (ui.Button("Add Friction Behavior"))
        {
            frictionBehaviors.emplace_back();
            changed = true;
        }
        ui.Unindent(12.f);
    }
    if (changed)
        MarkConfigurationDirty();
    return changed;
}
}
