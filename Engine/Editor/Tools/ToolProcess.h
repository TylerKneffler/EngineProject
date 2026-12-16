#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Engine::Editor
{
// Runs a console program without a window and waits for it; call it off the
// main thread. Passes on each line it prints (on this thread). Cancelling ends
// it and everything it started. False with the reason in error when it could
// not be started; its exit code otherwise.
bool RunToolProcess(const std::wstring& commandLine, const std::filesystem::path& directory,
    const std::atomic<bool>& cancelled, const std::function<void(const std::string&)>& onLine,
    int& exitCode, std::string& error);

// The same argument back in the started program.
std::wstring QuoteToolArgument(const std::wstring& value);

// Files below `root` written at or after `since`, with two seconds of slack
// for file systems with coarse times.
std::vector<std::filesystem::path> FilesWrittenSince(const std::filesystem::path& root,
    std::filesystem::file_time_type since);
}
