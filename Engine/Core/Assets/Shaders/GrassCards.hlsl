// Far grass cards (Assets/Grass/GrassBlades.h, style "cards"): the blade records of
// GrassBlades.hlsl, each drawn as one see-through strip of many blades
// (tools/generate_grass_card.py) with the field's normal.
#define GRASS_CARDS 1
#define GRASS_FIELD_NORMALS 1
static const float CardBlades = 5.0;   // GrassBlades.cpp BladesPerCard
static const float CardSpread = 1.2;    // card width per blade width it stands for
static const float CardPicture = 0.078;  // share of the strip one card shows
#include "GrassBlades.hlsl"
