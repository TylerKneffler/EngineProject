#include "Editor/Core/Importers/AnimationKeySettings.h"
#include "Core/AssetRecord.h"
#include "Core/Model/Animation/DeformBones.h"
#include "Editor/Core/Importers/AssetJobControl.h"
#include "Editor/Core/Importers/FbxModelDecoder.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/Importers/ModelAssetWriter.h"
#include <cmath>
#include <cwchar>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "imgui.h"

namespace Engine::Editor
{
namespace
{
constexpr const char* ReduceKey = "animationReduceKeys";
constexpr const char* RotationKey = "animationRotationErrorDegrees";
constexpr const char* PositionKey = "animationPositionErrorPercent";
constexpr const char* ValueKey = "animationValueErrorPercent";

float Read(const AnimationKeySettings::Settings& settings, const char* key, float fallback)
{
    const auto found = settings.find(key);
    const auto* value = found == settings.end() ? nullptr : std::get_if<double>(&found->second);
    return value ? static_cast<float>(*value) : fallback;
}
}

AnimationKeySettings::Settings AnimationKeySettings::Defaults()
{
    Settings settings;
    Write({}, settings);
    return settings;
}

AnimationKeySettings::Reduction AnimationKeySettings::Read(const Settings& settings)
{
    Reduction result;
    const auto reduce = settings.find(ReduceKey);
    if (reduce != settings.end())
        if (const auto* value = std::get_if<bool>(&reduce->second)) result.enabled = *value;
    result.rotationDegrees = Editor::Read(settings, RotationKey, result.rotationDegrees);
    result.positionPercent = Editor::Read(settings, PositionKey, result.positionPercent);
    result.valuePercent = Editor::Read(settings, ValueKey, result.valuePercent);
    return result;
}

void AnimationKeySettings::Write(const Reduction& reduction, Settings& settings)
{
    settings[ReduceKey] = reduction.enabled;
    settings[RotationKey] = static_cast<double>(reduction.rotationDegrees);
    settings[PositionKey] = static_cast<double>(reduction.positionPercent);
    settings[ValueKey] = static_cast<double>(reduction.valuePercent);
}

bool AnimationKeySettings::DrawErrors(Reduction& reduction)
{
    const auto field = [](const char* label, float& value, const char* format, const char* help)
    {
        ImGui::SetNextItemWidth(130.f);
        const bool changed = ImGui::InputFloat(label, &value, 0.f, 0.f, format);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
        return changed;
    };
    bool changed = field("Rotation error (degrees)", reduction.rotationDegrees, "%.3f", "How far a bone may turn from the imported motion between two keys.");
    changed = field("Position error (% of size)", reduction.positionPercent, "%.3f", "How far a bone may move from the imported motion, in percent of the model's size.") || changed;
    return field("Scale and morph error (%)", reduction.valuePercent, "%.3f", "How far a scale or a morph weight may be off; 100% is a full morph.") || changed;
}

void AnimationKeySettings::Draw(Settings& settings)
{
    ImGui::Separator();
    ImGui::TextUnformatted("Animation keys");
    Reduction reduction = Read(settings);
    bool changed = ImGui::Checkbox("Remove keys the motion does not need", &reduction.enabled);
    ImGui::TextWrapped(reduction.enabled
        ? "Curves are sampled many times a second. A sample on the line between its neighbours is removed; the file's own key times are kept first."
        : "Keeps every key, sampled ones included.");
    ImGui::BeginDisabled(!reduction.enabled);
    changed = DrawErrors(reduction) || changed;
    ImGui::EndDisabled();
    if (changed) Write(reduction, settings);
}

std::string AnimationKeySettings::Problem(const Reduction& reduction)
{
    if (!reduction.enabled) return {};
    const auto usable = [](float value, float most) { return std::isfinite(value) && value >= 0.f && value <= most; };
    if (!usable(reduction.rotationDegrees, 45.f)) return "The rotation error must be 0 to 45 degrees.";
    if (!usable(reduction.positionPercent, 100.f)) return "The position error must be 0 to 100 percent.";
    if (!usable(reduction.valuePercent, 100.f)) return "The scale and morph error must be 0 to 100 percent.";
    return {};
}

bool AnimationKeySettings::ParseArgument(const std::wstring& argument, Settings& settings)
{
    Reduction reduction = Read(settings);
    const auto number = [&](const wchar_t* option, float& value)
    {
        const size_t length = std::wcslen(option);
        if (argument.compare(0, length, option) != 0 || argument.size() == length) return false;
        wchar_t* end = nullptr;
        value = std::wcstof(argument.c_str() + length, &end);
        return *end == L'\0';
    };
    if (argument == L"--keep-all-keys") reduction.enabled = false;
    else if (!number(L"--rotation-error=", reduction.rotationDegrees) && !number(L"--position-error=", reduction.positionPercent) &&
        !number(L"--value-error=", reduction.valuePercent)) return false;
    Write(reduction, settings);
    return true;
}

const char* AnimationKeySettings::OptionsHelp()
{
    return "--keep-all-keys, --rotation-error=<degrees>, --position-error=<% of size>, --value-error=<%>";
}

std::vector<AnimationKeySettings::Reduction::RestNode> AnimationKeySettings::RestNodes(const Engine::Model::ImportedModel& model)
{
    std::vector<Reduction::RestNode> result(model.nodes.size());
    std::vector<glm::mat4> world(model.nodes.size(), glm::mat4(1.f));
    std::vector<char> known(model.nodes.size(), 0);
    // Parents may come after their children.
    const auto place = [&](auto&& self, size_t index) -> const glm::mat4&
    {
        if (known[index]) return world[index];
        known[index] = 1;
        const auto& node = model.nodes[index];
        const glm::mat4 parent = node.parent >= 0 && static_cast<size_t>(node.parent) < model.nodes.size()
            ? self(self, static_cast<size_t>(node.parent)) : glm::mat4(1.f);
        world[index] = parent * glm::translate(glm::mat4(1.f), node.translation) * glm::mat4_cast(node.rotation) * glm::scale(glm::mat4(1.f), node.scale);
        result[index] = { glm::vec3(world[index][3]), Reduction::LargestScale(parent) };
        return world[index];
    };
    for (size_t index = 0; index < model.nodes.size(); ++index) place(place, index);
    return result;
}

AnimationKeySettings::Reduction::Count AnimationKeySettings::Reduce(Engine::Model::ImportedModel& model, const Reduction& reduction)
{
    Reduction::Count total;
    const auto positions = reduction.Positions(RestNodes(model));
    for (auto& animation : model.animations)
        for (size_t index = 0; index < animation.channels.size(); ++index)
        {
            auto& channel = animation.channels[index];
            total += reduction.Reduce(channel, positions(channel.nodeIndex),
                index < animation.sourceKeyTimes.size() ? &animation.sourceKeyTimes[index] : nullptr);
        }
    return total;
}

std::string AnimationKeySettings::Describe(const Reduction& reduction, const Reduction::Count& count)
{
    if (!count.before) return {};
    return reduction.enabled ? "Kept " + std::to_string(count.after) + " of " + std::to_string(count.before) + " animation keys"
        : "Kept all " + std::to_string(count.before) + " animation keys";
}

void RegisterFbxImportFormat()
{
    ImportFormat fbx;
    fbx.extension = ".fbx";
    fbx.description = "3D model or animation";
    fbx.options = AnimationKeySettings::OptionsHelp();
    fbx.defaultSettings = [] { return AnimationKeySettings::Defaults(); };
    fbx.drawSettings = AnimationKeySettings::Draw;
    fbx.validateSettings = [](const AnimationKeySettings::Settings& settings)
    { return AnimationKeySettings::Problem(AnimationKeySettings::Read(settings)); };
    fbx.parseArgument = AnimationKeySettings::ParseArgument;
    fbx.import = [](const ImportRequest& request) -> Engine::Model::ModelImportResult
    {
        Engine::Model::ImportedModel model;
        std::string error;
        if (!FbxModelDecoder::Decode(request.sourcePath, model, error))
            return { false, {}, {}, {}, error.empty() ? "Could not decode FBX" : error };
        AssetJobCheckpoint(0.5f);
        const auto reduction = AnimationKeySettings::Read(request.settings);
        const auto count = AnimationKeySettings::Reduce(model, reduction);
        auto result = ModelAssetWriter::Write(model, request.sourcePath, request.assetsDirectory);
        if (!result.success) return result;
        if (const auto connected = Engine::Model::DeformBones::Describe(model.connectedBones); !connected.empty())
            result.note += (result.note.empty() ? "" : "\n") + connected;
        if (!count.before) return result;
        result.note += (result.note.empty() ? "" : "\n") + AnimationKeySettings::Describe(reduction, count);
        if (auto record = Engine::Core::AssetRecord::Load(result.prefabPath))
        {
            AnimationKeySettings::Write(reduction, record->importSettings);
            record->Save(result.prefabPath);
        }
        return result;
    };
    ImportExtensions::RegisterFormat(std::move(fbx));
}
}
