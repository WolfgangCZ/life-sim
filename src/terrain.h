// Maps of stone
#ifndef TERRAIN_H
#define TERRAIN_H

#include "sim.h"

// Those from TERRAIN_SEAS on are for flat worlds and bring their own lights, currents and heat spots
typedef enum {
    TERRAIN_OPEN, TERRAIN_MAP, TERRAIN_WILD, TERRAIN_SEAS, TERRAIN_RIVER, TERRAIN_OASES, TERRAIN_CAVES, TERRAIN_WHIRLS, TERRAIN_MAZE, TERRAIN_KIND_COUNT
} TerrainKind;
typedef struct { const char *name, *about; } TerrainText;
extern const TerrainText TERRAINS[TERRAIN_KIND_COUNT];

// Replaces all stone. The map depends on the kind of world and is stretched to its size. The wild one is different for
// each seed of the world, and gives a flat world random currents. The others end those.
// Drawn currents and heat spots go too; a flat map brings its own heat spots, the ocean has its vents.
void terrain_build(Sim *s, TerrainKind terrain);
// The two parts of a wild map, for any seed
void terrain_new_rocks(Sim *s, uint32_t seed);
void terrain_new_lights(Sim *s, uint32_t seed);    // 2 to 6 of different strength and reach, for a flat world
void terrain_new_currents(Sim *s, uint32_t seed);  // in an ocean, the vents move
void terrain_new_heat(Sim *s, uint32_t seed);      // replaces the heat spots by 1 to 3 random ones, not in stone

#endif
