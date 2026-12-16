#pragma once

#include "Core/Components/PropertyMacros.h"
#include "Core/Components/Component.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// General-purpose scene-editable world-space path. Direct child objects are
// its ordered control points, usable by cameras or any ordinary scene object.
class SplinePath final : public Engine::Core::Component
{
public:
    enum class Interpolation : int { Linear = 0, CatmullRom = 1 };
    SplinePath();
    // No per-frame work: its users (trails, path cameras) read it when they update.
    bool RequiresUpdate() const override { return false; }

    PROPERTY(Inspector, EditAnywhere, Category = "Spline")
    int interpolation = static_cast<int>(Interpolation::CatmullRom);
    PROPERTY(Inspector, EditAnywhere, Category = "Spline")
    bool closed = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Spline", Range = "0, 1")
    float tension = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Spline", ClampMin = "4", ClampMax = "128")
    int arcLengthSamplesPerSegment = 24;
    PROPERTY(Inspector, EditAnywhere, Category = "Spline")
    bool includeDisabledPoints = false;

    // Ground (paths drawn on the terrain): points the Scene View's path tool
    // draws or drags sit groundOffset metres above the ground (0 trails,
    // about 1.7 walks, 30-60 flights). "Follow ground" sets every point's
    // height the same way, looking along the path over followGroundWindow
    // metres (SplineGround.h FollowGroundHeights): the mean ground, or the
    // highest with followGroundHighest. followGroundOnTerrainEdit re-runs it
    // in the editor whenever the ground changes.
    PROPERTY(Inspector, EditAnywhere, Category = "Ground")
    std::string groundObjectName;
    PROPERTY(Inspector, EditAnywhere, Category = "Ground", ClampMin = "-100", ClampMax = "1000")
    float groundOffset = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Ground", ClampMin = "0", ClampMax = "5000")
    float followGroundWindow = 0.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Ground")
    bool followGroundHighest = false;
    PROPERTY(Inspector, EditAnywhere, Category = "Ground")
    bool followGroundOnTerrainEdit = false;
    // "Resample points": even control points about resampleSpacing metres
    // apart along the current curve, then (tolerance > 0) only those needed
    // to keep the shape within resampleTolerance metres.
    PROPERTY(Inspector, EditAnywhere, Category = "Resample", ClampMin = "0.25", ClampMax = "1000")
    float resampleSpacing = 10.f;
    PROPERTY(Inspector, EditAnywhere, Category = "Resample", ClampMin = "0", ClampMax = "100")
    float resampleTolerance = 0.f;

    // forceClosed is used by continuous-loop followers. It closes even an
    // authored open path without modifying the reusable path component.
    glm::vec3 EvaluatePosition(float normalizedTime,
        bool constantSpeed = true, bool forceClosed = false) const;
    glm::vec3 EvaluateTangent(float normalizedTime,
        bool constantSpeed = true, bool forceClosed = false) const;
    float GetLength(bool forceClosed = false) const;
    size_t GetControlPointCount() const;
    uint64_t GetPointSignature() const { return BuildPointSignature(closed); }
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::vector<Action> GetActions() override;

    // samples + 1 world positions evenly spaced along the curve (one pass
    // over the points, unlike as many EvaluatePosition calls).
    std::vector<glm::vec3> SampleCurve(size_t samples) const;
    // The child objects that are control points, in order.
    std::vector<Engine::Core::Object*> GetControlPointObjects() const;
    // Sets each control point's height from the ground (the scene's, or the
    // given one) with the Ground settings. Returns the points that moved.
    size_t FollowGround();
    size_t FollowGround(const std::function<std::optional<double>(double, double)>& ground);
    // Replaces the control points with evenly spaced ones along the current
    // curve (Resample settings). Reuses point objects, adds or removes the
    // rest. False when there is nothing to resample.
    bool ResamplePoints();
    // Adds a control point at a world position: at the end (index past the
    // last), or before the point at `index`. Returns the new object.
    Engine::Core::Object* InsertControlPoint(size_t index, const glm::dvec3& worldPosition);
    // The index that inserts a point into the segment nearest to it (on the
    // ground, x and z); the end for a path of fewer than two points.
    size_t NearestInsertIndex(const glm::dvec3& worldPosition) const;
    // Moves a control point object to a world position.
    static void SetPointWorldPosition(Engine::Core::Object& point, const glm::dvec3& worldPosition);

private:
    struct ArcSample { float parameter = 0.f; float distance = 0.f; };
    std::vector<glm::vec3> CollectPoints() const;
    void EnsureArcLengthCache(const std::vector<glm::vec3>& points,
        bool useClosed) const;
    glm::vec3 EvaluateRaw(const std::vector<glm::vec3>& points,
        float parameter, bool useClosed) const;
    glm::vec3 EvaluateRawTangent(const std::vector<glm::vec3>& points,
        float parameter, bool useClosed) const;
    float DistanceToParameter(float normalizedDistance) const;
    uint64_t BuildPointSignature(bool useClosed) const;

    mutable uint64_t m_cachedSignature = 0;
    mutable std::vector<ArcSample> m_arcSamples;
    mutable float m_cachedLength = 0.f;
};
