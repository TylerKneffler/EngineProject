#include "Editor/Core/View/Templates/Assets/AssetInspectorTemplate.h"
#include "Editor/Core/View/Templates/Common/AssetPathTemplate.h"
#include "Core/UI/Gui/Gui.h"
#include "Editor/UI/IEditorUi.h"
#include "Editor/Core/Importers/ImportExtensions.h"
#include "Editor/Core/Paint/BrushPreset.h"
#include "Editor/Core/Paint/BrushPreview.h"
#include <limits>
#include <sstream>
#include "Core/AssetRecord.h"
#include "Core/Components/Materials/Texture.h"
#include "Core/Components/Materials/Material.h"
#include "Core/Graphics/IGraphicsProvider.h"
#include "Core/Graphics/IGraphicsTexture.h"
#include "Core/Rendering/Sprites/SpriteAnimationAsset.h"
#include "Core/Rendering/Sprites/SpriteSheetAsset.h"
#include "Core/Rendering/Sprites/TilesetAsset.h"
#include "Core/Rendering/Sprites/SpriteSheetEditing.h"
#include <chrono>
#include "Core/Scene/Scene.h"
#include "Core/Model/Animation/PoseAsset.h"
#include "Core/Model/Animation/RigAsset.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <pugixml.hpp>

namespace Engine::Editor
{
namespace
{
std::string XmlDisplayName(const char* rawName)
{
    std::string name = rawName ? rawName : "Property";
    const std::size_t colon = name.find(':');
    if (colon != std::string::npos)
        name.erase(0, colon + 1);
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos)
        name.erase(0, dot + 1);
    if (!name.empty())
        name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    return name;
}

bool ParseFloat(const char* value, float& result)
{
    if (!value || !*value)
        return false;
    char* end = nullptr;
    result = std::strtof(value, &end);
    return end && *end == '\0';
}

std::string ImportSettingText(const Engine::Model::AssetImportSetting& setting)
{
    if (const auto* value = std::get_if<bool>(&setting))
        return *value ? "true" : "false";
    if (const auto* value = std::get_if<double>(&setting))
        return std::to_string(*value);
    return std::get<std::string>(setting);
}

bool DrawPrefabFields(IEditorUi& ui, pugi::xml_node parent,
    const std::string& prefix, bool prefabObjectRoot = false)
{
    bool changed = false;
    std::size_t index = 0;
    for (pugi::xml_node node : parent.children())
    {
        const std::string nodeName = node.name();
        const std::string id = prefix + "/" + node.name() + "/" +
            std::to_string(index++);

        if (prefabObjectRoot && nodeName == "children")
            continue;
        if (prefabObjectRoot && nodeName == "components")
        {
            // Match the regular object inspector: components are peer sections,
            // not nested inside an extra serialized collection accordion.
            changed = DrawPrefabFields(ui, node, id) || changed;
            continue;
        }

        const std::string label = XmlDisplayName(node.name());
        ui.PushId(id.c_str());
        const std::size_t children = static_cast<std::size_t>(
            std::distance(node.children().begin(), node.children().end()));
        if (children == 3 && std::string(node.first_child().name()) == "item")
        {
            float values[3]{};
            bool numeric = true;
            std::size_t item = 0;
            for (pugi::xml_node value : node.children("item"))
                numeric = ParseFloat(value.text().as_string(), values[item++]) && numeric;
            if (numeric && ui.DragFloat3(label.c_str(), values, 0.01f))
            {
                item = 0;
                for (pugi::xml_node value : node.children("item"))
                    value.text().set(values[item++]);
                changed = true;
            }
        }
        else if (children > 0)
        {
            if (ui.PropertyGroupHeader(label.c_str(), false))
                changed = DrawPrefabFields(ui, node, id) || changed;
        }
        else
        {
            const std::string text = node.text().as_string();
            if (text == "true" || text == "false")
            {
                bool value = text == "true";
                if (ui.Checkbox(label.c_str(), &value))
                {
                    node.text().set(value);
                    changed = true;
                }
            }
            else
            {
                float number = 0.f;
                if (ParseFloat(text.c_str(), number))
                {
                    if (ui.DragFloat(label.c_str(), &number, 0.01f))
                    {
                        node.text().set(number);
                        changed = true;
                    }
                }
                else
                {
                    char value[512]{};
                    strncpy_s(value, sizeof(value), text.c_str(), _TRUNCATE);
                    if (ui.InputText(label.c_str(), value, sizeof(value)))
                    {
                        node.text().set(value);
                        changed = true;
                    }
                }
            }
        }
        ui.PopId();
    }
    return changed;
}
}

AssetInspectorTemplate::~AssetInspectorTemplate() = default;

void AssetInspectorTemplate::DrawSliceSection(IEditorUi& ui, const std::string& image, const std::string& sheet)
{
    using Engine::Rendering::SpriteSheetSlicer;
    ui.Separator();
    ui.Label("Slice Into Frames");
    if (ui.IsItemHovered())
        ui.Tooltip("Cuts the image into frames, by a grid or around its opaque areas, and writes them as an animation of "
            "the sprite sheet (its other animations stay). 'engine spritesheet slice' does the same.");
    static const char* const Modes[] = { "Automatic", "Grid" };
    ui.Combo("Slice By", &m_sliceMode, Modes, 2);
    if (m_sliceMode == 1)
    {
        if (m_slice.cellWidth <= 0) m_slice.cellWidth = m_slice.cellHeight = 16;
        ui.SliderInt("Cell Width", &m_slice.cellWidth, 1, 512);
        ui.SliderInt("Cell Height", &m_slice.cellHeight, 1, 512);
        ui.SliderInt("Margin", &m_slice.margin, 0, 64);
        ui.SliderInt("Spacing", &m_slice.spacing, 0, 64);
        ui.Checkbox("Skip Empty Cells", &m_slice.skipEmpty);
    }
    else
    {
        ui.SliderInt("Join Within (px)", &m_slice.merge, 0, 32);
        ui.SliderInt("Smallest (px)", &m_slice.minimumSize, 1, 64);
    }
    ui.SliderInt("Alpha Above", &m_slice.alphaThreshold, 0, 254);
    ui.InputText("Animation", m_sliceAnimation, sizeof(m_sliceAnimation));
    ui.DragFloat("Frame Seconds", &m_sliceDuration, 0.005f, 0.001f, 10.f);
    const std::string target = "Slice into " + std::filesystem::path(sheet).filename().string();
    if (ui.Button(target.c_str()))
    {
        Engine::Rendering::SpriteSliceSettings settings = m_slice;
        if (m_sliceMode == 0) settings.cellWidth = settings.cellHeight = 0;
        std::vector<Engine::Rendering::SpriteSliceRect> frames;
        std::string error;
        const std::string animation = m_sliceAnimation[0] ? m_sliceAnimation : "Default";
        if (SpriteSheetSlicer::SliceFile(image, settings, frames, error) &&
            SpriteSheetSlicer::WriteAnimation(sheet, image, animation, frames, std::max(m_sliceDuration, 0.001f), true, error))
        {
            m_sliceMessage = "Wrote " + std::to_string(frames.size()) + " frames as " + animation + ".";
            if (OnContentsChanged) OnContentsChanged(sheet);
        }
        else m_sliceMessage = error;
    }
    if (!m_sliceMessage.empty()) ui.DisabledLabel(m_sliceMessage.c_str());
}

void AssetInspectorTemplate::DrawFrameTimeline(IEditorUi& ui, const Engine::Rendering::SpriteSheetAsset& sheet,
    Engine::Scene::Scene* scene)
{
    namespace Editing = Engine::Rendering::SpriteSheetEditing;
    const auto& animations = sheet.GetAnimations();
    if (animations.empty()) return;
    ui.Separator();
    ui.Label("Frame Timeline");
    std::vector<const char*> names;
    for (const auto& animation : animations) names.push_back(animation.name.c_str());
    m_timelineAnimation = std::clamp(m_timelineAnimation, 0, static_cast<int>(names.size()) - 1);
    if (ui.Combo("Animation", &m_timelineAnimation, names.data(), static_cast<int>(names.size()))) m_timelineFrame = 0;
    const auto& animation = animations[size_t(m_timelineAnimation)];
    if (animation.frames.empty()) return;
    m_timelineFrame = std::clamp(m_timelineFrame, 0, static_cast<int>(animation.frames.size()) - 1);

    // The image all frames come from (the first frame's), as a texture for the thumbnails.
    const std::string& image = animation.frames.front().image;
    if (!m_timelineTexture || m_timelineTexture->GetFilePath() != image)
        m_timelineTexture = ::Engine::Components::Texture::Acquire(image, true);
    Engine::Graphics::IGraphicsProvider* graphics = scene ? scene->GetGraphicsProvider() : nullptr;
    if (m_timelineTexture && graphics) m_timelineTexture->Prepare(graphics);
    void* handle = m_timelineTexture && m_timelineTexture->GetGraphicsTexture()
        ? m_timelineTexture->GetGraphicsTexture()->GetUiHandle() : nullptr;
    const float imageWidth = m_timelineTexture ? static_cast<float>(std::max(1u, m_timelineTexture->GetWidth())) : 1.f;
    const float imageHeight = m_timelineTexture ? static_cast<float>(std::max(1u, m_timelineTexture->GetHeight())) : 1.f;
    const auto thumbnail = [&](const Engine::Model::SpriteSheetFrame& frame, float height)
    {
        const float aspect = frame.height > 0.f ? frame.width / frame.height : 1.f;
        ui.DrawImageRegion(handle, height * std::clamp(aspect, 0.25f, 4.f), height,
            frame.x / imageWidth, frame.y / imageHeight,
            (frame.x + frame.width) / imageWidth, (frame.y + frame.height) / imageHeight);
    };

    float total = 0.f;
    for (const auto& frame : animation.frames) total += std::max(frame.duration, 0.001f);
    if (handle)
    {
        // The animation playing, by its frames' durations.
        static const auto started = std::chrono::steady_clock::now();
        float time = std::fmod(std::chrono::duration<float>(std::chrono::steady_clock::now() - started).count(), total);
        size_t playing = 0;
        while (playing + 1 < animation.frames.size() && time >= std::max(animation.frames[playing].duration, 0.001f))
            time -= std::max(animation.frames[playing++].duration, 0.001f);
        thumbnail(animation.frames[playing], 96.f);
        // The frames in order; click one to edit it.
        for (size_t index = 0; index < animation.frames.size(); ++index)
        {
            if (index % 8) ui.SameLine();
            thumbnail(animation.frames[index], 40.f);
            if (ui.IsItemClicked()) m_timelineFrame = static_cast<int>(index);
            if (ui.IsItemHovered())
            {
                const std::string tip = "Frame " + std::to_string(index) + ", " +
                    std::to_string(static_cast<int>(animation.frames[index].duration * 1000.f + .5f)) + " ms" +
                    (animation.frames[index].event.empty() ? std::string() : ", event " + animation.frames[index].event);
                ui.Tooltip(tip.c_str());
            }
        }
    }
    const std::string summary = std::to_string(animation.frames.size()) + " frames, " +
        std::to_string(static_cast<int>(total * 1000.f + .5f)) + " ms";
    ui.ValueLabel("Length", summary.c_str());

    const auto& frame = animation.frames[size_t(m_timelineFrame)];
    const std::string where = std::to_string(m_timelineFrame) + ": " + std::to_string(int(frame.x)) + "," +
        std::to_string(int(frame.y)) + " " + std::to_string(int(frame.width)) + "x" + std::to_string(int(frame.height));
    ui.ValueLabel("Frame", where.c_str());
    std::string error;
    bool changed = false;
    float duration = frame.duration;
    if (ui.DragFloat("Frame Seconds", &duration, 0.005f, 0.001f, 10.f))
        changed = Editing::SetFrameDuration(m_selectedPath, animation.name, m_timelineFrame, duration, error);
    // The name sent to the object's scripts (OnSpriteEvent) when playback reaches this frame.
    char event[128]{};
    strncpy_s(event, sizeof(event), frame.event.c_str(), _TRUNCATE);
    if (ui.InputTextSubmit("Frame Event", event, sizeof(event)) && frame.event != event)
        changed = Editing::SetFrameEvent(m_selectedPath, animation.name, m_timelineFrame, event, error);
    if (ui.Button("Earlier") && m_timelineFrame > 0)
        if ((changed = Editing::MoveFrame(m_selectedPath, animation.name, m_timelineFrame, m_timelineFrame - 1, error)))
            --m_timelineFrame;
    ui.SameLine();
    if (ui.Button("Later") && m_timelineFrame + 1 < static_cast<int>(animation.frames.size()))
        if ((changed = Editing::MoveFrame(m_selectedPath, animation.name, m_timelineFrame, m_timelineFrame + 1, error)))
            ++m_timelineFrame;
    ui.SameLine();
    if (ui.Button("Duplicate"))
        changed = Editing::DuplicateFrame(m_selectedPath, animation.name, m_timelineFrame, error);
    ui.SameLine();
    if (ui.Button("Delete"))
        changed = Editing::DeleteFrame(m_selectedPath, animation.name, m_timelineFrame, error);
    bool loop = animation.loop;
    if (ui.Checkbox("Loop", &loop))
        changed = Editing::SetLoop(m_selectedPath, animation.name, loop, error);
    ui.DragFloat("All Frames Seconds", &m_timelineAllDuration, 0.005f, 0.001f, 10.f);
    ui.SameLine();
    if (ui.Button("Set All"))
        changed = Editing::SetFrameDuration(m_selectedPath, animation.name, -1, m_timelineAllDuration, error);
    if (!error.empty()) m_timelineMessage = error;
    if (changed)
    {
        m_timelineMessage.clear();
        if (OnContentsChanged) OnContentsChanged(m_selectedPath);
    }
    if (!m_timelineMessage.empty()) ui.DisabledLabel(m_timelineMessage.c_str());
}

void AssetInspectorTemplate::Select(const std::string& path)
{
    m_selectedPath = path;
    m_renameError.clear();
    m_sliceMessage.clear();
    m_texturePreview.reset();
    const std::string extension = LowerAssetExtension(path);
    m_animationPreview = extension == ".anim" || extension == ".animation"
        ? Engine::Model::AnimationClipAsset::Load(path) : std::nullopt;
    const std::string name = std::filesystem::path(path).filename().string();
    strncpy_s(m_nameEdit, sizeof(m_nameEdit), name.c_str(), _TRUNCATE);
}

void AssetInspectorTemplate::Clear()
{
    m_selectedPath.clear();
    m_renameError.clear();
    m_texturePreview.reset();
    m_animationPreview.reset();
}

bool AssetInspectorTemplate::HasPendingRename() const
{
    return !m_selectedPath.empty() &&
        std::string(m_nameEdit) !=
            std::filesystem::path(m_selectedPath).filename().string();
}

bool AssetInspectorTemplate::CommitPendingRename()
{
    namespace fs = std::filesystem;
    if (!HasPendingRename()) return true;
    const fs::path path(m_selectedPath);
    const std::string requested(m_nameEdit);

    std::error_code error;
    if (fs::is_directory(path, error)) return true;
    const bool invalid = requested.empty() || requested == "." ||
        requested == ".." ||
        requested.find_first_of("<>:\"/\\|?*") != std::string::npos;
    if (invalid)
    {
        m_renameError = "Filename is empty or contains invalid characters.";
        return false;
    }
    const fs::path destination = path.parent_path() / requested;
    if (fs::exists(destination, error))
    {
        m_renameError = "An asset with that filename already exists.";
        return false;
    }
    const std::string oldPath = m_selectedPath;
    fs::rename(path, destination, error);
    if (error)
    {
        m_renameError = "Rename failed: " + error.message();
        return false;
    }
    std::error_code recordError;
    if (!Engine::Core::AssetRecord::Move(path, destination, recordError))
    {
        std::error_code rollbackError;
        fs::rename(destination, path, rollbackError);
        m_renameError = "Asset record rename failed: " +
            recordError.message();
        return false;
    }
    m_selectedPath = destination.string();
    m_renameError.clear();
    m_texturePreview.reset();
    m_previewCache.Invalidate(oldPath);
    if (OnRenamed)
        OnRenamed(oldPath, m_selectedPath);
    return true;
}

void AssetInspectorTemplate::Draw(IEditorUi& ui, Engine::Scene::Scene* scene)
{
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path path(m_selectedPath);
    if (!fs::exists(path, error))
    {
        ui.ColoredLabel("Asset no longer exists", { 1.f, 0.3f, 0.3f, 1.f });
        ui.ValueLabel("Path", m_selectedPath.c_str());
        return;
    }

    const bool directory = fs::is_directory(path, error);
    ui.ColoredLabel(directory ? "Folder Asset" : "File Asset",
        { 0.35f, 0.7f, 1.f, 1.f });
    ui.Separator();
    ui.BeginDisabled(directory);
    if (ui.InputText("Filename", m_nameEdit, sizeof(m_nameEdit)))
        m_renameError.clear();
    if (!directory)
        ui.Tooltip("Filename changes apply when you Save or Save All.");
    ui.EndDisabled();
    if (directory)
        ui.DisabledLabel("Folder renaming is disabled here to protect asset paths.");
    if (!m_renameError.empty())
        ui.ColoredLabel(m_renameError.c_str(), { 1.f, 0.35f, 0.35f, 1.f });

    ui.ValueLabel("Path", m_selectedPath.c_str());
    const std::string extension = LowerAssetExtension(m_selectedPath);
    ui.ValueLabel("Type", directory ? "Folder" :
        (extension.empty() ? "Generic file" : extension.c_str()));
    if (const auto* format = directory ? nullptr : ImportExtensions::FindFormat(extension);
        format && !format->inspectorNote.empty())
        ui.DisabledLabel(format->inspectorNote.c_str());
    if (!directory && extension == ".skeleton")
    {
        if (const auto skeleton = Engine::Model::RigAsset::Load(m_selectedPath))
        {
            const auto bones = std::to_string(skeleton->joints.size());
            ui.ValueLabel("Bones", bones.c_str());
            ui.DisabledLabel("Drop onto an object's Properties to attach this skeleton hierarchy.");
        }
        else ui.ColoredLabel("Invalid skeleton asset", {1.f, .35f, .35f, 1.f});
    }
    if (!directory && extension == ".pose")
    {
        if (const auto pose = Engine::Model::PoseAsset::Load(m_selectedPath))
        {
            ui.ValueLabel("Pose", pose->name.c_str());
            const std::string count = std::to_string(pose->joints.size());
            ui.ValueLabel("Bones", count.c_str());
        }
        else ui.ColoredLabel("Invalid pose asset", {1.f, .35f, .35f, 1.f});
    }
    if (!directory && (extension == ".anim" || extension == ".animation" || extension == ".animpack") &&
        ui.Button("Open Animation Editor") && OnOpenAnimation)
        OnOpenAnimation(m_selectedPath);
    if (!directory && (extension == ".anim" || extension == ".animation"))
    {
        if (m_animationPreview)
        {
            ui.ValueLabel("Clip", m_animationPreview->clip.clipName.c_str());
            const std::string duration = std::to_string(
                m_animationPreview->clip.duration) + " s";
            ui.ValueLabel("Duration", duration.c_str());
            const std::string bones = std::to_string(
                m_animationPreview->baseSkeleton.size());
            ui.ValueLabel("Base skeleton nodes", bones.c_str());
        }
        else ui.ColoredLabel("Invalid animation asset",
            { 1.f, .35f, .35f, 1.f });
    }
    if (!directory && extension == ".brush")
    {
        Paint::BrushPreset preset;
        std::string presetError;
        if (!Paint::LoadBrushPreset(path, preset, presetError))
        {
            ui.ColoredLabel(presetError.c_str(), { 1.f, .35f, .35f, 1.f });
            return;
        }
        ui.Separator();
        Paint::DrawBrushPreview(preset, 112.f);
        ui.ValueLabel("Brush preview", preset.shape == 0 ?
            "Round tip" : "Square tip");
        bool changed = false;
        char name[128]{};
        std::copy_n(preset.name.data(),
            std::min(preset.name.size(), sizeof(name) - 1), name);
        if (ui.InputText("Brush name", name, sizeof(name)))
        { preset.name = name; changed = true; }
        const char* shapes[]{ "Circle", "Square" };
        const char* falloffs[]{ "Hard", "Linear", "Smooth" };
        changed = ui.Combo("Shape", &preset.shape, shapes, 2) || changed;
        changed = ui.Combo("Falloff", &preset.falloff, falloffs, 3) || changed;
        changed = ui.SliderFloat("Size", &preset.size, 2.f, 250.f) || changed;
        changed = ui.SliderFloat("Hardness", &preset.hardness, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Strength", &preset.strength, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Opacity", &preset.opacity, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Flow", &preset.flow, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Spacing", &preset.spacing, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Rotation", &preset.rotation, -180.f, 180.f) || changed;
        changed = ui.SliderFloat("Scatter", &preset.scatter, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Pressure size", &preset.pressureSize, 0.f, 1.f) || changed;
        changed = ui.SliderFloat("Pressure strength", &preset.pressureStrength, 0.f, 1.f) || changed;
        char tipPath[512]{};
        std::copy_n(preset.tipPath.data(),
            std::min(preset.tipPath.size(), sizeof(tipPath) - 1), tipPath);
        if (ui.InputText("Image tip asset path", tipPath, sizeof(tipPath)))
        { preset.tipPath = tipPath; changed = true; }
        if (!preset.tipPath.empty())
        {
            auto* graphics = scene ? scene->GetGraphicsProvider() : nullptr;
            if (void* handle = m_previewCache.Get(preset.tipPath, graphics))
                ui.DrawImage(handle, Gui::Px(112.f), Gui::Px(112.f));
            else ui.DisabledLabel("Image tip preview unavailable.");
        }
        // Terrain: what the terrain tools take from this brush.
        if (ui.CollapsingHeader("Terrain", preset.relief.Present() || preset.terrain.Any()))
        {
            auto& terrain = preset.terrain;
            const char* tools[]{ "Any tool", "Sculpt", "Paint", "Place", "Foliage" };
            int tool = int(terrain.tool);
            if (ui.Combo("Tool", &tool, tools, 5))
            { terrain.tool = Engine::Brushes::BrushTool(tool); changed = true; }
            if (ui.IsItemHovered())
                ui.Tooltip("Choosing the brush in the terrain toolbar switches to this tool:\n"
                    "Paint, Place (the Objects tool), Foliage (the Paint tool painting foliage),\n"
                    "or Sculpt (Stamp when it has a relief).\n"
                    "The layer it paints or places into is chosen in the toolbar.");
            if (terrain.tool == Engine::Brushes::BrushTool::Paint)
            {
                const char* targets[]{ "Toolbar layer", "Lushness" };
                int target = int(terrain.target);
                if (ui.Combo("Paints", &target, targets, 2))
                { terrain.target = Engine::Brushes::BrushPaintTarget(target); changed = true; }
                if (ui.IsItemHovered())
                    ui.Tooltip("Toolbar layer: the layer chosen in the Paint tool's layer list.\n"
                        "Lushness: how lush the ground grows (darker, greener by each layer's lush\n"
                        "tint) whatever its layers; Shift lowers it. The brush's rules still apply.");
            }
            // Relief: the heights Raise, Lower and Stamp build up.
            char relief[512]{};
            std::copy_n(preset.relief.mapPath.data(),
                std::min(preset.relief.mapPath.size(), sizeof(relief) - 1), relief);
            if (ui.InputText("Relief height map", relief, sizeof(relief)))
            { preset.relief.mapPath = relief; changed = true; }
            if (ui.IsItemHovered())
                ui.Tooltip("Grayscale image (16-bit PNG best): black the base, white the top.\n"
                    "Tip-space rows run along +Z. Empty: no relief.");
            if (!preset.relief.mapPath.empty())
            {
                changed = ui.DragFloat("Height / half width", &preset.relief.heightRatio, .01f, 0.f, 100.f) || changed;
                changed = ui.Checkbox("Build against terrain", &preset.relief.backed) || changed;
                float facing[3]{ preset.relief.facingX, 0.f, preset.relief.facingY };
                if (ui.DragFloat3("Facing (x, -, z)", facing, .01f, -1.f, 1.f))
                { preset.relief.facingX = facing[0]; preset.relief.facingY = facing[2]; changed = true; }
            }
            // Rules: where the brush acts.
            if (ui.PropertyGroupHeader("Rules", terrain.rules.Any()))
            {
                auto& rules = terrain.rules;
                bool low = rules.minHeight > -1e30f, high = rules.maxHeight < 1e30f;
                if (ui.Checkbox("Min height", &low))
                { rules.minHeight = low ? 0.f : -std::numeric_limits<float>::infinity(); changed = true; }
                if (low) { ui.SameLine(); changed = ui.DragFloat("##MinHeight", &rules.minHeight, .5f, -10000.f, rules.maxHeight) || changed; }
                if (ui.Checkbox("Max height", &high))
                { rules.maxHeight = high ? std::max(100.f, low ? rules.minHeight : 100.f) : std::numeric_limits<float>::infinity(); changed = true; }
                if (high) { ui.SameLine(); changed = ui.DragFloat("##MaxHeight", &rules.maxHeight, .5f, low ? rules.minHeight : -10000.f, 10000.f) || changed; }
                if (low || high)
                    changed = ui.DragFloat("Height fade (m)", &rules.heightFade, .1f, 0.f, 500.f) || changed;
                changed = ui.SliderFloat("Min slope", &rules.minSlope, 0.f, rules.maxSlope) || changed;
                changed = ui.SliderFloat("Max slope", &rules.maxSlope, rules.minSlope, 90.f) || changed;
                changed = ui.DragFloat("Slope fade (deg)", &rules.slopeFade, .1f, 0.f, 45.f) || changed;
                const auto layerList = [&](const char* label, std::vector<std::string>& layers, const char* tip) {
                    std::string text;
                    for (const auto& layer : layers) text += (text.empty() ? "" : ";") + layer;
                    char buffer[1024]{};
                    std::copy_n(text.data(), std::min(text.size(), sizeof(buffer) - 1), buffer);
                    if (ui.InputText(label, buffer, sizeof(buffer)))
                    {
                        layers.clear();
                        std::istringstream stream(buffer);
                        for (std::string item; std::getline(stream, item, ';');)
                        {
                            const auto first = item.find_first_not_of(' '), last = item.find_last_not_of(' ');
                            if (first != std::string::npos) layers.push_back(item.substr(first, last - first + 1));
                        }
                        changed = true;
                    }
                    if (ui.IsItemHovered()) ui.Tooltip(tip);
                    // Drop a terrain layer's .material on the field to add it.
                    if (ui.BeginDragDropTarget())
                    {
                        size_t size = 0;
                        if (const auto* data = static_cast<const char*>(ui.AcceptDragDropPayload("ENGINE_ASSET_PATH", &size)))
                        {
                            size_t length = 0;
                            while (length < size && data[length]) ++length;
                            layers.emplace_back(data, length);
                            changed = true;
                        }
                        ui.EndDragDropTarget();
                    }
                };
                layerList("On paint layers", rules.onLayers,
                    "Materials of the paint layers the ground must have (';' separated; asset\n"
                    "paths, or names like grass). Drop a .material here to add it. Empty: any.");
                layerList("Avoid paint layers", rules.avoidLayers,
                    "Materials of the paint layers the brush stays off (';' separated).\n"
                    "Drop a .material here to add it.");
                if (!rules.onLayers.empty())
                {
                    changed = ui.SliderFloat("Layer threshold", &rules.layerThreshold, .01f, 1.f) || changed;
                    changed = ui.SliderFloat("Max layer share", &rules.maxLayerShare, 0.f, 1.f) || changed;
                    if (ui.IsItemHovered())
                        ui.Tooltip("Past this share of the \"on\" layers the brush fades out: with a low\n"
                            "threshold it acts only along their edge (a shrub belt where forest soil\n"
                            "meets meadow). 1: no limit.");
                }
                changed = ui.DragFloat("Trail clearance (m)", &rules.trailClearance, .1f, 0.f, 100.f) || changed;
                if (ui.IsItemHovered())
                    ui.Tooltip("Metres to keep from a trail's centre line (the terrain's paths). 0: ignore trails.");
                if (rules.trailClearance > 0.f)
                    changed = ui.DragFloat("Trail fade (m)", &rules.trailFade, .1f, 0.f, 100.f) || changed;
            }
            // Placement: what a Place brush puts down.
            if (ui.PropertyGroupHeader("Placement", terrain.placement.Any()))
            {
                auto& place = terrain.placement;
                changed = ui.DragFloat("Density (per m2)", &place.density, .005f, 0.f, 100.f) || changed;
                changed = ui.DragFloat("Min spacing (m)", &place.minSpacing, .05f, 0.f, 1000.f) || changed;
                changed = ui.Checkbox("Align to surface", &place.alignToSurface) || changed;
                changed = ui.Checkbox("Random yaw", &place.randomYaw) || changed;
                changed = ui.DragFloat("Sink (m)", &place.sink, .01f, -100.f, 100.f) || changed;
                changed = ui.Checkbox("Place on stamps", &place.onStamps) || changed;
                if (ui.IsItemHovered())
                    ui.Tooltip("Also place on the ground under merged mesh stamps (roads, slabs):\n"
                        "overgrowth on purpose. Off: placements keep off them.");
                changed = ui.DragFloat("Cluster size (m)", &place.clusterSize, .25f, 0.f, 10000.f) || changed;
                if (ui.IsItemHovered())
                    ui.Tooltip("Placements gather in patches about this wide (the same patches for every\n"
                        "stroke with this seed). 0: no clusters, placed evenly.");
                if (place.clusterSize > 0.f)
                {
                    changed = ui.SliderFloat("Cluster coverage", &place.clusterCoverage, 0.f, 1.f) || changed;
                    if (ui.IsItemHovered())
                        ui.Tooltip("Share of the ground inside clusters. 1: everywhere (no clusters).");
                    changed = ui.SliderFloat("Between clusters", &place.clusterScatter, 0.f, 1.f) || changed;
                    if (ui.IsItemHovered())
                        ui.Tooltip("Share of the density still placed between clusters (stragglers).");
                    changed = ui.InputUInt("Cluster seed", &place.clusterSeed) || changed;
                }
                for (size_t i = 0; i < place.assets.size(); ++i)
                {
                    auto& asset = place.assets[i];
                    ui.PushId(&asset);
                    ui.Separator();
                    char assetPath[512]{};
                    std::copy_n(asset.asset.data(), std::min(asset.asset.size(), sizeof(assetPath) - 1), assetPath);
                    if (ui.InputText("Asset", assetPath, sizeof(assetPath)) && assetPath[0])
                    { asset.asset = assetPath; changed = true; }
                    changed = ui.DragFloat("Weight", &asset.weight, .05f, 0.f, 1000.f) || changed;
                    changed = ui.DragFloat("Min scale", &asset.minScale, .01f, .01f, asset.maxScale) || changed;
                    changed = ui.DragFloat("Max scale", &asset.maxScale, .01f, asset.minScale, 100.f) || changed;
                    bool low = asset.minHeight > -1e30f, high = asset.maxHeight < 1e30f;
                    if (ui.Checkbox("From height", &low))
                    { asset.minHeight = low ? 0.f : -std::numeric_limits<float>::infinity(); changed = true; }
                    if (low) { ui.SameLine(); changed = ui.DragFloat("##AssetMinHeight", &asset.minHeight, 1.f, -10000.f, asset.maxHeight) || changed; }
                    if (ui.Checkbox("Up to height", &high))
                    { asset.maxHeight = high ? std::max(500.f, low ? asset.minHeight : 500.f) : std::numeric_limits<float>::infinity(); changed = true; }
                    if (high) { ui.SameLine(); changed = ui.DragFloat("##AssetMaxHeight", &asset.maxHeight, 1.f, low ? asset.minHeight : -10000.f, 10000.f) || changed; }
                    if (low || high)
                        changed = ui.DragFloat("Height fade (m)##Asset", &asset.heightFade, .5f, 0.f, 1000.f) || changed;
                    const bool remove = ui.Button("Remove asset");
                    ui.PopId();
                    if (remove) { place.assets.erase(place.assets.begin() + std::ptrdiff_t(i)); changed = true; break; }
                }
                ui.Button("Drop a prefab here to add it");
                if (ui.BeginDragDropTarget())
                {
                    size_t size = 0;
                    if (const auto* data = static_cast<const char*>(ui.AcceptDragDropPayload("ENGINE_ASSET_PATH", &size)))
                    {
                        size_t length = 0;
                        while (length < size && data[length]) ++length;
                        place.assets.push_back({ std::string(data, length), 1.f, 1.f, 1.f });
                        changed = true;
                    }
                    ui.EndDragDropTarget();
                }
            }
            // Foliage: where dense ground cover grows (TerrainFoliage.h).
            if (ui.PropertyGroupHeader("Foliage", terrain.foliage.Any()))
            {
                auto& foliage = terrain.foliage;
                const char* modes[]{ "Add", "Erase", "Set" };
                int mode = int(foliage.mode);
                if (ui.Combo("Mode", &mode, modes, 3))
                { foliage.mode = Engine::Brushes::BrushFoliage::Mode(mode); changed = true; }
                if (ui.IsItemHovered())
                    ui.Tooltip("Add grows each layer by its amount's share of the stroke, Erase thins it,\n"
                        "Set paints toward the amount. Shift always erases.");
                changed = ui.DragFloat("Surface shell (m)", &foliage.shell, .05f, .1f, 50.f) || changed;
                if (ui.IsItemHovered())
                    ui.Tooltip("How far from the surface a dab reaches (ground, cliff faces, ceilings alike).");
                for (size_t i = 0; i < foliage.layers.size(); ++i)
                {
                    auto& layer = foliage.layers[i];
                    ui.PushId(&layer);
                    ui.Separator();
                    char name[256]{};
                    std::copy_n(layer.layer.data(), std::min(layer.layer.size(), sizeof(name) - 1), name);
                    if (ui.InputText("Foliage layer", name, sizeof(name)) && name[0])
                    { layer.layer = name; changed = true; }
                    if (ui.IsItemHovered())
                        ui.Tooltip("The ground-cover object layer it grows, e.g. \"Procedural meadow grass\".");
                    changed = ui.SliderFloat("Amount", &layer.amount, 0.f, 1.f) || changed;
                    const bool remove = ui.Button("Remove layer");
                    ui.PopId();
                    if (remove) { foliage.layers.erase(foliage.layers.begin() + std::ptrdiff_t(i)); changed = true; break; }
                }
                if (ui.Button("Add foliage layer"))
                {
                    foliage.layers.push_back({ "Procedural meadow grass", 1.f });
                    if (terrain.tool == Engine::Brushes::BrushTool::Any) terrain.tool = Engine::Brushes::BrushTool::Foliage;
                    changed = true;
                }
            }
            // Volume: the volume tools' detail and a mesh to stamp
            // (TerrainVolumeEdit detail, Mesh shape).
            if (ui.PropertyGroupHeader("Volume", terrain.volume.Any()))
            {
                auto& volume = terrain.volume;
                const char* details[]{ "1x", "2x", "4x" };
                int detail = volume.detail >= 4 ? 2 : volume.detail >= 2 ? 1 : 0;
                if (ui.Combo("Detail", &detail, details, 3))
                { volume.detail = 1 << detail; changed = true; }
                if (ui.IsItemHovered())
                    ui.Tooltip("Rock, Carve, Ledge, Detail and Mesh stamp strokes sample the terrain this much finer\n"
                        "near the camera (the Terrain Manager's volume detail distance), so small, sharp shapes\n"
                        "(curbs, rims, slab edges) keep their form.");
                char mesh[512]{};
                std::copy_n(volume.stampMesh.data(), std::min(volume.stampMesh.size(), sizeof(mesh) - 1), mesh);
                if (ui.InputText("Stamp mesh", mesh, sizeof(mesh)))
                { volume.stampMesh = mesh; changed = true; }
                if (ui.IsItemHovered())
                    ui.Tooltip("The mesh (Assets/...) the Mesh stamp tool places: merged into the terrain (drawn as\n"
                        "itself, the terrain cut around it), or pressed in as rock or carved (a closed mesh).");
                if (ui.BeginDragDropTarget())
                {
                    size_t size = 0;
                    if (const auto* data = static_cast<const char*>(ui.AcceptDragDropPayload("ENGINE_ASSET_PATH", &size)))
                    {
                        size_t length = 0;
                        while (length < size && data[length]) ++length;
                        volume.stampMesh.assign(data, length);
                        changed = true;
                    }
                    ui.EndDragDropTarget();
                }
                if (!volume.stampMesh.empty())
                {
                    changed = ui.DragFloat("Stamp scale", &volume.stampScale, .01f, .01f, 1000.f) || changed;
                    changed = ui.DragFloat("Stamp sink (m)", &volume.stampSink, .01f, -100.f, 100.f) || changed;
                    if (ui.IsItemHovered())
                        ui.Tooltip("How far the mesh's origin sits below the clicked ground.");
                    changed = ui.Checkbox("Carve the shape", &volume.stampCarve) || changed;
                    changed = ui.Checkbox("Merge into terrain", &volume.stampMerge) || changed;
                    if (ui.IsItemHovered())
                        ui.Tooltip("Draw the mesh itself (its material, UVs and exact edges) and cut the terrain\n"
                            "along its footprint, joined to its border by a strip. An open mesh (a road piece)\n"
                            "joins along its open edges; a closed one along its outline seen from above.");
                    if (volume.stampMerge)
                    {
                        changed = ui.DragFloat("Join band (m)", &volume.stampBand, .01f, 0.f, 50.f) || changed;
                        if (ui.IsItemHovered())
                            ui.Tooltip("Width of the strip that ramps from the terrain to the mesh's edge.");
                        char material[512]{};
                        std::copy_n(volume.stampMaterial.data(),
                            std::min(volume.stampMaterial.size(), sizeof(material) - 1), material);
                        if (ui.InputText("Stamp material", material, sizeof(material)))
                        { volume.stampMaterial = material; changed = true; }
                        if (ui.IsItemHovered())
                            ui.Tooltip("The merged mesh's material (Assets/...); empty: the .material beside the mesh.");
                        if (ui.BeginDragDropTarget())
                        {
                            size_t size = 0;
                            if (const auto* data = static_cast<const char*>(ui.AcceptDragDropPayload("ENGINE_ASSET_PATH", &size)))
                            {
                                size_t length = 0;
                                while (length < size && data[length]) ++length;
                                volume.stampMaterial.assign(data, length);
                                changed = true;
                            }
                            ui.EndDragDropTarget();
                        }
                    }
                }
            }
        }
        if (changed)
        {
            if (Paint::SaveBrushPreset(path, preset, presetError))
            {
                if (OnContentsChanged) OnContentsChanged(m_selectedPath);
            }
            else ui.ColoredLabel(presetError.c_str(), { 1.f, .35f, .35f, 1.f });
        }
        return;
    }
    if (directory)
    {
        std::size_t entries = 0;
        for (fs::directory_iterator iterator(m_selectedPath, error), end;
            !error && iterator != end; iterator.increment(error))
            if (iterator->path().extension() != ".meta")
                ++entries;
        const std::string value = std::to_string(entries);
        ui.ValueLabel("Entries", value.c_str());
        return;
    }

    const auto bytes = fs::file_size(m_selectedPath, error);
    if (!error)
    {
        const std::string size = std::to_string(bytes) + " bytes";
        ui.ValueLabel("Size", size.c_str());
    }

    try
    {
        if (const auto record = Engine::Core::AssetRecord::Load(m_selectedPath))
        {
            ui.Separator();
            const auto* format = ImportExtensions::FindFormat(fs::path(record->sourcePath).extension().string());
            if (format && format->update && extension == ".prefab" && OnImportAgain)
            {
                if (ui.Button("Import Again")) OnImportAgain(m_selectedPath);
                ui.Tooltip("Takes over what has changed in the source file since. What was done to this prefab stays: rig, clips, own settings.\n"
                    "'engine import again' does the same, also from another file.");
            }
            if (ui.PropertyGroupHeader("Asset Record", false))
            {
                ui.Indent(12.f);
                ui.ValueLabel("Stable ID", record->id.c_str());
                ui.ValueLabel("Source", record->sourcePath.c_str());
                for (const auto& [name, setting] : record->importSettings)
                {
                    if (name == "psdLayers" || name == "pmxWarnings" || name == "pmxImportedGroups" ||
                        name == "pmxKinematicRigidBodies" || name == "pmxAppendRules" ||
                        name == "pmxIkChains" || name == "pmxBoneMorphs" ||
                        name == "pmxMaterialMorphs" || name == "pmxUnitScaleToMeters" ||
                        name == "pmxImportMorphs" ||
                        name == "pmxImportRigConstraints" ||
                        name == "pmxImportFollowBoneColliders")
                        continue;
                    const std::string value = ImportSettingText(setting);
                    ui.ValueLabel(name.c_str(), value.c_str());
                }
                ui.Unindent(12.f);
            }
            if (const auto format = record->importSettings.find("sourceFormat");
                format != record->importSettings.end() &&
                std::get_if<std::string>(&format->second) &&
                std::get<std::string>(format->second) == "pmx" &&
                ui.PropertyGroupHeader("PMX Import", false))
            {
                ui.Indent(12.f);
                if (const auto scale = record->importSettings.find("pmxUnitScaleToMeters");
                    scale != record->importSettings.end())
                {
                    const std::string value = ImportSettingText(scale->second);
                    ui.ValueLabel("Meters per PMX unit", value.c_str());
                }
                for (const auto& [key, label] : {
                    std::pair{ "pmxImportMorphs", "Morphs" },
                    std::pair{ "pmxImportRigConstraints", "Append and IK" },
                    std::pair{ "pmxImportFollowBoneColliders", "Follow-bone colliders" },
                    std::pair{ "pmxImportDynamicPhysics", "Dynamic rigid bodies" },
                    std::pair{ "pmxWeightFittedColliders", "Weight-fitted colliders" } })
                    if (const auto setting = record->importSettings.find(key);
                        setting != record->importSettings.end())
                    {
                        const bool* enabled = std::get_if<bool>(&setting->second);
                        ui.ValueLabel(label, enabled && *enabled ? "Enabled" : "Disabled");
                    }
                if (const auto groups = record->importSettings.find("pmxImportedGroups");
                    groups != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(groups->second);
                    ui.ValueLabel("Imported group morphs", count.c_str());
                }
                if (const auto bodies = record->importSettings.find("pmxKinematicRigidBodies");
                    bodies != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(bodies->second);
                    ui.ValueLabel("Follow-bone rigid bodies", count.c_str());
                }
                if (const auto bodies = record->importSettings.find("pmxDynamicRigidBodies");
                    bodies != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(bodies->second);
                    ui.ValueLabel("Dynamic rigid bodies", count.c_str());
                }
                if (const auto joints = record->importSettings.find("pmxPhysicsJoints");
                    joints != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(joints->second);
                    ui.ValueLabel("PMX physics joints", count.c_str());
                }
                if (const auto appends = record->importSettings.find("pmxAppendRules");
                    appends != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(appends->second);
                    ui.ValueLabel("Append rules", count.c_str());
                }
                if (const auto ik = record->importSettings.find("pmxIkChains");
                    ik != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(ik->second);
                    ui.ValueLabel("IK chains", count.c_str());
                }
                if (const auto morphs = record->importSettings.find("pmxBoneMorphs");
                    morphs != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(morphs->second);
                    ui.ValueLabel("Bone morphs", count.c_str());
                }
                if (const auto morphs = record->importSettings.find("pmxMaterialMorphs");
                    morphs != record->importSettings.end())
                {
                    const std::string count = ImportSettingText(morphs->second);
                    ui.ValueLabel("Material morphs", count.c_str());
                }
                if (const auto warnings = record->importSettings.find("pmxWarnings");
                    warnings != record->importSettings.end())
                {
                    const std::string value = ImportSettingText(warnings->second);
                    if (value.empty()) ui.ValueLabel("Compatibility", "All detected features imported");
                    else
                    {
                        ui.ValueLabel("Compatibility", "Some PMX features need engine support:");
                        size_t begin = 0;
                        while (begin < value.size())
                        {
                            const size_t end = value.find("; ", begin);
                            const std::string warning = value.substr(begin,
                                end == std::string::npos ? end : end - begin);
                            ui.ColoredLabel(warning.c_str(), { 1.f, .7f, .3f, 1.f });
                            if (end == std::string::npos) break;
                            begin = end + 2;
                        }
                    }
                }
                ui.Unindent(12.f);
            }
        }
    }
    catch (const std::exception& exception)
    {
        const std::string message = "Invalid asset record: " +
            std::string(exception.what());
        ui.ColoredLabel(message.c_str(), { 1.f, 0.35f, 0.35f, 1.f });
    }

    if (extension == ".material" || extension == ".mat")
    {
        ui.Separator();
        Engine::Graphics::IGraphicsProvider* graphics =
            scene ? scene->GetGraphicsProvider() : nullptr;
        if (ui.PropertyGroupHeader("Material Preview"))
        {
            ui.Indent(12.f);
            if (void* handle = m_previewCache.Get(m_selectedPath, graphics))
                ui.DrawCircularImage(handle, Gui::Px(192.f),
                    { 0.45f, 0.5f, 0.58f, 1.f });
            else
                ui.DisabledLabel("[Material preview unavailable]");
            ui.Unindent(12.f);
        }

        Engine::Components::Material material;
        if (material.LoadFromFile(m_selectedPath))
        {
            bool changed = false;
            if (ui.PropertyGroupHeader("Shaders"))
            {
                ui.Indent(12.f);
                changed |= material.DrawShaderProperties(ui, this);
                ui.Unindent(12.f);
            }
            const auto editTexture = [&](const char* label,
                const std::shared_ptr<Engine::Components::Texture>& texture,
                const auto& setter)
            {
                char value[512]{};
                const std::string current = texture
                    ? texture->GetFilePath() : std::string{};
                strncpy_s(value, sizeof(value), current.c_str(), _TRUNCATE);
                bool textureChanged = false;
                if (ui.InputText(label, value, sizeof(value)))
                {
                    setter(std::string(value));
                    textureChanged = true;
                }
                if (ui.BeginDragDropTarget())
                {
                    size_t payloadSize = 0;
                    const void* payload = ui.AcceptDragDropPayload(
                        "ENGINE_ASSET_PATH", &payloadSize);
                    if (payload && payloadSize > 0)
                    {
                        const char* bytes = static_cast<const char*>(payload);
                        size_t length = 0;
                        while (length < payloadSize && bytes[length] != '\0')
                            ++length;
                        const std::string droppedPath(bytes, length);
                        if (IsTextureAssetExtension(
                            LowerAssetExtension(droppedPath)))
                        {
                            setter(droppedPath);
                            textureChanged = true;
                        }
                    }
                    ui.EndDragDropTarget();
                }
                return textureChanged;
            };

            if (ui.PropertyGroupHeader("Colors"))
            {
                ui.Indent(12.f);
                changed |= ui.ColorEdit3("Base Color", &material.diffuseColor.x);
                changed |= ui.ColorEdit3("Emissive", &material.emissiveColor.x);
                changed |= ui.ColorEdit3("Ambient", &material.ambientColor.x);
                changed |= ui.ColorEdit3("Specular", &material.specularColor.x);
                ui.Unindent(12.f);
            }
            if (ui.PropertyGroupHeader("Surface"))
            {
                ui.Indent(12.f);
                changed |= ui.DragFloat("Metallic", &material.metallicFactor,
                    0.01f, 0.f, 1.f);
                changed |= ui.DragFloat("Roughness", &material.roughnessFactor,
                    0.01f, 0.045f, 1.f);
                changed |= ui.DragFloat("Shininess", &material.shininess,
                    0.5f, 1.f, 256.f);
                changed |= ui.DragFloat("Environment Diffuse",
                    &material.environmentDiffuseStrength, 0.02f, 0.f, 4.f);
                changed |= ui.DragFloat("Occlusion Strength",
                    &material.occlusionStrength, 0.01f, 0.f, 1.f);
                changed |= ui.Checkbox("Unlit", &material.unlit);
                changed |= ui.Checkbox("Double Sided", &material.doubleSided);
                changed |= ui.Checkbox("Cast Shadows", &material.castsShadows);
                changed |= ui.Checkbox("Shadow Caster Only", &material.shadowCasterOnly);
                static const char* alphaModes[] = { "Opaque", "Mask", "Blend" };
                int alphaMode = material.GetAlphaMode() ==
                    Engine::Components::MaterialAlphaMode::Mask ? 1 :
                    material.GetAlphaMode() ==
                    Engine::Components::MaterialAlphaMode::Blend ? 2 : 0;
                if (ui.Combo("Alpha Mode", &alphaMode, alphaModes, 3))
                {
                    material.alphaMode = alphaModes[alphaMode];
                    changed = true;
                }
                changed |= ui.DragFloat("Base Color Alpha",
                    &material.baseColorAlpha, 0.01f, 0.f, 1.f);
                if (alphaMode == 1)
                    changed |= ui.DragFloat("Alpha Cutoff",
                        &material.alphaCutoff, 0.01f, 0.f, 1.f);
                ui.Unindent(12.f);
            }
            if (ui.PropertyGroupHeader("Textures"))
            {
                ui.Indent(12.f);
                changed |= editTexture("Base Color Texture", material.baseColorTexture,
                    [&](const std::string& value) { material.SetBaseColorTexture(value); });
                changed |= editTexture("Metallic / Roughness Texture",
                    material.metallicRoughnessTexture,
                    [&](const std::string& value) { material.SetMetallicRoughnessTexture(value); });
                changed |= editTexture("Normal Texture", material.normalTexture,
                    [&](const std::string& value) { material.SetNormalTexture(value); });
                changed |= editTexture("Height Texture", material.heightTexture,
                    [&](const std::string& value) { material.SetHeightTexture(value); });
                changed |= editTexture("Occlusion Texture", material.occlusionTexture,
                    [&](const std::string& value) { material.SetOcclusionTexture(value); });
                changed |= editTexture("Emissive Texture", material.emissiveTexture,
                    [&](const std::string& value) { material.SetEmissiveTexture(value); });
                {
                    static const char* filters[] = { "Smooth", "Nearest" };
                    int filter = material.textureFilter == "Nearest" ? 1 : 0;
                    if (ui.Combo("Texture Filter", &filter, filters, 2))
                    {
                        material.textureFilter = filters[filter];
                        changed = true;
                    }
                    if (ui.IsItemHovered())
                        ui.Tooltip("Smooth, or Nearest: each texel a hard square, for pixel art.");
                }
                ui.DisabledLabel("Texture assets can be dragged directly onto these fields.");
                ui.Unindent(12.f);
            }
            if (ui.PropertyGroupHeader("Subsurface"))
            {
                ui.Indent(12.f);
                changed |= ui.Checkbox("Enable", &material.subsurfaceEnabled);
                changed |= ui.DragFloat("Weight", &material.subsurfaceWeight,
                    0.01f, 0.f, 1.f);
                changed |= ui.DragFloat3("RGB Radius (scene units)",
                    &material.subsurfaceRadius.x, 0.001f, 0.f, 1.f);
                changed |= ui.ColorEdit3("Scattering Color",
                    &material.subsurfaceColor.x);
                changed |= ui.DragFloat("Thickness (scene units)",
                    &material.subsurfaceThickness, 0.001f, 0.f, 1.f);
                changed |= ui.DragFloat("Transmission",
                    &material.subsurfaceTransmission, 0.01f, 0.f, 1.f);
                changed |= editTexture("Thickness Texture",
                    material.subsurfaceThicknessTexture,
                    [&](const std::string& value)
                    { material.SetSubsurfaceThicknessTexture(value); });
                ui.Unindent(12.f);
            }
            if (ui.PropertyGroupHeader("Reflections"))
            {
                ui.Indent(12.f);
                changed |= ui.DragFloat("Reflection Strength",
                    &material.reflectionStrength, 0.02f, 0.f, 4.f);
                changed |= ui.Checkbox("Custom Reflection Environment",
                    &material.useCustomReflectionEnvironment);
                char environmentPath[512]{};
                strncpy_s(environmentPath, sizeof(environmentPath),
                    material.reflectionEnvironmentTexture.c_str(), _TRUNCATE);
                if (ui.InputText("Reflection HDRI", environmentPath,
                    sizeof(environmentPath)))
                {
                    material.SetReflectionEnvironmentTexture(environmentPath);
                    changed = true;
                }
                changed |= ui.DragFloat("Exposure (EV)",
                    &material.reflectionEnvironmentExposure, 0.05f, -16.f, 16.f);
                changed |= ui.DragFloat("Rotation",
                    &material.reflectionEnvironmentRotation, 0.5f, -360.f, 360.f);
                ui.Unindent(12.f);
            }
            if (ui.PropertyGroupHeader("Advanced", false))
            {
                ui.Indent(12.f);
                changed |= ui.DragFloat("Normal Scale", &material.normalScale,
                    0.01f, 0.f, 2.f);
                changed |= ui.DragFloat("Height Scale", &material.heightScale,
                    0.001f, 0.f, 0.2f);
                changed |= ui.Checkbox("Height Is Depth", &material.heightIsDepth);
                changed |= ui.Checkbox("Relief Self-Shadow", &material.parallaxSelfShadow);
                if (material.parallaxSelfShadow)
                    changed |= ui.DragFloat("Relief Shadow Strength",
                        &material.parallaxShadowStrength, 0.01f, 0.f, 1.f);
                changed |= ui.Checkbox("Clip Parallax To 0..1 UV", &material.parallaxClampUv);
                changed |= ui.Checkbox("Parallax Depth Offset", &material.parallaxDepthOffset);
                // Not saved: a live view of fetches per pixel for tuning steps.
                ui.Checkbox("Show Parallax Cost", &material.parallaxCostView);
                changed |= ui.DragFloat("Height Min Steps", &material.heightMinSteps,
                    1.f, 4.f, 64.f);
                changed |= ui.DragFloat("Height Max Steps", &material.heightMaxSteps,
                    1.f, 4.f, 64.f);
                float uvSets[] = {
                    static_cast<float>(material.baseColorUvSet),
                    static_cast<float>(material.metallicRoughnessUvSet),
                    static_cast<float>(material.normalUvSet),
                    static_cast<float>(material.heightUvSet),
                    static_cast<float>(material.occlusionUvSet),
                    static_cast<float>(material.emissiveUvSet)
                };
                const char* uvLabels[] = { "Base Color UV", "Metallic / Roughness UV",
                    "Normal UV", "Height UV", "Occlusion UV", "Emissive UV" };
                for (int index = 0; index < 6; ++index)
                    if (ui.DragFloat(uvLabels[index], &uvSets[index], 1.f, 0.f, 1.f))
                        changed = true;
                material.baseColorUvSet = static_cast<int>(uvSets[0]);
                material.metallicRoughnessUvSet = static_cast<int>(uvSets[1]);
                material.normalUvSet = static_cast<int>(uvSets[2]);
                material.heightUvSet = static_cast<int>(uvSets[3]);
                material.occlusionUvSet = static_cast<int>(uvSets[4]);
                material.emissiveUvSet = static_cast<int>(uvSets[5]);
                ui.Unindent(12.f);
            }
            if (changed)
            {
                material.Validate();
                if (material.SaveToFile(m_selectedPath))
                {
                    m_previewCache.Invalidate(m_selectedPath);
                    if (OnContentsChanged)
                        OnContentsChanged(m_selectedPath);
                }
            }
        }
        return;
    }

    if (IsTextureAssetExtension(extension))
    {
        const bool environment = extension == ".hdr" || extension == ".exr";
        if (!m_texturePreview)
            m_texturePreview = ::Engine::Components::Texture::Acquire(
                m_selectedPath, !environment);
        Engine::Graphics::IGraphicsProvider* graphics = scene ? scene->GetGraphicsProvider() : nullptr;
        if (m_texturePreview && graphics && !environment)
            m_texturePreview->Prepare(graphics);
        else if (m_texturePreview && environment)
            m_texturePreview->Load();
        void* handle = environment
            ? m_previewCache.Get(m_selectedPath, graphics)
            : (m_texturePreview && m_texturePreview->GetGraphicsTexture()
                ? m_texturePreview->GetGraphicsTexture()->GetUiHandle() : nullptr);
        if (handle)
        {
            if (environment)
            {
                ui.Separator();
                ui.Label("HDRI Mirror Preview");
                ui.DrawCircularImage(handle, Gui::Px(192.f),
                    { 0.45f, 0.5f, 0.58f, 1.f });
            }
            else
            {
                const float aspect = m_texturePreview->GetHeight() > 0
                    ? static_cast<float>(m_texturePreview->GetWidth()) /
                        static_cast<float>(m_texturePreview->GetHeight()) : 1.f;
                ui.DrawImage(handle, Gui::Px(192.f), Gui::Px(192.f) / std::max(aspect, 0.1f));
            }
            const std::string dimensions = std::to_string(m_texturePreview->GetWidth()) +
                " x " + std::to_string(m_texturePreview->GetHeight());
            ui.ValueLabel("Dimensions", dimensions.c_str());
        }
        if (!environment)
            DrawSliceSection(ui, m_selectedPath,
                std::filesystem::path(m_selectedPath).replace_extension(".spritesheet").generic_string());
        return;
    }

    if (IsFontAssetExtension(extension))
    {
        ui.Separator();
        ui.Label("Runtime Font");
        ui.ValueLabel("Format", extension == ".ttf"
            ? "TrueType Font" : "OpenType Font");
        ui.DisabledLabel("Drop this font onto a UI text object or its Font Path property.");
        return;
    }

    if (extension == ".spriteanim")
    {
        Engine::Rendering::SpriteAnimationAsset asset;
        if (!asset.Load(m_selectedPath))
        {
            ui.ColoredLabel("Invalid sprite animation asset", { 1.f, 0.35f, 0.35f, 1.f });
            return;
        }
        ui.Separator();
        if (!ui.PropertyGroupHeader("Sprite Animation"))
            return;
        ui.Indent(12.f);
        char sheet[512]{};
        strncpy_s(sheet, sizeof(sheet), asset.spriteSheetFile.c_str(), _TRUNCATE);
        if (ui.InputText("Sprite Sheet", sheet, sizeof(sheet)))
        {
            asset.spriteSheetFile = sheet;
            asset.Save();
            if (OnContentsChanged) OnContentsChanged(m_selectedPath);
        }
        char animation[256]{};
        strncpy_s(animation, sizeof(animation), asset.animation.c_str(), _TRUNCATE);
        if (ui.InputText("Animation", animation, sizeof(animation)))
        {
            asset.animation = animation;
            asset.Save();
            if (OnContentsChanged) OnContentsChanged(m_selectedPath);
        }
        if (ui.DragFloat("Speed", &asset.speed, 0.05f, 0.f, 20.f))
        {
            asset.Save();
            if (OnContentsChanged) OnContentsChanged(m_selectedPath);
        }
        if (ui.Checkbox("Loop", &asset.loop))
        {
            asset.Save();
            if (OnContentsChanged) OnContentsChanged(m_selectedPath);
        }
        if (ui.Checkbox("Autoplay", &asset.autoplay))
        {
            asset.Save();
            if (OnContentsChanged) OnContentsChanged(m_selectedPath);
        }
        ui.Unindent(12.f);
        return;
    }

    if (extension == ".tileset")
    {
        using Engine::Rendering::TilesetAsset;
        TilesetAsset tileset;
        if (!tileset.Load(m_selectedPath))
        {
            ui.ColoredLabel("Invalid tileset asset", { 1.f, 0.35f, 0.35f, 1.f });
            return;
        }
        bool changed = false;
        char image[512]{};
        strncpy_s(image, sizeof(image), tileset.image.c_str(), _TRUNCATE);
        if (ui.InputText("Image", image, sizeof(image)) && image[0]) { tileset.image = image; changed = true; }
        if (ui.IsItemHovered()) ui.Tooltip("The image, from the tileset's folder.");
        changed = ui.SliderInt("Tile Width", &tileset.tileWidth, 1, 512) || changed;
        changed = ui.SliderInt("Tile Height", &tileset.tileHeight, 1, 512) || changed;
        changed = ui.SliderInt("Margin", &tileset.margin, 0, 64) || changed;
        changed = ui.SliderInt("Spacing", &tileset.spacing, 0, 64) || changed;
        const auto tilesField = [&](const char* label, const int* tiles, size_t count, std::vector<int>& parsed)
        {
            char text[256]{};
            strncpy_s(text, sizeof(text), TilesetAsset::FormatTiles(tiles, count).c_str(), _TRUNCATE);
            return ui.InputText(label, text, sizeof(text)) && TilesetAsset::ParseTiles(text, parsed);
        };
        ui.Separator();
        ui.Label("Animated Tiles");
        if (ui.IsItemHovered()) ui.Tooltip("A cell with the tile shows the frames in turn, in every tilemap.");
        for (size_t index = 0; index < tileset.animations.size(); ++index)
        {
            auto& animation = tileset.animations[index];
            ui.PushId(("tileAnimation" + std::to_string(index)).c_str());
            changed = ui.SliderInt("Tile", &animation.tile, 0, 1023) || changed;
            std::vector<int> frames;
            if (tilesField("Frames", animation.frames.data(), animation.frames.size(), frames) && !frames.empty())
            { animation.frames = frames; changed = true; }
            changed = ui.DragFloat("Frames a Second", &animation.fps, 0.1f, 0.01f, 120.f) || changed;
            if (ui.Button("Remove Animation"))
            {
                tileset.animations.erase(tileset.animations.begin() + static_cast<std::ptrdiff_t>(index));
                changed = true;
                ui.PopId();
                break;
            }
            ui.PopId();
        }
        if (ui.Button("Add Animation"))
        {
            TilesetAsset::Animation animation;
            animation.frames = { 0, 1 };
            tileset.animations.push_back(animation);
            changed = true;
        }
        ui.Separator();
        ui.Label("Auto-Tile Groups");
        if (ui.IsItemHovered())
            ui.Tooltip("16 tiles, by which of the four neighbours are of the group: up 1 + right 2 + down 4 + left 8 "
                "(0 alone, 15 surrounded). With Corners, the 47-tile blob set: a corner counts when both sides beside it "
                "do (engine tileset masks lists the order). -1: another tile stands in.");
        for (size_t index = 0; index < tileset.autoTiles.size(); ++index)
        {
            auto& group = tileset.autoTiles[index];
            ui.PushId(("autoTileGroup" + std::to_string(index)).c_str());
            char name[128]{};
            strncpy_s(name, sizeof(name), group.name.c_str(), _TRUNCATE);
            if (ui.InputText("Name", name, sizeof(name)) && name[0]) { group.name = name; changed = true; }
            std::vector<int> tiles;
            bool corners = group.corners;
            if (ui.Checkbox("Corners (47 tiles)", &corners))
            {
                const std::vector<int> kept(group.tiles.begin(),
                    group.tiles.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(group.tiles.size(), corners ? 47u : 16u)));
                group.Assign(kept, corners);
                changed = true;
            }
            if (tilesField("Tiles", group.tiles.data(), group.tiles.size(), tiles) && !tiles.empty() &&
                tiles.size() <= static_cast<size_t>(TilesetAsset::BlobTileCount))
            {
                group.Assign(tiles, group.corners);
                changed = true;
            }
            if (ui.Button("Remove Group"))
            {
                tileset.autoTiles.erase(tileset.autoTiles.begin() + static_cast<std::ptrdiff_t>(index));
                changed = true;
                ui.PopId();
                break;
            }
            ui.PopId();
        }
        if (ui.Button("Add Auto-Tile Group"))
        {
            TilesetAsset::AutoTileGroup group;
            group.name = "Group " + std::to_string(tileset.autoTiles.size() + 1);
            for (int mask = 0; mask < 16; ++mask) group.tiles[static_cast<size_t>(mask)] = mask;
            tileset.autoTiles.push_back(group);
            changed = true;
        }
        if (changed && tileset.Save() && OnContentsChanged) OnContentsChanged(m_selectedPath);
        return;
    }

    if (extension == ".spritesheet")
    {
        Engine::Rendering::SpriteSheetAsset sheet;
        if (!sheet.Load(m_selectedPath))
        {
            ui.ColoredLabel("Invalid sprite sheet asset", { 1.f, 0.35f, 0.35f, 1.f });
            return;
        }
        std::size_t frames = 0;
        for (const Engine::Model::SpriteSheetAnimation& animation : sheet.GetAnimations())
            frames += animation.frames.size();
        const std::string animations = std::to_string(sheet.GetAnimations().size());
        const std::string frameCount = std::to_string(frames);
        ui.ValueLabel("Animations", animations.c_str());
        ui.ValueLabel("Frames", frameCount.c_str());
        for (const Engine::Model::SpriteSheetAnimation& animation : sheet.GetAnimations())
        {
            const std::string count = std::to_string(animation.frames.size()) + " frames" + (animation.loop ? ", loops" : "");
            ui.ValueLabel(animation.name.c_str(), count.c_str());
        }
        DrawFrameTimeline(ui, sheet, scene);
        const auto& first = sheet.GetAnimations().front().frames;
        if (!first.empty() && !first.front().image.empty())
            DrawSliceSection(ui, first.front().image, m_selectedPath);
        return;
    }

    if (extension == ".prefab")
    {
        pugi::xml_document document;
        if (!document.load_file(m_selectedPath.c_str()))
        {
            ui.ColoredLabel("Invalid prefab asset", { 1.f, 0.35f, 0.35f, 1.f });
            return;
        }
        pugi::xml_node root = document.child("Prefab").child("object");
        if (!root)
            return;
        ui.Separator();
        ui.Label("Prefab Defaults");
        const bool prefabChanged = DrawPrefabFields(ui, root, "Prefab", true);
        std::size_t components = 0;
        for (pugi::xml_node ignored : root.child("components").children())
        {
            (void)ignored;
            ++components;
        }
        const std::string componentCount = std::to_string(components);
        ui.ValueLabel("Components", componentCount.c_str());
        if (prefabChanged && document.save_file(m_selectedPath.c_str(), "  "))
            if (OnContentsChanged)
                OnContentsChanged(m_selectedPath);
    }
}
}
