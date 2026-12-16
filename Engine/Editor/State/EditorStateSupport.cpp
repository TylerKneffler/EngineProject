#include "pch.h"
#include "Editor/State/EditorStateSupport.h"
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Rendering/RenderJobs.h"
#include "Core/Scene/Scene.h"

namespace Engine::Editor::StateSupport
{
    bool HistoryDiffers(const std::string& left, const std::string& right)
    {
        if (left.size() != right.size()) return true;
        if (left.size() < 64 * 1024) return left != right;
        return Engine::Rendering::RenderJobs::Get().Submit(
            [&left, &right] { return left != right; }).get();
    }

    void LogStartupFailure(const std::string& message)
    {
        std::ofstream log("editor-startup.log", std::ios::app);
        if (log)
            log << message << '\n';
    }

    std::string NormalizeAssetPath(const std::string& path)
    {
        std::error_code error;
        std::filesystem::path normalized =
            std::filesystem::weakly_canonical(path, error);
        if (error)
            normalized = std::filesystem::path(path).lexically_normal();
        return normalized.generic_string();
    }

    std::string AssetPathIdentity(const std::string& path)
    {
        std::string identity = NormalizeAssetPath(path);
#ifdef _WIN32
        std::transform(identity.begin(), identity.end(), identity.begin(),
            [](unsigned char value)
            {
                return static_cast<char>(std::tolower(value));
            });
#endif
        return identity;
    }

    std::string AssetFileToWrite(const std::string& path)
    {
        const std::filesystem::path inside =
            std::filesystem::path(path).lexically_relative("Assets");
        if (inside.empty() || *inside.begin() == ".." ||
            std::filesystem::exists("Assets")) return path;
        return (std::filesystem::path(
            Engine::Components::Mesh::ResolveFilePath("Assets")) / inside).string();
    }

    KeepSceneCamera::KeepSceneCamera(Engine::Scene::Scene& scene) : m_scene(scene), m_mode2D(scene.IsMode2D())
    {
        const auto* camera = scene.editorCamera.GetComponent<Engine::Components::Camera>();
        if (!camera) return;
        m_pose = camera->GetWorldPose();
        m_fov = camera->fov;
        m_orthographicSize = camera->orthographicSize;
    }

    KeepSceneCamera::~KeepSceneCamera()
    {
        auto* camera = m_scene.editorCamera.GetComponent<Engine::Components::Camera>();
        if (!camera || m_fov <= 0.f || m_mode2D != m_scene.IsMode2D()) return;
        camera->SetWorldPose(m_pose);
        camera->fov = m_fov;
        camera->orthographicSize = m_orthographicSize;
    }

}
