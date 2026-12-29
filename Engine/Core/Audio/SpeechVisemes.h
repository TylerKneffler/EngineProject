#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

// Mouth shapes from recorded speech, by its sound alone: loudness, and the
// resonances (formants) that tell vowels apart. No words are recognised, so the
// result is a rough lip sync for any language, to be touched up by hand.
namespace Engine::Audio::SpeechVisemes
{
// The Oculus set. TH, DD, KK and RR cannot be told by sound this way and stay 0.
enum Viseme : size_t { Silence, PP, FF, TH, DD, KK, CH, SS, NN, RR, AA, E, IH, OH, OU, Count };
extern const std::array<const char*, Count> Names; // "sil", "PP", ... "ou"

struct Frame
{
    float time = 0.f;
    float loudness = 0.f;               // 0 to 1, of this recording's speech
    float formants[2] {};               // Hz, 0 without a voice
    std::array<float, Count> weights {}; // 0 to 1; together at most 1
};
struct Settings
{
    float framesPerSecond = 100.f;
    float smoothing = .05f;             // seconds to each side
};

inline constexpr float SampleRate = 16000.f;
// Any file the mixer plays (WAV, MP3, FLAC, OGG), as one channel at SampleRate.
bool Load(const std::string& path, std::vector<float>& samples, std::string& error);
std::vector<Frame> Analyze(const std::vector<float>& samples, const Settings& settings = {});
}
