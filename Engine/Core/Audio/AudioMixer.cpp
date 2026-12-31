#include "Core/Audio/AudioMixer.h"
#include "Core/Platform/WindowThread.h"
#include "Core/Startup/LaunchActivation.h"

#include <miniaudio.h>
#include <iostream>
#include <algorithm>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <functional>
#include <thread>

namespace Engine::Audio
{
struct AudioMixer::Impl
{
    ma_engine engine{};
    bool initialized = false;
    bool offline = false;
    bool muted = false;
    float masterVolume = 1.f;
    std::unordered_map<std::string, float> busVolumes;
    std::unordered_map<std::string, std::unique_ptr<ma_sound_group>> buses;
    std::mutex mutex;
    std::mutex queueMutex;
    std::condition_variable decodeReady;
    std::deque<std::function<void()>> decodeJobs;
    std::deque<std::function<void()>> commands;
    std::thread decodeWorker;
    bool stopping = false;

    void ApplyVolume()
    {
        if (initialized) ma_engine_set_volume(&engine, muted && !offline ? 0.f : masterVolume);
    }

    void UpdateMute()
    {
        const bool mute = Engine::Core::IsHiddenLaunch() || Engine::Core::IsAnotherProcessInForeground();
        if (mute == muted) return;
        muted = mute;
        ApplyVolume();
    }
};

AudioMixer& AudioMixer::Get()
{
    static AudioMixer mixer;
    return mixer;
}

AudioMixer::AudioMixer() : m_impl(new Impl())
{
    ma_engine_config config = ma_engine_config_init();
    ma_result result = MA_ERROR;
    // A browser's sound output belongs to the page's thread.
    Engine::Core::RunOnPageThread([&] { result = ma_engine_init(&config, &m_impl->engine); });
    if (result != MA_SUCCESS)
    {
        // Keep decoding and component tests usable on machines without an
        // output device. A later process with a device will use normal output.
        config.noDevice = MA_TRUE;
        result = ma_engine_init(&config, &m_impl->engine);
    }
    m_impl->initialized = result == MA_SUCCESS;
    m_impl->UpdateMute();
    m_impl->decodeWorker = std::thread([this] {
        for (;;)
        {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(m_impl->queueMutex);
                m_impl->decodeReady.wait(lock, [this] {
                    return m_impl->stopping || !m_impl->decodeJobs.empty();
                });
                if (m_impl->stopping && m_impl->decodeJobs.empty()) return;
                job = std::move(m_impl->decodeJobs.front());
                m_impl->decodeJobs.pop_front();
            }
            job();
        }
    });
}

AudioMixer::~AudioMixer()
{
    if (m_impl)
    {
        {
            std::lock_guard<std::mutex> lock(m_impl->queueMutex);
            m_impl->stopping = true;
        }
        m_impl->decodeReady.notify_one();
        if (m_impl->decodeWorker.joinable()) m_impl->decodeWorker.join();
        DrainCommands();
        if (m_impl->initialized)
        {
            for (auto& [name, group] : m_impl->buses)
                ma_sound_group_uninit(group.get());
            m_impl->buses.clear();
            ma_engine_uninit(&m_impl->engine);
        }
        delete m_impl;
    }
}

bool AudioMixer::IsAvailable() const
{
    return m_impl && m_impl->initialized;
}

bool AudioMixer::ConfigureOffline(uint32_t sampleRate, uint32_t channels)
{
    if (!m_impl || sampleRate == 0u || channels == 0u) return false;
    DrainCommands();
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    m_impl->offline = false;
    if (m_impl->initialized)
    {
        for (auto& [name, group] : m_impl->buses)
            ma_sound_group_uninit(group.get());
        m_impl->buses.clear();
        ma_engine_uninit(&m_impl->engine);
        m_impl->initialized = false;
    }
    ma_engine_config config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.sampleRate = sampleRate;
    config.channels = channels;
    m_impl->initialized = ma_engine_init(&config, &m_impl->engine) == MA_SUCCESS;
    m_impl->offline = m_impl->initialized;
    m_impl->ApplyVolume();
    return m_impl->offline;
}

bool AudioMixer::ReadOfflineFrames(float* samples, uint64_t frameCount)
{
    DrainCommands();
    if (!m_impl || !m_impl->offline || (!samples && frameCount != 0u))
        return false;
    return ma_engine_read_pcm_frames(&m_impl->engine, samples, frameCount,
        nullptr) == MA_SUCCESS;
}

void AudioMixer::SetPaused(bool paused)
{
    if (!m_impl || !m_impl->initialized || m_impl->offline) return;
    const ma_result result = paused ? ma_engine_stop(&m_impl->engine) : ma_engine_start(&m_impl->engine);
    // MA_INVALID_OPERATION: an engine without a device has nothing to stop.
    if (result != MA_SUCCESS && result != MA_INVALID_OPERATION)
        std::cerr << "[Audio] The output did not " << (paused ? "stop: " : "start again: ") << ma_result_description(result) << '\n';
}

void AudioMixer::SetMasterVolume(float volume)
{
    if (!m_impl) return;
    m_impl->masterVolume = std::max(0.f, volume);
    m_impl->ApplyVolume();
}

float AudioMixer::GetMasterVolume() const
{
    return m_impl ? m_impl->masterVolume : 0.f;
}

void AudioMixer::SetBusVolume(const std::string& bus, float volume)
{
    if (!m_impl) return;
    const float clamped = std::max(0.f, volume);
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    m_impl->busVolumes[bus] = clamped;
    auto found = m_impl->buses.find(bus);
    if (found != m_impl->buses.end())
        ma_sound_group_set_volume(found->second.get(), clamped);
}

float AudioMixer::GetBusVolume(const std::string& bus) const
{
    if (!m_impl) return 0.f;
    const auto found = m_impl->busVolumes.find(bus);
    return found == m_impl->busVolumes.end() ? 1.f : found->second;
}

void AudioMixer::SetListener(const glm::vec3& position, const glm::vec3& forward,
    const glm::vec3& up, const glm::vec3& velocity)
{
    if (!IsAvailable()) return;
    ma_engine_listener_set_position(&m_impl->engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&m_impl->engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&m_impl->engine, 0, up.x, up.y, up.z);
    ma_engine_listener_set_velocity(&m_impl->engine, 0, velocity.x, velocity.y, velocity.z);
}

void* AudioMixer::GetEngineHandle()
{
    return IsAvailable() ? &m_impl->engine : nullptr;
}

void* AudioMixer::GetBusHandle(const std::string& requestedBus)
{
    if (!IsAvailable()) return nullptr;
    const std::string bus = requestedBus.empty() ? "SFX" : requestedBus;
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    auto found = m_impl->buses.find(bus);
    if (found != m_impl->buses.end())
        return found->second.get();

    auto group = std::make_unique<ma_sound_group>();
    if (ma_sound_group_init(&m_impl->engine, 0, nullptr, group.get()) != MA_SUCCESS)
        return nullptr;
    const auto volume = m_impl->busVolumes.find(bus);
    ma_sound_group_set_volume(group.get(), volume == m_impl->busVolumes.end() ? 1.f : volume->second);
    ma_sound_group* result = group.get();
    m_impl->buses.emplace(bus, std::move(group));
    return result;
}

void AudioMixer::SubmitDecode(std::function<void()> job)
{
    if (!m_impl) return;
    {
        std::lock_guard<std::mutex> lock(m_impl->queueMutex);
        if (m_impl->stopping) return;
        m_impl->decodeJobs.push_back(std::move(job));
    }
    m_impl->decodeReady.notify_one();
}

void AudioMixer::EnqueueCommand(std::function<void()> command)
{
    if (!m_impl) return;
    std::lock_guard<std::mutex> lock(m_impl->queueMutex);
    if (!m_impl->stopping) m_impl->commands.push_back(std::move(command));
}

void AudioMixer::DrainCommands()
{
    if (!m_impl) return;
    std::deque<std::function<void()>> commands;
    {
        std::lock_guard<std::mutex> lock(m_impl->queueMutex);
        commands.swap(m_impl->commands);
    }
    for (auto& command : commands) command();
    m_impl->UpdateMute();
}
}
