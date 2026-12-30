#include "Core/Model/Animation/BoneRigMath.h"
#include "Core/Model/Animation/BoneRigPose.h"
#include <limits>

// The Shrinkwrap constraint: puts a bone on a mesh. Follows what Blender does, also in which space each distance is
// measured: in the bone's own along a ray, in the mesh's otherwise.
namespace Engine::Model
{
using namespace BoneRigMath;
namespace
{
using Mode = BoneRig::WrapMode;

// From a place on the surface, along the line to where the bone was. side: 0 keeps the one it is on.
dvec3 Beside(const dvec3& point, const BoneRigSurface::Hit& hit, double distance, double side, bool always)
{
    dvec3 away = point - hit.place;
    const double is = glm::length(away);
    if (is < 1.2e-7) return always || distance > 0. ? hit.place + hit.normal * (distance * side) : hit.place;
    const double toward = glm::dot(away, hit.normal), on = toward < 0. ? -1. : 1.;
    if (side == 0.) side = on;
    if (!always && on * is * side >= distance) return point;
    away *= on / is;
    // Close to the surface that line says little: the surface's own direction takes over.
    const double close = (std::abs(distance) + std::abs(hit.place.x) + std::abs(hit.place.y) + std::abs(hit.place.z)) * 1e-4;
    if (is < close) away = glm::mix(hit.normal, away, is / close);
    return hit.place + away * (distance * side);
}
dvec3 Placed(Mode mode, const dvec3& point, const BoneRigSurface::Hit& hit, const dvec3& smooth, double distance)
{
    switch (mode)
    {
    case Mode::Inside: return Beside(point, hit, distance, -1., false);
    case Mode::Outside: return Beside(point, hit, distance, 1., false);
    case Mode::OutsideSurface: return distance == 0. ? hit.place : Beside(point, hit, distance, 1., true);
    case Mode::AboveSurface: return hit.place + smooth * distance;
    default: return distance == 0. ? hit.place : Beside(point, hit, distance, 0., true);
    }
}
}

const BoneRigSurface::Shape& BoneRigPose::Shaped(int index)
{
    const auto& surface = *m_rig->surfaces[index];
    if (surface.parts.empty()) return surface.rest;
    auto& now = m_surfaces[index];
    if (now.ready) return now.shape;
    now.ready = true;
    const dmat4 place = surface.bone < 0 ? surface.place : m_pose[surface.bone] * surface.place, back = glm::affineInverse(place);
    m_surfaceMoves.clear();
    for (const auto& [bone, joint] : surface.Movers())
        m_surfaceMoves.push_back(bone < 0 ? dmat4(1.) :
            back * (joint < 0 ? m_pose[bone] * glm::affineInverse(m_rig->bones[bone].rest) : SegmentMove(bone, joint)) * place);
    surface.Move(m_surfaceMoves, now.shape);
    return now.shape;
}

dmat4 BoneRigPose::Wrapped(int bone, const BoneRig::Constraint& c, double distance, const dmat4& own)
{
    const auto& surface = *m_rig->surfaces[c.surface];
    const auto& shape = Shaped(c.surface);
    const dmat4 place = surface.bone < 0 ? surface.place : m_pose[surface.bone] * surface.place;
    const dmat4 toMesh = glm::affineInverse(place) * own;
    const auto faces = [&](const dvec3& normal) { return Normalized(glm::transpose(dmat3(toMesh)) * normal); }; // as the bone sees it
    dvec3 to(0.), smooth(0.);
    if (c.wrap == BoneRig::Wrap::Project)
    {
        dvec3 axis = c.rayAxis;
        if (c.raySpace != BoneRig::Space::Local)
        {
            dmat3 space(Apply(ParentOf(bone), dmat4(1.)));
            if (c.raySpace == BoneRig::Space::LocalWithParent) space = glm::inverse(dmat3(m_rig->bones[bone].rest)) * space;
            axis = glm::inverse(space) * axis;
        }
        axis = Normalized(axis);
        if (axis == dvec3(0.)) return own;
        BoneRigSurface::Hit found;
        found.distance = c.rayLimit > 0. ? c.rayLimit : std::numeric_limits<double>::max();
        for (int way = 0; way < (c.rayBothWays ? 2 : 1); ++way)
        {
            const dvec3 along = way ? -axis : axis;
            auto hit = surface.Along(shape, Place(toMesh), Normalized(dmat3(toMesh) * along), found.distance);
            if (!hit) continue;
            const double facing = glm::dot(along, faces(hit.normal));
            const int cull = way && c.flipCull && c.cull ? 3 - c.cull : c.cull;
            if ((cull == 1 && facing <= 0.) || (cull == 2 && facing >= 0.)) continue;
            found = hit;
        }
        if (!found) return own;
        if (c.turnsToSurface || c.wrapMode == Mode::AboveSurface) smooth = faces(surface.Normal(shape, found));
        found.normal = faces(found.normal);
        found.place = dvec3(glm::affineInverse(toMesh) * glm::dvec4(found.place, 1.));
        to = Placed(c.wrapMode, dvec3(0.), found, smooth, distance);
    }
    else
    {
        const dvec3 point = Place(toMesh);
        const auto found = c.wrap == BoneRig::Wrap::NearestVertex ? surface.NearestVertex(shape, point) :
            c.wrap == BoneRig::Wrap::TargetProject ? surface.Facing(shape, point) : surface.Nearest(shape, point);
        if (!found) return own;
        if (c.wrap == BoneRig::Wrap::NearestVertex)
            to = found.distance == 0. ? point : glm::mix(point, found.place, (found.distance - distance) / found.distance);
        else
        {
            smooth = c.turnsToSurface || c.wrapMode == Mode::AboveSurface ? surface.Normal(shape, found) : dvec3(0.);
            to = Placed(c.wrapMode, point, found, smooth, distance);
            smooth = faces(smooth);
        }
        to = dvec3(glm::affineInverse(toMesh) * glm::dvec4(to, 1.));
    }
    const dvec3 at = dvec3(own * glm::dvec4(to, 1.));
    const bool turns = c.turnsToSurface && c.wrap != BoneRig::Wrap::NearestVertex;
    return Compose(turns ? Point(dmat3(own), c.trackAxis, dmat3(own) * smooth) : dmat3(own), at);
}
}
