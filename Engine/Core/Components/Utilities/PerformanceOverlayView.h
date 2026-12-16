#pragma once
#include "Core/Components/PropertyMacros.h"
#include "Core/Components/Script.h"

// ---------------------------------------------------------------------------
// PerformanceOverlayView: marks the scene object that controls the game's
// FPS / frame-time overlay (Game/Application/PerformanceOverlay). The overlay
// shows while this object is enabled; F3 in the game flips the object. Scenes
// without one follow the project setting (Show performance overlay), and
// ENGINE_PERF_OVERLAY=0/1 overrides both (videos turn it off).
// ---------------------------------------------------------------------------
class PerformanceOverlayView : public Engine::Core::Script
{
public:
    PerformanceOverlayView();

    // The panel's size, 1 = as designed (ENGINE_PERF_OVERLAY_SCALE overrides it for a run).
    PROPERTY(Inspector, EditAnywhere, Category = "Performance overlay", ClampMin = "0.25", ClampMax = "2")
    float scale = 1.f;

    bool RequiresUpdate() const override { return false; }
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
};
