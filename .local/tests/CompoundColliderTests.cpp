// A prepared boxes-only compound on a MeshObjectCollider without a Mesh (terrain
// layers' compound prop colliders, TerrainObjectLayer::compoundColliders): bodies
// dropped on either box come to rest on it, one dropped between the boxes falls
// through, and the shape follows the scale it was prepared for.
#include "Core/Scene/Scene.h"
#include "Core/Components/Physics/MeshObjectCollider.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Runtime/Game.h"
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace
{
int failures = 0;
void RequireAt(bool condition, int line)
{
    if (!condition)
    {
        std::fprintf(stderr, "Compound collider test failed at line %d\n", line);
        ++failures;
    }
}
#define Require(condition) RequireAt((condition), __LINE__)

using Engine::Components::RigidBody;

Engine::Core::Object* Drop(Engine::Scene::Scene& scene, const char* name, glm::vec3 position)
{
    auto* ball = scene.AddObject(name);
    ball->transform.position = position;
    auto* collider = ball->AddComponent<Engine::Components::PrimitiveObjectCollider>();
    collider->shape = "Sphere";
    collider->radius = .25f;
    auto* body = ball->AddComponent<RigidBody>();
    body->bodyType = "Dynamic";
    body->useGravity = true;
    body->restitution = 0.f;
    return ball;
}

// Two 2 m boxes 6 m apart (one turned 45 degrees about y), tops at y = 1 * scale.
void Run(float scale)
{
    Engine::Scene::Scene scene;
    // No camera and no streamed world here: physics must not wait for them.
    scene.settings.waitForWorldBeforePlay = false;
    auto* holder = scene.AddObject("Compound");
    holder->transform.scale = glm::vec3(scale);
    std::vector<RigidBody::PreparedBox> boxes(2);
    boxes[0].center = {-3.f, 0.f, 0.f};
    boxes[0].halfExtents = glm::vec3(1.f);
    boxes[1].center = {3.f, 0.f, 0.f};
    const float c = 0.70710678f;
    boxes[1].axes = glm::mat3(glm::vec3(c, 0, -c), glm::vec3(0, 1, 0), glm::vec3(c, 0, c));
    boxes[1].halfExtents = glm::vec3(1.f);
    const glm::vec3 bodyScale(scale);
    auto shape = RigidBody::PrepareBoxesAndTriangles(boxes, {}, {}, bodyScale);
    Require(shape != nullptr);
    auto* collider = holder->AddComponent<Engine::Components::MeshObjectCollider>();
    collider->convex = false;
    collider->SetPreparedTriangleShape(std::move(shape), nullptr, 0, bodyScale);
    auto* body = holder->AddComponent<RigidBody>();
    body->bodyType = "Static";
    body->useGravity = false;

    auto* left = Drop(scene, "Left", glm::vec3(-3.f, 3.f, 0.f) * scale);
    auto* right = Drop(scene, "Right", glm::vec3(3.f, 3.f, 0.f) * scale);
    auto* gap = Drop(scene, "Gap", glm::vec3(0.f, 3.f, 0.f) * scale);
    Engine::Runtime::Game game(scene);
    game.Start();
    for (int frame = 0; frame < 240; ++frame) game.Update(1.f / 60.f);
    const float top = 1.f * scale + .25f;
    std::printf("scale %.1f: left %.3f, right %.3f (rest %.3f), gap %.3f\n", scale,
        left->transform.position.y, right->transform.position.y, top, gap->transform.position.y);
    Require(std::abs(left->transform.position.y - top) < .1f);
    Require(std::abs(right->transform.position.y - top) < .1f);
    Require(gap->transform.position.y < -1.f * scale);
}
}

int main()
{
    try
    {
        Run(1.f);
        Run(2.f);
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "Compound collider test threw: %s\n", error.what());
        return 1;
    }
    if (failures) return 1;
    std::printf("CompoundColliderTests passed\n");
    return 0;
}
