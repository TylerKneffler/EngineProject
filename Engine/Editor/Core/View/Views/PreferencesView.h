#pragma once
#include "pch.h"
#include "Core/ProjectLoader.h"
#include "Core/Serialization/Json.h"
#include "Editor/CodeEditorLink.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>
namespace Engine::Editor
{
class IEditorUi;
struct GameExportProgress;

// ---------------------------------------------------------------------------
// PreferencesView
//
// Defines a package-neutral window for editing project settings loaded from the
// .proj file. Users can modify settings and save them back to the project file.
//
// Usage:
//   preferencesView.Init(settings, projectFilePath);
//   if (preferencesView.IsOpen())
//       preferencesView.DrawWindow();
// ---------------------------------------------------------------------------
class PreferencesView
{
public:
    PreferencesView()  = default;
    ~PreferencesView() = default;

    // Initialize with current project settings and file path
    void Init(const Engine::Model::ProjectSettings& settings, const std::string& projFilePath);

    // Draw the preferences window, returns true if window is still open
    void DrawWindow(IEditorUi& ui, bool& isOpen);

    // Check if preferences window should be shown
    bool IsOpen() const { return m_isOpen; }
    void SetOpen(bool open) { m_isOpen = open; }

    // Get the modified settings
    Engine::Model::ProjectSettings GetSettings() const { return m_settings; }

    // Replaces the settings from outside the window (terminal commands):
    // applied like an edit in it, and unsaved until SaveSettings. False with
    // a reason when the editor theme cannot be applied.
    bool ApplySettings(Engine::Model::ProjectSettings settings, std::string& error);
    // Writes the settings under a <Project> node as the project file stores
    // them; some are only written over an element that exists.
    void WriteSettings(pugi::xml_node projectNode) const;
    // The Export tab's video settings; they last as long as the editor runs.
    Engine::Serialization::JsonValue GetExportSettings();
    void SetExportSettings(const Engine::Serialization::JsonValue& values);
    // Build Targets > Export Game and Export > the video. Both run on a thread
    // of their own; starting one that cannot start leaves the reason in its status.
    enum class Export { Game, Video };
    struct ExportStatus
    {
        bool succeeded = false;
        float fraction = -1.f;      // 0 to 1; negative when unknown
        std::string message;        // what it is doing, or how it ended
    };
    void StartExport(Export kind);
    // The game for one build target (Core/Model/Settings/BuildTargets.h).
    void StartGameExport(const std::string& target);
    bool IsExporting(Export kind) const { return kind == Export::Game ? m_exporting : m_videoExporting; }
    ExportStatus GetExportStatus(Export kind) const;
    void CancelExport(Export kind);
    // Once per frame: takes in the ones that have ended.
    void UpdateExports() { UpdateGameExport(); UpdateVideoExport(); }
    bool HasUnsavedSettings() const { return m_hasUnsavedSettings; }
    const std::string& GetProjectFile() const { return m_projFilePath; }

    // Save settings back to the project file
    bool SaveSettings();
    // The Performance panel's "Count GPU work": sets it and saves just that
    // property to the project file.
    bool SetEditorCountGpuWorkload(bool enabled);

    // Callback fired when any setting is changed in the UI
    std::function<void()> OnSettingsChanged;


private:
    void DrawMetadataSection(IEditorUi& ui);
    void DrawPathsSection(IEditorUi& ui);
    void DrawRenderingSection(IEditorUi& ui);
    void DrawGraphicsProfile(IEditorUi& ui);
    // Anti-aliasing and project-wide switches over scene look effects
    // (ProjectSettings::renderingEffects).
    void DrawEffectsSection(IEditorUi& ui);
    void DrawEditorSection(IEditorUi& ui);
    void DrawThemeEditor(IEditorUi& ui);        // PreferencesTheme.cpp
    void DrawKeybindsSection(IEditorUi& ui);
    void DrawDiagnosticsSection(IEditorUi& ui);
    void DrawAspectRatioSection(IEditorUi& ui);
    void DrawLayersSection(IEditorUi& ui);
    void DrawVideoProfilesSection(IEditorUi& ui);
    void DrawExportSection(IEditorUi& ui);
    void DrawBuildTargetsSection(IEditorUi& ui);  // PreferencesBuildTargets.cpp
    void UpdateGameExport();
    void StartVideoExport();
    void UpdateVideoExport();
    template<typename Visitor> void VisitExportSettings(Visitor&& visit);
    void NotifyChanged()
    {
        m_hasUnsavedSettings = true;
        if (OnSettingsChanged) OnSettingsChanged();
    }

    bool m_isOpen = false;
    bool m_hasUnsavedSettings = false;
    std::string m_projFilePath;
    Engine::Model::ProjectSettings m_settings;

    // Temporary buffers for string editing
    char m_projectNameBuf[256] = {};
    char m_assetsPathBuf[512] = {};
    char m_defaultSceneBuf[512] = {};
    char m_librariesBuf[512] = {};
    std::string m_saveStatus;
    std::string m_keybindStatus;
    bool m_keybindStatusSucceeded = false;
    std::string m_themeStatus;
    std::string m_themeNameShown;
    char m_themeNameBuf[64] = {};
    std::vector<DetectedCodeEditor> m_codeEditors;
    bool m_themeStatusSucceeded = false;
    bool m_lastSaveSucceeded = false;
    bool m_exporting = false;
    bool m_exportSucceeded = false;
    std::string m_exportStatus;
    std::string m_buildTarget = "Windows";      // shown on the Build Targets tab
    std::string m_exportTarget;                 // of the running export
    std::shared_ptr<GameExportProgress> m_exportProgress;
    std::future<std::pair<bool, std::string>> m_exportFuture;

    char m_videoSceneBuf[512] = {};
    char m_videoOutputBuf[512] = "VideoExports/cinematic.mp4";
    char m_videoCodecBuf[128] = {};
    char m_videoPresetBuf[64] = "medium";
    char m_videoFfmpegBuf[512] = "ffmpeg.exe";
    uint32_t m_videoWidth = 1920;
    uint32_t m_videoHeight = 1080;
    uint32_t m_videoFps = 60;
    uint32_t m_videoPhysicsFps = 120;
    uint32_t m_videoMaximumPhysicsSubsteps = 8;
    uint32_t m_videoPhysicsSolverIterations = 10;
    uint32_t m_videoEncoderQuality = 75;
    uint32_t m_videoRenderQuality = 1;
    uint32_t m_videoMsaaSamples = 1;
    uint32_t m_videoExportQuality = 0;
    uint32_t m_videoToneMapping = 1;
    float m_videoExposure = 1.f;
    bool m_videoHdrOutput = false;
    uint32_t m_videoHdrPrecision = 16;
    uint32_t m_videoSamplesPerFrame = 1;
    float m_videoShutter = 0.5f;
    bool m_videoSubframeSampling = true;
    bool m_videoSimulationCache = false;
    float m_videoDuration = 0.f;
    float m_videoTimeout = 120.f;
    int m_videoFormat = 0;
    bool m_videoExporting = false;
    bool m_videoExportSucceeded = false;
    std::string m_videoExportStatus;
    std::shared_ptr<std::atomic<bool>> m_videoExportCancel;
    std::future<std::pair<bool, std::string>> m_videoExportFuture;
};
}
