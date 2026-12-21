// Simulation core. Units: 1 cell = 1 world unit, time in seconds, y points down.
#ifndef SIM_H
#define SIM_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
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
#define MAX_VENTS 8   // places on the floor where water is driven upwards
#define MAX_WATER_TILES ((WORLD_MAX_W / WATER_TILE) * (WORLD_MAX_H / WATER_TILE))

// Creatures and food are processed in chunks of this size, the grid in stripes of rows.
// Both are fixed, so results do not depend on the number of threads.
#define CHUNK 512
#define STRIPE_ROWS 8
#define MAX_CREATURE_CHUNKS ((MAX_CREATURES + CHUNK - 1) / CHUNK)
#define MAX_CHUNKS (MAX_CREATURE_CHUNKS + (MAX_FOOD + CHUNK - 1) / CHUNK)
#define MAX_STRIPES ((WORLD_MAX_H / TILE + STRIPE_ROWS - 1) / STRIPE_ROWS)

#define MAX_CREATURES 100000
#define MAX_FOOD 200000
// Every chunk of creatures has places for all the cells it could have, so that no chunk has to wait for the ones
// before it to learn where its items go. The food follows the last chunk that is in use.
#define CHUNK_ITEMS (CHUNK * MAX_BODY_CELLS)
#define MAX_ITEMS (MAX_CREATURE_CHUNKS * CHUNK_ITEMS + MAX_FOOD)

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
    float sunburn;     // share of the light damage it takes, see Params.sunburn
} CellStats;

typedef struct {
    const char *name;
    CellStats normal;  // the numbers in use are in Params and can be changed at any time
    uint8_t r, g, b;
    const char *description;  // shown in the inspector
} CellDef;

extern const CellDef CELL_DEFS[CELL_TYPE_COUNT];

// Everything a step needs for each creature but its cells. DNA and traits are stored separately.
// Speed: a body is exactly two lines of memory (see BODY_LINE), and which half a number is in matters. The first is
// all that placing its cells and creatures that touch it read, and it changes only when the body moves. Acting writes
// only to the second. So a step brings far less memory to the processor, and threads that work on neighbours do not
// take each other's lines away. Put new numbers where they are used, and keep both halves full lines.
#define BODY_LINE 64
typedef struct {
    float x, y, angle;
    float co, si;  // cos/sin of angle, kept in sync by the integrator
    float vx, vy, spin;
    float com_x, com_y;  // centre of mass in lattice coordinates
    float grip, bite;    // how firmly grab cells hold and how hard mouths bite that nothing is connected to, 0 to 1
    uint32_t id;
    uint32_t parting_from;  // id of the parent, until the two have separated for the first time, then 0
    int generation;
    uint8_t cell_count;
    uint8_t missing;     // cells lost and not grown back
    bool wired;          // has connections, so its signals matter
    bool touch_wired;    // something is connected to one of its grab cells or mouths, see touch_of

    float fx, fy, torque;  // accumulated during a step
    float inv_mass, inv_inertia;
    Energy energy, max_energy;
    Energy divide_at;  // divides when it has this much; depends on what the next child costs
    uint32_t conceived;  // number of children decided on so far, born or given up
    float push;        // how hard thrusters push that nothing is connected to, 0 to 1
    float upkeep;
    float effort;      // cost of pushing and holding per second in the last step, paid in the next one
    float age;
    float pace;        // how fast it gains energy, wears out, ages and heals; 1 = normal
    float dna_damage;  // grows with age and makes cells wear out faster, see Params.ageing
    bool on_parent;    // whether it touched its parent in this step
    bool reaches_food;
    bool injured;      // a cell broke in this step
} Body;
_Static_assert(sizeof(Body) == 2 * BODY_LINE && offsetof(Body, fx) == BODY_LINE, "a body is two lines of memory");

// How far the cells of a body reach from its middle at most: they are connected, and none is farther than MAX_OFFSET
// from the first. Costs nothing, so it serves to leave out what is out of sight. sim_radius gives the real distance.
static inline float body_reach(const Body *b) {
    float across = b->cell_count - 1.0f, most = 2.83f * MAX_OFFSET;
    return (across < most ? across : most) + 0.71f;
}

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

// The output of each cell, from -1 to 1. Stays 0 in creatures without wires, and for cells that are not there.
// The arrays are in the order of Output.
typedef struct {
    float of[MAX_BODY_CELLS];
    float nearness[MAX_BODY_CELLS], angle[MAX_BODY_CELLS], kin[MAX_BODY_CELLS];  // more outputs of eyes, eyespots, vanes and thrusters
} Signals;
_Static_assert(offsetof(Signals, kin) == OUTPUT_KIN * sizeof(float) * MAX_BODY_CELLS, "the outputs lie in their order");

static inline float wire_source(const Signals *s, Wire w) { return ((const float *)s)[w.output * MAX_BODY_CELLS + w.from]; }

// What an eye can see: everything up to half_width on both sides of the middle, in radians, clockwise on the screen from the right
typedef struct {
    float range, middle, half_width;
} View;

// One cell of a living body: what the DNA made it, and what has happened to it since.
// Speed: everything about a cell lies together, and five cells fill one line of memory (see BODY_LINE). Most
// creatures are no larger, so a step reads one line for all their cells.
typedef struct {
    int8_t x, y;      // these four as in BodyCell
    uint8_t type;
    uint8_t setting;
    float damage;     // it breaks when this reaches its toughness
    Energy content;   // food being digested, in mouths
} Cell;

// The living body, which can lose cells. Body.cell_count says how many it has. Places that are not in use must be 0,
// here, in Signals and in the wires of a Wiring: copy_reordered moves only the part in use.
typedef struct { Cell of[MAX_BODY_CELLS]; } Cells;
_Static_assert(sizeof(Cells) % BODY_LINE == 0, "the cells of a creature begin where a line of memory begins");

typedef struct { float of[TRAIT_COUNT]; } Traits;

// Everything stored per creature, each kind in its own array: X(type, name).
// Speed: the three large ones are mostly empty, and what is not in use in them is 0. When creatures are sorted
// in memory, only the part in use is moved (see copy_reordered), so they are listed apart. Anything new is moved
// whole and goes into the first list.
#define CREATURE_ARRAYS_WHOLE(X) X(Body, bodies) X(Traits, traits) X(Dna, dna) X(Prices, prices) \
    X(int, lineage_of)  // index into lineages->slots
#define CREATURE_ARRAYS(X) CREATURE_ARRAYS_WHOLE(X) X(Cells, cells) X(Wiring, wirings) X(Signals, signals)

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
    float sink;  // how much heavier than water the cell was that it came from: it sinks like that cell, or rises if below 0
} Food;

// An ocean seen from the side, with light from above, or flat water seen from above, with lights in it
typedef enum { WORLD_OCEAN, WORLD_FLAT, WORLD_KIND_COUNT } WorldKind;

#define MAX_LIGHTS 16
// A spot shines from one point, a bar from a line, a ring from a circle, a box from all of a rectangle. Light fades with
// the distance from the nearest point of it.
typedef enum { LIGHT_SPOT, LIGHT_BAR, LIGHT_RING, LIGHT_BOX, LIGHT_SHAPES } LightShape;
typedef struct {
    float x, y;             // its middle, or the middle of the circle it goes around
    float strength, reach;  // these multiply Params.light and light_depth
    int32_t shape;          // LightShape
    float size;             // bar and box: its length, ring: its radius
    float angle;            // bar and box: in degrees, clockwise on the screen from the right
    float width;            // box: how wide it is across the angle
    float orbit;            // radius of the circle it goes around; 0: it stays
    float orbit_time;       // seconds for one round, clockwise; below 0 the other way
    // Worked out by sim_place_lights: the direction of angle and where it is now
    float ux, uy, cx, cy;
} Light;

// Currents and whirls drawn by hand, each on its own, so that they can be changed later. Water flows in from both sides
// and back, so nothing piles up. A swinging one turns around and back within its swing time, like a tide.
#define MAX_STREAMS 32
typedef enum { STREAM_LINE, STREAM_WHIRL, STREAM_KINDS } StreamKind;
typedef struct {
    int32_t kind;          // StreamKind
    float x0, y0, x1, y1;  // a line flows from the first point to the second; a whirl turns around the first
    float width;           // line: how far to the sides it reaches; whirl: its radius, fastest at 0.7 of it
    float speed;           // whirl: clockwise on the screen, below 0 the other way
    float swing;           // seconds for once back and forth; 0: steady
} Stream;

// Warm places drawn by hand, on top of the heat of the vents or lights. Heat is not energy, see Sim.heat.
#define MAX_HEAT_SPOTS 16
typedef struct { float x, y, radius, strength; } HeatSpot;

// Places drawn by hand where pieces of food form by themselves, at random spots inside the circle. Each piece is paid for
// by the water where it forms, so where that is empty none do.
#define MAX_FOOD_SPRINGS 16
typedef struct {
    float x, y, radius;
    float rate;   // pieces per minute
    float piece;  // energy of each
} FoodSpring;

typedef struct {
    WorldKind world;      // set it with sim_set_world
    int32_t wrap_y;       // flat world: 1 = what leaves at the top comes back at the bottom, like at the sides. Set it with sim_set_wrap.
    float light;          // strength where it is brightest, 1 = normal
    float light_depth;    // how far it reaches
    Light lights[MAX_LIGHTS];  // of a flat world; where they overlap, they add up
    int light_count;           // at least 1
    int32_t shading;      // 1: cells take light from what lies behind them, 0: they do not, whatever the next number says
    float shade;          // share of the light that a layer of cells, one cell thick, takes from what lies behind it
    float shade_reach;    // how far behind the cells half of their shade is gone again, because light from the sides fills it in
    float flow;           // speed of the water above a vent, or of the currents in a flat world
    uint32_t currents;    // flat world: 0 = one whirl around the light, any other number = random currents, different for each
    int32_t vent_count;   // ocean: at least 1
    float vent_x[MAX_VENTS];
    float vent_strength[MAX_VENTS];  // multiplies flow and heat above this vent
    float heat_reach;     // how high above a vent the water is warm, or how far around the light in a flat world
    float day;            // seconds of a day and a night together; all light follows it. 0: always day.
    Stream streams[MAX_STREAMS];  // change them with sim_streams_changed afterwards
    int32_t stream_count;
    HeatSpot heat_spots[MAX_HEAT_SPOTS];
    int32_t heat_spot_count;
    FoodSpring food_springs[MAX_FOOD_SPRINGS];
    int32_t food_spring_count;
    float upkeep;         // upkeep multiplier
    float food_half_life;  // seconds in which food loses half its energy to the water
    // Both multiply what the DNA of the parent says. The chance is the share of children that are changed. The impact,
    // at most 10 in the DNA, is how many random changes those get on average (at least 1), and how far traits move.
    float mutation_chance, mutation_impact;
    uint32_t locked;                   // bit t: every new creature has the following value for trait t
    float locked_traits[TRAIT_COUNT];
    uint32_t left_out;    // bit t: cells of type t are not built in creatures born or grown from now on; their genes stay
    int32_t body_kept;    // 1: children get the DNA string of their parent unchanged, only traits mutate
    int32_t newcomers;    // 1: creatures arise by themselves, 0: they do not, whatever the numbers below say
    float new_life;       // creatures that arise by themselves per minute and 1000 energy in cold water
    float new_life_cells; // the largest of them have this many cells
    float new_life_min_cells;  // and the smallest this many
    float new_life_wiring;     // they have up to this many random connections per cell; at 0 none at all
    uint32_t new_life_types;   // bit t: their cells can be of type t
    float new_life_until;      // none arise while there are this many creatures or more; below 1: no limit
    int32_t new_life_basic;    // 1: those that arise, by themselves or with sim_spawn_random, are the basic creature, see sim_basic_dna
    float heat_boost;     // how many times more arise at full heat, on top of that

    CellStats cells[CELL_TYPE_COUNT];
    float push_upkeep;    // energy per second of a thruster at full power, on top of the cell's own
    float wire_upkeep;    // energy per second and wire
    float neuron_time;    // seconds in which a memory follows its input, a rhythm swings once and a random neuron changes
    float divide_cost;    // energy used up per child, whatever its size, and per cell that grows back
    float digest_cost;    // share of the food that digesting uses up
    float digest_rate;    // energy a mouth digests per second
    float mouth_size;     // energy that fits in a mouth
    float leaf_rate;      // share of the tile's energy a leaf takes per second in light 1
    float water_spread;   // share of a difference between tiles levelled out per second
    float wear;           // damage per second to a cell with all four sides open to the water; a cell of its own body on a side keeps a quarter out
    float sunburn;        // more of it in light 1, for a cell type that takes all of the light damage; it comes in the same way
    float ageing;         // how much the wear grows per second of age
    float heal_rate;      // damage healed per second and cell
    float heal_cost;      // energy for healing a cell completely, as a share of what building it costs
    float pace_range;     // pace of the fastest bodies; the slowest have the inverse. Upkeep grows with its square
    float thrust;         // force of a thruster at full power
    float drag;           // how quickly things take on the speed of the water
    float spin_drag;
    float sink;           // speed at which a body twice as heavy as water falls through still water; one as heavy as water floats
    float spike_damage;   // per second and unit of force
    float bite;           // damage per second to a cell that is bitten
    float bite_upkeep;    // energy per second of biting at full strength, on top of the cell's own
    float sight;          // how far an eye sees that covers the largest area in all directions
    float branch_at;      // share of the body that differs when a child begins a new branch of its lineage; only for the statistics
    float parting;        // force per touching cell that moves a child off its parent
    float grip;           // force that holds what a grab cell touches, at full strength
    float grip_upkeep;    // energy per second of holding at full strength, on top of the cell's own
    float sight_cost;     // energy per second of an eye that covers the largest area
    float chemo_rate;     // share of the tile's energy a chemo cell takes per second at heat 1
    float bladder_lift;   // how much heavier or lighter than water a bladder gets when full or empty
    float bladder_upkeep; // energy per second of keeping a bladder full or empty, on top of the cell's own
    float kin_range;      // two creatures whose marks differ by this much or more are not alike at all, see TRAIT_MARK
} Params;

// The parts of a step, in the order in which they run: X(name, description). See Sim.part_seconds.
#define STEP_PARTS(X) \
    X(PART_FOOD_DECAY, "food decays (every 15 steps)") X(PART_FLOW, "currents and heat (every 15 steps)") \
    X(PART_WATER, "water moves (every 5 steps)") X(PART_REORDER, "creatures are sorted in memory (every 30 steps)") \
    X(PART_PLACE, "cells are placed") X(PART_PLACE_FOOD, "food is placed") \
    X(PART_STRIPES, "items are handed to stripes") X(PART_SORT, "stripes are sorted by tile") \
    X(PART_SHADE, "shade is cast (every 15 steps)") \
    X(PART_ACT, "creatures act") X(PART_PUSH_FOOD, "food is pushed") X(PART_MOVE_FOOD, "food moves") \
    X(PART_FINISH, "creatures eat, wear and move") X(PART_APPLY_WATER, "changes reach the water") \
    X(PART_EVENTS, "births, lost cells and deaths") X(PART_ARISE, "new life and lineages")
typedef enum {
#define X(name, description) name,
    STEP_PARTS(X)
#undef X
    STEP_PART_COUNT
} StepPart;
extern const char *const STEP_PART_NAMES[STEP_PART_COUNT];

typedef struct {
    Params params;        // may be changed between steps
    Params measured;      // those the bodies were last measured with
    float width, height;     // world size
    int grid_w, grid_h;      // the same in TILEs
    int water_w, water_h;  // the same in WATER_TILEs
    // Whether the top and the bottom meet, see Params.wrap_y. If so, wrap_h is the height, else so large that
    // wrap_delta(dy, wrap_h) changes nothing, and top_edge and bottom_edge are where touch_edges pushes back.
    bool wraps;
    float wrap_h, top_edge, bottom_edge;

    struct Jobs *jobs;
    Lineages *lineages;

    uint64_t seed, rng;
    double time;
    uint64_t step;
    bool timed;                             // set it to have the steps measured
    double part_seconds[STEP_PART_COUNT];   // how long each part of the steps took so far
    double lap;
    uint32_t next_id;
    long births, deaths, cells_lost;
    long arisen;                 // out of the water, not born
    long starved, aged, killed;  // the deaths by cause

    int creature_count;
    // cells holds the living body, which can lose cells. The DNA still describes all of it.
#define X(type, name) type *name, *spare_##name;  // spare: target when creatures are reordered
    CREATURE_ARRAYS(X)
#undef X
    int order[MAX_CREATURES];
    uint16_t reorder_keys[MAX_CREATURES];
    uint8_t event[MAX_CREATURES];  // what happened to a creature in this step
    int bitten_by[MAX_CREATURES];   // who bit off what it lost in this step, or -1
    Creature *children;             // those about to be born in this step, see carry_out_division
    int to_plan[MAX_CREATURES], to_plan_count;  // those whose division has to be planned again, see plan_later

    // Everything that takes up space: first all cells in creature order, then all food. Between the chunks of
    // creatures there are places that are not in use, see CHUNK_ITEMS. The owner is the creature, or ~index for food.
    int item_count;   // how many there are
    int food_items;   // where the food begins
    int first_cell[MAX_CREATURES];  // where the cells of each creature begin
    float item_x[MAX_ITEMS], item_y[MAX_ITEMS];
    int item_tile[MAX_ITEMS];
    int item_owner[MAX_ITEMS];
    uint8_t item_touch[MAX_ITEMS];  // what it does to others, see TOUCH_GRIP
    uint8_t item_stripe[MAX_ITEMS];  // which stripe of tile rows it is in
    int items_by_stripe[MAX_ITEMS];
    int chunk_items[MAX_CHUNKS];     // how many items each chunk of creatures or food has
    int chunk_stripes[MAX_CHUNKS][2];  // the first and the last stripe that any of them is in
    int stripe_fill[MAX_CHUNKS][MAX_STRIPES];
    int stripe_start[MAX_STRIPES + 1];

    // The same items sorted by tile: tile t owns [tile_start[t], tile_start[t + 1])
    int tile_start[MAX_TILES + 1];
    // Slightly longer than needed, because items are read in groups of eight
    float sorted_x[MAX_ITEMS + 8], sorted_y[MAX_ITEMS + 8];
    int sorted_owner[MAX_ITEMS + 8];
    uint8_t sorted_touch[MAX_ITEMS];

    // How much of the light is left in each tile after the cells it passed on its way there, see update_shade
    bool shaded;                     // whether shade[] is up to date and in use
    float shade[MAX_TILES];
    uint8_t shade_cells[MAX_TILES];  // how many cells each tile holds
    float shade_lit[MAX_TILES], shade_all[MAX_TILES];  // flat world: the light of all lamps that arrives, and that would without cells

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
    float drawn[MAX_WATER_TILES + WORLD_MAX_W / WATER_TILE];  // the part of it from Params.streams that do not swing
    bool has_drawn;  // some streams are there
    float daylight;  // 0 to 1: how much of the light shines now, see Params.day
} Sim;

typedef struct {
    int creatures, food, cells;
    int cells_by_type[CELL_TYPE_COUNT];
    int leaf_only, mouth_only, mixed, neither;  // by how they gain energy: leaf_only have leaves or chemo cells and no mouth
    int movers;
    int wired;  // with at least one connection
    int wires;  // connections of all creatures together
    int by_size[5];  // creatures with 1, 2, 3 to 4, 5 to 8 and more cells
    float avg_traits[TRAIT_COUNT];
    int max_generation;
    float avg_cells;
    double energy_living, energy_food, energy_water;  // the sum never changes
} SimStats;

Sim *sim_create(uint64_t seed, int threads);  // threads: 0 = all cores
Params sim_normal_params(WorldKind world);  // for a world of 640 x 400
// Changes the light, the flow and how things sink to what is normal there. Other numbers stay, and so does what lives.
void sim_set_world(Sim *s, WorldKind world);
// Makes the top and the bottom of a flat world meet, or not. An ocean has a surface and a floor anyway.
void sim_set_wrap(Sim *s, bool wrap);
void sim_destroy(Sim *s);
// Keeps params, stone and drawn currents; these, the light and the vents are scaled with the world. The size is clamped and rounded down to whole water tiles.
void sim_reset(Sim *s, uint64_t seed, int width, int height, int creature_count);
// Puts stone where the map, with a byte for each water tile, is not 0, and removes it elsewhere. New stone dissolves what
// it covers, and the energy from there spreads over all the water. Returns false if it would leave too little water.
bool sim_set_stone(Sim *s, const uint8_t *map);
// The same along a line, as wide as a brush. A radius of 0 is one tile.
bool sim_paint_stone(Sim *s, float x0, float y0, float x1, float y1, float radius, bool stone);
// Adds a stream to Params.streams and makes the water flow so: along a line in its direction, or around a point,
// clockwise on the screen if the speed is above 0. Returns its number, or -1 if there are too many.
int sim_add_current(Sim *s, float x0, float y0, float x1, float y1, float width, float speed);
int sim_add_whirl(Sim *s, float x, float y, float radius, float speed);
void sim_streams_changed(Sim *s);  // after Params.streams were changed, moved or removed
void sim_clear_drawn(Sim *s);      // removes all streams
// Works out where the lights are now and how bright the day is. sim_step does it; call it after changing lights.
void sim_place_lights(Sim *s);
void sim_spawn_random(Sim *s, int count);  // built from water energy; fewer if it is poor. Basic ones with Params.new_life_basic
// The basic creature, built by hand: a thruster, an eye for food and a mouth for food in a row. The eye looks ahead through
// the mouth and turns the thruster the opposite way, so the mouth swings to the nearest food it sees.
Dna sim_basic_dna(void);
// For experiments: these bring new energy into the world. The first cell goes to (x, y), not rotated.
bool sim_place(Sim *s, const Dna *dna, float x, float y, Energy energy);
void sim_drop_food(Sim *s, float x, float y, Energy energy, float weight);  // weight: 1 floats, 2 sinks like a body twice as heavy as water
void sim_step(Sim *s);
// The whole world as bytes, so that it goes on exactly as it would have after sim_load. Only this version of the
// program reads them. free() the result; NULL if there is no memory.
void *sim_save(const Sim *s, size_t *size);
// Returns false, and leaves the world as it was, if the bytes are not a world saved by this version
bool sim_load(Sim *s, const void *data, size_t size);
void sim_settle_loaded(Sim *s);  // for sim_load: works out what follows from the loaded state
SimStats sim_stats(const Sim *s);
int sim_threads(const Sim *s);
float sim_radius(const Sim *s, int creature);  // how far its cells reach from its middle
int sim_open_sides(const Sim *s, int creature, int cell);  // how many of its four sides have no cell of its own body beside them
float sim_cell_wear(const Sim *s, int creature, int cell);  // damage per second from the water, the light and age, before healing
// A living body in the form in which the DNA describes one: a copy, for everything that is not in a hurry
BodyPlan living_plan(const Body *b, const Cells *cells, const Traits *traits);
BodyPlan sim_plan(const Sim *s, int creature);
float sim_leaf_income(const Sim *s, float x, float y);  // energy per second for a leaf at this place
float sim_input(const Sim *s, int creature, int cell, Input input);  // what arrives at a cell right now, -1 to 1
View sim_view(const Sim *s, int creature, int eye);
void sim_copy(const Sim *s, int creature, Specimen *copy);
void sim_exhibit(Sim *s, const Specimen *copy);  // until the next step, everything that reads a creature can read EXHIBIT
Specimen sim_newborn(const Sim *s, const Dna *dna);  // what this DNA grows into

// For x, and for y where Sim.wraps: brings a coordinate that left the world by less than its size back in
static inline float wrap_position(float v, float size) {
    return v < 0 ? v + size : v >= size ? v - size : v;
}

// For x, and for y with size Sim.wrap_h: shortest way between two coordinates, possibly across the edge
static inline float wrap_delta(float d, float size) {
    return d > size * 0.5f ? d - size : d < -size * 0.5f ? d + size : d;
}

static inline float light_left(float away, float reach) {
    float left = 1.0f - away / reach;
    return left < 0.0f ? 0.0f : left > 1.0f ? 1.0f : left;
}

// Sets the direction of a light from its angle, and its place now from the circle it goes around. sim_place_lights
// does it for all lights.
static inline void light_aim(Light *l, double time) {
    l->ux = cosf(l->angle * 0.0174532925f);
    l->uy = sinf(l->angle * 0.0174532925f);
    l->cx = l->x;
    l->cy = l->y;
    if (l->orbit > 0 && l->orbit_time != 0) {
        double turns = time / l->orbit_time;
        float a = (float)(6.283185307179586 * (turns - floor(turns)));
        l->cx += l->orbit * cosf(a);
        l->cy += l->orbit * sinf(a);
    }
}

static inline float clamp_half(float v, float half) { return v < -half ? -half : v > half ? half : v; }

// (dx, dy) goes in as where a place lies from the middle of a light, and comes out as where it lies from the nearest
// point of the light
static inline void light_offset(const Light *l, float *dx, float *dy) {
    if (l->shape == LIGHT_BAR) {
        float along = clamp_half(*dx * l->ux + *dy * l->uy, 0.5f * l->size);
        *dx -= along * l->ux;
        *dy -= along * l->uy;
    } else if (l->shape == LIGHT_BOX) {
        float along = clamp_half(*dx * l->ux + *dy * l->uy, 0.5f * l->size);
        float across = clamp_half(-*dx * l->uy + *dy * l->ux, 0.5f * l->width);
        *dx -= along * l->ux - across * l->uy;
        *dy -= along * l->uy + across * l->ux;
    } else if (l->shape == LIGHT_RING) {
        float d = sqrtf(*dx * *dx + *dy * *dy);
        if (d < 1e-6f) {  // the very middle: all of the ring is as far
            *dx = l->size;
            return;
        }
        float k = (d - l->size) / d;
        *dx *= k;
        *dy *= k;
    }
}

// Full strength at the surface, or at each light of a flat world, fading to nothing at light_depth. At night less.
static inline float sim_light(const Sim *s, float x, float y) {
    const Params *p = &s->params;
    if (p->world == WORLD_OCEAN) return p->light * light_left(y, p->light_depth) * s->daylight;
    float sum = 0;
    for (int i = 0; i < p->light_count; i++) {
        const Light *l = &p->lights[i];
        float dx = wrap_delta(x - l->cx, s->width), dy = wrap_delta(y - l->cy, s->wrap_h);
        light_offset(l, &dx, &dy);
        sum += l->strength * light_left(sqrtf(dx * dx + dy * dy), p->light_depth * l->reach);
    }
    return p->light * sum * s->daylight;
}

// How much of that light is left at a place after the cells it passed on its way there: 1 where nothing was in the way
static inline float sim_shade(const Sim *s, float x, float y) {
    if (!s->shaded) return 1.0f;
    int tx = (int)x / TILE, ty = (int)y / TILE;
    tx = tx < 0 ? 0 : tx >= s->grid_w ? s->grid_w - 1 : tx;
    ty = ty < 0 ? 0 : ty >= s->grid_h ? s->grid_h - 1 : ty;
    return s->shade[ty * s->grid_w + tx];
}

// How warm the water is at a place: 0 = cold, 1 = at the mouth of the strongest vent
static inline float sim_heat(const Sim *s, float x, float y) {
    int i = (int)(x / WATER_TILE), j = (int)(y / WATER_TILE);
    i = i < 0 ? 0 : i >= s->water_w ? s->water_w - 1 : i;
    j = j < 0 ? 0 : j >= s->water_h ? s->water_h - 1 : j;
    return s->heat[j * s->water_w + i];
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

// Where the cell at (cell_x, cell_y) on the lattice of the body is in the world.
// Not wrapped: may lie slightly outside when the body is at the edge
static inline void body_cell_position(const Body *b, int cell_x, int cell_y, float *x, float *y) {
    float lx = cell_x - b->com_x, ly = cell_y - b->com_y;
    *x = b->x + lx * b->co - ly * b->si;
    *y = b->y + lx * b->si + ly * b->co;
}

#endif
