#pragma once
#include <glm/glm.hpp>
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace Engine::Serialization { class JsonValue; }
namespace Engine::Model
{
// The mesh that Shrinkwrap constraints of a character's own rig put bones on. It stands still in the
// armature, follows one bone, or is moved by several as skin is. Places are in the mesh's own space.
class BoneRigSurface
{
public:
    // What one bone makes of a vertex: the places of all of them, moved, add up to where it is. So
    // it holds also when a subdivision comes after the armature.
    struct Mover { int bone = -1, joint = -1; }; // a bone, or a joint of one that bends; no bone: it stands still
    struct Part { int vertex = 0, mover = 0; glm::dvec3 place { 0. }; double weight = 0.; };
    struct Triangle { std::array<int, 3> corners {}; int face = 0; std::array<bool, 3> open {}; }; // open: that no other face is beside
    struct Box { glm::dvec3 low { 0. }, high { 0. }; };
    // The mesh as it is at one moment.
    struct Shape
    {
        std::vector<glm::dvec3> vertices, vertexNormals, faceNormals, fanNormals;
        std::vector<glm::dvec3> rims;       // for each vertex on an open edge: along the edge
        std::vector<Triangle> triangles;    // a quad that folds is cut along its other diagonal
        std::vector<Box> boxes;             // for each branch of the tree
    };
    struct Hit
    {
        int triangle = -1;                  // or the vertex, of NearestVertex
        double distance = 0.;
        glm::dvec3 place { 0. }, normal { 0. };
        explicit operator bool() const { return triangle >= 0; }
    };

    std::string name;
    int bone = -1;                          // that carries all of it; -1: the armature
    glm::dmat4 place { 1. };                // in that bone, or in the armature
    std::vector<Part> parts;                // empty: it keeps its shape
    Shape rest;

    static std::shared_ptr<const BoneRigSurface> Read(const Engine::Serialization::JsonValue& file, int bones, std::string& error);
    const std::vector<Mover>& Movers() const { return m_movers; }
    // `moves`: for each of Movers(), what it does to the mesh, in the mesh's space.
    void Move(const std::vector<glm::dmat4>& moves, Shape& shape) const;

    Hit Nearest(const Shape& shape, const glm::dvec3& point) const;
    Hit NearestVertex(const Shape& shape, const glm::dvec3& point) const;
    // Where the smooth surface points at a place, which slides over edges without a jump. Else the nearest.
    Hit Facing(const Shape& shape, const glm::dvec3& point) const;
    Hit Along(const Shape& shape, const glm::dvec3& from, const glm::dvec3& direction, double limit) const;
    // Between the corners, or the face's where it is flat.
    glm::dvec3 Normal(const Shape& shape, const Hit& hit) const;

private:
    struct Branch { int first = 0, count = 0, right = 0; }; // no count: the left one comes next
    void Finish(Shape& shape) const;
    void Divide(int first, int count, const std::vector<glm::dvec3>& middles);
    template<typename Look> void Search(const Shape& shape, const glm::dvec3& point, const double& most, const Look& look) const;
    void FacingEdge(const Shape& shape, const glm::dvec3& point, int index, int a, int b, Hit& best) const;

    std::vector<std::vector<int>> m_faces;
    std::vector<int> m_faceOf;              // for each corner
    std::vector<char> m_flat;               // for each face
    struct Quad { int face = 0; std::array<int, 2> triangles {}; };
    std::vector<Quad> m_quads;
    std::vector<char> m_openAfter;          // for each corner: the edge to the next one
    // Corners around a vertex that share a normal, because hard edges part them from the others or because it was made by
    // hand: that one leans from what the faces give, measured against the angles of the edges.
    struct Fan { int vertex = 0; bool ring = false; double lean = 0., around = 0.; std::vector<std::array<int, 3>> corners; }; // which; the vertices after and before
    glm::dvec3 FanNormal(const Fan& fan, const Shape& shape, const std::vector<double>& angles) const;
    std::vector<Fan> m_fans;                // none: the vertices' normals do
    std::vector<int> m_firstCorner, m_fanOf; // for each face; for each corner
    bool m_customNormals = false;
    std::vector<std::array<int, 2>> m_openEdges;
    std::vector<Mover> m_movers;
    std::vector<int> m_order;               // triangles as the tree has them
    std::vector<Branch> m_tree;
};
}
