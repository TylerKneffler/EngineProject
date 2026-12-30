#include "Core/Rendering/Lod/DetailBudget.h"
#include "Core/Rendering/Textures/MaterialCachePolicy.h"
#include "Editor/Core/View/Views/PreferencesView.h"
#include "Editor/CodeEditorLink.h"
#include "Editor/UI/IEditorUi.h"
#include "Editor/Input/EditorKeyBindings.h"
#include "Editor/UI/EditorUiPackages.h"
#include "Core/UI/Gui/Gui.h"
#include "Core/Renderers/RendererFactory.h"
#include <pugixml.hpp>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

#ifndef ENGINE_SHADERS_PATH
#define ENGINE_SHADERS_PATH "Engine/Core/Shaders/"
#endif

namespace Engine::Editor
{
namespace
{
namespace fs = std::filesystem;

enum ExportStage
{
    ExportConfiguring,
    ExportBuilding,
    ExportPackaging
};

const char* ExportStageLabel(int stage)
{
    switch (stage)
    {
    case ExportConfiguring: return "Configuring portable Release build...";
    case ExportBuilding: return "Building the standalone game...";
    case ExportPackaging: return "Packaging executable, assets, and shaders...";
    default: return "Preparing export...";
    }
}

// The flag that stops the export this thread runs.
thread_local const std::atomic<bool>* exportCancelled = nullptr;

bool RunExportCommand(const std::wstring& command, const fs::path& workingDirectory,
    const fs::path& logFile)
{
    HANDLE log = CreateFileW(logFile.c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (log == INVALID_HANDLE_VALUE)
        return false;
    SetHandleInformation(log, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = log;
    startup.hStdError = log;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    const BOOL created = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr,
        TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, workingDirectory.c_str(), &startup, &process);
    CloseHandle(log);
    if (!created)
        return false;

    // Stopping it must also stop the compilers it started.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
    while (WaitForSingleObject(process.hProcess, 100) == WAIT_TIMEOUT)
        if (exportCancelled && *exportCancelled)
        {
            if (job) TerminateJobObject(job, 1);
            else TerminateProcess(process.hProcess, 1);
        }
    if (job) CloseHandle(job);
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return exitCode == 0;
}

std::wstring QuoteCommandArgument(const std::wstring& value)
{
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t character : value)
    {
        if (character == L'\\')
        {
            ++slashes;
            continue;
        }
        if (character == L'\"')
            result.append(slashes * 2u + 1u, L'\\');
        else
            result.append(slashes, L'\\');
        slashes = 0;
        result.push_back(character);
    }
    result.append(slashes * 2u, L'\\');
    result.push_back(L'\"');
    return result;
}

struct VideoExportRequest
{
    std::string projectFile;
    std::string scene;
    std::string output;
    std::string format;
    std::string codec;
    std::string preset;
    std::string ffmpeg;
    uint32_t width = 1920;
    uint32_t height = 1080;
    uint32_t fps = 60;
    uint32_t physicsFps = 120;
    uint32_t maximumPhysicsSubsteps = 8;
    uint32_t physicsSolverIterations = 10;
    uint32_t encoderQuality = 75;
    uint32_t renderQuality = 1;
    uint32_t msaaSamples = 1;
    uint32_t exportQuality = 0;
    uint32_t toneMapping = 1;
    float exposure = 1.f;
    bool hdrOutput = false;
    uint32_t hdrPrecision = 16;
    uint32_t samplesPerFrame = 1;
    float shutter = 0.5f;
    bool subframeSampling = true;
    bool simulationCache = false;
    float duration = 0.f;
    float timeout = 120.f;
};

std::pair<bool, std::string> BuildAndRunVideoExport(
    const VideoExportRequest& request)
{
    try
    {
        const fs::path projectPath = fs::weakly_canonical(request.projectFile);
        const fs::path projectRoot = projectPath.parent_path();
        const fs::path buildDirectory = projectRoot / "build" / "VideoExport";
        const fs::path logFile = projectRoot / "video-export.log";
        std::ofstream(logFile, std::ios::trunc)
            << "Building video exporter for " << projectPath.string() << '\n';
        const std::wstring configure = L"cmake -S " +
            QuoteCommandArgument(projectRoot.wstring()) + L" -B " +
            QuoteCommandArgument(buildDirectory.wstring()) +
            L" -G \"Visual Studio 17 2022\" -A x64";
        if (!RunExportCommand(configure, projectRoot, logFile))
            return { false, "Video-export configuration failed. See " +
                logFile.string() };
        const std::wstring build = L"cmake --build " +
            QuoteCommandArgument(buildDirectory.wstring()) +
            L" --config Release --target VideoExporter --parallel";
        if (!RunExportCommand(build, projectRoot, logFile))
            return { false, "Video-export build failed. See " + logFile.string() };

        fs::path executable = buildDirectory / "Engine" / "Release" /
            "VideoExporter.exe";
        if (!fs::is_regular_file(executable))
            executable = buildDirectory / "Release" / "VideoExporter.exe";
        if (!fs::is_regular_file(executable))
            return { false, "VideoExporter.exe was not produced. See " +
                logFile.string() };
        fs::path output = fs::path(request.output);
        if (output.is_relative())
            output = projectRoot / output;
        const bool imageSequence = request.format == "png" || request.format == "exr";
        if (imageSequence)
        {
            output.replace_extension();
            fs::create_directories(output);
        }
        else
        {
            output.replace_extension(request.format);
            fs::create_directories(output.parent_path());
        }

        std::wostringstream command;
        command << QuoteCommandArgument(executable.wstring())
            << L" --project " << QuoteCommandArgument(projectPath.wstring())
            << L" --scene " << QuoteCommandArgument(fs::path(request.scene).wstring())
            << L" --output " << QuoteCommandArgument(output.wstring())
            << L" --format " << QuoteCommandArgument(fs::path(request.format).wstring())
            << L" --preset " << QuoteCommandArgument(fs::path(request.preset).wstring())
            << L" --ffmpeg " << QuoteCommandArgument(fs::path(request.ffmpeg).wstring())
            << L" --width " << request.width
            << L" --height " << request.height
            << L" --fps " << request.fps
            << L" --physics-fps " << request.physicsFps
            << L" --max-physics-substeps " << request.maximumPhysicsSubsteps
            << L" --physics-solver-iterations " << request.physicsSolverIterations
            << L" --encoder-quality " << request.encoderQuality
            << L" --render-quality " << request.renderQuality
            << L" --msaa " << request.msaaSamples
            << L" --export-quality " << request.exportQuality
            << L" --export-exposure " << request.exposure
            << L" --export-tone-map " << request.toneMapping
            << L" --samples-per-frame " << request.samplesPerFrame
            << L" --subframe-sampling " << (request.subframeSampling ? 1 : 0)
            << L" --shutter " << request.shutter
            << L" --duration " << request.duration
            << L" --timeout " << request.timeout;
        if (request.simulationCache)
            command << L" --simulation-cache";
        if (request.hdrOutput)
            command << L" --hdr-precision " << request.hdrPrecision;
        if (!request.codec.empty())
            command << L" --codec " << QuoteCommandArgument(
                fs::path(request.codec).wstring());
        if (!RunExportCommand(command.str(), projectRoot, logFile))
            return { false, "Video rendering failed. See " + logFile.string() };
        return { true, "Video ready: " + output.string() };
    }
    catch (const std::exception& error)
    {
        return { false, std::string("Video export failed: ") + error.what() };
    }
}

void CopyRuntimeAssets(const fs::path& source, const fs::path& destination)
{
    for (const auto& entry : fs::recursive_directory_iterator(source))
    {
        const fs::path relative = fs::relative(entry.path(), source);
        const fs::path output = destination / relative;
        if (entry.is_directory())
        {
            fs::create_directories(output);
            continue;
        }
        if (!entry.is_regular_file())
            continue;

        std::string extension = entry.path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
        if (extension == ".cpp" || extension == ".c" || extension == ".h" ||
            extension == ".hpp" || extension == ".inl")
            continue;
        fs::create_directories(output.parent_path());
        fs::copy_file(entry.path(), output, fs::copy_options::overwrite_existing);
    }
}

void MakePackagedProjectPortable(const fs::path& projectFile)
{
    pugi::xml_document document;
    if (!document.load_file(projectFile.c_str()))
        throw std::runtime_error("Could not update the packaged project settings");
    const auto project = document.child("Project");
    for (auto group : project.children("PropertyGroup"))
    {
        if (auto engine = group.child("EngineDirectory"))
            engine.text().set(".");
        if (auto shaders = group.child("ShadersDirectory"))
            shaders.text().set("Engine/Shaders/");
        if (auto build = group.child("BuildDirectory"))
            build.text().set("");
        group.remove_child("Libraries"); // may name a folder of this PC
    }
    if (!document.save_file(projectFile.c_str(), "  "))
        throw std::runtime_error("Could not save the packaged project settings");
}

std::pair<bool, std::string> BuildPortableExport(const std::string& projectFile,
    const std::shared_ptr<std::atomic<float>>& progress,
    const std::shared_ptr<std::atomic<int>>& stage)
{
    try
    {
        const fs::path projectPath = fs::weakly_canonical(projectFile);
        const fs::path projectRoot = projectPath.parent_path();
        const fs::path buildDirectory = projectRoot / "build" / "Export";
        const fs::path exportDirectory = projectRoot / "Export";
        const fs::path logFile = projectRoot / "export-build.log";
        std::ofstream(logFile, std::ios::trunc)
            << "Building portable export for " << projectPath.string() << '\n';

        stage->store(ExportConfiguring);
        progress->store(0.10f);
        const bool hasPresets = fs::is_regular_file(projectRoot / "CMakePresets.json");
        const std::wstring configure = hasPresets
            ? L"cmake --preset export"
            : L"cmake -S \"" + projectRoot.wstring() + L"\" -B \"" +
                buildDirectory.wstring() +
                L"\" -G \"Visual Studio 17 2022\" -A x64 -DENGINE_PORTABLE_EXPORT=ON";
        if (!RunExportCommand(configure, projectRoot, logFile))
            return { false, "Export configuration failed. See " + logFile.string() };

        stage->store(ExportBuilding);
        progress->store(0.35f);
        const std::wstring build = hasPresets
            ? L"cmake --build --preset export --target Game --parallel"
            : L"cmake --build \"" + buildDirectory.wstring() +
                L"\" --config Release --target Game --parallel";
        if (!RunExportCommand(build, projectRoot, logFile))
            return { false, "Export build failed. See " + logFile.string() };

        const fs::path gameExecutable = buildDirectory / "Release" / "Game.exe";
        if (!fs::is_regular_file(gameExecutable))
            return { false, "Game.exe was not produced. See " + logFile.string() };

        if (exportCancelled && *exportCancelled) return { false, "The export was stopped." };
        stage->store(ExportPackaging);
        progress->store(0.82f);
        std::error_code error;
        fs::remove_all(exportDirectory, error);
        if (error)
            return { false, "Could not replace the Export folder: " + error.message() };
        fs::create_directories(exportDirectory / "Engine");

        const std::string gameName = projectPath.stem().string();
        fs::copy_file(gameExecutable, exportDirectory / (gameName + ".exe"),
            fs::copy_options::overwrite_existing);
        const fs::path packagedProject = exportDirectory / projectPath.filename();
        fs::copy_file(projectPath, packagedProject,
            fs::copy_options::overwrite_existing);
        MakePackagedProjectPortable(packagedProject);
        CopyRuntimeAssets(projectRoot / "Assets", exportDirectory / "Assets");
        fs::copy(fs::path(ENGINE_SHADERS_PATH), exportDirectory / "Engine" / "Shaders",
            fs::copy_options::recursive | fs::copy_options::overwrite_existing);

        const fs::path vulkanShaders = buildDirectory / "VulkanShaders";
        if (fs::is_directory(vulkanShaders))
            fs::copy(vulkanShaders, exportDirectory / "VulkanShaders",
                fs::copy_options::recursive | fs::copy_options::overwrite_existing);

        std::ofstream(exportDirectory / "README.txt", std::ios::trunc)
            << "Run " << gameName << ".exe from this folder.\n";
        progress->store(1.f);
        return { true, "Portable export ready: " + exportDirectory.string() };
    }
    catch (const std::exception& error)
    {
        return { false, std::string("Export failed: ") + error.what() };
    }
}

bool DrawRendererCombo(IEditorUi& ui, const char* label, std::string& selectedApi)
{
    const auto options = ::Engine::Renderers::RendererFactory::GetRendererOptions();
    std::vector<std::string> labels;
    std::vector<const char*> items;
    int selected = 0;
    for (size_t i = 0; i < options.size(); ++i)
    {
        labels.push_back(options[i].name + (options[i].available ? "" : " (Unavailable)"));
        if (selectedApi == options[i].name) selected = static_cast<int>(i);
    }
    for (auto& item : labels) items.push_back(item.c_str());
    if (!ui.Combo(label, &selected, items.data(), static_cast<int>(items.size()))) return false;
    if (selected < 0 || selected >= static_cast<int>(options.size()) || !options[selected].available) return false;
    selectedApi = options[selected].name;
    return true;
}

// Writes GameVsync and the GraphicsProfile node (read in ProjectLoader.cpp).
void WriteGraphicsSettings(pugi::xml_node prop, const Engine::Model::ProjectSettings& settings)
{
    auto vsync = prop.child("GameVsync");
    if (!vsync) vsync = prop.append_child("GameVsync");
    vsync.text().set(settings.gameVsync);
    auto pipelined = prop.child("GamePipelinedFrame");
    if (!pipelined) pipelined = prop.append_child("GamePipelinedFrame");
    pipelined.text().set(settings.gamePipelinedFrame);
    auto node = prop.child("GraphicsProfile");
    if (!node) node = prop.append_child("GraphicsProfile");
    node.remove_attributes();
    const auto& profile = settings.graphicsProfile;
    node.append_attribute("Profile").set_value(profile.profile);
    node.append_attribute("CustomAnisotropy").set_value(profile.customAnisotropy);
    auto custom = profile.custom;
    const auto channels = Engine::Model::GraphicsQualitySettings::Channels(custom);
    for (size_t i = 0; i < channels.size(); ++i)
    {
        const std::string key = std::string("Custom_") +
            Engine::Model::GraphicsQualitySettings::Keys[i];
        node.append_attribute(key.c_str()).set_value(*channels[i]);
    }
}
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
void PreferencesView::Init(const Engine::Model::ProjectSettings& settings, const std::string& projFilePath)
{
    m_settings = settings;
    m_projFilePath = projFilePath;
    m_codeEditors = DetectCodeEditors();
    EditorKeyBindings::Get().Initialize(projFilePath);

    std::string discoveryMessage;
    Gui::RefreshThemes(&discoveryMessage);
    const auto& themes = Gui::Themes();
    if (!themes.empty())
    {
        if (std::find(themes.begin(), themes.end(), m_settings.editorTheme) == themes.end())
        {
            const std::string missingTheme = m_settings.editorTheme;
            m_settings.editorTheme = themes.front();
            discoveryMessage = "Theme '" + missingTheme + "' was not found; using '" +
                m_settings.editorTheme + "'." +
                (discoveryMessage.empty() ? "" : " " + discoveryMessage);
        }
        std::string applyError;
        m_themeStatusSucceeded = Gui::ApplyTheme(m_settings.editorTheme, &applyError);
        m_themeStatus = m_themeStatusSucceeded ? discoveryMessage : applyError;
    }
    else
    {
        m_themeStatusSucceeded = false;
        m_themeStatus = discoveryMessage.empty() ? "No valid themes were found." : discoveryMessage;
    }

    // Initialize string buffers
    strncpy_s(m_projectNameBuf, m_settings.name.c_str(), sizeof(m_projectNameBuf) - 1);
    strncpy_s(m_assetsPathBuf, m_settings.assetsDirectory.c_str(), sizeof(m_assetsPathBuf) - 1);
    strncpy_s(m_defaultSceneBuf, m_settings.defaultScene.c_str(), sizeof(m_defaultSceneBuf) - 1);
    strncpy_s(m_librariesBuf, m_settings.libraries.c_str(), _TRUNCATE);
    strncpy_s(m_videoSceneBuf, m_settings.defaultScene.c_str(),
        sizeof(m_videoSceneBuf) - 1);
    m_videoWidth = m_settings.gameWindowWidth ? m_settings.gameWindowWidth : 1920u;
    m_videoHeight = m_settings.gameWindowHeight ? m_settings.gameWindowHeight : 1080u;
    m_videoFps = m_settings.targetFramerate ? m_settings.targetFramerate : 60u;
}

bool PreferencesView::ApplySettings(Engine::Model::ProjectSettings settings, std::string& error)
{
    if (settings.editorTheme != m_settings.editorTheme)
    {
        const auto& themes = Gui::Themes();
        if (std::find(themes.begin(), themes.end(), settings.editorTheme) == themes.end())
        {
            error = "There is no editor theme '" + settings.editorTheme + "'.";
            return false;
        }
        if (!Gui::ApplyTheme(settings.editorTheme, &error)) return false;
    }
    m_settings = std::move(settings);
    strncpy_s(m_projectNameBuf, m_settings.name.c_str(), _TRUNCATE);
    strncpy_s(m_assetsPathBuf, m_settings.assetsDirectory.c_str(), _TRUNCATE);
    strncpy_s(m_defaultSceneBuf, m_settings.defaultScene.c_str(), _TRUNCATE);
    strncpy_s(m_librariesBuf, m_settings.libraries.c_str(), _TRUNCATE);
    NotifyChanged();
    return true;
}

// The fields of the Export tab's video section, by name.
template<typename Visitor>
void PreferencesView::VisitExportSettings(Visitor&& visit)
{
    visit("scene", m_videoSceneBuf);
    visit("output", m_videoOutputBuf);
    visit("format", m_videoFormat);
    visit("codec", m_videoCodecBuf);
    visit("encoderPreset", m_videoPresetBuf);
    visit("ffmpeg", m_videoFfmpegBuf);
    visit("width", m_videoWidth);
    visit("height", m_videoHeight);
    visit("framesPerSecond", m_videoFps);
    visit("physicsStepsPerSecond", m_videoPhysicsFps);
    visit("maximumPhysicsSubsteps", m_videoMaximumPhysicsSubsteps);
    visit("physicsSolverIterations", m_videoPhysicsSolverIterations);
    visit("encoderQuality", m_videoEncoderQuality);
    visit("renderScale", m_videoRenderQuality);
    visit("msaaSamples", m_videoMsaaSamples);
    visit("exportQuality", m_videoExportQuality);
    visit("toneMapping", m_videoToneMapping);
    visit("exposure", m_videoExposure);
    visit("hdrOutput", m_videoHdrOutput);
    visit("hdrPrecision", m_videoHdrPrecision);
    visit("samplesPerFrame", m_videoSamplesPerFrame);
    visit("subframeSampling", m_videoSubframeSampling);
    visit("simulationCache", m_videoSimulationCache);
    visit("shutter", m_videoShutter);
    visit("duration", m_videoDuration);
    visit("timeout", m_videoTimeout);
}

Engine::Serialization::JsonValue PreferencesView::GetExportSettings()
{
    using Engine::Serialization::JsonValue;
    JsonValue result = JsonValue::MakeObject();
    VisitExportSettings([&](const char* name, auto& field)
    {
        using Field = std::remove_reference_t<decltype(field)>;
        if constexpr (std::is_array_v<Field>) result.Set(name, JsonValue(static_cast<const char*>(field)));
        else if constexpr (std::is_same_v<Field, uint32_t>) result.Set(name, JsonValue(static_cast<double>(field)));
        else result.Set(name, JsonValue(field));
    });
    return result;
}

void PreferencesView::SetExportSettings(const Engine::Serialization::JsonValue& values)
{
    VisitExportSettings([&](const char* name, auto& field)
    {
        using Field = std::remove_reference_t<decltype(field)>;
        if (!values.Has(name)) return;
        const auto& value = values[name];
        if constexpr (std::is_array_v<Field>) strncpy_s(field, value.AsString().c_str(), _TRUNCATE);
        else if constexpr (std::is_same_v<Field, bool>) field = value.AsBool();
        else if constexpr (std::is_same_v<Field, float>) field = value.AsFloat();
        else if constexpr (std::is_same_v<Field, uint32_t>)
            field = static_cast<uint32_t>(std::clamp(value.AsDouble(), 0., 4294967295.));
        else field = value.AsInt();
    });
    m_videoFormat = std::clamp(m_videoFormat, 0, 4);
}

// ---------------------------------------------------------------------------
// DrawWindow
// ---------------------------------------------------------------------------
void PreferencesView::DrawWindow(IEditorUi& ui, bool& isOpen)
{
    if (!isOpen) return;
    UpdateExports();
    bool keybindTabVisible = false;

    ui.SetNextWindowRect(100, 50, 600, 700);
    
    if (ui.BeginWindow("Project Preferences", &isOpen))
    {
        if (ui.BeginTabBar("PreferencesTabs"))
        {
            if (ui.BeginTab("General"))
            {
                DrawMetadataSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Paths"))
            {
                DrawPathsSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Rendering"))
            {
                DrawRenderingSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Effects"))
            {
                DrawEffectsSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Layers"))
            {
                DrawLayersSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Video Profiles"))
            {
                DrawVideoProfilesSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Game"))
            {
                DrawAspectRatioSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Editor"))
            {
                DrawEditorSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Keybinds"))
            {
                keybindTabVisible = true;
                DrawKeybindsSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Debug"))
            {
                DrawDiagnosticsSection(ui);
                ui.EndTab();
            }

            if (ui.BeginTab("Export"))
            {
                DrawExportSection(ui);
                ui.EndTab();
            }

            ui.EndTabBar();
        }

        ui.Separator();
        if (m_projFilePath.empty())
        {
            ui.DisabledLabel("Engine Sandbox settings are temporary and are not saved to a project file.");
            ui.BeginDisabled();
        }
        if (ui.Button("Save Project Settings"))
        {
            m_lastSaveSucceeded = SaveSettings();
            m_saveStatus = m_lastSaveSucceeded ? "Project settings saved." : "Failed to save project settings.";
        }
        if (m_projFilePath.empty())
            ui.EndDisabled();
        if (!m_saveStatus.empty())
        {
            ui.SameLine();
            ui.ColoredLabel(m_saveStatus.c_str(), m_lastSaveSucceeded ? EditorUiColor{.35f,.85f,.45f,1} : EditorUiColor{1,.35f,.35f,1});
        }
    }

    ui.EndWindow();
    if (!isOpen || !keybindTabVisible)
        ui.CancelKeyBindingCapture();
}

void PreferencesView::DrawKeybindsSection(IEditorUi& ui)
{
    EditorKeyBindings& keybinds = EditorKeyBindings::Get();
    ui.Label("Editor Controls");
    ui.DisabledLabel("Click a binding, then press a keyboard key, mouse button, or scroll the wheel. Escape cancels; Delete or Backspace clears the slot.");
    ui.Spacing();

    const std::size_t bindingColumns = keybinds.BindingColumnCount();
    std::size_t deleteColumn = std::numeric_limits<std::size_t>::max();
    bool addColumn = false;
    if (ui.BeginTable("EditorKeybinds", static_cast<int>(bindingColumns + 3)))
    {
        ui.TableSetupColumn("Category");
        ui.TableSetupColumn("Action");
        for (std::size_t slot = 0; slot < bindingColumns; ++slot)
        {
            const std::string setupId = "Binding " + std::to_string(slot + 1);
            ui.TableSetupColumn(setupId.c_str());
        }
        ui.TableSetupCompactColumn("+");
        ui.TableNextRow();
        ui.TableNextColumn(); ui.Label("Category");
        ui.TableNextColumn(); ui.Label("Action");
        for (std::size_t slot = 0; slot < bindingColumns; ++slot)
        {
            ui.TableNextColumn();
            const std::string label = slot == 0 ? "Primary" :
                (slot == 1 ? "Secondary" : "Binding " + std::to_string(slot + 1));
            const std::string id = "binding-column-" + std::to_string(slot);
            if (ui.BindingColumnHeader(id.c_str(), label.c_str(), bindingColumns > 1))
                deleteColumn = slot;
        }
        ui.TableNextColumn();
        addColumn = ui.AddBindingColumnHeader("add-binding-column");
        for (auto& entry : keybinds.Entries())
        {
            ui.TableNextRow();
            ui.TableNextColumn(); ui.Label(entry.category);
            ui.TableNextColumn(); ui.Label(entry.label);
            for (std::size_t slot = 0; slot < entry.bindings.size(); ++slot)
            {
                ui.TableNextColumn();
                EditorKeyBinding& binding = entry.bindings[slot];
                const std::string display = keybinds.BindingLabel(binding);
                const std::string id = std::string(entry.id) + ".binding." +
                    std::to_string(slot);
                if (ui.KeyBindingInput(id.c_str(), display.c_str(), &binding.key,
                    &binding.control, &binding.shift, &binding.alt))
                {
                    m_keybindStatus.clear();
                    NotifyChanged();
                }
            }
            ui.TableNextColumn();
        }
        ui.EndTable();
    }
    if (deleteColumn != std::numeric_limits<std::size_t>::max() &&
        keybinds.RemoveBindingColumn(deleteColumn))
    {
        ui.CancelKeyBindingCapture();
        m_keybindStatus.clear();
        NotifyChanged();
    }
    else if (addColumn)
    {
        keybinds.AddBindingColumn();
        m_keybindStatus.clear();
        NotifyChanged();
    }

    ui.Spacing();
    if (ui.Button("Save Keybinds", 150.f, 30.f))
    {
        m_keybindStatusSucceeded = keybinds.Save();
        m_keybindStatus = m_keybindStatusSucceeded
            ? "Keybinds saved." : keybinds.LastError();
    }
    ui.SameLine();
    if (ui.Button("Reset Keybinds", 150.f, 30.f))
    {
        m_keybindStatusSucceeded = keybinds.ResetToDefaults() && keybinds.Save();
        m_keybindStatus = m_keybindStatusSucceeded
            ? "Default keybinds restored and saved." : keybinds.LastError();
        NotifyChanged();
    }
    if (!m_keybindStatus.empty())
    {
        ui.Spacing();
        ui.ColoredLabel(m_keybindStatus.c_str(), m_keybindStatusSucceeded
            ? EditorUiColor{.35f,.85f,.45f,1.f}
            : EditorUiColor{1.f,.35f,.35f,1.f});
    }
    ui.DisabledLabel(("Defaults: " + keybinds.DefaultPath()).c_str());
    ui.DisabledLabel(("User bindings: " + keybinds.UserPath()).c_str());
}

void PreferencesView::DrawDiagnosticsSection(IEditorUi& ui)
{
    ui.Label("Editor Diagnostics");
    ui.Separator();
    if (ui.Checkbox("Log hierarchy interactions", &m_settings.debugHierarchyInteractions))
        NotifyChanged();
    ui.Tooltip("Logs hierarchy selection, dragging, target zones, drops, moves, and cancellations to Console.");
}

void PreferencesView::DrawEditorSection(IEditorUi& ui)
{
    ui.Label("Code Editor");
    ui.Separator();
    std::vector<const char*> editorNames { "None" };
    int selectedEditor = 0;
    for (size_t index = 0; index < m_codeEditors.size(); ++index)
    {
        editorNames.push_back(m_codeEditors[index].name.c_str());
        if (m_settings.codeEditor == m_codeEditors[index].id)
            selectedEditor = static_cast<int>(index + 1);
    }
    if (ui.Combo("Code Editor", &selectedEditor, editorNames.data(),
        static_cast<int>(editorNames.size())))
    {
        m_settings.codeEditor = selectedEditor == 0 ? "None"
            : m_codeEditors[selectedEditor - 1].id;
        NotifyChanged();
    }
    ui.SameLine();
    if (ui.Button("Rescan Editors"))
        m_codeEditors = DetectCodeEditors();
    ui.Tooltip("Finds installed code editors again.");
    if (m_settings.codeEditor != "None" && selectedEditor == 0)
    {
        ui.DisabledLabel("Selected editor is unavailable. Choose another editor or None.");
        if (ui.Button("Use None"))
        {
            m_settings.codeEditor = "None";
            NotifyChanged();
        }
    }
    ui.Spacing();

    ui.Label("Performance");
    ui.Separator();
    if (ui.InputUInt("Editor Max FPS", &m_settings.editorMaxFps))
        NotifyChanged();
    ui.Tooltip("0 means unlimited. Applies to the editor window, including its Game view.");
    ui.Spacing();
    ui.Label("Commands");
    ui.Separator();
    if (ui.Checkbox("Allow commands from the terminal", &m_settings.commandAccess))
        NotifyChanged();
    ui.Tooltip("Lets the 'engine' program control this editor. Only for your Windows user, on this computer.");
    if (ui.Checkbox("Show where commands use the mouse", &m_settings.commandPointer))
        NotifyChanged();
    ui.Tooltip("A red dot marks a command's clicks and drags. Your own cursor does not move; captures do not show it.");
    ui.Spacing();
    ui.Label("Appearance");
    ui.Separator();
    {
        std::vector<const char*> packages;
        int selectedPackage = 0;
        const EditorUiPackage* current = FindEditorUiPackage(m_settings.editorUi);
        for (const EditorUiPackage& package : EditorUiPackages())
        {
            if (&package == current) selectedPackage = static_cast<int>(packages.size());
            packages.push_back(package.label);
        }
        if (packages.size() > 1)        // nothing to choose otherwise
        {
            if (ui.Combo("Editor UI", &selectedPackage, packages.data(), static_cast<int>(packages.size())))
            {
                m_settings.editorUi = EditorUiPackages()[selectedPackage].name;
                NotifyChanged();
            }
            ui.Tooltip("What draws the editor's windows. Takes effect after saving and restarting the editor.");
        }
        const EditorUiPackage* running = RunningEditorUiPackage();
        if (running && !packages.empty() && running != &EditorUiPackages()[selectedPackage])
            ui.DisabledLabel((std::string("Running now: ") + running->label).c_str());
        static constexpr const char* Sizes[] = { "75 %", "100 %", "125 %", "150 %", "175 %", "200 %" };
        int selectedSize = std::clamp(static_cast<int>(std::lround(m_settings.editorUiScale * 4.f)) - 3, 0, 5);
        ui.BeginDisabled(running && !running->scales);
        if (ui.Combo("Editor UI Size", &selectedSize, Sizes, 6))
        {
            m_settings.editorUiScale = static_cast<float>(selectedSize + 3) * .25f;
            NotifyChanged();
        }
        ui.EndDisabled();
        ui.Tooltip("On top of the display scaling set in Windows.");
    }
    const auto& themes = Gui::Themes();
    std::vector<const char*> themeItems;
    themeItems.reserve(themes.size());
    int selectedTheme = 0;
    for (size_t index = 0; index < themes.size(); ++index)
    {
        themeItems.push_back(themes[index].c_str());
        if (themes[index] == m_settings.editorTheme)
            selectedTheme = static_cast<int>(index);
    }
    ui.BeginDisabled(themeItems.empty());
    if (!themeItems.empty() && ui.Combo("Editor Theme", &selectedTheme,
        themeItems.data(), static_cast<int>(themeItems.size())))
    {
        std::string applyError;
        m_themeStatusSucceeded = Gui::ApplyTheme(themes[selectedTheme], &applyError);
        if (m_themeStatusSucceeded)
        {
            m_settings.editorTheme = themes[selectedTheme];
            m_themeStatus = "Applied " + m_settings.editorTheme + ".";
            NotifyChanged();
        }
        else
            m_themeStatus = applyError;
    }
    ui.EndDisabled();
    const std::string themeDirectory = Gui::ThemeDirectory();
    if (!themeDirectory.empty()) ui.SameLine();
    if (!themeDirectory.empty() && ui.Button("Rescan Themes"))
    {
        std::string scanMessage;
        const bool foundThemes = Gui::RefreshThemes(&scanMessage);
        const auto& refreshed = Gui::Themes();
        if (foundThemes && !refreshed.empty())
        {
            if (std::find(refreshed.begin(), refreshed.end(), m_settings.editorTheme) == refreshed.end())
                m_settings.editorTheme = refreshed.front();
            std::string applyError;
            m_themeStatusSucceeded = Gui::ApplyTheme(m_settings.editorTheme, &applyError);
            m_themeStatus = m_themeStatusSucceeded
                ? (scanMessage.empty() ? "Theme list refreshed." : scanMessage)
                : applyError;
            if (m_themeStatusSucceeded) NotifyChanged();
        }
        else
        {
            m_themeStatusSucceeded = false;
            m_themeStatus = scanMessage.empty() ? "No valid themes were found." : scanMessage;
        }
    }
    if (!themeDirectory.empty())
    {
        ui.Tooltip("Reads the theme files in the directory below again.");
        ui.DisabledLabel(("Directory: " + themeDirectory).c_str());
    }
    if (!m_themeStatus.empty())
        ui.ColoredLabel(m_themeStatus.c_str(), m_themeStatusSucceeded
            ? EditorUiColor{.35f,.85f,.45f,1.f}
            : EditorUiColor{1.f,.55f,.30f,1.f});
    DrawThemeEditor(ui);
    ui.Spacing();

    ui.Label("Undo History");
    ui.Separator();
    if (ui.InputUInt("Action Limit", &m_settings.editorHistoryLimit))
    {
        m_settings.editorHistoryLimit =
            std::min<uint32_t>(m_settings.editorHistoryLimit, 1000u);
        NotifyChanged();
    }
    ui.Tooltip("Maximum undo and redo snapshots kept in memory. Set to 0 to disable history.");
}

void PreferencesView::DrawExportSection(IEditorUi& ui)
{
    ui.Label("Portable Game Export");
    ui.Separator();
    ui.Label("Builds a Release game and packages its executable, project settings, assets, and shaders into the project's Export folder.");
    ui.Spacing();
    if (!m_projFilePath.empty())
    { std::string output = "Output: " + (std::filesystem::path(m_projFilePath).parent_path() / "Export").string(); ui.DisabledLabel(output.c_str()); }
    else
        ui.DisabledLabel("Portable export requires a project file.");

    ui.Spacing();
    ui.BeginDisabled(m_exporting || m_projFilePath.empty());
    if (ui.Button("Build Portable Export", 190.f, 34.f))
        StartPortableExport();
    ui.EndDisabled();

    if (m_exporting)
    {
        ui.Spacing();
        ui.Label(ExportStageLabel(m_exportStage ? m_exportStage->load() : 0));
        ui.Progress(m_exportProgress ? m_exportProgress->load() : 0.f);
        ui.DisabledLabel("Build details: export-build.log");
    }
    else if (!m_exportStatus.empty())
    {
        ui.Spacing();
        ui.ColoredLabel(m_exportStatus.c_str(), m_exportSucceeded
            ? EditorUiColor{.35f,.85f,.45f,1.f} : EditorUiColor{1.f,.35f,.35f,1.f});
    }


    ui.Spacing();
    ui.Separator();
    ui.Label("Offline Video Export");
    ui.Label("Renders a selected scene and its normal scene transitions at a fixed frame rate. The safety timeout always stops menus and looping scenes.");
    ui.InputText("Starting Scene", m_videoSceneBuf, sizeof(m_videoSceneBuf));
    ui.InputText("Output File / Sequence Directory", m_videoOutputBuf, sizeof(m_videoOutputBuf));
    static const char* formats[] = { "MP4 (H.264)", "WebM (VP9)",
        "MOV (ProRes)", "PNG Sequence", "EXR Sequence" };
    ui.Combo("Output Type", &m_videoFormat, formats, 5);
    ui.InputText("Codec Override", m_videoCodecBuf, sizeof(m_videoCodecBuf));
    ui.InputText("Encoder Preset", m_videoPresetBuf, sizeof(m_videoPresetBuf));
    ui.InputText("FFmpeg", m_videoFfmpegBuf, sizeof(m_videoFfmpegBuf));
    ui.InputUInt("Width", &m_videoWidth);
    ui.InputUInt("Height", &m_videoHeight);
    ui.InputUInt("Frames Per Second", &m_videoFps);
    ui.InputUInt("Physics Steps Per Second", &m_videoPhysicsFps);
    ui.InputUInt("Maximum Physics Substeps", &m_videoMaximumPhysicsSubsteps);
    ui.InputUInt("Physics Solver Iterations", &m_videoPhysicsSolverIterations);
    ui.DisabledLabel("Physics is stepped independently; keep max substeps at least physics rate / output FPS.");
    ui.InputUInt("Encoder Quality (0-100)", &m_videoEncoderQuality);
    ui.InputUInt("Render Scale (1-4x)", &m_videoRenderQuality);
    ui.InputUInt("MSAA Samples (1/2/4/8)", &m_videoMsaaSamples);
    ui.InputUInt("Export Quality (0=Project, 1=Low, 2=Medium, 3=High)",
        &m_videoExportQuality);
    ui.InputUInt("Tone Map (0=None, 1=ACES, 2=Reinhard)",
        &m_videoToneMapping);
    ui.DragFloat("Export Exposure", &m_videoExposure, 0.05f, 0.f, 64.f);
    ui.Checkbox("HDR10 / PQ Output", &m_videoHdrOutput);
    ui.InputUInt("HDR Intermediate Precision (16 or 32)",
        &m_videoHdrPrecision);
    ui.InputUInt("Temporal Samples Per Frame (1-64)",
        &m_videoSamplesPerFrame);
    ui.Checkbox("Subframe Temporal Sampling", &m_videoSubframeSampling);
    ui.Checkbox("Cache / Reuse Simulation Bake", &m_videoSimulationCache);
    ui.DisabledLabel("Fixed-duration only; caches rigid bodies, cloth, and animated meshes. Particle systems and animated camera tracks are not cached.");
    ui.DragFloat("Shutter (fraction of frame)", &m_videoShutter,
        0.01f, 0.01f, 1.f);
    ui.DisabledLabel("Temporal samples are averaged in linear HDR space; subframe simulation adds export time.");
    ui.DragFloat("Duration (0 = Camera Track)", &m_videoDuration,
        0.25f, 0.f, 86400.f);
    ui.DragFloat("Maximum Timeout", &m_videoTimeout,
        1.f, 1.f, 86400.f);
    ui.DisabledLabel("MP4 is broadly compatible; WebM is compact; MOV/ProRes is intended for editing.");
    ui.BeginDisabled(m_videoExporting || m_projFilePath.empty());
    if (ui.Button("Build and Render Video", 190.f, 34.f))
        StartVideoExport();
    ui.EndDisabled();
    if (m_videoExporting)
    {
        ui.Label("Building and rendering video...");
        ui.DisabledLabel("Details: video-export.log");
    }
    else if (!m_videoExportStatus.empty())
    {
        ui.ColoredLabel(m_videoExportStatus.c_str(), m_videoExportSucceeded
            ? EditorUiColor{.35f,.85f,.45f,1.f}
            : EditorUiColor{1.f,.35f,.35f,1.f});
    }
}

void PreferencesView::StartExport(Export kind)
{
    if (kind == Export::Game) StartPortableExport();
    else StartVideoExport();
}

PreferencesView::ExportStatus PreferencesView::GetExportStatus(Export kind) const
{
    ExportStatus status;
    if (kind == Export::Game)
    {
        status.succeeded = m_exportSucceeded;
        if (m_exporting && m_exportProgress) status.fraction = m_exportProgress->load();
        status.message = m_exporting ? ExportStageLabel(m_exportStage ? m_exportStage->load() : 0) : m_exportStatus;
    }
    else
    {
        status.succeeded = m_videoExportSucceeded;
        status.message = m_videoExporting ? "Building and rendering video..." : m_videoExportStatus;
    }
    return status;
}

void PreferencesView::CancelExport(Export kind)
{
    const auto& cancel = kind == Export::Game ? m_exportCancel : m_videoExportCancel;
    if (IsExporting(kind) && cancel) *cancel = true;
}

void PreferencesView::StartPortableExport()
{
    if (m_exporting || m_projFilePath.empty())
        return;
    if (!SaveSettings())
    {
        m_exportSucceeded = false;
        m_exportStatus = "Save the project settings before exporting.";
        return;
    }

    m_exporting = true;
    m_exportSucceeded = false;
    m_exportStatus.clear();
    m_exportProgress = std::make_shared<std::atomic<float>>(0.f);
    m_exportStage = std::make_shared<std::atomic<int>>(ExportConfiguring);
    m_exportCancel = std::make_shared<std::atomic<bool>>(false);
    const std::string projectFile = m_projFilePath;
    const auto progress = m_exportProgress;
    const auto stage = m_exportStage;
    m_exportFuture = std::async(std::launch::async,
        [projectFile, progress, stage, cancel = m_exportCancel]()
        {
            exportCancelled = cancel.get();
            return BuildPortableExport(projectFile, progress, stage);
        });
}

void PreferencesView::UpdatePortableExport()
{
    if (!m_exporting || !m_exportFuture.valid() ||
        m_exportFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    const auto result = m_exportFuture.get();
    m_exporting = false;
    m_exportSucceeded = result.first;
    m_exportStatus = result.second;
}

void PreferencesView::StartVideoExport()
{
    if (m_videoExporting || m_projFilePath.empty())
        return;
    if (m_videoSceneBuf[0] == '\0' || m_videoOutputBuf[0] == '\0')
    {
        m_videoExportSucceeded = false;
        m_videoExportStatus = "Choose a starting scene and output file.";
        return;
    }
    m_videoWidth = std::clamp(m_videoWidth & ~1u, 2u, 7680u);
    m_videoHeight = std::clamp(m_videoHeight & ~1u, 2u, 4320u);
    m_videoFps = std::clamp(m_videoFps, 1u, 240u);
    m_videoPhysicsFps = std::clamp(m_videoPhysicsFps, 1u, 1000u);
    m_videoMaximumPhysicsSubsteps = std::clamp(
        m_videoMaximumPhysicsSubsteps, 1u, 1024u);
    m_videoMaximumPhysicsSubsteps = std::max(
        m_videoMaximumPhysicsSubsteps,
        (m_videoPhysicsFps + m_videoFps - 1u) / m_videoFps);
    m_videoPhysicsSolverIterations = std::clamp(
        m_videoPhysicsSolverIterations, 1u, 256u);
    m_videoEncoderQuality = std::min(m_videoEncoderQuality, 100u);
    m_videoRenderQuality = std::clamp(m_videoRenderQuality, 1u, 4u);
    m_videoMsaaSamples = m_videoMsaaSamples >= 8u ? 8u :
        m_videoMsaaSamples >= 4u ? 4u : m_videoMsaaSamples >= 2u ? 2u : 1u;
    m_videoExportQuality = std::min(m_videoExportQuality, 3u);
    m_videoToneMapping = std::min(m_videoToneMapping, 2u);
    m_videoExposure = std::clamp(m_videoExposure, 0.f, 64.f);
    m_videoHdrPrecision = m_videoHdrPrecision >= 32u ? 32u : 16u;
    m_videoSamplesPerFrame = std::clamp(m_videoSamplesPerFrame, 1u, 64u);
    m_videoShutter = std::clamp(m_videoShutter, 0.01f, 1.f);
    m_videoDuration = std::clamp(m_videoDuration, 0.f, 86400.f);
    m_videoTimeout = std::clamp(m_videoTimeout, 1.f, 86400.f);
    VideoExportRequest request;
    request.projectFile = m_projFilePath;
    request.scene = m_videoSceneBuf;
    request.output = m_videoOutputBuf;
    request.format = m_videoFormat == 1 ? "webm" :
        m_videoFormat == 2 ? "mov" : m_videoFormat == 3 ? "png" :
        m_videoFormat == 4 ? "exr" : "mp4";
    request.codec = m_videoCodecBuf;
    request.preset = m_videoPresetBuf;
    request.ffmpeg = m_videoFfmpegBuf;
    request.width = m_videoWidth;
    request.height = m_videoHeight;
    request.fps = m_videoFps;
    request.physicsFps = m_videoPhysicsFps;
    request.maximumPhysicsSubsteps = m_videoMaximumPhysicsSubsteps;
    request.physicsSolverIterations = m_videoPhysicsSolverIterations;
    request.encoderQuality = m_videoEncoderQuality;
    request.renderQuality = m_videoRenderQuality;
    request.msaaSamples = m_videoMsaaSamples;
    request.exportQuality = m_videoExportQuality;
    request.toneMapping = m_videoToneMapping;
    request.exposure = m_videoExposure;
    request.hdrOutput = m_videoHdrOutput && m_videoFormat != 3;
    request.hdrPrecision = m_videoHdrPrecision;
    request.samplesPerFrame = m_videoSamplesPerFrame;
    request.subframeSampling = m_videoSubframeSampling;
    request.simulationCache = m_videoSimulationCache;
    request.shutter = m_videoShutter;
    request.duration = m_videoDuration;
    request.timeout = m_videoTimeout;
    m_videoExporting = true;
    m_videoExportSucceeded = false;
    m_videoExportStatus.clear();
    m_videoExportCancel = std::make_shared<std::atomic<bool>>(false);
    m_videoExportFuture = std::async(std::launch::async,
        [request, cancel = m_videoExportCancel]()
        {
            exportCancelled = cancel.get();
            return BuildAndRunVideoExport(request);
        });
}

void PreferencesView::UpdateVideoExport()
{
    if (!m_videoExporting || !m_videoExportFuture.valid() ||
        m_videoExportFuture.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready)
        return;
    const auto result = m_videoExportFuture.get();
    m_videoExporting = false;
    m_videoExportSucceeded = result.first;
    m_videoExportStatus = result.second;
}

// ---------------------------------------------------------------------------
// DrawMetadataSection
// ---------------------------------------------------------------------------
void PreferencesView::DrawMetadataSection(IEditorUi& ui)
{
    ui.Label("Project Information");
    ui.Separator();

    if (ui.InputText("##projectName", m_projectNameBuf, sizeof(m_projectNameBuf)))
    {
        m_settings.name = m_projectNameBuf;
        NotifyChanged();
    }
    ui.SameLine(); ui.DisabledLabel("Project Name");

    ui.ValueLabel("Version", m_settings.version.c_str());
    ui.ValueLabel("Description", m_settings.description.c_str());
}

// ---------------------------------------------------------------------------
// DrawPathsSection
// ---------------------------------------------------------------------------
void PreferencesView::DrawPathsSection(IEditorUi& ui)
{
    ui.Label("Project Paths"); ui.Separator();

    if (ui.InputText("##assetsPath", m_assetsPathBuf, sizeof(m_assetsPathBuf)))
    {
        m_settings.assetsDirectory = m_assetsPathBuf;
        NotifyChanged();
    }
    ui.SameLine(); ui.DisabledLabel("Assets Directory");

    ui.ValueLabel("Scene Directory", m_settings.sceneDirectory.c_str());
    ui.ValueLabel("Scripts Directory", m_settings.scriptsDirectory.c_str());
    ui.ValueLabel("Shaders Directory", m_settings.shadersDirectory.c_str());

    if (ui.InputText("##defaultScene", m_defaultSceneBuf, sizeof(m_defaultSceneBuf)))
    {
        m_settings.defaultScene = m_defaultSceneBuf;
        NotifyChanged();
    }
    ui.SameLine(); ui.DisabledLabel("Default Scene");

    ui.Separator();
    ui.Label("Project Libraries");
    if (m_projFilePath.empty())
    {
        ui.DisabledLabel("The engine's own downloads, which projects share.");
        return;
    }
    const char* sources[] = { "Shared with the engine", "This project's own copy", "Another folder" };
    const bool shared = m_settings.libraries.empty() || m_settings.libraries == "Engine";
    int source = shared ? 0 : m_settings.libraries == "Project" ? 1 : 2;
    if (ui.Combo("Libraries", &source, sources, 3))
    {
        m_settings.libraries = source == 0 ? "Engine" : source == 1 ? "Project" : "../EngineProject-Libraries";
        strncpy_s(m_librariesBuf, m_settings.libraries.c_str(), _TRUNCATE);
        NotifyChanged();
    }
    ui.Tooltip("Where the build takes the source code of the third-party libraries (physics, importers, audio...) from.");
    if (source == 2)
    {
        if (ui.InputText("##librariesFolder", m_librariesBuf, sizeof(m_librariesBuf)) && m_librariesBuf[0])
        {
            m_settings.libraries = m_librariesBuf;
            NotifyChanged();
        }
        ui.SameLine(); ui.DisabledLabel("Libraries Folder");
        ui.DisabledLabel("Absolute, or relative to the project. Missing libraries are downloaded into it.");
    }
    ui.DisabledLabel("After saving, the next build uses them and compiles the libraries and engine again.");
}

// ---------------------------------------------------------------------------
// DrawRenderingSection
// ---------------------------------------------------------------------------
void PreferencesView::DrawRenderingSection(IEditorUi& ui)
{
    ui.Label("Rendering Settings"); ui.Separator();

    if (DrawRendererCombo(ui, "Editor Rendering API", m_settings.editorRenderingAPI))
        NotifyChanged();
    ui.Tooltip("Changing the editor renderer takes effect after restarting the editor.");

    if (DrawRendererCombo(ui, "Game Rendering API", m_settings.gameRenderingAPI))
        NotifyChanged();

    const std::vector<std::string> graphicsDevices =
        ::Engine::Renderers::RendererFactory::GetGraphicsDevices();
    std::vector<const char*> graphicsDeviceLabels;
    graphicsDeviceLabels.reserve(graphicsDevices.size());
    int selectedGraphicsDevice = 0;
    bool selectedGraphicsDeviceAvailable = m_settings.graphicsDevice.empty() ||
        m_settings.graphicsDevice == "Auto";
    for (size_t index = 0; index < graphicsDevices.size(); ++index)
    {
        graphicsDeviceLabels.push_back(graphicsDevices[index].c_str());
        if (graphicsDevices[index] == m_settings.graphicsDevice)
        {
            selectedGraphicsDevice = static_cast<int>(index);
            selectedGraphicsDeviceAvailable = true;
        }
    }
    if (!selectedGraphicsDeviceAvailable)
        ui.DisabledLabel(("Saved graphics device is unavailable; using Auto: " +
            m_settings.graphicsDevice).c_str());
    if (ui.Combo("Graphics Device", &selectedGraphicsDevice, graphicsDeviceLabels.data(),
        static_cast<int>(graphicsDeviceLabels.size())))
    {
        if (selectedGraphicsDevice >= 0 && selectedGraphicsDevice < static_cast<int>(graphicsDevices.size()))
        {
            m_settings.graphicsDevice = graphicsDevices[static_cast<size_t>(selectedGraphicsDevice)];
            NotifyChanged();
        }
    }
    ui.Tooltip("Auto lets the graphics API choose. A named device selects that GPU for the editor and game; restart to apply.");

    for (const auto& option : ::Engine::Renderers::RendererFactory::GetRendererOptions())
    {
        if (!option.available)
        { std::string reason=option.name+" unavailable: "+option.unavailableReason; ui.DisabledLabel(reason.c_str()); }
    }

    float clearColor[4] = { m_settings.clearColor.r, m_settings.clearColor.g, m_settings.clearColor.b, m_settings.clearColor.a };
    if (ui.ColorEdit4("Clear Color", clearColor))
    {
        m_settings.clearColor = glm::vec4(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
        NotifyChanged();
    }

    if (ui.InputUInt("Game Max FPS", &m_settings.gameMaxFps))
        NotifyChanged();
    ui.Tooltip("0 means unlimited. Applies to the standalone game.");

    if (ui.Checkbox("Vsync", &m_settings.gameVsync))
        NotifyChanged();
    ui.Tooltip("The standalone game waits for the display's refresh before showing a frame: no tearing, "
        "frame rate capped at the refresh rate. Read when the game starts. Benchmarks and captures run without it.");

    if (ui.Checkbox("Pipelined frame", &m_settings.gamePipelinedFrame))
        NotifyChanged();
    ui.Tooltip("The standalone game (DX12, Vulkan) records a frame's draw commands on their own thread while the "
        "next frame's update runs, and shows each frame one frame later. Read when the game starts; "
        "ENGINE_PIPELINED_UPDATE=0/1 overrides it for a run.");

    DrawGraphicsProfile(ui);

    if (ui.Checkbox("Show performance overlay", &m_settings.showPerformanceOverlay))
        NotifyChanged();
    ui.Tooltip("Live frame, GPU and CPU timing graph in the top right of the standalone game. F3 toggles it while playing.");

    if (ui.Checkbox("Count GPU work in the game", &m_settings.countGpuWorkload))
        NotifyChanged();
    ui.Tooltip("Pipeline statistics in the standalone game and GameBackendCapture: vertex, triangle, on-screen (clipper) "
        "triangle and pixel counts per stage, written to frames.jsonl. Costs some GPU time. "
        "The editor's Performance panel has its own switch (Count GPU work).");

    static const char* physicsEngines[] = { "Dynamics", "Bullet" };
    int physicsEngine = m_settings.physicsEngine == "Bullet" ? 1 : 0;
    if (ui.Combo("Physics Engine", &physicsEngine, physicsEngines, 2))
    {
        m_settings.physicsEngine = physicsEngines[physicsEngine];
        NotifyChanged();
    }
    ui.Tooltip("The simulation behind 3D rigid bodies, joints, ragdolls and cloth. Dynamics: the engine's own, with stiffer joints and stacks, on several threads. "
        "Bullet: the library used before. A running scene starts its bodies anew. "
        "ENGINE_PHYSICS=bullet/dynamics overrides it for a run.");
    if (ui.InputUInt("Physics Target (ms/frame)",
        &m_settings.physicsTargetMilliseconds))
    {
        m_settings.physicsTargetMilliseconds = std::clamp(
            m_settings.physicsTargetMilliseconds, 1u, 100u);
        NotifyChanged();
    }
    ui.Tooltip("CPU time target for fixed physics steps each frame. At least one due step runs; excess work is carried to later frames.");
    if (ui.InputUInt("Physics Maximum Substeps",
        &m_settings.physicsMaximumSubsteps))
    {
        m_settings.physicsMaximumSubsteps = std::clamp(
            m_settings.physicsMaximumSubsteps, 1u, 12u);
        NotifyChanged();
    }
    ui.Tooltip("Hard limit on 60 Hz physics steps in one frame. Sustained overload can slow simulated time.");

    if (ui.InputUInt("##editorViewportWidth", &m_settings.viewportWidth))
        NotifyChanged();
    ui.SameLine(); ui.DisabledLabel("Editor Viewport Width");

    if (ui.InputUInt("##editorViewportHeight", &m_settings.viewportHeight))
        NotifyChanged();
    ui.SameLine(); ui.DisabledLabel("Editor Viewport Height");

    ui.Separator();
    ui.Label("Distance Lighting Quality");
    ui.DisabledLabel("Selects cheaper lighting for objects farther from the active camera.");
    auto& distanceLighting = m_settings.distanceLighting;
    if (ui.Checkbox("Enable Distance Lighting Quality", &distanceLighting.enabled))
        NotifyChanged();
    if (ui.DragFloat("Maximum Lighting Distance", &distanceLighting.maximumDistance,
            10.f, 1.f, 100000.f))
    {
        distanceLighting.maximumDistance = std::max(1.f,
            distanceLighting.maximumDistance);
        for (auto& band : distanceLighting.bands)
            band.endDistance = std::clamp(band.endDistance, 0.f,
                distanceLighting.maximumDistance);
        NotifyChanged();
    }
    if (ui.InputUInt("Maximum Realtime Lights",
            &distanceLighting.maximumRealtimeLights))
    {
        distanceLighting.maximumRealtimeLights = std::min(
            distanceLighting.maximumRealtimeLights,
            Engine::Model::MaxRealtimeLights);
        NotifyChanged();
    }
    ui.Tooltip("Global upload and shader-loop cap. Zero disables realtime direct lights.");
    if (ui.Checkbox("Forward+ Clustered Lighting",
            &distanceLighting.clusteredLighting))
        NotifyChanged();
    if (distanceLighting.clusteredLighting)
    {
        if (ui.InputUInt("Cluster Tile Size", &distanceLighting.clusterTileSize))
        {
            distanceLighting.clusterTileSize = std::clamp<uint32_t>(
                distanceLighting.clusterTileSize, 16u, 256u);
            NotifyChanged();
        }
        if (ui.InputUInt("Cluster Depth Slices",
                &distanceLighting.clusterDepthSlices))
        {
            distanceLighting.clusterDepthSlices = std::clamp<uint32_t>(
                distanceLighting.clusterDepthSlices, 1u, 64u);
            NotifyChanged();
        }
        if (ui.InputUInt("Maximum Lights Per Cluster",
                &distanceLighting.maximumLightsPerCluster))
        {
            distanceLighting.maximumLightsPerCluster = std::clamp<uint32_t>(
                distanceLighting.maximumLightsPerCluster, 1u,
                Engine::Model::MaxRealtimeLights);
            NotifyChanged();
        }
        ui.Tooltip("Smaller tiles and more depth slices reject more lights but increase cluster-list memory and CPU construction work.");
    }

    const float maximumDistance = std::max(1.f,
        distanceLighting.maximumDistance);
    std::ostringstream distanceScale;
    distanceScale << "0  |  " << static_cast<int>(maximumDistance * 0.25f)
        << "  |  " << static_cast<int>(maximumDistance * 0.5f)
        << "  |  " << static_cast<int>(maximumDistance * 0.75f)
        << "  |  " << static_cast<int>(maximumDistance) << " units";
    ui.DisabledLabel(distanceScale.str().c_str());

    int removeBand = -1;
    for (size_t index = 0; index < distanceLighting.bands.size(); ++index)
    {
        auto& band = distanceLighting.bands[index];
        ui.PushId(&band);
        ui.Spacing();
        char name[64]{};
        std::snprintf(name, sizeof(name), "%s", band.name.c_str());
        if (ui.InputText("Quality Name", name, sizeof(name)))
        {
            band.name = name;
            NotifyChanged();
        }
        const float startDistance = index == 0 ? 0.f
            : distanceLighting.bands[index - 1].endDistance;
        const float endLimit = index + 1 < distanceLighting.bands.size()
            ? distanceLighting.bands[index + 1].endDistance
            : maximumDistance;
        if (ui.SliderFloat("Range End", &band.endDistance,
                startDistance, std::max(startDistance, endLimit)))
        {
            band.endDistance = std::clamp(band.endDistance,
                startDistance, std::max(startDistance, endLimit));
            NotifyChanged();
        }
        if (ui.InputUInt("Maximum Realtime Lights", &band.maxRealtimeLights))
        {
            band.maxRealtimeLights = std::min(band.maxRealtimeLights,
                Engine::Model::MaxRealtimeLights);
            NotifyChanged();
        }
        if (ui.Checkbox("Normal Mapping", &band.normalMapping)) NotifyChanged();
        if (ui.Checkbox("Parallax Mapping", &band.parallaxMapping)) NotifyChanged();
        if (ui.Checkbox("Subsurface Scattering",
                &band.subsurfaceScattering)) NotifyChanged();
        if (ui.Checkbox("Environment Diffuse", &band.environmentDiffuse)) NotifyChanged();
        if (ui.Checkbox("Reflections", &band.reflections)) NotifyChanged();
        if (ui.SliderFloat("Minimum Projected Size (pixels)",
                &band.minimumProjectedPixels, 0.f, 8.f)) NotifyChanged();
        if (ui.Checkbox("Realtime Shadows", &band.realtimeShadows)) NotifyChanged();
        if (band.realtimeShadows)
        {
            if (ui.SliderFloat("Shadow Distance Scale",
                    &band.shadowDistanceScale, 0.f, 1.f))
                NotifyChanged();
            if (ui.InputUInt("Maximum Shadow PCF Radius",
                    &band.maximumShadowPcfRadius))
            {
                band.maximumShadowPcfRadius = std::min<uint32_t>(
                    band.maximumShadowPcfRadius, 4u);
                NotifyChanged();
            }
        }
        ui.BeginDisabled(distanceLighting.bands.size() <= 1);
        if (ui.Button("Remove Quality"))
            removeBand = static_cast<int>(index);
        ui.EndDisabled();
        ui.PopId();
    }
    if (removeBand >= 0)
    {
        distanceLighting.bands.erase(distanceLighting.bands.begin() + removeBand);
        NotifyChanged();
    }
    ui.BeginDisabled(distanceLighting.bands.size() >= 8);
    if (ui.Button("Add Lighting Quality"))
    {
        Engine::Model::DistanceLightingBand band;
        band.name = "Quality " + std::to_string(distanceLighting.bands.size() + 1);
        band.endDistance = maximumDistance;
        if (!distanceLighting.bands.empty())
        {
            auto& previous = distanceLighting.bands.back();
            const float rangeStart = distanceLighting.bands.size() > 1
                ? distanceLighting.bands[distanceLighting.bands.size() - 2].endDistance
                : 0.f;
            previous.endDistance = rangeStart +
                (previous.endDistance - rangeStart) * 0.5f;
            band = previous;
            band.name = "Quality " + std::to_string(distanceLighting.bands.size() + 1);
            band.endDistance = maximumDistance;
        }
        distanceLighting.bands.push_back(std::move(band));
        NotifyChanged();
    }
    ui.EndDisabled();
    ui.Tooltip("Each band applies from the previous marker to its Range End. "
        "Baked lighting remains available; these switches reduce realtime pixel-lighting cost.");

    ui.Separator();
    ui.Label("Baked Lighting");
    if (ui.InputUInt("Lightmap Resolution", &m_settings.bakedLighting.lightmapResolution))
        NotifyChanged();
    ui.Tooltip("Per-object lightmap size. The baker clamps this to 32-2048.");
    if (ui.DragFloat("Shadow Bias", &m_settings.bakedLighting.shadowBias,
            0.0001f, 0.00001f, 0.1f))
        NotifyChanged();
    int dilationPasses = static_cast<int>(m_settings.bakedLighting.dilationPasses);
    if (ui.SliderInt("Lightmap Dilation", &dilationPasses, 0, 32))
    {
        m_settings.bakedLighting.dilationPasses =
            static_cast<uint32_t>(dilationPasses);
        NotifyChanged();
    }
    if (ui.Checkbox("Preserve Source Emission",
            &m_settings.bakedLighting.accumulate))
        NotifyChanged();

    ui.Separator();
    ui.Label("Realtime Shadows");
    auto& shadows = m_settings.realtimeShadows;
    const char* shadowQualities[] = {
        "Custom", "Off", "Low", "Medium", "High", "Ultra" };
    int shadowQuality = static_cast<int>(shadows.quality);
    if (ui.Combo("Shadow Quality", &shadowQuality, shadowQualities, 6))
    {
        Engine::Model::ApplyShadowQualityPreset(shadows,
            static_cast<Engine::Model::ShadowQualityPreset>(
                std::clamp(shadowQuality, 0, 5)));
        NotifyChanged();
    }
    ui.Tooltip("Low uses one short-range cascade; Medium uses two; High and Ultra use four. Custom keeps the controls below.");
    const auto shadowEdited = [&] {
        shadows.quality = Engine::Model::ShadowQualityPreset::Custom;
        NotifyChanged();
    };
    if (ui.Checkbox("Enable Realtime Shadows", &shadows.enabled))
        shadowEdited();
    if (ui.InputUInt("Directional Shadow Light Budget", &shadows.maximumShadowedLights))
    {
        shadows.maximumShadowedLights = std::clamp<uint32_t>(
            shadows.maximumShadowedLights, 0u, 1u);
        shadowEdited();
    }
    ui.Tooltip("Zero disables the directional shadow atlas; the current renderer supports one shadow-casting directional light.");
    if (ui.InputUInt("Directional Atlas Resolution", &shadows.directionalResolution))
    {
        shadows.directionalResolution = std::clamp<uint32_t>(
            shadows.directionalResolution, 256u, 8192u);
        shadowEdited();
    }
    if (ui.InputUInt("Directional Cascades", &shadows.directionalCascadeCount))
    {
        shadows.directionalCascadeCount = std::clamp<uint32_t>(
            shadows.directionalCascadeCount, 1u, 4u);
        shadowEdited();
    }
    if (ui.InputUInt("Directional Cascade Caster Budget",
        &shadows.directionalCascadeCasterBudget))
        shadowEdited();
    ui.Tooltip("Maximum shadow casters per cascade. Zero is unlimited.");
    if (ui.DragFloat("Directional Shadow Distance",
            &shadows.directionalDistance, 1.f, 1.f, 100000.f))
        shadowEdited();
    if (ui.DragFloat("Far Shadow Distance",
            &shadows.directionalFarDistance, 10.f, 0.f, 100000.f))
        shadowEdited();
    ui.Tooltip("The last cascade covers Directional Shadow Distance to this "
        "distance with coarse texels, for hills and forests. 0 disables.");
    if (ui.DragFloat("Grass Shadow Caster Distance", &shadows.grassCasterDistance, .5f, 0.f, 100000.f))
        shadowEdited();
    ui.Tooltip("Additional distance limit for grass shadows. Each terrain layer may impose a shorter range.");
    if (ui.DragFloat("Foliage Shadow Caster Distance", &shadows.foliageCasterDistance, .5f, 0.f, 100000.f))
        shadowEdited();
    ui.Tooltip("Additional distance limit for foliage/tree shadows. Zero disables foliage shadow casting.");
    if (ui.InputUInt("Cascade Content Refresh Frames", &shadows.contentRefreshFrames))
    {
        shadows.contentRefreshFrames = std::clamp<uint32_t>(shadows.contentRefreshFrames, 1u, 600u);
        shadowEdited();
    }
    ui.Tooltip("A cached middle cascade whose casters changed (streaming) is redrawn at most this often, in frames. "
        "Higher: fewer slow frames; a streamed-in object's shadow shows later.");
    if (ui.InputUInt("Far Shadow Region Refresh Frames", &shadows.farRegionRefreshFrames))
    {
        shadows.farRegionRefreshFrames = std::clamp<uint32_t>(shadows.farRegionRefreshFrames, 1u, 600u);
        shadowEdited();
    }
    ui.Tooltip("Frames between checks of the far cascade for regions whose casters changed (each redraws part of it).");
    if (ui.InputUInt("Moving Shadow Refresh Frames", &shadows.movingRefreshFrames))
    {
        shadows.movingRefreshFrames = std::min<uint32_t>(shadows.movingRefreshFrames, 600u);
        shadowEdited();
    }
    ui.Tooltip("Moving objects' shadows beyond the nearest cascade are redrawn this often, in frames. 2: together with "
        "the nearest cascade; 1: smoothest; 0: only when the whole cascade is redrawn. A mesh's Shadow Updates overrides it.");
    if (ui.InputUInt("Shadow PCF Radius", &shadows.pcfRadius))
    {
        shadows.pcfRadius = std::min<uint32_t>(shadows.pcfRadius, 4u);
        shadowEdited();
    }
    if (ui.InputUInt("Soft Shadow Caster Taps", &shadows.softBlockerTaps))
    {
        shadows.softBlockerTaps = std::clamp<uint32_t>(shadows.softBlockerTaps, 1u, 64u);
        shadowEdited();
    }
    ui.Tooltip("Lights with Soft Shadows: depth reads per pixel that look for what casts the shadow. "
        "Paid on every lit pixel; fewer miss thin casters.");
    if (ui.InputUInt("Soft Shadow Filter Taps", &shadows.softFilterTaps))
    {
        shadows.softFilterTaps = std::clamp<uint32_t>(shadows.softFilterTaps, 1u, 64u);
        shadowEdited();
    }
    ui.Tooltip("Depth reads per pixel that filter the shadow. More: less grain in wide penumbras (TAA also smooths it).");
    if (ui.DragFloat("Soft Shadow Maximum Radius", &shadows.softMaximumRadius, .01f, 0.01f, 10.f))
    {
        shadows.softMaximumRadius = std::clamp(shadows.softMaximumRadius, 0.01f, 10.f);
        shadowEdited();
    }
    ui.Tooltip("Widest blur in metres either side of a shadow's edge. Larger needs more taps.");
    if (ui.SliderFloat("Cascade Split Distribution",
            &shadows.cascadeSplitLambda, 0.f, 1.f))
        shadowEdited();
    ui.Tooltip("Zero distributes cascades uniformly; one concentrates resolution near the camera.");
    if (ui.SliderFloat("Cascade Transition Width",
            &shadows.cascadeTransitionFraction, 0.f, 0.3f))
        shadowEdited();
    ui.Tooltip("Wider transitions hide seams but sample two cascades over a larger screen region.");
    ui.DisabledLabel("One cascade uses the full atlas; two to four cascades use 2x2 tiles on DirectX 11, DirectX 12, and Vulkan.");

    ui.Separator();
    ui.Label("Material Cache");
    ui.DisabledLabel("Project defaults. Player settings may override these at runtime.");
    auto& cache = m_settings.materialCache;
    if (ui.Checkbox("Render Material Cache", &cache.renderMaterialCache))
        NotifyChanged();
    ui.DisabledLabel("Reuses each material's prepared GPU record across draws in a frame.");
    ui.DisabledLabel("Turn off only to profile or debug material preparation.");
    if (ui.InputUInt("Descriptor Sets Per Pool (Vulkan)", &cache.descriptorSetsPerPool))
    {
        cache.Normalize();
        NotifyChanged();
    }
    if (ui.InputUInt("Descriptor Cache Limit (Vulkan)", &cache.descriptorCacheLimit))
    {
        cache.Normalize();
        NotifyChanged();
    }
    ui.DisabledLabel("Sets kept per frame slot before its pools reset. Raise for scenes with");
    ui.DisabledLabel("many unique materials to avoid rebuilds; pools grow on demand either way.");
    const auto& policy = Engine::Rendering::MaterialCachePolicy::Get();
    if (policy.HasOverride())
    {
        const auto effective = policy.Effective();
        char status[192];
        snprintf(status, sizeof(status),
            "Overridden at runtime: cache %s, %u sets per pool, limit %u",
            effective.renderMaterialCache ? "on" : "off",
            effective.descriptorSetsPerPool, effective.descriptorCacheLimit);
        ui.DisabledLabel(status);
    }
}

// ---------------------------------------------------------------------------
// DrawEffectsSection
// ---------------------------------------------------------------------------
void PreferencesView::DrawGraphicsProfile(IEditorUi& ui)
{
    using Quality = Engine::Model::GraphicsQualitySettings;
    using Profile = Engine::Model::GraphicsProfileSettings;
    auto& profile = m_settings.graphicsProfile;
    ui.Separator();
    ui.Label("Graphics Profile");

    // Combo order (low to high, then the special profiles) -> profile value.
    constexpr int order[] = {Profile::SceneProfile, 3, 2, 1, 0, Quality::AutoPreset, Quality::CustomPreset};
    const char* labels[] = {"Scene (each scene's preset)", "Low", "Medium", "High",
        "Reference (authored)", "Auto", "Custom"};
    int selected = 0;
    for (int i = 0; i < 7; ++i)
        if (order[i] == profile.profile) selected = i;
    if (ui.Combo("Profile", &selected, labels, 7))
    {
        profile.profile = order[std::clamp(selected, 0, 6)];
        NotifyChanged();
    }
    ui.Tooltip("Applies to the game and the editor's views over every scene's own Graphics Quality preset "
        "(a scene's channel overrides still apply). Scene keeps each scene's preset. Auto adjusts quality "
        "to hold the frame-time target. Editing a value below switches to Custom.");

    // A built-in profile shows its fixed values; editing one copies them into
    // Custom first, as game options menus do.
    const auto toCustom = [&]
    {
        if (profile.profile == Quality::CustomPreset) return;
        if (profile.profile >= 0 && profile.profile < Quality::AutoPreset)
        {
            profile.custom = profile.Values();
            profile.customAnisotropy = profile.Anisotropy();
        }
        profile.profile = Quality::CustomPreset;
    };
    bool changed = false;
    auto values = profile.Values();
    auto channels = Quality::Channels(values);
    const char* channelLabels[] = {"Geometry", "Vegetation", "View Distance", "Textures",
        "Materials", "Shadows", "Render Scale"};
    for (size_t i = 0; i < channels.size(); ++i)
    {
        float value = *channels[i];
        if (ui.SliderFloat(channelLabels[i], &value, Quality::ChannelMinimum(i), 1.f))
        {
            toCustom();
            *Quality::Channels(profile.custom)[i] = std::clamp(value, Quality::ChannelMinimum(i), 1.f);
            changed = true;
        }
    }
    ui.Tooltip("Fractions of the authored budgets (1 = as authored). Render Scale is the internal "
        "resolution, 0.5 to 1.");

    const char* anisotropyLabels[] = {"Off", "2x", "4x", "8x", "16x"};
    int anisotropyIndex = 0;
    for (size_t i = 0; i < Profile::AnisotropyLevels.size(); ++i)
        if (Profile::AnisotropyLevels[i] <= profile.Anisotropy()) anisotropyIndex = static_cast<int>(i);
    if (ui.Combo("Texture Filtering", &anisotropyIndex, anisotropyLabels, 5))
    {
        toCustom();
        profile.customAnisotropy = Profile::AnisotropyLevels[static_cast<size_t>(
            std::clamp(anisotropyIndex, 0, 4))];
        changed = true;
    }
    ui.Tooltip("Anisotropic filtering: keeps ground and walls sharp at grazing angles. "
        "Takes effect after restarting the editor or game.");

    if (ui.Button("Custom from Low")) { profile.custom = Quality::BuiltInValues(3);
        profile.customAnisotropy = Quality::BuiltInAnisotropy(3); profile.profile = Quality::CustomPreset; changed = true; }
    ui.SameLine();
    if (ui.Button("Custom from Medium")) { profile.custom = Quality::BuiltInValues(2);
        profile.customAnisotropy = Quality::BuiltInAnisotropy(2); profile.profile = Quality::CustomPreset; changed = true; }
    ui.SameLine();
    if (ui.Button("Custom from High")) { profile.custom = Quality::BuiltInValues(1);
        profile.customAnisotropy = Quality::BuiltInAnisotropy(1); profile.profile = Quality::CustomPreset; changed = true; }
    ui.Tooltip("Resets the Custom profile to a copy of a built-in one and selects it.");
    if (changed)
    {
        profile.Normalize();
        NotifyChanged();
    }
}

void PreferencesView::DrawEffectsSection(IEditorUi& ui)
{
    auto& effects = m_settings.renderingEffects;
    auto& aa = effects.antiAliasing;
    auto& post = effects.postEffects;
    const auto changed = [&] { effects.Clamp(); NotifyChanged(); };

    ui.DisabledLabel("Applies to every scene, on top of each scene's own look settings.");
    // Presets set every control below; editing any control afterwards keeps
    // the rest as they are.
    const char* presets[] = { "Choose a preset...", "Performance", "Balanced", "Quality" };
    int preset = 0;
    if (ui.Combo("Preset", &preset, presets, 4) && preset > 0)
    {
        aa.fxaa = true;
        aa.grassMinimumWidth = true;
        post.colorGrading = true;
        post.autoExposure = true;
        post.gradingStrength = 1.f;
        post.exposureBias = 0.f;
        if (preset == 1)
        {
            aa.taa = false;
            aa.msaaSamples = 1u;
            aa.fxaaSubpixel = .5f; aa.fxaaEdgeThreshold = .25f; aa.grassMinimumPixels = 1.25f;
            post.bloom = false; post.bloomScale = 1.f; post.ambientOcclusion = false;
            post.contactShadows = false; post.contactShadowStepScale = .5f; post.depthOfFieldSamples = 24; post.motionBlurSamples = 8;
            post.screenSpaceReflections = false; post.reflectionStepScale = .5f;
            post.screenSpaceGI = false; post.giStepScale = .5f;
        }
        else if (preset == 2)
        {
            // Balanced matches the defaults: TAA blends the LOD dissolves.
            aa.taa = true;
            aa.msaaSamples = 1u;
            aa.fxaaSubpixel = .5f; aa.fxaaEdgeThreshold = .166f; aa.grassMinimumPixels = 1.f;
            post.bloom = true; post.bloomScale = 1.f; post.ambientOcclusion = true;
            post.contactShadows = true; post.contactShadowStepScale = 1.f; post.depthOfFieldSamples = 48; post.motionBlurSamples = 12;
            post.screenSpaceReflections = true; post.reflectionStepScale = 1.f;
            post.screenSpaceGI = true; post.giStepScale = 1.f;
        }
        else
        {
            aa.taa = false;
            aa.msaaSamples = 4u;
            aa.fxaaSubpixel = .5f; aa.fxaaEdgeThreshold = .125f; aa.grassMinimumPixels = .75f;
            post.bloom = true; post.bloomScale = 1.f; post.ambientOcclusion = true;
            post.contactShadows = true; post.contactShadowStepScale = 2.f; post.depthOfFieldSamples = 96; post.motionBlurSamples = 24;
            post.screenSpaceReflections = true; post.reflectionStepScale = 2.f;
            post.screenSpaceGI = true; post.giStepScale = 2.f;
        }
        changed();
    }
    ui.Tooltip("Performance drops bloom, ambient occlusion, contact shadows, screen-space reflections and indirect light and uses a fast FXAA; Quality catches fainter edges and traces finer contact shadows, reflections, indirect light and depth of field.");

    ui.Separator();
    ui.Label("Anti-Aliasing");
    if (ui.Checkbox("FXAA", &aa.fxaa)) changed();
    ui.Tooltip("Smooths stair-stepped edges in the final image. Cheap on every backend.");
    if (!aa.fxaa) ui.BeginDisabled();
    const char* edgeQualities[] = { "Custom", "Fast", "Balanced", "Quality", "Ultra" };
    const float edgeThresholds[] = { 0.f, .25f, .166f, .125f, .063f };
    int edgeQuality = 0;
    for (int i = 1; i < 5; ++i)
        if (std::abs(aa.fxaaEdgeThreshold - edgeThresholds[i]) < .002f) edgeQuality = i;
    if (ui.Combo("Edge Detection", &edgeQuality, edgeQualities, 5) && edgeQuality > 0)
    {
        aa.fxaaEdgeThreshold = edgeThresholds[edgeQuality];
        changed();
    }
    if (ui.SliderFloat("Edge Threshold", &aa.fxaaEdgeThreshold, .03f, .35f)) changed();
    ui.Tooltip("Smallest contrast treated as an edge. Lower smooths fainter edges but softens texture detail.");
    if (ui.SliderFloat("Subpixel Smoothing", &aa.fxaaSubpixel, 0.f, 1.f)) changed();
    ui.Tooltip("How much detail thinner than a pixel (distant grass, wires) is smoothed. 0 keeps it sharp.");
    if (!aa.fxaa) ui.EndDisabled();

    if (ui.Checkbox("TAA (Temporal)", &aa.taa))
    {
        // TAA and MSAA solve the same problem and TAA needs single-sample
        // depth: turning TAA on turns MSAA off.
        if (aa.taa) aa.msaaSamples = 1u;
        changed();
    }
    ui.Tooltip("Jitters the camera by a fraction of a pixel each frame and blends with the previous frames. "
        "Smooths edges and removes the shimmer of thin moving detail such as grass; can soften the image "
        "slightly and trail behind fast motion. DirectX 11 and 12.");
    if (!aa.taa) ui.BeginDisabled();
    if (ui.SliderFloat("TAA History Weight", &aa.taaFeedback, .75f, .97f)) changed();
    if (ui.SliderFloat("TAA History Weight (Fast Motion)", &aa.taaMotionFeedback, .5f, .97f)) changed();
    ui.Tooltip("Higher is smoother and steadier; lower reacts faster to motion with less trailing.");
    if (ui.SliderFloat("TAA Sharpening", &aa.taaSharpen, 0.f, 1.f)) changed();
    ui.Tooltip("Restores the detail TAA softens, most visible while the camera moves. 0 is off.");
    if (ui.SliderFloat("TAA History Weight (Still)", &aa.taaStillFeedback, .75f, .98f)) changed();
    ui.Tooltip("History kept by pixels that do not move, at least TAA History Weight. Higher steadies thin detail on a still camera; "
        "moving pixels use the weights above.");
    if (ui.SliderFloat("TAA Still Clamp Floor", &aa.taaStillFloor, 0.f, .5f)) changed();
    ui.Tooltip("Smallest change a still pixel keeps its history through, as a share of its brightness: thin "
        "detail on a flat background (a tower's edge on the sky) stops blinking. Too high softens animated things "
        "seen from a still camera. 0 is off.");
    if (ui.SliderFloat("TAA Still Clamp", &aa.taaStillClip, 1.f, 8.f)) changed();
    ui.Tooltip("How much history a still pixel keeps against this frame. Higher stops thin detail (window "
        "frames, sills, leaves) blinking on a still camera; too high lets animated things trail. 1.25 adds none.");
    if (ui.Checkbox("TAA Fast Settle", &aa.taaFastSettle)) changed();
    ui.Tooltip("Pixels that just came into view (the leading edge of a turn) settle in a few frames "
        "instead of about ten, and their first frame is softened so dithered fades and jagged edges do not show.");
    if (!aa.taa) ui.EndDisabled();

    const char* msaaModes[] = { "Off", "2x", "4x", "8x" };
    int msaaMode = aa.msaaSamples >= 8u ? 3 : aa.msaaSamples >= 4u ? 2 : aa.msaaSamples >= 2u ? 1 : 0;
    if (ui.Combo("MSAA", &msaaMode, msaaModes, 4))
    {
        aa.msaaSamples = 1u << msaaMode;
        if (aa.msaaSamples > 1u) aa.taa = false;
        changed();
    }
    ui.Tooltip("Hardware multisampling: smooths geometric edges such as grass blades at the source. "
        "Costs memory bandwidth (noticeable on integrated GPUs). Combine with FXAA for remaining "
        "shader and sub-pixel aliasing. Applied by the DirectX 11 and 12 renderers; Vulkan renders without it.");

    if (ui.Checkbox("Grass Minimum Width", &aa.grassMinimumWidth)) changed();
    ui.Tooltip("Keeps distant grass blades at least this wide on screen, so they do not break into sparkling dots.");
    if (!aa.grassMinimumWidth) ui.BeginDisabled();
    if (ui.SliderFloat("Minimum Blade Width (pixels)", &aa.grassMinimumPixels, .25f, 4.f)) changed();
    if (!aa.grassMinimumWidth) ui.EndDisabled();

    ui.Separator();
    ui.Label("Post Effects");
    if (ui.Checkbox("Bloom", &post.bloom)) changed();
    ui.Tooltip("Off disables bloom in every scene. On uses each scene's bloom setting, scaled below.");
    if (!post.bloom) ui.BeginDisabled();
    if (ui.SliderFloat("Bloom Scale", &post.bloomScale, 0.f, 4.f)) changed();
    if (!post.bloom) ui.EndDisabled();

    if (ui.Checkbox("Auto Exposure", &post.autoExposure)) changed();
    ui.Tooltip("Off fixes exposure at each scene's output exposure.");
    if (ui.SliderFloat("Exposure Bias (EV)", &post.exposureBias, -6.f, 6.f)) changed();
    ui.Tooltip("Added to every scene's exposure, in stops. With auto exposure on it shifts the adapted level.");

    if (ui.Checkbox("Color Grading", &post.colorGrading)) changed();
    if (!post.colorGrading) ui.BeginDisabled();
    if (ui.SliderFloat("Grading Strength", &post.gradingStrength, 0.f, 2.f)) changed();
    ui.Tooltip("Scales each scene's contrast and saturation away from neutral: 0 neutral, 1 as authored.");
    if (!post.colorGrading) ui.EndDisabled();

    if (ui.Checkbox("Ambient Occlusion", &post.ambientOcclusion)) changed();
    ui.Tooltip("Off disables screen-space ambient occlusion in every scene.");

    ui.Separator();
    ui.Label("Screen-Space Ray Tracing");
    if (ui.Checkbox("Contact Shadows", &post.contactShadows)) changed();
    ui.Tooltip("Off disables ray-traced contact shadows in every scene. On uses each scene's Contact Shadows settings.");
    if (!post.contactShadows) ui.BeginDisabled();
    if (ui.SliderFloat("Contact Shadow Step Scale", &post.contactShadowStepScale, .25f, 4.f)) changed();
    ui.Tooltip("Multiplies each scene's ray steps: below 1 is faster with coarser shadows, above 1 finer and slower.");
    if (!post.contactShadows) ui.EndDisabled();
    if (ui.Checkbox("Screen-Space Reflections", &post.screenSpaceReflections)) changed();
    ui.Tooltip("Off disables screen-space reflections in every scene. On uses each scene's Screen-Space Reflections settings.");
    if (!post.screenSpaceReflections) ui.BeginDisabled();
    if (ui.SliderFloat("Reflection Step Scale", &post.reflectionStepScale, .25f, 4.f)) changed();
    ui.Tooltip("Multiplies each scene's reflection ray steps: below 1 is faster with more missed hits, above 1 finer and slower.");
    if (!post.screenSpaceReflections) ui.EndDisabled();
    if (ui.Checkbox("Screen-Space GI", &post.screenSpaceGI)) changed();
    ui.Tooltip("Off disables screen-space indirect light in every scene. On uses each scene's Screen-Space Indirect Light settings.");
    if (!post.screenSpaceGI) ui.BeginDisabled();
    if (ui.SliderFloat("GI Step Scale", &post.giStepScale, .25f, 4.f)) changed();
    ui.Tooltip("Multiplies each scene's indirect light steps: below 1 is faster and noisier, above 1 smoother and slower.");
    if (!post.screenSpaceGI) ui.EndDisabled();

    ui.Separator();
    ui.Label("Camera Effects");
    if (ui.Checkbox("Physical Exposure", &post.physicalExposure)) changed();
    ui.Tooltip("Off ignores the cameras' aperture, shutter and ISO for exposure (depth of field still uses the aperture).");
    if (ui.Checkbox("Depth of Field", &post.depthOfField)) changed();
    ui.Tooltip("Off disables depth of field in every scene. Needs single-sample depth: not drawn with MSAA.");
    if (!post.depthOfField) ui.BeginDisabled();
    if (ui.SliderInt("Depth of Field Samples", &post.depthOfFieldSamples, 8, 128)) changed();
    ui.Tooltip("Taps each pixel gathers: 24 fast, 48 balanced, 96 smooth large blurs.");
    if (ui.Checkbox("Half-Resolution Depth of Field", &post.depthOfFieldHalfResolution)) changed();
    ui.Tooltip("Blurs at half resolution and keeps sharp areas at full: faster, and large blurs cost "
        "little more. Off blurs every pixel.");
    if (!post.depthOfField) ui.EndDisabled();
    if (ui.Checkbox("Motion Blur", &post.motionBlur)) changed();
    ui.Tooltip("Off disables camera motion blur in every scene.");
    if (!post.motionBlur) ui.BeginDisabled();
    if (ui.SliderInt("Motion Blur Samples", &post.motionBlurSamples, 4, 32)) changed();
    ui.Tooltip("Taps each pixel gathers along its motion: 8 fast, 12 balanced, 24 smooth long blurs.");
    if (!post.motionBlur) ui.EndDisabled();
    if (ui.Checkbox("Lens Effects", &post.lensEffects)) changed();
    ui.Tooltip("Off disables vignette, film grain, chromatic aberration, lens flare and lens dirt in every scene.");
}

// ---------------------------------------------------------------------------
// DrawVideoProfilesSection
// ---------------------------------------------------------------------------
void PreferencesView::DrawVideoProfilesSection(IEditorUi& ui)
{
    ui.Label("Video Profiles");
    ui.DisabledLabel("Named video settings for testing how the game runs on lesser hardware.");
    ui.DisabledLabel("The game applies the active profile at start; captures can pick one with");
    ui.DisabledLabel("--profile <name>, and ENGINE_VIDEO_PROFILE overrides it.");
    ui.DisabledLabel("Hardware simulation costs real time on this machine: fewer CPU workers,");
    ui.DisabledLabel("extra main-thread ms, and a calibrated GPU pass that adds GPU ms.");
    auto& profiles = m_settings.videoProfiles;

    // Active profile: None or one of the list.
    std::vector<const char*> names{ "None (project and scene settings)" };
    for (const auto& profile : profiles) names.push_back(profile.name.c_str());
    int active = 0;
    for (size_t i = 0; i < profiles.size(); ++i)
        if (profiles[i].name == m_settings.activeVideoProfile) active = static_cast<int>(i) + 1;
    if (ui.Combo("Active Profile", &active, names.data(), static_cast<int>(names.size())))
    {
        m_settings.activeVideoProfile = active > 0 ? profiles[static_cast<size_t>(active - 1)].name : std::string{};
        NotifyChanged();
    }

    // Integer fields edit through a float drag and round.
    const auto dragUnsigned = [&](const char* label, uint32_t& value, float speed, float maximum)
    {
        float edited = static_cast<float>(value);
        if (!ui.DragFloat(label, &edited, speed, 0.f, maximum)) return false;
        value = static_cast<uint32_t>(std::lround(std::clamp(edited, 0.f, maximum)));
        return true;
    };
    const char* presets[] = { "Keep scene's", "Reference", "High", "Medium", "Low", "Auto" };
    int removeIndex = -1;
    for (size_t i = 0; i < profiles.size(); ++i)
    {
        auto& profile = profiles[i];
        ui.PushId(&profile);
        ui.Separator();
        bool changed = false;
        char name[64];
        strncpy_s(name, profile.name.c_str(), sizeof(name));
        if (ui.InputText("Name", name, sizeof(name)) && name[0])
        {
            const bool wasActive = m_settings.activeVideoProfile == profile.name;
            profile.name = name;
            if (wasActive) m_settings.activeVideoProfile = profile.name;
            changed = true;
        }
        int preset = profile.qualityPreset + 1;
        if (ui.Combo("Quality Preset", &preset, presets, 6)) { profile.qualityPreset = preset - 1; changed = true; }
        changed |= dragUnsigned("Width (0 = project)", profile.width, 8.f, 16384.f);
        changed |= dragUnsigned("Height (0 = project)", profile.height, 8.f, 16384.f);
        int fps = profile.maxFps;
        if (ui.SliderInt("Max FPS (-1 project, 0 unlimited)", &fps, -1, 360)) { profile.maxFps = fps; changed = true; }
        if (ui.DragFloat("Texture Budget MiB (0 = project)", &profile.textureBudgetMiB, 8.f, 0.f, 65536.f)) changed = true;
        ui.DisabledLabel("Hardware simulation");
        changed |= dragUnsigned("CPU Workers (0 = all)", profile.cpuWorkers, .1f, 128.f);
        if (ui.DragFloat("Extra CPU ms / frame", &profile.cpuLoadMs, .1f, 0.f, 200.f)) changed = true;
        if (ui.DragFloat("Extra GPU ms / frame", &profile.gpuLoadMs, .1f, 0.f, 200.f)) changed = true;
        if (changed)
        {
            profile.Normalize();
            NotifyChanged();
        }
        if (ui.Button("Remove")) removeIndex = static_cast<int>(i);
        ui.PopId();
    }
    if (removeIndex >= 0)
    {
        if (profiles[static_cast<size_t>(removeIndex)].name == m_settings.activeVideoProfile)
            m_settings.activeVideoProfile.clear();
        profiles.erase(profiles.begin() + removeIndex);
        NotifyChanged();
    }
    ui.Separator();
    if (ui.Button("Add Profile"))
    {
        std::string name = "Profile " + std::to_string(profiles.size() + 1);
        while (Engine::Model::FindVideoProfile(profiles, name)) name += "+";
        Engine::Model::VideoProfile profile;
        profile.name = name;
        profiles.push_back(profile);
        NotifyChanged();
    }
    ui.SameLine();
    if (ui.Button("Reset to Defaults"))
    {
        profiles = Engine::Model::DefaultVideoProfiles();
        if (!Engine::Model::FindVideoProfile(profiles, m_settings.activeVideoProfile))
            m_settings.activeVideoProfile.clear();
        NotifyChanged();
    }
}

// ---------------------------------------------------------------------------
// DrawAspectRatioSection
// ---------------------------------------------------------------------------
void PreferencesView::DrawLayersSection(IEditorUi& ui)
{
    ui.Label("Layers");
    ui.DisabledLabel("Object categories. Every object belongs to one (Inspector > Layer).");
    ui.DisabledLabel("Distance Scale multiplies the layer's LOD distances. Budget Weight sets how");
    ui.DisabledLabel("strongly the detail budget moves it: 0 = never, 1 = normal, 2 = first.");
    auto& layers = m_settings.layers;
    int removeIndex = -1, moveUp = -1;
    for (size_t i = 0; i < layers.size(); ++i)
    {
        auto& layer = layers[i];
        ui.PushId(&layer);
        ui.Separator();
        const std::string label = std::to_string(i) + (i == 0 ? "  (fixed)" : "");
        ui.DisabledLabel(label.c_str());
        char name[64];
        strncpy_s(name, layer.name.c_str(), sizeof(name));
        if (i == 0)
            ui.ValueLabel("Name", layer.name.c_str());
        else if (ui.InputText("Name", name, sizeof(name)))
        {
            layer.name = name;
            NotifyChanged();
        }
        if (ui.DragFloat("Distance Scale", &layer.lodDistanceScale, .01f, 0.f, 100.f))
        {
            layer.lodDistanceScale = std::clamp(layer.lodDistanceScale, 0.f, 100.f);
            NotifyChanged();
        }
        if (ui.DragFloat("Budget Weight", &layer.budgetWeight, .01f, 0.f, 4.f))
        {
            layer.budgetWeight = std::clamp(layer.budgetWeight, 0.f, 4.f);
            NotifyChanged();
        }
        if (i > 1)
        {
            if (ui.Button("Move Up")) moveUp = static_cast<int>(i);
            ui.SameLine();
        }
        if (i > 0 && ui.Button("Remove")) removeIndex = static_cast<int>(i);
        ui.PopId();
    }
    // Objects store layer indices, so reordering or removing renumbers the
    // layers after it; objects keep their index (as in Unity).
    if (moveUp > 1)
    {
        std::swap(layers[static_cast<size_t>(moveUp)], layers[static_cast<size_t>(moveUp - 1)]);
        NotifyChanged();
    }
    if (removeIndex > 0)
    {
        layers.erase(layers.begin() + removeIndex);
        NotifyChanged();
    }
    ui.Separator();
    if (layers.size() < Engine::Model::MaxProjectLayers && ui.Button("Add Layer"))
    {
        layers.push_back({ "Layer " + std::to_string(layers.size()), 1.f, 1.f });
        NotifyChanged();
    }
    ui.SameLine();
    if (ui.Button("Reset to Defaults"))
    {
        layers = Engine::Model::DefaultProjectLayers();
        NotifyChanged();
    }

    ui.Separator();
    ui.Label("Sorting Layers");
    ui.DisabledLabel("Named 2D drawing orders for sprites and tilemaps (their Sorting Layer). Above 0:");
    ui.DisabledLabel("in front of the scene; 0: among the meshes by depth; below 0: behind it.");
    ui.DisabledLabel("Sprites keep the name, so a changed order moves all of the layer's sprites.");
    auto& sorting = m_settings.sortingLayers;
    int removeSorting = -1;
    for (size_t i = 0; i < sorting.size(); ++i)
    {
        auto& layer = sorting[i];
        ui.PushId(&layer);
        char name[64];
        strncpy_s(name, layer.name.c_str(), sizeof(name));
        if (ui.InputText("Name", name, sizeof(name)) && name[0])
        {
            layer.name = name;
            NotifyChanged();
        }
        if (ui.SliderInt("Order", &layer.order, -1000, 1000)) NotifyChanged();
        if (ui.Button("Remove")) removeSorting = static_cast<int>(i);
        ui.Separator();
        ui.PopId();
    }
    if (removeSorting >= 0)
    {
        sorting.erase(sorting.begin() + removeSorting);
        NotifyChanged();
    }
    if (sorting.size() < Engine::Model::MaxSortingLayers && ui.Button("Add Sorting Layer"))
    {
        sorting.push_back({ "Sorting Layer " + std::to_string(sorting.size() + 1), sorting.empty() ? 0 : sorting.back().order + 1 });
        NotifyChanged();
    }
    ui.SameLine();
    if (ui.Button("Reset Sorting Layers"))
    {
        sorting = Engine::Model::DefaultSortingLayers();
        NotifyChanged();
    }

    ui.Separator();
    ui.Label("Detail Budget");
    ui.DisabledLabel("Scales every layer's LOD distances so the GPU time of geometry");
    ui.DisabledLabel("(opaque, terrain, grass, trees, shadows) and the CPU time of recording");
    ui.DisabledLabel("render passes stay within their budgets; the tighter one decides.");
    auto& budget = m_settings.detailBudget;
    if (ui.Checkbox("Enable Detail Budget", &budget.enabled))
        NotifyChanged();
    if (ui.DragFloat("Geometry Budget (ms)", &budget.geometryBudgetMs, .05f, .1f, 1000.f))
    {
        budget.geometryBudgetMs = std::clamp(budget.geometryBudgetMs, .1f, 1000.f);
        NotifyChanged();
    }
    if (ui.DragFloat("CPU Render Budget (ms)", &budget.cpuRenderBudgetMs, .05f, .1f, 1000.f))
    {
        budget.cpuRenderBudgetMs = std::clamp(budget.cpuRenderBudgetMs, .1f, 1000.f);
        NotifyChanged();
    }
    if (ui.DragFloat("Minimum Scale", &budget.minimumScale, .01f, .05f, 1.f))
    {
        budget.minimumScale = std::clamp(budget.minimumScale, .05f, 1.f);
        NotifyChanged();
    }
    if (ui.DragFloat("Maximum Scale", &budget.maximumScale, .01f, 1.f, 20.f))
    {
        budget.maximumScale = std::clamp(budget.maximumScale, 1.f, 20.f);
        NotifyChanged();
    }
    if (ui.DragFloat("Response (s)", &budget.responseSeconds, .05f, .05f, 30.f))
    {
        budget.responseSeconds = std::clamp(budget.responseSeconds, .05f, 30.f);
        NotifyChanged();
    }
    const auto& live = Engine::Rendering::DetailBudget::Get();
    char status[256];
    snprintf(status, sizeof(status), "Live: scale %.2f, GPU geometry %.2f ms, CPU render %.2f ms",
        live.GlobalScale(), live.LastGeometryMs(), live.LastCpuRenderMs());
    ui.DisabledLabel(status);

    ui.Separator();
    ui.Label("Texture Budget");
    ui.DisabledLabel("Video memory for streamed textures. The base pool is always available;");
    ui.DisabledLabel("the extended budget adds a share of the GPU's spare memory. When the");
    ui.DisabledLabel("pool is full, textures with the least screen coverage drop to coarser mips.");
    if (ui.Checkbox("Enable Texture Budget", &budget.textureBudgetEnabled))
        NotifyChanged();
    if (ui.DragFloat("Base Texture Budget (MiB)", &budget.textureBudgetMiB, 16.f, 64.f, 65536.f))
    {
        budget.textureBudgetMiB = std::clamp(budget.textureBudgetMiB, 64.f, 65536.f);
        NotifyChanged();
    }
    float extendedPercent = budget.extendedTextureBudget * 100.f;
    if (ui.DragFloat("Extended Texture Budget (%)", &extendedPercent, 1.f, 0.f, 100.f))
    {
        budget.extendedTextureBudget = std::clamp(extendedPercent / 100.f, 0.f, 1.f);
        NotifyChanged();
    }
    const auto textures = live.GetTextureBudgetStatus();
    if (textures.budgetBytes)
        snprintf(status, sizeof(status),
            "Live: %.0f / %.0f MiB textures (base %.0f + extended %.0f), VRAM %.0f / %.0f MiB",
            textures.textureBytes / 1048576.0, textures.budgetBytes / 1048576.0,
            textures.baseBytes / 1048576.0, textures.extendedBytes / 1048576.0,
            textures.vramUsageBytes / 1048576.0, textures.vramBudgetBytes / 1048576.0);
    else
        snprintf(status, sizeof(status), "Live: off, every texture stays fully resident");
    ui.DisabledLabel(status);

    ui.Separator();
    ui.Label("Geometry Memory Budget");
    ui.DisabledLabel("While video memory is short, content streamed in by distance (the far");
    ui.DisabledLabel("building shells) draws less far out, and takes its reach back once");
    ui.DisabledLabel("memory frees up. Off keeps every distance as set.");
    if (ui.Checkbox("Enable Geometry Memory Budget", &budget.geometryBudgetEnabled))
        NotifyChanged();
    const auto headroom = Engine::Rendering::DetailBudget::Get().GetVideoMemoryHeadroomStatus();
    if (!budget.geometryBudgetEnabled)
        snprintf(status, sizeof(status), "Live: off");
    else if (headroom.sampled)
        snprintf(status, sizeof(status), "Live: %.0f MiB headroom (VRAM %.0f / %.0f MiB, %.0f MiB reserve)",
            headroom.headroomBytes / 1048576.0, headroom.vramUsageBytes / 1048576.0,
            headroom.vramBudgetBytes / 1048576.0, headroom.reserveBytes / 1048576.0);
    else
        snprintf(status, sizeof(status), "Live: video memory not sampled yet");
    ui.DisabledLabel(status);
}

void PreferencesView::DrawAspectRatioSection(IEditorUi& ui)
{
    ui.Label("Game Resolution & Aspect Ratio"); ui.Separator();

    // Aspect ratio mode
    const char* modes[] = { "Free", "Locked", "Hardcoded" };
    int currentMode = (int)m_settings.aspectRatioMode;
    if (ui.Combo("Aspect Ratio Mode", &currentMode, modes, 3))
    {
        m_settings.aspectRatioMode = (Engine::Model::ProjectSettings::AspectRatioMode)currentMode;
        NotifyChanged();
    }

    ui.Separator();

    // Aspect ratio value (for Locked mode)
    if (ui.DragFloat("Game Aspect Ratio (W/H)", &m_settings.gameAspectRatio, 0.01f, 0.5f, 5.0f))
        NotifyChanged();

    // Game window size (for Hardcoded mode)
    if (ui.InputUInt("Game Window Width", &m_settings.gameWindowWidth))
        NotifyChanged();
    if (ui.InputUInt("Game Window Height", &m_settings.gameWindowHeight))
        NotifyChanged();

    // Letterbox color
    float letterboxColor[4] = { m_settings.letterboxColor.r, m_settings.letterboxColor.g, m_settings.letterboxColor.b, m_settings.letterboxColor.a };
    if (ui.ColorEdit4("Letterbox Color", letterboxColor))
    {
        m_settings.letterboxColor = glm::vec4(letterboxColor[0], letterboxColor[1], letterboxColor[2], letterboxColor[3]);
        NotifyChanged();
    }
}

// ---------------------------------------------------------------------------
// SaveSettings
// ---------------------------------------------------------------------------
bool PreferencesView::SetEditorCountGpuWorkload(bool enabled)
{
    m_settings.editorCountGpuWorkload = enabled;
    NotifyChanged();
    if (m_projFilePath.empty())
        return false;
    // Only this property is written: other unsaved preference edits stay
    // unsaved until "Save Project Settings".
    pugi::xml_document document;
    if (!document.load_file(m_projFilePath.c_str()))
        return false;
    auto projectNode = document.child("Project");
    if (!projectNode)
        return false;
    pugi::xml_node target;
    for (auto prop : projectNode.children("PropertyGroup"))
        if ((target = prop.child("EditorCountGpuWork"))) break;
    if (!target)
    {
        auto prop = projectNode.child("PropertyGroup");
        if (!prop) prop = projectNode.append_child("PropertyGroup");
        target = prop.append_child("EditorCountGpuWork");
    }
    target.text().set(enabled);
    return document.save_file(m_projFilePath.c_str());
}

void PreferencesView::WriteSettings(pugi::xml_node projectNode) const
{
    // Update metadata
    bool fpsSettingsSaved = false;
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        auto nameNode = prop.child("ProjectName");
        if (nameNode)
            nameNode.text().set(m_settings.name.c_str());

        auto assetsNode = prop.child("AssetsDirectory");
        if (assetsNode)
            assetsNode.text().set(m_settings.assetsDirectory.c_str());

        auto defaultSceneNode = prop.child("DefaultScene");
        if (defaultSceneNode)
            defaultSceneNode.text().set(m_settings.defaultScene.c_str());

        // Written once it differs from the default; project files from before it have none.
        auto librariesNode = prop.child("Libraries");
        if (!librariesNode && prop.child("EngineDirectory") && m_settings.libraries != "Engine")
            librariesNode = prop.insert_child_after("Libraries", prop.child("EngineDirectory"));
        if (librariesNode)
            librariesNode.text().set(m_settings.libraries.c_str());

        auto renderingApi = prop.child("RenderingAPI");
        if (renderingApi)
            renderingApi.text().set(m_settings.gameRenderingAPI.c_str());

        auto editorRenderingApi = prop.child("EditorRenderingAPI");
        if (editorRenderingApi)
            editorRenderingApi.text().set(m_settings.editorRenderingAPI.c_str());

        auto gameRenderingApi = prop.child("GameRenderingAPI");
        if (gameRenderingApi)
            gameRenderingApi.text().set(m_settings.gameRenderingAPI.c_str());

        auto graphicsDevice = prop.child("GraphicsDevice");
        if (graphicsDevice)
            graphicsDevice.text().set(m_settings.graphicsDevice.c_str());
        else if (defaultSceneNode)
            prop.append_child("GraphicsDevice").text().set(m_settings.graphicsDevice.c_str());


        auto hierarchyDebug = prop.child("DebugHierarchyInteractions");
        if (hierarchyDebug)
            hierarchyDebug.text().set(m_settings.debugHierarchyInteractions ? "true" : "false");
        else if (defaultSceneNode)
            prop.append_child("DebugHierarchyInteractions").text().set(
                m_settings.debugHierarchyInteractions ? "true" : "false");

        auto historyLimit = prop.child("EditorHistoryLimit");
        if (historyLimit)
            historyLimit.text().set(m_settings.editorHistoryLimit);
        else if (defaultSceneNode)
            prop.append_child("EditorHistoryLimit").text().set(
                m_settings.editorHistoryLimit);

        auto editorMode = prop.child("EditorMode");
        if (editorMode)
            prop.remove_child(editorMode);

        auto commandAccess = prop.child("CommandAccess");
        if (!commandAccess && defaultSceneNode)
            commandAccess = prop.append_child("CommandAccess");
        if (commandAccess)
            commandAccess.text().set(m_settings.commandAccess);
        auto commandPointer = prop.child("CommandPointer");
        if (!commandPointer && defaultSceneNode)
            commandPointer = prop.append_child("CommandPointer");
        if (commandPointer)
            commandPointer.text().set(m_settings.commandPointer);

        auto editorTheme = prop.child("EditorTheme");
        if (editorTheme)
            editorTheme.text().set(m_settings.editorTheme.c_str());
        else if (defaultSceneNode)
            prop.append_child("EditorTheme").text().set(m_settings.editorTheme.c_str());

        auto editorUi = prop.child("EditorUi");
        if (!editorUi && defaultSceneNode) editorUi = prop.append_child("EditorUi");
        if (editorUi) editorUi.text().set(m_settings.editorUi.c_str());
        auto editorUiScale = prop.child("EditorUiScale");
        if (!editorUiScale && defaultSceneNode) editorUiScale = prop.append_child("EditorUiScale");
        if (editorUiScale) editorUiScale.text().set(m_settings.editorUiScale);

        auto clearColorR = prop.child("ClearColorR");
        if (clearColorR)
            clearColorR.text().set(std::to_string(m_settings.clearColor.r).c_str());

        auto clearColorG = prop.child("ClearColorG");
        if (clearColorG)
            clearColorG.text().set(std::to_string(m_settings.clearColor.g).c_str());

        auto clearColorB = prop.child("ClearColorB");
        if (clearColorB)
            clearColorB.text().set(std::to_string(m_settings.clearColor.b).c_str());

        auto framerate = prop.child("TargetFramerate");
        if (framerate)
            framerate.text().set(std::to_string(m_settings.targetFramerate).c_str());
        if (!fpsSettingsSaved && (renderingApi || editorRenderingApi ||
            gameRenderingApi || framerate || defaultSceneNode))
        {
            auto editorMaxFps = prop.child("EditorMaxFPS");
            if (!editorMaxFps) editorMaxFps = prop.append_child("EditorMaxFPS");
            editorMaxFps.text().set(m_settings.editorMaxFps);
            auto gameMaxFps = prop.child("GameMaxFPS");
            if (!gameMaxFps) gameMaxFps = prop.append_child("GameMaxFPS");
            gameMaxFps.text().set(m_settings.gameMaxFps);
            WriteGraphicsSettings(prop, m_settings);
            auto overlay = prop.child("ShowPerformanceOverlay");
            if (!overlay) overlay = prop.append_child("ShowPerformanceOverlay");
            overlay.text().set(m_settings.showPerformanceOverlay);
            auto counters = prop.child("CountGpuWork");
            if (!counters) counters = prop.append_child("CountGpuWork");
            counters.text().set(m_settings.countGpuWorkload);
            auto editorCounters = prop.child("EditorCountGpuWork");
            if (!editorCounters) editorCounters = prop.append_child("EditorCountGpuWork");
            editorCounters.text().set(m_settings.editorCountGpuWorkload);
            auto physicsEngine = prop.child("PhysicsEngine");
            if (!physicsEngine) physicsEngine = prop.append_child("PhysicsEngine");
            physicsEngine.text().set(m_settings.physicsEngine.c_str());
            auto physicsTarget = prop.child("PhysicsTargetMilliseconds");
            if (!physicsTarget) physicsTarget = prop.append_child("PhysicsTargetMilliseconds");
            physicsTarget.text().set(m_settings.physicsTargetMilliseconds);
            auto physicsMaximum = prop.child("PhysicsMaximumSubsteps");
            if (!physicsMaximum) physicsMaximum = prop.append_child("PhysicsMaximumSubsteps");
            physicsMaximum.text().set(m_settings.physicsMaximumSubsteps);
            fpsSettingsSaved = true;
        }

        if (renderingApi || editorRenderingApi || gameRenderingApi)
        {
            auto setBakeValue = [&prop](const char* name, const std::string& value)
            {
                auto node = prop.child(name);
                if (!node) node = prop.append_child(name);
                node.text().set(value.c_str());
            };
            setBakeValue("BakedLightmapResolution",
                std::to_string(m_settings.bakedLighting.lightmapResolution));
            setBakeValue("BakedShadowBias",
                std::to_string(m_settings.bakedLighting.shadowBias));
            setBakeValue("BakedDilationPasses",
                std::to_string(m_settings.bakedLighting.dilationPasses));
            setBakeValue("BakedPreserveSourceEmission",
                m_settings.bakedLighting.accumulate ? "true" : "false");

            auto effectsNode = prop.child("RenderingEffects");
            if (!effectsNode)
                effectsNode = prop.append_child("RenderingEffects");
            effectsNode.remove_attributes();
            {
                const auto& aa = m_settings.renderingEffects.antiAliasing;
                const auto& post = m_settings.renderingEffects.postEffects;
                effectsNode.append_attribute("Fxaa").set_value(aa.fxaa);
                effectsNode.append_attribute("FxaaSubpixel").set_value(aa.fxaaSubpixel);
                effectsNode.append_attribute("FxaaEdgeThreshold").set_value(aa.fxaaEdgeThreshold);
                effectsNode.append_attribute("MsaaSamples").set_value(aa.msaaSamples);
                effectsNode.append_attribute("Taa").set_value(aa.taa);
                effectsNode.append_attribute("TaaFeedback").set_value(aa.taaFeedback);
                effectsNode.append_attribute("TaaMotionFeedback").set_value(aa.taaMotionFeedback);
                effectsNode.append_attribute("TaaSharpen").set_value(aa.taaSharpen);
                effectsNode.append_attribute("TaaFastSettle").set_value(aa.taaFastSettle);
                effectsNode.append_attribute("TaaStillClip").set_value(aa.taaStillClip);
                effectsNode.append_attribute("TaaStillFeedback").set_value(aa.taaStillFeedback);
                effectsNode.append_attribute("TaaStillFloor").set_value(aa.taaStillFloor);
                effectsNode.append_attribute("GrassMinimumWidth").set_value(aa.grassMinimumWidth);
                effectsNode.append_attribute("GrassMinimumPixels").set_value(aa.grassMinimumPixels);
                effectsNode.append_attribute("Bloom").set_value(post.bloom);
                effectsNode.append_attribute("BloomScale").set_value(post.bloomScale);
                effectsNode.append_attribute("AutoExposure").set_value(post.autoExposure);
                effectsNode.append_attribute("ExposureBias").set_value(post.exposureBias);
                effectsNode.append_attribute("ColorGrading").set_value(post.colorGrading);
                effectsNode.append_attribute("GradingStrength").set_value(post.gradingStrength);
                effectsNode.append_attribute("AmbientOcclusion").set_value(post.ambientOcclusion);
                effectsNode.append_attribute("ContactShadows").set_value(post.contactShadows);
                effectsNode.append_attribute("ContactShadowStepScale").set_value(post.contactShadowStepScale);
                effectsNode.append_attribute("ScreenSpaceReflections").set_value(post.screenSpaceReflections);
                effectsNode.append_attribute("ReflectionStepScale").set_value(post.reflectionStepScale);
                effectsNode.append_attribute("ScreenSpaceGI").set_value(post.screenSpaceGI);
                effectsNode.append_attribute("GIStepScale").set_value(post.giStepScale);
                effectsNode.append_attribute("DepthOfField").set_value(post.depthOfField);
                effectsNode.append_attribute("DepthOfFieldSamples").set_value(post.depthOfFieldSamples);
                effectsNode.append_attribute("DepthOfFieldHalfResolution").set_value(post.depthOfFieldHalfResolution);
                effectsNode.append_attribute("MotionBlur").set_value(post.motionBlur);
                effectsNode.append_attribute("MotionBlurSamples").set_value(post.motionBlurSamples);
                effectsNode.append_attribute("LensEffects").set_value(post.lensEffects);
                effectsNode.append_attribute("PhysicalExposure").set_value(post.physicalExposure);
            }

            auto shadowNode = prop.child("RealtimeShadows");
            if (!shadowNode)
                shadowNode = prop.append_child("RealtimeShadows");
            shadowNode.remove_attributes();
            shadowNode.append_attribute("Quality").set_value(
                static_cast<uint32_t>(m_settings.realtimeShadows.quality));
            shadowNode.append_attribute("Enabled").set_value(
                m_settings.realtimeShadows.enabled);
            shadowNode.append_attribute("MaximumLights").set_value(
                m_settings.realtimeShadows.maximumShadowedLights);
            shadowNode.append_attribute("DirectionalResolution").set_value(
                m_settings.realtimeShadows.directionalResolution);
            shadowNode.append_attribute("DirectionalCascades").set_value(
                m_settings.realtimeShadows.directionalCascadeCount);
            shadowNode.append_attribute(
                "DirectionalCascadeCasterBudget").set_value(
                    m_settings.realtimeShadows
                        .directionalCascadeCasterBudget);
            shadowNode.append_attribute("DirectionalDistance").set_value(
                m_settings.realtimeShadows.directionalDistance);
            shadowNode.append_attribute("DirectionalFarDistance").set_value(
                m_settings.realtimeShadows.directionalFarDistance);
            shadowNode.append_attribute("GrassCasterDistance").set_value(
                m_settings.realtimeShadows.grassCasterDistance);
            shadowNode.append_attribute("FoliageCasterDistance").set_value(
                m_settings.realtimeShadows.foliageCasterDistance);
            shadowNode.append_attribute("ContentRefreshFrames").set_value(
                m_settings.realtimeShadows.contentRefreshFrames);
            shadowNode.append_attribute("FarRegionRefreshFrames").set_value(
                m_settings.realtimeShadows.farRegionRefreshFrames);
            shadowNode.append_attribute("MovingRefreshFrames").set_value(
                m_settings.realtimeShadows.movingRefreshFrames);
            shadowNode.append_attribute("PcfRadius").set_value(
                m_settings.realtimeShadows.pcfRadius);
            shadowNode.append_attribute("SoftBlockerTaps").set_value(
                m_settings.realtimeShadows.softBlockerTaps);
            shadowNode.append_attribute("SoftFilterTaps").set_value(
                m_settings.realtimeShadows.softFilterTaps);
            shadowNode.append_attribute("SoftMaximumRadius").set_value(
                m_settings.realtimeShadows.softMaximumRadius);
            shadowNode.append_attribute("CascadeSplitLambda").set_value(
                m_settings.realtimeShadows.cascadeSplitLambda);
            shadowNode.append_attribute("CascadeTransitionFraction").set_value(
                m_settings.realtimeShadows.cascadeTransitionFraction);

            auto distanceNode = prop.child("DistanceLighting");
            if (!distanceNode)
                distanceNode = prop.append_child("DistanceLighting");
            distanceNode.remove_attributes();
            distanceNode.append_attribute("Enabled").set_value(
                m_settings.distanceLighting.enabled);
            distanceNode.append_attribute("MaximumDistance").set_value(
                m_settings.distanceLighting.maximumDistance);
            distanceNode.append_attribute("MaximumRealtimeLights").set_value(
                m_settings.distanceLighting.maximumRealtimeLights);
            distanceNode.append_attribute("ClusteredLighting").set_value(
                m_settings.distanceLighting.clusteredLighting);
            distanceNode.append_attribute("ClusterTileSize").set_value(
                m_settings.distanceLighting.clusterTileSize);
            distanceNode.append_attribute("ClusterDepthSlices").set_value(
                m_settings.distanceLighting.clusterDepthSlices);
            distanceNode.append_attribute("MaximumLightsPerCluster").set_value(
                m_settings.distanceLighting.maximumLightsPerCluster);
            while (auto bandNode = distanceNode.child("Band"))
                distanceNode.remove_child(bandNode);
            for (const auto& band : m_settings.distanceLighting.bands)
            {
                auto bandNode = distanceNode.append_child("Band");
                bandNode.append_attribute("Name").set_value(band.name.c_str());
                bandNode.append_attribute("EndDistance").set_value(band.endDistance);
                bandNode.append_attribute("MaxRealtimeLights").set_value(
                    band.maxRealtimeLights);
                bandNode.append_attribute("NormalMapping").set_value(
                    band.normalMapping);
                bandNode.append_attribute("ParallaxMapping").set_value(
                    band.parallaxMapping);
                bandNode.append_attribute("SubsurfaceScattering").set_value(
                    band.subsurfaceScattering);
                bandNode.append_attribute("EnvironmentDiffuse").set_value(
                    band.environmentDiffuse);
                bandNode.append_attribute("Reflections").set_value(
                    band.reflections);
                bandNode.append_attribute("RealtimeShadows").set_value(
                    band.realtimeShadows);
                bandNode.append_attribute("ShadowDistanceScale").set_value(
                    band.shadowDistanceScale);
                bandNode.append_attribute("MaximumShadowPcfRadius").set_value(
                    band.maximumShadowPcfRadius);
                bandNode.append_attribute("MinimumProjectedPixels").set_value(
                    band.minimumProjectedPixels);
            }

            auto layersNode = prop.child("Layers");
            if (!layersNode)
                layersNode = prop.append_child("Layers");
            while (auto layerNode = layersNode.child("Layer"))
                layersNode.remove_child(layerNode);
            for (const auto& layer : m_settings.layers)
            {
                auto layerNode = layersNode.append_child("Layer");
                layerNode.append_attribute("Name").set_value(layer.name.c_str());
                layerNode.append_attribute("LodDistanceScale").set_value(
                    layer.lodDistanceScale);
                layerNode.append_attribute("BudgetWeight").set_value(
                    layer.budgetWeight);
            }
            auto sortingNode = prop.child("SortingLayers");
            if (!sortingNode)
                sortingNode = prop.append_child("SortingLayers");
            while (auto layerNode = sortingNode.child("SortingLayer"))
                sortingNode.remove_child(layerNode);
            for (const auto& layer : m_settings.sortingLayers)
            {
                auto layerNode = sortingNode.append_child("SortingLayer");
                layerNode.append_attribute("Name").set_value(layer.name.c_str());
                layerNode.append_attribute("Order").set_value(layer.order);
            }
            auto budgetNode = prop.child("DetailBudget");
            if (!budgetNode)
                budgetNode = prop.append_child("DetailBudget");
            budgetNode.remove_attributes();
            budgetNode.append_attribute("Enabled").set_value(
                m_settings.detailBudget.enabled);
            budgetNode.append_attribute("GeometryBudgetMs").set_value(
                m_settings.detailBudget.geometryBudgetMs);
            budgetNode.append_attribute("CpuRenderBudgetMs").set_value(
                m_settings.detailBudget.cpuRenderBudgetMs);
            budgetNode.append_attribute("MinimumScale").set_value(
                m_settings.detailBudget.minimumScale);
            budgetNode.append_attribute("MaximumScale").set_value(
                m_settings.detailBudget.maximumScale);
            budgetNode.append_attribute("ResponseSeconds").set_value(
                m_settings.detailBudget.responseSeconds);
            budgetNode.append_attribute("TextureBudgetEnabled").set_value(
                m_settings.detailBudget.textureBudgetEnabled);
            budgetNode.append_attribute("TextureBudgetMiB").set_value(
                m_settings.detailBudget.textureBudgetMiB);
            budgetNode.append_attribute("ExtendedTextureBudget").set_value(
                m_settings.detailBudget.extendedTextureBudget);
            budgetNode.append_attribute("GeometryMemoryBudgetEnabled").set_value(
                m_settings.detailBudget.geometryBudgetEnabled);

            if (auto oldProfiles = prop.child("VideoProfiles"))
                prop.remove_child(oldProfiles);
            auto profilesNode = prop.append_child("VideoProfiles");
            profilesNode.append_attribute("Active").set_value(
                m_settings.activeVideoProfile.c_str());
            for (const auto& profile : m_settings.videoProfiles)
            {
                auto node = profilesNode.append_child("Profile");
                node.append_attribute("Name").set_value(profile.name.c_str());
                node.append_attribute("QualityPreset").set_value(profile.qualityPreset);
                node.append_attribute("Width").set_value(profile.width);
                node.append_attribute("Height").set_value(profile.height);
                node.append_attribute("MaxFps").set_value(profile.maxFps);
                node.append_attribute("TextureBudgetMiB").set_value(profile.textureBudgetMiB);
                node.append_attribute("CpuWorkers").set_value(profile.cpuWorkers);
                node.append_attribute("CpuLoadMs").set_value(profile.cpuLoadMs);
                node.append_attribute("GpuLoadMs").set_value(profile.gpuLoadMs);
            }

            auto cacheNode = prop.child("MaterialCache");
            if (!cacheNode)
                cacheNode = prop.append_child("MaterialCache");
            cacheNode.remove_attributes();
            cacheNode.append_attribute("RenderMaterialCache").set_value(
                m_settings.materialCache.renderMaterialCache);
            cacheNode.append_attribute("DescriptorSetsPerPool").set_value(
                m_settings.materialCache.descriptorSetsPerPool);
            cacheNode.append_attribute("DescriptorCacheLimit").set_value(
                m_settings.materialCache.descriptorCacheLimit);
        }

        auto modeNode = prop.child("AspectRatioMode");
        if (modeNode)
        {
            const char* modeStr = "";
            switch (m_settings.aspectRatioMode)
            {
                case Engine::Model::ProjectSettings::AspectRatioMode::Free: modeStr = "Free"; break;
                case Engine::Model::ProjectSettings::AspectRatioMode::Locked: modeStr = "Locked"; break;
                case Engine::Model::ProjectSettings::AspectRatioMode::Hardcoded: modeStr = "Hardcoded"; break;
            }
            modeNode.text().set(modeStr);
        }

        auto aspectNode = prop.child("GameAspectRatio");
        if (aspectNode)
            aspectNode.text().set(std::to_string(m_settings.gameAspectRatio).c_str());

        auto widthNode = prop.child("GameWindowWidth");
        if (widthNode)
            widthNode.text().set(std::to_string(m_settings.gameWindowWidth).c_str());

        auto heightNode = prop.child("GameWindowHeight");
        if (heightNode)
            heightNode.text().set(std::to_string(m_settings.gameWindowHeight).c_str());

        auto lbR = prop.child("LetterboxColorR");
        if (lbR)
            lbR.text().set(std::to_string(m_settings.letterboxColor.r).c_str());

        auto lbG = prop.child("LetterboxColorG");
        if (lbG)
            lbG.text().set(std::to_string(m_settings.letterboxColor.g).c_str());

        auto lbB = prop.child("LetterboxColorB");
        if (lbB)
            lbB.text().set(std::to_string(m_settings.letterboxColor.b).c_str());

        auto lbA = prop.child("LetterboxColorA");
        if (lbA)
            lbA.text().set(std::to_string(m_settings.letterboxColor.a).c_str());
    }

    bool codeEditorSaved = false;
    for (auto prop : projectNode.children("PropertyGroup"))
    {
        if (auto codeEditor = prop.child("CodeEditor"))
        {
            codeEditor.text().set(m_settings.codeEditor.c_str());
            codeEditorSaved = true;
        }
    }
    if (!codeEditorSaved)
    {
        auto prop = projectNode.child("PropertyGroup");
        if (!prop) prop = projectNode.append_child("PropertyGroup");
        prop.append_child("CodeEditor").text().set(
            m_settings.codeEditor.c_str());
    }

    if (!fpsSettingsSaved)
    {
        auto prop = projectNode.child("PropertyGroup");
        if (!prop) prop = projectNode.append_child("PropertyGroup");
        prop.append_child("EditorMaxFPS").text().set(m_settings.editorMaxFps);
        prop.append_child("GameMaxFPS").text().set(m_settings.gameMaxFps);
        WriteGraphicsSettings(prop, m_settings);
        prop.append_child("ShowPerformanceOverlay").text().set(m_settings.showPerformanceOverlay);
        prop.append_child("CountGpuWork").text().set(m_settings.countGpuWorkload);
        prop.append_child("EditorCountGpuWork").text().set(m_settings.editorCountGpuWorkload);
        prop.append_child("PhysicsEngine").text().set(m_settings.physicsEngine.c_str());
        prop.append_child("PhysicsTargetMilliseconds").text().set(
            m_settings.physicsTargetMilliseconds);
        prop.append_child("PhysicsMaximumSubsteps").text().set(
            m_settings.physicsMaximumSubsteps);
    }
}

bool PreferencesView::SaveSettings()
{
    try
    {
        pugi::xml_document doc;
        
        // Load existing XML
        if (!doc.load_file(m_projFilePath.c_str()))
        {
            std::cerr << "Failed to load project file for saving" << std::endl;
            return false;
        }

        auto projectNode = doc.child("Project");
        if (!projectNode)
            return false;

        WriteSettings(projectNode);

        // Save to file
        if (!doc.save_file(m_projFilePath.c_str()))
        {
            std::cerr << "Failed to save project file" << std::endl;
            return false;
        }

        m_hasUnsavedSettings = false;
        std::cout << "Project settings saved successfully" << std::endl;
        return true;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Error saving project settings: " << e.what() << std::endl;
        return false;
    }
}
}
