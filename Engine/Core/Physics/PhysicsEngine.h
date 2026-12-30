#pragma once

#include <cstdint>
#include <string>

namespace Engine::Physics
{
// Which simulation runs a scene's 3D physics. The project setting "Physics
// engine" chooses it; Dynamics, the engine's own, is the default.
enum class PhysicsEngine : uint8_t { Bullet, Dynamics };
inline constexpr PhysicsEngine StandardPhysicsEngine = PhysicsEngine::Dynamics;

const char* PhysicsEngineName(PhysicsEngine engine);
// Any case. False and unchanged for an unknown name.
bool ParsePhysicsEngine(const std::string& name, PhysicsEngine& engine);
// The standard one for an unknown name.
PhysicsEngine PhysicsEngineFromName(const std::string& name);

// The engine scenes run on unless they chose their own (Physics::SetEngine).
// A scene follows a change at its next step and starts its bodies anew.
// ENGINE_PHYSICS=bullet|dynamics overrides it for a run.
void SetDefaultPhysicsEngine(PhysicsEngine engine);
PhysicsEngine DefaultPhysicsEngine();
}
