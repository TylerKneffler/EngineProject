#pragma once

#include <string>
#include <vector>

// Bakes the lighting of the crown it sits in into every leaf vertex: leaf
// cards lit by their own flat normals make a crown read as speckled flat green.
//   normal  bent from the card's toward the crown's surface, so a crown shades
//           as one rounded volume;
//   uv1.x   canopy occlusion: 1 at the outer shell, less deep inside and on the
//           underside;
//   uv1.y   4 + the depth into the crown (0 at the shell, 1 at a lobe's centre).
//           Real UVs never reach 4: the shader (ObjectFoliageSurface.hlsli,
//           Material::foliageTranslucency) trusts uv1 from 3.5 on.
// The crown is a sum of Gaussian lobes fitted to the LOD0 leaves. Every level
// of a mesh takes the same crown, so its lighting stays as the level changes.
namespace Engine::Editor::Bake
{
class Context;

struct FoliageLightingSettings
{
    float crownBend = .75f;     // the share of the crown's normal (0: the card's own)
    float lobeSize = 4.f;       // metres of crown per lobe
    int maximumLobes = 8;
    float minimumOcclusion = .2f;
    bool dryRun = false;        // only report
};

// The leaf meshes of these prefabs: those whose material is alpha-masked, and
// their levels. One that has its lighting is left as it is (baking bends the
// normals, twice would bend them twice). Returns the summary.
std::string BakeFoliageLighting(Context& context, const std::vector<std::string>& prefabs, const FoliageLightingSettings& settings);
}
