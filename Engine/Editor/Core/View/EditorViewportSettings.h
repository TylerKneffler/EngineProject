#pragma once

namespace Engine::Scene { class Scene; }

namespace Engine::Editor
{
// Session-independent viewport preferences saved alongside the editor layout.
class EditorViewportSettings
{
public:
    static void RegisterSettingsHandler();
    static bool AreBonesVisible();
    static void SetBonesVisible(bool visible);
    // The boards and shapes of the selected character's ControlRig, where it stands.
    static bool AreControlRigsVisible();
    static void SetControlRigsVisible(bool visible);
    static bool AreCollidersVisible();
    static void SetCollidersVisible(bool visible);
    static bool AreMeshNormalsVisible();
    static void SetMeshNormalsVisible(bool visible);
    static bool AreBoundsVisible();
    static void SetBoundsVisible(bool visible);
    static bool AreLightVolumesVisible();
    static void SetLightVolumesVisible(bool visible);
    static bool AreCameraFrustumsVisible();
    static void SetCameraFrustumsVisible(bool visible);
    // A blue outline round every impostor's square, in all views.
    static bool AreImpostorBordersVisible();
    static void SetImpostorBordersVisible(bool visible);
    // The Scene View draws as the game camera does: occlusion culling, the game's ground shading,
    // far trees and impostors past the loaded terrain cells. Off: everything in the frustum, and
    // only the loaded cells' objects. On by default.
    static bool IsGamePerformanceOn();
    static void SetGamePerformance(bool on);
    // Steps the move, rotate and scale handles of objects go in. (Bones and
    // mesh elements have their own, in the skeleton and mesh editors.)
    struct Snap
    {
        bool enabled = false;
        float move = .25f;      // metres
        float rotate = 15.f;    // degrees
        float scale = .1f;
        bool operator==(const Snap& other) const
        { return enabled == other.enabled && move == other.move && rotate == other.rotate && scale == other.scale; }
    };
    static const Snap& GetSnap();
    static void SetSnap(const Snap& snap);
    // A drag's distance, angle (radians) or change of scale, in whole steps while snapping is on.
    static float SnapMove(float distance);
    static float SnapAngle(float radians);
    static float SnapScale(float change);
    // Metres the Scene View's camera flies for each step of the wheel (Alt+wheel).
    static float GetFlyStep();
    static void SetFlyStep(float metres);
    static void Apply(Engine::Scene::Scene& scene);
};
}
