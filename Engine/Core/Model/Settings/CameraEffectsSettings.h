#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace Engine::Model
{
// What a physical camera and its lens add to the image: exposure from
// aperture, shutter and ISO, depth of field, and lens imperfections
// (vignette, film grain, chromatic aberration, lens flare, lens dirt). Every scene has one
// (SceneSettings::cameraEffects), which every view uses; a Camera component
// can override it with its own (Camera::overrideSceneEffects). Lit views
// only. Project switches (PostEffectsSettings) can turn each group off.
struct CameraEffectsSettings
{
    // Physical exposure: the camera's EV100 against referenceEv100 shifts
    // the scene's output exposure (and, with auto exposure, its
    // compensation). Opening the aperture, slowing the shutter or raising
    // the ISO brightens the image by the same stops a real camera would.
    bool physicalExposure = false;
    // f-number (f/1.4 wide open .. f/22 stopped down). Also sets how shallow
    // depth of field is.
    float aperture = 8.f;
    // Exposure time as 1/value seconds: 125 is 1/125 s, 0.5 is 2 s.
    float shutterSpeed = 125.f;
    float iso = 100.f;
    // The EV100 that leaves the scene's exposure as authored. 13 is about
    // f/8 at 1/125 s and ISO 100, the defaults above (a bright overcast day).
    float referenceEv100 = 13.f;

    // Depth of field: a thin-lens circle of confusion from the view depth,
    // gathered after anti-aliasing. The focal length follows the camera's
    // field of view on a sensor of sensorHeight.
    bool depthOfField = false;
    // Focus at whatever is in the centre of the screen instead of
    // focusDistance.
    bool autoFocus = false;
    float focusDistance = 10.f; // metres
    float sensorHeight = 24.f;  // millimetres (24 = full frame)
    // Largest blur radius, as a percentage of the image height.
    float maxBlur = 4.f;
    // Auto focus eases toward the centre depth at this rate (1/s, like auto
    // exposure's speeds); 0 snaps every frame.
    float focusSpeed = 4.f;
    // Bokeh shape: the number of aperture blades (0 = a round aperture,
    // 3..16 a polygon) and their rotation in degrees.
    int apertureBlades = 0;
    float bladeRotation = 0.f;

    // Motion blur: camera motion smeared over the time the shutter is open
    // (1/shutterSpeed of a second), gathered after anti-aliasing and depth
    // of field. Strength scales that length (1 = physical).
    bool motionBlur = false;
    float motionBlurStrength = 1.f;

    // Lens imperfections, in the final compose pass.
    float vignetteIntensity = 0.f; // 0 off .. 1 black corners
    float vignetteFalloff = 2.f;   // higher keeps the darkening at the edges
    float grainIntensity = 0.f;    // 0 off .. 1 heavy film grain
    float grainSize = 1.f;         // grain cell, in output pixels
    float chromaticAberration = 0.f; // 0 off .. 1 strong colour fringes at the edges

    // Lens flare: bright areas on screen mirrored through the image centre as
    // a row of ghosts, and a ring (the halo) around it. Fades out as the light
    // leaves the screen.
    float lensFlareIntensity = 0.f; // 0 off .. 1 strong
    float lensFlareThreshold = 2.f; // exposed brightness that starts to flare (1 = white)
    int lensFlareGhosts = 5;
    // Distance between ghosts, as a share of the light's distance to the centre.
    float lensFlareGhostSpacing = 0.35f;
    float lensFlareHalo = 0.25f;       // halo strength against the ghosts
    float lensFlareHaloRadius = 0.45f; // share of the image height
    float lensFlareColorSpread = 0.5f; // 0 no colour fringes .. 1 strong

    // Lens dirt: an image of dust and smudges (bright where dirty, black where
    // clean) stretched over the screen, which the bloom and lens flare light
    // up. Shows only where there is bloom or flare.
    std::string lensDirtTexture;
    float lensDirtIntensity = 4.f;

    void Clamp()
    {
        aperture = std::clamp(aperture, 0.7f, 64.f);
        shutterSpeed = std::clamp(shutterSpeed, 1.f / 60.f, 32000.f);
        iso = std::clamp(iso, 25.f, 409600.f);
        referenceEv100 = std::clamp(referenceEv100, -10.f, 24.f);
        focusDistance = std::clamp(focusDistance, 0.05f, 100000.f);
        sensorHeight = std::clamp(sensorHeight, 1.f, 100.f);
        maxBlur = std::clamp(maxBlur, 0.f, 10.f);
        focusSpeed = std::clamp(focusSpeed, 0.f, 100.f);
        apertureBlades = apertureBlades < 3 ? 0 : std::min(apertureBlades, 16);
        bladeRotation = std::clamp(bladeRotation, -360.f, 360.f);
        motionBlurStrength = std::clamp(motionBlurStrength, 0.f, 4.f);
        vignetteIntensity = std::clamp(vignetteIntensity, 0.f, 1.f);
        vignetteFalloff = std::clamp(vignetteFalloff, 0.5f, 8.f);
        grainIntensity = std::clamp(grainIntensity, 0.f, 1.f);
        grainSize = std::clamp(grainSize, 1.f, 8.f);
        chromaticAberration = std::clamp(chromaticAberration, 0.f, 1.f);
        lensFlareIntensity = std::clamp(lensFlareIntensity, 0.f, 1.f);
        lensFlareThreshold = std::clamp(lensFlareThreshold, 0.f, 100.f);
        lensFlareGhosts = std::clamp(lensFlareGhosts, 0, 12);
        lensFlareGhostSpacing = std::clamp(lensFlareGhostSpacing, 0.05f, 1.f);
        lensFlareHalo = std::clamp(lensFlareHalo, 0.f, 1.f);
        lensFlareHaloRadius = std::clamp(lensFlareHaloRadius, 0.1f, 1.f);
        lensFlareColorSpread = std::clamp(lensFlareColorSpread, 0.f, 1.f);
        lensDirtIntensity = std::clamp(lensDirtIntensity, 0.f, 20.f);
    }

    // EV100 = log2(N^2 / t) - log2(ISO / 100), with t = 1 / shutterSpeed.
    float Ev100() const
    {
        return std::log2(aperture * aperture * shutterSpeed) - std::log2(iso / 100.f);
    }
    // Stops added to the scene's output exposure; 0 without physical exposure.
    float ExposureOffsetEv() const
    {
        return physicalExposure ? referenceEv100 - Ev100() : 0.f;
    }
};

// Screen-space ray-traced contact shadows: from each visible surface a short
// ray is marched toward the sun through the view's depth buffer; a hit
// shades it. Catches the small-scale shadows the sun's shadow map is too
// coarse for (where objects meet the ground, wall details, grass clumps,
// character feet). Computed with the ambient occlusion pass from the same
// depth copy, at half resolution, and applied to the next frame's sunlight.
struct ContactShadowSettings
{
    bool enabled = false;
    float length = 0.6f;     // metres traced toward the sun
    float thickness = 0.25f; // metres an occluder is assumed to extend behind its front face
    int steps = 12;          // samples along the ray
    float intensity = 1.f;   // 0 no effect .. 1 full shadow on a hit

    static constexpr int MaximumSteps = 48;

    void Normalize()
    {
        length = std::clamp(length, 0.02f, 10.f);
        thickness = std::clamp(thickness, 0.01f, 5.f);
        steps = std::clamp(steps, 2, MaximumSteps);
        intensity = std::clamp(intensity, 0.f, 1.f);
    }
};

// Screen-space reflections (SceneSettings::screenSpaceReflections): smooth
// surfaces trace their reflection ray through the previous frame's depth and
// take the colour where it hits, falling back to the environment reflection
// where the ray misses or leaves the screen. Objects need an environment
// reflection (a sky or reflection environment) for SSR to show.
struct ScreenSpaceReflectionSettings
{
    bool enabled = false;
    float intensity = 1.f;     // 0 environment only .. 1 full screen-space reflection on a hit
    float maxRoughness = 0.5f; // rougher surfaces keep the environment reflection
    float maxDistance = 40.f;  // metres a ray travels
    float thickness = 0.5f;    // metres a surface is assumed to extend behind its front face
    int steps = 24;            // samples along the ray, before refinement
    float edgeFade = 0.1f;     // share of the screen over which hits fade out at its edges

    static constexpr int MaximumSteps = 96;

    void Normalize()
    {
        intensity = std::clamp(intensity, 0.f, 1.f);
        maxRoughness = std::clamp(maxRoughness, 0.05f, 1.f);
        maxDistance = std::clamp(maxDistance, 1.f, 500.f);
        thickness = std::clamp(thickness, 0.02f, 10.f);
        steps = std::clamp(steps, 4, MaximumSteps);
        edgeFade = std::clamp(edgeFade, 0.01f, 0.5f);
    }
};

// Screen-space indirect light (SceneSettings::screenSpaceGI): diffuse light
// bounced from the surfaces on screen, gathered from the colour drawn with the
// ambient occlusion pass and accumulated over frames. Best with ambient
// occlusion on: that removes the sky light from the directions this fills with
// bounced light. What is off screen gives no light.
struct ScreenSpaceGISettings
{
    bool enabled = false;
    float intensity = 1.f;       // 1 as computed; above exaggerates the bounce
    float radius = 4.f;          // metres light is gathered from
    float thickness = 0.5f;      // metres a surface is assumed to extend behind its front face
    int steps = 8;               // depth samples per direction
    float temporalBlend = 0.08f; // weight of each new frame against history
    float maxBrightness = 10.f;  // brightest colour one sample gives (limits sparkle from highlights)

    static constexpr int MaximumSteps = 24;

    void Normalize()
    {
        intensity = std::clamp(intensity, 0.f, 2.f);
        radius = std::clamp(radius, 0.1f, 50.f);
        thickness = std::clamp(thickness, 0.02f, 10.f);
        steps = std::clamp(steps, 2, MaximumSteps);
        temporalBlend = std::clamp(temporalBlend, 0.02f, 1.f);
        maxBrightness = std::clamp(maxBrightness, 0.1f, 1000.f);
    }
};
}
