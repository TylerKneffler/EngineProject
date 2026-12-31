#pragma once

#include "Core/Model/Settings/BuildTargets.h"
#include <atomic>
#include <filesystem>
#include <string>
#include <utility>

// Builds a project's Release game for a build target and packages it into
// Export/<Target> of the project. Runs on the thread it is called on, for minutes.
namespace Engine::Editor
{
struct GameExportProgress
{
    std::atomic<float> fraction{ 0.f };
    std::atomic<const char*> stage{ "Preparing export..." };
    std::atomic<bool> cancelled{ false };
};

std::filesystem::path GameExportFolder(const std::filesystem::path& projectFile, const std::string& target);
std::filesystem::path GameExportLog(const std::filesystem::path& projectFile, const std::string& target);
// The exported program; it need not exist.
std::filesystem::path ExportedGame(const std::filesystem::path& projectFile, const std::string& target);

// Who signs the Android app of an app id for a shop: keystore=, alias=, password=, one a line
// (tools/pack_android.py). In this user's own folder: a key must never reach a project or git.
// Without the file the app is a test build.
std::filesystem::path AndroidSigningFile(const std::string& appId);

// Success, and where the game is or what went wrong.
std::pair<bool, std::string> ExportGame(const std::filesystem::path& projectFile,
    const Engine::Model::BuildTargetSettings& target, GameExportProgress& progress);
// Starts the exported game. Empty, or why it did not start.
std::string RunExportedGame(const std::filesystem::path& projectFile, const std::string& target);

// Runs a program without a window, its output appended to the log; setting
// `cancelled` also ends what it started. True when it exits with 0.
bool RunExportCommand(const std::wstring& command, const std::filesystem::path& workingDirectory,
    const std::filesystem::path& logFile, const std::atomic<bool>* cancelled);
}
