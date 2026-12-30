#include "Core/Physics/Backend/PhysicsBackend.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>

namespace Engine::Physics
{
namespace { std::atomic<PhysicsEngine> s_default { StandardPhysicsEngine }; }

const char* PhysicsEngineName(PhysicsEngine engine)
{
    return engine == PhysicsEngine::Dynamics ? "Dynamics" : "Bullet";
}
bool ParsePhysicsEngine(const std::string& name, PhysicsEngine& engine)
{
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (lower == "dynamics") engine = PhysicsEngine::Dynamics;
    else if (lower == "bullet") engine = PhysicsEngine::Bullet;
    else return false;
    return true;
}
PhysicsEngine PhysicsEngineFromName(const std::string& name)
{
    PhysicsEngine engine = StandardPhysicsEngine;
    ParsePhysicsEngine(name, engine);
    return engine;
}
void SetDefaultPhysicsEngine(PhysicsEngine engine) { s_default = engine; }
PhysicsEngine DefaultPhysicsEngine()
{
    struct Forced { bool set = false; PhysicsEngine engine = StandardPhysicsEngine; };
    static const Forced forced = []
    {
        Forced value;
        if (const char* text = std::getenv("ENGINE_PHYSICS")) value.set = ParsePhysicsEngine(text, value.engine);
        return value;
    }();
    return forced.set ? forced.engine : s_default.load();
}

std::shared_ptr<CollisionShape> BuildCollisionShape(PhysicsEngine engine, const std::vector<ShapePart>& parts, bool compound)
{
    return engine == PhysicsEngine::Dynamics ? BuildDynamicsShape(parts) : BuildBulletShape(parts, compound);
}
std::unique_ptr<PhysicsBackend> CreatePhysicsBackend(PhysicsEngine engine)
{
    return engine == PhysicsEngine::Dynamics ? CreateDynamicsBackend() : CreateBulletBackend();
}
}
