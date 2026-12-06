#pragma once
#include "Core/Model/Settings/TextureLodSettings.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace Engine::Model
{
// Multipliers only reduce authored distance/LOD budgets. Assets remain immutable.
struct GraphicsQualityValues
{
    float geometry = 1.f, vegetation = 1.f, viewDistance = 1.f;
    float texture = 1.f, material = 1.f, shadows = 1.f, renderScale = 1.f;
};
// Channel values the Auto preset resolves to. The runtime controller
// (Core/Rendering/Lod/AutoQuality.h) writes them; render threads read them.
struct AutoQualityChannels
{
    std::array<std::atomic<float>, 7> values;
    AutoQualityChannels() { for (auto& value : values) value.store(1.f, std::memory_order_relaxed); }
    GraphicsQualityValues Load() const
    {
        GraphicsQualityValues result;
        float* channels[] = {&result.geometry,&result.vegetation,&result.viewDistance,
            &result.texture,&result.material,&result.shadows,&result.renderScale};
        for (size_t i = 0; i < values.size(); ++i)
            *channels[i] = values[i].load(std::memory_order_relaxed);
        return result;
    }
    void Store(const GraphicsQualityValues& source)
    {
        const float channels[] = {source.geometry,source.vegetation,source.viewDistance,
            source.texture,source.material,source.shadows,source.renderScale};
        for (size_t i = 0; i < values.size(); ++i)
            values[i].store(channels[i], std::memory_order_relaxed);
    }
};
inline AutoQualityChannels& SharedAutoQualityChannels()
{
    static AutoQualityChannels channels;
    return channels;
}

// The project's graphics profile (Preferences > Rendering, GraphicsProfileSettings),
// applied process-wide by the game and the editor through ApplyGraphicsProfile.
// preset -1 leaves each scene's own preset in charge (the default).
struct ActiveGraphicsProfile
{
    std::atomic<int> preset{-1};
    AutoQualityChannels custom; // Channels of the Custom profile.
    // Texture filtering; read when a renderer creates its samplers.
    std::atomic<int> anisotropy{16};
};
inline ActiveGraphicsProfile& SharedGraphicsProfile()
{
    static ActiveGraphicsProfile profile;
    return profile;
}

struct GraphicsQualitySettings
{
    // Reference, High, Medium, Low, Auto. Reference retains all legacy
    // authored settings. Auto adjusts the channels at runtime for the best
    // quality that holds the frame-time target (Core/Rendering/Lod/AutoQuality.h);
    // overrides still cap it. Custom is a project profile only (its values
    // live in GraphicsProfileSettings); scenes choose 0-4.
    static constexpr int AutoPreset = 4;
    static constexpr int CustomPreset = 5;
    static constexpr std::array<const char*, 6> PresetNames{
        "Reference", "High", "Medium", "Low", "Auto", "Custom"};
    int preset = 0;
    // Negative values inherit renderer policy; each channel is independent.
    GraphicsQualityValues overrides{-1.f,-1.f,-1.f,-1.f,-1.f,-1.f,-1.f};
    static constexpr std::array<const char*, 7> Keys{
        "geometry", "vegetation", "viewDistance", "texture", "material", "shadows", "renderScale"};
    static std::array<float*, 7> Channels(GraphicsQualityValues& v)
    { return {&v.geometry,&v.vegetation,&v.viewDistance,&v.texture,&v.material,&v.shadows,&v.renderScale}; }
    // Lowest value of each channel (render scale stops at half resolution).
    static float ChannelMinimum(size_t channel) { return channel == 6 ? .5f : .05f; }
    // Channel values of the fixed presets Reference (0), High, Medium, Low (3).
    static GraphicsQualityValues BuiltInValues(int builtInPreset)
    {
        switch (builtInPreset) {
        case 1: return {.85f,.85f,.9f,.85f,1.f,.85f,1.f};
        case 2: return {.65f,.65f,.75f,.65f,.65f,.65f,.75f};
        case 3: return {.45f,.4f,.5f,.4f,.35f,.4f,.5f};
        default: return {};
        }
    }
    // Maximum anisotropic filtering of the fixed presets (1 is off).
    static int BuiltInAnisotropy(int builtInPreset)
    { return builtInPreset == 2 ? 8 : builtInPreset == 3 ? 4 : 16; }
    // The project profile when one is active, else this scene's preset.
    int EffectivePreset() const
    {
        const int project = SharedGraphicsProfile().preset.load(std::memory_order_relaxed);
        return project >= 0 ? project : preset;
    }
    GraphicsQualityValues Resolve() const
    {
        const int active = EffectivePreset();
        GraphicsQualityValues result =
            active == AutoPreset ? SharedAutoQualityChannels().Load() :
            active == CustomPreset ? SharedGraphicsProfile().custom.Load() :
            BuiltInValues(active);
        auto copy=overrides;
        auto input=Channels(copy), output=Channels(result);
        for (size_t i=0;i<input.size();++i)
            if (std::isfinite(*input[i]) && *input[i]>=0.f)
                *output[i]=std::clamp(*input[i], ChannelMinimum(i), 1.f);
        return result;
    }
    TextureLodSettings ResolveTexture(TextureLodSettings authored) const
    { return ResolveTexture(Resolve(), authored); }
    // The same with channel values resolved earlier (a recorded frame's).
    static TextureLodSettings ResolveTexture(const GraphicsQualityValues& effective, TextureLodSettings authored)
    {
        if (effective.texture<1.f || effective.material<1.f) {
            const bool wasEnabled = authored.enabled;
            authored.enabled=true;
            authored.mipBias=std::max(wasEnabled ? authored.mipBias : 0.f, (1.f-effective.texture)*8.f);
            // Texture and material policy must be independently selectable.
            authored.simplifyShading=(wasEnabled && authored.simplifyShading) || effective.material<1.f;
        }
        authored.Normalize();
        return authored;
    }
};

// Project graphics profile (Preferences > Rendering > Graphics Profile),
// saved in the project file. Low, Medium, High, Reference and Auto are fixed;
// Custom keeps its own values. Scene (-1) leaves each scene's preset in charge.
struct GraphicsProfileSettings
{
    static constexpr int SceneProfile = -1;
    static constexpr std::array<int, 5> AnisotropyLevels{1, 2, 4, 8, 16};
    int profile = SceneProfile;
    // The Custom profile; starts as a copy of High.
    GraphicsQualityValues custom = GraphicsQualitySettings::BuiltInValues(1);
    int customAnisotropy = 16;

    // Channel values the profile resolves to before scene overrides (Scene
    // and Auto show the Custom values: they have no fixed table).
    GraphicsQualityValues Values() const
    {
        return profile >= 0 && profile < GraphicsQualitySettings::AutoPreset
            ? GraphicsQualitySettings::BuiltInValues(profile) : custom;
    }
    int Anisotropy() const
    {
        return profile == GraphicsQualitySettings::CustomPreset ? customAnisotropy
            : GraphicsQualitySettings::BuiltInAnisotropy(profile);
    }
    void Normalize()
    {
        profile = std::clamp(profile, int(SceneProfile), GraphicsQualitySettings::CustomPreset);
        auto channels = GraphicsQualitySettings::Channels(custom);
        for (size_t i = 0; i < channels.size(); ++i)
            *channels[i] = std::isfinite(*channels[i])
                ? std::clamp(*channels[i], GraphicsQualitySettings::ChannelMinimum(i), 1.f) : 1.f;
        int level = 1;
        for (int candidate : AnisotropyLevels)
            if (candidate <= customAnisotropy) level = candidate;
        customAnisotropy = level;
    }
};

// Makes `settings` the process-wide active profile. Quality channels apply
// from the next frame; anisotropy when a renderer next creates its samplers
// (at startup).
inline void ApplyGraphicsProfile(GraphicsProfileSettings settings)
{
    settings.Normalize();
    auto& shared = SharedGraphicsProfile();
    shared.custom.Store(settings.custom);
    shared.anisotropy.store(settings.Anisotropy(), std::memory_order_relaxed);
    shared.preset.store(settings.profile, std::memory_order_relaxed);
}
}
