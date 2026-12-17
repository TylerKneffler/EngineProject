#pragma once
#include "Editor/Core/Mesh/ObjectCombine.h"
#include "Editor/State/EditorState.h"

#include <string>

namespace Engine::Editor
{
// Tools > Mesh boolean: union, difference or intersect of the Hierarchy
// selection's objects (EditorState::BooleanSelection, Core/Mesh/MeshBoolean.h).
// The first selected object is the target; the result is placed at its
// position, one mesh per material, and the originals are disabled or deleted.
class MeshBooleanWindow
{
public:
    void Open() { m_open = true; m_report.clear(); }
    void Draw(EditorState& state);

private:
    bool m_open = false;
    EditorState::MeshBooleanSettings m_settings;
    char m_name[128] = {};
    std::string m_report;
    bool m_failed = false;
};
}
