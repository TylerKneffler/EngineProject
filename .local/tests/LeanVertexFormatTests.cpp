// Lean static vertex format (todo.md "Engine"): static meshes whose skin,
// SDEF and extra UV channels are zero upload Model::SurfaceVertex (72 bytes)
// instead of the 264-byte AnimationVertex; any write turns them back to full.
#include "Core/Components/Mesh/Mesh.h"
#include "Core/Rendering/Instancing/SharedMeshBuffers.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using Engine::Components::Mesh;
using Engine::Model::SurfaceVertex;
using namespace Engine::Graphics;

static int failures = 0;
static void check(bool condition, const char* what)
{
    if (!condition) { std::printf("FAIL: %s\n", what); ++failures; }
}

class Buffer final : public IGraphicsBuffer
{
public:
    Usage usage;
    AccessMode access;
    std::vector<unsigned char> bytes;
    Buffer(Usage u, AccessMode a, uint64_t size, const void* data) : usage(u), access(a), bytes(size)
    { if (data) std::memcpy(bytes.data(), data, size); }
    Usage GetUsage() const override { return usage; }
    AccessMode GetAccessMode() const override { return access; }
    uint64_t GetSize() const override { return bytes.size(); }
    void* Map() override { return bytes.data(); }
    void Unmap() override {}
    void* GetNativeHandle() const override { return nullptr; }
};
class Factory final : public IGraphicsBufferFactory
{
public:
    std::unique_ptr<IGraphicsBuffer> CreateBuffer(IGraphicsBuffer::Usage usage,
        IGraphicsBuffer::AccessMode access, uint64_t size, const void* data, uint32_t = 0) override
    { return std::make_unique<Buffer>(usage, access, size, data); }
};

static std::vector<Mesh::Vertex> Quad(float seed)
{
    std::vector<Mesh::Vertex> vertices(4);
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        auto& v = vertices[i];
        v.pos[0] = float(i & 1) + seed; v.pos[1] = float(i >> 1); v.pos[2] = seed;
        v.normal[2] = 1.f;
        v.uv[0] = float(i & 1); v.uv[1] = float(i >> 1);
        v.tangent[0] = 1.f; v.tangent[3] = 1.f;
        v.uv1[0] = .25f * float(i); v.uv1[1] = seed;
        v.color[1] = .5f;
        // Importers repeat uv and uv1 in the first two UV channels' xy.
        v.uvChannels[0][0] = v.uv[0]; v.uvChannels[0][1] = v.uv[1];
        v.uvChannels[1][0] = v.uv1[0]; v.uvChannels[1][1] = v.uv1[1];
    }
    return vertices;
}
static const std::vector<uint32_t> QuadIndices{0, 1, 2, 2, 1, 3};

static bool SurfaceBytesMatch(const unsigned char* bytes, const std::vector<Mesh::Vertex>& vertices)
{
    for (size_t i = 0; i < vertices.size(); ++i)
        if (std::memcmp(bytes + i * sizeof(SurfaceVertex), &vertices[i], sizeof(SurfaceVertex)) != 0)
            return false;
    return true;
}

int main()
{
    static_assert(sizeof(SurfaceVertex) == 72, "lean layout: Object.hlsl VSSurfaceMain inputs");

    // Eligibility: only fields VSSurfaceMain passes as zero may be anything else
    // when VSMain does not read them.
    {
        const auto quad = Quad(0.f);
        check(Mesh::SurfaceFormatEligible(quad), "a plain static quad is eligible");
        auto skinned = quad; skinned[2].weights0[0] = 1.f;
        check(!Mesh::SurfaceFormatEligible(skinned), "skin weights keep the full format");
        auto joints = quad; joints[1].joints1[3] = 2.f;
        check(!Mesh::SurfaceFormatEligible(joints), "joint indices keep the full format");
        auto geomorph = quad; geomorph[0].uvChannels[3][3] = 12.f;
        check(!Mesh::SurfaceFormatEligible(geomorph), "a volume geomorph (uvChannels3.w) keeps the full format");
        auto pmxUv = quad; pmxUv[3].uvChannels[1][2] = .5f;
        check(!Mesh::SurfaceFormatEligible(pmxUv), "uvChannels1.z (read by VSMain) keeps the full format");
        auto extra = quad; extra[0].uvChannels[4][0] = .1f;
        check(!Mesh::SurfaceFormatEligible(extra), "an additional UV set keeps the full format");
        auto sdef = quad; sdef[0].sdefCenterAndMode[3] = 3.f;
        check(!Mesh::SurfaceFormatEligible(sdef), "SDEF keeps the full format");
        check(!Mesh::SurfaceFormatEligible({}), "an empty mesh is not eligible");
    }

    // PrepareGpuVertices: the first 72 bytes of each vertex, flagged.
    {
        const auto quad = Quad(1.f);
        bool surface = false;
        const auto bytes = Mesh::PrepareGpuVertices(quad, true, surface);
        check(surface && bytes.surfaceFormat, "prepared bytes are surface format");
        check(bytes.bytes.size() == quad.size() * sizeof(SurfaceVertex), "prepared size is 72 bytes a vertex");
        check(SurfaceBytesMatch(bytes.bytes.data(), quad), "prepared bytes are each vertex's SurfaceVertex");
        const auto full = Mesh::PrepareGpuVertices(quad, false, surface);
        check(!surface && !full.surfaceFormat && full.bytes.size() == quad.size() * sizeof(Mesh::Vertex),
            "allowSurface=false keeps full bytes");
    }

    Factory factory;
    // CreateBuffer uploads the lean format; a write turns the mesh back to full.
    {
        const auto quad = Quad(2.f);
        Mesh mesh;
        check(mesh.SetIndexedGeometry(quad, QuadIndices), "indexed geometry");
        mesh.CreateBuffer(&factory);
        check(mesh.IsReady() && mesh.UsesSurfaceVertexFormat(), "static mesh uses the surface format");
        check(mesh.GetGpuVertexFormat() == Engine::Model::GpuVertexFormat::Surface, "GetGpuVertexFormat");
        check(mesh.GetVertexStride() == sizeof(SurfaceVertex), "stride is 72");
        auto* buffer = mesh.GetGraphicsBuffer();
        check(buffer && buffer->GetSize() == quad.size() * sizeof(SurfaceVertex), "GPU buffer is 72 bytes a vertex");
        check(buffer && SurfaceBytesMatch(static_cast<const unsigned char*>(buffer->Map()), quad),
            "GPU buffer holds the SurfaceVertex bytes");
        check(mesh.GetVertices().size() == quad.size() &&
            std::memcmp(mesh.GetVertices().data(), quad.data(), quad.size() * sizeof(Mesh::Vertex)) == 0,
            "CPU vertices stay full");

        // A second mesh with the same vertices shares the lean buffer.
        Mesh twin;
        check(twin.SetIndexedGeometry(quad, QuadIndices), "twin geometry");
        twin.CreateBuffer(&factory);
        check(twin.GetGraphicsBuffer() == buffer && twin.UsesSurfaceVertexFormat(), "content sharing keeps the format");

        auto moved = quad;
        moved[0].pos[1] = -3.f;
        check(mesh.UpdateAuthoredVertices(moved), "authored vertex update");
        check(!mesh.UsesSurfaceVertexFormat() && mesh.GetVertexStride() == sizeof(Mesh::Vertex),
            "an authored write turns the mesh back to full");
        buffer = mesh.GetGraphicsBuffer();
        check(buffer && buffer->GetSize() == moved.size() * sizeof(Mesh::Vertex) &&
            std::memcmp(buffer->Map(), moved.data(), moved.size() * sizeof(Mesh::Vertex)) == 0,
            "the full buffer holds the written vertices");
        check(twin.UsesSurfaceVertexFormat() && twin.GetGraphicsBuffer()->GetSize() == quad.size() * sizeof(SurfaceVertex) &&
            SurfaceBytesMatch(static_cast<const unsigned char*>(twin.GetGraphicsBuffer()->Map()), quad),
            "the shared lean buffer is left as it was");

        auto range = quad;
        Mesh partial;
        check(partial.SetIndexedGeometry(quad, QuadIndices), "partial geometry");
        partial.CreateBuffer(&factory);
        range[1].pos[2] = 7.f;
        check(partial.UpdateIndexedVertexRange(1, {range[1]}), "range update");
        check(!partial.UsesSurfaceVertexFormat() &&
            partial.GetGraphicsBuffer()->GetSize() == quad.size() * sizeof(Mesh::Vertex) &&
            std::memcmp(partial.GetGraphicsBuffer()->Map(), range.data(), range.size() * sizeof(Mesh::Vertex)) == 0,
            "a range write turns the mesh back to full with every vertex");

        Mesh deformed;
        check(deformed.SetAuthoredVertices({quad[0], quad[1], quad[2]}), "deformed geometry");
        deformed.CreateBuffer(&factory);
        check(deformed.UsesSurfaceVertexFormat(), "a triangle list is lean too");
        auto bent = std::vector<Mesh::Vertex>{quad[0], quad[1], quad[2]};
        bent[2].pos[0] = 9.f;
        check(deformed.SetDeformedVertices(bent), "deformation");
        check(!deformed.UsesSurfaceVertexFormat() &&
            deformed.GetGraphicsBuffer()->GetSize() == bent.size() * sizeof(Mesh::Vertex) &&
            std::memcmp(deformed.GetGraphicsBuffer()->Map(), bent.data(), bent.size() * sizeof(Mesh::Vertex)) == 0,
            "deformation turns the mesh back to full");
    }

    // Skinned meshes stay full.
    {
        auto quad = Quad(3.f);
        for (auto& v : quad) v.weights0[0] = 1.f;
        Mesh mesh;
        check(mesh.SetIndexedGeometry(quad, QuadIndices), "skinned geometry");
        mesh.CreateBuffer(&factory);
        check(!mesh.UsesSurfaceVertexFormat() && mesh.GetVertexStride() == sizeof(Mesh::Vertex) &&
            mesh.GetGraphicsBuffer()->GetSize() == quad.size() * sizeof(Mesh::Vertex), "skinned mesh stays full");
    }

    // Prepared (worker) bytes: CreateBuffer and InstallPreparedStaticVertexBuffer keep their format.
    {
        const auto quad = Quad(4.f);
        Mesh mesh;
        check(mesh.SetIndexedGeometry(quad, QuadIndices), "prepared geometry");
        bool surface = false;
        auto prepared = Mesh::PrepareGpuVertices(mesh.GetVertices(), true, surface);
        mesh.CreateBuffer(&factory, &prepared);
        check(mesh.UsesSurfaceVertexFormat() &&
            mesh.GetGraphicsBuffer()->GetSize() == quad.size() * sizeof(SurfaceVertex) &&
            SurfaceBytesMatch(static_cast<const unsigned char*>(mesh.GetGraphicsBuffer()->Map()), quad),
            "CreateBuffer with prepared surface bytes");

        Mesh installed;
        check(installed.SetIndexedGeometry(quad, QuadIndices), "installed geometry");
        auto bytes = Mesh::PrepareGpuVertices(installed.GetVertices(), true, surface);
        auto buffer = Engine::Rendering::AcquireMeshBuffer(&factory, IGraphicsBuffer::Usage::VertexBuffer,
            bytes.bytes.data(), bytes.bytes.size(), sizeof(SurfaceVertex), &bytes);
        installed.InstallPreparedStaticVertexBuffer(std::move(buffer), &factory, nullptr, bytes.surfaceFormat);
        check(installed.IsReady() && installed.UsesSurfaceVertexFormat() &&
            installed.GetVertexStride() == sizeof(SurfaceVertex), "installed prepared surface buffer");

        // Stale prepared surface bytes (vertex count changed) fall back safely.
        Mesh stale;
        check(stale.SetIndexedGeometry(quad, QuadIndices), "stale geometry");
        Engine::Rendering::PreparedMeshBuffer wrong;
        wrong.surfaceFormat = true;
        wrong.bytes.resize(sizeof(SurfaceVertex));
        stale.CreateBuffer(&factory, &wrong);
        check(stale.UsesSurfaceVertexFormat() &&
            stale.GetGraphicsBuffer()->GetSize() == quad.size() * sizeof(SurfaceVertex) &&
            SurfaceBytesMatch(static_cast<const unsigned char*>(stale.GetGraphicsBuffer()->Map()), quad),
            "mismatched prepared bytes are rebuilt from the vertices");
    }

    // Instanced meshes report their source's format; geometry exchange swaps it.
    {
        const auto quad = Quad(5.f);
        auto source = std::make_shared<Mesh>();
        check(source->SetIndexedGeometry(quad, QuadIndices), "source geometry");
        source->CreateBuffer(&factory);
        auto instances = std::make_shared<Mesh::InstanceData>();
        instances->transforms.resize(1);
        Mesh batch;
        batch.SetInstancedGeometry(source, instances, {{0, 6, 0, 1}}, {0, 0, 0}, {1, 1, 0});
        check(batch.UsesSurfaceVertexFormat() && batch.GetVertexStride() == sizeof(SurfaceVertex),
            "an instanced mesh uses its source's format");

        auto skinnedQuad = quad;
        for (auto& v : skinnedQuad) v.weights1[2] = .5f;
        Mesh full;
        check(full.SetIndexedGeometry(skinnedQuad, QuadIndices), "full geometry");
        full.CreateBuffer(&factory);
        Mesh lean;
        check(lean.SetIndexedGeometry(quad, QuadIndices), "lean geometry");
        lean.CreateBuffer(&factory);
        check(lean.ExchangeStaticGeometry(full), "exchange");
        check(!lean.UsesSurfaceVertexFormat() && full.UsesSurfaceVertexFormat(), "exchange swaps the format");
    }

    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("LeanVertexFormatTests: all passed\n");
    return 0;
}
