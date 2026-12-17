#include "pch.h"
#include "Editor/Tools/AssetBake.h"

#include "Editor/Core/View/Views/ConsoleView.h"
#include "Editor/State/EditorState.h"
#include "Editor/Tools/AssetGeneratorRunner.h"
#include "Editor/Tools/Bake/BakeContext.h"
#include "Editor/Tools/WrittenAssets.h"

#include <cstdio>

namespace Engine::Editor
{
namespace
{
void Log(EditorState& state, ConsoleView::Level level, const std::string& text)
{
    if (auto* console = state.GetConsole()) console->AddLog(level, "[Bake] " + text);
}
}

AssetBake& EditorState::GetAssetBake()
{
    if (!m_assetBake) m_assetBake = std::make_shared<AssetBake>();
    return *m_assetBake;
}

AssetBake::~AssetBake()
{
    // The future's destructor waits for the thread.
    m_cancel = true;
}

bool AssetBake::Start(EditorState& state, std::string label, Work work, std::string& error)
{
    if (IsRunning()) { error = "'" + m_label + "' is still running. 'engine job wait' waits for it, 'engine job cancel' stops it."; return false; }
    m_label = std::move(label);
    m_cancel = false;
    m_fraction = 0.f;
    m_stage.clear();
    m_message.clear();
    m_written.clear();
    m_started = std::chrono::steady_clock::now();
    m_job = std::async(std::launch::async, [this, work = std::move(work)]
    {
        try
        {
            Bake::Context context(m_cancel, [this](float fraction, const std::string& stage)
                {
                    std::lock_guard lock(m_mutex);
                    m_fraction = fraction;
                    m_stage = stage;
                }, [this](const std::string& line)
                {
                    std::lock_guard lock(m_mutex);
                    m_lines.push_back(line);
                });
            bool done = false;
            try { m_message = work(context); done = true; }
            catch (const Bake::Cancelled&) { m_message = "Cancelled. What it had written stays."; }
            catch (const std::exception& failure) { m_message = failure.what(); }
            m_written = context.Written();
            return done;
        }
        catch (const std::exception& failure) { m_message = failure.what(); return false; }
    });
    Log(state, ConsoleView::Level::Build, m_label + " started");
    return true;
}

void AssetBake::Update(EditorState& state)
{
    if (!IsRunning()) return;
    const bool ended = m_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    std::vector<std::string> lines;
    {
        std::lock_guard lock(m_mutex);
        lines.swap(m_lines);
    }
    for (const auto& line : lines) Log(state, ConsoleView::Level::Build, "  " + line);
    if (!ended) return;
    m_succeeded = m_job.get();
    ++m_finished;
    // A project's bake may also write into the engine's assets.
    const AssetGeneratorRunner folders;
    std::vector<std::filesystem::path> engine, project;
    for (const auto& file : m_written)
    {
        std::error_code ignored;
        const auto path = std::filesystem::weakly_canonical(file, ignored);
        const auto inside = path.lexically_relative(folders.ProjectAssetsRoot());
        (inside.empty() || *inside.begin() == ".." ? engine : project).push_back(path);
    }
    ReloadWrittenAssets(state, project, folders.ProjectAssetsRoot(), true);
    ReloadWrittenAssets(state, engine, folders.AssetsRoot(), true);
    char seconds[32];
    std::snprintf(seconds, sizeof(seconds), " (%.1f s, ", Seconds());
    Log(state, m_succeeded ? ConsoleView::Level::Build : m_cancel ? ConsoleView::Level::Info : ConsoleView::Level::Error,
        m_label + (m_succeeded ? ": " : " did not finish: ") + m_message + seconds + std::to_string(m_written.size()) + " files written)");
}

std::string AssetBake::Stage() const
{
    std::lock_guard lock(m_mutex);
    return m_stage;
}
}
