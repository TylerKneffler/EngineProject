#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Engine::Serialization { class JsonValue; }
namespace Engine::Model
{
class BoneRigSurface;
// A character's own rig, as the program it was made in has it: bones with
// constraints and drivers, custom properties, and what its controls look like.
// Read from the .controlrig file that tools/blender/export_control_rig.py writes
// beside the model. BoneRigPose moves it. Matrices are in the armature's space.
struct BoneRig
{
    enum class InheritScale { Full, FixShear, Aligned, Average, None, NoneLegacy };
    enum class RotationMode { Quaternion, XYZ, XZY, YXZ, YZX, ZXY, ZYX, AxisAngle };
    // How a driver or a Transformation constraint reads a rotation. Twist: about that axis, the others say how it is aimed.
    enum class RotationRead { Angles, Quaternion, TwistX, TwistY, TwistZ };
    enum class Space { World, Local, LocalWithParent, LocalOwner, Custom };
    enum class ConstraintType
    {
        CopyLocation, CopyRotation, CopyScale, CopyTransforms, LimitLocation, LimitRotation, LimitScale, LimitDistance,
        DampedTrack, TrackTo, StretchTo, Armature, InverseKinematics, ChildOf, MaintainVolume, LockedTrack, Transformation, Action, Floor, Shrinkwrap, Count
    };
    enum class Mix { Replace, Add, Offset, Before, After, BeforeFull, AfterFull, BeforeSplit, AfterSplit };
    enum class DistanceLimit { Inside, Outside, OnSurface };
    // Shrinkwrap: how the place on the surface is found, and where the bone goes from there.
    enum class Wrap { NearestSurface, NearestVertex, Project, TargetProject };
    enum class WrapMode { OnSurface, Inside, Outside, OutsideSurface, AboveSurface };
    enum class Volume { XZ, X, Z, None };
    enum class VolumeMode { Strict, Uniform, SingleAxis };
    enum class StretchAxis { X, Z, SwingY };
    struct Constraint
    {
        std::string name;
        ConstraintType type = ConstraintType::CopyLocation;
        double influence = 1.;
        bool mute = false;
        Space ownerSpace = Space::World, targetSpace = Space::World;
        int spaceBone = -1;                 // of Space::Custom; -1 is the armature
        int target = -1;                    // a bone, or -1: the armature
        double headTail = 0.;
        bool onCurve = false;               // headTail follows how a bending target bends
        // Which axes; limits: which have a minimum, and a maximum below.
        bool use[3] { true, true, true }, useMaximum[3] {}, invert[3] {};
        glm::dvec3 minimum { 0. }, maximum { 0. };
        Mix mix = Mix::Replace;
        int eulerOrder = -1;                // RotationMode, or -1: the bone's own
        bool offset = false, uniform = false, additive = false;
        double power = 1.;
        double distance = 0.;               // Limit Distance; Floor: from the target, along trackAxis; Shrinkwrap: from the surface
        bool turnsWithTarget = false;       // Floor: its axis is the target's
        DistanceLimit limit = DistanceLimit::Inside;
        bool targetUp = false;              // Track To: up is the target's Z axis, not the armature's
        int trackAxis = 1, upAxis = 2;      // 0..2, 3..5 the other way; Locked Track: upAxis is the one it turns about
        // Stretch To: how it gets thinner when it gets longer. A limit counts when its Use is not 0. All of it can be driven.
        enum Stretch { RestLength, Bulge, UseBulgeMinimum, UseBulgeMaximum, BulgeMinimum, BulgeMaximum, BulgeSmooth, StretchCount };
        std::array<double, StretchCount> stretching { 0., 1., 0., 0., 0., 100., 0. };
        Volume volume = Volume::XZ;
        StretchAxis keepAxis = StretchAxis::SwingY;
        VolumeMode keep = VolumeMode::Strict; // Maintain Volume: trackAxis is the free one, power the volume
        // Armature
        std::vector<std::pair<int, double>> targets; // bone, weight
        bool currentLocation = false, keepVolume = false; // keepVolume: turned between them, not blended straight
        // Inverse kinematics
        int chain = 0, pole = -2, iterations = 500; // pole: -2 is none
        double poleAngle = 0.;
        bool useTail = true, stretch = true, useLocation = true, useRotation = false;
        double weight = 1., turnWeight = 1.; // of the goal's place and of its rotation
        // Child Of
        glm::dmat4 inverse { 1. };
        bool childLocation[3] { true, true, true }, childRotation[3] { true, true, true }, childScale[3] { true, true, true };
        // Transformation: `mapFrom` of the target, from one range to another, moves `mapTo`. Rotations in radians.
        enum class Part { Location, Rotation, Scale } mapFrom = Part::Location, mapTo = Part::Location;
        int mapAxis[3] { 0, 1, 2 };         // which of the target's axes each one follows
        glm::dvec3 fromMinimum { 0. }, fromMaximum { 0. }, toMinimum { 0. }, toMaximum { 0. };
        bool extrapolate = false;
        int fromOrder = -1;                 // of the target's angles
        RotationRead fromRead = RotationRead::Angles;
        // Action: a channel of the target, or a slider, plays what `action` does to the bone. Here trackAxis is
        // the channel's axis, mapFrom its kind and fromMinimum/fromMaximum.x its range.
        int action = -1;
        double firstFrame = 0., lastFrame = 0., slider = 0.;
        bool usesSlider = false;
        // Shrinkwrap. With turnsToSurface its trackAxis points as the surface does.
        int surface = -1;
        Wrap wrap = Wrap::NearestSurface;
        WrapMode wrapMode = WrapMode::OnSurface;
        glm::dvec3 rayAxis { 0., 0., 1. };
        Space raySpace = Space::Local;      // World: the armature
        double rayLimit = 0.;               // 0: none
        bool rayBothWays = false, flipCull = false, turnsToSurface = false;
        int cull = 0;                       // 1: not the surface's front, 2: not its back
    };
    // A bone that bends between its head and its tail ("bendy bone").
    struct Bend
    {
        enum Value { CurveInX, CurveInZ, CurveOutX, CurveOutZ, RollIn, RollOut, EaseIn, EaseOut, ScaleIn, ScaleOut = ScaleIn + 3, Count = ScaleOut + 3 };
        using Values = std::array<double, Count>;
        struct Handle
        {
            // The curve goes through the bone's place, along the bone, or the way the bone has moved.
            enum class Kind { Place, Direction, Moved } kind = Kind::Place;
            int bone = -1;
            bool scale[3] {}, ease = false; // the bone's own scale counts for the curve's
        };
        int segments = 1;                   // 1: it does not bend
        Values rest { 0., 0., 0., 0., 0., 0., 1., 1., 1., 1., 1., 1., 1., 1. };  // as it was made
        Values moved { 0., 0., 0., 0., 0., 0., 0., 0., 1., 1., 1., 1., 1., 1. }; // added, scales multiplied
        Handle handles[2];                  // of its start and of its end
        bool endRollAsStart = false, easeWithScale = false;
    };
    // What a control looks like and what a person may do with it.
    struct Control
    {
        int shape = -1;
        glm::dvec3 size { 1. }, offset { 0. }, turn { 0. }; // turn in degrees
        double unit = 1.;                   // what a driver's size is multiplied by
        int at = -1;                        // drawn at this bone instead of its own
        bool colored = false;
        glm::vec3 color { .3f, .85f, .95f }, selected { 1.f }, active { 1.f };
        bool lockLocation[3] {}, lockRotation[3] {}, lockScale[3] {};
        std::vector<std::string> collections;
        bool hidden = false;
    };
    struct Bone
    {
        std::string name;
        int parent = -1;
        double length = 0.;
        glm::dmat4 rest { 1. };
        bool deform = false, connected = false, inheritRotation = true, localLocation = true;
        InheritScale inheritScale = InheritScale::Full;
        RotationMode rotationMode = RotationMode::Quaternion;
        double ikStretch = 0.;
        glm::dvec3 ikStiffness { 0. };
        bool ikLock[3] {}, ikLimited[3] {};
        glm::dvec3 ikMinimum { 0. }, ikMaximum { 0. }; // radians
        std::vector<Constraint> constraints;
        bool isControl = false;
        bool keyed = false;                 // no shape, but one of the file's clips moves it
        Bend bend;
        int segment = -1;                   // which joint of its parent's curve it is; only the solver moves it
        Control control;
    };
    struct Shape
    {
        std::string name;
        std::vector<std::vector<glm::vec3>> lines;
    };
    // What Action constraints play: how it moves each bone, straight between the keys.
    struct Action
    {
        struct Key { double frame = 0.; glm::dvec3 location { 0. }; glm::dquat rotation { 1., 0., 0., 0. }; glm::dvec3 scale { 1. }; };
        std::string name;
        std::vector<std::pair<int, std::vector<Key>>> bones;
    };
    struct Collection { std::string name, parent; bool visible = true; };
    enum class PropertyKind { Float, Int, Bool };
    struct Property
    {
        int bone = -1;
        std::string name, description;
        PropertyKind kind = PropertyKind::Float;
        double value = 0., minimum = 0., maximum = 1.;
        double lowest = -1e30, highest = 1e30; // where a driver has to stop; the range above is what a slider shows
        std::vector<std::pair<int, std::string>> items; // names of its values
    };

    // ---- Drivers: values worked out from properties and bones. ----
    enum class Channel { Location, Rotation, Scale }; // Rotation: angles, or w x y z
    struct Variable
    {
        enum class Kind { Property, Channel, Transform, RotationDifference, Distance, Length };
        std::string name;
        Kind kind = Kind::Property;
        int property = -1, bone = -1, other = -1;
        Channel channel = Channel::Location;
        int axis = 0;                       // Transform: 3 is the average scale, or W
        Space space = Space::World, otherSpace = Space::World;
        bool raw = false;                   // Transform: before the constraints
        int order = -1;                     // of angles: RotationMode, -1: the bone's own
        RotationRead read = RotationRead::Angles;
    };
    // Python's arithmetic, comparisons, "a if b else c" and the usual functions.
    struct Expression
    {
        struct Step { int operation = 0; double number = 0.; int argument = 0; };
        std::vector<Step> steps;
        // Empty: understood. Otherwise what was not.
        static std::string Parse(const std::string& text, const std::vector<Variable>& variables, Expression& out);
        double Evaluate(const std::vector<double>& variables) const;
    };
    struct Driver
    {
        enum class Kind { Sum, Average, Minimum, Maximum, Scripted };
        enum class Target { Influence, Mute, Enabled, Weight, Channel, Property, Hidden, Collection, Bend, BendRest, PoleAngle, ShapeSize, Slider, Range, Stretch, LimitDistance, ChainStretch };
        Kind kind = Kind::Sum;
        Target target = Target::Influence;
        int bone = -1, constraint = -1, index = 0, property = -1;
        Channel channel = Channel::Location;
        std::string collection;
        std::vector<Variable> variables;
        std::string text;
        Expression expression;
        std::vector<double> polynomial;     // of the result; or keys, straight between them
        std::vector<glm::dvec2> keys;
        bool extend = false;                // past the first and last key
        bool cycle = false;                 // the keys over and over
        double minimum = -1e300, maximum = 1e300; // of the result
    };

    std::string source, armature;
    std::vector<Bone> bones;
    std::vector<Shape> shapes;
    std::vector<Action> actions;
    std::vector<std::shared_ptr<const BoneRigSurface>> surfaces;
    std::vector<Collection> collections;
    std::vector<Property> properties;
    std::vector<Driver> drivers;
    std::vector<std::string> notes;         // what the file or the engine leaves out

    // The order in which everything is worked out: what something needs comes before it.
    struct Step { enum class Kind { Bone, Driver, Chain, Bend } kind = Kind::Bone; int index = 0; };
    struct Chain { int tip = -1; std::vector<int> bones; }; // from the root to the tip
    std::vector<Step> order;
    std::vector<Chain> chains;

    int FindBone(const std::string& name) const;
    int FindProperty(int bone, const std::string& name) const;
    // Null with the reason in error.
    static std::shared_ptr<const BoneRig> Read(const Engine::Serialization::JsonValue& file, std::string& error);
    // One copy for all that use the file; read again when it has changed.
    static std::shared_ptr<const BoneRig> Load(const std::string& path, std::string& error);
};
}
