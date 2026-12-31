#include "Core/Audio/SpeechVisemes.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/FaceReceiver.h"
#include "Core/Components/Animation/LipSync.h"
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>

// Speech to visemes, a phone's face packets and recordings, and the keys they make.
namespace
{
using Engine::Components::ControlRig;
namespace FaceCapture = Engine::Components::FaceCapture;
namespace LipSync = Engine::Components::LipSync;
namespace Speech = Engine::Audio::SpeechVisemes;
int failures = 0;
#define CHECK(condition) do { if (!(condition)) { ++failures; std::fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #condition); } } while (false)
bool Near(double a, double b, double limit = 1e-4) { return std::abs(a - b) <= limit; }

// A voice: pulses through two resonances and a third for the upper range.
void Voice(std::vector<float>& samples, float seconds, float pitch, float first, float second)
{
    const size_t start = samples.size(), count = static_cast<size_t>(seconds * Speech::SampleRate);
    std::vector<float> sound(count, 0.f);
    for (float at = 0.f; at < count; at += Speech::SampleRate / pitch) sound[static_cast<size_t>(at)] = 1.f;
    float tilt = 0.f;
    for (auto& value : sound) { tilt = value + tilt * .9f; value = tilt; }
    for (const auto& [frequency, width] : { std::pair{ first, 70.f }, std::pair{ second, 100.f }, std::pair{ 2900.f, 160.f } })
    {
        const float r = std::exp(-3.14159f * width / Speech::SampleRate), c = 2.f * r * std::cos(6.28318f * frequency / Speech::SampleRate);
        float y1 = 0.f, y2 = 0.f;
        for (auto& value : sound) { const float y = value * (1.f - r) + c * y1 - r * r * y2; y2 = y1; y1 = y; value = y; }
    }
    float peak = 1e-9f;
    for (const float value : sound) peak = std::max(peak, std::abs(value));
    samples.resize(start + count);
    for (size_t i = 0; i < count; ++i) samples[start + i] = sound[i] / peak * .5f;
}
void Hiss(std::vector<float>& samples, float seconds)
{
    unsigned state = 1u;
    float last = 0.f;
    for (size_t i = 0, count = static_cast<size_t>(seconds * Speech::SampleRate); i < count; ++i)
    {
        state = state * 1664525u + 1013904223u;
        const float noise = static_cast<float>(state >> 16) / 32768.f - 1.f;
        samples.push_back((noise - last) * .2f); // brighter than white noise, as an s
        last = noise;
    }
}
void Quiet(std::vector<float>& samples, float seconds) { samples.resize(samples.size() + static_cast<size_t>(seconds * Speech::SampleRate), 0.f); }

size_t Strongest(const Speech::Frame& frame)
{ return static_cast<size_t>(std::max_element(frame.weights.begin(), frame.weights.end()) - frame.weights.begin()); }
const Speech::Frame& At(const std::vector<Speech::Frame>& frames, float time)
{
    size_t best = 0;
    for (size_t i = 0; i < frames.size(); ++i) if (std::abs(frames[i].time - time) < std::abs(frames[best].time - time)) best = i;
    return frames[best];
}

void Vowels()
{
    // A man's and a woman's voice, whose resonances are higher.
    struct Case { float pitch, scale; };
    for (const Case voice : { Case{ 120.f, 1.f }, Case{ 210.f, 1.15f } })
    {
        struct Sound { Speech::Viseme viseme; float first, second; };
        const Sound sounds[]{ { Speech::AA, 750.f, 1230.f }, { Speech::IH, 300.f, 2250.f }, { Speech::OU, 330.f, 1000.f }, { Speech::E, 530.f, 1850.f }, { Speech::OH, 500.f, 900.f } };
        std::vector<float> samples;
        Quiet(samples, .3f);
        std::vector<float> middles;
        for (const auto& sound : sounds)
        {
            middles.push_back(static_cast<float>(samples.size()) / Speech::SampleRate + .2f);
            Voice(samples, .4f, voice.pitch, sound.first * voice.scale, sound.second * voice.scale);
            Quiet(samples, .2f);
        }
        const float hiss = static_cast<float>(samples.size()) / Speech::SampleRate + .15f;
        Hiss(samples, .3f);
        Quiet(samples, .3f);
        const auto frames = Speech::Analyze(samples);
        CHECK(frames.size() > 300);
        for (size_t i = 0; i < std::size(sounds); ++i)
        {
            const auto& frame = At(frames, middles[i]);
            if (Strongest(frame) != sounds[i].viseme) std::fprintf(stderr, "pitch %.0f: wanted %s, heard %s (%.0f and %.0f Hz)\n", voice.pitch, Speech::Names[sounds[i].viseme], Speech::Names[Strongest(frame)], frame.formants[0], frame.formants[1]);
            CHECK(Strongest(frame) == sounds[i].viseme);
        }
        const size_t heard = Strongest(At(frames, hiss));
        CHECK(heard == Speech::SS || heard == Speech::CH);
        CHECK(Strongest(At(frames, .1f)) == Speech::Silence && Strongest(At(frames, frames.back().time)) == Speech::Silence);
        for (const auto& frame : frames)
        {
            float sum = 0.f;
            for (const float weight : frame.weights) { sum += weight; if (!(weight >= 0.f && weight <= 1.001f)) { CHECK(false); return; } }
            if (sum > 1.01f) { CHECK(false); return; }
        }
    }
    CHECK(Speech::Analyze({}).empty());
    std::vector<float> samples;
    std::string error;
    CHECK(!Speech::Load("no such file.wav", samples, error) && !error.empty());
}

ControlRig::Parameter Slider(const char* name, float minimum = 0.f)
{
    ControlRig::Parameter parameter;
    parameter.name = name;
    parameter.minimum = minimum;
    return parameter;
}
const Engine::Model::AnimationClip::ComponentMorphTrack* Track(const Engine::Model::AnimationClip& clip, const char* name)
{
    for (const auto& track : clip.rigParameters) if (track.name == name) return &track;
    return nullptr;
}

void SpeechKeys()
{
    ControlRig rig;
    CHECK(LipSync::Map(rig).empty());
    for (const char* name : { "Mouth A", "Mouth I", "Mouth U", "Mouth E", "Mouth O" }) rig.parameters.push_back(Slider(name));
    std::vector<float> samples;
    Quiet(samples, .2f);
    Voice(samples, .6f, 120.f, 750.f, 1230.f);
    Quiet(samples, .4f);
    const auto frames = Speech::Analyze(samples);
    Engine::Model::AnimationClip clip;
    // Keys outside the recording stay, those within it go.
    clip.rigParameters.push_back({ "Mouth A", { 0.f, 1.5f, 5.f }, { .3f, .9f, .2f } });
    LipSync::Settings settings;
    settings.start = 1.f;
    const auto result = LipSync::Key(rig, frames, clip, settings);
    CHECK(result.parameters == 5 && result.keys > 10 && result.keys < frames.size());
    const auto* track = Track(clip, "Mouth A");
    CHECK(track && track->times.front() == 0.f && track->times.back() == 5.f && std::is_sorted(track->times.begin(), track->times.end()));
    if (track)
    {
        CHECK(ControlRig::Sample(rig.parameters[0], *track, 1.5f) > .5f && ControlRig::Sample(rig.parameters[0], *track, 2.15f) < .05f);
        CHECK(std::none_of(track->weights.begin() + 1, track->weights.end() - 1, [](float value) { return value == .9f; }));
    }
    // Without vowels the jaw opens.
    ControlRig jaw;
    jaw.parameters = { Slider("Jaw"), Slider("Mouth Width", -1.f) };
    Engine::Model::AnimationClip other;
    CHECK(LipSync::Key(jaw, frames, other).parameters == 2);
    if (const auto* opened = Track(other, "Jaw")) CHECK(ControlRig::Sample(jaw.parameters[0], *opened, .5f) > .5f);
    else CHECK(false);
}

void Put32(std::string& out, uint32_t value) { for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>(value >> shift & 255); }
void PutFloat(std::string& out, float value) { uint32_t bits; std::memcpy(&bits, &value, 4); Put32(out, bits); }
size_t Shape(const char* name)
{
    for (size_t i = 0; i < FaceCapture::ShapeCount; ++i) if (!std::strcmp(FaceCapture::ShapeNames[i], name)) return i;
    CHECK(false);
    return 0;
}

std::string LiveLink(float smileLeft, float blinkRight, float yaw)
{
    std::string packet(1, 6);
    packet.append(3, '\0');
    packet += "$12345678-1234-1234-1234-123456789012";
    Put32(packet, 5);
    packet += "Phone";
    Put32(packet, 1200); PutFloat(packet, .5f); Put32(packet, 60); Put32(packet, 1);
    packet += static_cast<char>(61);
    for (size_t i = 0; i < 61; ++i) PutFloat(packet, i == Shape("mouthSmileLeft") ? smileLeft : i == Shape("eyeBlinkRight") ? blinkRight : i == 52 ? yaw : 0.f);
    return packet;
}
std::string OscText(const std::string& text) { std::string out = text; out.append(4 - text.size() % 4, '\0'); return out; }
std::string OscShape(const char* name, float value)
{
    std::string packet = OscText("/VMC/Ext/Blend/Val") + OscText(",sf") + OscText(name);
    PutFloat(packet, value);
    return packet;
}

void Packets()
{
    using FaceCapture::Packet;
    FaceCapture::Frame frame;
    CHECK(FaceCapture::ReadPacket(LiveLink(.75f, .25f, .5f), frame) == Packet::Complete);
    CHECK(Near(frame.shapes[Shape("mouthSmileLeft")], .75) && Near(frame.shapes[Shape("eyeBlinkRight")], .25) && frame.shapes[Shape("jawOpen")] == 0.f && frame.hasHead && Near(frame.head[0], 28.6479, .001));
    // iFacialMocap, both versions of it.
    frame = {};
    CHECK(FaceCapture::ReadPacket("mouthSmile_R-12|eyeBlink_L-100|jawOpen-40|=head#1.5,-20,3,0.1,0.2,0.3|rightEye#1,2,3|leftEye#1,2,3|", frame) == Packet::Complete);
    CHECK(Near(frame.shapes[Shape("mouthSmileRight")], .12) && frame.shapes[Shape("eyeBlinkLeft")] == 1.f && Near(frame.shapes[Shape("jawOpen")], .4) && Near(frame.head[0], -20.) && Near(frame.head[1], 1.5));
    CHECK(FaceCapture::ReadPacket("mouthSmile_R&-3|jawOpen&55|=head#0,0,0,0,0,0|", frame) == Packet::Complete && frame.shapes[Shape("mouthSmileRight")] == 0.f && Near(frame.shapes[Shape("jawOpen")], .55));
    // VMC: one shape a message, or a bundle; Apply ends the frame.
    frame = {};
    CHECK(FaceCapture::ReadPacket(OscShape("BrowInnerUp", .6f), frame) == Packet::Part && Near(frame.shapes[Shape("browInnerUp")], .6));
    CHECK(FaceCapture::ReadPacket(OscText("/VMC/Ext/Blend/Apply") + OscText(","), frame) == Packet::Complete);
    std::string bundle = std::string("#bundle\0", 8) + std::string(8, '\0');
    for (const auto& message : { OscShape("tongueOut", 1.f), OscShape("Unknown", 1.f), OscText("/VMC/Ext/Blend/Apply") + OscText(",") }) { Put32(bundle, static_cast<uint32_t>(message.size())); bundle += message; }
    CHECK(FaceCapture::ReadPacket(bundle, frame) == Packet::Complete && frame.shapes[Shape("tongueOut")] == 1.f && Near(frame.shapes[Shape("browInnerUp")], .6));
    // Whatever is cut off or made up is no face, and nothing is read past its end.
    CHECK(FaceCapture::ReadPacket("", frame) == Packet::None && FaceCapture::ReadPacket("hello", frame) == Packet::None && FaceCapture::ReadPacket("a|b|c", frame) == Packet::None);
    unsigned state = 7u;
    for (const auto& whole : { LiveLink(1.f, 1.f, 0.f), bundle, OscShape("jawOpen", 1.f), std::string("mouthSmile_R-12|=head#1,2") })
        for (size_t size = 0; size < whole.size(); ++size)
        {
            const std::vector<char> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size));
            FaceCapture::ReadPacket({ cut.data(), cut.size() }, frame);
            std::string noise = whole;
            for (int i = 0; i < 4; ++i) { state = state * 1664525u + 1013904223u; noise[state % noise.size()] = static_cast<char>(state >> 24); }
            FaceCapture::ReadPacket(noise, frame);
        }
    for (const float shape : frame.shapes) CHECK(shape >= 0.f && shape <= 1.f);
}

void Csv()
{
    std::string text = "Timecode,BlendShapeCount";
    for (const char* name : FaceCapture::ShapeNames) { std::string title = name; title[0] = static_cast<char>(title[0] - 32); text += "," + title; }
    text += ",HeadYaw,HeadPitch,HeadRoll,LeftEyeYaw\r\n";
    for (int i = 0; i < 90; ++i)
    {
        char code[32];
        std::snprintf(code, sizeof(code), "10:59:%02d:%02d.500,61", 59 + i / 60 - (59 + i / 60 >= 60 ? 60 : 0), i % 60);
        std::string row = i < 60 ? code : std::string("11:00:00:") + (i - 60 < 10 ? "0" : "") + std::to_string(i - 60) + ".500,61";
        for (size_t shape = 0; shape < FaceCapture::ShapeCount; ++shape) row += shape == Shape("jawOpen") ? "," + std::to_string(i / 90.f) : ",0";
        text += row + ",0.1,0,0,0\r\n";
    }
    std::vector<FaceCapture::Frame> frames;
    std::string error;
    CHECK(FaceCapture::ReadCsv(text, frames, error) && frames.size() == 90);
    if (frames.size() == 90)
    {
        CHECK(frames[0].time == 0. && Near(frames[30].time, .5) && Near(frames[89].time, 89. / 60.) && Near(frames[45].shapes[Shape("jawOpen")], .5) && Near(frames[0].head[0], 5.7296, .001));
    }
    CHECK(!FaceCapture::ReadCsv("a,b,c\n1,2,3\n", frames, error) && !error.empty());
    CHECK(!FaceCapture::ReadCsv("", frames, error));
    CHECK(!FaceCapture::ReadCsv(text.substr(0, text.find('\n') + 1), frames, error) && error.find("no frames") != std::string::npos);
}

void Values()
{
    ControlRig rig;
    rig.parameters = { Slider("Smile L", -1.f), Slider("Smile R", -1.f), Slider("Blink L", 0.f), Slider("Look X", -1.f), Slider("Mouth A"), Slider("Mouth O"), Slider("cheekPuff"), Slider("Hat"), Slider("Head Yaw", -45.f) };
    rig.parameters.back().maximum = 45.f;
    const auto links = FaceCapture::Map(rig);
    CHECK(links.size() == 7); // not the hat; the head has no shape
    FaceCapture::Frame frame;
    frame.shapes[Shape("mouthSmileLeft")] = .8f;
    frame.shapes[Shape("mouthFrownRight")] = .5f;
    frame.shapes[Shape("eyeWideLeft")] = 1.f;       // this blink has nothing below 0
    frame.shapes[Shape("eyeLookOutLeft")] = frame.shapes[Shape("eyeLookInRight")] = .6f;
    frame.shapes[Shape("jawOpen")] = .5f;
    frame.shapes[Shape("cheekPuff")] = .3f;
    frame.head[0] = 60.f; frame.hasHead = true;
    const auto read = [&](const FaceCapture::Settings& settings, const char* name)
    {
        for (const auto& [parameter, value] : FaceCapture::Values(rig, links, frame, settings)) if (parameter == name) return value;
        return -99.f;
    };
    FaceCapture::Settings settings;
    CHECK(Near(read(settings, "Smile L"), .8) && Near(read(settings, "Smile R"), -.5) && read(settings, "Blink L") == 0.f && Near(read(settings, "Look X"), .6));
    CHECK(Near(read(settings, "Mouth A"), .6) && read(settings, "Mouth O") == 0.f && Near(read(settings, "cheekPuff"), .3) && read(settings, "Head Yaw") == 45.f);
    settings.neutral[Shape("mouthSmileLeft")] = .6f;
    CHECK(Near(read(settings, "Smile L"), .5));
    settings.strength = 3.f;
    CHECK(read(settings, "Smile L") == 1.f);
    // Smoothing follows the time that passed, not the number of frames.
    FaceCapture::Frame from, once, twice;
    once.shapes[0] = twice.shapes[0] = 1.f;
    once.time = .1; twice.time = .05;
    FaceCapture::Smooth(from, once, .1f);
    FaceCapture::Smooth(from, twice, .1f);
    FaceCapture::Frame last; last.shapes[0] = 1.f; last.time = .1;
    FaceCapture::Smooth(twice, last, .1f);
    CHECK(Near(once.shapes[0], .6321, .001) && Near(last.shapes[0], once.shapes[0], .001));
}

// A sender on this computer only.
void Receiving()
{
    FaceCapture::Receiver receiver, second;
    FaceCapture::Receiver::Options options;
    options.address = "127.0.0.1";
    std::string error;
    options.port = 80;
    CHECK(!receiver.Start(options, error) && !error.empty());
    options.address = "nonsense"; options.port = 47311;
    CHECK(!receiver.Start(options, error) && error.find("nonsense") != std::string::npos);
    options.address = "127.0.0.1";
    CHECK(receiver.Poll().empty());
    if (!receiver.Start(options, error)) { std::fprintf(stderr, "%s\n", error.c_str()); CHECK(false); return; }
    CHECK(!second.Start(options, error) && error.find("used by another") != std::string::npos);
    const auto sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in to {};
    to.sin_family = AF_INET;
    to.sin_port = htons(47311);
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    const auto send = [&](const std::string& packet) { sendto(sender, packet.data(), static_cast<int>(packet.size()), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)); };
    send("noise");
    send(std::string(9000, 'x')); // more than a packet's room
    for (int i = 1; i <= 5; ++i) send(LiveLink(i * .1f, 0.f, 0.f));
    std::vector<FaceCapture::Frame> frames;
    for (int i = 0; i < 100 && frames.size() < 5; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        for (const auto& frame : receiver.Poll()) frames.push_back(frame);
    }
    CHECK(frames.size() == 5 && receiver.FrameCount() == 5 && receiver.Unknown() == 1 && receiver.Sender() == "127.0.0.1");
    for (size_t i = 1; i < frames.size(); ++i) CHECK(frames[i].time > frames[i - 1].time && frames[i].shapes[Shape("mouthSmileLeft")] > frames[i - 1].shapes[Shape("mouthSmileLeft")]);
#ifdef _WIN32
    closesocket(sender);
#else
    close(sender);
#endif
    receiver.Stop();
    CHECK(!receiver.Listening() && receiver.Poll().empty() && second.Start(options, error));
}
}

int main()
{
    Vowels(); SpeechKeys(); Packets(); Csv(); Values(); Receiving();
    if (failures) { std::fprintf(stderr, "%d checks failed\n", failures); return 1; }
    std::puts("Face input tests passed");
    return 0;
}
