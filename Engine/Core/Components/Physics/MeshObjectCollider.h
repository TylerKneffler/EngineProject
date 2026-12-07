#pragma once

#include "Core/Components/Physics/Collider.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Physics { class Physics; class BulletPhysicsAdapter; }
namespace Engine::Components { class AnimationBone; class RigidBody; }

namespace Engine::Components
{
class MeshObjectCollider final : public Collider
{
public:
    struct BoneWeight
    {
        unsigned paletteIndex = 0;
        float weight = 0.f;
        AnimationBone* bone = nullptr;
    };

    struct Contact
    {
        // Valid until the next Physics::Step call. Normal points from the
        // other body toward this collider. Impulse sums all fixed substeps
        // in that call; zero-step calls produce an empty snapshot.
        const RigidBody* otherBody = nullptr;
        // Quantized body-local identity, stable while a manifold point stays
        // within the same 0.01-unit bins on the same pair of bodies.
        uint64_t contactId = 0;
        uint16_t substepSamples = 0;
        uint32_t lastSubstepIndex = 0;
        glm::vec3 pointWorld { 0.f };
        glm::vec3 normalWorld { 0.f };
        float separation = 0.f;
        float normalImpulse = 0.f;
        glm::vec3 impulseWorld { 0.f };

        // Closest point on the current morphed and skinned triangle stream.
        // A convex-hull contact can be too far away to map reliably.
        bool surfaceMapped = false;
        glm::vec3 surfacePointWorld { 0.f };
        float surfaceDistance = 0.f;
        uint32_t triangleIndex = 0;
        glm::vec3 barycentric { 0.f };
        std::array<BoneWeight, 24> boneWeights {};
        uint8_t boneWeightCount = 0;

        float WeightForPaletteIndex(unsigned index) const;
    };

    MeshObjectCollider();

    PROPERTY(Inspector, EditAnywhere, Category = "Collider")
    ComponentReference meshReference { "Mesh" };
    PROPERTY(Inspector, EditAnywhere, Category = "Collider")
    std::string meshPath;
    // Dynamic skinned meshes use a convex hull of the current pose.
    PROPERTY(Inspector, EditAnywhere, Category = "Collider")
    bool convex = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Collider | Contacts", ClampMin = "0")
    float maxSurfaceMappingDistance = 0.3f;

    // Snapshot from the latest Physics::Step. Consumers can read it during
    // the next scene Update; it is replaced by the following physics step.
    const std::vector<Contact>& GetContacts() const { return m_contacts; }
    uint64_t GetContactRevision() const { return m_contactRevision; }

    // Runtime only: a static triangle shape of this collider's mesh built off
    // the scene thread (RigidBody::PrepareTriangleShape). The body uses it in
    // place of building one while the mesh is the one it was made from, at the
    // same geometry revision and body scale (RigidBody::BodyScale). With a null
    // mesh the shape stands alone (RigidBody::PrepareBoxesAndTriangles of boxes
    // only): the body uses it at that scale and needs no Mesh.
    void SetPreparedTriangleShape(std::shared_ptr<void> shape, const void* mesh, uint64_t geometryRevision,
        const glm::vec3& scale)
    {
        m_preparedShape = std::move(shape);
        m_preparedMesh = mesh;
        m_preparedRevision = geometryRevision;
        m_preparedScale = scale;
        MarkConfigurationDirty();
    }

private:
    struct QueryNode
    {
        glm::vec3 minimum { 0.f };
        glm::vec3 maximum { 0.f };
        uint32_t first = 0;
        uint32_t count = 0;
        uint32_t left = 0;
        uint32_t right = 0;
    };

    friend class Engine::Physics::Physics;
    friend class Engine::Physics::BulletPhysicsAdapter;
    friend class RigidBody;
    std::shared_ptr<void> m_preparedShape;
    const void* m_preparedMesh = nullptr;
    uint64_t m_preparedRevision = 0;
    glm::vec3 m_preparedScale{0.f};
    bool IsActiveForBody(const RigidBody* body) const;
    void BeginContactFrame();
    void RecordContact(const RigidBody* other, uint64_t contactId,
        uint32_t substepIndex,
        const glm::vec3& point, const glm::vec3& normal,
        float separation, float normalImpulse);
    void ResolveContactSurfaces();

    std::vector<Contact> m_contacts;
    uint64_t m_contactRevision = 0;
    // Triangle ordering persists across poses; bounds are refitted from the
    // current skinned positions each time contacts are resolved.
    std::vector<uint32_t> m_queryTriangles;
    std::vector<QueryNode> m_queryNodes;
};
}
