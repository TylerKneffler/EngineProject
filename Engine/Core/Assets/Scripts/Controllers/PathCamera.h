#pragma once
#include "Core/Components/Script.h"
#include "Core/Components/PropertyMacros.h"
#include <string>
#include <vector>

namespace Engine::Components { class Camera; }
class SplinePath;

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
//   * PathCameraPoint components on the path's points vary the speed,
//     look-ahead and ground height along the route.
//   * With TerrainManager::viewerFollowsGameCamera, terrain streams around
//     this camera while it is the game camera.
//   * Benchmark tour: path cameras with a tourOrder above 0 are the tour's
//     stops (GameBackendCapture --tour), in that order, each flown for
//     tourFrames measured frames after the world around its start loaded.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// PathCameraPoint: on a path's control point (a child of the SplinePath's
// object), sets what a PathCamera does from there: its speed, how far it looks
// ahead and its height over the ground. Each value blends linearly along the
// path from one point that sets it to the next one that does (around the end
// of a closed path), and holds past the first and last on an open one. A
// value no point sets is the PathCamera's own. Routes that walk into
// buildings slow down and look closer indoors, ride the ground outside
// (groundHeight > 0) and follow the stored heights up stairs (0).
// ---------------------------------------------------------------------------
class PathCameraPoint final : public Engine::Core::Component
{
public:
    PathCameraPoint();
    bool RequiresUpdate() const override { return false; }

    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera Point", ClampMin = "0")
    float speed = 0.f;          // metres per second (0: not set here)
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera Point", ClampMin = "0")
    float lookAhead = 0.f;      // metres along the path (0: not set here)
    // Metres above the actual ground; 0 follows the path's own heights
    // (stairs, floors); below 0 not set here.
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera Point")
    float groundHeight = -1.f;
};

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
    // Benchmark tour stop: its place in the tour (0: not a stop) and the
    // measured frames it is flown for.
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", ClampMin = "0")
    uint32_t tourOrder = 0;
    PROPERTY(Inspector, EditAnywhere, Category = "Path Camera", ClampMin = "1")
    uint32_t tourFrames = 3000;

    // Set by captures given a camera pose (--camera-position, --viewpoint):
    // the path camera neither takes over nor moves; its camera stays put for
    // the pose. Not serialized.
    bool suspended = false;
    // Set by benchmark tours while the world around the camera loads: it
    // shows its pose but does not move on. Not serialized.
    bool held = false;

    // Benchmark tours: start over from startDistance and become the game
    // camera (other active cameras step aside), or hand the view back.
    void TakeView();
    void ReleaseView();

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

    // PathCameraPoint values along the path (see PathCameraPoint).
    struct Knot { double distance = 0.0; float value = 0.f; };
    struct Profile
    {
        std::vector<Knot> speed, lookAhead, ground, groundWeight;
        double length = 0.0;
        bool closed = false;
    };
    void UpdateProfile(const SplinePath& path, double length);
    static double Blend(const std::vector<Knot>& knots, const Profile& profile, double distance, double fallback);
    // Each control point's distance along the path, kept while the points stay.
    uint64_t m_pointSignature = 0;
    std::vector<double> m_pointDistances;
    Profile m_profile;
};
