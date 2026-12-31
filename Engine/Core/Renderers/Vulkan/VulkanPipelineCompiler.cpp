#include "pch.h"
#if defined(ENGINE_VULKAN_ENABLED)
#include "Core/Renderers/Vulkan/VulkanPipelineCompiler.h"

#include "Core/Platform/Files.h"
#include "Core/Platform/Process.h"
#include "Core/Renderers/Vulkan/VulkanPipelineStateBuilder.h"

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

namespace Engine::Renderers
{
namespace
{
#ifndef _WIN32
uint64_t HashOf(const char* data, size_t size)
{
    uint64_t hash = 14695981039346656037ull;
    for (size_t index = 0; index < size; ++index) hash = (hash ^ static_cast<unsigned char>(data[index])) * 1099511628211ull;
    return hash;
}
#endif

class Compiler
{
public:
    static Compiler& Get()
    {
        // Never destroyed: its threads wait for work until the program ends, and a pipeline may end late.
        static Compiler& compiler = *new Compiler;
        return compiler;
    }

    void Add(const VulkanPipelineState* state)
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back(state);
        // Two: the game loads on the other processors.
        for (; m_threads < 2; ++m_threads) std::thread([this] { Work(); }).detach();
        m_changed.notify_all();
    }

    void Forget(const VulkanPipelineState* state)
    {
        std::unique_lock lock(m_mutex);
        m_queue.erase(std::remove(m_queue.begin(), m_queue.end(), state), m_queue.end());
        m_changed.wait(lock, [&] { return std::find(m_active.begin(), m_active.end(), state) == m_active.end(); });
    }

    void Stop(VkDevice device)
    {
        std::unique_lock lock(m_mutex);
        const auto ofDevice = [device](const VulkanPipelineState* state) { return state->GetDevice() == device; };
        m_queue.erase(std::remove_if(m_queue.begin(), m_queue.end(), ofDevice), m_queue.end());
        m_changed.wait(lock, [&] { return std::none_of(m_active.begin(), m_active.end(), ofDevice); });
    }

    void OpenCache(VkPhysicalDevice physicalDevice, VkDevice device)
    {
#ifdef _WIN32
        (void)physicalDevice, (void)device;
#else
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        const std::filesystem::path file = Engine::Core::LocalDataFolder() / "PipelineCache" /
            (std::to_string(properties.vendorID) + "-" + std::to_string(properties.deviceID) + "-" + std::to_string(properties.driverVersion) + ".bin");
        std::ifstream input(file, std::ios::binary);
        std::string data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        // A driver trusts what it gets: only a whole file.
        uint64_t hash = 0;
        const bool good = data.size() > sizeof(hash) && (std::copy_n(data.data(), sizeof(hash), reinterpret_cast<char*>(&hash)),
            hash == HashOf(data.data() + sizeof(hash), data.size() - sizeof(hash)));
        VkPipelineCacheCreateInfo info{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
        if (good) info.initialDataSize = data.size() - sizeof(hash), info.pInitialData = data.data() + sizeof(hash);
        VkPipelineCache cache = VK_NULL_HANDLE;
        if (vkCreatePipelineCache(device, &info, nullptr, &cache) != VK_SUCCESS) return;    // compiles without
        std::lock_guard lock(m_mutex);
        m_device = device;
        m_cache = cache;
        m_file = file;
        m_savedSize = info.initialDataSize;
#endif
    }

    void CloseCache(VkDevice device)
    {
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] { return m_active.empty() && !m_saving; });
        if (device != m_device || !m_cache) return;
        Save(lock);
        vkDestroyPipelineCache(m_device, m_cache, nullptr);
        m_cache = VK_NULL_HANDLE;
        m_device = VK_NULL_HANDLE;
    }

    VkPipelineCache CacheOf(VkDevice device)
    {
        std::lock_guard lock(m_mutex);
        return device == m_device ? m_cache : VK_NULL_HANDLE;
    }

private:
    void Work()
    {
        std::unique_lock lock(m_mutex);
        while (true)
        {
            m_changed.wait(lock, [this] { return !m_queue.empty(); });
            const VulkanPipelineState* state = m_queue.front();
            m_queue.pop_front();
            m_active.push_back(state);
            lock.unlock();
            // Who draws with it tries again and gets the reason.
            try { state->GetPipeline(); }
            catch (const std::exception&) {}
            lock.lock();
            m_active.erase(std::find(m_active.begin(), m_active.end(), state));
            // A phone ends a game without a word: not only when it closes.
            if (m_queue.empty() && m_active.empty()) Save(lock);
            m_changed.notify_all();
        }
    }

    // The lock is open while the file is written.
    void Save(std::unique_lock<std::mutex>& lock)
    {
#ifndef _WIN32
        if (!m_cache || m_saving) return;
        size_t size = 0;
        if (vkGetPipelineCacheData(m_device, m_cache, &size, nullptr) != VK_SUCCESS || size <= m_savedSize) return;
        m_saving = true;
        const VkDevice device = m_device;
        const VkPipelineCache cache = m_cache;
        lock.unlock();
        uint64_t hash = 0;
        std::string data(size + sizeof(hash), '\0');
        if (vkGetPipelineCacheData(device, cache, &size, data.data() + sizeof(hash)) == VK_SUCCESS)
        {
            data.resize(size + sizeof(hash));
            hash = HashOf(data.data() + sizeof(hash), size);
            std::copy_n(reinterpret_cast<const char*>(&hash), sizeof(hash), data.data());
            std::error_code ignored;
            std::filesystem::create_directories(m_file.parent_path(), ignored);
            const std::filesystem::path part = m_file.string() + ".part";
            std::ofstream output(part, std::ios::binary);
            output.write(data.data(), static_cast<std::streamsize>(data.size()));
            output.close();
            if (output) Engine::Core::PutFileInPlace(part, m_file);
        }
        lock.lock();
        m_savedSize = size;
        m_saving = false;
        m_changed.notify_all();
#else
        (void)lock;
#endif
    }

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::deque<const VulkanPipelineState*> m_queue;
    std::vector<const VulkanPipelineState*> m_active;
    int m_threads = 0;
    VkDevice m_device = VK_NULL_HANDLE;
    VkPipelineCache m_cache = VK_NULL_HANDLE;
    std::filesystem::path m_file;
    size_t m_savedSize = 0;
    bool m_saving = false;
};
}

bool VulkanDefersPipelines()
{
    static const bool defers = []
    {
        if (const char* value = std::getenv("ENGINE_VULKAN_DEFER_PIPELINES")) return value[0] == '1';
#ifdef _WIN32
        return false;
#else
        return true;
#endif
    }();
    return defers;
}

void VulkanStopCompiling(VkDevice device) { Compiler::Get().Stop(device); }
void VulkanCompileLater(const VulkanPipelineState* state) { Compiler::Get().Add(state); }
void VulkanForgetCompile(const VulkanPipelineState* state) { Compiler::Get().Forget(state); }
void VulkanOpenPipelineCache(VkPhysicalDevice physicalDevice, VkDevice device) { Compiler::Get().OpenCache(physicalDevice, device); }
void VulkanClosePipelineCache(VkDevice device) { Compiler::Get().CloseCache(device); }
VkPipelineCache VulkanPipelineCacheOf(VkDevice device) { return Compiler::Get().CacheOf(device); }
}
#endif
