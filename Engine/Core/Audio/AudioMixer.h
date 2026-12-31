#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <string>

namespace Engine::Audio
{
// One process-wide output device and node graph. AudioSource components feed
// named buses into this mixer; buses are created lazily and default to unity.
// The output device is silent in a headless run and while another process is in
// the foreground (a background launch, a window the user switched away from);
// the master volume is kept. An offline mix (video export) is never muted.
class AudioMixer
{
public:
    static AudioMixer& Get();

    bool IsAvailable() const;
    bool ConfigureOffline(uint32_t sampleRate, uint32_t channels);
    bool ReadOfflineFrames(float* samples, uint64_t frameCount);
    void SetMasterVolume(float volume);
    float GetMasterVolume() const;
    void SetBusVolume(const std::string& bus, float volume);
    float GetBusVolume(const std::string& bus) const;

    // Stops the output device, and every sound where it is, until it goes on.
    void SetPaused(bool paused);

    void SetListener(const glm::vec3& position, const glm::vec3& forward,
        const glm::vec3& up, const glm::vec3& velocity = glm::vec3(0.f));

    // Internal bridge used by AudioSource without leaking miniaudio types into
    // public component headers.
    void* GetEngineHandle();
    void* GetBusHandle(const std::string& bus);
    // File IO and decoding run on the worker. Graph commands are consumed by
    // the scene's audio owner before it advances or reads the mixer.
    void SubmitDecode(std::function<void()> job);
    void EnqueueCommand(std::function<void()> command);
    void DrainCommands();

private:
    AudioMixer();
    ~AudioMixer();
    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;

    struct Impl;
    Impl* m_impl = nullptr;
};
}
