#pragma once

#include "Core/Components/Terrain/TerrainManager.h"
#include "Core/Scene/Scene.h"

#include <memory>
#include <string>

namespace Engine::Editor
{
class EditorState;

// A terrain's runtime bake, a few cells a frame, so the editor answers and it
// can be stopped. The file is the one the inspector's button writes. Started by
// `terrain bake`; EditorState owns the only one.
class TerrainBake
{
public:
    // False with the reason in error.
    bool Start(Engine::Scene::Scene& scene, Engine::Components::TerrainManager& manager, std::string& error);
    // Every frame.
    void Update(EditorState& state);
    void Cancel() { m_cancel = true; }

    bool IsRunning() const { return m_bake != nullptr; }
    float Fraction() const;
    std::string Stage() const;
    bool Succeeded() const { return m_succeeded; }
    const std::string& GetMessage() const { return m_message; }
    // The manager's runtimeBakeDirectory.
    const std::string& GetDirectory() const { return m_directory; }

private:
    void Finish(EditorState& state, Engine::Components::TerrainManager* manager, std::string message);

    std::shared_ptr<Engine::Components::TerrainManager::RuntimeBake> m_bake;
    Engine::Scene::Scene* m_scene = nullptr;
    Engine::Scene::Scene::ObjectPath m_path;
    Engine::Components::TerrainManager* m_manager = nullptr;   // compared only: it may be gone
    bool m_choseDirectory = false, m_cancel = false, m_succeeded = false;
    std::string m_message, m_directory;
};
}
