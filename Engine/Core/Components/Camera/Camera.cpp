#include "Core/Components/Camera/Camera.h"
#include "Core/Scene/Object.h"
#include "Core/Scene/Scene.h"
#include <cassert>
#include <algorithm>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>

namespace Engine::Components
{
Camera::Camera()
{
    SetTypeName(COMPONENT_TYPE_NAME(Camera));
    RegisterField("active", active, "General");
    RegisterField("useTransformRotation", useTransformRotation, "General");
    RegisterField("fov", fov, "Projection");
    RegisterField("near", nearPlane, "Projection");
    RegisterField("far", farPlane, "Projection");
    RegisterField("orthographic", orthographic, "Projection");
    RegisterField("orthographicSize", orthographicSize, "Projection");
    RegisterField("pixelPerfect", pixelPerfect, "Projection");
    RegisterFieldTooltip("pixelPerfect", "Orthographic and 2D: rounds the zoom, so that each image pixel "
        "covers a whole number of screen pixels, moves the view by whole pixels and leaves out FXAA. For pixel art, "
        "with the sprites' Filter on Nearest and a render scale of 1.");
    RegisterField("pixelsPerUnit", pixelsPerUnit, "Projection");
    RegisterFieldTooltip("pixelsPerUnit", "For Pixel Perfect: the sprites' Pixels Per Unit.");
    RegisterField("target", target, "View");
    RegisterField("up", up, "View");
    RegisterField("overrideSceneEffects", overrideSceneEffects, "Effects", false);
    RegisterFieldTooltip("overrideSceneEffects", "Use this camera's own exposure, depth of field "
        "and lens values below instead of the scene's Camera Effects while it renders.");
    RegisterField("physicalExposure", effects.physicalExposure, "Effects", false);
    RegisterFieldTooltip("physicalExposure", "Aperture, shutter speed and ISO shift the exposure "
        "by the stops they differ from Reference EV100.");
    RegisterField("aperture", effects.aperture, "Effects", false);
    RegisterFieldTooltip("aperture", "f-number (f/1.4 .. f/22): exposure and depth of field.");
    RegisterField("shutterSpeed", effects.shutterSpeed, "Effects", false);
    RegisterFieldTooltip("shutterSpeed", "Exposure time as 1/value seconds (125 = 1/125 s).");
    RegisterField("iso", effects.iso, "Effects", false);
    RegisterField("referenceEv100", effects.referenceEv100, "Effects", false);
    RegisterFieldTooltip("referenceEv100", "The EV100 that leaves the scene's exposure as "
        "authored (13 = f/8, 1/125 s, ISO 100).");
    RegisterField("depthOfField", effects.depthOfField, "Effects", false);
    RegisterField("autoFocus", effects.autoFocus, "Effects", false);
    RegisterFieldTooltip("autoFocus", "Focus on whatever is at the centre of the screen.");
    RegisterField("focusDistance", effects.focusDistance, "Effects", false);
    RegisterFieldTooltip("focusDistance", "Sharpest distance from the camera, metres.");
    RegisterField("sensorHeight", effects.sensorHeight, "Effects", false);
    RegisterFieldTooltip("sensorHeight", "Millimetres (24 = full frame); with the field of "
        "view it sets the focal length.");
    RegisterField("maxBlur", effects.maxBlur, "Effects", false);
    RegisterFieldTooltip("maxBlur", "Largest blur radius, percent of the image height.");
    RegisterField("focusSpeed", effects.focusSpeed, "Effects", false);
    RegisterFieldTooltip("focusSpeed", "How fast auto focus follows the centre (1/s); 0 snaps.");
    RegisterField("apertureBlades", effects.apertureBlades, "Effects", false);
    RegisterFieldTooltip("apertureBlades", "Bokeh shape: 0 round, 3..16 aperture blades.");
    RegisterField("bladeRotation", effects.bladeRotation, "Effects", false);
    RegisterField("motionBlur", effects.motionBlur, "Effects", false);
    RegisterFieldTooltip("motionBlur", "Blur camera motion over the time the shutter is open.");
    RegisterField("motionBlurStrength", effects.motionBlurStrength, "Effects", false);
    RegisterFieldTooltip("motionBlurStrength", "Scales the blur length (1 = physical for the "
        "shutter speed).");
    RegisterField("vignetteIntensity", effects.vignetteIntensity, "Effects", false);
    RegisterField("vignetteFalloff", effects.vignetteFalloff, "Effects", false);
    RegisterField("grainIntensity", effects.grainIntensity, "Effects", false);
    RegisterField("grainSize", effects.grainSize, "Effects", false);
    RegisterField("chromaticAberration", effects.chromaticAberration, "Effects", false);
    RegisterField("lensFlareIntensity", effects.lensFlareIntensity, "Effects", false);
    RegisterFieldTooltip("lensFlareIntensity", "Ghosts and a halo from bright lights on screen; 0 off.");
    RegisterField("lensFlareThreshold", effects.lensFlareThreshold, "Effects", false);
    RegisterFieldTooltip("lensFlareThreshold", "Exposed brightness that starts to flare (1 = white).");
    RegisterField("lensFlareGhosts", effects.lensFlareGhosts, "Effects", false);
    RegisterField("lensFlareGhostSpacing", effects.lensFlareGhostSpacing, "Effects", false);
    RegisterField("lensFlareHalo", effects.lensFlareHalo, "Effects", false);
    RegisterFieldTooltip("lensFlareHalo", "Strength of the ring against the ghosts.");
    RegisterField("lensFlareHaloRadius", effects.lensFlareHaloRadius, "Effects", false);
    RegisterFieldTooltip("lensFlareHaloRadius", "Share of the image height.");
    RegisterField("lensFlareColorSpread", effects.lensFlareColorSpread, "Effects", false);
    RegisterField("lensDirtTexture", effects.lensDirtTexture, "Effects", false);
    RegisterFieldTooltip("lensDirtTexture", "Dust and smudges (bright where dirty) that bloom and "
        "lens flare light up.");
    RegisterField("lensDirtIntensity", effects.lensDirtIntensity, "Effects", false);
}

glm::mat4 Camera::GetViewMatrix() const
{
    assert(Owner && "Camera requires an owner Object with a Transform");
    const glm::mat4 world = Owner->transform.GetWorldMatrix();
    const glm::vec3 p = glm::vec3(world[3]);
    glm::mat4 view = !useTransformRotation ? glm::lookAtLH(p, target, up)
        : glm::lookAtLH(p, p + glm::normalize(glm::vec3(world[2])), glm::normalize(glm::vec3(world[1])));
    if (SnapsToPixels())
    {
        // The renderer's snap (SceneRendering), so overlays fall on the drawn pixels.
        Projection projection = GetProjection();
        SnapToPixels(projection, view, m_viewportWidth, m_viewportHeight);
    }
    return view;
}

glm::mat4 Camera::View2D(const glm::mat4& cameraWorld, bool turns)
{
    const glm::vec3 eye(cameraWorld[3].x, cameraWorld[3].y, -10.f);
    const float angle = turns ? std::atan2(cameraWorld[0].y, cameraWorld[0].x) : 0.f;
    return glm::lookAtLH(eye, eye + glm::vec3(0.f, 0.f, 1.f), glm::vec3(-std::sin(angle), std::cos(angle), 0.f));
}

glm::dmat4 Camera::GetViewMatrixD() const
{
    assert(Owner && "Camera requires an owner Object with a Transform");
    const glm::dmat4 world = Owner->transform.GetWorldMatrixD();
    const glm::dvec3 eye(world[3]);
    glm::dmat4 view = !useTransformRotation
        ? glm::lookAtLH(eye, glm::dvec3(target), glm::dvec3(up))
        : glm::lookAtLH(eye, eye + glm::normalize(glm::dvec3(world[2])),
            glm::normalize(glm::dvec3(world[1])));
    if (SnapsToPixels())
    {
        // The renderer's snap (SceneRendering), so overlays fall on the drawn pixels.
        Projection projection = GetProjection();
        glm::mat4 snapped(view);
        SnapToPixels(projection, snapped, m_viewportWidth, m_viewportHeight);
        view[3].x = snapped[3].x;
        view[3].y = snapped[3].y;
    }
    return view;
}

Camera::Pose Camera::GetWorldPose() const
{
    assert(Owner && "Camera requires an owner Object with a Transform");
    const glm::dmat4 world = Owner->transform.GetWorldMatrixD();
    Pose pose;
    pose.eye = glm::dvec3(world[3]);
    if (!useTransformRotation)
    {
        pose.target = glm::dvec3(target);
        pose.up = up;
    }
    else
    {
        const glm::dvec3 forward(world[2]);
        const double length = glm::length(forward);
        pose.target = pose.eye + (length > 1e-12 ? forward / length
            : glm::dvec3(0.0, 0.0, 1.0));
        const glm::dvec3 cameraUp(world[1]);
        const double upLength = glm::length(cameraUp);
        if (upLength > 1e-12) pose.up = glm::vec3(cameraUp / upLength);
    }
    return pose;
}

void Camera::SetWorldPose(const Pose& pose)
{
    assert(Owner && "Camera requires an owner Object with a Transform");
    Transform& transform = Owner->transform;
    glm::dvec3 localEye = pose.eye;
    if (Owner->Parent)
        localEye = glm::dvec3(glm::inverse(Owner->Parent->transform.GetWorldMatrixD()) *
            glm::dvec4(pose.eye, 1.0));
    transform.position = localEye;

    const glm::dvec3 offset = pose.target - pose.eye;
    const double distance = glm::length(offset);
    if (useTransformRotation && !Owner->Parent && distance > 1e-9)
    {
        // World = T * Rz * Ry * Rx * S; with no roll the forward (+Z) axis is
        // (cos x sin y, -sin x, cos x cos y).
        const glm::dvec3 forward = offset / distance;
        transform.rotation = glm::vec3(
            static_cast<float>(std::asin(std::clamp(-forward.y, -1.0, 1.0))),
            static_cast<float>(std::atan2(forward.x, forward.z)), 0.f);
    }
    else
    {
        useTransformRotation = false;
        up = pose.up;
    }
    target = glm::vec3(pose.target);
    transform.MarkDirty();
}

glm::mat4 Camera::GetProjectionMatrix(float aspect, bool forceOrthographic) const
{
    if (SnapsToPixels()) return glm::mat4(GetProjectionMatrixD(aspect, forceOrthographic));
    if (orthographic || forceOrthographic)
    {
        const float halfHeight = glm::max(orthographicSize, 0.01f);
        const float halfWidth = halfHeight * glm::max(aspect, 0.01f);
        return glm::orthoLH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight,
            nearPlane, farPlane);
    }
    return glm::perspectiveLH_ZO(
        glm::radians(fov), aspect, nearPlane, farPlane);
}

glm::dmat4 Camera::GetProjectionMatrixD(double aspect,
    bool forceOrthographic) const
{
    if (orthographic || forceOrthographic)
    {
        double halfHeight = std::max(static_cast<double>(orthographicSize), .01);
        if (SnapsToPixels())
        {
            Projection projection = GetProjection();
            glm::mat4 view(1.f);
            SnapToPixels(projection, view, m_viewportWidth, m_viewportHeight);
            halfHeight = projection.orthographicSize;
        }
        const double halfWidth = halfHeight * std::max(aspect, .01);
        return glm::orthoLH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight,
            static_cast<double>(nearPlane), static_cast<double>(farPlane));
    }
    return glm::perspectiveLH_ZO(glm::radians(static_cast<double>(fov)), aspect,
        static_cast<double>(nearPlane), static_cast<double>(farPlane));
}

glm::dmat4 Camera::RenderProjectionMatrixD(const Projection& projection,
    double aspect, bool forceOrthographic)
{
    // Swapping near and far in the ZO builders yields exactly the reversed
    // depth row (z' = w - z) without the float cancellation of converting a
    // forward matrix.
    if (projection.orthographic || forceOrthographic)
    {
        const double halfHeight = std::max(static_cast<double>(projection.orthographicSize), .01);
        const double halfWidth = halfHeight * std::max(aspect, .01);
        return glm::orthoLH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight,
            static_cast<double>(projection.farPlane), static_cast<double>(projection.nearPlane));
    }
    return glm::perspectiveLH_ZO(glm::radians(static_cast<double>(projection.fov)), aspect,
        static_cast<double>(projection.farPlane), static_cast<double>(projection.nearPlane));
}

void Camera::SnapToPixels(Projection& projection, glm::mat4& view, uint32_t width, uint32_t height)
{
    if (!width || !height) return;
    const double pixelsPerUnit = std::max(static_cast<double>(projection.pixelsPerUnit), .01);
    const double halfHeight = std::max(static_cast<double>(projection.orthographicSize), .01);
    const double zoom = std::max(1., std::round(height / (2. * halfHeight * pixelsPerUnit)));
    const double screenPixels = zoom * pixelsPerUnit; // in a world unit
    projection.orthographicSize = static_cast<float>(height / (2. * screenPixels));
    // The middle of an odd number of pixels is inside one, half a pixel from its edge.
    const auto snap = [screenPixels](float value, uint32_t size)
    {
        const double middle = (size & 1u) ? .5 : 0.;
        return static_cast<float>((std::round(value * screenPixels + middle) - middle) / screenPixels);
    };
    view[3].x = snap(view[3].x, width);
    view[3].y = snap(view[3].y, height);
}

glm::mat4 Camera::RenderProjectionMatrix(const Projection& projection,
    float aspect, bool forceOrthographic)
{
    return glm::mat4(RenderProjectionMatrixD(projection, aspect, forceOrthographic));
}

glm::dmat4 Camera::GetRenderProjectionMatrixD(double aspect,
    bool forceOrthographic) const
{
    return RenderProjectionMatrixD(GetProjection(), aspect, forceOrthographic);
}

glm::mat4 Camera::GetRenderProjectionMatrix(float aspect,
    bool forceOrthographic) const
{
    return RenderProjectionMatrix(GetProjection(), aspect, forceOrthographic);
}
}
