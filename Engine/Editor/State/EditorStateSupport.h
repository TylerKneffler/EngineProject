#pragma once

#include "Core/Components/Camera/Camera.h"

#include <string>

namespace Engine::Scene { class Scene; }

namespace Engine::Editor::StateSupport
{
    bool HistoryDiffers(const std::string& left, const std::string& right);
    void LogStartupFailure(const std::string& message);
    std::string NormalizeAssetPath(const std::string& path);
    std::string AssetPathIdentity(const std::string& path);
    // The file to write for an "Assets/..." path. The Engine Sandbox has no Assets
    // folder where it runs: its assets are the engine's.
    std::string AssetFileToWrite(const std::string& path);

    // Where the Scene View looks, kept while a scene is replaced by one of its
    // own snapshots: loading one moves the camera (a 2D scene to its start, a
    // terrain map to its overview). Put back at the end, unless the scene changed
    // between 2D and 3D.
    class KeepSceneCamera
    {
    public:
        explicit KeepSceneCamera(Engine::Scene::Scene& scene);
        ~KeepSceneCamera();
        KeepSceneCamera(const KeepSceneCamera&) = delete;
        KeepSceneCamera& operator=(const KeepSceneCamera&) = delete;

    private:
        Engine::Scene::Scene& m_scene;
        Engine::Components::Camera::Pose m_pose;
        float m_fov = 0.f, m_orthographicSize = 0.f;
        bool m_mode2D = false;
    };
}
