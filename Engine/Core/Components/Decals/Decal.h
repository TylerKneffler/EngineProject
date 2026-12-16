#pragma once
#include "Core/Components/Component.h"
#include "Core/Components/Mesh/Mesh.h"
#include <functional>
#include <string>
#include <vector>

namespace Engine::Core { class Object; }

namespace Engine::Components
{
// A 2D image (graffiti, a stain, a poster, a road marking) painted onto the
// surfaces inside a box: a mesh decal. The box is this object's local frame:
// the image spans width along X and height along Y (image up = +Y; seen from
// +Z, the engine's left-handed space puts the image's right at -X), and is
// projected along Z through `depth` (half in front of the object, half
// behind), onto the faces turned toward +Z. The object stands on the surface
// with +Z along the surface normal (the editor's decal paint tool places it
// so).
//
// The triangles of the meshes in the box (or of one target object) and the
// terrain heights under it are clipped to the box and lifted `surfaceOffset`
// along their normal, into a runtime-only child mesh (rebuilt on load and
// whenever the settings, the transform or the material change; not saved).
// Its material is this object's Material when it has one (any PBR material,
// e.g. painted with normal and roughness maps), else one made from `image`,
// `tint` and `opacity`: alpha blended and casting no shadows.
class Decal final : public Engine::Core::Component
{
public:
    Decal();
    bool RequiresUpdate() const override { return false; }

    std::string image;            // texture; its alpha is the decal's coverage
    glm::vec3 tint{1.f};
    float opacity = 1.f;
    float roughness = .85f;
    float width = 1.f;            // metres along X
    float height = 1.f;           // metres along Y
    float depth = .5f;            // metres along Z, centred on the object
    float surfaceOffset = .01f;   // metres the decal stands off the surface
    float maximumAngle = 80.f;    // degrees between a face's normal and +Z still painted
    bool projectOnObjects = true;
    bool projectOnTerrain = true;
    std::string targetObjectName; // empty: every mesh in the box; else that object and its children
    float terrainSpacing = .25f;  // metres between terrain height samples

    // World space; `normal` is the outward side (the face's orientation is taken from it).
    struct Triangle { glm::vec3 p[3]; glm::vec3 normal{0.f, 1.f, 0.f}; };
    // CPU core, also used by tests: the triangles clipped to the box of a
    // decal whose world matrix is `world`, as triangle-list vertices in the
    // decal's local space (UVs across the box). Returns the triangle count.
    size_t BuildFromTriangles(const std::vector<Triangle>& triangles,
        const glm::mat4& world, std::vector<Mesh::Vertex>& vertices) const;
    // The scene's triangles in this decal's box (meshes and terrain).
    // `incomplete`: some terrain under the box is not loaded yet.
    void CollectTriangles(std::vector<Triangle>& triangles, bool& incomplete) const;
    // Calls `visit` for each drawn copy of a mesh object's geometry: the
    // object itself, its instances, or its instance blocks' placements whose
    // world box passes `worldBoxTest` (null: all). `source` is the geometry
    // (the instance source for instanced meshes); only its vertices
    // [firstVertex, firstVertex + vertexCount) belong to the copy.
    using PlacementVisitor = std::function<void(const glm::mat4& world, const Mesh& source,
        size_t firstVertex, size_t vertexCount)>;
    static void ForEachPlacement(const Engine::Core::Object& object, const Mesh& mesh,
        const std::function<bool(const glm::vec3&, const glm::vec3&)>& worldBoxTest,
        const PlacementVisitor& visit);
    // Objects a decal never paints on: other decals' generated meshes, grass
    // blades, terrain chunk meshes (terrain is read from its heights).
    static bool IsPaintable(const Engine::Core::Object& object, const Mesh& mesh);

    void PrepareGeometry(IGraphicsProvider* provider);
    void OnDestroy() override;
    bool DrawProperties(Engine::Core::IInspectorUi& ui) override;
    std::vector<Action> GetActions() override;
    const std::string& GetBuildMessage() const { return m_message; }
private:
    uint64_t m_signature = 0;
    uint64_t m_outputId = 0;
    IGraphicsProvider* m_provider = nullptr;
    std::string m_message;
    double m_retryAt = 0.0;   // an incomplete build is retried (terrain or buildings still streaming in)
    int m_retries = 0;
};
}
