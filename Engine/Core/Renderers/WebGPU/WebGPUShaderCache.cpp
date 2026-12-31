#include "pch.h"
#if defined(ENGINE_WEBGPU_ENABLED) && !defined(__EMSCRIPTEN__)
#include "Core/Platform/Files.h"
#include "Core/Renderers/WebGPU/WebGPUDevice.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>

namespace Engine::Renderers
{
namespace
{
namespace fs = std::filesystem;

fs::path CacheFile(std::string_view key)
{
    static const fs::path directory = []
    {
        const char* enabled = std::getenv("ENGINE_SHADER_CACHE");
        if (enabled && enabled[0] == '0') return fs::path();
        std::error_code error;
        const char* chosen = std::getenv("ENGINE_SHADER_CACHE_DIR");
        fs::path result = chosen && *chosen ? fs::path(chosen) : fs::temp_directory_path(error) / "EngineShaderCache";
        result /= "WebGPU";
        fs::create_directories(result, error);
        return fs::is_directory(result, error) ? result : fs::path();
    }();
    if (directory.empty()) return {};
    char name[40];
    std::snprintf(name, sizeof(name), "%016zx-%zx.bin", std::hash<std::string_view>{}(key), key.size());
    return directory / name;
}

// A file is the key, then what was stored: two keys with one hash are told apart.
size_t Load(std::span<const std::byte> keyData, std::span<std::byte> value)
{
    const std::string_view key(reinterpret_cast<const char*>(keyData.data()), keyData.size());
    const fs::path file = CacheFile(key);
    std::error_code error;
    const uintmax_t size = file.empty() ? 0 : fs::file_size(file, error);
    if (error || size <= key.size()) return 0;
    std::ifstream stream(file, std::ios::binary);
    std::string stored(key.size(), '\0');
    if (!stream.read(stored.data(), std::streamsize(key.size())) || stored != key) return 0;
    const size_t found = size_t(size) - key.size();
    // Asked first without a place to put it, for the size.
    if (value.empty()) return found;
    if (value.size() < found || !stream.read(reinterpret_cast<char*>(value.data()), std::streamsize(found))) return 0;
    return found;
}

void Store(std::span<const std::byte> key, std::span<const std::byte> value)
{
    const fs::path file = CacheFile({ reinterpret_cast<const char*>(key.data()), key.size() });
    if (file.empty()) return;
    static std::atomic<uint32_t> number{0};
    fs::path part = file;
    part += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
        std::to_string(++number) + ".tmp";
    std::ofstream stream(part, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(key.data()), std::streamsize(key.size()));
    stream.write(reinterpret_cast<const char*>(value.data()), std::streamsize(value.size()));
    stream.close();
    std::error_code error;
    if (!stream || !Engine::Core::PutFileInPlace(part, file)) fs::remove(part, error);
}
}

void KeepWebGPUShaders(wgpu::DawnCacheDeviceDescriptor& description)
{
    description.isolationKey = "Engine";
    description.SetDawnLoadCacheDataCallback(&Load);
    description.SetDawnStoreCacheDataCallback(&Store);
}
}
#endif
