#pragma once

#include <algorithm>

namespace Engine::Model
{
// Project-wide image quality and look controls (Preferences > Rendering
// Effects, saved in the .proj file). Scenes author their own look (bloom,
// grading, exposure, ambient occlusion); these switches and scales apply on
// top of every scene, so a project can trade looks for speed in one place.

// Anti-aliasing. FXAA runs inside the final compose pass on every backend;
// the grass minimum width keeps distant blades from thinning below a pixel,
// which is what makes them sparkle and break up into dots.
struct AntiAliasingSettings
{
    bool fxaa = true;
    // How much FXAA also softens detail smaller than a pixel (0 keeps it
    // sharp, 1 smooths it fully). Above ~0.5 the image turns visibly soft.
    float fxaaSubpixel = 0.5f;
    // Minimum local contrast treated as an edge, as a share of the brightest
    // neighbour. Lower catches fainter edges at some cost in sharpness.
    float fxaaEdgeThreshold = 0.125f;
    // Hardware multisampling of the 3D scene: 1 (off), 2, 4 or 8 samples.
    // Smooths geometric edges (grass blades, foliage, silhouettes) at the
    // source; costs memory bandwidth, so it is off by default. Renderers
    // that do not support a count fall back to the nearest one they do.
    unsigned msaaSamples = 1;
    // Temporal anti-aliasing: the camera jitters by a sub-pixel offset every
    // frame and each pixel blends with its reprojected history, which also
    // removes the shimmer of thin moving detail (grass). Needs single-sample
    // depth, so it is not combined with MSAA (MSAA wins when both are set).
    // On by default: instanced LOD cross-fades and cell handovers
    // dither per pixel and rely on the history to blend (Object.hlsl
    // ScreenDitherThreshold); without it they show a fixed dot pattern.
    // (The laggy turning of 2026-11-26 was mouse input, not TAA.)
    bool taa = true;
    // Share of the history kept each frame (0.75 responsive .. 0.97 smooth).
    float taaFeedback = 0.9f;
    // Share of the history kept where the image moves fast (a quick turn:
    // 32+ pixels a frame, ramping in from 4): less history, clipped tighter,
    // so edges do not smear or trail and the strip a turn reveals matches
    // the rest of the frame. 0.5 .. taaFeedback; at taaFeedback no cap.
    float taaMotionFeedback = 0.6f;
    // Restores detail TAA softens (most visible while moving): a light
    // unsharp mask in the final compose. 0 is off.
    float taaSharpen = 0.25f;
    // Pixels new to the history (just turned into view, or after a cut)
    // average their first frames evenly instead of at taaFeedback, and the
    // very first one is softened with its neighbours, so a strip at the
    // leading edge of a turn does not show the raw jittered, dithered frame
    // for the ~10 frames the plain blend takes to settle.
    bool taaFastSettle = true;
    // How wide the history clamp is for pixels that do not move (camera and surface still), in
    // the neighbourhood's colour spreads (moving pixels keep 1.25, fast ones 0.8). Detail thinner
    // than a pixel (window frames, sills, leaves, grass) is in some jitter positions and not in
    // others: a tight clamp threw the history away each time, so it blinked even on a frozen
    // scene. Wider keeps it steady; too wide lets animated surfaces seen from a still camera
    // trail a little. 1.25 is the moving width (no change when still).
    float taaStillClip = 1.25f;
    // Share of the history a still pixel keeps (taaFeedback for slow motion,
    // taaMotionFeedback for fast): each frame's jittered sample moves the
    // result by 1 - this, so a thin line in some jitter positions ripples by
    // that much; 0.95 halves the ripple of 0.9. Eased to taaFeedback by a
    // pixel of motion a frame, as the still clamp. Never below taaFeedback,
    // so 0.75 keeps the same weight still and moving.
    float taaStillFeedback = 0.75f;
    // Smallest history clamp box of a still pixel, as a share of its
    // brightness: against a flat background (a tower's fin on the sky) the
    // neighbourhood's spread is near zero in the jitter positions that miss
    // the detail, so no width of taaStillClip kept its history. Changes
    // bigger than this (something moving past) are still clamped; 0 is off.
    float taaStillFloor = 0.f;
    bool grassMinimumWidth = true;
    // Grass blades never draw narrower than this many pixels.
    float grassMinimumPixels = 1.f;

    void Clamp()
    {
        fxaaSubpixel = std::clamp(fxaaSubpixel, 0.f, 1.f);
        fxaaEdgeThreshold = std::clamp(fxaaEdgeThreshold, 0.03f, 0.35f);
        grassMinimumPixels = std::clamp(grassMinimumPixels, 0.25f, 4.f);
        msaaSamples = msaaSamples >= 8u ? 8u : msaaSamples >= 4u ? 4u : msaaSamples >= 2u ? 2u : 1u;
        taaFeedback = std::clamp(taaFeedback, 0.75f, 0.97f);
        taaMotionFeedback = std::clamp(taaMotionFeedback, 0.5f, taaFeedback);
        taaSharpen = std::clamp(taaSharpen, 0.f, 1.f);
        taaStillClip = std::clamp(taaStillClip, 1.f, 8.f);
        taaStillFeedback = std::clamp(taaStillFeedback, taaFeedback, 0.98f);
        taaStillFloor = std::clamp(taaStillFloor, 0.f, 0.5f);
    }
};

// Master switches and scales over each scene's look settings. A switch that
// is off disables the effect in every scene; scales multiply the scene's own
// values, so 1 leaves scenes as authored.
struct PostEffectsSettings
{
    bool bloom = true;
    float bloomScale = 1.f;
    bool autoExposure = true;
    // Added to every scene's output exposure, in EV (stops).
    float exposureBias = 0.f;
    bool colorGrading = true;
    // Scales grading contrast and saturation toward neutral (0) or beyond (>1).
    float gradingStrength = 1.f;
    bool ambientOcclusion = true;
    // Screen-space ray-traced contact shadows (SceneSettings::contactShadows).
    bool contactShadows = true;
    // Scales each scene's contact shadow ray steps (0.5 faster, 2 finer).
    float contactShadowStepScale = 1.f;
    // Screen-space reflections (SceneSettings::screenSpaceReflections).
    bool screenSpaceReflections = true;
    // Scales each scene's reflection ray steps (0.5 faster, 2 finer).
    float reflectionStepScale = 1.f;
    // Screen-space indirect light (SceneSettings::screenSpaceGI).
    bool screenSpaceGI = true;
    // Scales each scene's indirect light steps (0.5 faster, 2 finer).
    float giStepScale = 1.f;
    // Camera effects (SceneSettings::cameraEffects and Camera overrides).
    bool depthOfField = true;
    // Samples each pixel's depth of field blur gathers: 24 fast, 48 balanced,
    // 96 smooth large blurs.
    int depthOfFieldSamples = 48;
    // Gathers depth of field at half resolution and composites it at full:
    // faster, large blurs cost little more. Off gathers every pixel.
    bool depthOfFieldHalfResolution = true;
    // Camera motion blur (CameraEffectsSettings::motionBlur) and the taps
    // each pixel gathers along its motion.
    bool motionBlur = true;
    int motionBlurSamples = 12;
    // Vignette, film grain, chromatic aberration, lens flare and lens dirt.
    bool lensEffects = true;
    // Aperture, shutter and ISO shift exposure.
    bool physicalExposure = true;

    void Clamp()
    {
        bloomScale = std::clamp(bloomScale, 0.f, 4.f);
        exposureBias = std::clamp(exposureBias, -6.f, 6.f);
        gradingStrength = std::clamp(gradingStrength, 0.f, 2.f);
        contactShadowStepScale = std::clamp(contactShadowStepScale, 0.25f, 4.f);
        reflectionStepScale = std::clamp(reflectionStepScale, 0.25f, 4.f);
        giStepScale = std::clamp(giStepScale, 0.25f, 4.f);
        depthOfFieldSamples = std::clamp(depthOfFieldSamples, 8, 128);
        motionBlurSamples = std::clamp(motionBlurSamples, 4, 32);
    }
};

struct RenderingEffectsSettings
{
    AntiAliasingSettings antiAliasing;
    PostEffectsSettings postEffects;

    void Clamp()
    {
        antiAliasing.Clamp();
        postEffects.Clamp();
    }
};
}
