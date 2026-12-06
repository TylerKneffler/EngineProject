#include "pch.h"
#include "Core/Scene/SceneReadAudit.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

namespace Engine::Scene
{
namespace
{
struct Key
{
    const char* kind;
    const char* type;
    void* frames[3];
    bool operator<(const Key& other) const
    {
        return std::tie(kind, type, frames[0], frames[1], frames[2]) <
            std::tie(other.kind, other.type, other.frames[0], other.frames[1], other.frames[2]);
    }
};
struct State
{
    std::mutex mutex;
    std::map<Key, uint64_t> reads;
    uint64_t frames = 0;
    std::string path;
    bool enabled = false;
    State()
    {
        if (const char* value = std::getenv("ENGINE_RECORDING_READ_AUDIT"); value && *value)
        {
            path = value;
            enabled = true;
            std::atexit([] { SceneReadAudit::s_active = false; Write(); });
        }
    }
    static State& Get() { static State state; return state; }
    static std::string Describe(HANDLE process, void* address)
    {
        if (!address) return "";
        char buffer[sizeof(SYMBOL_INFO) + 1024]{};
        auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 1023;
        DWORD64 displacement = 0;
        std::string text = SymFromAddr(process, DWORD64(address), &displacement, symbol) ? symbol->Name : "?";
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisplacement = 0;
        if (SymGetLineFromAddr64(process, DWORD64(address), &lineDisplacement, &line) && line.FileName)
        {
            std::string file = line.FileName;
            if (const auto slash = file.find_last_of("\\/"); slash != std::string::npos) file.erase(0, slash + 1);
            text += " (" + file + ":" + std::to_string(line.LineNumber) + ")";
        }
        return text;
    }
    static void Write()
    {
        auto& state = Get();
        std::lock_guard lock(state.mutex);
        FILE* out = std::fopen(state.path.c_str(), "w");
        if (!out) return;
        const HANDLE process = GetCurrentProcess();
        static bool symbols = false;
        if (!symbols)
        {
            SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
            SymInitialize(process, nullptr, TRUE);
            symbols = true;
        }
        std::fprintf(out, "# frames\t%llu\n", static_cast<unsigned long long>(state.frames));
        const double frames = double(state.frames ? state.frames : 1);
        for (const auto& [key, count] : state.reads)
            std::fprintf(out, "%.3f\t%s\t%s\t%s\t%s\t%s\n", double(count) / frames, key.kind, key.type,
                Describe(process, key.frames[0]).c_str(), Describe(process, key.frames[1]).c_str(),
                Describe(process, key.frames[2]).c_str());
        std::fclose(out);
    }
};
}

void SceneReadAudit::Begin()
{
    auto& state = State::Get();
    if (!state.enabled) return;
    { std::lock_guard lock(state.mutex); ++state.frames; }
    s_active = true;
}

void SceneReadAudit::End()
{
    if (!s_active.exchange(false)) return;
    // Rewritten every 256 frames: the game does not always leave through exit().
    auto& state = State::Get();
    uint64_t frames = 0;
    { std::lock_guard lock(state.mutex); frames = state.frames; }
    if (frames % 256 == 0) State::Write();
}

void SceneReadAudit::Record(const char* kind, const char* type)
{
    auto& state = State::Get();
    Key key{kind, type, {}};
    // Frame 0 is this function, 1 the hook's (inlined) site.
    CaptureStackBackTrace(1, 3, key.frames, nullptr);
    std::lock_guard lock(state.mutex);
    ++state.reads[key];
}
}
