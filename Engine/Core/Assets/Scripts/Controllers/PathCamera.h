#pragma once
#include "Core/Components/Script.h"
#include "Core/Components/PropertyMacros.h"
#include <string>
#include <vector>

namespace Engine::Components { class Camera; }

// ---------------------------------------------------------------------------
// PathCamera: moves its object's camera along a path (an object with a
// SplinePath) at a fixed speed while the scene plays, looking `lookAhead`
// metres on along the path and a little down (`lookDown` of that distance),
// as the route benchmarks do. Works in the editor's Play, the game and
// captures alike.
//
//   * takeOverOnPlay: on Start this camera becomes the game camera (every
//     other active camera is made inactive until it stops).
//   * P (while playing) pauses and resumes.
//   * Put it on its own camera object (not the player's): it only moves
//     that object's camera.
//   * With TerrainManager::viewerFollowsGameCamera, terrain streams around
//     this camera while it is the game camera.
// ---------------------------------------------------------------------------
class PathCamera : public Engine::Core::Script
{
public:
    PathCamera();

    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera")
    std::string pathObjectName = "FlightTourLow";
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", ClampMin = "0")
    float speed = 25.f;               // metres per second
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", ClampMin = "1")
    float lookAhead = 150.f;          // metres along the path
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", Range = "0, 1")
    float lookDown = .05f;            // share of lookAhead the gaze drops
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", ClampMin = "0")
    float startDistance = 0.f;        // metres along the path to start at
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera")
    bool loop = true;
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera")
    bool takeOverOnPlay = false;
    // Metres above the actual ground (0: the path's own heights). Walks set
    // it: a path's stored heights go stale when the terrain changes.
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", ClampMin = "0")
    float groundHeight = 0.f;
    // Advance speed / 60 per frame instead of by elapsed time (recordings:
    // even motion however long a frame takes).
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera")
    bool fixedFrameStep = false;

    // Set by captures given a camera pose (--camera-position, --viewpoint):
    // the path camera neither takes over nor moves; its camera stays put for
    // the pose. Not serialized.
    bool suspended = false;

    void Start() override;
    void Update() override;
    void Disabled() override;
    bool WaitsForWorld() const override { return true; }
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;

private:
    double m_distance = 0.0;
    bool m_paused = false;
    bool m_pauseKeyDown = false;
    bool m_tookOver = false;
    bool m_reportedStart = false;
    bool m_hasGround = false;
    double m_eyeGround = 0.0, m_targetGround = 0.0;
    std::vector<Engine::Components::Camera*> m_suspendedCameras;
};
