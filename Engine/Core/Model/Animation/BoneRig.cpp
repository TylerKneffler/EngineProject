#include "Core/Model/Animation/BoneRig.h"
#include "Core/Model/Animation/BoneRigSurface.h"
#include "Core/Serialization/Json.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace Engine::Model
{
namespace
{
using JsonValue = Engine::Serialization::JsonValue;
double Number(const JsonValue& value, double missing) { return value.IsNumber() ? value.AsDouble() : value.IsBool() ? double(value.AsBool()) : missing; }
bool Flag(const JsonValue& value, bool missing) { return value.IsBool() ? value.AsBool() : value.IsNumber() ? value.AsDouble() != 0. : missing; }
std::string Text(const JsonValue& value) { return value.IsString() ? value.AsString() : std::string(); }
glm::dvec3 Vector(const JsonValue& value, const glm::dvec3& missing)
{ return value.ArraySize() >= 3 ? glm::dvec3(value.ArrayAt(0).AsDouble(), value.ArrayAt(1).AsDouble(), value.ArrayAt(2).AsDouble()) : missing; }
void Flags(const JsonValue& value, bool (&flags)[3])
{ for (int axis = 0; axis < 3 && value.ArraySize() >= 3; ++axis) flags[axis] = Flag(value.ArrayAt(axis), false); }
// The three axes and the place: the last row of a matrix is always 0 0 0 1.
glm::dmat4 Matrix(const JsonValue& value)
{
    glm::dmat4 matrix(1.);
    for (int i = 0; i < 12 && value.ArraySize() == 12; ++i) matrix[i / 3][i % 3] = value.ArrayAt(i).AsDouble();
    return matrix;
}
template<class Enum> Enum Named(const std::string& name, std::initializer_list<const char*> names, Enum missing)
{
    int i = 0;
    for (const char* known : names) { if (name == known) return static_cast<Enum>(i); ++i; }
    return missing;
}
BoneRig::RotationRead Reading(const std::string& name)
{
    using Read = BoneRig::RotationRead;
    return name == "QUATERNION" ? Read::Quaternion : name == "SWING_TWIST_X" ? Read::TwistX : name == "SWING_TWIST_Y" ? Read::TwistY :
        name == "SWING_TWIST_Z" ? Read::TwistZ : Read::Angles;
}
BoneRig::RotationMode Mode(const std::string& name)
{
    return Named(name, { "QUATERNION", "XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX", "AXIS_ANGLE" }, BoneRig::RotationMode::Quaternion);
}
int Order(const std::string& name) { return name.empty() || name == "AUTO" ? -1 : static_cast<int>(Mode(name)); }
BoneRig::Space ReadSpace(const std::string& name)
{
    // The armature is the world here: a character may stand anywhere.
    return name == "LOCAL" ? BoneRig::Space::Local : name == "LOCAL_WITH_PARENT" ? BoneRig::Space::LocalWithParent :
        name == "LOCAL_OWNER_ORIENT" ? BoneRig::Space::LocalOwner : name == "CUSTOM" ? BoneRig::Space::Custom : BoneRig::Space::World;
}
int Axis(const std::string& name)
{
    if (name.empty()) return 1;
    return name.back() - 'X' + (name.find("NEGATIVE") != std::string::npos ? 3 : 0);
}

struct Reader
{
    BoneRig rig;
    std::map<std::string, std::vector<std::string>> notes;

    int Bone(const JsonValue& value) const
    {
        const int bone = value.IsNumber() ? value.AsInt() : -1;
        return bone >= 0 && bone < static_cast<int>(rig.bones.size()) ? bone : -1;
    }

    bool ReadConstraint(const JsonValue& value, const std::string& owner, BoneRig::Constraint& c)
    {
        using Type = BoneRig::ConstraintType;
        const std::string type = Text(value["type"]);
        c.name = Text(value["name"]);
        c.type = Named(type, { "COPY_LOCATION", "COPY_ROTATION", "COPY_SCALE", "COPY_TRANSFORMS", "LIMIT_LOCATION", "LIMIT_ROTATION", "LIMIT_SCALE",
            "LIMIT_DISTANCE", "DAMPED_TRACK", "TRACK_TO", "STRETCH_TO", "ARMATURE", "IK", "CHILD_OF", "MAINTAIN_VOLUME", "LOCKED_TRACK", "TRANSFORM", "ACTION", "FLOOR", "SHRINKWRAP" }, Type::Count);
        if (c.type == Type::Count) { notes["Constraints of type " + type].push_back(owner + ": " + c.name); return false; }
        c.influence = Number(value["influence"], 1.);
        c.mute = Flag(value["mute"], false);
        c.ownerSpace = ReadSpace(Text(value["ownerSpace"]));
        c.targetSpace = ReadSpace(Text(value["targetSpace"]));
        c.spaceBone = Bone(value["space"]);
        c.target = Bone(value["target"]);
        c.headTail = Number(value["headTail"], 0.);
        c.onCurve = Flag(value["useBboneShape"], false);
        constexpr const char* axes[]{ "X", "Y", "Z" };
        const bool rotationLimit = c.type == Type::LimitRotation;
        const bool limit = rotationLimit || c.type == Type::LimitLocation || c.type == Type::LimitScale;
        for (int axis = 0; axis < 3; ++axis)
        {
            const std::string name = axes[axis];
            c.use[axis] = limit ? Flag(value[(rotationLimit ? "useLimit" : "useMin") + name], false) : Flag(value["use" + name], true);
            c.useMaximum[axis] = rotationLimit ? c.use[axis] : Flag(value["useMax" + name], false);
            c.invert[axis] = Flag(value["invert" + name], false);
            c.minimum[axis] = Number(value["min" + name], 0.);
            c.maximum[axis] = Number(value["max" + name], 0.);
            c.childLocation[axis] = Flag(value["useLocation" + name], true);
            c.childRotation[axis] = Flag(value["useRotation" + name], true);
            c.childScale[axis] = Flag(value["useScale" + name], true);
        }
        c.mix = Named(Text(value["mixMode"]), { "REPLACE", "ADD", "OFFSET", "BEFORE", "AFTER", "BEFORE_FULL", "AFTER_FULL", "BEFORE_SPLIT", "AFTER_SPLIT" }, BoneRig::Mix::Replace);
        c.eulerOrder = Order(Text(value["eulerOrder"]));
        c.offset = Flag(value["useOffset"], false);
        c.uniform = Flag(value["useMakeUniform"], false);
        c.additive = Flag(value["useAdd"], false);
        c.power = Number(value["power"], 1.);
        c.distance = Number(value["distance"], 0.);
        c.limit = Named(Text(value["limitMode"]), { "LIMITDIST_INSIDE", "LIMITDIST_OUTSIDE", "LIMITDIST_ONSURFACE" }, BoneRig::DistanceLimit::Inside);
        c.trackAxis = Axis(Text(value["trackAxis"]));
        c.upAxis = Text(value["upAxis"]).empty() ? 2 : Axis(Text(value["upAxis"]));
        c.targetUp = Flag(value["useTargetZ"], false);
        c.stretching = { Number(value["restLength"], 0.), Number(value["bulge"], 1.), Flag(value["useBulgeMin"], false) ? 1. : 0.,
            Flag(value["useBulgeMax"], false) ? 1. : 0., Number(value["bulgeMin"], 0.), Number(value["bulgeMax"], 100.), Number(value["bulgeSmooth"], 0.) };
        c.volume = Named(Text(value["volume"]), { "VOLUME_XZX", "VOLUME_X", "VOLUME_Z", "NO_VOLUME" }, BoneRig::Volume::XZ);
        c.keepAxis = Named(Text(value["keepAxis"]), { "PLANE_X", "PLANE_Z", "SWING_Y" }, BoneRig::StretchAxis::SwingY);
        if (c.type == Type::MaintainVolume)
        {
            c.trackAxis = Named(Text(value["freeAxis"]), { "SAMEVOL_X", "SAMEVOL_Y", "SAMEVOL_Z" }, 1);
            c.power = Number(value["volume"], 1.);
            c.keep = Named(Text(value["mode"]), { "STRICT", "UNIFORM", "SINGLE_AXIS" }, BoneRig::VolumeMode::Strict);
        }
        if (c.type == Type::Floor)
        {
            c.trackAxis = Named(Text(value["floorLocation"]), { "FLOOR_X", "FLOOR_Y", "FLOOR_Z", "FLOOR_NEGATIVE_X", "FLOOR_NEGATIVE_Y", "FLOOR_NEGATIVE_Z" }, 2);
            c.distance = Number(value["offset"], 0.);
            c.turnsWithTarget = Flag(value["useRotation"], false);
        }
        if (c.type == Type::Shrinkwrap)
        {
            c.surface = static_cast<int>(Number(value["surface"], -1.));
            if (c.surface < 0 || c.surface >= static_cast<int>(rig.surfaces.size()) || !rig.surfaces[c.surface])
            { notes["Shrinkwrap constraints without their mesh"].push_back(owner + ": " + c.name); return false; }
            c.wrap = Named(Text(value["shrinkwrapType"]), { "NEAREST_SURFACE", "NEAREST_VERTEX", "PROJECT", "TARGET_PROJECT" }, BoneRig::Wrap::NearestSurface);
            c.wrapMode = Named(Text(value["wrapMode"]), { "ON_SURFACE", "INSIDE", "OUTSIDE", "OUTSIDE_SURFACE", "ABOVE_SURFACE" }, BoneRig::WrapMode::OnSurface);
            c.rayAxis = Vector(value["rayAxis"], c.rayAxis);
            c.raySpace = ReadSpace(Text(value["projectAxisSpace"]));
            c.rayLimit = Number(value["projectLimit"], 0.);
            c.rayBothWays = Flag(value["useProjectOpposite"], false);
            c.flipCull = Flag(value["useInvertCull"], false);
            c.cull = Named(Text(value["cullFace"]), { "OFF", "FRONT", "BACK" }, 0);
            c.turnsToSurface = Flag(value["useTrackNormal"], false);
        }
        if (c.type == Type::LockedTrack)
        {
            const std::string lock = Text(value["lockAxis"]);
            c.upAxis = lock.empty() ? 2 : Axis(lock);
        }
        if (c.type == Type::Transformation)
        {
            using Part = BoneRig::Constraint::Part;
            c.mapFrom = Named(Text(value["mapFrom"]), { "LOCATION", "ROTATION", "SCALE" }, Part::Location);
            c.mapTo = Named(Text(value["mapTo"]), { "LOCATION", "ROTATION", "SCALE" }, Part::Location);
            constexpr const char* kinds[]{ "", "Rot", "Scale" };
            const std::string from = kinds[static_cast<int>(c.mapFrom)], to = kinds[static_cast<int>(c.mapTo)];
            for (int axis = 0; axis < 3; ++axis)
            {
                const std::string name = axes[axis], follows = Text(value["mapTo" + name + "From"]);
                if (!follows.empty()) c.mapAxis[axis] = std::clamp(follows[0] - 'X', 0, 2);
                c.fromMinimum[axis] = Number(value["fromMin" + name + from], 0.);
                c.fromMaximum[axis] = Number(value["fromMax" + name + from], 0.);
                c.toMinimum[axis] = Number(value["toMin" + name + to], 0.);
                c.toMaximum[axis] = Number(value["toMax" + name + to], 0.);
            }
            c.extrapolate = Flag(value["useMotionExtrapolate"], false);
            const std::string mode = Text(value["fromRotationMode"]);
            c.fromRead = Reading(mode);
            c.fromOrder = Order(mode);
            c.eulerOrder = Order(Text(value["toEulerOrder"]));
            const std::string mix = Text(value[c.mapTo == Part::Rotation ? "mixModeRot" : c.mapTo == Part::Scale ? "mixModeScale" : "mixMode"]);
            c.mix = Named(mix == "MULTIPLY" ? "ADD" : mix, { "REPLACE", "ADD", "OFFSET", "BEFORE", "AFTER" }, BoneRig::Mix::Replace);
        }
        if (c.type == Type::Action)
        {
            using Part = BoneRig::Constraint::Part;
            const std::string channel = Text(value["transformChannel"]), name = Text(value["action"]);
            c.mapFrom = channel.rfind("ROT", 0) == 0 ? Part::Rotation : channel.rfind("SCALE", 0) == 0 ? Part::Scale : Part::Location;
            c.trackAxis = Axis(channel) % 3;
            c.fromMinimum.x = Number(value["min"], 0.);
            c.fromMaximum.x = Number(value["max"], 0.);
            c.firstFrame = Number(value["frameStart"], 0.);
            c.lastFrame = Number(value["frameEnd"], 0.);
            c.usesSlider = Flag(value["useEvalTime"], false);
            c.slider = Number(value["evalTime"], 0.);
            for (size_t i = 0; i < rig.actions.size(); ++i) if (rig.actions[i].name == name) c.action = static_cast<int>(i);
            if (c.action < 0) { notes["Action constraints without their action"].push_back(owner + ": " + c.name); return false; }
        }
        const JsonValue& targets = value["targets"];
        for (size_t i = 0; i < targets.ArraySize(); ++i)
            c.targets.emplace_back(Bone(targets.ArrayAt(i)["bone"]), Number(targets.ArrayAt(i)["weight"], 1.));
        c.currentLocation = Flag(value["useCurrentLocation"], false);
        if (c.type == Type::InverseKinematics)
        {
            c.chain = static_cast<int>(Number(value["chainCount"], 0.));
            c.iterations = std::clamp(static_cast<int>(Number(value["iterations"], 500.)), 1, 10000);
            c.poleAngle = Number(value["poleAngle"], 0.);
            if (!value["pole"].IsNull()) c.pole = Bone(value["pole"]);
            c.useTail = Flag(value["useTail"], true);
            c.stretch = Flag(value["useStretch"], true);
            c.useLocation = Flag(value["useLocation"], true);
            c.useRotation = Flag(value["useRotation"], false);
            c.weight = Number(value["weight"], 1.);
            c.turnWeight = Number(value["orientWeight"], 1.);
        }
        if (value["inverse"].IsArray()) c.inverse = Matrix(value["inverse"]);
        c.keepVolume = Flag(value["useDeformPreserveVolume"], false);
        if (Flag(value["removeTargetShear"], false)) notes["Constraints that remove the target's shear"].push_back(owner + ": " + c.name);
        return true;
    }

    void ReadBend(const JsonValue& value, BoneRig::Bend& bend) const
    {
        bend.segments = std::clamp(static_cast<int>(Number(value["segments"], 1.)), 1, 64);
        const auto numbers = [](const JsonValue& list, BoneRig::Bend::Values& values)
        { for (size_t i = 0; i < values.size() && list.ArraySize() == values.size(); ++i) values[i] = Number(list.ArrayAt(i), values[i]); };
        numbers(value["rest"], bend.rest);
        numbers(value["moved"], bend.moved);
        for (int end = 0; end < 2; ++end)
        {
            const JsonValue& from = value[end ? "end" : "start"];
            auto& handle = bend.handles[end];
            using Kind = BoneRig::Bend::Handle::Kind;
            const std::string kind = Text(from["kind"]);
            handle.kind = kind == "TANGENT" ? Kind::Direction : kind == "RELATIVE" ? Kind::Moved : Kind::Place;
            handle.bone = Bone(from["bone"]);
            handle.ease = Flag(from["ease"], false);
            Flags(from["scale"], handle.scale);
        }
        bend.endRollAsStart = Flag(value["endRollAsStart"], false);
        bend.easeWithScale = Flag(value["easeWithScale"], false);
    }

    void ReadControl(const JsonValue& value, const std::unordered_map<std::string, int>& shapeNames, BoneRig::Control& control)
    {
        if (const auto shape = shapeNames.find(Text(value["shape"])); shape != shapeNames.end()) control.shape = shape->second;
        control.size = Vector(value["size"], glm::dvec3(1.));
        control.unit = Number(value["unit"], 1.);
        control.offset = Vector(value["offset"], glm::dvec3(0.));
        control.turn = Vector(value["turn"], glm::dvec3(0.));
        control.at = Bone(value["at"]);
        if (value["color"].ArraySize() == 3)
        {
            control.colored = true;
            control.color = glm::vec3(Vector(value["color"], glm::dvec3(1.)));
            control.selected = glm::vec3(Vector(value["selectedColor"], glm::dvec3(1.)));
            control.active = glm::vec3(Vector(value["activeColor"], glm::dvec3(1.)));
        }
        Flags(value["lockLocation"], control.lockLocation);
        Flags(value["lockRotation"], control.lockRotation);
        Flags(value["lockScale"], control.lockScale);
        for (size_t i = 0; i < value["collections"].ArraySize(); ++i) control.collections.push_back(Text(value["collections"].ArrayAt(i)));
        control.hidden = Flag(value["hidden"], false);
    }

    int PropertyIndex(const JsonValue& value) const
    {
        const std::string bone = Text(value.ArrayAt(0));
        const int owner = bone.empty() ? -1 : rig.FindBone(bone);
        return !bone.empty() && owner < 0 ? -1 : rig.FindProperty(owner, Text(value.ArrayAt(1)));
    }
    static bool ReadChannel(const std::string& name, BoneRig::Channel& channel)
    {
        channel = name == "location" ? BoneRig::Channel::Location : name == "scale" ? BoneRig::Channel::Scale : BoneRig::Channel::Rotation;
        return name == "location" || name == "scale" || name == "rotation_euler" || name == "rotation_quaternion";
    }
    bool ReadVariable(const JsonValue& value, BoneRig::Variable& variable) const
    {
        using Kind = BoneRig::Variable::Kind;
        variable.name = Text(value["name"]);
        if (value["property"].IsArray()) { variable.property = PropertyIndex(value["property"]); return variable.property >= 0; }
        variable.bone = Bone(value["bone"]);
        if (variable.bone < 0) return false;
        const auto space = [](const std::string& name) { return name == "LOCAL_SPACE" || name == "TRANSFORM_SPACE" ? BoneRig::Space::Local : BoneRig::Space::World; };
        variable.space = space(Text(value["space"]));
        variable.raw = Text(value["space"]) == "TRANSFORM_SPACE";
        if (Flag(value["length"], false)) { variable.kind = Kind::Length; return true; }
        if (!value["channel"].IsNull())
        {
            variable.kind = Kind::Channel;
            variable.axis = std::clamp(value["axis"].AsInt(), 0, 3);
            return ReadChannel(Text(value["channel"]), variable.channel);
        }
        if (!value["difference"].IsNull())
        {
            variable.kind = Text(value["difference"]) == "LOC_DIFF" ? Kind::Distance : Kind::RotationDifference;
            variable.other = Bone(value["other"]);
            variable.otherSpace = space(Text(value["otherSpace"]));
            return variable.other >= 0;
        }
        const std::string transform = Text(value["transform"]), mode = Text(value["mode"]);
        variable.kind = Kind::Transform;
        if (transform.size() < 5) return false;
        variable.channel = transform.rfind("LOC", 0) == 0 ? BoneRig::Channel::Location : transform.rfind("SCALE", 0) == 0 ? BoneRig::Channel::Scale : BoneRig::Channel::Rotation;
        variable.axis = transform == "SCALE_AVG" || transform == "ROT_W" ? 3 : transform.back() - 'X';
        variable.order = Order(mode);
        variable.read = Reading(mode);
        return true;
    }
    bool ReadDriver(const JsonValue& value, BoneRig::Driver& driver, std::string& problem)
    {
        using Target = BoneRig::Driver::Target;
        const JsonValue& set = value["set"];
        const std::string what = Text(set["value"]);
        driver.kind = Named(Text(value["type"]), { "SUM", "AVERAGE", "MIN", "MAX", "SCRIPTED" }, BoneRig::Driver::Kind::Sum);
        driver.index = static_cast<int>(Number(set["index"], 0.));
        problem = "Drivers of something the file does not have";
        if (set["property"].IsArray())
        {
            driver.target = Target::Property;
            if ((driver.property = PropertyIndex(set["property"])) < 0) return false;
        }
        else if (!set["collection"].IsNull()) { driver.target = Target::Collection; driver.collection = Text(set["collection"]); }
        else
        {
            if ((driver.bone = Bone(set["bone"])) < 0) return false;
            if (!set["constraint"].IsNull())
            {
                driver.target = Named(what, { "influence", "mute", "enabled", "weight" }, Target::Influence);
                if (what == "pole_angle") driver.target = Target::PoleAngle;
                if (what == "eval_time") driver.target = Target::Slider;
                if (what == "distance") driver.target = Target::LimitDistance;
                constexpr const char* stretch[]{ "rest_length", "bulge", "use_bulge_min", "use_bulge_max", "bulge_min", "bulge_max", "bulge_smooth" };
                for (int i = 0; i < BoneRig::Constraint::StretchCount; ++i) if (what == stretch[i]) { driver.target = Target::Stretch; driver.index = i; }
                const bool isRange = what.rfind("from_", 0) == 0 || what.rfind("to_", 0) == 0;
                const auto& constraints = rig.bones[driver.bone].constraints;
                const std::string name = Text(set["constraint"]);
                for (size_t i = 0; i < constraints.size(); ++i) if (constraints[i].name == name) driver.constraint = static_cast<int>(i);
                if (driver.constraint < 0) return false;
                if (isRange)
                {
                    // "to_min_x_rot": only the part that the constraint uses matters.
                    const auto& c = constraints[driver.constraint];
                    const bool from = what[0] == 'f';
                    const size_t at = from ? 5 : 3;
                    driver.target = Target::Range;
                    driver.index = (from ? 0 : 6) + (what.compare(at, 3, "max") == 0 ? 3 : 0) + (what[at + 4] - 'x');
                    constexpr const char* endings[]{ "", "_rot", "_scale" };
                    if (what.substr(at + 5) != endings[static_cast<int>(from ? c.mapFrom : c.mapTo)]) { problem.clear(); return false; }
                }
                if (driver.target == Target::Weight && driver.index >= static_cast<int>(constraints[driver.constraint].targets.size())) return false;
            }
            else if (what == "hidden") driver.target = Target::Hidden;
            else if (what == "ik_stretch") driver.target = Target::ChainStretch;
            else if (what == "shapeSize") { driver.target = Target::ShapeSize; if (driver.index < 0 || driver.index > 2) return false; }
            else if (what == "bend" || what == "bendRest") { driver.target = what == "bend" ? Target::Bend : Target::BendRest; if (driver.index < 0 || driver.index >= BoneRig::Bend::Count) return false; }
            else { driver.target = Target::Channel; if (!ReadChannel(what, driver.channel) || driver.index < 0 || driver.index > 3) return false; }
        }
        for (size_t i = 0; i < value["variables"].ArraySize(); ++i)
            if (!ReadVariable(value["variables"].ArrayAt(i), driver.variables.emplace_back())) { problem = "Driver variables that are not supported"; return false; }
        if (driver.kind == BoneRig::Driver::Kind::Scripted)
        {
            driver.text = Text(value["expression"]);
            if (const std::string unknown = BoneRig::Expression::Parse(driver.text, driver.variables, driver.expression); !unknown.empty())
            {
                problem = "Driver expressions that are not understood (" + unknown + ")";
                return false;
            }
        }
        for (size_t i = 0; i < value["polynomial"].ArraySize(); ++i) driver.polynomial.push_back(value["polynomial"].ArrayAt(i).AsDouble());
        for (size_t i = 0; i < value["keys"].ArraySize(); ++i)
            driver.keys.emplace_back(value["keys"].ArrayAt(i).ArrayAt(0).AsDouble(), value["keys"].ArrayAt(i).ArrayAt(1).AsDouble());
        driver.extend = Flag(value["extend"], false);
        driver.cycle = Flag(value["cycle"], false);
        driver.minimum = Number(value["minimum"], driver.minimum);
        driver.maximum = Number(value["maximum"], driver.maximum);
        return true;
    }

    // Everything after what it needs. A ring is cut where it closes.
    void Sort()
    {
        const int bones = static_cast<int>(rig.bones.size()), drivers = static_cast<int>(rig.drivers.size());
        std::vector<int> chainOf(bones, -1);
        for (int bone = 0; bone < bones; ++bone)
            for (const auto& constraint : rig.bones[bone].constraints)
            {
                if (constraint.type != BoneRig::ConstraintType::InverseKinematics || chainOf[bone] >= 0) continue;
                BoneRig::Chain chain;
                chain.tip = bone;
                for (int at = constraint.useTail ? bone : rig.bones[bone].parent; at >= 0 && (constraint.chain <= 0 || static_cast<int>(chain.bones.size()) < constraint.chain); at = rig.bones[at].parent)
                {
                    if (chainOf[at] >= 0) { notes["Bones that two inverse kinematics chains share (the first moves them)"].push_back(rig.bones[at].name); break; }
                    chain.bones.push_back(at);
                }
                if (chain.bones.empty()) continue;
                std::reverse(chain.bones.begin(), chain.bones.end());
                for (const int at : chain.bones) chainOf[at] = static_cast<int>(rig.chains.size());
                rig.chains.push_back(std::move(chain));
            }
        const int chains = static_cast<int>(rig.chains.size());
        const auto boneNode = [&](int bone) { return chainOf[bone] >= 0 ? bones + drivers + chainOf[bone] : bone; };
        // A curve needs the bones beside it, and those may be children: it is a step of its own.
        const auto bendNode = [&](int bone) { return bones + drivers + chains + bone; };
        const auto shapesBend = [](const BoneRig::Driver& driver) { return driver.target == BoneRig::Driver::Target::Bend || driver.target == BoneRig::Driver::Target::BendRest; };
        const auto bends = [&](int bone) { return bone >= 0 && rig.bones[bone].bend.segments > 1; };
        // A surface is shaped when a constraint first asks for it, but the bones that move it come before that.
        const auto surfaceNode = [&](int surface) { return bendNode(0) + bones + surface; };
        std::vector<std::vector<int>> needs(surfaceNode(static_cast<int>(rig.surfaces.size())));
        for (size_t i = 0; i < rig.surfaces.size(); ++i)
        {
            if (!rig.surfaces[i]) continue;
            auto& list = needs[surfaceNode(static_cast<int>(i))];
            if (rig.surfaces[i]->bone >= 0) list.push_back(boneNode(rig.surfaces[i]->bone));
            for (const auto& [bone, joint] : rig.surfaces[i]->Movers())
                if (bone >= 0) list.push_back(joint < 0 ? boneNode(bone) : bendNode(bone));
        }
        std::unordered_map<int, std::vector<int>> channelDrivers, propertyDrivers; // by bone, by property
        for (int i = 0; i < drivers; ++i)
        {
            const auto& driver = rig.drivers[i];
            if (shapesBend(driver)) { needs[bendNode(driver.bone)].push_back(bones + i); continue; }
            if (driver.bone >= 0 && driver.target != BoneRig::Driver::Target::Hidden && driver.target != BoneRig::Driver::Target::ShapeSize) needs[boneNode(driver.bone)].push_back(bones + i);
            // A chain may end before the bone that has its constraint.
            if (driver.bone >= 0 && driver.constraint >= 0)
                for (int chain = 0; chain < chains; ++chain) if (rig.chains[chain].tip == driver.bone) needs[bones + drivers + chain].push_back(bones + i);
            if (driver.target == BoneRig::Driver::Target::Channel) channelDrivers[driver.bone].push_back(bones + i);
            if (driver.target == BoneRig::Driver::Target::Property) propertyDrivers[driver.property].push_back(bones + i);
        }
        for (int i = 0; i < drivers; ++i)
            for (const auto& variable : rig.drivers[i].variables)
            {
                auto& list = needs[bones + i];
                using Kind = BoneRig::Variable::Kind;
                if (variable.kind == Kind::Property) { for (const int driver : propertyDrivers[variable.property]) list.push_back(driver); continue; }
                if (variable.kind == Kind::Channel || variable.raw) { for (const int driver : channelDrivers[variable.bone]) list.push_back(driver); continue; }
                list.push_back(boneNode(variable.bone));
                if (variable.other >= 0) list.push_back(boneNode(variable.other));
            }
        for (int bone = 0; bone < bones; ++bone)
        {
            auto& list = needs[boneNode(bone)];
            const auto need = [&](int other) { if (other >= 0 && boneNode(other) != boneNode(bone)) list.push_back(boneNode(other)); };
            need(rig.bones[bone].parent);
            for (const auto& constraint : rig.bones[bone].constraints)
            {
                if (constraint.type == BoneRig::ConstraintType::InverseKinematics)
                    for (int chain = 0; chain < chains; ++chain)
                        if (rig.chains[chain].tip == bone)
                            for (const int other : { constraint.target, constraint.pole })
                                if (other >= 0 && boneNode(other) != bones + drivers + chain) needs[bones + drivers + chain].push_back(boneNode(other));
                need(constraint.target);
                need(constraint.pole);
                if (constraint.surface >= 0) list.push_back(surfaceNode(constraint.surface));
                if (constraint.onCurve && bends(constraint.target)) list.push_back(bendNode(constraint.target));
                for (const auto& [target, weight] : constraint.targets) { need(target); if (bends(target)) list.push_back(bendNode(target)); }
                for (const auto space : { constraint.ownerSpace, constraint.targetSpace }) if (space == BoneRig::Space::Custom) need(constraint.spaceBone);
                if (constraint.targetSpace == BoneRig::Space::Local && constraint.target >= 0) need(rig.bones[constraint.target].parent);
            }
        }
        for (int bone = 0; bone < bones; ++bone)
        {
            if (rig.bones[bone].segment >= 0) needs[bone].push_back(bendNode(rig.bones[bone].parent));
            if (!bends(bone)) continue;
            auto& list = needs[bendNode(bone)];
            list.push_back(boneNode(bone));
            for (const auto& handle : rig.bones[bone].bend.handles)
            {
                if (handle.bone < 0) continue;
                list.push_back(boneNode(handle.bone));
                if (rig.bones[handle.bone].parent >= 0) list.push_back(boneNode(rig.bones[handle.bone].parent)); // its own scale
                if (rig.bones[bone].bend.endRollAsStart) // the end's roll of the bone before
                    for (int i = 0; i < drivers; ++i) if (shapesBend(rig.drivers[i]) && rig.drivers[i].bone == handle.bone) list.push_back(bones + i);
            }
        }
        std::vector<char> state(needs.size(), 0);
        const auto nameOf = [&](int node)
        { return node < bones ? rig.bones[node].name : node < bones + drivers ? "a driver" :
            node < bones + drivers + chains ? rig.bones[rig.chains[node - bones - drivers].tip].name :
            node < surfaceNode(0) ? rig.bones[node - bendNode(0)].name : rig.surfaces[node - surfaceNode(0)]->name; };
        std::vector<std::pair<int, size_t>> stack;
        for (int start = 0; start < static_cast<int>(needs.size()); ++start)
        {
            if (state[start] || (start < bones && chainOf[start] >= 0) || (start >= bendNode(0) && (start >= surfaceNode(0) || !bends(start - bendNode(0))))) continue;
            stack.emplace_back(start, 0);
            state[start] = 1;
            while (!stack.empty())
            {
                auto& [node, next] = stack.back();
                if (next < needs[node].size())
                {
                    const int other = needs[node][next++];
                    if (state[other] == 1) notes["Bones that need each other"].push_back(nameOf(node) + " and " + nameOf(other));
                    else if (!state[other]) { state[other] = 1; stack.emplace_back(other, 0); }
                    continue;
                }
                state[node] = 2;
                if (node < surfaceNode(0)) rig.order.push_back(node < bones ? BoneRig::Step { BoneRig::Step::Kind::Bone, node } :
                    node < bones + drivers ? BoneRig::Step { BoneRig::Step::Kind::Driver, node - bones } :
                    node < bones + drivers + chains ? BoneRig::Step { BoneRig::Step::Kind::Chain, node - bones - drivers } :
                    BoneRig::Step { BoneRig::Step::Kind::Bend, node - bendNode(0) });
                stack.pop_back();
            }
        }
    }

    bool Read(const JsonValue& file, std::string& error)
    {
        if (Text(file["format"]) != "controlrig") { error = "It is not a control rig file."; return false; }
        if (const int version = file["version"].AsInt(); version != 1)
        { error = "It has version " + std::to_string(version) + ", which this engine does not know. Export it again with tools/blender/export_control_rig.py."; return false; }
        rig.source = Text(file["source"]);
        rig.armature = Text(file["armature"]);
        std::unordered_map<std::string, int> shapeNames;
        const JsonValue& shapes = file["shapes"];
        for (size_t i = 0; i < shapes.ObjectSize(); ++i)
        {
            shapeNames[shapes.ObjectKey(i)] = static_cast<int>(rig.shapes.size());
            auto& shape = rig.shapes.emplace_back();
            shape.name = shapes.ObjectKey(i);
            const JsonValue& lines = shapes.ObjectValue(i);
            for (size_t line = 0; line < lines.ArraySize(); ++line)
            {
                const JsonValue& numbers = lines.ArrayAt(line);
                auto& points = shape.lines.emplace_back();
                for (size_t at = 0; at + 2 < numbers.ArraySize(); at += 3)
                    points.emplace_back(numbers.ArrayAt(at).AsFloat(), numbers.ArrayAt(at + 1).AsFloat(), numbers.ArrayAt(at + 2).AsFloat());
            }
        }
        const JsonValue& actions = file["actions"];
        for (size_t i = 0; i < actions.ObjectSize(); ++i) rig.actions.push_back({ actions.ObjectKey(i), {} });
        const JsonValue& bones = file["bones"];
        rig.bones.resize(bones.ArraySize());
        for (size_t i = 0; i < file["surfaces"].ArraySize(); ++i)
        {
            const JsonValue& value = file["surfaces"].ArrayAt(i);
            std::string problem;
            rig.surfaces.push_back(BoneRigSurface::Read(value, static_cast<int>(rig.bones.size()), problem));
            const auto missing = [&](const BoneRigSurface::Mover& mover)
            { return mover.joint >= 0 && (mover.bone < 0 || mover.joint > Number(bones.ArrayAt(mover.bone)["bend"]["segments"], 0.)); };
            if (auto& read = rig.surfaces.back(); read && std::any_of(read->Movers().begin(), read->Movers().end(), missing))
            { read = nullptr; problem = "it is moved by a joint that is not there"; }
            if (!rig.surfaces.back()) notes["Meshes of Shrinkwrap constraints that cannot be read"].push_back(Text(value["name"]) + ": " + problem);
        }
        for (size_t i = 0; i < rig.bones.size(); ++i)
        {
            const JsonValue& value = bones.ArrayAt(i);
            auto& bone = rig.bones[i];
            bone.name = Text(value["name"]);
            bone.parent = Bone(value["parent"]);
            if (bone.parent >= static_cast<int>(i)) { error = "Bone \"" + bone.name + "\" comes before its parent."; return false; }
            bone.length = Number(value["length"], 0.);
            bone.rest = Matrix(value["rest"]);
            bone.deform = Flag(value["deform"], false);
            bone.keyed = Flag(value["keyed"], false);
            bone.connected = bone.parent >= 0 && Flag(value["connected"], false);
            bone.inheritRotation = Flag(value["inheritRotation"], true);
            bone.localLocation = Flag(value["localLocation"], true);
            bone.inheritScale = Named(Text(value["inheritScale"]), { "FULL", "FIX_SHEAR", "ALIGNED", "AVERAGE", "NONE", "NONE_LEGACY" }, BoneRig::InheritScale::Full);
            bone.rotationMode = Mode(Text(value["rotationMode"]));
            bone.ikStretch = Number(value["ikStretch"], 0.);
            bone.ikStiffness = Vector(value["ikStiffness"], glm::dvec3(0.));
            Flags(value["ikLock"], bone.ikLock);
            Flags(value["ikLimited"], bone.ikLimited);
            bone.ikMinimum = Vector(value["ikMinimum"], glm::dvec3(0.));
            bone.ikMaximum = Vector(value["ikMaximum"], glm::dvec3(0.));
            const JsonValue& constraints = value["constraints"];
            for (size_t c = 0; c < constraints.ArraySize(); ++c)
                if (!ReadConstraint(constraints.ArrayAt(c), bone.name, bone.constraints.emplace_back())) bone.constraints.pop_back();
            if (value["bend"].IsObject()) ReadBend(value["bend"], bone.bend);
            if (value["segment"].IsNumber() && bone.parent >= 0 && value["segment"].AsInt() >= 0 && value["segment"].AsInt() <= rig.bones[bone.parent].bend.segments)
                bone.segment = rig.bones[bone.parent].bend.segments > 1 ? value["segment"].AsInt() : -1;
            if (value["control"].IsObject()) { bone.isControl = true; ReadControl(value["control"], shapeNames, bone.control); }
        }
        if (rig.bones.empty()) { error = "It has no bones."; return false; }
        for (size_t i = 0; i < actions.ObjectSize(); ++i)
            for (size_t b = 0; b < actions.ObjectValue(i).ArraySize(); ++b)
            {
                const JsonValue& from = actions.ObjectValue(i).ArrayAt(b);
                auto& [bone, keys] = rig.actions[i].bones.emplace_back();
                bone = Bone(from["bone"]);
                for (size_t k = 0; k < from["keys"].ArraySize(); ++k)
                {
                    const JsonValue& key = from["keys"].ArrayAt(k);
                    if (key.ArraySize() != 11) continue;
                    const auto at = [&](size_t number) { return key.ArrayAt(number).AsDouble(); };
                    keys.push_back({ at(0), { at(1), at(2), at(3) }, glm::dquat(at(4), at(5), at(6), at(7)), { at(8), at(9), at(10) } });
                }
            }
        for (size_t i = 0; i < file["collections"].ArraySize(); ++i)
        {
            const JsonValue& value = file["collections"].ArrayAt(i);
            rig.collections.push_back({ Text(value["name"]), Text(value["parent"]), Flag(value["visible"], true) });
        }
        for (size_t i = 0; i < file["properties"].ArraySize(); ++i)
        {
            const JsonValue& value = file["properties"].ArrayAt(i);
            auto& property = rig.properties.emplace_back();
            const std::string bone = Text(value["bone"]), kind = Text(value["type"]);
            property.bone = bone.empty() ? -1 : rig.FindBone(bone);
            property.name = Text(value["name"]);
            property.description = Text(value["description"]);
            property.kind = kind == "bool" ? BoneRig::PropertyKind::Bool : kind == "int" ? BoneRig::PropertyKind::Int : BoneRig::PropertyKind::Float;
            property.value = Number(value["value"], 0.);
            property.minimum = Number(value["minimum"], 0.);
            property.lowest = Number(value["lowest"], property.kind == BoneRig::PropertyKind::Bool ? 0. : property.lowest);
            property.highest = Number(value["highest"], property.kind == BoneRig::PropertyKind::Bool ? 1. : property.highest);
            property.maximum = Number(value["maximum"], 1.);
            for (size_t item = 0; item < value["items"].ArraySize(); ++item)
                property.items.emplace_back(value["items"].ArrayAt(item).ArrayAt(0).AsInt(), Text(value["items"].ArrayAt(item).ArrayAt(1)));
        }
        for (size_t i = 0; i < file["drivers"].ArraySize(); ++i)
        {
            BoneRig::Driver driver;
            std::string problem;
            if (ReadDriver(file["drivers"].ArrayAt(i), driver, problem)) rig.drivers.push_back(std::move(driver));
            else if (!problem.empty()) notes[problem].push_back(driver.bone >= 0 ? rig.bones[driver.bone].name : driver.text);
        }
        for (size_t i = 0; i < file["notes"].ArraySize(); ++i)
        {
            const JsonValue& value = file["notes"].ArrayAt(i);
            for (size_t at = 0; at < value["where"].ArraySize(); ++at) notes[Text(value["what"])].push_back(Text(value["where"].ArrayAt(at)));
        }
        Sort();
        for (const auto& [what, where] : notes)
        {
            std::string text = what + ": " + std::to_string(where.size()) + " (";
            for (size_t i = 0; i < std::min<size_t>(where.size(), 4); ++i) text += (i ? ", " : "") + where[i];
            rig.notes.push_back(text + (where.size() > 4 ? ", ...)" : ")"));
        }
        return true;
    }
};
}

int BoneRig::FindBone(const std::string& name) const
{
    for (size_t i = 0; i < bones.size(); ++i) if (bones[i].name == name) return static_cast<int>(i);
    return -1;
}
int BoneRig::FindProperty(int bone, const std::string& name) const
{
    for (size_t i = 0; i < properties.size(); ++i) if (properties[i].bone == bone && properties[i].name == name) return static_cast<int>(i);
    return -1;
}

std::shared_ptr<const BoneRig> BoneRig::Read(const JsonValue& file, std::string& error)
{
    Reader reader;
    if (!reader.Read(file, error)) return nullptr;
    return std::make_shared<const BoneRig>(std::move(reader.rig));
}

std::shared_ptr<const BoneRig> BoneRig::Load(const std::string& path, std::string& error)
{
    struct Loaded { std::filesystem::file_time_type written; std::uintmax_t size; std::shared_ptr<const BoneRig> rig; };
    static std::mutex mutex;
    static std::unordered_map<std::string, Loaded> all;
    const std::lock_guard lock(mutex);
    std::error_code missing;
    const std::filesystem::path file = std::filesystem::u8path(path);
    const auto written = std::filesystem::last_write_time(file, missing);
    if (missing) { error = "There is no file " + path + "."; return nullptr; }
    // Some file systems tell the time in steps of milliseconds; the size tells two quick saves apart.
    const auto size = std::filesystem::file_size(file, missing);
    if (const auto found = all.find(path); found != all.end() && found->second.written == written && found->second.size == size) return found->second.rig;
    std::ifstream stream(file, std::ios::binary);
    std::stringstream text;
    text << stream.rdbuf();
    std::shared_ptr<const BoneRig> rig;
    try { rig = Read(Engine::Serialization::JsonParse(text.str()), error); }
    catch (const std::exception& failure) { error = failure.what(); }
    if (!rig) { error = path + ": " + error; return nullptr; }
    all[path] = { written, size, rig };
    return rig;
}

// ---- Expressions ---------------------------------------------------------------------
namespace
{
enum Operation
{
    Push, Read, Add, Subtract, Multiply, Divide, FloorDivide, Modulo, Power, Negate, Not, Less, LessEqual, Greater, GreaterEqual, Equal, Unequal,
    And, Or, Choose, // Choose: if, value, else
    FirstFunction
};
struct Function { const char* name; int arguments; }; // 0: one or more
constexpr Function Functions[]
{
    { "abs", 1 }, { "min", 0 }, { "max", 0 }, { "sin", 1 }, { "cos", 1 }, { "tan", 1 }, { "asin", 1 }, { "acos", 1 }, { "atan", 1 }, { "atan2", 2 },
    { "sqrt", 1 }, { "pow", 2 }, { "exp", 1 }, { "log", 1 }, { "floor", 1 }, { "ceil", 1 }, { "trunc", 1 }, { "round", 1 }, { "int", 1 }, { "float", 1 },
    { "bool", 1 }, { "radians", 1 }, { "degrees", 1 }, { "clamp", 0 }, { "lerp", 3 }, { "smoothstep", 3 }, { "fabs", 1 }, { "fmod", 2 }, { "hypot", 2 }
};
double Call(int function, const double* a, int count)
{
    const std::string_view name = Functions[function].name;
    const auto step = [](double low, double high, double x) { const double t = high == low ? 0. : std::clamp((x - low) / (high - low), 0., 1.); return t * t * (3. - 2. * t); };
    if (name == "min") return *std::min_element(a, a + count);
    if (name == "max") return *std::max_element(a, a + count);
    if (name == "abs" || name == "fabs") return std::abs(a[0]);
    if (name == "sin") return std::sin(a[0]);
    if (name == "cos") return std::cos(a[0]);
    if (name == "tan") return std::tan(a[0]);
    if (name == "asin") return std::asin(std::clamp(a[0], -1., 1.));
    if (name == "acos") return std::acos(std::clamp(a[0], -1., 1.));
    if (name == "atan") return std::atan(a[0]);
    if (name == "atan2") return std::atan2(a[0], a[1]);
    if (name == "sqrt") return std::sqrt(std::max(a[0], 0.));
    if (name == "pow") return std::pow(a[0], a[1]);
    if (name == "exp") return std::exp(a[0]);
    if (name == "log") return a[0] > 0. ? std::log(a[0]) : 0.;
    if (name == "floor") return std::floor(a[0]);
    if (name == "ceil") return std::ceil(a[0]);
    if (name == "trunc" || name == "int") return std::trunc(a[0]);
    if (name == "round") return std::nearbyint(a[0]);
    if (name == "bool") return a[0] != 0.;
    if (name == "radians") return glm::radians(a[0]);
    if (name == "degrees") return glm::degrees(a[0]);
    if (name == "clamp") return std::clamp(a[0], count > 2 ? a[1] : 0., count > 2 ? std::max(a[1], a[2]) : 1.);
    if (name == "lerp") return a[0] + (a[1] - a[0]) * a[2];
    if (name == "smoothstep") return step(a[0], a[1], a[2]);
    if (name == "fmod") return a[1] == 0. ? 0. : std::fmod(a[0], a[1]);
    if (name == "hypot") return std::hypot(a[0], a[1]);
    return a[0];
}

struct Parser
{
    const std::string& text;
    const std::vector<BoneRig::Variable>& variables;
    std::vector<BoneRig::Expression::Step>& steps;
    size_t at = 0;
    std::string unknown;

    void Skip() { while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at; }
    bool Take(const char* token)
    {
        Skip();
        const size_t size = std::char_traits<char>::length(token);
        if (text.compare(at, size, token) != 0) return false;
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        if (word(token[0]) && at + size < text.size() && word(text[at + size])) return false;
        at += size;
        return true;
    }
    void Emit(int operation, double number = 0., int argument = 0) { steps.push_back({ operation, number, argument }); }
    void Fail() { if (unknown.empty()) { Skip(); unknown = at < text.size() ? text.substr(at) : text; } at = text.size(); }

    void Whole()
    {
        // "a if b else c": the condition is wanted first.
        const size_t first = steps.size();
        Either();
        if (!Take("if")) return;
        std::vector<BoneRig::Expression::Step> value(steps.begin() + first, steps.end());
        steps.resize(first);
        Either();
        steps.insert(steps.end(), value.begin(), value.end());
        if (!Take("else")) return Fail();
        Whole();
        Emit(Choose);
    }
    void Either() { Both(); while (Take("or")) { Both(); Emit(Or); } }
    void Both() { Unless(); while (Take("and")) { Unless(); Emit(And); } }
    void Unless() { if (Take("not")) { Unless(); Emit(Not); } else Compare(); }
    void Compare()
    {
        Sum();
        for (const auto& [token, operation] : { std::pair("<=", LessEqual), std::pair(">=", GreaterEqual), std::pair("==", Equal), std::pair("!=", Unequal), std::pair("<", Less), std::pair(">", Greater) })
            if (Take(token)) { Sum(); Emit(operation); return; }
    }
    void Sum()
    {
        Product();
        for (;;) if (Take("+")) { Product(); Emit(Add); } else if (Take("-")) { Product(); Emit(Subtract); } else return;
    }
    void Product()
    {
        Sign();
        for (;;)
            if (Take("//")) { Sign(); Emit(FloorDivide); }
            else if (Take("*")) { Sign(); Emit(Multiply); }
            else if (Take("/")) { Sign(); Emit(Divide); }
            else if (Take("%")) { Sign(); Emit(Modulo); }
            else return;
    }
    void Sign() { if (Take("-")) { Sign(); Emit(Negate); } else if (Take("+")) Sign(); else Raise(); }
    void Raise() { One(); if (Take("**")) { Sign(); Emit(Power); } }
    void One()
    {
        Skip();
        if (at >= text.size()) return Fail();
        if (Take("(")) { Whole(); if (!Take(")")) Fail(); return; }
        const char c = text[at];
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.')
        {
            char* end = nullptr;
            const double number = std::strtod(text.c_str() + at, &end);
            if (end == text.c_str() + at) return Fail();
            at = static_cast<size_t>(end - text.c_str());
            return Emit(Push, number);
        }
        const size_t start = at;
        while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '_' || text[at] == '.')) ++at;
        std::string name = text.substr(start, at - start);
        for (size_t i = 0; i < variables.size(); ++i) if (variables[i].name == name) return Emit(Operation::Read, 0., static_cast<int>(i));
        if (name.rfind("math.", 0) == 0) name.erase(0, 5);
        if (name == "pi") return Emit(Push, 3.14159265358979323846);
        if (name == "e") return Emit(Push, 2.71828182845904523536);
        if (name == "True" || name == "False") return Emit(Push, name == "True");
        for (int function = 0; function < static_cast<int>(std::size(Functions)); ++function)
            if (name == Functions[function].name)
            {
                int count = 0;
                if (!Take("(")) break;
                do { Whole(); ++count; } while (Take(","));
                if (!Take(")") || (Functions[function].arguments && count != Functions[function].arguments)) break;
                return Emit(FirstFunction + function, 0., count);
            }
        at = start;
        Fail();
    }
};
}

std::string BoneRig::Expression::Parse(const std::string& text, const std::vector<Variable>& variables, Expression& out)
{
    out.steps.clear();
    Parser parser { text, variables, out.steps };
    parser.Whole();
    parser.Skip();
    if (parser.at < text.size()) parser.Fail();
    if (!parser.unknown.empty()) out.steps.clear();
    return parser.unknown;
}

double BoneRig::Expression::Evaluate(const std::vector<double>& variables) const
{
    double stack[64];
    int top = 0;
    for (const Step& step : steps)
    {
        if (top >= 62) return 0.;
        if (step.operation == Push) { stack[top++] = step.number; continue; }
        if (step.operation == Operation::Read) { stack[top++] = variables[step.argument]; continue; }
        if (step.operation >= FirstFunction)
        {
            top -= step.argument;
            stack[top] = Call(step.operation - FirstFunction, stack + top, step.argument);
            ++top;
            continue;
        }
        if (step.operation == Negate) { stack[top - 1] = -stack[top - 1]; continue; }
        if (step.operation == Not) { stack[top - 1] = stack[top - 1] == 0.; continue; }
        if (step.operation == Choose) { top -= 2; stack[top - 1] = stack[top - 1] != 0. ? stack[top] : stack[top + 1]; continue; }
        const double b = stack[--top];
        double& a = stack[top - 1];
        switch (step.operation)
        {
        case Add: a += b; break;
        case Subtract: a -= b; break;
        case Multiply: a *= b; break;
        case Divide: a = b == 0. ? 0. : a / b; break;
        case FloorDivide: a = b == 0. ? 0. : std::floor(a / b); break;
        case Modulo: a = b == 0. ? 0. : a - b * std::floor(a / b); break;
        case Power: a = std::pow(a, b); break;
        case Less: a = a < b; break;
        case LessEqual: a = a <= b; break;
        case Greater: a = a > b; break;
        case GreaterEqual: a = a >= b; break;
        case Equal: a = a == b; break;
        case Unequal: a = a != b; break;
        case And: a = a != 0. ? b : a; break;
        case Or: a = a != 0. ? a : b; break;
        default: break;
        }
    }
    return top == 1 && std::isfinite(stack[0]) ? stack[0] : 0.;
}
}
