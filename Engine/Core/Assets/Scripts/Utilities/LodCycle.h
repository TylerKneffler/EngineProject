#pragma once
#include "Core/Components/Script.h"
#include "Core/Components/PropertyMacros.h"

// ---------------------------------------------------------------------------
// LodCycle: a review tool for detail transitions. While the scene plays it
// moves one position along the level scale, LOD 0 -> maxLevel -> LOD 0, over
// and over:
//
//   * Objects (instanced trees, bushes, props, ground cover): every placement
//     shows that position whatever its distance (Rendering::
//     ReviewLodPosition): at a whole number one level, between two the real
//     dissolve between them at that progress. They stop at their last level
//     (LOD 2, the card crown, for trees).
//   * Terrain: chunks inside each cell's edge ring take the nearest level
//     (VolumeTerrain::SetReviewLevel), dissolving as they do in play; the
//     edge rings keep their own level, so cell edges must not change.
//   * P pauses and resumes. Stopping Play restores the authored detail.
// LodReviewPanel's slider drives the position by hand (SetPosition).
// ---------------------------------------------------------------------------
class LodCycle : public Engine::Core::Script
{
public:
    LodCycle();

    // Seconds for one sweep from LOD 0 to maxLevel (the way back takes as long).
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Cycle", ClampMin = "1")
    float sweepSeconds = 24.f;
    // Seconds held at each end before turning back.
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Cycle", ClampMin = "0")
    float holdSeconds = 2.f;
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Cycle")
    bool cycleObjects = true;
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Cycle")
    bool cycleTerrain = true;
    // The far end of the scale (terrain has levels 0..3; objects stop at
    // their own last level).
    PROPERTY(Inspector, EditAnywhere, Category = "LOD Cycle", Range = "1, 3")
    int maxLevel = 3;

    void Start() override;
    void Update() override;
    void Disabled() override;
    bool WaitsForWorld() const override { return true; }
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

    // Controls (LodReviewPanel).
    void SetPaused(bool paused) { m_paused = paused; }
    bool IsPaused() const { return m_paused; }
    void Restart() { m_time = 0.0; }
    // Moves the cycle's clock, never before its start.
    void Step(double seconds) { m_time = m_time + seconds < 0.0 ? 0.0 : m_time + seconds; }
    // Jumps to this position (0..maxLevel) on the way down the scale.
    void SetPosition(float position);
    float Position() const { return m_position; }
    int TerrainLevel() const { return m_level; }

private:
    void Restore();
    double m_time = 0.0;
    bool m_paused = false;
    bool m_pauseKeyDown = false;
    float m_position = 0.f;
    int m_level = -1;
    int m_printedLevel = -2;
    float m_printedPosition = -1.f;
};
