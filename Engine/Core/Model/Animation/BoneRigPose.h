#pragma once
#include "Core/Model/Animation/BoneRig.h"
#include "Core/Model/Animation/BoneRigSurface.h"

namespace Engine::Model
{
// One character's pose of a BoneRig: what its bones were moved by, and where that
// puts all of them. Follows Blender's evaluation, so the same numbers give the same pose.
class BoneRigPose
{
public:
    // A bone moved from its rest, in its own axes.
    struct Moved
    {
        glm::dvec3 location { 0. };
        glm::dquat rotation { 1., 0., 0., 0. };
        glm::dvec3 scale { 1. };
    };
    explicit BoneRigPose(std::shared_ptr<const BoneRig> rig);
    const BoneRig& Rig() const { return *m_rig; }
    const std::shared_ptr<const BoneRig>& SharedRig() const { return m_rig; }

    std::vector<Moved> moved;               // one for each bone
    std::vector<double> properties;         // one for each property
    void Evaluate();

    const glm::dmat4& Matrix(int bone) const { return m_pose[bone]; }
    // Of a bending bone, in its space: one more than it has segments. After Evaluate.
    const std::vector<glm::dmat4>& Segments(int bone) const { return m_segments[bone]; }
    // Where the bone would be without its own constraints.
    glm::dmat4 Unconstrained(int bone) const;
    // What moves the bone to a place, constraints aside. After Evaluate.
    Moved MoveTo(int bone, const glm::dmat4& matrix) const;
    // By a driver or in the file.
    bool IsHidden(int bone) const { return m_hidden[bone]; }
    // Of the control's shape: the file's, or what drivers make of it. At nothing it is not shown.
    const glm::dvec3& ShapeSize(int bone) const { return m_shapeSizes[bone]; }
    // A driver sets it: moving it by hand does nothing.
    bool IsDriven(int bone, BoneRig::Channel channel) const;

private:
    struct Parent { glm::dmat3 turn { 1. }, shift { 1. }; glm::dvec3 place { 0. }, after { 1. }; };
    Parent ParentOf(int bone) const;
    static glm::dmat4 Apply(const Parent& parent, const glm::dmat4& own);
    static glm::dmat4 Undo(const Parent& parent, const glm::dmat4& pose);
    glm::dmat4 ToSpace(const glm::dmat4& matrix, int bone, BoneRig::Space space, const BoneRig::Constraint& constraint, int owner) const;
    glm::dmat4 FromSpace(const glm::dmat4& matrix, int bone, BoneRig::Space space, const BoneRig::Constraint& constraint) const;
    glm::dmat4 Target(const BoneRig::Constraint& constraint, int owner) const;
    void Constrain(int bone, size_t index);
    // BoneRigWrap.cpp
    glm::dmat4 Wrapped(int bone, const BoneRig::Constraint& constraint, double distance, const glm::dmat4& own);
    const BoneRigSurface::Shape& Shaped(int surface);
    void EvaluateBone(int bone);
    void EvaluateDriver(size_t driver);
    void EvaluateChain(const BoneRig::Chain& chain);
    double Value(const BoneRig::Variable& variable) const;
    // BoneRigBend.cpp: the joints of a bending bone's curve, in the bone's space.
    void Curve(int bone, bool rest, std::vector<glm::dmat4>& segments) const;
    void EvaluateBend(int bone);
    glm::dmat4 Played(int bone, const BoneRig::Constraint& constraint, double part) const;
    glm::dmat4 SegmentMove(int bone, int joint) const;
    // What moves skin at a place in the bone's rest: one part, or two between the joints of a curve.
    struct Move { glm::dmat4 matrix, rest; double weight = 1.; };
    int MovesAt(int bone, const glm::dvec3& place, Move (&moves)[2]) const;
    glm::dmat4 OnCurve(int bone, double headTail) const;

    std::shared_ptr<const BoneRig> m_rig;
    std::vector<glm::dmat4> m_pose;
    // While evaluating: with what the drivers set.
    std::vector<Moved> m_moved;
    std::vector<double> m_properties;
    struct State { double influence = 1., poleAngle = 0., slider = 0., distance = 0.; bool mute = false; glm::dvec3 ranges[4] {}; std::array<double, BoneRig::Constraint::StretchCount> stretching {}; std::vector<double> weights; };
    std::vector<std::vector<State>> m_constraints;
    std::vector<double> m_chainStretch;
    std::vector<char> m_hidden;
    std::vector<glm::dvec3> m_shapeSizes;
    std::vector<BoneRig::Bend::Values> m_bends, m_bendRests, m_restOf; // a driver may set the rest too
    void RestSegments(int bone);
    std::vector<std::vector<glm::dmat4>> m_segments, m_fromRestSegments;
    std::vector<double> m_variables;
    // The meshes of Shrinkwrap constraints that bones move, as they are in this evaluation.
    struct Surface { BoneRigSurface::Shape shape; bool ready = false; };
    std::vector<Surface> m_surfaces;
    std::vector<glm::dmat4> m_surfaceMoves;
};
// Blender's angles: "XYZ" turns about X first.
glm::dmat3 AnglesToMatrix(const glm::dvec3& angles, BoneRig::RotationMode order);
// Those nearest to others, of the two sets that give the same rotation.
glm::dvec3 MatrixToAngles(const glm::dmat3& rotation, BoneRig::RotationMode order, const glm::dvec3* closeTo = nullptr);
}
