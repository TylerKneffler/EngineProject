// Grass surface layer: existing foliage shading and wind, plus local capsule
// interaction, combined in one surface draw.
#define MATERIAL_VERTEX_BEND 1
// Fur-like grass shading and per-clump colour variation (see PSGrassMain).
#define GRASS_SURFACE_SHADING 1
#include "Shaders/Foliage.hlsl"
#include "GrassFootBend.hlsli"
