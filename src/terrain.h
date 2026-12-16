// Ready-made maps of stone
#ifndef TERRAIN_H
#define TERRAIN_H

#include "sim.h"

typedef enum { TERRAIN_OPEN, TERRAIN_MAP, TERRAIN_KIND_COUNT } TerrainKind;

// Replaces all stone. The map depends on the kind of world and is stretched to its size.
void terrain_build(Sim *s, TerrainKind terrain);

#endif
