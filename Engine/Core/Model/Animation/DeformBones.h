#pragma once

#include "Core/Model/Animation/AnimationData.h"
#include "Core/Model/ImportedModel.h"
#include <cstddef>
#include <string>
#include <vector>

// Rigs that Blender's Rigify makes name the bones that move the mesh "DEF-..." and
// keep them in pieces: constraints hold arms, legs and face to the body, and files
// have no constraints. In them each piece hangs from a helper bone, or from nothing.
// Clips still play, but nothing that turns the chest or the head takes them along.
// The importers give every loose piece the bone it belongs to and work out its
// keys again, so that it still moves as it did.
namespace Engine::Model::DeformBones
{
// "DEF-hand.L", but not the end bone an exporter adds to it ("DEF-hand.L_end").
bool IsDeformBone(const std::string& name);
// The name without prefix and namespace: "hand.L".
std::string PlainName(const std::string& name);

struct Connection
{
    unsigned node = 0;      // the top of the loose piece
    unsigned parent = 0;    // the bone it belongs to
};
// What hangs loose, parents before what follows them. Empty for other rigs, and where
// two rigs in one file have the same bone names.
std::vector<Connection> FindLoose(const std::vector<ImportedNode>& nodes);

// A clip's channels and, where there are some, the file's own key times of each.
struct Motion
{
    std::vector<AnimationChannel>* channels = nullptr;
    std::vector<std::vector<float>>* sourceKeyTimes = nullptr;
};
// Changes parents, rest transforms and keys. Nodes keep their numbers, so a parent may
// now come after its child.
void Connect(std::vector<ImportedNode>& nodes, const std::vector<Connection>& connections, const std::vector<Motion>& motions);
// Both, for a decoded model; then sorts its nodes so that parents come first again.
// Returns how many pieces it connected.
size_t Connect(ImportedModel& model);
// "Connected 86 loose bones to the body", or nothing for none.
std::string Describe(size_t connected);
}
