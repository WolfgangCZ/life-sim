// Simulation core. Units: 1 cell = 1 world unit, time in seconds, y points down.
#ifndef SIM_H
#define SIM_H

#include <stdbool.h>
#include <stdint.h>

// The world size is chosen at reset. Edges are connected: leaving on one side
// means entering on the opposite one.
#define WORLD_MIN 64
#define WORLD_MAX_W 1920
#define WORLD_MAX_H 1200

#define TILE 2         // spatial grid; must be at least 1 (the contact distance)
#define GROUND_TILE 4  // resolution of the energy stored in the ground; multiple of TILE
#define MAX_TILES ((WORLD_MAX_W / TILE) * (WORLD_MAX_H / TILE))
#define MAX_GROUND_TILES ((WORLD_MAX_W / GROUND_TILE) * (WORLD_MAX_H / GROUND_TILE))

// Creatures and food are processed in chunks of this size, the grid in stripes of rows.
// Both are fixed, so results do not depend on the number of threads.
#define CHUNK 512
#define STRIPE_ROWS 8
#define MAX_CHUNKS ((MAX_CREATURES + CHUNK - 1) / CHUNK + (MAX_FOOD + CHUNK - 1) / CHUNK)
#define MAX_STRIPES ((WORLD_MAX_H / TILE + STRIPE_ROWS - 1) / STRIPE_ROWS)

#define MAX_BODY_CELLS 32
#define MAX_CREATURES 100000
#define MAX_FOOD 200000
#define MAX_CELLS (MAX_CREATURES * MAX_BODY_CELLS)
#define MAX_ITEMS (MAX_CELLS + MAX_FOOD)

#define FOOD_RADIUS 0.3f  // cells have 0.5

#define SIM_DT (1.0f / 30.0f)

// Energy is counted in whole units, so nothing is lost to rounding and the order in which
// threads add it up does not matter.
typedef int32_t Energy;
#define ENERGY_ONE 262144  // units in 1.0 energy; one place can hold up to 8191
#define ENERGY(v) ((Energy)((v) * ENERGY_ONE))
static inline float energy_value(Energy e) { return (float)e / ENERGY_ONE; }

typedef enum { CELL_LEAF, CELL_MOUTH, CELL_THRUSTER, CELL_TYPE_COUNT } CellType;

typedef struct {
    const char *name;
    float mass;
    float build_cost;  // energy locked in the cell, becomes food on death
    float upkeep;      // energy per second
    uint8_t r, g, b;
    const char *description;  // shown in the inspector
} CellDef;

extern const CellDef CELL_DEFS[CELL_TYPE_COUNT];

typedef struct {
    int8_t x, y;   // position on the body's own lattice
    uint8_t type;  // CellType
    uint8_t dir;   // 0..3 quarter turns, used by directional cells
} Gene;

typedef struct {
    int count;
    Gene cells[MAX_BODY_CELLS];
} Genome;

// Everything a step needs for each creature. Genomes are stored separately.
typedef struct {
    float x, y, angle;
    float co, si;  // cos/sin of angle, kept in sync by the integrator
    float vx, vy, spin;
    float fx, fy, torque;  // accumulated during a step

    float inv_mass, inv_inertia;
    float com_x, com_y;  // centre of mass in lattice coordinates
    float radius;

    Energy energy, max_energy, birth_energy;
    float upkeep;
    float age, max_age;

    int cell_count;
    int first_cell;  // index into Sim.item_x / item_y
    int generation;
    uint32_t id;
    bool reaches_food;
} Body;

typedef struct { float x, y, vx, vy; Energy energy; } Food;

typedef struct {
    float light;          // how fast leaves work, 1 = normal
    float upkeep;         // upkeep multiplier
    float mutation_rate;  // chance that a child differs from its parent
} Params;

typedef struct {
    Params params;
    float width, height;     // world size
    int grid_w, grid_h;      // the same in TILEs
    int ground_w, ground_h;  // the same in GROUND_TILEs

    struct Jobs *jobs;

    uint64_t seed, rng;
    double time;
    uint64_t step;
    uint32_t next_id;
    long births, deaths;

    int creature_count;
    Body *bodies;
    Genome *genomes;
    Genome *eggs;             // already mutated child, waiting for energy and space
    Body *spare_bodies;       // targets when creatures are reordered
    Genome *spare_genomes, *spare_eggs;
    int order[MAX_CREATURES];
    uint8_t event[MAX_CREATURES];  // what happened to a creature in this step

    // Everything that takes up space: first all cells in creature order, then all food.
    // The owner is the creature, or ~index for food.
    int cell_count, item_count;
    float item_x[MAX_ITEMS], item_y[MAX_ITEMS];
    int item_tile[MAX_ITEMS];
    int item_owner[MAX_ITEMS];
    int items_by_stripe[MAX_ITEMS];
    int stripe_fill[MAX_CHUNKS][MAX_STRIPES];
    int stripe_start[MAX_STRIPES + 1];
    int chunk_first_item[MAX_CHUNKS + 1];

    // The same items sorted by tile: tile t owns [tile_start[t], tile_start[t + 1])
    int tile_start[MAX_TILES + 1];
    // Slightly longer than needed, because items are read in groups of four
    float sorted_x[MAX_ITEMS + 4], sorted_y[MAX_ITEMS + 4];
    int sorted_owner[MAX_ITEMS + 4];

    int food_count;
    Food food[MAX_FOOD];
    uint64_t food_claim[MAX_FOOD];  // closest mouth: distance and creature

    Energy ground[MAX_GROUND_TILES];         // free energy per ground tile
    int32_t ground_change[MAX_GROUND_TILES];  // collected during a step, then applied
} Sim;

typedef struct {
    int creatures, food, cells;
    int cells_by_type[CELL_TYPE_COUNT];
    int leaf_only, mouth_only, mixed, neither;  // by how they gain energy
    int movers;
    int max_generation;
    float avg_cells;
    double energy_living, energy_food, energy_ground;  // the sum never changes
} SimStats;

Sim *sim_create(uint64_t seed, int threads);  // threads: 0 = all cores
void sim_destroy(Sim *s);
// Keeps params. The size is clamped and rounded down to whole ground tiles.
void sim_reset(Sim *s, uint64_t seed, int width, int height, int creature_count);
void sim_spawn_random(Sim *s, int count);  // built from ground energy; fewer if it is poor
void sim_step(Sim *s);
SimStats sim_stats(const Sim *s);
int sim_threads(const Sim *s);
float sim_leaf_income(const Sim *s, float x, float y);  // energy per second for a leaf at this place

// Brings a coordinate that left the world by less than its size back in
static inline float wrap_position(float v, float size) {
    return v < 0 ? v + size : v >= size ? v - size : v;
}

// Shortest way between two coordinates, possibly across the edge
static inline float wrap_delta(float d, float size) {
    return d > size * 0.5f ? d - size : d < -size * 0.5f ? d + size : d;
}

// Not wrapped: may lie slightly outside when the body is at the edge
static inline void body_cell_position(const Body *b, const Gene *g, float *x, float *y) {
    float lx = g->x - b->com_x, ly = g->y - b->com_y;
    *x = b->x + lx * b->co - ly * b->si;
    *y = b->y + lx * b->si + ly * b->co;
}

#endif
