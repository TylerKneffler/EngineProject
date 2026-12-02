#pragma once
#include "Core/Component.h"
#include "Core/Components/PropertyMacros.h"
#include <cstdint>
#include <string>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Engine::Components
{
struct MatrixLayerConnection
{
    bool enabled = false;
    int connectionId = 0;
    glm::vec3 boundaryPoint { 0.f };
    glm::vec3 boundaryNormal { 0.f, 0.f, 1.f };
    glm::mat4 localToRemote { 1.f };
    glm::mat4 remoteToLocal { 1.f };

    void Connect(const glm::mat4& localToRemoteTransform)
    {
        localToRemote = localToRemoteTransform;
        remoteToLocal = glm::inverse(localToRemoteTransform);
        enabled = true;
    }

    glm::vec3 TransformPoint(const glm::vec3& point) const
    {
        if (!enabled)
            return point;
        return glm::vec3(localToRemote * glm::vec4(point, 1.f));
    }

    glm::vec3 InverseTransformPoint(const glm::vec3& point) const
    {
        if (!enabled)
            return point;
        return glm::vec3(remoteToLocal * glm::vec4(point, 1.f));
    }

    bool IsPointAcrossPortal(const glm::vec3& point) const
    {
        if (!enabled)
            return false;
        return glm::dot(point - boundaryPoint, boundaryNormal) > 0.f;
    }
};

struct MatrixLayer
{
    bool enabled = false;
    glm::mat4 localToLayer { 1.f };
    glm::mat4 layerToLocal { 1.f };
    glm::vec3 portalPoint { 0.f };
    glm::vec3 portalNormal { 0.f, 0.f, 1.f };
    MatrixLayerConnection connection;
    // Runtime ownership for scoped matrix overlays. This is deliberately not
    // serialized: manipulators rebuild it from their declared scopes.
    const void* overlayOwner = nullptr;
    int overlayPriority = 0;
    std::string overlayOwnerKey;

    void SetLocalToLayer(const glm::mat4& transform)
    {
        localToLayer = transform;
        layerToLocal = glm::inverse(transform);
        enabled = true;
    }

    void SetLayerToLocal(const glm::mat4& transform)
    {
        layerToLocal = transform;
        localToLayer = glm::inverse(transform);
        enabled = true;
    }

    glm::vec3 TransformPoint(const glm::vec3& point) const
    {
        if (!enabled)
            return point;
        return glm::vec3(localToLayer * glm::vec4(point, 1.f));
    }

    glm::vec3 InverseTransformPoint(const glm::vec3& point) const
    {
        if (!enabled)
            return point;
        return glm::vec3(layerToLocal * glm::vec4(point, 1.f));
    }

    bool IsPointAcrossPortal(const glm::vec3& point) const
    {
        if (!enabled)
            return false;
        return glm::dot(point - portalPoint, portalNormal) > 0.f;
    }
};

class Transform : public Engine::Core::Component
{
public:
    enum EditorChannel : uint8_t
    {
        EditorPosition = 1u,
        EditorRotation = 2u,
        EditorScale = 4u,
        EditorAll = EditorPosition | EditorRotation | EditorScale
    };
    Transform();
    Transform(const Transform& other);
    Transform& operator=(const Transform& other);
    ~Transform() = default;

    PROPERTY(Inspector, EditAnywhere, Category = "Transform")
    glm::dvec3 position { 0.0, 0.0, 0.0 };
    
    PROPERTY(Inspector, EditAnywhere, Category = "Transform")
    glm::vec3 rotation { 0.f, 0.f, 0.f }; // Euler angles in radians (XYZ)
    
    PROPERTY(Inspector, EditAnywhere, Category = "Transform")
    glm::vec3 scale    { 1.f, 1.f, 1.f };

    MatrixLayer matrixLayer;
    MatrixLayerConnection portalConnection;

    // Transform fields remain public for scripts and serialization. Cache
    // accessors detect direct field edits and advance their revisions lazily.
    glm::mat4 GetLocalMatrix() const;
    glm::mat4 GetLocalMatrixWithLayer() const;

    // Returns the world matrix: parent world * T * Rz * Ry * Rx * S.
    glm::mat4 GetWorldMatrix() const;
    glm::dmat4 GetWorldMatrixD() const;
    glm::mat4 GetWorldMatrixWithLayer() const;

    uint64_t GetLocalRevision() const;
    uint64_t GetWorldRevision() const;
    // Whether the world matrix has been computed at least once (static
    // objects settle it once, then read it lazily: Scene::GatherPreparedTransforms).
    bool HasWorldCache() const { return m_worldCacheInitialized; }
    void MarkDirty();
    void NotifyEditorTransformChanged(uint8_t channels = EditorAll);
    bool HasEditorOverride(uint8_t channels = EditorAll) const
    { return (m_editorOverrideChannels & channels) != 0; }
    void ClearEditorOverride() { m_editorOverrideChannels = 0; }

    glm::vec3 GetWorldPosition() const;
    glm::dvec3 GetWorldPositionD() const;
    glm::vec3 GetLocalPosition() const;
    glm::vec3 ApplyLocalMatrixLayer(const glm::vec3& point) const;
    glm::vec3 InverseApplyLocalMatrixLayer(const glm::vec3& point) const;
    glm::vec3 ApplyWorldMatrixLayer(const glm::vec3& point) const;
    glm::vec3 InverseApplyWorldMatrixLayer(const glm::vec3& point) const;

private:
    friend class TransformHierarchy;
    static glm::dmat4 ComposeLocalMatrix(const glm::dvec3& position,
        const glm::vec3& rotation,const glm::vec3& scale);
    void UpdateLocalCache() const;
    void UpdateWorldCache() const;
    static void AdvanceRevision(uint64_t& revision);

    mutable glm::dvec3 m_cachedPosition { 0.0 };
    mutable glm::vec3 m_cachedRotation { 0.f };
    mutable glm::vec3 m_cachedScale { 1.f };
    mutable glm::mat4 m_cachedLocalMatrix { 1.f };
    mutable glm::mat4 m_cachedWorldMatrix { 1.f };
    mutable glm::dmat4 m_cachedLocalMatrixD { 1.0 };
    mutable glm::dmat4 m_cachedWorldMatrixD { 1.0 };
    mutable const Engine::Core::Object* m_cachedParent = nullptr;
    mutable uint64_t m_cachedParentWorldRevision = 0;
    mutable uint64_t m_cachedLocalRevisionForWorld = 0;
    mutable uint64_t m_localRevision = 1;
    mutable uint64_t m_worldRevision = 1;
    // TransformHierarchy membership: the stamp of the last hierarchy rebuild
    // that included this transform (process-unique), so "is it prepared?" is
    // a compare instead of a hash lookup per object per frame.
    mutable uint64_t m_hierarchyStamp = 0;
    mutable bool m_localCacheInitialized = false;
    mutable bool m_worldCacheInitialized = false;
    uint8_t m_editorOverrideChannels = 0;
};
}
