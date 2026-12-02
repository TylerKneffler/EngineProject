#pragma once
#include "Core/Components/Mesh/Mesh.h"
#include <cstdint>
#include <array>
#include <utility>
#include <vector>

namespace Engine::Editor
{
struct MeshEditGeometry
{
    using Vertex = Engine::Components::Mesh::Vertex;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;

    static MeshEditGeometry FromMesh(const Engine::Components::Mesh& mesh);
    uint32_t FaceCount() const { return static_cast<uint32_t>(indices.size() / 3); }
    uint32_t EdgeCount() const;
    std::vector<std::pair<uint32_t, uint32_t>> EdgeList() const;
    static std::vector<std::pair<uint32_t, uint32_t>> EdgeListFromIndices(
        const std::vector<uint32_t>& indices);
    std::pair<uint32_t, uint32_t> EdgeAt(uint32_t edge) const;
    std::vector<uint32_t> SelectionVertices(int mode,
        const std::vector<uint32_t>& selected) const;
    // Soft selection (proportional editing) and symmetry for transforms:
    // vertices within `radius` of the selection follow it by a falloff of
    // their distance (0 smooth, 1 sphere, 2 linear, 3 sharp); with a symmetry
    // axis (0 x, 1 y, 2 z through the mesh origin) each moved vertex's mirror
    // image moves mirrored.
    struct SoftSelection
    {
        float radius = 0.f;
        int falloff = 0;
        int symmetryAxis = -1;
    };
    // The vertices a transform moves and their weights (1: selected).
    std::vector<std::pair<uint32_t, float>> SoftWeights(int mode,
        const std::vector<uint32_t>& selected, const SoftSelection& soft) const;
    bool TransformSelection(int mode, const std::vector<uint32_t>& selected,
        const std::array<float, 3>& translation,
        const std::array<float, 3>& rotation,
        const std::array<float, 3>& scale, int pivotMode,
        const std::array<float, 3>& customPivot, float snapStep,
        float rotationSnap = 0.f, float scaleSnap = 0.f,
        const SoftSelection* soft = nullptr);
    bool ExtrudeFace(uint32_t face, float distance);
    bool InsetFace(uint32_t face, float amount);
    bool SplitEdge(uint32_t edge);
    bool DeleteFace(uint32_t face);
    bool DeleteSelection(int mode, const std::vector<uint32_t>& selected);
    bool DuplicateFaces(const std::vector<uint32_t>& faces,
        const std::array<float, 3>& offset);
    bool WeldVertices(const std::vector<uint32_t>& selected);
    bool FillBoundary(const std::vector<uint32_t>& selectedEdges);
    bool BridgeBoundaries(const std::vector<uint32_t>& selectedEdges);
    bool BevelEdge(uint32_t edge, float width);
    bool LoopCut(uint32_t edge);

    // Modeling tools, phase 3 (.md/todo.md "Editor modeling tools"). Vertices
    // that share a position (seams: a cube corner is three vertices) are
    // treated as one point: they move together and cuts place identical
    // points on both sides of a seam, so no crack opens.
    //
    // Splits each face in four at its edge midpoints; a neighbour sharing a
    // split edge is split too (in two or three), so no T-junction is left.
    bool Subdivide(const std::vector<uint32_t>& faces);
    // Cuts the faces (all, or only `faces`) along the plane through `point`
    // with `normal`. keep: 0 both sides, 1 the side the normal points to, 2
    // the other (only for a whole-mesh cut); fill caps the cut's loops (flat
    // faces facing the removed side, planar uvs).
    bool Bisect(const std::array<float, 3>& point, const std::array<float, 3>& normal,
        int keep, bool fill, const std::vector<uint32_t>* faces = nullptr);
    // Removes vertices and fills the ring of faces around each (interior
    // vertices of a roughly flat neighbourhood).
    bool DissolveVertices(const std::vector<uint32_t>& selected);
    // Removes edges, merging the faces on either side into one polygon
    // (re-triangulated), and drops the vertices left in a straight line.
    bool DissolveEdges(const std::vector<uint32_t>& selectedEdges);
    // Copies faces mirrored across the plane through `pivot` across `axis`
    // (0 x, 1 y, 2 z); weldSeam joins the copies' vertices that lie on the
    // plane to the originals.
    bool MirrorFaces(const std::vector<uint32_t>& faces, int axis,
        const std::array<float, 3>& pivot, bool weldSeam);
    // Laplacian smoothing of the selection, `iterations` steps of `strength`
    // (0..1) toward the neighbours' average; relax keeps only the part along
    // the surface (evens the spacing, keeps the shape); keepBoundary leaves
    // open edges where they are.
    bool Smooth(int mode, const std::vector<uint32_t>& selected, float strength,
        int iterations, bool relax, bool keepBoundary);
};
}
