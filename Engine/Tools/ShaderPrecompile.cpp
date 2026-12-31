// Compiles the shaders the engine has asked for into the shader cache ahead
// of the next launch, so a shader edit costs build time rather than a stall
// at startup (Object.hlsl takes minutes per variant at full optimization).
//
// The requests come from the cache's requests.txt, which the engine writes
// as it compiles (D3DShaderCache): each with the working directory, path,
// entry point, target and flags it used, since the cache key includes the
// preprocessed text and that names files as the request did. Requests whose
// file is gone are skipped; ones already cached cost a preprocess. They run
// in parallel. Runs after Editor and Game build (CMakeLists.txt);
// ENGINE_SHADER_PRECOMPILE=0 skips it.
//
// Usage: ShaderPrecompile [--list]
//        ShaderPrecompile --package <DirectX12;DirectX11>
//
// --package compiles the shaders of an exported game, whose folder is the
// working directory, into CompiledShaders there (GameExporter.cpp), so that a
// player's first start compiles nothing. It finds the shaders and their entry
// points by itself. Compiles are cached as above: the next export is quick.

#include "Core/Renderers/D3DShaderCache.h"

#include "Core/Platform/WinApi.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

using Engine::Renderers::D3DShaderCache;

namespace
{
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

int Package(const std::string& renderers)
{
    struct Job { std::string file, entry, target; bool required = false; };
    std::vector<Job> jobs;
    const bool dx12 = renderers.find("DirectX12") != std::string::npos, dx11 = renderers.find("DirectX11") != std::string::npos;
    const bool model6 = dx12 && D3DShaderCache::DxcAvailable();
    if (dx12 && !model6) std::printf("ShaderPrecompile: no dxcompiler.dll here; DirectX 12 uses shader model 5 like DirectX 11.\n");
    const auto add = [&](const std::string& file, const std::string& entry, bool postProcess, bool required) {
        std::string stage = D3DShaderCache::StageOf(entry);
        for (char& c : stage) c = static_cast<char>(c + ('a' - 'A'));
        // Post-processing is shader model 5 in DirectX 12 too.
        if (dx11 || (dx12 && (!model6 || postProcess))) jobs.push_back({ file, entry, stage + "_5_0", required });
        if (model6 && !postProcess) jobs.push_back({ file, entry, stage + "_6_0", required });
    };
    const auto shaders = [](const char* root) {
        std::vector<fs::path> files;
        std::error_code error;
        if (fs::is_directory(root, error))
            for (const auto& file : fs::recursive_directory_iterator(root, error))
                if (file.path().extension() == ".hlsl") files.push_back(file.path());
        return files;
    };
    // The engine's own shaders, all entry points.
    for (const auto& file : shaders("Engine/Shaders"))
        for (const auto& entry : D3DShaderCache::EntryPoints(file.string()))
            add(file.string(), entry, file.stem() == "PostProcess", false);
    // Material shaders: the entry points a mesh is drawn with
    // (SceneRendererMaterialShaders.cpp), also those of an included shader.
    for (const char* root : { "Assets", "Engine/Core/Assets" })
        for (const auto& file : shaders(root))
        {
            const auto entries = D3DShaderCache::EntryPoints(file.string());
            const auto has = [&](const char* name) { return std::find(entries.begin(), entries.end(), name) != entries.end(); };
            if (!has("VSMain") || !has("PSMain")) continue;
            for (const char* entry : { "VSMain", "PSMain", "VSTerrainMain", "VSSurfaceMain" }) if (has(entry)) add(file.string(), entry, false, true);
        }

    const auto start = std::chrono::steady_clock::now();
    std::atomic<size_t> next{0};
    std::atomic<int> written{0}, failed{0};
    std::mutex print;
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < std::min<size_t>(std::max(1u, std::thread::hardware_concurrency()), jobs.size()); ++t)
        threads.emplace_back([&] {
            for (size_t i; (i = next++) < jobs.size();)
            {
                const auto& job = jobs[i];
                const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_DEBUG | D3DCOMPILE_OPTIMIZATION_LEVEL3;
                std::string message;
                ComPtr<ID3DBlob> code = D3DShaderCache::CompileFromFile(job.file, job.entry.c_str(), job.target.c_str(), flags, message);
                // Shader model 5 keeps names and paths for debuggers: not for players.
                ComPtr<ID3DBlob> stripped;
                if (code && job.target[3] == '5' && SUCCEEDED(D3DStripShader(code->GetBufferPointer(), code->GetBufferSize(),
                    D3DCOMPILER_STRIP_DEBUG_INFO, &stripped))) code = stripped;
                const fs::path output = D3DShaderCache::PackagedFile("CompiledShaders", job.file, job.entry.c_str(), job.target.c_str());
                std::error_code error;
                fs::create_directories(output.parent_path(), error);
                std::ofstream file;
                if (code) file.open(output, std::ios::binary | std::ios::trunc);
                if (code && file.write(static_cast<const char*>(code->GetBufferPointer()), static_cast<std::streamsize>(code->GetBufferSize()))) { ++written; continue; }
                ++failed;
                std::lock_guard lock(print);
                std::printf("ShaderPrecompile: %s %s %s %s\n%s\n", job.required ? "FAILED" : "left out", job.file.c_str(),
                    job.entry.c_str(), job.target.c_str(), message.c_str());
            }
        });
    for (auto& thread : threads) thread.join();
    std::printf("ShaderPrecompile: %d shaders in CompiledShaders in %.1f s, %d not\n", written.load(),
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), failed.load());
    return 0;
}
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::strcmp(argv[1], "--help") == 0)
    {
        std::printf("usage: ShaderPrecompile [--list | --package <DirectX12;DirectX11>]\n--list shows what it would compile.\n--package compiles the shaders of the exported game in this folder.\n");
        return 0;
    }
    if (argc > 2 && std::strcmp(argv[1], "--package") == 0)
    {
        D3DShaderCache::SetRecordRequests(false);
        return Package(argv[2]);
    }
    char skip[8]{};
    if (GetEnvironmentVariableA("ENGINE_SHADER_PRECOMPILE", skip, sizeof(skip)) > 0 && skip[0] == '0')
        return 0;
    const bool list = argc > 1 && std::strcmp(argv[1], "--list") == 0;
    D3DShaderCache::SetRecordRequests(false);
    auto requests = D3DShaderCache::RecordedRequests();
    // Paths are resolved against each request's working directory.
    std::vector<D3DShaderCache::Request> present;
    for (auto& request : requests)
    {
        std::error_code error;
        const std::filesystem::path path = std::filesystem::path(request.filePath).is_absolute()
            ? std::filesystem::path(request.filePath)
            : std::filesystem::path(request.directory) / request.filePath;
        if (std::filesystem::exists(path, error)) present.push_back(std::move(request));
    }
    // DX12 compiles shader model 6 with DXC (D3DShaderCache::DxcAvailable):
    // precompile the 6.0 twin of every recorded 5.0 request, as the engine's
    // own warm-up does, instead of the fxc 5.0 variants (minutes each for
    // Object.hlsl). ENGINE_SHADER_DXC=0 keeps the recorded targets (DX11).
    char dxcSetting[8]{};
    const bool dxcOff = GetEnvironmentVariableA("ENGINE_SHADER_DXC", dxcSetting, sizeof(dxcSetting)) > 0 &&
        dxcSetting[0] == '0';
    if (!dxcOff && D3DShaderCache::DxcAvailable())
    {
        std::vector<D3DShaderCache::Request> twins;
        std::set<std::string> listed;
        for (auto& request : present)
        {
            if (request.target.size() == 6 && request.target.compare(2, 4, "_5_0") == 0)
                request.target = request.target.substr(0, 2) + "_6_0";
            if (listed.insert(request.directory + '|' + request.filePath + '|' + request.entryPoint + '|' +
                request.target).second)
                twins.push_back(std::move(request));
        }
        present = std::move(twins);
    }
    if (list)
    {
        for (const auto& r : present)
            std::printf("%s %s %s (in %s) flags 0x%x\n", r.filePath.c_str(), r.entryPoint.c_str(),
                r.target.c_str(), r.directory.c_str(), r.flags);
        return 0;
    }
    if (present.empty())
    {
        std::printf("ShaderPrecompile: no recorded shader requests in %s (run the engine once)\n",
            D3DShaderCache::CacheDirectoryPath().c_str());
        return 0;
    }
    // The working directory is process-wide: group by it, and compile each
    // group's requests in parallel from there.
    std::map<std::string, std::vector<const D3DShaderCache::Request*>> byDirectory;
    for (const auto& request : present) byDirectory[request.directory].push_back(&request);
    const auto start = std::chrono::steady_clock::now();
    std::atomic<int> failed{0}, done{0};
    std::mutex print;
    const unsigned workers = std::max(1u, std::thread::hardware_concurrency());
    for (const auto& [directory, group] : byDirectory)
    {
        std::error_code error;
        std::filesystem::current_path(directory, error);
        if (error) continue;
        std::atomic<size_t> next{0};
        std::vector<std::thread> threads;
        for (unsigned t = 0; t < std::min<size_t>(workers, group.size()); ++t)
            threads.emplace_back([&] {
                for (size_t i; (i = next++) < group.size();)
                {
                    const auto& r = *group[i];
                    const auto begin = std::chrono::steady_clock::now();
                    std::string message;
                    const bool ok = static_cast<bool>(D3DShaderCache::CompileFromFile(
                        r.filePath, r.entryPoint.c_str(), r.target.c_str(), r.flags, message));
                    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
                    ++done;
                    if (!ok) ++failed;
                    // Only real compiles (or failures) are worth a line.
                    if (!ok || seconds > 1.0)
                    {
                        std::lock_guard lock(print);
                        std::printf("ShaderPrecompile: %s %s %s %s (%.1f s)\n", ok ? "compiled" : "FAILED",
                            r.filePath.c_str(), r.entryPoint.c_str(), r.target.c_str(), seconds);
                        if (!ok) std::printf("%s\n", message.c_str());
                    }
                }
            });
        for (auto& thread : threads) thread.join();
    }
    std::printf("ShaderPrecompile: %d shader variants ready in %.1f s%s\n", done.load(),
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(),
        failed ? " (some failed: the engine reports them at launch)" : "");
    // A failed shader is the engine's to report; never fail the build here.
    return 0;
}
