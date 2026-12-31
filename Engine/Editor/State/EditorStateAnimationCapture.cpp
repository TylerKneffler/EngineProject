#include "pch.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/View/Views/ConsoleView.h"
#include "Core/Audio/SpeechVisemes.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/LipSync.h"
#include "Core/Renderers/IEditorRenderer.h"
#include "Core/Scene/Scene.h"
#include "Core/Window.h"
#include "Core/UI/Gui/Gui.h"
#include "Core/Platform/WinApi.h"
#include <commdlg.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

// Keys for a control rig's face that come from elsewhere: lip sync from recorded
// speech, and a face captured by a phone, live or from its file.
namespace Engine::Editor
{
using namespace AnimationDocumentAccess;
using namespace AnimationTimelineVisuals;
using Engine::Components::ControlRig;
namespace FaceCapture = Engine::Components::FaceCapture;
namespace LipSync = Engine::Components::LipSync;
namespace Speech = Engine::Audio::SpeechVisemes;

namespace
{
constexpr const char* NeedsClip = "Choose or create an animation clip first.";

template<class Document> Engine::Model::AnimationClip* EditedClip(Document& document)
{
    return document.sourceManager && document.clipIndex >= 0 && document.clipIndex < static_cast<int>(document.sourceManager->clips.size())
        ? &document.sourceManager->clips[document.clipIndex] : nullptr;
}

std::string Seconds(double value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f s", value);
    return text;
}
std::string Count(size_t count, const char* what) { return std::to_string(count) + " " + what + (count == 1 ? "" : "s"); }

bool Browse(HWND owner, const wchar_t* filter, char (&path)[512])
{
    wchar_t chosen[512] {};
    OPENFILENAMEW dialog {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = chosen;
    dialog.nMaxFile = static_cast<DWORD>(std::size(chosen));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog)) return false;
    const std::string text = std::filesystem::path(chosen).u8string();
    std::snprintf(path, sizeof(path), "%s", text.c_str());
    return true;
}
}

bool EditorState::LipSyncAnimation(AnimationDocument& document, const std::string& path, std::string& message)
{
    const auto* rig = AnimationControls(document);
    auto* clip = EditedClip(document);
    const auto fail = [&](const std::string& text) { message = document.error = text; return false; };
    if (!rig || LipSync::Map(*rig).empty()) return fail("Lip sync needs mouth controls: 'Mouth A', a viseme's name or 'Jaw'. The control set 'Face' makes them.");
    if (!clip) return fail(NeedsClip);
    std::vector<float> samples;
    std::string reason;
    if (!Speech::Load(path, samples, reason)) return fail(reason);
    const auto& settings = document.lipSync;
    Speech::Settings analysis;
    analysis.smoothing = settings.smoothing;
    const auto frames = Speech::Analyze(samples, analysis);
    if (std::none_of(frames.begin(), frames.end(), [](const auto& frame) { return frame.weights[Speech::Silence] < .5f; })) return fail("No speech was heard in " + path + ".");
    auto before = document.sourceManager->clips;
    LipSync::Settings keys;
    keys.strength = settings.strength;
    keys.start = AnimationLocalTime(document, document.rigIndex, document.clipIndex);
    keys.keyError = settings.keyErrorPercent * .01f;
    const auto result = LipSync::Key(*rig, frames, *clip, keys);
    if (!result.keys) return fail("The speech gave no keys.");
    if (auto* controls = AnimationControls(document)) controls->ClearValues();
    document.selectedKeys.clear();
    document.error.clear();
    message = Count(result.keys, "key") + " for " + Count(result.parameters, "mouth control") + " from " + Seconds(static_cast<double>(samples.size()) / Speech::SampleRate) +
        " of " + std::filesystem::u8path(path).filename().u8string() + ", at " + Seconds(keys.start) + ".";
    RecordAnimationEdit(document, std::move(before));
    return true;
}

bool EditorState::KeyFaceFrames(AnimationDocument& document, const std::vector<FaceCapture::Frame>& frames, float start, std::string& message)
{
    auto* rig = AnimationControls(document);
    auto* clip = EditedClip(document);
    const auto fail = [&](const std::string& text) { message = document.error = text; return false; };
    const auto links = rig ? FaceCapture::Map(*rig) : std::vector<FaceCapture::Link>{};
    if (links.empty()) return fail("No control of the rig is one that a captured face moves. The control set 'Face' makes them.");
    if (!clip) return fail(NeedsClip);
    if (frames.empty()) return fail("No face was captured.");
    std::vector<std::string> names;
    std::vector<std::vector<float>> values;
    std::vector<float> times;
    FaceCapture::Frame shown = frames.front();
    for (const auto& frame : frames)
    {
        const float time = start + static_cast<float>(frame.time - frames.front().time);
        if (!times.empty() && time <= times.back() + 1e-4f) continue;
        FaceCapture::Frame next = frame;
        FaceCapture::Smooth(shown, next, document.faceCapture.smoothing);
        shown = next;
        const auto now = FaceCapture::Values(*rig, links, shown, document.faceCapture.settings);
        if (names.empty())
        {
            for (const auto& [name, value] : now) names.push_back(name);
            values.resize(names.size());
        }
        times.push_back(time);
        for (size_t i = 0; i < names.size(); ++i)
        {
            const auto found = i < now.size() && now[i].first == names[i] ? now.begin() + static_cast<std::ptrdiff_t>(i) :
                std::find_if(now.begin(), now.end(), [&](const auto& item) { return item.first == names[i]; });
            values[i].push_back(found != now.end() ? found->second : values[i].empty() ? 0.f : values[i].back());
        }
    }
    auto before = document.sourceManager->clips;
    size_t keys = 0;
    for (size_t i = 0; i < names.size(); ++i) keys += LipSync::KeySamples(*clip, names[i], times, values[i], document.faceCapture.keyErrorPercent * .01f);
    rig->ClearValues();
    document.selectedKeys.clear();
    document.error.clear();
    message = Count(keys, "key") + " for " + Count(names.size(), "control") + " from " + Count(times.size(), "frame") + ", " + Seconds(times.front()) + " to " + Seconds(times.back()) + ".";
    RecordAnimationEdit(document, std::move(before));
    return true;
}

bool EditorState::ImportFaceCapture(AnimationDocument& document, const std::string& path, std::string& message)
{
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (!file) { message = document.error = "Cannot open " + path + "."; return false; }
    const std::string text{ std::istreambuf_iterator<char>(file), {} };
    std::vector<FaceCapture::Frame> frames;
    if (std::string reason; !FaceCapture::ReadCsv(text, frames, reason)) { message = document.error = path + ": " + reason; return false; }
    return KeyFaceFrames(document, frames, AnimationLocalTime(document, document.rigIndex, document.clipIndex), message);
}

bool EditorState::StartFaceCapture(AnimationDocument& document, std::string& message)
{
    auto& capture = document.faceCapture;
    const auto* rig = AnimationControls(document);
    if (!rig || FaceCapture::Map(*rig).empty())
    { message = document.error = "No control of the rig is one that a captured face moves. The control set 'Face' makes them."; return false; }
    // Two editors of one port would each get nothing or half.
    for (const auto& other : m_animationDocuments)
        if (other.get() != &document && other->faceCapture.receiver.Listening() && other->faceCapture.receiver.Listened().port == capture.port) StopFaceCapture(*other, message);
    capture.recording = false;
    FaceCapture::Receiver::Options options;
    options.port = capture.port;
    options.address = capture.address;
    options.phone = capture.phone;
    if (!capture.receiver.Start(options, message)) { document.error = message; return false; }
    document.error.clear();
    capture.frame = {};
    message = "Listening for a captured face on port " + std::to_string(capture.port) + (options.address.empty() ? "" : " of " + options.address) +
        (options.phone.empty() ? "." : ", asked " + options.phone + " for it.");
    return true;
}

bool EditorState::RecordFaceCapture(AnimationDocument& document, std::string& message)
{
    auto& capture = document.faceCapture;
    if (!capture.receiver.Listening() && !StartFaceCapture(document, message)) return false;
    if (!EditedClip(document)) { message = document.error = NeedsClip; return false; }
    capture.recorded.clear();
    capture.recording = true;
    capture.clip = document.clipIndex;
    capture.start = AnimationLocalTime(document, document.rigIndex, document.clipIndex);
    capture.playhead = document.playheadSeconds;
    message = "Recording the face from " + Seconds(capture.start) + " on.";
    return true;
}

bool EditorState::StopFaceCapture(AnimationDocument& document, std::string& message)
{
    auto& capture = document.faceCapture;
    if (!capture.recording)
    {
        const bool listened = capture.receiver.Listening();
        capture.receiver.Stop();
        message = listened ? "Stopped listening after " + Count(capture.receiver.FrameCount(), "frame") + "." : "No face capture is running.";
        return listened;
    }
    capture.recording = false;
    const auto frames = std::move(capture.recorded);
    capture.recorded.clear();
    if (capture.clip != document.clipIndex) { message = document.error = "Another clip was chosen during the recording, so nothing was keyed."; return false; }
    document.playheadSeconds = capture.playhead;
    const bool done = KeyFaceFrames(document, frames, capture.start, message);
    SampleAnimationDocument(document);
    return done;
}

void EditorState::UpdateFaceCapture(AnimationDocument& document)
{
    auto& capture = document.faceCapture;
    if (!capture.receiver.Listening()) return;
    const auto frames = capture.receiver.Poll();
    for (auto frame : frames)
    {
        if (capture.recording) capture.recorded.push_back(frame); // smoothed when it is keyed
        FaceCapture::Smooth(capture.frame, frame, capture.smoothing);
        capture.frame = frame;
    }
    const auto* rig = AnimationControls(document);
    if (!capture.receiver.FrameCount() || !rig) return;
    if (capture.recording && !capture.recorded.empty())
    {
        // The body goes on under the face, at the time the face was at.
        const float at = capture.playhead + static_cast<float>(capture.recorded.back().time - capture.recorded.front().time);
        if (at != document.playheadSeconds) { document.playheadSeconds = at; SampleAnimationDocument(document); }
    }
    // A moving playhead took the values of the last frame away.
    if (frames.empty() && !rig->SetValues().empty()) return;
    const bool playing = document.playing && !capture.recording;
    SetAnimationControls(document, FaceCapture::Values(*rig, FaceCapture::Map(*rig), capture.frame, capture.settings));
    document.playing = playing;
}

void EditorState::DrawAnimationCapture(IEditorUi& ui, AnimationDocument& document)
{
    const auto log = [&](bool done, const std::string& message)
    { if (auto* console = GetConsole()) console->AddLog(done ? ConsoleView::Level::Info : ConsoleView::Level::Warning, "[Animation] " + message); };
    // Only for a rig with a mouth to key, or a face to move.
    const auto* rig = AnimationControls(document);
    std::string message;
    const HWND window = m_window ? m_window->GetHWND() : nullptr;
    const auto percent = [&](const char* label, float& value)
    {
        Gui::SetNextItemWidth(Gui::Px(120.f));
        Gui::DragFloat(label, &value, .05f, 0.f, 20.f, "%.2f %%", GuiSliderFlags_AlwaysClamp);
        ui.Tooltip("How far the curve may be from what was heard or seen where a key is left out; 0 keeps every key");
    };
    if (rig && !LipSync::Map(*rig).empty() && Gui::TreeNode("Lip sync"))
    {
        auto& settings = document.lipSync;
        ui.DisabledLabel("Keys the mouth from recorded speech, at the playhead.");
        Gui::SetNextItemWidth(-80.f);
        Gui::InputTextWithHint("##speech", "Audio file (.wav, .mp3, .flac, .ogg)", settings.file, sizeof(settings.file));
        Gui::SameLine();
        if (ui.Button("Browse...##speech")) Browse(window, L"Audio (*.wav;*.mp3;*.flac;*.ogg)\0*.wav;*.mp3;*.flac;*.ogg\0All Files (*.*)\0*.*\0", settings.file);
        Gui::SetNextItemWidth(Gui::Px(120.f));
        Gui::DragFloat("Strength##speech", &settings.strength, .01f, 0.f, 3.f, "%.2f", GuiSliderFlags_AlwaysClamp);
        Gui::SetNextItemWidth(Gui::Px(120.f));
        Gui::DragFloat("Smoothing##speech", &settings.smoothing, .002f, 0.f, .3f, "%.3f s", GuiSliderFlags_AlwaysClamp);
        percent("Key error##speech", settings.keyErrorPercent);
        Gui::BeginDisabled(!settings.file[0]);
        if (ui.Button("Key lip sync")) { const bool done = LipSyncAnimation(document, settings.file, message); log(done, message); }
        Gui::EndDisabled();
        ui.Tooltip("Tells vowels, hissing and closed lips apart by their sound. Replaces the mouth's keys for as long as the recording is.");
        Gui::TreePop();
    }
    auto& capture = document.faceCapture;
    if (!rig || (!capture.receiver.Listening() && FaceCapture::Map(*rig).empty()) || !Gui::TreeNode("Face capture")) return;
    ui.DisabledLabel("A phone's 52 ARKit shapes move the face controls.");
    const bool listening = capture.receiver.Listening();
    Gui::BeginDisabled(listening);
    const auto app = std::find_if(FaceCapture::Apps.begin(), FaceCapture::Apps.end(), [&](const auto& item) { return item.port == capture.port; });
    Gui::SetNextItemWidth(Gui::Px(160.f));
    if (Gui::BeginCombo("App", app == FaceCapture::Apps.end() ? "Another port" : app->name))
    {
        for (const auto& item : FaceCapture::Apps) if (Gui::Selectable(item.name, item.port == capture.port)) capture.port = item.port;
        Gui::EndCombo();
    }
    Gui::SetNextItemWidth(Gui::Px(160.f));
    if (Gui::InputInt("Port", &capture.port, 0)) capture.port = std::clamp(capture.port, 1024, 65535);
    ui.Tooltip("Where the app sends to. Any of the three formats is read on any port.");
    Gui::SetNextItemWidth(Gui::Px(160.f));
    Gui::InputTextWithHint("Phone's address", "iFacialMocap only", capture.phone, sizeof(capture.phone));
    ui.Tooltip("iFacialMocap sends once it is asked to; the other apps are given this computer's address in their own settings");
    Gui::SetNextItemWidth(Gui::Px(160.f));
    Gui::InputTextWithHint("Listen on", "every network", capture.address, sizeof(capture.address));
    ui.Tooltip("One address of this computer, to be reached through that network only");
    Gui::EndDisabled();
    if (!listening)
    {
        if (ui.Button("Listen")) { const bool done = StartFaceCapture(document, message); log(done, message); }
        ui.Tooltip("Opens the port until Stop; Windows may ask whether to allow it");
    }
    else
    {
        if (!capture.recording && ui.Button("Record")) { const bool done = RecordFaceCapture(document, message); log(done, message); }
        if (capture.recording && ui.Button("Stop and key")) { const bool done = StopFaceCapture(document, message); log(done, message); }
        Gui::SameLine();
        Gui::BeginDisabled(capture.recording);
        if (ui.Button("Stop##listening")) { const bool done = StopFaceCapture(document, message); log(done, message); }
        Gui::EndDisabled();
        const size_t count = capture.receiver.FrameCount();
        if (!count) ui.DisabledLabel(capture.receiver.Unknown() ? "Packets come, but none of a face." : "Nothing has come yet.");
        else ui.DisabledLabel((Count(count, "frame") + " from " + capture.receiver.Sender() + (capture.receiver.Now() - capture.frame.time > 1. ? ", silent now" : "") +
            (capture.recording ? ", recording" : "")).c_str());
        Gui::BeginDisabled(!count);
        if (ui.Button("Take as neutral")) capture.settings.neutral = capture.frame.shapes;
        Gui::EndDisabled();
        ui.Tooltip("The face as it is now is the one at rest");
    }
    if (std::any_of(capture.settings.neutral.begin(), capture.settings.neutral.end(), [](float value) { return value != 0.f; }))
    {
        if (listening) Gui::SameLine();
        if (ui.Button("Forget neutral")) capture.settings.neutral = {};
    }
    Gui::SetNextItemWidth(Gui::Px(120.f));
    Gui::DragFloat("Strength##face", &capture.settings.strength, .01f, 0.f, 3.f, "%.2f", GuiSliderFlags_AlwaysClamp);
    Gui::SetNextItemWidth(Gui::Px(120.f));
    Gui::DragFloat("Smoothing##face", &capture.smoothing, .002f, 0.f, .5f, "%.3f s", GuiSliderFlags_AlwaysClamp);
    percent("Key error##face", capture.keyErrorPercent);
    Gui::SetNextItemWidth(-80.f);
    Gui::InputTextWithHint("##recording", "Live Link Face recording (.csv)", capture.file, sizeof(capture.file));
    Gui::SameLine();
    if (ui.Button("Browse...##face")) Browse(window, L"Live Link Face recording (*.csv)\0*.csv\0All Files (*.*)\0*.*\0", capture.file);
    Gui::BeginDisabled(!capture.file[0]);
    if (ui.Button("Key recording")) { const bool done = ImportFaceCapture(document, capture.file, message); log(done, message); }
    Gui::EndDisabled();
    Gui::TreePop();
}
}
