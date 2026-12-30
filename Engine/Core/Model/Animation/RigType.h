#pragma once
#include "Core/Model/Animation/HumanoidRig.h"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Kinds of bodies besides the human one, which HumanoidRig.h knows: assets (.rigtype,
// JSON) in a folder RigTypes of the engine's or a project's assets. A type says how to
// tell such a rig (how many feet it stands on, which bones it must have) and what its
// parts are called, for control sets ("@frontfoot"). What a file can hold: README.md,
// "Rig types".
namespace Engine::Model::RigTypes
{
inline constexpr const char* Extension = ".rigtype";
inline constexpr const char* Folder = "RigTypes";
using HumanoidRig::Humanoid;
using HumanoidRig::Other;

struct Part
{
    std::string key, label;             // "frontfoot", "Front Foot"
    bool sides = false, needed = false;
    int limb = 0;                       // of which pair of legs, 1 is the front one; 0 none
    int bone = 0;                       // which bone of it from the body on, from 1
    bool foot = false;                  // the bone that comes down to the ground
    int between = 0;                    // the bone that this pair of legs hangs from
    std::vector<std::string> names;     // of a leg's bones these go before the number
    std::vector<std::string> skip;      // never these; a leg's number leaves them out
};
struct Type
{
    std::string name, help, path;
    int feet = -1;                      // -1: any number
    std::vector<Part> parts;
    size_t Conditions() const;
};
using TypePointer = std::shared_ptr<const Type>;
TypePointer Load(const std::string& path, std::string& error);
const std::vector<TypePointer>& All();
uint64_t Version();
TypePointer Find(const std::string& name);
// What a rig can be set to: Humanoid, those of the files, Other.
std::vector<std::string> Names();
// As it is written in Names(), whatever the case; empty when there is none.
std::string Known(const std::string& name);

// What a rig is, and where its parts are.
struct Body
{
    std::string type;                   // empty: none that is known
    bool human = false;
    HumanoidRig::Mapping mapping;       // of a human body, or of what looks like parts of one
    int feet = 0;                       // that stand on the ground, in pairs
    bool oriented = false;              // the axes below are known
    glm::vec3 left { 1.f, 0.f, 0.f }, up { 0.f, 1.f, 0.f }, forward { 0.f, 0.f, 1.f };
    std::vector<std::pair<std::string, int>> parts; // "frontfoot.L" and its node, in the file's order
    int Find(const std::string& part) const;
};
// By the rig's type, or by its bones when that is automatic. "rest" has the same nodes
// where the mesh was bound to them, for models that stand in a pose: files can be saved
// in the middle of a run. A human body is looked for in the nodes as they are.
Body Read(const std::vector<HumanoidRig::Node>& nodes, const HumanoidRig::Mapping& settings = {},
    const std::vector<HumanoidRig::Node>* rest = nullptr);

// "*tail*" is in it, "*jaw" ends it, "spine*" begins it.
bool Matches(const std::string& text, std::string pattern);
}
