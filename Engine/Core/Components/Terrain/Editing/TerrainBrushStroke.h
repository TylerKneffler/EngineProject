#pragma once
#include "Core/Brushes/BrushPreset.h"
#include "Core/Components/Terrain/Editing/TerrainRegionEdit.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>

namespace Engine::Scene { class Scene; }

namespace Engine::Components
{
class Terrain;
class TerrainManager;
struct TerrainBrushShape;

// The tools that work by strokes, numbered as in the Scene View's terrain
// toolbar (10 is its Select tool, which applies a region instead).
enum class TerrainStrokeTool
{
    Raise = 0, Lower, Smooth, Flatten, Paint,
    Place,              // the brush's placement section (ApplyPlacementBrush)
    Erode = 6, Weather, Noise, Terrace,
    Stamp = 11,         // Raise with the shape's relief, up to its own surface
    Rock = 12, Carve, Ledge, Detail, MeshStamp   // volume edits; need a TerrainManager
};

struct TerrainStrokeSettings
{
    TerrainStrokeTool tool = TerrainStrokeTool::Raise;
    float radius = 3.f;
    float strength = .25f;
    float hardness = .5f;       // share of the radius at full strength
    int falloff = 2;            // past it: 0 hard, 1 linear, 2 smooth
    // What Shift does: swaps Raise and Lower, Rock and Carve, erases paint,
    // foliage and placements, turns Noise over.
    bool invert = false;
    // The .brush: its rules, scatter, placement and foliage. Null: the round
    // brush. Not owned.
    const Engine::Brushes::BrushPreset* brush = nullptr;
    std::shared_ptr<const TerrainBrushShape> shape;   // TerrainBrushShape::Load of it
    float yawDegrees = 0.f;                           // the shape's turn
    bool realignObjects = false;

    int layer = 0;              // Paint
    bool lushness = false;      // Paint: lushness instead of the layer
    std::string objectLayer;    // Place: empty for "Objects"
    bool stampBacked = true;    // Stamp: only against terrain behind the shape
    float stampHeightScale = 1.f;
    TerrainRegionOperation operation;   // Erode, Weather, Noise, Terrace: their settings

    int volumeDetail = 1;       // TerrainVolumeEdit::detail
    std::string stampMesh, stampMaterial;
    float stampScale = 1.f, stampSink = 0.f, stampBand = 1.f;
    bool stampCarve = false, stampMerge = true;
};

// One brush stroke on a TerrainManager's cells, or on a single Terrain, as
// the Scene View paints it. Dab after Dab from the press to the release, then
// End. The caller reports the edit (undo, unsaved changes); nothing changes
// while the scene plays.
class TerrainBrushStroke
{
public:
    explicit TerrainBrushStroke(uint32_t seed = 1) : m_seed(seed) {}

    // A dab at a point of the surface in the target's local space (the
    // manager's object, or the terrain's). `amount`: how long the brush acts
    // there, in thirtieths of a second; Place, the volume tools and MeshStamp
    // act once each time the brush has moved on far enough instead. `random`
    // advances (scatter, placement). Returns how much changed: placements for
    // Place, else 1 or 0.
    int Dab(Engine::Scene::Scene& scene, TerrainManager* manager, Terrain* terrain,
        const TerrainStrokeSettings& settings, const glm::dvec3& local, float amount, uint32_t& random);
    void End() { m_active = false; }

    // How far a brush moves between dabs of a stroke laid as points: the
    // distance the tool waits for, else a quarter of the radius.
    static float Spacing(const TerrainStrokeSettings& settings);
    // After placements changed around a point: the macro colour map's canopy
    // follows them.
    static void PlacementsChanged(TerrainManager* manager, const glm::dvec3& local);

private:
    int Sculpt(TerrainManager* manager, Terrain* terrain, const TerrainStrokeSettings& settings,
        const glm::dvec3& local, float amount, uint32_t& random);
    int Operate(TerrainManager* manager, Terrain* terrain, const TerrainStrokeSettings& settings,
        const glm::dvec3& local, float amount);
    int EditVolume(TerrainManager& manager, const TerrainStrokeSettings& settings, const glm::dvec3& local);

    bool m_active = false;
    glm::dvec3 m_start{0.0};    // where the stroke began: Flatten's height, the stamp's base
    glm::dvec3 m_last{0.0};     // the last dab that acted (spaced tools)
    uint32_t m_seed = 1;        // Erode: new droplets each dab
};
}
