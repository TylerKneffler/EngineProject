#pragma once
#include "Editor/Core/Mesh/ObjectCombine.h"
#include "Editor/State/EditorState.h"

#include <string>

namespace Engine::Editor
{
// Tools > Combine into mesh (also the Hierarchy's Combine Into Mesh): the
// selection's meshes as one mesh per material and LOD level
// (EditorState::CombineSelectionIntoMesh, Core/Mesh/MeshCombine.h). Shows what
// the selection holds (parts, materials, triangles) and what combining would
// leave, the options, and the last result.
class MeshCombineWindow
{
public:
    void Open() { m_open = true; m_report.clear(); }
    void Draw(EditorState& state);

private:
    bool m_open = false;
    EditorState::MeshCombineSettings m_settings;
    char m_name[128] = {};
    std::string m_report;
    bool m_failed = false;
};
}
