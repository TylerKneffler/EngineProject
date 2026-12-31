#include "pch.h"
#include "Editor/Core/View/Views/PreferencesView.h"

#include "Editor/Export/GameExporter.h"
#include "Editor/UI/IEditorUi.h"

namespace Engine::Editor
{
namespace
{
bool EditText(IEditorUi& ui, const char* label, std::string& text)
{
    char buffer[260]{};
    std::snprintf(buffer, sizeof(buffer), "%s", text.c_str());
    if (!ui.InputText(label, buffer, sizeof(buffer))) return false;
    text = buffer;
    return true;
}
}

// One page for all systems: choose one, then its renderers, quality and export.
void PreferencesView::DrawBuildTargetsSection(IEditorUi& ui)
{
    using Engine::Model::BuildTargetProfiles;
    using Engine::Model::BuildTargetTable;
    const auto& table = BuildTargetTable();
    ui.Label("Build Targets");
    ui.Separator();
    std::vector<std::string> labels;
    std::vector<const char*> items;
    int selected = 0;
    for (size_t i = 0; i < table.size(); ++i)
    {
        labels.push_back(table[i].name + (table[i].notReady.empty() ? "" : " (not ready)"));
        if (table[i].name == m_buildTarget) selected = static_cast<int>(i);
    }
    for (const auto& label : labels) items.push_back(label.c_str());
    if (ui.Combo("Build Target", &selected, items.data(), static_cast<int>(items.size())))
        m_buildTarget = table[static_cast<size_t>(std::clamp(selected, 0, static_cast<int>(table.size()) - 1))].name;
    ui.Tooltip("The system the game is exported for. Each has renderers and settings of its own.");
    const auto& info = *Engine::Model::FindBuildTargetInfo(m_buildTarget);
    auto* target = Engine::Model::FindBuildTarget(m_settings.buildTargets, m_buildTarget);
    if (!target) return;
    if (!info.notReady.empty()) ui.DisabledLabel((info.notReady + " Its settings can be made already.").c_str());

    ui.Spacing();
    ui.Label("Renderers in the exported game");
    ui.PushId(m_buildTarget.c_str());
    // The included ones in their order, then the rest.
    std::vector<std::string> rows = target->renderers;
    for (const auto& renderer : info.renderers) if (!target->HasRenderer(renderer)) rows.push_back(renderer);
    for (const auto& renderer : rows)
    {
        ui.PushId(renderer.c_str());
        bool included = target->HasRenderer(renderer);
        const bool first = included && target->renderers.front() == renderer;
        // A game needs one.
        ui.BeginDisabled(included && target->renderers.size() == 1);
        if (ui.Checkbox(renderer.c_str(), &included))
        {
            auto& list = target->renderers;
            if (included) list.push_back(renderer);
            else list.erase(std::remove(list.begin(), list.end(), renderer), list.end());
            NotifyChanged();
        }
        ui.EndDisabled();
        if (first)
        {
            ui.SameLine();
            ui.DisabledLabel("tried first");
        }
        else if (included)
        {
            ui.SameLine();
            if (ui.Button("Try first"))
            {
                auto& list = target->renderers;
                list.erase(std::remove(list.begin(), list.end(), renderer), list.end());
                list.insert(list.begin(), renderer);
                NotifyChanged();
            }
        }
        ui.PopId();
    }
    ui.PopId();

    std::vector<const char*> profiles;
    int profile = 0;
    for (const auto& [value, name] : BuildTargetProfiles())
    {
        if (value == target->graphicsProfile) profile = static_cast<int>(profiles.size());
        profiles.push_back(name.c_str());
    }
    if (ui.Combo("Graphics Profile", &profile, profiles.data(), static_cast<int>(profiles.size())))
    {
        target->graphicsProfile = BuildTargetProfiles()[static_cast<size_t>(std::clamp(profile, 0, static_cast<int>(profiles.size()) - 1))].first;
        NotifyChanged();
    }
    ui.Tooltip("Project uses the one chosen under Rendering.");

    if (info.windows.size() > 1)
    {
        std::vector<const char*> windows;
        int window = 0;
        for (const auto& name : info.windows)
        {
            if (name == target->window) window = static_cast<int>(windows.size());
            windows.push_back(name.c_str());
        }
        if (ui.Combo("Window and Input", &window, windows.data(), static_cast<int>(windows.size())))
        {
            target->window = info.windows[static_cast<size_t>(std::clamp(window, 0, static_cast<int>(windows.size()) - 1))];
            NotifyChanged();
        }
        ui.Tooltip("What opens the game's window and reads keyboard, mouse, touch and controllers. Win32 is Windows' own. "
            "SDL3 is a library that every other system uses, and knows more controllers than Xbox ones. "
            "ENGINE_GAME_WINDOW=Win32/SDL3 overrides it for a run.");
    }
    else ui.DisabledLabel(("Window and input: " + info.windows.front()).c_str());

    if (info.HasAppId())
    {
        if (EditText(ui, "App ID", target->appId)) NotifyChanged();
        ui.Tooltip("The name the system and the shop know the game by, such as com.mystudio.mygame. "
            "Keep it once players have the game: with another one it is another game to them.");
        if (const std::string problem = Engine::Model::AppIdProblem(target->appId); !target->appId.empty() && !problem.empty())
            ui.ColoredLabel(problem.c_str(), EditorUiColor{1.f,.35f,.35f,1.f});
    }
    if (info.IsPhone())
    {
        std::vector<const char*> orientations;
        int orientation = 0;
        for (const auto& name : Engine::Model::BuildTargetOrientations())
        {
            if (name == target->orientation) orientation = static_cast<int>(orientations.size());
            orientations.push_back(name.c_str());
        }
        if (ui.Combo("Orientation", &orientation, orientations.data(), static_cast<int>(orientations.size())))
        {
            target->orientation = orientations[static_cast<size_t>(std::clamp(orientation, 0, static_cast<int>(orientations.size()) - 1))];
            NotifyChanged();
        }
        ui.Tooltip("How the picture stands on the phone. Any follows how it is held.");
    }
    if (info.HasIcon())
    {
        if (EditText(ui, "Icon", target->icon)) NotifyChanged();
        ui.Tooltip("A square picture (PNG, best 512 x 512 or larger) in the project folder, such as Assets/Startup/Icon.png. "
            "The export makes every size from it. Empty: the system's usual icon.");
        std::error_code failed;
        if (!target->icon.empty() && !m_projFilePath.empty() && !std::filesystem::is_regular_file(
            std::filesystem::path(m_projFilePath).parent_path() / std::filesystem::u8path(target->icon), failed))
            ui.ColoredLabel("There is no such file in the project folder.", EditorUiColor{1.f,.35f,.35f,1.f});
        if (!target->icon.empty())
        {
            if (ui.Button("Use This Icon for Every Target"))
            {
                const std::string icon = target->icon;
                for (auto& other : m_settings.buildTargets)
                    if (const auto* its = Engine::Model::FindBuildTargetInfo(other.name); its && its->HasIcon()) other.icon = icon;
                NotifyChanged();
            }
        }
    }

    ui.Spacing();
    ui.Separator();
    const bool noProject = m_projFilePath.empty();
    if (noProject) ui.DisabledLabel("Exporting needs a project file.");
    else ui.DisabledLabel(("Output: " + GameExportFolder(m_projFilePath, m_buildTarget).string()).c_str());
    ui.BeginDisabled(m_exporting || noProject || !info.notReady.empty());
    if (ui.Button("Export Game", 150.f, 34.f)) StartGameExport(m_buildTarget);
    ui.EndDisabled();
    ui.Tooltip("Saves the project settings, builds the Release game and packages it with its assets and shaders. "
        "The output folder is replaced.");
    std::error_code ignored;
    ui.SameLine();
    ui.BeginDisabled(m_exporting || noProject || !std::filesystem::is_regular_file(ExportedGame(m_projFilePath, m_buildTarget), ignored));
    if (ui.Button("Run Exported Game", 170.f, 34.f))
    {
        m_exportStatus = RunExportedGame(m_projFilePath, m_buildTarget);
        m_exportSucceeded = m_exportStatus.empty();
    }
    ui.EndDisabled();

    const ExportStatus status = GetExportStatus(Export::Game);
    if (m_exporting)
    {
        ui.Spacing();
        ui.Label((m_exportTarget + ": " + status.message).c_str());
        ui.Progress(status.fraction);
        if (ui.Button("Stop")) CancelExport(Export::Game);
        ui.DisabledLabel("Build details: export-build.log");
    }
    else if (!status.message.empty())
    {
        ui.Spacing();
        ui.ColoredLabel(status.message.c_str(), status.succeeded
            ? EditorUiColor{.35f,.85f,.45f,1.f} : EditorUiColor{1.f,.35f,.35f,1.f});
    }
}

void PreferencesView::StartGameExport(const std::string& name)
{
    if (m_exporting || m_projFilePath.empty()) return;
    m_exportSucceeded = false;
    const auto* target = Engine::Model::FindBuildTarget(m_settings.buildTargets, name);
    if (!target)
    {
        m_exportStatus = "Unknown build target " + name + ".";
        return;
    }
    if (!SaveSettings())
    {
        m_exportStatus = "Save the project settings before exporting.";
        return;
    }
    m_exporting = true;
    m_exportTarget = name;
    m_exportStatus.clear();
    m_exportProgress = std::make_shared<GameExportProgress>();
    m_exportFuture = std::async(std::launch::async,
        [project = m_projFilePath, settings = *target, progress = m_exportProgress]()
        { return ExportGame(project, settings, *progress); });
}

void PreferencesView::UpdateGameExport()
{
    if (!m_exporting || !m_exportFuture.valid() ||
        m_exportFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    const auto result = m_exportFuture.get();
    m_exporting = false;
    m_exportSucceeded = result.first;
    m_exportStatus = result.second;
}
}
