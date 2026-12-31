#include "Core/Audio/SpeechVisemes.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <miniaudio.h>

namespace Engine::Audio::SpeechVisemes
{
const std::array<const char*, Count> Names { "sil", "PP", "FF", "TH", "DD", "kk", "CH", "SS", "nn", "RR", "aa", "E", "ih", "oh", "ou" };

namespace
{
constexpr float Pi = 3.14159265f;
constexpr size_t Order = 18;            // of the linear prediction: two for each kHz and two more
constexpr float WindowSeconds = .03f;

// Vowels of an adult man, whose voice is about 120 Hz: the first two formants.
struct Vowel { Viseme viseme; float first, second; };
constexpr Vowel Vowels[] { { AA, 760.f, 1250.f }, { E, 530.f, 1850.f }, { IH, 300.f, 2250.f }, { OH, 500.f, 900.f }, { OU, 330.f, 1080.f } };

float Decibels(float power) { return 10.f * std::log10(std::max(power, 1e-12f)); }
float Ramp(float value, float from, float to) { const float t = std::clamp((value - from) / (to - from), 0.f, 1.f); return t * t * (3.f - 2.f * t); }

// Power of a signal around a frequency band, by a biquad band pass.
std::vector<float> Filtered(const std::vector<float>& samples, float frequency, bool high)
{
    const float w = 2.f * Pi * frequency / SampleRate, c = std::cos(w), alpha = std::sin(w) / (2.f * .7071f), a0 = 1.f + alpha;
    const float b1 = high ? -(1.f + c) / a0 : (1.f - c) / a0, b0 = high ? (1.f + c) * .5f / a0 : (1.f - c) * .5f / a0;
    const float a1 = -2.f * c / a0, a2 = (1.f - alpha) / a0;
    std::vector<float> out(samples.size());
    float x1 = 0.f, x2 = 0.f, y1 = 0.f, y2 = 0.f;
    for (size_t i = 0; i < samples.size(); ++i)
    {
        const float y = b0 * samples[i] + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = samples[i]; y2 = y1; y1 = y;
        out[i] = std::abs(y) < 1e-20f ? 0.f : y;
    }
    return out;
}

// The resonances of a windowed piece: roots of its linear prediction.
std::vector<float> Formants(const std::vector<double>& piece)
{
    double r[Order + 1] {};
    for (size_t lag = 0; lag <= Order; ++lag)
        for (size_t i = lag; i < piece.size(); ++i) r[lag] += piece[i] * piece[i - lag];
    if (r[0] <= 1e-9) return {};
    r[0] *= 1.0001;
    std::array<double, Order + 1> a {};
    a[0] = 1.;
    double error = r[0];
    for (size_t i = 1; i <= Order; ++i)
    {
        double k = r[i];
        for (size_t j = 1; j < i; ++j) k += a[j] * r[i - j];
        k /= -error;
        auto next = a;
        for (size_t j = 1; j < i; ++j) next[j] = a[j] + k * a[i - j];
        next[i] = k;
        a = next;
        error *= 1. - k * k;
        if (error <= 0.) return {};
    }
    using Complex = std::complex<double>;
    std::array<Complex, Order> roots;
    for (size_t i = 0; i < Order; ++i) roots[i] = std::polar(.9, 2. * 3.14159265358979 * (static_cast<double>(i) + .37) / Order);
    for (int step = 0; step < 60; ++step)
    {
        double moved = 0.;
        for (size_t i = 0; i < Order; ++i)
        {
            Complex value = 1., others = 1.;
            for (size_t j = 1; j <= Order; ++j) value = value * roots[i] + a[j];
            for (size_t j = 0; j < Order; ++j) if (j != i) others *= roots[i] - roots[j];
            if (std::abs(others) < 1e-30) continue;
            const Complex by = value / others;
            roots[i] -= by;
            moved = std::max(moved, std::abs(by));
        }
        if (moved < 1e-7) break;
    }
    std::vector<float> found;
    for (const auto& root : roots)
    {
        if (root.imag() <= 0.) continue;
        const float frequency = static_cast<float>(std::arg(root)) * SampleRate / (2.f * Pi);
        const float width = -std::log(static_cast<float>(std::max(std::abs(root), 1e-6))) * SampleRate / Pi;
        if (frequency > 180.f && frequency < 5000.f && width < 450.f) found.push_back(frequency);
    }
    std::sort(found.begin(), found.end());
    return found;
}

// The voice's pitch, or 0 without one.
float Pitch(const std::vector<float>& samples, size_t middle)
{
    const size_t length = 480, longest = static_cast<size_t>(SampleRate / 70.f);
    if (middle < length / 2 || middle + length / 2 + longest >= samples.size()) return 0.f;
    const float* at = &samples[middle - length / 2];
    float own = 0.f, best = 0.f;
    size_t lag = 0;
    for (size_t i = 0; i < length; ++i) own += at[i] * at[i];
    for (size_t shift = static_cast<size_t>(SampleRate / 400.f); shift <= longest; ++shift)
    {
        float sum = 0.f, other = 0.f;
        for (size_t i = 0; i < length; ++i) { sum += at[i] * at[i + shift]; other += at[i + shift] * at[i + shift]; }
        const float like = sum / std::sqrt(std::max(own * other, 1e-12f));
        // A longer period must fit clearly better: every second one fits as well.
        if (like > best + (lag ? .03f : 0.f)) { best = like; lag = shift; }
    }
    return best > .55f && lag ? SampleRate / static_cast<float>(lag) : 0.f;
}

float Median(std::vector<float> values)
{
    if (values.empty()) return 0.f;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}
}

bool Load(const std::string& path, std::vector<float>& samples, std::string& error)
{
    samples.clear();
    const auto config = ma_decoder_config_init(ma_format_f32, 1, static_cast<ma_uint32>(SampleRate));
    ma_decoder decoder;
#ifdef _WIN32
    const ma_result opened = ma_decoder_init_file_w(std::filesystem::u8path(path).c_str(), &config, &decoder);
#else
    const ma_result opened = ma_decoder_init_file(path.c_str(), &config, &decoder);
#endif
    if (opened != MA_SUCCESS)
    { error = "'" + path + "' could not be read as audio: " + ma_result_description(opened) + "."; return false; }
    std::vector<float> block(65536);
    for (;;)
    {
        ma_uint64 read = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&decoder, block.data(), block.size(), &read);
        samples.insert(samples.end(), block.begin(), block.begin() + static_cast<size_t>(read));
        if (result != MA_SUCCESS || !read || samples.size() > static_cast<size_t>(SampleRate) * 3600) break;
    }
    ma_decoder_uninit(&decoder);
    if (samples.size() < static_cast<size_t>(SampleRate * WindowSeconds) * 2) { error = "'" + path + "' has no sound in it."; return false; }
    return true;
}

std::vector<Frame> Analyze(const std::vector<float>& samples, const Settings& settings)
{
    if (samples.empty()) return {};
    const float rate = std::clamp(settings.framesPerSecond, 20.f, 200.f);
    const size_t window = static_cast<size_t>(SampleRate * WindowSeconds);
    const size_t count = static_cast<size_t>(static_cast<float>(samples.size()) / SampleRate * rate) + 1;
    std::vector<Frame> frames(count);
    if (samples.size() < window) return frames;
    // Noise of S and SH lies above the vowels, a hum's power below them.
    const auto high = Filtered(samples, 3800.f, true), low = Filtered(samples, 500.f, false);
    std::vector<float> emphasised(samples.size()), level(count), sharp(count), dull(count), pitches(count);
    for (size_t i = 1; i < samples.size(); ++i) emphasised[i] = samples[i] - .97f * samples[i - 1];
    const auto power = [&](const std::vector<float>& signal, size_t begin)
    {
        float sum = 0.f;
        for (size_t i = begin; i < begin + window; ++i) sum += signal[i] * signal[i];
        return sum / static_cast<float>(window);
    };
    const auto beginOf = [&](size_t frame)
    {
        const float middle = static_cast<float>(frame) / rate * SampleRate - static_cast<float>(window) * .5f;
        return std::min(static_cast<size_t>(std::max(middle, 0.f)), samples.size() - window);
    };
    std::vector<float> levels;
    for (size_t i = 0; i < count; ++i)
    {
        frames[i].time = static_cast<float>(i) / rate;
        const size_t begin = beginOf(i);
        const float all = power(samples, begin);
        level[i] = Decibels(all);
        sharp[i] = power(high, begin) / std::max(all, 1e-12f);
        dull[i] = power(low, begin) / std::max(all, 1e-12f);
        if (level[i] > -60.f) levels.push_back(level[i]);
    }
    if (levels.empty()) return frames;
    // Loud speech is near its 95th percentile; pauses hold the background noise.
    std::sort(levels.begin(), levels.end());
    const float loud = levels[levels.size() * 95 / 100], quiet = std::max(loud - 32.f, std::min(levels[levels.size() * 5 / 100] + 6.f, loud - 18.f));

    std::vector<float> voices;
    std::vector<float> formants[2] { std::vector<float>(count), std::vector<float>(count) };
    std::vector<double> piece(window);
    for (size_t i = 0; i < count; ++i)
    {
        frames[i].loudness = Ramp(level[i], quiet, loud - 5.f);
        if (level[i] < quiet) continue;
        const size_t begin = beginOf(i);
        pitches[i] = Pitch(samples, begin + window / 2);
        if (pitches[i] <= 0.f) continue;
        voices.push_back(pitches[i]);
        for (size_t j = 0; j < window; ++j) piece[j] = emphasised[begin + j] * (.54 - .46 * std::cos(2. * Pi * static_cast<double>(j) / static_cast<double>(window - 1)));
        const auto found = Formants(piece);
        for (size_t first = 0; first < found.size() && formants[0][i] == 0.f; ++first)
            if (found[first] > 210.f && found[first] < 1150.f)
                for (size_t second = first + 1; second < found.size() && formants[0][i] == 0.f; ++second)
                    if (found[second] > found[first] + 180.f && found[second] < 3300.f) { formants[0][i] = found[first]; formants[1][i] = found[second]; }
    }
    // A higher voice comes from a smaller head, whose resonances are higher too.
    const float voice = Median(voices);
    const float size = voice > 0.f ? std::clamp(1.f + (voice - 120.f) / 90.f * .16f, .94f, 1.32f) : 1.f;

    for (size_t i = 0; i < count; ++i)
    {
        auto& frame = frames[i];
        if (frame.loudness <= 0.f) continue;
        // Single frames go wrong: the middle of five.
        for (int which = 0; which < 2; ++which)
        {
            std::vector<float> near5;
            for (size_t j = i >= 2 ? i - 2 : 0; j < std::min(count, i + 3); ++j) if (formants[which][j] > 0.f) near5.push_back(formants[which][j]);
            frame.formants[which] = Median(std::move(near5));
        }
        const float hiss = Ramp(sharp[i], .25f, .55f);
        const bool voiced = pitches[i] > 0.f && frame.formants[0] > 0.f;
        if (voiced)
        {
            float sum = 0.f, weights[std::size(Vowels)];
            for (size_t v = 0; v < std::size(Vowels); ++v)
            {
                const float first = std::log(frame.formants[0] / size / Vowels[v].first) / .26f, second = std::log(frame.formants[1] / size / Vowels[v].second) / .22f;
                weights[v] = std::exp(-.5f * (first * first + second * second)) + 1e-6f;
                sum += weights[v];
            }
            // Nasal hums have next to nothing above 500 Hz.
            const float hum = Ramp(dull[i], .93f, .985f) * (1.f - Ramp(frame.formants[0] / size, 330.f, 420.f)) * (1.f - frame.loudness * .5f);
            for (size_t v = 0; v < std::size(Vowels); ++v) frame.weights[Vowels[v].viseme] = weights[v] / sum * frame.loudness * (1.f - hiss) * (1.f - hum);
            frame.weights[NN] = hum * frame.loudness;
        }
        if (hiss > 0.f)
        {
            const bool strong = level[i] > loud - 22.f;
            const float sibilant = Ramp(sharp[i], .55f, .8f);
            const float amount = hiss * std::max(frame.loudness, .35f);
            frame.weights[SS] = strong ? amount * sibilant : 0.f;
            frame.weights[CH] = strong ? amount * (1.f - sibilant) : 0.f;
            frame.weights[FF] = strong ? 0.f : amount;
        }
    }
    // A short silence inside speech is a closed mouth: P, B and the like.
    for (size_t i = 1; i < count; ++i)
        if (level[i] < quiet && level[i - 1] >= quiet)
        {
            size_t end = i;
            while (end < count && level[end] < quiet) ++end;
            const float seconds = static_cast<float>(end - i) / rate;
            if (end < count && seconds >= .03f && seconds <= .16f) for (size_t j = i; j < end; ++j) frames[j].weights[PP] = 1.f;
            i = end;
        }

    // Lips move slower than sound: a triangle over the neighbours.
    const int reach = static_cast<int>(std::round(std::clamp(settings.smoothing, 0.f, .5f) * rate));
    std::vector<std::array<float, Count>> smooth(count);
    for (size_t i = 0; i < count; ++i)
    {
        float sum = 0.f;
        for (int by = -reach; by <= reach; ++by)
        {
            const float share = static_cast<float>(reach + 1 - std::abs(by));
            sum += share;
            const long long at = static_cast<long long>(i) + by;
            if (at >= 0 && at < static_cast<long long>(count)) for (size_t v = 0; v < Count; ++v) smooth[i][v] += frames[static_cast<size_t>(at)].weights[v] * share;
        }
        for (auto& weight : smooth[i]) weight /= sum;
    }
    for (size_t i = 0; i < count; ++i)
    {
        frames[i].weights = smooth[i];
        float sum = 0.f;
        for (size_t v = 1; v < Count; ++v) sum += smooth[i][v];
        frames[i].weights[Silence] = std::clamp(1.f - sum, 0.f, 1.f);
    }
    return frames;
}
}
