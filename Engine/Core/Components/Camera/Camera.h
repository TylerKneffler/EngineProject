#pragma once
#include "Core/Components/Component.h"
#include "Core/Components/PropertyMacros.h"
#include "Core/Model/Settings/CameraEffectsSettings.h"
#include <glm/glm.hpp>

namespace Engine::Components
{
class Camera : public Engine::Core::Component
{
public:
    // No per-frame callback: keeps its owner out of the update loop.
    bool RequiresUpdate() const override { return false; }
    Camera();
    ~Camera() = default;

    // Only active scene cameras are eligible to drive the Game view/runtime.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera")
    bool active = true;

    // Scene cameras normally look along their Transform's local +Z axis.
    // The editor navigation camera disables this to retain its orbit target.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera")
    bool useTransformRotation = true;

    // Projection settings
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection", Range = "1.0, 179.0")
    float fov       = 60.f;    // vertical field of view in degrees
    
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection", ClampMin = "0.001")
    float nearPlane = 0.01f;
    
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection", ClampMin = "1.0")
    float farPlane  = 100.f;

    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection")
    bool orthographic = false;

    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection", ClampMin = "0.01")
    float orthographicSize = 5.f;

    // Orthographic and 2D views: every image pixel covers a whole number of screen pixels
    // (SnapToPixels), so pixel art neither shimmers nor has uneven pixels.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection")
    bool pixelPerfect = false;

    // Image pixels in a world unit: the sprites' Pixels Per Unit.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Projection", ClampMin = "0.01")
    float pixelsPerUnit = 100.f;

    // View settings — position is driven by the owner's Transform component.
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | View")
    glm::vec3 target { 0.f, 0.f, 0.f };
    
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | View")
    glm::vec3 up     { 0.f, 1.f, 0.f };

    // Physical camera and lens. Off, the camera uses the scene's
    // (SceneSettings::cameraEffects); on, these values replace them while
    // this camera renders (Game view, play, captures).
    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Effects")
    bool overrideSceneEffects = false;

    PROPERTY(Inspector, EditAnywhere, Category = "Camera | Effects")
    Engine::Model::CameraEffectsSettings effects;

    // The effects this camera renders with: its own when it overrides the
    // scene's, else the scene's. Clamped.
    static Engine::Model::CameraEffectsSettings ResolveEffects(bool overrides,
        const Engine::Model::CameraEffectsSettings& own,
        const Engine::Model::CameraEffectsSettings& scene)
    {
        Engine::Model::CameraEffectsSettings result = overrides ? own : scene;
        result.Clamp();
        return result;
    }

    // The size in pixels of the view this camera draws (the editor's Scene View sets it each
    // frame). With Pixel Perfect on an orthographic camera, GetViewMatrix and GetProjectionMatrix
    // then return the snapped matrices the renderer draws with (SnapToPixels), so gizmos and
    // picking line up with the image. 0: unknown, nothing is snapped. Not saved.
    void SetViewportPixels(uint32_t width, uint32_t height) { m_viewportWidth = width; m_viewportHeight = height; }
    // Width over height of the view it last drew; fallback before the first.
    float GetViewportAspect(float fallback) const
    { return m_viewportWidth && m_viewportHeight ? float(m_viewportWidth) / float(m_viewportHeight) : fallback; }
    // The view of a 2D scene: from the camera's x,y looking along +z, turned by its rotation about z when it aims by
    // its Transform (not the editor's orbiting camera).
    static glm::mat4 View2D(const glm::mat4& cameraWorld, bool turns);
    bool SnapsToPixels() const { return pixelPerfect && orthographic && m_viewportWidth && m_viewportHeight; }

    // Returns the view matrix using the owner Transform's world position as the eye.
    // Asserts that Owner and its Transform are valid.
    glm::mat4 GetViewMatrix() const;
    glm::dmat4 GetViewMatrixD() const;

    // Returns a left-handed projection matrix with forward depth (near 0,
    // far 1), for screen/picking math that never reaches a depth buffer.
    // aspect = viewport width / height.
    glm::mat4 GetProjectionMatrix(float aspect, bool forceOrthographic = false) const;
    glm::dmat4 GetProjectionMatrixD(double aspect,
        bool forceOrthographic = false) const;
    // The same projection with reverse-Z depth (near 1, far 0), which every
    // rendered view uses (Graphics/DepthConvention.h). x, y and w match
    // GetProjectionMatrix exactly.
    glm::mat4 GetRenderProjectionMatrix(float aspect,
        bool forceOrthographic = false) const;
    glm::dmat4 GetRenderProjectionMatrixD(double aspect,
        bool forceOrthographic = false) const;

    // The projection fields alone, so a copy taken when a frame is prepared
    // (SceneRenderer::CameraSnapshot) builds exactly the matrix the camera
    // would: the member functions above call these.
    struct Projection
    {
        float fov = 60.f;
        float nearPlane = 0.01f;
        float farPlane = 100.f;
        bool orthographic = false;
        float orthographicSize = 5.f;
        bool pixelPerfect = false;
        float pixelsPerUnit = 100.f;
    };
    Projection GetProjection() const
    {
        return { fov, nearPlane, farPlane, orthographic, orthographicSize, pixelPerfect, pixelsPerUnit };
    }
    // Pixel Perfect for a view of this size: rounds the zoom to the nearest whole number of
    // screen pixels for each image pixel (one at least), and moves the view so that the
    // world's origin falls between two screen pixels.
    static void SnapToPixels(Projection& projection, glm::mat4& view, uint32_t width, uint32_t height);
    static glm::dmat4 RenderProjectionMatrixD(const Projection& projection,
        double aspect, bool forceOrthographic = false);
    static glm::mat4 RenderProjectionMatrix(const Projection& projection,
        float aspect, bool forceOrthographic = false);

    // World-space eye and look target, whichever way the camera aims
    // (target point or Transform rotation). Used to treat scene cameras as
    // selectable viewpoints: the editor jumps its view to one, and captures
    // place the game camera at one (`--viewpoint <object name>`).
    struct Pose
    {
        glm::dvec3 eye { 0.0 };
        glm::dvec3 target { 0.0, 0.0, 1.0 };
        glm::vec3 up { 0.f, 1.f, 0.f };
    };
    Pose GetWorldPose() const;
    // Moves the owner so the eye is at pose.eye and aims at pose.target.
    // A camera that aims by Transform rotation keeps doing so when its owner
    // has no parent (yaw/pitch, no roll); otherwise it switches to aiming at
    // the target point.
    void SetWorldPose(const Pose& pose);

private:
    uint32_t m_viewportWidth = 0;
    uint32_t m_viewportHeight = 0;
};
}
