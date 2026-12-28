// CharacterController3D in a real physics scene: walking, walls, corners, steps, slopes, jumping, stances under a
// low ceiling, leaning at a wall, vaulting, riding a moving body.
#include "Core/Components/Controllers/CharacterController3D.h"
#include "Core/Components/Physics/PrimitiveObjectCollider.h"
#include "Core/Components/Physics/RigidBody.h"
#include "Core/Runtime/Game.h"
#include "Core/Scene/Scene.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>

using Engine::Components::CharacterController3D;
using Engine::Components::RigidBody;

namespace
{
int failures = 0;
void Check(bool condition, const char* what, int line)
{
    if (!condition) { std::fprintf(stderr, "FAILED line %d: %s\n", line, what); ++failures; }
}
#define CHECK(condition) Check((condition), #condition, __LINE__)

struct World
{
    Engine::Scene::Scene scene;
    Engine::Core::Object* player = nullptr;
    CharacterController3D* controller = nullptr;
    std::unique_ptr<Engine::Runtime::Game> game;

    World()
    {
        scene.settings.waitForWorldBeforePlay = false;
        Box("Floor", {0, -.5f, 0}, {60, 1, 60});
        player = scene.AddObject("Player");
        controller = player->AddComponent<CharacterController3D>();
        // A hit body of its own, which the movement must ignore.
        auto* hit = scene.AddObject("Hit Body");
        scene.SetParentLocal(hit, player);
        hit->transform.position.y = .9;
        auto* collider = hit->AddComponent<Engine::Components::PrimitiveObjectCollider>();
        collider->shape = "Capsule"; collider->radius = .28f; collider->height = 1.7f;
        hit->AddComponent<RigidBody>()->bodyType = "Kinematic";
    }
    Engine::Core::Object* Box(const char* name, glm::vec3 position, glm::vec3 size, glm::vec3 rotation = glm::vec3(0.f),
        const char* type = "Static")
    {
        auto* box = scene.AddObject(name);
        box->transform.position = position;
        box->transform.rotation = rotation;
        box->transform.scale = size;
        auto* collider = box->AddComponent<Engine::Components::PrimitiveObjectCollider>();
        collider->shape = "Box";
        auto* body = box->AddComponent<RigidBody>();
        body->bodyType = type;
        body->useGravity = std::string(type) == "Dynamic";
        return box;
    }
    void Run(float seconds, const std::function<void()>& each = {})
    {
        if (!game) { game = std::make_unique<Engine::Runtime::Game>(scene); game->Start(); }
        for (int frame = 0; frame < static_cast<int>(seconds * 60.f + .5f); ++frame)
        {
            if (each) each();
            game->Update(1.f / 60.f);
        }
    }
    glm::vec3 At() const { return glm::vec3(player->transform.position); }
};

void Print(const char* name, const World& world)
{
    const glm::vec3 at = world.At(), velocity = world.controller->GetVelocity();
    std::printf("%-22s at %.3f %.3f %.3f  velocity %.2f %.2f %.2f  %s\n", name, at.x, at.y, at.z,
        velocity.x, velocity.y, velocity.z, world.controller->IsGrounded() ? "grounded" : "air");
}
}

int main()
{
    try
    {
        {
            World w; w.player->transform.position = {0, 1, 0};
            w.Run(1.f);
            Print("land", w);
            CHECK(w.controller->IsGrounded());
            CHECK(std::abs(w.At().y) < .03f);
            CHECK(w.controller->ConsumeLanding() > 3.f);
            w.controller->SetMoveVelocity({0, 0, 3});
            w.Run(2.f);
            Print("walk", w);
            CHECK(std::abs(w.At().z - 6.f) < .3f);
            CHECK(std::abs(w.At().y) < .03f);
            w.controller->SetMoveVelocity({});
            w.Run(1.f);
            const float stopped = w.At().z;
            w.Run(1.f);
            CHECK(std::abs(w.At().z - stopped) < 1e-3f);
            CHECK(w.controller->Jump());
            float top = 0.f;
            w.Run(1.f, [&] { top = std::max(top, w.At().y); });
            std::printf("jump height %.3f\n", top);
            CHECK(top > .4f && top < .6f);
            CHECK(w.controller->IsGrounded());
        }
        {
            World w;
            w.Box("Wall", {0, 1.5f, 3}, {10, 3, .4f});
            w.Box("Side", {3, 1.5f, 0}, {.4f, 3, 10});
            w.Run(.3f);
            w.controller->SetMoveVelocity({0, 0, 6});
            w.Run(2.f);
            Print("wall", w);
            CHECK(w.At().z < 2.51f && w.At().z > 2.4f);
            w.controller->SetMoveVelocity({3, 0, 3});
            w.Run(3.f);
            Print("corner", w);
            CHECK(w.At().z < 2.52f && w.At().x < 2.52f && w.At().x > 2.4f);
            const glm::vec3 corner = w.At();
            w.Run(1.f);
            CHECK(glm::length(w.At() - corner) < .02f);          // no jitter
            w.controller->SetMoveVelocity({0, 0, 0});
            w.controller->SetLean(1.f, {1, 0, 0});
            w.Run(1.f);
            CHECK(w.controller->GetLean() < .1f);                // a wall in the way
            w.controller->SetLean(-1.f, {1, 0, 0});
            w.Run(1.f);
            CHECK(w.controller->GetLean() < -.95f);
        }
        {
            World w;
            for (int step = 0; step < 8; ++step)
                w.Box("Step", {0, .09f + .18f * step, 2.f + .28f * step + 3.f}, {3, .18f, 6.f});
            w.Run(.3f);
            w.controller->SetMoveVelocity({0, 0, 2.2f});
            w.Run(2.f);
            Print("stairs", w);
            CHECK(w.At().y > 1.f);
            w.Run(.5f);
            CHECK(std::abs(w.At().y - 1.44f) < .03f);
            bool air = false;
            w.controller->SetMoveVelocity({0, 0, -2.2f});
            w.Run(3.f, [&] { air |= !w.controller->IsGrounded(); });
            Print("down the stairs", w);
            CHECK(!air);
            CHECK(std::abs(w.At().y) < .03f);
        }
        {
            World w;
            w.Box("Step", {0, .3f, 3}, {4, .6f, 2});
            w.Run(.3f);
            w.controller->SetMoveVelocity({0, 0, 3});
            w.Run(1.5f);
            CHECK(w.At().y < .05f && w.At().z < 1.75f);          // too high to step
            CHECK(w.controller->TryVault({0, 0, 1}));
            w.controller->SetMoveVelocity({});
            w.Run(1.5f);
            Print("vault", w);
            CHECK(std::abs(w.At().y - .6f) < .05f);
            CHECK(!w.controller->TryVault({0, 0, 1}));
        }
        {
            World w;
            const float gentle = glm::radians(30.f), steep = glm::radians(60.f);
            w.Box("Gentle", {-5, 0, 5}, {4, .2f, 8}, {-gentle, 0, 0});
            w.Box("Steep", {5, 0, 5}, {4, .2f, 8}, {-steep, 0, 0});
            w.player->transform.position = {-5, .1, 0};
            w.Run(.3f);
            w.controller->SetMoveVelocity({0, 0, 2});
            w.Run(2.8f);
            Print("30 degree slope", w);
            CHECK(w.At().y > .3f);
            w.controller->SetMoveVelocity({});
            w.Run(.5f);
            const glm::vec3 rest = w.At();
            w.Run(1.f);
            CHECK(glm::length(w.At() - rest) < .02f);            // does not creep down
            w.controller->Teleport({5, .1, 0});
            w.controller->SetMoveVelocity({0, 0, 3});
            w.Run(3.f);
            Print("60 degree slope", w);
            CHECK(w.At().y < .4f);
        }
        {
            World w;
            w.Box("Low Ceiling", {0, 1.9f, 4}, {4, 1, 4});       // 1.4 m clear
            w.Run(.3f);
            w.controller->SetStance(CharacterController3D::Stance::Crouching);
            w.Run(.6f);
            CHECK(std::abs(w.controller->GetHeight() - 1.25f) < .01f);
            w.controller->SetMoveVelocity({0, 0, 2});
            w.Run(2.f);
            w.controller->SetMoveVelocity({});
            w.controller->SetStance(CharacterController3D::Stance::Standing);
            w.Run(1.f);
            Print("under the ceiling", w);
            CHECK(w.controller->GetHeight() < 1.41f && w.controller->IsHeadroomBlocked());
            w.controller->SetMoveVelocity({0, 0, 2});
            w.Run(2.f);
            CHECK(w.controller->GetHeight() > 1.8f);
            w.controller->SetMoveVelocity({});
            w.controller->SetStance(CharacterController3D::Stance::Prone);
            w.Run(1.5f);
            CHECK(std::abs(w.controller->GetHeight() - .62f) < .01f);
        }
        {
            World w;
            auto* lift = w.Box("Lift", {0, -.2f, 0}, {3, .5f, 3}, glm::vec3(0.f), "Kinematic");
            w.player->transform.position = {0, .1, 0};
            w.Run(.5f);
            w.Run(2.f, [&] { lift->transform.position += glm::dvec3(.01, .01, 0); });
            Print("lift", w);
            CHECK(std::abs(w.At().x - 1.2f) < .1f);
            CHECK(std::abs(w.At().y - 1.25f) < .06f);
        }
        {
            World w;
            auto* crate = w.Box("Crate", {0, .25f, 1.5f}, {.5f, .5f, .5f}, glm::vec3(0.f), "Dynamic");
            w.Run(.3f);
            w.controller->SetMoveVelocity({0, 0, 2});
            w.Run(2.f);
            std::printf("crate pushed to %.2f, player %.2f\n", crate->transform.position.z, w.At().z);
            CHECK(crate->transform.position.z > 1.8);
        }
    }
    catch (const std::exception& error) { std::fprintf(stderr, "exception: %s\n", error.what()); return 2; }
    std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
