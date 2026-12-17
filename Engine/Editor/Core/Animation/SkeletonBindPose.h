#pragma once

#include <string>
namespace Engine::Scene { class Scene; }

namespace Engine::Components { class Skeleton; }

namespace Engine::Editor::SkeletonBindPose
{
bool Commit(Engine::Scene::Scene& scene,
    Engine::Components::Skeleton& skeleton, std::string& error);
// Restores the authored bind transforms after animation preview stops or
// before the static Skeleton Edit and Weight Paint views are displayed. Joints
// that stand there already keep their exact values; `moved`: some did not.
bool Restore(Engine::Components::Skeleton& skeleton, bool* moved = nullptr);
}
