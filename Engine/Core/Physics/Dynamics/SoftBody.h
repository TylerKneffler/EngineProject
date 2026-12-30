#pragma once

#include "Core/Physics/Dynamics/Wide.h"
#include "Core/Physics/Dynamics/World.h"
#include <array>

namespace Engine::Dynamics
{
struct SoftBodySettings
{
    std::vector<Vec3> nodes;                     // in the world
    std::vector<std::array<int, 3>> faces;       // cloth
    std::vector<std::array<int, 2>> links;       // ropes; the edges of faces are added
    float mass = 1.f;                            // spread by area, or evenly without faces
    float stretchStiffness = 1.f;                // 0..1, the part of an error taken back in a substep
    float bendStiffness = 0.f;                   // the same between nodes two links apart
    float damping = 0.f;                         // the part of the speed lost in a sixtieth of a second
    float drag = 0.f;                            // air resistance across the faces
    float friction = .5f;
    float margin = .02f;                         // distance kept from surfaces
    int iterations = 8;                          // substeps
    bool selfCollision = false;
    uint32_t layer = 1, mask = ~0u;
};

// Cloth, ropes and other shells: nodes held together by links, solved by
// position in short substeps. Pushes bodies and is pushed by them.
class SoftBody
{
public:
    SoftBody(const SoftBody&) = delete;
    struct Node
    {
        Vec3 position { 0.f };
        float inverseMass = 0.f;       // behind the position: both are loaded at once
        Vec3 previous { 0.f }, velocity { 0.f }, force { 0.f };
    };
    struct Link { int a, b; float rest, stiffness; };

    std::vector<Node>& Nodes() { return m_nodes; }
    const std::vector<Node>& Nodes() const { return m_nodes; }
    const std::vector<Link>& Links() const { return m_links; }
    size_t FaceCount() const { return m_settings.faces.size(); }
    // A fixed node stays where it is put.
    void Fix(int node) { m_nodes[node].inverseMass = 0.f; }
    void Place(int node, const Vec3& position);
    // Acts during the next step.
    void AddForce(int node, const Vec3& force) { m_nodes[node].force += force; }
    // Ties a node to where it is now on the body. ignoreBody: the cloth does
    // not collide with that body.
    void Attach(int node, Body* body, bool ignoreBody);
    size_t AttachmentCount() const { return m_anchors.size(); }

private:
    friend class World;
    SoftBody(World& world, SoftBodySettings settings);
    // A body as this soft body sees it during a step.
    struct Partner
    {
        Body* body;
        Vec3 center0, center1;         // of mass, at the start and the end of the step
        Quat turn0, turn1;
        Vec3 inverseMass;
        Mat3 inverseInertia;
        Vec3 center { 0.f };           // now
        Quat turn { 1.f, 0.f, 0.f, 0.f };
        Vec3 shift { 0.f }, twist { 0.f };       // what the soft body moved it by
        Vec3 speed { 0.f }, spin { 0.f };        // what it added to its velocity
        bool touched = false;
    };
    struct Touch
    {
        int partner;
        int nodes[3];
        int count;                     // one node, or a face
        Vec3 weights;
        Vec3 point, normal;            // on the partner, from its center of mass, unturned
    };
    struct Anchor { int node; Body* body; Vec3 local; bool ignoreBody; };
    // Links without a common node, solved together.
    struct LinkGroup { int a[4] {}, b[4] {}, count = 0; F4 rest, stiffness; };
    struct SelfTouch { int node, face; float side; };

    void Step(float seconds);
    void PushBodies();
    void GroupLinks();
    void SolveLinks();
    void Forget(const Body* body);
    void FindPartners(float seconds);
    void FindTouches(float remaining);
    void FindSelfTouches();
    void SolveTouch(const Touch& touch, float h);
    void SolveAnchor(const Anchor& anchor, float h);
    void SolveSelfTouch(const SelfTouch& touch);
    void MovePartner(Partner& partner, const Vec3& arm, const Vec3& push, float h);
    void RayCast(const Vec3& from, const Vec3& delta, uint32_t mask, std::vector<RayHit>& hits) const;

    World& m_world;
    SoftBodySettings m_settings;
    std::vector<Node> m_nodes;
    std::vector<Link> m_links;
    std::vector<LinkGroup> m_groups;
    std::vector<Anchor> m_anchors;
    std::vector<Partner> m_partners;
    std::vector<Touch> m_touches;
    std::vector<SelfTouch> m_selfTouches;
    std::vector<int> m_nodeTouches;    // per node: partner it touches, or none
    std::vector<std::vector<int>> m_neighbors;
    float m_edge = 0.f;                // mean length of an edge
    float m_stepSeconds = 0.f;
};
}
