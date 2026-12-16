// Simulation core. Units: 1 cell = 1 world unit, time in seconds, y points down.
#ifndef SIM_H
#define SIM_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "dna.h"
#include "lineage.h"

// The world is a vertical slice of an ocean: y = 0 is the surface, y = height the floor. Left and
// right are connected. The size is chosen at reset.
#define WORLD_MIN 64
#define WORLD_MAX_W 1920
#define WORLD_MAX_H 1200

#define TILE 2         // spatial grid; must be at least 1 (the contact distance)
#define WATER_TILE 4  // resolution of the water: dissolved energy and flow; multiple of TILE
#define MAX_TILES ((WORLD_MAX_W / TILE) * (WORLD_MAX_H / TILE))
#define VENTS 3       // places on the floor where water is driven upwards
#define MAX_WATER_TILES ((WORLD_MAX_W / WATER_TILE) * (WORLD_MAX_H / WATER_TILE))

// Creatures and food are processed in chunks of this size, the grid in stripes of rows.
// Both are fixed, so results do not depend on the number of threads.
#define CHUNK 512
#define STRIPE_ROWS 8
#define MAX_CHUNKS ((MAX_CREATURES + CHUNK - 1) / CHUNK + (MAX_FOOD + CHUNK - 1) / CHUNK)
#define MAX_STRIPES ((WORLD_MAX_H / TILE + STRIPE_ROWS - 1) / STRIPE_ROWS)

#define MAX_CREATURES 100000
#define MAX_FOOD 200000
#define MAX_CELLS (MAX_CREATURES * MAX_BODY_CELLS)
#define MAX_ITEMS (MAX_CELLS + MAX_FOOD)

// What a cell does to others that touch it, in one byte: 1 to TOUCH_GRIP is how firmly it holds, the values above up
// to TOUCH_BITE how hard it bites, TOUCH_SHARP is a spike
#define TOUCH_GRIP 200
#define TOUCH_BITE 254
#define TOUCH_SHARP 255

#define FOOD_RADIUS 0.3f  // cells have 0.5

#define SIM_DT (1.0f / 30.0f)

// Energy is counted in whole units, so nothing is lost to rounding and the order in which
// threads add it up does not matter.
typedef int32_t Energy;
#define ENERGY_ONE 262144  // units in 1.0 energy; one place can hold up to 8191
#define ENERGY(v) ((Energy)((v) * ENERGY_ONE))
static inline float energy_value(Energy e) { return (float)e / ENERGY_ONE; }

typedef struct {
    float upkeep;      // energy per second
    float build_cost;  // energy locked in the cell, becomes food on death
    float storage;     // what it adds to the reserve the creature can hold
    float mass;
    float toughness;   // damage it withstands
} CellStats;

typedef struct {
    const char *name;
    CellStats normal;  // the numbers in use are in Params and can be changed at any time
    uint8_t r, g, b;
    const char *description;  // shown in the inspector
} CellDef;

extern const CellDef CELL_DEFS[CELL_TYPE_COUNT];

// Everything a step needs for each creature. DNA and body plans are stored separately.
typedef struct {
    float x, y, angle;
    float co, si;  // cos/sin of angle, kept in sync by the integrator
    float vx, vy, spin;
    float fx, fy, torque;  // accumulated during a step

    float inv_mass, inv_inertia;
    float com_x, com_y;  // centre of mass in lattice coordinates
    float radius;

    Energy energy, max_energy;
    Energy divide_at;  // divides when it has this much; depends on what the next child costs
    uint32_t conceived;  // number of children decided on so far, born or given up
    float push;        // how hard thrusters push that nothing is connected to, 0 to 1
    float upkeep;
    float effort;      // cost of pushing and holding per second in the last step, paid in the next one
    float age;
    float pace;        // how fast it gains energy, wears out, ages and heals; 1 = normal
    float dna_damage;  // grows with age and makes cells wear out faster, see Params.ageing

    int cell_count;
    int missing;     // cells lost and not grown back
    int first_cell;  // index into Sim.item_x / item_y
    int generation;
    uint32_t id;
    uint32_t parting_from;  // id of the parent, until the two have separated for the first time, then 0
    bool on_parent;         // whether they touched in this step
    bool reaches_food;
    bool injured;  // a cell broke in this step
    bool wired;  // has connections, so its signals matter
    bool acts_on_touch;  // has grab cells or mouths; how firmly they hold or bite is worked out whenever its cells are placed
} Body;

// What each type of cell cost when the creature was built. It is released again when a cell is lost,
// so changing the costs later creates no energy.
typedef struct { Energy of[CELL_TYPE_COUNT]; } Prices;

// All parts of one creature. The simulation keeps them in separate arrays.
typedef struct {
    Body body;
    BodyPlan plan;
    Wiring wiring;
    Dna dna;
    Prices prices;
} Creature;

// The output of each cell, from -1 to 1. Stays 0 in creatures without wires.
typedef struct {
    float of[MAX_BODY_CELLS];
    float nearness[MAX_BODY_CELLS], angle[MAX_BODY_CELLS];  // more outputs of eyes, eyespots and thrusters
} Signals;

static inline float wire_source(const Signals *s, Wire w) {
    return w.output == OUTPUT_MAIN ? s->of[w.from] : w.output == OUTPUT_NEAR ? s->nearness[w.from] : s->angle[w.from];
}

// What an eye can see: everything up to half_width on both sides of the middle, in radians, clockwise on the screen from the right
typedef struct {
    float range, middle, half_width;
} View;

// Food being digested in each mouth
typedef struct { Energy of[MAX_BODY_CELLS]; } Contents;

typedef struct { float of[MAX_BODY_CELLS]; } Damage;  // a cell breaks when it reaches its toughness

// Everything stored per creature, each kind in its own array: X(type, name)
#define CREATURE_ARRAYS(X) X(Body, bodies) X(BodyPlan, plans) X(Dna, dna) X(Wiring, wirings) \
    X(Signals, signals) X(Contents, contents) X(Damage, damage) X(Prices, prices) \
    X(int, lineage_of)  // index into lineages->slots

// One creature with everything stored about it
typedef struct {
#define X(type, name) type name;
    CREATURE_ARRAYS(X)
#undef X
} Specimen;

// Place behind all creatures for one that is only looked at. It is not part of the world.
#define EXHIBIT MAX_CREATURES

typedef struct {
    float x, y, vx, vy;
    float fx, fy;  // during a step
    Energy energy;
} Food;

// An ocean seen from the side, with light from above, or flat water seen from above, with lights in it
typedef enum { WORLD_OCEAN, WORLD_FLAT, WORLD_KIND_COUNT } WorldKind;

#define MAX_LIGHTS 8
typedef struct {
    float x, y;
    float strength, reach;  // these multiply Params.light and light_depth
} Light;

typedef struct {
    WorldKind world;      // set it with sim_set_world
    float light;          // strength where it is brightest, 1 = normal
    float light_depth;    // how far it reaches
    Light lights[MAX_LIGHTS];  // of a flat world; where they overlap, they add up
    int light_count;           // at least 1
    float flow;           // speed of the water above a vent, or of the currents in a flat world
    uint32_t currents;    // flat world: 0 = one whirl around the light, any other number = random currents, different for each
    float vent_x[VENTS];
    float heat_reach;     // how high above a vent the water is warm, or how far around the light in a flat world
    float upkeep;         // upkeep multiplier
    float food_half_life;  // seconds in which food loses half its energy to the water
    // Both multiply what the DNA of the parent says. The chance is the share of children that are changed. The impact,
    // at most 10 in the DNA, is how many random changes those get on average (at least 1), and how far traits move.
    float mutation_chance, mutation_impact;
    uint32_t locked;                   // bit t: every new creature has the following value for trait t
    float locked_traits[TRAIT_COUNT];
    int32_t newcomers;    // 1: creatures arise by themselves, 0: they do not, whatever the numbers below say
    float new_life;       // creatures that arise by themselves per minute and 1000 energy in cold water
    float new_life_cells; // the largest of them have this many cells
    float heat_boost;     // how many times more arise at full heat, on top of that
    float nudges;         // strength of small random pushes, like Brownian motion

    CellStats cells[CELL_TYPE_COUNT];
    float push_upkeep;    // energy per second of a thruster at full power, on top of the cell's own
    float wire_upkeep;    // energy per second and wire
    float neuron_time;    // seconds in which a memory follows its input, a rhythm swings once and a random neuron changes
    float divide_cost;    // energy used up per new cell, when dividing or growing back
    float digest_cost;    // share of the food that digesting uses up
    float digest_rate;    // energy a mouth digests per second
    float mouth_size;     // energy that fits in a mouth
    float leaf_rate;      // share of the tile's energy a leaf takes per second in light 1
    float water_spread;   // share of a difference between tiles levelled out per second
    float wear;           // damage per second to every cell
    float ageing;         // how much that grows per second of age
    float heal_rate;      // damage healed per second and cell
    float heal_cost;      // energy for healing a cell completely, as a share of what building it costs
    float pace_range;     // pace of the fastest bodies; the slowest have the inverse. Upkeep grows with its square
    float thrust;         // force of a thruster at full power
    float drag;           // how quickly things take on the speed of the water
    float spin_drag;
    float food_sink;      // speed at which food falls through still water
    float sink;           // the same for a body twice as heavy as water; one as heavy as water floats
    float spike_damage;   // per second and unit of force
    float bite;           // damage per second to a cell that is bitten
    float bite_upkeep;    // energy per second of biting at full strength, on top of the cell's own
    float sight;          // how far an eye sees that covers the largest area in all directions
    float branch_at;      // share of the body that differs when a child begins a new branch of its lineage; only for the statistics
    float parting;        // force per touching cell that moves a child off its parent
    float grip;           // force that holds what a grab cell touches, at full strength
    float grip_upkeep;    // energy per second of holding at full strength, on top of the cell's own
    float sight_cost;     // energy per second of an eye that covers the largest area
} Params;

typedef struct {
    Params params;        // may be changed between steps
    Params measured;      // those the bodies were last measured with
    float width, height;     // world size
    int grid_w, grid_h;      // the same in TILEs
    int water_w, water_h;  // the same in WATER_TILEs

    struct Jobs *jobs;
    Lineages *lineages;

    uint64_t seed, rng;
    double time;
    uint64_t step;
    uint32_t next_id;
    long births, deaths, cells_lost;
    long arisen;                 // out of the water, not born
    long starved, aged, killed;  // the deaths by cause

    int creature_count;
    // plans holds the living body, which can lose cells. The DNA still describes all of it.
#define X(type, name) type *name, *spare_##name;  // spare: target when creatures are reordered
    CREATURE_ARRAYS(X)
#undef X
    int order[MAX_CREATURES];
    uint8_t event[MAX_CREATURES];  // what happened to a creature in this step
    int bitten_by[MAX_CREATURES];   // who bit off what it lost in this step, or -1

    // Everything that takes up space: first all cells in creature order, then all food.
    // The owner is the creature, or ~index for food.
    int cell_count, item_count;
    float item_x[MAX_ITEMS], item_y[MAX_ITEMS];
    int item_tile[MAX_ITEMS];
    int item_owner[MAX_ITEMS];
    uint8_t item_touch[MAX_ITEMS];  // what it does to others, see TOUCH_GRIP
    uint8_t item_stripe[MAX_ITEMS];  // which stripe of tile rows it is in
    int items_by_stripe[MAX_ITEMS];
    int stripe_fill[MAX_CHUNKS][MAX_STRIPES];
    int stripe_start[MAX_STRIPES + 1];
    int chunk_first_item[MAX_CHUNKS + 1];

    // The same items sorted by tile: tile t owns [tile_start[t], tile_start[t + 1])
    int tile_start[MAX_TILES + 1];
    // Slightly longer than needed, because items are read in groups of eight
    float sorted_x[MAX_ITEMS + 8], sorted_y[MAX_ITEMS + 8];
    int sorted_owner[MAX_ITEMS + 8];
    uint8_t sorted_touch[MAX_ITEMS];

    int food_count;
    Food food[MAX_FOOD];
    uint64_t food_claim[MAX_FOOD];  // closest mouth: distance and creature

    Energy water[MAX_WATER_TILES];         // free energy per water tile
    int32_t water_change[MAX_WATER_TILES];  // collected during a step, then applied

    // Stone fills whole water tiles. It holds no energy and no water flows through it. Change it with sim_set_stone.
    uint8_t stone[MAX_WATER_TILES];
    int stone_count;
    uint8_t near_stone[MAX_WATER_TILES];  // whether it or a tile around it is stone
    int beside_stone[MAX_WATER_TILES];    // for stone: the closest tile that is not
    int stone_part[MAX_WATER_TILES + WORLD_MAX_W / WATER_TILE];  // at the tile corners: which connected piece, 0 = none
    int stone_parts;
    float detour[MAX_WATER_TILES + WORLD_MAX_W / WATER_TILE];    // what stone changes in the stream function
    int detour_row;  // 0 or 1: which rows are being worked out

    float heat[MAX_WATER_TILES];  // 0 = cold, 1 = at the mouth of the strongest vent. Like light, it is not energy.

    // Stream function at the tile corners. Water flows along its contour lines, so it can neither
    // pile up nor run out anywhere. The flow through a tile side is the difference of its ends.
    float stream[MAX_WATER_TILES + WORLD_MAX_W / WATER_TILE];
    float drawn[MAX_WATER_TILES + WORLD_MAX_W / WATER_TILE];  // the part of it that was drawn by hand, see sim_draw_current
    bool has_drawn;
} Sim;

typedef struct {
    int creatures, food, cells;
    int cells_by_type[CELL_TYPE_COUNT];
    int leaf_only, mouth_only, mixed, neither;  // by how they gain energy
    int movers;
    int wired;  // with at least one connection
    int max_generation;
    float avg_cells;
    double energy_living, energy_food, energy_water;  // the sum never changes
} SimStats;

Sim *sim_create(uint64_t seed, int threads);  // threads: 0 = all cores
Params sim_normal_params(WorldKind world);  // for a world of 640 x 400
// Changes the light, the flow and how things sink to what is normal there. Other numbers stay, and so does what lives.
void sim_set_world(Sim *s, WorldKind world);
void sim_destroy(Sim *s);
// Keeps params, stone and drawn currents; these, the light and the vents are scaled with the world. The size is clamped and rounded down to whole water tiles.
void sim_reset(Sim *s, uint64_t seed, int width, int height, int creature_count);
// Puts stone where the map, with a byte for each water tile, is not 0, and removes it elsewhere. New stone dissolves what
// it covers, and the energy from there spreads over all the water. Returns false if it would leave too little water.
bool sim_set_stone(Sim *s, const uint8_t *map);
// The same along a line, as wide as a brush. A radius of 0 is one tile.
bool sim_paint_stone(Sim *s, float x0, float y0, float x1, float y1, float radius, bool stone);
// Makes the water along a line flow in its direction, on top of the currents that are there anyway. It returns on both
// sides. Drawing again does not add up. A speed of 0 calms what was drawn there.
void sim_draw_current(Sim *s, float x0, float y0, float x1, float y1, float radius, float speed);
void sim_clear_drawn(Sim *s);
void sim_spawn_random(Sim *s, int count);  // built from water energy; fewer if it is poor
// For experiments: these bring new energy into the world. The first cell goes to (x, y), not rotated.
bool sim_place(Sim *s, const Dna *dna, float x, float y, Energy energy);
void sim_drop_food(Sim *s, float x, float y, Energy energy);
void sim_step(Sim *s);
SimStats sim_stats(const Sim *s);
int sim_threads(const Sim *s);
float sim_leaf_income(const Sim *s, float x, float y);  // energy per second for a leaf at this place
float sim_input(const Sim *s, int creature, int cell, Input input);  // what arrives at a cell right now, -1 to 1
View sim_view(const Sim *s, int creature, int eye);
void sim_copy(const Sim *s, int creature, Specimen *copy);
void sim_exhibit(Sim *s, const Specimen *copy);  // until the next step, everything that reads a creature can read EXHIBIT
Specimen sim_newborn(const Sim *s, const Dna *dna);  // what this DNA grows into

// For x only: brings a coordinate that left the world by less than its size back in
static inline float wrap_position(float v, float size) {
    return v < 0 ? v + size : v >= size ? v - size : v;
}

// For x only: shortest way between two coordinates, possibly across the edge
static inline float wrap_delta(float d, float size) {
    return d > size * 0.5f ? d - size : d < -size * 0.5f ? d + size : d;
}

static inline float light_left(float away, float reach) {
    float left = 1.0f - away / reach;
    return left < 0.0f ? 0.0f : left > 1.0f ? 1.0f : left;
}

// Full strength at the surface, or at each light of a flat world, fading to nothing at light_depth
static inline float sim_light(const Sim *s, float x, float y) {
    const Params *p = &s->params;
    if (p->world == WORLD_OCEAN) return p->light * light_left(y, p->light_depth);
    float sum = 0;
    for (int i = 0; i < p->light_count; i++) {
        const Light *l = &p->lights[i];
        float dx = wrap_delta(x - l->x, s->width), dy = y - l->y;
        sum += l->strength * light_left(sqrtf(dx * dx + dy * dy), p->light_depth * l->reach);
    }
    return p->light * sum;
}

static inline void water_velocity(const Sim *s, float x, float y, float *vx, float *vy) {
    int i = (int)(x / WATER_TILE), j = (int)(y / WATER_TILE);
    i = i < 0 ? 0 : i >= s->water_w ? s->water_w - 1 : i;
    j = j < 0 ? 0 : j >= s->water_h ? s->water_h - 1 : j;
    float fx = x / WATER_TILE - i, fy = y / WATER_TILE - j;
    const float *top = &s->stream[j * s->water_w], *bottom = top + s->water_w;
    int right = i + 1 < s->water_w ? i + 1 : 0;
    float through_left = bottom[i] - top[i], through_right = bottom[right] - top[right];
    float through_top = top[i] - top[right], through_bottom = bottom[i] - bottom[right];
    *vx = (through_left + (through_right - through_left) * fx) / WATER_TILE;
    *vy = (through_top + (through_bottom - through_top) * fy) / WATER_TILE;
}

// Not wrapped: may lie slightly outside when the body is at the edge
static inline void body_cell_position(const Body *b, const BodyCell *cell, float *x, float *y) {
    float lx = cell->x - b->com_x, ly = cell->y - b->com_y;
    *x = b->x + lx * b->co - ly * b->si;
    *y = b->y + lx * b->si + ly * b->co;
}

#endif
