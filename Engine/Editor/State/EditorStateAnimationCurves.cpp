#include "pch.h"
#include "Editor/State/EditorState.h"
#include "Editor/State/EditorStateDocuments.h"
#include "Editor/Core/Animation/AnimationClipEditing.h"
#include "Editor/Core/Animation/AnimationDocumentAccess.h"
#include "Editor/Core/Animation/AnimationPropertySearch.h"
#include "Editor/Core/Animation/AnimationTimelineVisuals.h"
#include "Editor/Core/View/Templates/SwitchedOnButton.h"
#include "Core/Components/Animation/AnimationBone.h"
#include "Core/Components/Animation/AnimationManager.h"
#include "Core/Components/Animation/ControlRig.h"
#include "Core/Components/Animation/Skeleton.h"
#include "Core/Model/Animation/AnimationCurve.h"
#include "Core/Scene/Object.h"
#include "Core/UI/Gui/Gui.h"
#include <cfloat>
#include <cmath>
#include <cstdio>

// The Animation Editor's curves: how keys meet, and a view to shape a control's
// curve by hand. A bone's curves are shown and eased there.
namespace Engine::Editor
{
using namespace AnimationDocumentAccess;
using namespace AnimationTimelineVisuals;
using namespace AnimationPropertySearch;
using Engine::Components::ControlRig;
using Engine::Model::KeyEase;
namespace Curve = Engine::Model::AnimationCurve;

bool EditorState::EaseAnimationKeys(AnimationDocument& document, KeyEase ease, std::optional<glm::vec2> slopes)
{
    const auto track = std::find_if(document.tracks.begin(), document.tracks.end(), [&](const auto& item) { return item.index == document.rigIndex; });
    if (track == document.tracks.end() || !track->sourceManager) return false;
    auto before = track->sourceManager->clips;
    bool changed = false;
    for (const auto& key : document.selectedKeys)
    {
        if (key.rigIndex != document.rigIndex || key.clipIndex < 0 || key.clipIndex >= static_cast<int>(track->sourceManager->clips.size())) continue;
        auto& clip = track->sourceManager->clips[key.clipIndex];
        const auto each = [&](const std::vector<float>& times, const auto& apply)
        {
            for (size_t i = 0; i < times.size(); ++i)
                if (std::abs(times[i] - key.time) <= 1e-4f) { apply(i); return; }
        };
        if (AnimationClipEditing::ParameterTrack(clip, key.nodeIndex))
        {
            auto& parameter = clip.rigParameters[key.nodeIndex & ~AnimationClipEditing::ParameterBit];
            each(parameter.times, [&](size_t i)
            {
                // Free starts from the curve as it is.
                const glm::vec2 now = slopes.value_or(Curve::Slopes(parameter, i));
                const auto wanted = ease == KeyEase::Free ? Engine::Model::AnimationClip::TrackEase{ ease, now.x, now.y } : Engine::Model::AnimationClip::TrackEase{ ease };
                const auto had = i < parameter.eases.size() ? parameter.eases[i] : Engine::Model::AnimationClip::TrackEase{};
                if (had.ease == wanted.ease && had.in == wanted.in && had.out == wanted.out) return;
                Curve::SetEase(parameter, i, wanted);
                changed = true;
            });
        }
        else for (auto& channel : clip.channels)
            if (channel.nodeIndex == key.nodeIndex && channel.path != Engine::Model::AnimationChannel::Path::Weights)
                each(channel.times, [&](size_t i) { if (Curve::EaseOf(channel, i) != ease) changed = Curve::SetEase(channel, i, ease) || changed; });
    }
    if (!changed) return false;
    document.error.clear();
    RecordAnimationEdit(document, std::move(before));
    return true;
}

bool EditorState::ReplaceAnimationParameterTrack(AnimationDocument& document, const Engine::Model::AnimationClip::ComponentMorphTrack& track)
{
    if (!document.sourceManager || document.clipIndex < 0 || document.clipIndex >= static_cast<int>(document.sourceManager->clips.size())) return false;
    auto before = document.sourceManager->clips;
    auto& clip = document.sourceManager->clips[document.clipIndex];
    for (auto& existing : clip.rigParameters)
        if (existing.name == track.name)
        {
            existing = track;
            if (!track.times.empty()) clip.duration = std::max(clip.duration, track.times.back());
            RecordAnimationEdit(document, std::move(before));
            return true;
        }
    return false;
}

namespace
{
constexpr const char* BoneParts[] { "position", "rotation", "scale" };
constexpr GuiU32 LineColors[] { GUI_COL32(255, 120, 110, 255), GUI_COL32(125, 220, 120, 255), GUI_COL32(110, 165, 255, 255) };
constexpr float HandleLength = 46.f;

// 1, 2 or 5 times a power of ten, at least this much.
float GridStep(float least)
{
    if (!(least > 0.f) || !std::isfinite(least)) return 1.f;
    const float power = std::pow(10.f, std::floor(std::log10(least)));
    for (const float factor : { 1.f, 2.f, 5.f }) if (power * factor >= least) return power * factor;
    return power * 10.f;
}

// Every drawn value of a curve: one for a parameter, three for a part of a bone.
struct CurveSource
{
    const Engine::Model::AnimationClip::ComponentMorphTrack* track = nullptr;
    const Engine::Model::AnimationChannel* channel = nullptr;
    bool stepped = false;               // a toggle or choice switches at its keys
    mutable std::vector<float> scratch;

    int Count() const { return channel ? 3 : 1; }
    const std::vector<float>& Times() const { return channel ? channel->times : track->times; }
    glm::vec3 At(float time, const glm::vec3* last = nullptr) const
    {
        if (track)
        {
            if (!stepped) return glm::vec3(Curve::Sample(*track, time));
            const auto next = std::upper_bound(track->times.begin(), track->times.end(), time + 1e-4f);
            return glm::vec3(track->weights[next == track->times.begin() ? 0 : next - track->times.begin() - 1]);
        }
        Curve::Sample(*channel, time, scratch);
        if (channel->path != Engine::Model::AnimationChannel::Path::Rotation || scratch.size() < 4)
            return scratch.size() < 3 ? glm::vec3(0.f) : glm::vec3(scratch[0], scratch[1], scratch[2]);
        glm::vec3 angles = glm::degrees(glm::eulerAngles(glm::normalize(glm::quat(scratch[3], scratch[0], scratch[1], scratch[2]))));
        if (last) for (int i = 0; i < 3; ++i) angles[i] += 360.f * std::round(((*last)[i] - angles[i]) / 360.f);
        return angles;
    }
};
}

void EditorState::DrawAnimationCurves(IEditorUi& ui, AnimationDocument& document)
{
    if (!AnimationPropertiesHeader(document, "Curves")) return;
    using Part = AnimationDocument::CurveView::Part;
    using Track = Engine::Model::AnimationClip::ComponentMorphTrack;
    auto& view = document.curve;
    auto* rig = AnimationControls(document);
    if (!document.sourceManager || !document.poseSkeleton || document.clipIndex < 0 || document.clipIndex >= static_cast<int>(document.sourceManager->clips.size()))
    { ui.DisabledLabel("Choose an animation to see its curves."); view.edited.reset(); return; }
    const auto& clip = document.sourceManager->clips[document.clipIndex];
    Gui::PushID("AnimationCurves");

    // ---- What is shown: the control or bone chosen last, or the combo's choice ----
    const auto& joints = document.poseSkeleton->ResolveJoints();
    const auto* joint = document.selectedBone >= 0 && document.selectedBone < static_cast<int>(joints.size()) ? joints[document.selectedBone] : nullptr;
    const auto* bone = joint ? joint->GetComponent<Engine::Components::AnimationBone>() : nullptr;
    const auto& palette = document.poseSkeleton->jointNodes;
    const unsigned boneNode = bone ? bone->nodeIndex : joint && document.selectedBone < static_cast<int>(palette.size()) ? palette[document.selectedBone] : ~0u;
    const auto findTrack = [&](const std::string& name) -> const Track*
    {
        for (const auto& track : clip.rigParameters) if (track.name == name && !track.times.empty() && track.times.size() == track.weights.size()) return &track;
        return nullptr;
    };
    const auto findChannel = [&](int part) -> const Engine::Model::AnimationChannel*
    {
        for (const auto& channel : clip.channels)
            if (joint && channel.nodeIndex == boneNode && static_cast<int>(channel.path) == part && !channel.times.empty() && channel.valueWidth == (part == 1 ? 4u : 3u)) return &channel;
        return nullptr;
    };
    const std::string control = document.controlSelected, boneText = std::to_string(document.selectedBone);
    if (const std::string selection = control + "\n" + boneText; selection != view.followed)
    {
        const size_t split = view.followed.rfind('\n');
        const bool otherBone = split != std::string::npos && view.followed.substr(split + 1) != boneText;
        view.followed = selection;
        std::string wanted;
        if (!otherBone && rig)
        {
            if (findTrack(control)) wanted = "=" + control;
            else for (const auto& item : rig->controls)
                if (item.name == control) for (const auto* name : { &item.xParameter, &item.yParameter }) if (wanted.empty() && findTrack(*name)) wanted = "=" + *name;
        }
        if (wanted.empty() && otherBone) for (const int part : { 1, 0, 2 }) if (wanted.empty() && findChannel(part)) wanted = std::to_string(part);
        if (!wanted.empty() && wanted != view.target) { view.target = wanted; view.fit = true; view.edited.reset(); }
    }
    const auto resolve = [&](CurveSource& source)
    {
        source = {};
        if (view.target.empty()) return false;
        if (view.target[0] == '=') source.track = findTrack(view.target.substr(1));
        else source.channel = findChannel(view.target[0] - '0');
        return source.track || source.channel;
    };
    CurveSource source;
    if (!resolve(source))
    {
        // The first there is.
        view.target.clear();
        for (const auto& track : clip.rigParameters) if (view.target.empty() && findTrack(track.name)) view.target = "=" + track.name;
        for (const int part : { 1, 0, 2 }) if (view.target.empty() && findChannel(part)) view.target = std::to_string(part);
        view.fit = true;
        view.edited.reset();
    }
    const auto label = [&](const std::string& target) { return target[0] == '=' ? target.substr(1) : joint->name + " " + BoneParts[target[0] - '0']; };
    if (!resolve(source))
    { ui.DisabledLabel("No keys to show. Key a control, or select a bone with keys."); Gui::PopID(); return; }
    Gui::SetNextItemWidth(-FLT_MIN);
    if (Gui::BeginCombo("##curve", label(view.target).c_str()))
    {
        const auto item = [&](const std::string& target)
        {
            if (Gui::Selectable((label(target) + "###" + target).c_str(), target == view.target) && target != view.target)
            { view.target = target; view.fit = true; view.edited.reset(); }
        };
        for (const int part : { 0, 1, 2 }) if (findChannel(part)) item(std::to_string(part));
        for (const auto& track : clip.rigParameters) if (findTrack(track.name)) item("=" + track.name);
        Gui::EndCombo();
        resolve(source);
    }
    const auto* parameter = source.track && rig ? rig->FindParameter(source.track->name) : nullptr;
    source.stepped = parameter && parameter->kind != ControlRig::ParameterKind::Slider;
    const std::string parameterName = source.track ? source.track->name : std::string();
    const unsigned node = source.track ? AnimationClipEditing::ParameterNode(static_cast<size_t>(source.track - clip.rigParameters.data())) : boneNode;
    const Track* shownTrack = source.track;
    if (view.edited && source.track && view.edited->name == source.track->name) source.track = &*view.edited;
    const auto selectedKey = [&](float time)
    {
        return std::any_of(document.selectedKeys.begin(), document.selectedKeys.end(), [&](const auto& key)
            { return key.rigIndex == document.rigIndex && key.clipIndex == document.clipIndex && key.nodeIndex == node && std::abs(key.time - time) <= 1e-4f; });
    };
    std::vector<size_t> chosen;
    for (size_t i = 0; i < source.Times().size(); ++i) if (selectedKey(view.edited ? shownTrack->times[i] : source.Times()[i])) chosen.push_back(i);

    // ---- Buttons ----
    Gui::BeginDisabled(chosen.empty() || source.stepped);
    std::optional<KeyEase> ease;
    const KeyEase first = chosen.empty() ? KeyEase::Linear : source.track ? Curve::EaseOf(*source.track, chosen.front()) : Curve::EaseOf(*source.channel, chosen.front());
    static constexpr const char* EaseHelp[] { "Straight lines", "A smooth curve through the key that never swings past its neighbours", "Level at the key: slow in and out",
        "Keeps the value until the next key", "Handles of its own: drag them in the view" };
    for (int i = 0; i <= static_cast<int>(KeyEase::Free); ++i)
    {
        if (i) Gui::SameLine(0.f, Gui::Px(3.f));
        const bool current = !chosen.empty() && static_cast<int>(first) == i;
        SwitchedOnButton look(current);
        if (Gui::Button(Curve::EaseName(static_cast<KeyEase>(i)))) ease = static_cast<KeyEase>(i);
        look.End();
        if (Gui::IsItemHovered(GuiHoveredFlags_AllowWhenDisabled)) Gui::SetTooltip("%s", chosen.empty() ? "Select a key first" : EaseHelp[i]);
    }
    Gui::EndDisabled();
    Gui::SameLine();
    if (Gui::Button("Fit")) view.fit = true;

    // ---- The view ----
    const auto& times = source.Times();
    if (view.fit)
    {
        view.fit = false;
        const float span = std::max(times.back() - times.front(), .1f);
        view.from = times.front() - span * .06f;
        view.to = times.back() + span * .06f;
        view.low = FLT_MAX; view.high = -FLT_MAX;
        glm::vec3 last = source.At(times.front());
        for (int i = 0; i <= 400; ++i)
        {
            last = source.At(times.front() + span * static_cast<float>(i) / 400.f, &last);
            for (int line = 0; line < source.Count(); ++line) { view.low = std::min(view.low, last[line]); view.high = std::max(view.high, last[line]); }
        }
        const float room = std::max((view.high - view.low) * .12f, source.track ? .05f : .01f);
        view.low -= room; view.high += room;
    }
    const GuiVec2 size(std::max(Gui::GetContentRegionAvail().x, Gui::Px(80.f)), Gui::GetFontSize() * 13.f);
    Gui::InvisibleButton("##plot", size, GuiButtonFlags_MouseButtonLeft | GuiButtonFlags_MouseButtonMiddle);
    const GuiVec2 minimum = Gui::GetItemRectMin(), maximum = Gui::GetItemRectMax();
    const bool hovered = Gui::IsItemHovered(), active = Gui::IsItemActive();
    const glm::vec2 scale(size.x / std::max(view.to - view.from, 1e-4f), size.y / std::max(view.high - view.low, 1e-5f));
    const auto at = [&](float time, float value) { return GuiVec2(minimum.x + (time - view.from) * scale.x, maximum.y - (value - view.low) * scale.y); };
    const auto& io = Gui::GetIO();
    const glm::vec2 mouse(view.from + (io.MousePos.x - minimum.x) / scale.x, view.low + (maximum.y - io.MousePos.y) / scale.y);
    const float local = AnimationLocalTime(document, document.rigIndex, document.clipIndex);
    auto* draw = Gui::GetWindowDrawList();
    draw->PushClipRect(minimum, maximum, true);
    draw->AddRectFilled(minimum, maximum, GUI_COL32(24, 27, 33, 255), Gui::Px(4.f));
    const GuiU32 grid = GUI_COL32(255, 255, 255, 18), axis = GUI_COL32(255, 255, 255, 60), text = GUI_COL32(170, 176, 188, 190);
    char number[32];
    const float across = GridStep(Gui::Px(70.f) / scale.x), upward = GridStep(Gui::Px(28.f) / scale.y);
    for (float time = std::ceil(view.from / across) * across; time <= view.to; time += across)
    {
        const float x = at(time, 0.f).x;
        draw->AddLine({ x, minimum.y }, { x, maximum.y }, grid);
        std::snprintf(number, sizeof(number), "%.4g s", std::abs(time) < across * .01f ? 0.f : time);
        draw->AddText({ x + Gui::Px(3.f), maximum.y - Gui::GetFontSize() - Gui::Px(2.f) }, text, number);
    }
    for (float value = std::ceil(view.low / upward) * upward; value <= view.high; value += upward)
    {
        const bool zero = std::abs(value) < upward * .01f;
        const float y = at(0.f, value).y;
        draw->AddLine({ minimum.x, y }, { maximum.x, y }, zero ? axis : grid);
        std::snprintf(number, sizeof(number), "%.4g", zero ? 0.f : value);
        draw->AddText({ minimum.x + Gui::Px(3.f), y - Gui::GetFontSize() - Gui::Px(1.f) }, text, number);
    }
    // The curves, and the places of their keys on them.
    std::vector<GuiVec2> points[3];
    glm::vec3 last = source.At(view.from);
    for (float x = 0.f; x <= size.x; x += 2.f)
    {
        const float time = view.from + x / scale.x;
        last = source.At(time, &last);
        for (int line = 0; line < source.Count(); ++line) points[line].push_back(at(time, last[line]));
    }
    for (int line = 0; line < source.Count(); ++line)
        for (size_t i = 1; i < points[line].size(); ++i)
            draw->AddLine(points[line][i - 1], points[line][i], source.track ? GUI_COL32(255, 210, 110, 255) : LineColors[line], Gui::Px(1.8f));
    if (local >= view.from && local <= view.to)
    { const float x = at(local, 0.f).x; draw->AddLine({ x, minimum.y }, { x, maximum.y }, GUI_COL32(255, 90, 80, 220), Gui::Px(1.5f)); }

    struct Grip { size_t key; Part part; };
    std::optional<Grip> under;
    float closest = Gui::Px(9.f);
    const auto near2 = [&](const GuiVec2& point, const Grip& grip)
    {
        const float distance = std::hypot(point.x - io.MousePos.x, point.y - io.MousePos.y);
        if (distance < closest) { closest = distance; under = grip; }
    };
    std::vector<std::pair<GuiVec2, bool>> keys;
    last = source.At(times.front());
    for (size_t i = 0; i < times.size(); ++i)
    {
        last = source.At(times[i], &last);
        for (int line = 0; line < source.Count(); ++line)
        {
            // The drawn line may lie full turns away from the angles at a key.
            float value = last[line];
            if (source.channel && !points[line].empty() && times[i] >= view.from && times[i] <= view.to)
            {
                const size_t index = std::min(points[line].size() - 1, static_cast<size_t>((times[i] - view.from) * scale.x / 2.f));
                const float drawn = view.low + (maximum.y - points[line][index].y) / scale.y;
                if (source.channel->path == Engine::Model::AnimationChannel::Path::Rotation) value += 360.f * std::round((drawn - value) / 360.f);
            }
            const GuiVec2 point = at(times[i], value);
            keys.emplace_back(point, std::find(chosen.begin(), chosen.end(), i) != chosen.end());
            near2(point, { i, Part::Key });
        }
    }
    // The handles of one selected key.
    if (source.track && chosen.size() == 1 && !source.stepped)
    {
        const size_t key = chosen.front();
        const glm::vec2 slopes = Curve::Slopes(*source.track, key);
        const bool own = Curve::EaseOf(*source.track, key) == KeyEase::Free;
        const GuiVec2 middle = at(times[key], source.track->weights[key]);
        for (const Part part : { Part::In, Part::Out })
        {
            if (part == Part::In ? key == 0 : key + 1 == times.size()) continue;
            const float side = part == Part::In ? -1.f : 1.f;
            glm::vec2 along(scale.x, -(part == Part::In ? slopes.x : slopes.y) * scale.y);
            along = along / glm::length(along) * Gui::Px(HandleLength) * side;
            const GuiVec2 end(middle.x + along.x, middle.y + along.y);
            const GuiU32 color = own ? GUI_COL32(120, 220, 255, 255) : GUI_COL32(120, 170, 190, 130);
            draw->AddLine(middle, end, color, Gui::Px(1.3f));
            draw->AddCircleFilled(end, Gui::Px(4.f), color);
            near2(end, { key, part });
        }
    }
    for (const auto& [point, selected] : keys)
    {
        const float radius = selected ? Gui::Px(5.5f) : Gui::Px(4.5f);
        const GuiVec2 diamond[] { { point.x, point.y - radius }, { point.x + radius, point.y }, { point.x, point.y + radius }, { point.x - radius, point.y } };
        draw->AddConvexPolyFilled(diamond, 4, selected ? GUI_COL32(255, 255, 255, 255) : GUI_COL32(200, 205, 215, 255));
        draw->AddPolyline(diamond, 4, GUI_COL32(20, 22, 27, 255), GuiDrawFlags_Closed, Gui::Px(1.f));
    }
    draw->PopClipRect();
    draw->AddRect(minimum, maximum, GUI_COL32(120, 130, 150, 120), Gui::Px(4.f));

    // ---- The mouse ----
    const auto preview = [&]
    {
        const bool mirrored = document.controlsMirrored;
        document.controlsMirrored = false;
        SetAnimationControls(document, { { view.edited->name, Curve::Sample(*view.edited, local) } });
        document.controlsMirrored = mirrored;
    };
    const auto select = [&](float time, bool add)
    {
        if (!add) document.selectedKeys.clear();
        const auto found = std::find_if(document.selectedKeys.begin(), document.selectedKeys.end(), [&](const auto& key)
            { return key.rigIndex == document.rigIndex && key.clipIndex == document.clipIndex && key.nodeIndex == node && std::abs(key.time - time) <= 1e-4f; });
        if (found == document.selectedKeys.end()) document.selectedKeys.push_back({ document.rigIndex, document.clipIndex, node, time });
        else if (add) document.selectedKeys.erase(found);
    };
    std::optional<Track> commit;
    if (hovered && io.KeyCtrl && io.MouseWheel != 0.f)
    {
        // Around the mouse; with Shift only the values.
        const float factor = std::pow(1.2f, -io.MouseWheel);
        if (!io.KeyShift) { view.from = mouse.x + (view.from - mouse.x) * factor; view.to = std::max(mouse.x + (view.to - mouse.x) * factor, view.from + .01f); }
        if (io.KeyShift || source.track == nullptr) { view.low = mouse.y + (view.low - mouse.y) * factor; view.high = std::max(mouse.y + (view.high - mouse.y) * factor, view.low + 1e-4f); }
    }
    if (active && Gui::IsMouseDragging(GuiMouseButton_Middle, 0.f))
    {
        const glm::vec2 by(io.MouseDelta.x / scale.x, -io.MouseDelta.y / scale.y);
        view.from -= by.x; view.to -= by.x; view.low -= by.y; view.high -= by.y;
    }
    if (hovered && Gui::IsMouseClicked(GuiMouseButton_Left))
    {
        if (under)
        {
            if (under->part == Part::Key) select(times[under->key], io.KeyCtrl || io.KeyShift);
            if (source.track && !io.KeyCtrl && !io.KeyShift)
            {
                view.part = under->part;
                view.key = under->key;
                view.pressed = { io.MousePos.x, io.MousePos.y };
                view.grab = glm::vec2(times[under->key], source.track->weights[under->key]) - mouse;
                view.moved = false;
                view.edited = *source.track;
                source.track = &*view.edited;
            }
        }
        else if (source.track && Gui::IsMouseDoubleClicked(GuiMouseButton_Left) && mouse.x >= 0.f)
        {
            // A key on the curve, which bends it no more than its ease does.
            Track added = *source.track;
            const size_t index = static_cast<size_t>(std::upper_bound(added.times.begin(), added.times.end(), mouse.x) - added.times.begin());
            const KeyEase given = index ? Curve::EaseOf(added, index - 1) : KeyEase::Linear;
            added.weights.insert(added.weights.begin() + index, source.At(mouse.x).x);
            added.times.insert(added.times.begin() + index, mouse.x);
            if (!added.eases.empty()) added.eases.insert(added.eases.begin() + index, { given == KeyEase::Free ? KeyEase::Smooth : given });
            commit = std::move(added);
            select(mouse.x, false);
        }
        else if (!io.KeyCtrl && !io.KeyShift) document.selectedKeys.clear();
    }
    // An empty place takes the playhead along.
    if (active && !view.edited && !under && !commit && Gui::IsMouseDown(GuiMouseButton_Left) && !Gui::IsMouseDoubleClicked(GuiMouseButton_Left) &&
        (Gui::IsMouseClicked(GuiMouseButton_Left) || io.MouseDelta.x != 0.f))
    {
        const float wanted = std::clamp(mouse.x, 0.f, std::max(clip.duration, 0.f));
        if (std::abs(wanted - local) > 1e-4f) { document.playheadSeconds = std::max(0.f, document.playheadSeconds + wanted - local); document.playing = false; SampleAnimationDocument(document); }
    }
    if (view.edited && active && view.key < view.edited->times.size())
    {
        auto& edited = *view.edited;
        const glm::vec2 travelled = glm::vec2(io.MousePos.x, io.MousePos.y) - view.pressed;
        if (!view.moved && glm::length(travelled) > Gui::Px(3.f)) view.moved = true;
        if (view.moved && view.part == Part::Key)
        {
            glm::vec2 place = mouse + view.grab;
            // Shift keeps to one direction. A key never passes its neighbours.
            if (io.KeyShift) (std::abs(travelled.x) > std::abs(travelled.y) ? place.y : place.x) = std::abs(travelled.x) > std::abs(travelled.y) ? shownTrack->weights[view.key] : shownTrack->times[view.key];
            const float before = view.key ? edited.times[view.key - 1] + .001f : 0.f;
            const float after = view.key + 1 < edited.times.size() ? edited.times[view.key + 1] - .001f : 3600.f;
            edited.times[view.key] = std::clamp(place.x, before, std::max(before, after));
            if (parameter) place.y = std::clamp(place.y, parameter->minimum, std::max(parameter->minimum, parameter->maximum));
            edited.weights[view.key] = source.stepped ? std::round(place.y) : place.y;
            preview();
        }
        else if (view.moved)
        {
            const GuiVec2 middle = at(edited.times[view.key], edited.weights[view.key]);
            const float side = view.part == Part::In ? -1.f : 1.f;
            const float x = std::max((io.MousePos.x - middle.x) * side, 1.f) * side;
            const float slope = -(io.MousePos.y - middle.y) / scale.y / (x / scale.x);
            glm::vec2 slopes = Curve::Slopes(edited, view.key);
            // Both handles stay in line unless Alt breaks them.
            if (!io.KeyAlt || view.part == Part::In) slopes.x = slope;
            if (!io.KeyAlt || view.part == Part::Out) slopes.y = slope;
            Curve::SetEase(edited, view.key, { KeyEase::Free, slopes.x, slopes.y });
            preview();
        }
    }
    else if (view.edited)
    {
        if (view.moved && view.key < view.edited->times.size()) { commit = std::move(*view.edited); select(commit->times[view.key], false); }
        view.edited.reset();
    }
    if (hovered && !active && Gui::IsAvailable())
    {
        if (under && under->part == Part::Key && source.track) Gui::SetTooltip("%.3f s: %.3f", times[under->key], source.track->weights[under->key]);
        else if (under && under->part == Part::Key) Gui::SetTooltip("%.3f s", times[under->key]);
        else if (under) Gui::SetTooltip("Drag for a curve of its own; Alt moves one side only");
    }
    if (source.track) ui.DisabledLabel("Drag keys, double-click adds one. Ctrl+wheel zooms, middle mouse moves.");
    else ui.DisabledLabel("A bone's curves: X red, Y green, Z blue. Ctrl+wheel zooms.");

    // ---- One key's numbers ----
    if (source.track && chosen.size() == 1 && !view.edited && !commit)
    {
        const size_t key = chosen.front();
        glm::vec2 numbers(times[key], source.track->weights[key]);
        Gui::SetNextItemWidth(Gui::GetContentRegionAvail().x * .35f);
        const bool time = Gui::InputFloat("s##time", &numbers.x, 0.f, 0.f, "%.4f", GuiInputTextFlags_EnterReturnsTrue);
        Gui::SameLine();
        Gui::SetNextItemWidth(Gui::GetContentRegionAvail().x * .5f);
        const bool value = Gui::InputFloat("Value", &numbers.y, 0.f, 0.f, "%.4f", GuiInputTextFlags_EnterReturnsTrue);
        const bool fits = numbers.x >= 0.f && (!key || numbers.x > times[key - 1] + 1e-3f) && (key + 1 == times.size() || numbers.x < times[key + 1] - 1e-3f);
        if ((time || value) && fits && std::isfinite(numbers.y))
        {
            Track edited = *source.track;
            edited.times[key] = numbers.x;
            edited.weights[key] = parameter ? std::clamp(numbers.y, parameter->minimum, std::max(parameter->minimum, parameter->maximum)) : numbers.y;
            select(numbers.x, false);
            commit = std::move(edited);
        }
    }
    Gui::PopID();
    // Last, since these replace the clip that was drawn.
    if (commit)
    {
        if (rig) rig->ClearValue(parameterName);
        ReplaceAnimationParameterTrack(document, *commit);
    }
    else if (ease) EaseAnimationKeys(document, *ease);
}
}
