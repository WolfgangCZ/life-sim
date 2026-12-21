#include "sim.h"
#include "jobs.h"
#include "random.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define USE_SSE2
#endif

#define TAU 6.28318530718f

const CellDef CELL_DEFS[CELL_TYPE_COUNT] = {
    //                  name      upkeep build  storage weight toughness sunburn  color
    [CELL_LEAF]     = {"Leaf",     {0.06f, 4.0f, 15.0f, 1.1f, 1.0f, 0.0f},  70, 200,  90,
        "Takes energy from the water around it, but only in the light. Crowded leaves drain the same spot and all get less."},
    [CELL_MOUTH]    = {"Mouth",    {0.01f, 4.0f, 15.0f, 1.5f, 1.0f, 1.0f}, 235, 160,  60,
        "Eats food it finds and pieces it bites off other creatures. The better it is at one, the worse at the other. When full, it stops eating. Heavy enough to sink."},
    [CELL_THRUSTER] = {"Thruster", {0.06f, 4.0f, 15.0f, 1.1f, 1.0f, 1.0f},  90, 190, 250,
        "Pushes the body, away from its dark nozzle. Off-centre, it makes the body spin. One input sets how hard; a negative one reverses it. The other turns it."},
    [CELL_NEURON]   = {"Neuron",   {0.03f, 4.0f, 15.0f, 1.1f, 1.0f, 1.0f}, 200, 120, 235,
        "Combines the signals it receives with its function and passes on the result."},
    [CELL_SHELL]    = {"Shell",    {0.01f, 2.0f,  0.0f, 3.0f, 5.0f, 1.0f}, 150, 158, 170,
        "Withstands much more damage than other cells and costs little, but is heavy and stores no energy."},
    [CELL_FAT]      = {"Fat",      {0.03f, 4.0f, 60.0f, 0.9f, 1.0f, 1.0f}, 245, 228, 140,
        "Stores much more energy than other cells, and is the only one that floats. Reports how full the reserve of the creature is."},
    [CELL_SPIKE]    = {"Spike",    {0.06f, 4.0f, 15.0f, 1.1f, 3.0f, 1.0f}, 235,  70,  80,
        "Damages cells of other creatures. The harder it presses against them, the more. Reports how hard that is."},
    [CELL_EYE]      = {"Eye",      {0.015f, 4.0f, 15.0f, 1.1f, 1.0f, 1.0f}, 236, 242, 248,
        "Sees food or creatures, also through its own body. The narrower its view, the farther it sees."},
    [CELL_GRAB]     = {"Grab",     {0.03f, 4.0f, 15.0f, 1.1f, 1.0f, 1.0f},  20, 165, 165,
        "Holds creatures, food or the floor when it touches them. An input sets how firmly. Reports whether it touches something."},
    [CELL_EYESPOT]  = {"Eyespot",  {0.01f, 4.0f, 15.0f, 1.1f, 1.0f, 0.0f},  95,  90, 215,
        "Senses how bright it is, and in which direction the light comes from, measured from the side with the yellow spot. Sees nothing else."},
    [CELL_CHEMO]    = {"Chemo",    {0.06f, 4.0f, 15.0f, 1.1f, 1.0f, 1.0f}, 175,  85,  50,
        "Takes energy from the water around it where the water is warm, like life at hot springs, also in the dark. Reports how warm it is."},
    [CELL_VANE]     = {"Vane",     {0.01f, 4.0f, 15.0f, 1.1f, 1.0f, 1.0f}, 240, 140, 200,
        "Senses how fast the water flows past it, and from which direction, measured from the side with the dark spot."},
    [CELL_BLADDER]  = {"Bladder",  {0.01f, 4.0f, 15.0f, 1.0f, 1.0f, 1.0f}, 170, 225, 245,
        "Makes the body heavier or lighter than water, so that it sinks or rises. An input sets how much; keeping it full or empty costs energy. Does nothing where nothing sinks."},
};

Params sim_normal_params(WorldKind world) {
    Params p = {
        .world = world, .light = 1.5f, .light_depth = 220, .lights = {{320, 200, 1, 1}}, .light_count = 1, .shading = 1, .shade = 0.2f, .shade_reach = 16.0f, .flow = 4.0f,
        .vent_count = 3, .vent_x = {130, 310, 520}, .vent_strength = {1.0f, 0.7f, 0.85f},
        .upkeep = 1.0f, .food_half_life = 300, .mutation_chance = 0.1f, .mutation_impact = 1.0f,
        // Otherwise creatures could evolve to stop mutating
        .locked = 1u << TRAIT_MUTATION_CHANCE | 1u << TRAIT_MUTATION_IMPACT,
        .locked_traits = {[TRAIT_DIVIDE_AT] = 0.75f, [TRAIT_PUSH] = 1, [TRAIT_PACE] = 0.5f, [TRAIT_SIGHT] = 0.5f, [TRAIT_GRIP] = 1, [TRAIT_BITE] = 1, [TRAIT_CHILD_SHARE] = 0.5f,
                          [TRAIT_MUTATION_CHANCE] = 1, [TRAIT_MUTATION_IMPACT] = 0.15f},
        .neuron_time = 2.0f, .newcomers = 1, .new_life = 0.03f, .new_life_cells = 5, .new_life_min_cells = 1, .new_life_wiring = 1,
        .new_life_types = (1u << CELL_TYPE_COUNT) - 1, .new_life_until = 0, .heat_boost = 100.0f, .heat_reach = 80.0f,
        .push_upkeep = 0.09f, .wire_upkeep = 0.01f, .divide_cost = 1.0f, .digest_cost = 0.1f,
        .digest_rate = 1.0f, .mouth_size = 10.0f, .leaf_rate = 0.012f, .water_spread = 0.1f,
        .wear = 0.004f, .sunburn = 0, .ageing = 0.00012f, .heal_rate = 0.02f, .heal_cost = 0.5f,
        .pace_range = 5.0f,
        .thrust = 12.0f, .drag = 1.5f, .spin_drag = 3.0f, .sink = 1.0f, .spike_damage = 0.1f, .bite = 0.5f, .bite_upkeep = 0.5f,
        .sight = 12.0f, .sight_cost = 0.03f,
        .branch_at = 0.5f, .parting = 4.0f, .grip = 20.0f, .grip_upkeep = 0.05f,
        .chemo_rate = 0.012f, .bladder_lift = 1.0f, .bladder_upkeep = 0.05f, .kin_range = 0.1f,
    };
    for (int t = 0; t < CELL_TYPE_COUNT; t++) p.cells[t] = CELL_DEFS[t].normal;
    if (world == WORLD_FLAT) {
        p.light_depth = 250;
        p.flow = p.heat_reach = p.sink = 0;
        p.left_out = 1u << CELL_BLADDER;  // nothing sinks there, so it would only cost
    }
    return p;
}

// --- Fixed numbers: life (what can be tuned is in sim_normal_params)
static const float WATER_START = 32.0f;     // energy per water tile at the beginning
static const float FOOD_MIN = 0.3f;          // smaller crumbs dissolve at once
#define SLOW_UPDATE_STEPS 15                 // interval of food decay and water spreading
#define WATER_STEPS 5                        // interval of moving the dissolved energy
#define WEAR_STEPS 30                        // interval of wear, healing and growing back
#define EYE_STEPS 5                          // interval at which eyes look
#define DIVIDE_STEPS 10                      // interval at which a creature that is ready tries to divide

#define RANDOM_DNA_MIN 128    // length of the DNA of random creatures, in bits
#define RANDOM_DNA_MAX 384
#define REORDER_STEPS 30      // how often creatures are sorted in memory by position
#define REORDER_BLOCK 16      // world units; creatures in the same block count as equally close
#define REORDER_KEYS (128 * 128)  // blocks in the largest world, rounded up to powers of two
#define NO_CLAIM UINT64_MAX
enum { EVENT_NONE, EVENT_BIRTH, EVENT_INJURY, EVENT_WORN, EVENT_REGROW, EVENT_STARVED, EVENT_AGED, EVENT_KILLED };

// --- Fixed numbers: physics ------------------------------------------------------
static const float STIFFNESS = 120.0f; // contact spring
static const float DAMPING = 3.0f;     // contact energy loss, stops bouncing
static const float FRICTION = 1.5f;    // resists cells sliding along each other
static const float GRIP_FRICTION = 6.0f;  // the same for things held at full strength
static const float FOOD_MASS = 0.25f;  // a cell has 1
#define FOOD_REACH (0.5f + FOOD_RADIUS)  // a cell and food touch below this distance
static const float SEEN_HALF = 3.0f;   // an eye that sees this many things reports 0.5
#define EATEN INT32_MIN                  // owner of food that is gone but not cleaned up yet

// --- Fixed numbers: currents -----------------------------------------------------
static const float PLUME_WIDTH = 16.0f;   // half width of the rising water above a vent
static const float SWAY = 14.0f;          // how far plumes lean to the sides
static const float SWAY_SPEED = 0.25f;
#define STONE_AT_WALL 1  // the number of all stone that is connected to the surface or the floor

// --- Random ---------------------------------------------------------------
// A separate random sequence for each creature and step, so threads never share one
static uint64_t creature_rng(const Sim *s, const Body *b) {
    return mix(s->seed ^ mix(((uint64_t)b->id << 32) + s->step));
}

// --- Measuring ------------------------------------------------------------
const char *const STEP_PART_NAMES[STEP_PART_COUNT] = {
#define X(name, description) description,
    STEP_PARTS(X)
#undef X
};

// The time since the last call belongs to this part of the step
static void lap(Sim *s, StepPart part) {
    if (!s->timed) return;
    double now = wall_seconds();
    s->part_seconds[part] += now - s->lap;
    s->lap = now;
}

// Speed: comments that start like this one mark code that is shaped the way it is to be fast. It was
// measured; measure again (life_headless) before making it simpler.

// Speed: the cell loops must not call functions for small things. Compilers leave large functions out of
// line unless they are told otherwise.
#if defined(_MSC_VER)
#define ALWAYS_INLINE static __forceinline
#else
#define ALWAYS_INLINE static inline __attribute__((always_inline))
#endif

// Speed: each kind of data of a creature lies in its own array, far from the others, and with many creatures
// they do not fit in the processor's cache. Asking for the data of a creature a few rounds before its turn
// lets the memory deliver it while the creatures before it are worked on. It changes no result, and
// asking for memory past the end of an array is harmless.
#if defined(USE_SSE2)
#define FETCH(pointer) _mm_prefetch((const char *)(pointer), _MM_HINT_T0)
#elif defined(__GNUC__)
#define FETCH(pointer) __builtin_prefetch(pointer)
#else
#define FETCH(pointer) ((void)0)
#endif
// How many creatures ahead. Measured: anything from half to twice these is equally fast.
#define FETCH_AHEAD_PLACE 8  // while placing cells, which takes little time per creature
#define FETCH_AHEAD_ACT 3    // while acting, which takes more
#define FETCH_LINE 64        // bytes that arrive together

// The wires of a creature and the signals they carry: enough for the first cells and wires, which is
// all that most creatures have
ALWAYS_INLINE void fetch_wiring(const Sim *s, int i) {
    FETCH(&s->wirings[i]);
    FETCH((const char *)&s->wirings[i] + FETCH_LINE);
    FETCH(&s->signals[i]);
}

// --- Grid helpers ---------------------------------------------------------
static int mini(int a, int b) { return a < b ? a : b; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// Speed: fmaxf and fminf are real function calls with Visual Studio. These give the same results for
// everything but NaN, which never gets here.
static float above_zero(float v) { return v > 0 ? v : 0; }
static float at_most_one(float v) { return v < 1 ? v : 1; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int wrap_index(int i, int n) { return i < 0 ? i + n : i >= n ? i - n : i; }
// y of something that may lie slightly outside the world. Where the top and the bottom meet, it comes back in.
static float wrap_y(const Sim *s, float y) { return s->wraps ? wrap_position(y, s->height) : y; }

// x must be inside the world; mini() guards against rounding up to the edge. y may be
// slightly above the surface or below the floor.
static int tile_at(const Sim *s, float x, float y) {
    return clampi((int)y / TILE, 0, s->grid_h - 1) * s->grid_w + mini((int)x / TILE, s->grid_w - 1);
}
static int water_at(const Sim *s, float x, float y) {
    return clampi((int)y / WATER_TILE, 0, s->water_h - 1) * s->water_w + mini((int)x / WATER_TILE, s->water_w - 1);
}

// --- Stone ----------------------------------------------------------------
typedef struct { float nx, ny, depth; } Contact;  // the direction out of the stone, and how deep something is in it

// Where a disc touches stone. Tiles beside each other are one wall, so that nothing catches on the seams.
static int stone_contacts(const Sim *s, float x, float y, float radius, Contact out[4]) {
    int w = s->water_w, h = s->water_h, n = 0;
    bool wraps = s->wraps;
    int px = mini((int)x / WATER_TILE, w - 1), py = clampi((int)floorf(y / WATER_TILE), 0, h - 1);
#define ROW_IN(TY) (wraps || ((TY) >= 0 && (TY) < h))
#define STONE(TX, TY) (ROW_IN(TY) && s->stone[wrap_index(TY, h) * w + wrap_index(TX, w)])
    float left = x - px * WATER_TILE, top = y - py * WATER_TILE;  // distances to the sides of its own tile
    float to_side[4] = {WATER_TILE - left, WATER_TILE - top, left, top};
    if (STONE(px, py)) {  // its middle is inside: out through the closest open side
        int best = -1;
        for (int k = 0; k < 4; k++)
            if (!STONE(px + DX[k], py + DY[k]) && ROW_IN(py + DY[k]) && (best < 0 || to_side[k] < to_side[best])) best = k;
        if (best >= 0) {
            out[0] = (Contact){(float)DX[best], (float)DY[best], to_side[best] + radius};
            return 1;
        }
        int open = s->beside_stone[py * w + px];
        float dx = wrap_delta((open % w + 0.5f) * WATER_TILE - x, s->width), dy = wrap_delta((open / w + 0.5f) * WATER_TILE - y, s->wrap_h);
        float d = sqrtf(dx * dx + dy * dy) + 1e-6f;
        out[0] = (Contact){dx / d, dy / d, d};
        return 1;
    }
    for (int k = 0; k < 4; k++)
        if (to_side[k] < radius && STONE(px + DX[k], py + DY[k])) out[n++] = (Contact){(float)-DX[k], (float)-DY[k], radius - to_side[k]};
    for (int k = 0; k < 4; k++) {  // corners, unless they belong to a wall
        int turn = (k + 1) % 4, cx = DX[k] + DX[turn], cy = DY[k] + DY[turn];
        float dx = to_side[k], dy = to_side[turn], d2 = dx * dx + dy * dy;
        if (d2 >= radius * radius || !STONE(px + cx, py + cy) || STONE(px + cx, py) || STONE(px, py + cy)) continue;
        float d = sqrtf(d2) + 1e-6f, ax = (DX[k] ? dx : dy) / d, ay = (DX[k] ? dy : dx) / d;
        out[n++] = (Contact){-cx * ax, -cy * ay, radius - d};
    }
#undef STONE
#undef ROW_IN
    return n;
}

static bool beside_stone(const Sim *s, float x, float y) { return s->stone_count > 0 && s->near_stone[water_at(s, x, y)]; }

static bool in_stone(const Sim *s, float x, float y, float radius) {
    Contact contacts[4];
    return beside_stone(s, x, y) && stone_contacts(s, x, y, radius, contacts) > 0;
}

// A run of sorted items near a position. The shifts are added to distances across an edge.
typedef struct { int from, to; float shift_x, shift_y; } Range;

// How much farther than needed a search looks, so that rounding never hides something that touches
#define NEAR_MARGIN (1.0f / 256)

// Finds all items within reach of a position, which is at most 1 TILE: those in its own tile, and in the
// tiles beside it that it is close enough to. Mostly that is 2 x 2 tiles of the 3 x 3 around it.
// Returns the number of ranges.
// Speed: looking only at the tiles within reach halves the items to test. A reach of TILE gives all 3 x 3.
static int nearby(const Sim *s, float x, float y, float reach, Range out[9]) {
    int w = s->grid_w, h = s->grid_h, n = 0;
    int tx = mini((int)x / TILE, w - 1), ty = clampi((int)y / TILE, 0, h - 1);
    float in_x = x - (float)(tx * TILE), in_y = clampf(y - (float)(ty * TILE), 0, TILE), far = reach + NEAR_MARGIN;
    int x0 = tx - (in_x < far), x1 = tx + (in_x > TILE - far);
    int y0 = ty - (in_y < far), y1 = ty + (in_y > TILE - far);
    if (y0 < 0 && !s->wraps) y0 = 0;
    if (y1 > h - 1 && !s->wraps) y1 = h - 1;
    if (x0 >= 0 && x1 < w && y0 >= 0 && y1 < h) {  // nearly always; tiles in a row are contiguous in memory
        const int *start = &s->tile_start[y0 * w + x0];
        for (int ny = y0, span = x1 - x0 + 1; ny <= y1; ny++, start += w) out[n++] = (Range){start[0], start[span], 0, 0};
    } else {
        for (int ny = y0; ny <= y1; ny++)
            for (int nx = x0; nx <= x1; nx++) {
                const int *start = &s->tile_start[wrap_index(ny, h) * w + wrap_index(nx, w)];
                out[n++] = (Range){start[0], start[1], nx < 0 ? -s->width : nx >= w ? s->width : 0, ny < 0 ? -s->height : ny >= h ? s->height : 0};
            }
    }
    return n;
}

static int lowest_bit(int v) {  // v must not be 0
#if defined(_MSC_VER)
    unsigned long at;
    _BitScanForward(&at, (unsigned long)v);
    return (int)at;
#else
    return __builtin_ctz((unsigned)v);
#endif
}

// --- Creatures ------------------------------------------------------------
static Prices prices_now(const Params *p) {
    Prices prices;
    for (int t = 0; t < CELL_TYPE_COUNT; t++) prices.of[t] = ENERGY(p->cells[t].build_cost);
    return prices;
}

static Energy build_cost(const Prices *prices, const BodyPlan *g) {
    Energy cost = 0;
    for (int i = 0; i < g->count; i++) cost += prices->of[g->cells[i].type];
    return cost;
}

static Energy storage(const Params *p, const BodyPlan *g) {
    Energy sum = 0;
    for (int i = 0; i < g->count; i++) sum += ENERGY(p->cells[g->cells[i].type].storage);
    return sum;
}

// Works out everything that follows from the cells. Needed again when the body loses some
// or the numbers change.
static void body_measure(const Params *p, Body *b, const BodyPlan *g, const Wiring *wiring) {
    int wires = wiring->count;
    b->cell_count = (uint8_t)g->count;
    b->max_energy = storage(p, g);
    b->push = g->traits[TRAIT_PUSH];
    b->grip = g->traits[TRAIT_GRIP];
    b->bite = g->traits[TRAIT_BITE];
    b->wired = wires > 0;
    b->touch_wired = false;
    for (int i = 0; i < g->count; i++)
        b->touch_wired |= (g->cells[i].type == CELL_GRAB || g->cells[i].type == CELL_MOUTH) && (wiring->connected >> i & 1);
    b->pace = powf(p->pace_range, 2 * g->traits[TRAIT_PACE] - 1);
    b->upkeep = p->wire_upkeep * wires;

    float mass = 0, inertia = 0;
    b->com_x = b->com_y = 0;
    for (int i = 0; i < g->count; i++) {
        const CellStats *cell = &p->cells[g->cells[i].type];
        b->com_x += g->cells[i].x * cell->mass;
        b->com_y += g->cells[i].y * cell->mass;
        mass += cell->mass;
        b->upkeep += cell->upkeep;
        if (g->cells[i].type == CELL_EYE) b->upkeep += p->sight_cost * g->traits[TRAIT_SIGHT];
    }
    // A fast body is wasteful: twice the pace brings twice the energy, but costs four times as much. So fast bodies win
    // where there is plenty, and slow ones can live where fast ones starve.
    b->upkeep *= b->pace * b->pace;
    b->com_x /= mass;
    b->com_y /= mass;
    for (int i = 0; i < g->count; i++) {
        float dx = g->cells[i].x - b->com_x, dy = g->cells[i].y - b->com_y;
        inertia += p->cells[g->cells[i].type].mass * (dx * dx + dy * dy + 1.0f / 6.0f);
    }
    b->inv_mass = 1.0f / mass;
    b->inv_inertia = 1.0f / inertia;
}

static Body body_make(const Params *p, uint64_t *rng, const BodyPlan *g, const Wiring *wiring, float x, float y, Energy energy, int generation) {
    Body b = {.x = x, .y = y, .angle = rnd(rng) * TAU, .energy = energy, .generation = generation};
    b.co = cosf(b.angle);
    b.si = sinf(b.angle);
    body_measure(p, &b, g, wiring);
    return b;
}

static void apply_locks(const Params *p, Dna *dna) {
    for (int t = 0; t < TRAIT_COUNT; t++)
        if (p->locked >> t & 1) dna->traits[t] = p->locked_traits[t];
}

// The next child of a creature: a copy of its DNA with random changes. It stays the same until it is born
// or given up, so a parent can save up for an expensive one. Returns the cost, or -1 without any cells.
static Energy conceive(const Sim *s, int i, Creature *child) {
    const Body *b = &s->bodies[i];
    uint64_t rng = mix(s->seed ^ mix(((uint64_t)b->id << 32) + b->conceived)) + 1;
    child->dna = s->dna[i];
    const float *traits = s->dna[i].traits;
    if (rnd(&rng) < traits[TRAIT_MUTATION_CHANCE] * s->params.mutation_chance)
        dna_mutate(&rng, &child->dna, fmaxf(1, 10 * traits[TRAIT_MUTATION_IMPACT] * s->params.mutation_impact), s->params.body_kept);
    apply_locks(&s->params, &child->dna);
    dna_read_without(&child->dna, &child->plan, &child->wiring, s->params.left_out);
    child->prices = prices_now(&s->params);
    if (child->plan.count == 0) return -1;
    return build_cost(&child->prices, &child->plan) + ENERGY(s->params.divide_cost);
}

// Works out when the creature divides. Children it could never pay for are given up.
static void plan_division(Sim *s, int i) {
    Body *b = &s->bodies[i];
    for (int tries = 0; tries < 16; tries++, b->conceived++) {
        Creature child;
        Energy cost = conceive(s, i, &child);
        if (cost < 0 || cost >= b->max_energy) continue;
        b->divide_at = cost + (Energy)(s->traits[i].of[TRAIT_DIVIDE_AT] * (float)(b->max_energy - cost));
        return;
    }
    b->divide_at = INT32_MAX;  // no chance until the numbers or the body change
}

static void plan_divisions(void *context, int begin, int end) {
    for (int i = begin; i < end; i++) plan_division(context, i);
}

// Speed: planning reads the DNA of the next child, which takes long, and births and lost cells are dealt with on
// one thread. So what happens there to a creature is only noted, and all of them are planned together on all
// threads, see sim_step. Nothing in between looks at when a creature divides.
static void plan_later(Sim *s, int i) { s->to_plan[s->to_plan_count++] = i; }

static void plan_noted(void *context, int begin, int end) {
    Sim *s = context;
    for (int n = begin; n < end; n++) plan_division(s, s->to_plan[n]);
}

// A cell as the DNA describes it, whole and with nothing in it
static Cell new_cell(BodyCell from) {
    return (Cell){.x = from.x, .y = from.y, .type = from.type, .setting = from.setting};
}

BodyPlan living_plan(const Body *b, const Cells *cells, const Traits *traits) {
    BodyPlan plan = {.count = b->cell_count};
    for (int k = 0; k < plan.count; k++) plan.cells[k] = (BodyCell){cells->of[k].x, cells->of[k].y, cells->of[k].type, cells->of[k].setting};
    memcpy(plan.traits, traits->of, sizeof plan.traits);
    return plan;
}

BodyPlan sim_plan(const Sim *s, int creature) {
    return living_plan(&s->bodies[creature], &s->cells[creature], &s->traits[creature]);
}

// A child belongs to the lineage of its parent or a new branch of it. Without a parent (-1) a new lineage begins.
// Returns where it is. Its division still has to be planned.
static int creature_add(Sim *s, const Creature *c, int parent) {
    int i = s->creature_count++;
    s->bodies[i] = c->body;
    s->bodies[i].id = ++s->next_id;
    s->cells[i] = (Cells){0};
    for (int k = 0; k < c->plan.count; k++) s->cells[i].of[k] = new_cell(c->plan.cells[k]);
    memcpy(s->traits[i].of, c->plan.traits, sizeof c->plan.traits);
    s->wirings[i] = c->wiring;
    s->dna[i] = c->dna;
    s->prices[i] = c->prices;
    s->signals[i] = (Signals){0};
    if (parent < 0) s->lineage_of[i] = lineage_begin(s->lineages, &c->plan, &c->dna, s->time);
    else s->lineage_of[i] = lineage_birth(s->lineages, s->lineage_of[parent], &c->plan, &c->dna, c->body.generation, s->params.branch_at, s->time);
    return i;
}

static void creature_remove(Sim *s, int i) {
    lineage_death(s->lineages, s->lineage_of[i], s->time);
    int last = --s->creature_count;
    if (i == last) return;
#define X(type, name) s->name[i] = s->name[last];
    CREATURE_ARRAYS(X)
#undef X
}

// weight: of the cell it was, with 1 for one that is as heavy as water. The food keeps sinking or rising like that cell.
static void food_drop(Sim *s, float x, float y, Energy energy, float weight) {
    x = wrap_position(x, s->width);
    y = s->wraps ? wrap_position(y, s->height) : clampf(y, FOOD_RADIUS, s->height - FOOD_RADIUS);
    if (s->food_count >= MAX_FOOD || energy < ENERGY(FOOD_MIN)) {
        s->water[water_at(s, x, y)] += energy;
        return;
    }
    s->food[s->food_count++] = (Food){.x = x, .y = y, .energy = energy, .sink = weight - 1.0f};
}

// The share of what it eats that a mouth can use, of food it finds or of prey
static float diet_share(int diet, bool prey) {
    return prey ? prey_share(diet) : 1 - prey_share(diet);
}

// Whether the cell is a mouth that can use this and has space for it
static bool can_eat(const Sim *s, int i, int k, bool prey) {
    const Cell *cell = &s->cells[i].of[k];
    return cell->type == CELL_MOUTH && diet_share(cell->setting, prey) > 0 && cell->content < ENERGY(s->params.mouth_size);
}

// Takes from what is offered as much as fits into the mouth. Returns what it cannot use; that dissolves in the water.
static Energy take_in(const Sim *s, Energy *content, float share, Energy *offered) {
    Energy space = ENERGY(s->params.mouth_size) - *content;
    Energy taken = mini(*offered, (Energy)((float)space / share)), used = mini((Energy)((float)taken * share), space);
    *offered -= taken;
    *content += used;
    return taken - used;
}

// What was bitten off goes to the mouths of the biter. Returns what does not fit.
static Energy swallow(Sim *s, int biter, Energy energy) {
    if (biter < 0) return energy;
    const Body *b = &s->bodies[biter];
    for (int k = 0; k < b->cell_count; k++) {
        if (!can_eat(s, biter, k, true)) continue;
        Cell *mouth = &s->cells[biter].of[k];
        s->water[water_at(s, b->x, b->y)] += take_in(s, &mouth->content, diet_share(mouth->setting, true), &energy);
    }
    return energy;
}

// Every cell turns into a piece of food; together they hold all of the creature's energy.
// Whoever bit it to death eats first (-1 = nobody).
static void creature_decompose(Sim *s, int i, int biter) {
    const Body *b = &s->bodies[i];
    Energy rest = b->energy;
    for (int k = 0; k < b->cell_count; k++) {
        const Cell *g = &s->cells[i].of[k];
        Energy share = rest / (b->cell_count - k);
        rest -= share;
        float x, y;
        body_cell_position(b, g->x, g->y, &x, &y);
        food_drop(s, x, y, swallow(s, biter, s->prices[i].of[g->type] + share + g->content), s->params.cells[g->type].mass);
    }
}

// For a living body whose cells or numbers have changed. The centre of mass may move, but the cells stay
// where they are and keep their speed.
static void remeasure(Sim *s, int i) {
    Body *b = &s->bodies[i];
    float old_x = b->com_x, old_y = b->com_y;
    BodyPlan plan = sim_plan(s, i);
    body_measure(&s->params, b, &plan, &s->wirings[i]);
    float lx = b->com_x - old_x, ly = b->com_y - old_y;
    float rx = lx * b->co - ly * b->si, ry = lx * b->si + ly * b->co;
    b->x = wrap_position(b->x + rx, s->width);
    b->y = wrap_y(s, b->y + ry);
    b->vx -= b->spin * ry;
    b->vy += b->spin * rx;
    if (b->energy > b->max_energy) {  // no longer fits
        s->water[water_at(s, b->x, b->y)] += b->energy - b->max_energy;
        b->energy = b->max_energy;
    }
}

// The largest connected piece of a body made of the given cells, as a bit mask
static uint32_t largest_piece(const BodyPlan *g, uint32_t cells) {
    uint32_t best = 0;
    int best_size = 0;
    while (cells) {
        int stack[MAX_BODY_CELLS], top = 0, size = 0, first = 0;
        while (!(cells >> first & 1)) first++;
        uint32_t piece = 1u << first;
        cells &= ~piece;
        for (stack[top++] = first; top > 0; size++) {
            const BodyCell *a = &g->cells[stack[--top]];
            for (int i = 0; i < g->count; i++) {
                if (!(cells >> i & 1) || abs(a->x - g->cells[i].x) + abs(a->y - g->cells[i].y) != 1) continue;
                cells &= ~(1u << i);
                piece |= 1u << i;
                stack[top++] = i;
            }
        }
        if (size > best_size) {
            best = piece;
            best_size = size;
        }
    }
    return best;
}

static void move_signal(Signals *to, int k, const Signals *from, int j) {
    to->of[k] = from->of[j];
    to->nearness[k] = from->nearness[j];
    to->angle[k] = from->angle[j];
    to->kin[k] = from->kin[j];
}

// Those of the given wires whose ends are both kept; moved_to says where each cell is now
static Wiring keep_wires(const Wiring *from, uint32_t keep, const int *moved_to) {
    Wiring result = {0};
    for (int w = 0; w < from->count; w++) {
        Wire wire = from->wires[w];
        if (!(keep >> wire.from & keep >> wire.to & 1)) continue;
        wire.from = (uint8_t)moved_to[wire.from];
        wire.to = (uint8_t)moved_to[wire.to];
        add_wire(&result, wire);
    }
    balance_weights(&result);
    return result;
}

// Removes broken cells and whatever is no longer attached to the largest remaining piece. They turn
// into food and take their share of the reserve along. Broken ones go to the biter first (-1 = nobody).
// Returns false, and changes nothing, if nothing would be left.
static bool lose_cells(Sim *s, int i, int biter) {
    Body *b = &s->bodies[i];
    Cell *cells = s->cells[i].of;
    BodyPlan plan = sim_plan(s, i);
    int count = b->cell_count;
    uint32_t keep = 0;
    for (int k = 0; k < count; k++)
        if (cells[k].damage < s->params.cells[cells[k].type].toughness) keep |= 1u << k;
    keep = largest_piece(&plan, keep);
    if (keep == 0) return false;

    Energy reserve = b->energy;
    int moved_to[MAX_BODY_CELLS], kept = 0;
    for (int k = 0; k < count; k++) {
        Cell cell = cells[k];
        if (keep >> k & 1) {
            cells[kept] = cell;
            move_signal(&s->signals[i], kept, &s->signals[i], k);
            moved_to[k] = kept++;
            continue;
        }
        Energy share = b->max_energy ? (Energy)((int64_t)reserve * ENERGY(s->params.cells[cell.type].storage) / b->max_energy) : 0;
        b->energy -= share;
        float x, y;
        body_cell_position(b, cell.x, cell.y, &x, &y);
        bool broken = cell.damage >= s->params.cells[cell.type].toughness;
        food_drop(s, x, y, swallow(s, broken ? biter : -1, s->prices[i].of[cell.type] + share + cell.content), s->params.cells[cell.type].mass);
        s->cells_lost++;
    }
    for (int k = kept; k < count; k++) {  // unused places stay empty
        cells[k] = (Cell){0};
        move_signal(&s->signals[i], k, &(Signals){0}, 0);
    }
    b->missing = (uint8_t)(b->missing + count - kept);
    b->cell_count = (uint8_t)kept;
    s->wirings[i] = keep_wires(&s->wirings[i], keep, moved_to);
    remeasure(s, i);
    plan_later(s, i);
    return true;
}

// Whether a new cell fits at this place. Cells of the given creature do not count; EATEN means none.
static bool spot_is_free(const Sim *s, float x, float y, int creature) {
    if (y < s->top_edge || y > s->bottom_edge) return false;
    x = wrap_position(x, s->width);
    y = wrap_y(s, y);
    if (in_stone(s, x, y, 0.5f)) return false;
    Range ranges[9];
    int n = nearby(s, x, y, 1.0f, ranges);
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            float dx = s->sorted_x[j] - x + ranges[r].shift_x, dy = s->sorted_y[j] - y + ranges[r].shift_y;
            int owner = s->sorted_owner[j];
            if (dx * dx + dy * dy < 1.0f && owner != EATEN && owner != creature) return false;
        }
    return true;
}

static bool space_is_free(const Sim *s, const Body *b, const BodyPlan *g) {
    for (int i = 0; i < g->count; i++) {
        float x, y;
        body_cell_position(b, g->cells[i].x, g->cells[i].y, &x, &y);
        if (!spot_is_free(s, x, y, EATEN)) return false;
    }
    return true;
}

// The lost cell that can grow back now: the first that the DNA wants, that is attached to the living body, that
// the creature spends enough for and that has space. Returns its place in the whole body, which it reads from the
// DNA, or -1. now_at says where each cell of the whole body is in the living one, or -1.
static int cell_to_regrow(const Sim *s, int i, BodyPlan *whole, Wiring *wiring, int now_at[MAX_BODY_CELLS], Energy *cost) {
    const Body *b = &s->bodies[i];
    const Cell *cells = s->cells[i].of;
    int count = b->cell_count;
    dna_read_without(&s->dna[i], whole, wiring, s->params.left_out);
    for (int k = 0; k < whole->count; k++) {
        now_at[k] = -1;
        for (int j = 0; j < count; j++)
            if (cells[j].x == whole->cells[k].x && cells[j].y == whole->cells[k].y) now_at[k] = j;
    }
    for (int k = 0; k < whole->count; k++) {
        const BodyCell *cell = &whole->cells[k];
        if (now_at[k] >= 0) continue;
        bool attached = false;
        for (int j = 0; j < count; j++) attached |= abs(cells[j].x - cell->x) + abs(cells[j].y - cell->y) == 1;
        *cost = s->prices[i].of[cell->type] + ENERGY(s->params.divide_cost);  // it will give back the same price when it is lost again
        float x, y;
        body_cell_position(b, cell->x, cell->y, &x, &y);
        if (attached && (float)*cost < s->traits[i].of[TRAIT_REGROW] * (float)b->energy && spot_is_free(s, x, y, i)) return k;
    }
    return -1;
}

// Grows back one lost cell where the DNA wants it, if the creature spends enough and there is space.
// Its connections return with it.
static void regrow(Sim *s, int i) {
    Body *b = &s->bodies[i];
    BodyPlan whole;
    Wiring wiring;
    int now_at[MAX_BODY_CELLS];
    Energy used = ENERGY(s->params.divide_cost), cost = 0;
    int grown = cell_to_regrow(s, i, &whole, &wiring, now_at, &cost);
    if (grown < 0) return;
    b->energy -= cost;
    s->water[water_at(s, b->x, b->y)] += used;

    // Put everything in the order of the DNA again
    Signals signals = {0};
    Cells cells = {0};
    uint32_t keep = 0;
    int moved_to[MAX_BODY_CELLS] = {0}, count = 0;
    for (int k = 0; k < whole.count; k++) {
        int from = now_at[k];
        if (from < 0 && k != grown) continue;
        cells.of[count] = new_cell(whole.cells[k]);
        if (from >= 0) {
            move_signal(&signals, count, &s->signals[i], from);
            cells.of[count].damage = s->cells[i].of[from].damage;
            cells.of[count].content = s->cells[i].of[from].content;
        }
        keep |= 1u << k;
        moved_to[k] = count++;
    }
    s->cells[i] = cells;
    memcpy(s->traits[i].of, whole.traits, sizeof whole.traits);
    s->signals[i] = signals;
    s->wirings[i] = keep_wires(&wiring, keep, moved_to);
    b->cell_count = (uint8_t)count;
    b->missing--;
    remeasure(s, i);
    plan_later(s, i);
}

// Builds the next child on top of its parent, half a cell to the side its DNA says and turned the same way. The two
// then move apart, see part_from, and push others aside. Returns false if stone is in the way or it costs too much;
// then the parent tries again later. Gives the same result when called again in the same
// step: first to test in parallel, then to carry it out.
static bool divide(const Sim *s, int i, Creature *child) {
    const Body *p = &s->bodies[i];
    Energy cost = conceive(s, i, child);
    if (cost < 0 || p->energy <= cost) return false;

    uint64_t rng = creature_rng(s, p) + 1;
    child->body = body_make(&s->params, &rng, &child->plan, &child->wiring, p->x, p->y, 0, p->generation + 1);
    Body *b = &child->body;
    Energy left = p->energy - cost;
    b->energy = mini(mini((Energy)((float)left * s->traits[i].of[TRAIT_CHILD_SHARE]), left), b->max_energy);
    float a = p->angle + s->traits[i].of[TRAIT_CHILD_SIDE] * TAU;
    b->angle = p->angle;
    b->co = p->co;
    b->si = p->si;
    b->vx = p->vx;
    b->vy = p->vy;
    b->parting_from = p->id;
    b->x = wrap_position(b->x + 0.5f * cosf(a), s->width);
    b->y += 0.5f * sinf(a);

    // What sticks out of the surface or the floor moves the child inside
    float out_above = 0, out_below = 0, x, y;
    for (int k = 0; k < child->plan.count; k++) {
        body_cell_position(b, child->plan.cells[k].x, child->plan.cells[k].y, &x, &y);
        out_above = fmaxf(out_above, s->top_edge - y);
        out_below = fmaxf(out_below, y - s->bottom_edge);
    }
    b->y = wrap_y(s, b->y + (out_above - out_below));
    for (int k = 0; k < child->plan.count; k++) {
        body_cell_position(b, child->plan.cells[k].x, child->plan.cells[k].y, &x, &y);
        if (in_stone(s, wrap_position(x, s->width), wrap_y(s, y), 0.5f)) return false;
    }
    return true;
}

// Speed: a child is worked out where its parent finishes the step, on all threads, and kept here until it is born:
// a few for each chunk of creatures. Only if more are born in one chunk are they worked out again.
#define FINISH_CHUNK (CHUNK / 4)
#define KEPT_CHILDREN 4
static Creature *kept_child(const Sim *s, int parent, int nth) {
    return nth < KEPT_CHILDREN ? &s->children[parent / FINISH_CHUNK * KEPT_CHILDREN + nth] : NULL;
}

// nth: how many were born in its chunk before it in this step
static void carry_out_division(Sim *s, int i, int nth) {
    Creature again;
    const Creature *child = kept_child(s, i, nth);
    if (s->creature_count >= MAX_CREATURES) return;
    if (!child) {
        if (!divide(s, i, &again)) return;
        child = &again;
    }
    Body *p = &s->bodies[i];
    Energy used = ENERGY(s->params.divide_cost);  // once per child, whatever its size
    p->energy -= build_cost(&child->prices, &child->plan) + used + child->body.energy;
    s->water[water_at(s, p->x, p->y)] += used;
    p->conceived++;
    plan_later(s, i);
    plan_later(s, creature_add(s, child, i));
    s->births++;
}

// --- Spatial index ---------------------------------------------------------
// Cells and food are sorted by tile, so that neighbours in the world are neighbours in memory.
// Each chunk of creatures or food first hands its items to stripes of tile rows, then each
// stripe is sorted on its own. Both passes run in parallel and keep a fixed order.

// How well a cell works, 0 to 1. A worn one keeps up for long and fails at the end: half broken, it still does 75 %.
static inline float health_of(float damage, float per_toughness) {
    float broken = damage * per_toughness;
    return above_zero(1 - broken * broken);
}

// What a cell does to everything that touches it, see TOUCH_GRIP: most nothing, a spike always the same,
// and for a grab or a mouth it has to be worked out (touch_of)
static const uint8_t TOUCH_ALWAYS[CELL_TYPE_COUNT] = {[CELL_SPIKE] = TOUCH_SHARP};

// What does not depend on the creature when a touch is worked out.
// Speed: read once for many creatures, see act_chunk.
typedef struct {
    float per_toughness[CELL_TYPE_COUNT];
    Energy mouth_full;
} TouchRules;

static TouchRules touch_rules(const Params *p) {
    TouchRules rules = {.mouth_full = ENERGY(p->mouth_size)};
    for (int t = 0; t < CELL_TYPE_COUNT; t++) rules.per_toughness[t] = 1 / p->cells[t].toughness;
    return rules;
}

// For a grab or a mouth: how firmly it holds or how hard it bites. Both have a fixed strength, a trait, unless
// something is connected to them, and a damaged cell is weaker. A mouth bites only if it can use prey and has space.
ALWAYS_INLINE uint8_t touch_of(const Sim *s, int i, int k, const TouchRules *rules) {
    const Body *b = &s->bodies[i];
    const Cell *cell = &s->cells[i].of[k];
    bool mouth = cell->type == CELL_MOUTH;
    float share = mouth ? prey_share(cell->setting) : 1;
    if (mouth && (share <= 0 || cell->content >= rules->mouth_full)) return 0;
    float strength = mouth ? b->bite : b->grip;
    // Speed: few creatures have a wire to a grab or a mouth. Asking the body first saves reading the wiring of all others.
    if (b->touch_wired && s->wirings[i].connected >> k & 1) {
        const Wiring *wiring = &s->wirings[i];
        strength = 0;
        for (int w = 0; w < wiring->count; w++)
            if (wiring->wires[w].to == k) strength += wire_source(&s->signals[i], wiring->wires[w]) * (float)wiring->wires[w].weight / WEIGHT_ONE;
    }
    strength = clampf(strength, 0, 1) * health_of(cell->damage, rules->per_toughness[cell->type]);
    if (!mouth) return (uint8_t)(TOUCH_GRIP * strength);
    // Rounded up, so that the weakest bite is still one. Speed: ceilf is a real function call with Visual Studio.
    float exact = (TOUCH_BITE - TOUCH_GRIP) * strength * share;
    int bite = (int)exact;
    bite += (float)bite < exact;
    return bite > 0 ? (uint8_t)(TOUCH_GRIP + bite) : 0;
}

static float bite_strength(int touch) {
    return touch > TOUCH_GRIP && touch <= TOUCH_BITE ? (float)(touch - TOUCH_GRIP) / (TOUCH_BITE - TOUCH_GRIP) : 0;
}

// Where the items of a chunk of creatures or food begin
static int chunk_first_item(const Sim *s, int chunk) {
    int creature_chunks = s->food_items / CHUNK_ITEMS;
    return chunk < creature_chunks ? chunk * CHUNK_ITEMS : s->food_items + (chunk - creature_chunks) * CHUNK;
}

static void place_chunk_cells(void *context, int begin, int end) {
    Sim *s = context;
    int chunk = begin / CHUNK, n = chunk * CHUNK_ITEMS, low = MAX_STRIPES, high = 0;
    int *count = s->stripe_fill[chunk];
    const TouchRules rules = touch_rules(&s->params);
    const bool wraps = s->wraps;
    memset(count, 0, sizeof s->stripe_fill[0]);
    for (int i = begin; i < end; i++) {
        const Body *b = &s->bodies[i];
        const Cell *cells = s->cells[i].of;
        // Speed: see FETCH. Only bodies of this chunk are looked at, others are being written by other threads.
        int later = i + FETCH_AHEAD_PLACE;
        FETCH(&s->cells[later]);
        if (later < end && s->bodies[later].touch_wired) fetch_wiring(s, later);  // what touch_of reads
        s->first_cell[i] = n;
        for (int k = 0; k < b->cell_count; k++, n++) {
            float x, y;
            body_cell_position(b, cells[k].x, cells[k].y, &x, &y);
            x = wrap_position(x, s->width);
            if (wraps) y = wrap_position(y, s->height);
            int ty = clampi((int)y / TILE, 0, s->grid_h - 1), stripe = ty / STRIPE_ROWS;
            s->item_x[n] = x;
            s->item_y[n] = y;
            s->item_tile[n] = ty * s->grid_w + mini((int)x / TILE, s->grid_w - 1);
            s->item_owner[n] = i;
            // Speed: measured against a switch for all types, and against marking the grabs and mouths first
            // and working them out in a loop of their own. This was the fastest of the three.
            int type = cells[k].type;
            s->item_touch[n] = type == CELL_GRAB || type == CELL_MOUTH ? touch_of(s, i, k, &rules) : TOUCH_ALWAYS[type];
            s->item_stripe[n] = (uint8_t)stripe;
            count[stripe]++;
            if (stripe < low) low = stripe;
            if (stripe > high) high = stripe;
        }
    }
    s->chunk_items[chunk] = n - chunk * CHUNK_ITEMS;
    s->chunk_stripes[chunk][0] = low;
    s->chunk_stripes[chunk][1] = high;
}

static void place_chunk_food(void *context, int begin, int end) {
    Sim *s = context;
    int chunk = s->food_items / CHUNK_ITEMS + begin / CHUNK, low = MAX_STRIPES, high = 0;
    int *count = s->stripe_fill[chunk];
    memset(count, 0, sizeof s->stripe_fill[0]);
    for (int i = begin; i < end; i++) {
        const Food *f = &s->food[i];
        int n = s->food_items + i, t = tile_at(s, f->x, f->y), stripe = t / s->grid_w / STRIPE_ROWS;
        s->item_x[n] = f->x;
        s->item_y[n] = f->y;
        s->item_tile[n] = t;
        s->item_owner[n] = f->energy > 0 ? ~i : EATEN;
        s->item_touch[n] = 0;
        s->item_stripe[n] = (uint8_t)stripe;
        count[stripe]++;
        if (stripe < low) low = stripe;
        if (stripe > high) high = stripe;
    }
    s->chunk_items[chunk] = end - begin;
    s->chunk_stripes[chunk][0] = low;
    s->chunk_stripes[chunk][1] = high;
}

static void hand_to_stripes(void *context, int begin, int end) {
    Sim *s = context;
    int chunk = begin, first = chunk_first_item(s, chunk);
    int *fill = s->stripe_fill[chunk];
    (void)end;
    // Speed: the stripe was noted when the item was placed. Working it out from the tile here would take
    // a division per item.
    for (int n = first; n < first + s->chunk_items[chunk]; n++) s->items_by_stripe[fill[s->item_stripe[n]]++] = n;
}

static void sort_stripe(void *context, int begin, int end) {
    Sim *s = context;
    (void)end;
    int tiles = s->grid_w * s->grid_h;
    int first = begin * STRIPE_ROWS * s->grid_w, last = mini(first + STRIPE_ROWS * s->grid_w, tiles);
    int from = s->stripe_start[begin], to = s->stripe_start[begin + 1];
    int *start = s->tile_start;

    memset(start + first, 0, sizeof(int) * (last - first));
    for (int k = from; k < to; k++) start[s->item_tile[s->items_by_stripe[k]]]++;
    for (int t = first, at = from; t < last; t++) {
        int count = start[t];
        start[t] = at;
        at += count;
    }
    for (int k = from; k < to; k++) {
        int n = s->items_by_stripe[k];
        int at = start[s->item_tile[n]]++;
        s->sorted_x[at] = s->item_x[n];
        s->sorted_y[at] = s->item_y[n];
        s->sorted_owner[at] = s->item_owner[n];
        s->sorted_touch[at] = s->item_touch[n];
    }
    // Filling moved every start to the start of the next tile: shift back by one
    memmove(start + first + 1, start + first, sizeof(int) * (last - first - 1));
    start[first] = from;
}

static void index_items(Sim *s) {
    int creature_chunks = (s->creature_count + CHUNK - 1) / CHUNK;
    int chunks = creature_chunks + (s->food_count + CHUNK - 1) / CHUNK;
    int stripes = (s->grid_h + STRIPE_ROWS - 1) / STRIPE_ROWS;

    s->food_items = creature_chunks * CHUNK_ITEMS;
    jobs_run(s->jobs, s->creature_count, CHUNK, place_chunk_cells, s);
    lap(s, PART_PLACE);
    jobs_run(s->jobs, s->food_count, CHUNK, place_chunk_food, s);
    lap(s, PART_PLACE_FOOD);

    // Where the items of each chunk go in each stripe: one stripe after the other, and in each the chunks in turn.
    // Speed: a chunk lies in a few stripes only, so the others are not even looked at.
    int next[MAX_STRIPES + 1] = {0};
    for (int c = 0; c < chunks; c++)
        for (int r = s->chunk_stripes[c][0]; r <= s->chunk_stripes[c][1]; r++) next[r + 1] += s->stripe_fill[c][r];
    for (int r = 0; r < stripes; r++) {
        s->stripe_start[r] = next[r];
        next[r + 1] += next[r];
    }
    s->item_count = s->stripe_start[stripes] = s->tile_start[s->grid_w * s->grid_h] = next[stripes];
    for (int c = 0; c < chunks; c++)
        for (int r = s->chunk_stripes[c][0]; r <= s->chunk_stripes[c][1]; r++) {
            int count = s->stripe_fill[c][r];
            s->stripe_fill[c][r] = next[r];
            next[r] += count;
        }

    jobs_run(s->jobs, chunks, 1, hand_to_stripes, s);
    lap(s, PART_STRIPES);
    jobs_run(s->jobs, stripes, 1, sort_stripe, s);
    lap(s, PART_SORT);
}

// --- Shade -----------------------------------------------------------------
// Every cell takes a share of the light that passes it, so whatever lies behind cells gets less. In the ocean the
// light falls straight down, in a flat world it spreads from every lamp. A shadow does not reach forever: light from
// the sides fills it in again, so it fades with the distance. This is worked out for whole tiles, and only now and
// then: shade[] says how much of the light is left when it enters a tile. The cells of one tile do not shade each
// other. Light is not energy, so nothing has to be paid back.
#define SHADE_STEPS 15  // interval of working it out again
#define SHADE_MOST 31   // more cells than this in one tile count as this many
#define SHADE_SPOTS_APART 16.0f  // a bar or a ring casts shade from spots this far apart at most
#define SHADE_SPOTS_MOST 24

typedef struct {
    Sim *s;
    const Light *lamp;
    float pass[SHADE_MOST + 1];  // share of the light that a tile with so many cells lets through
    float fade;                  // share of a shadow that is gone one tile farther on
} Shade;

// These three go through rows of tiles
static void count_shading_cells(void *context, int begin, int end) {
    Sim *s = context;
    for (int t = begin * s->grid_w, last = mini(end, s->grid_h) * s->grid_w; t < last; t++) {
        int cells = 0;
        for (int j = s->tile_start[t]; j < s->tile_start[t + 1]; j++) cells += s->sorted_owner[j] >= 0;
        s->shade_cells[t] = (uint8_t)mini(cells, SHADE_MOST);
    }
}

static void clear_lamps(void *context, int begin, int end) {
    Sim *s = context;
    size_t from = (size_t)begin * s->grid_w, count = (size_t)(mini(end, s->grid_h) - begin) * s->grid_w;
    memset(&s->shade_lit[from], 0, count * sizeof s->shade_lit[0]);
    memset(&s->shade_all[from], 0, count * sizeof s->shade_all[0]);
}

static void mix_lamps(void *context, int begin, int end) {
    Sim *s = context;
    for (int t = begin * s->grid_w, last = mini(end, s->grid_h) * s->grid_w; t < last; t++)
        s->shade[t] = s->shade_all[t] > 0 ? s->shade_lit[t] / s->shade_all[t] : 1.0f;
}

// Ocean: down some columns of tiles
static void shade_columns(void *context, int begin, int end) {
    const Shade *shade = context;
    Sim *s = shade->s;
    int w = s->grid_w;
    end = mini(end, w);
    for (int x = begin; x < end; x++) s->shade[x] = 1.0f;
    for (int y = 1; y < s->grid_h; y++) {
        const float *above = &s->shade[(y - 1) * w];
        const uint8_t *cells = &s->shade_cells[(y - 1) * w];
        float *here = &s->shade[y * w];
        for (int x = begin; x < end; x++) here[x] = 1.0f - (1.0f - above[x] * shade->pass[cells[x]]) * (1.0f - shade->fade);
    }
}

// Flat world: one quarter of the tiles around a lamp, row by row away from it. What enters a tile is what left the
// two tiles before it on the way from the lamp, weighted by how much the way leads through each, and with the shadow
// faded by as much as that step leads away from the lamp. The four quarters do not need each other: each works out
// the two half lines that border it for itself, and adds up one of them.
static void shade_quarter(void *context, int begin, int end) {
    const Shade *shade = context;
    Sim *s = shade->s;
    const Light *lamp = shade->lamp;
    int w = s->grid_w, h = s->grid_h;
    int cx = clampi((int)lamp->x / TILE, 0, w - 1), cy = clampi((int)lamp->y / TILE, 0, h - 1);
    float radius = s->params.light_depth * lamp->reach;
    int reach = (int)(radius / TILE) + 2;
    for (int quarter = begin; quarter < end; quarter++) {
        // To the right and down, left and down, left and up, right and up. The first and the third add up the tiles
        // beside the lamp, the other two those above and below it, and the first the tile of the lamp itself.
        int sx = quarter == 0 || quarter == 3 ? 1 : -1, sy = quarter < 2 ? 1 : -1;
        bool adds_row = quarter % 2 == 0;
        int across = mini(sx > 0 ? w / 2 : (w - 1) / 2, reach);
        int along = mini(s->wraps ? (sy > 0 ? h / 2 : (h - 1) / 2) : sy > 0 ? h - 1 - cy : cy, reach);
        float rows[2][WORLD_MAX_W / TILE / 2 + 2] = {{0}};  // what left the tiles of the row before, and of this one
        for (int j = 0; j <= along; j++) {
            const float *before = rows[j & 1];
            float *left = rows[~j & 1];
            int ty = wrap_index(cy + sy * j, h);
            for (int i = 0; i <= across; i++) {
                int tx = wrap_index(cx + sx * i, w), t = ty * w + tx;
                float in = 1.0f;
                if (i + j > 0) {
                    // Around a corner it is two steps, which lead less far away from the lamp than two in a line
                    float steps = (float)(i + j), away = sqrtf((float)(i * i + j * j)) / steps;
                    in = 1.0f - (1.0f - ((float)i * left[i - (i > 0)] + (float)j * before[i]) / steps) * (1.0f - shade->fade * away);
                }
                left[i] = in * shade->pass[s->shade_cells[t]];
                bool mine = (i > 0 && j > 0) || (adds_row ? j == 0 && (i > 0 || quarter == 0) : i == 0 && j > 0);
                if (!mine) continue;
                float dx = wrap_delta(((float)tx + 0.5f) * TILE - lamp->x, s->width), dy = wrap_delta(((float)ty + 0.5f) * TILE - lamp->y, s->wrap_h);
                float bright = lamp->strength * light_left(sqrtf(dx * dx + dy * dy), radius);
                s->shade_lit[t] += bright * in;
                s->shade_all[t] += bright;
            }
        }
    }
}

static void update_shade(Sim *s) {
    Shade shade = {.s = s};
    for (int cells = 0; cells <= SHADE_MOST; cells++) shade.pass[cells] = powf(1.0f - clampf(s->params.shade, 0, 1), (float)cells / TILE);
    shade.fade = 1.0f - powf(0.5f, TILE / fmaxf(s->params.shade_reach, 0.01f));
    jobs_run(s->jobs, s->grid_h, 16, count_shading_cells, s);
    if (s->params.world == WORLD_OCEAN) {
        jobs_run(s->jobs, s->grid_w, 64, shade_columns, &shade);
        return;
    }
    jobs_run(s->jobs, s->grid_h, 16, clear_lamps, s);
    for (int i = 0; i < s->params.light_count; i++) {
        // A bar or a ring casts shade as a row of spots along it, one every SHADE_SPOTS_APART at most
        // A box as rows of such spots, as many across as fit
        const Light *l = &s->params.lights[i];
        int spots = 1, across = 1;
        if (l->shape == LIGHT_BAR || l->shape == LIGHT_BOX) spots = clampi((int)(l->size / SHADE_SPOTS_APART) + 1, 2, SHADE_SPOTS_MOST);
        if (l->shape == LIGHT_BOX) {
            across = clampi((int)(l->width / SHADE_SPOTS_APART) + 1, 1, SHADE_SPOTS_MOST / spots > 1 ? SHADE_SPOTS_MOST / spots : 1);
            spots *= across;
        }
        if (l->shape == LIGHT_RING) spots = clampi((int)(TAU * l->size / SHADE_SPOTS_APART) + 1, 6, SHADE_SPOTS_MOST);
        for (int k = 0; k < spots; k++) {
            Light spot = *l;
            spot.shape = LIGHT_SPOT;
            spot.x = l->cx;
            spot.y = l->cy;
            if (l->shape == LIGHT_BAR || l->shape == LIGHT_BOX) {
                int rows = spots / across, row = k % rows, column = k / rows;
                float along = l->size * ((float)row / (rows - 1) - 0.5f);
                float side = across > 1 ? l->width * ((float)column / (across - 1) - 0.5f) : 0;
                spot.x += along * l->ux - side * l->uy;
                spot.y += along * l->uy + side * l->ux;
            } else if (l->shape == LIGHT_RING) {
                float turn = TAU * k / spots;
                spot.x += l->size * cosf(turn);
                spot.y += l->size * sinf(turn);
            }
            spot.x -= floorf(spot.x / s->width) * s->width;
            spot.y = s->wraps ? spot.y - floorf(spot.y / s->height) * s->height : clampf(spot.y, 0, s->height);
            shade.lamp = &spot;
            jobs_run(s->jobs, 4, 1, shade_quarter, &shade);
        }
    }
    jobs_run(s->jobs, s->grid_h, 16, mix_lamps, s);
}

// Position on a Z-shaped curve: blocks close in the world are mostly close on it
static int reorder_key(const Body *b) {
    int x = (int)b->x / REORDER_BLOCK, y = (int)b->y / REORDER_BLOCK, key = 0;
    for (int bit = 0; bit < 7; bit++) key |= (x >> bit & 1) << (2 * bit) | (y >> bit & 1) << (2 * bit + 1);
    return key;
}

// Copies the part in use of something whose rest is 0 to a place where a part of the given size was in use before
ALWAYS_INLINE void move_used(void *to, const void *from, size_t used, size_t before) {
    memcpy(to, from, used);
    if (before > used) memset((char *)to + used, 0, before - used);
}

// Speed: this only moves memory, 1.4 KB per creature, and no more can be moved per second than the memory delivers.
// Half of it is places for cells and wires that most creatures do not have. Those are 0 here and, beyond what the
// creature that was there before used, also where they go. So only what is in use is moved, and what the one
// before used on top of that is cleared. The result is the same as if everything had been copied.
static void copy_reordered(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        int from = s->order[i];
        const Signals *signals = &s->signals[from];
        const Wiring *wiring = &s->wirings[from];
        Signals *signals_to = &s->spare_signals[i];
        Wiring *wiring_to = &s->spare_wirings[i];
        size_t cells = s->bodies[from].cell_count, cells_before = s->spare_bodies[i].cell_count;
        size_t wires = (size_t)wiring->count, wires_before = (size_t)wiring_to->count;
#define X(type, name) s->spare_##name[i] = s->name[from];
        CREATURE_ARRAYS_WHOLE(X)
#undef X
        move_used(s->spare_cells[i].of, s->cells[from].of, cells * sizeof(Cell), cells_before * sizeof(Cell));
        move_used(signals_to->of, signals->of, cells * sizeof(float), cells_before * sizeof(float));
        move_used(signals_to->nearness, signals->nearness, cells * sizeof(float), cells_before * sizeof(float));
        move_used(signals_to->angle, signals->angle, cells * sizeof(float), cells_before * sizeof(float));
        move_used(signals_to->kin, signals->kin, cells * sizeof(float), cells_before * sizeof(float));
        memcpy(wiring_to, wiring, offsetof(Wiring, wires));
        move_used(wiring_to->wires, wiring->wires, wires * sizeof(Wire), wires_before * sizeof(Wire));
    }
}

static void key_chunk(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) s->reorder_keys[i] = (uint16_t)reorder_key(&s->bodies[i]);
}

// Keeps creatures that are close in the world close in memory
static void reorder_creatures(Sim *s) {
    static const int KEYS = REORDER_KEYS;
    int start[REORDER_KEYS + 1] = {0};
    // Speed: the keys are worked out on all threads and kept, because reading every body takes far longer than sorting
    jobs_run(s->jobs, s->creature_count, CHUNK, key_chunk, s);
    for (int i = 0; i < s->creature_count; i++) start[s->reorder_keys[i] + 1]++;
    for (int k = 0; k < KEYS; k++) start[k + 1] += start[k];
    for (int i = 0; i < s->creature_count; i++) s->order[start[s->reorder_keys[i]]++] = i;
    jobs_run(s->jobs, s->creature_count, CHUNK, copy_reordered, s);

#define X(type, name) { type *old = s->name; s->name = s->spare_##name; s->spare_##name = old; }
    CREATURE_ARRAYS(X)
#undef X
}

// --- Physics --------------------------------------------------------------
// (rx, ry) is the point of application relative to the centre of mass
static void apply_force(Body *b, float rx, float ry, float fx, float fy) {
    b->fx += fx;
    b->fy += fy;
    b->torque += rx * fy - ry * fx;
}

// Things touch as discs: spring, damping and friction at the contact. Computes the force on
// the first disc; (dx, dy) and (rvx, rvy) are the position and velocity of the second one
// relative to it. The other side computes the exact opposite for itself, so threads never
// write to the same creature or food.
// Holding is a constant pull on top of the contact: it ends when something pulls harder. Returns the pressure.
typedef struct { float pull, friction; } Hold;

// Both sides work out the same. Two that hold each other are not stronger than one.
static Hold hold_between(const Sim *s, int a, int b) {
    if ((a | b) == 0) return (Hold){0};  // nearly always
    if (a > TOUCH_GRIP) a = 0;
    if (b > TOUCH_GRIP) b = 0;
    float strength = (float)(a > b ? a : b) / TOUCH_GRIP;
    return (Hold){strength * s->params.grip, strength * GRIP_FRICTION};
}

static float contact_force(float dx, float dy, float d2, float reach, float rvx, float rvy, Hold hold, float *fx, float *fy) {
    float d = sqrtf(d2), nx = dx / d, ny = dy / d;
    float vn = rvx * nx + rvy * ny;
    float vt = -rvx * ny + rvy * nx;
    float fn = above_zero(STIFFNESS * (reach - d) - DAMPING * vn);  // the contact itself never pulls
    float ft = -(FRICTION + hold.friction) * vt, push = fn - hold.pull;
    *fx = ny * ft - nx * push;
    *fy = -ny * push - nx * ft;
    return fn;
}

// Closest mouth wins the food, see eat_claimed_food
static void claim_food(Sim *s, int food, int creature, float d2) {
    atomic_min_u64(&s->food_claim[food], (uint64_t)(d2 * 1e6f) << 32 | (uint32_t)creature);
    s->bodies[creature].reaches_food = true;
}

// A cell that looks for what it touches
typedef struct {
    int creature, cell;
    float x, y;
    bool eats;       // takes in food
    int touch;       // like Sim.item_touch
    float pressure;  // result: force between it and other creatures
    bool touches;    // result: whether there is anything
    bool meets;      // result: whether there is another creature
} Toucher;

// (inline only so that compilers do not complain: here just the tests use it, see act_chunk)
ALWAYS_INLINE Toucher toucher(const Sim *s, int creature, int cell) {
    int n = s->first_cell[creature] + cell;
    return (Toucher){.creature = creature, .cell = cell, .x = s->item_x[n], .y = s->item_y[n], .touch = s->item_touch[n]};
}

// A child lies on top of its parent at first. Until they have separated, they only push each other gently apart, along
// the line between their middles: the usual contact would throw them apart, or lock large bodies into each other.
static void part_from(const Sim *s, Body *a, const Body *b) {
    float dx = wrap_delta(a->x - b->x, s->width), dy = wrap_delta(a->y - b->y, s->wrap_h), d = sqrtf(dx * dx + dy * dy);
    if (d < 1e-4f) {
        dx = a->id > b->id ? 1.0f : -1.0f;
        dy = 0;
        d = 1;
    }
    a->fx += s->params.parting * dx / d;
    a->fy += s->params.parting * dy / d;
    a->on_parent |= a->parting_from == b->id;
}

// The cell meets another item, which is less than 1 away. Damage works like the forces: each creature
// computes only what happens to itself.
static void touch_item(Sim *s, Toucher *t, int other, int other_touch, float dx, float dy, float d2) {
    if (other == EATEN || d2 < 1e-8f) return;
    Body *a = &s->bodies[t->creature];
    float x = t->x, y = t->y;
    float fx, fy;
    Hold hold = hold_between(s, t->touch, other_touch);
    if (other >= 0) {
        const Body *b = &s->bodies[other];
        if (a->parting_from == b->id || b->parting_from == a->id) {
            part_from(s, a, b);
            return;
        }
        float px = x + dx * 0.5f, py = y + dy * 0.5f;
        float arx = wrap_delta(px - a->x, s->width), ary = wrap_delta(py - a->y, s->wrap_h);
        float brx = wrap_delta(px - b->x, s->width), bry = wrap_delta(py - b->y, s->wrap_h);
        float pressure = contact_force(dx, dy, d2, 1.0f, (b->vx - b->spin * bry) - (a->vx - a->spin * ary),
                      (b->vy + b->spin * brx) - (a->vy + a->spin * arx), hold, &fx, &fy);
        apply_force(a, arx, ary, fx, fy);
        t->pressure += pressure;
        t->touches = t->meets = true;
        if (other_touch > TOUCH_GRIP) {
            bool bitten = other_touch != TOUCH_SHARP;
            Cell *cell = &s->cells[t->creature].of[t->cell];
            cell->damage += (bitten ? bite_strength(other_touch) * s->params.bite : pressure * s->params.spike_damage) * SIM_DT;
            if (cell->damage >= s->params.cells[cell->type].toughness) {
                a->injured = true;
                if (bitten) s->bitten_by[t->creature] = other;
            }
        }
        return;
    }
    if (d2 >= FOOD_REACH * FOOD_REACH) return;
    hold.friction *= FOOD_MASS;  // food is so light that it would start to shake
    const Food *f = &s->food[~other];
    float to_contact = 0.5f / FOOD_REACH;
    float rx = wrap_delta(x + dx * to_contact - a->x, s->width), ry = wrap_delta(y + dy * to_contact - a->y, s->wrap_h);
    contact_force(dx, dy, d2, FOOD_REACH, f->vx - (a->vx - a->spin * ry), f->vy - (a->vy + a->spin * rx), hold, &fx, &fy);
    t->touches = true;
    apply_force(a, rx, ry, fx, fy);
    if (t->eats) claim_food(s, ~other, t->creature, d2);
}

// The surface and the floor are solid, and can be held. They do not give way, so that can be firmer.
ALWAYS_INLINE void touch_edges(const Sim *s, Body *b, Toucher *t) {
    float above = s->top_edge - t->y, below = t->y - s->bottom_edge;  // never where the top and the bottom meet
    if (above <= 0 && below <= 0) return;
    Hold hold = hold_between(s, t->touch, 0);
    float rx = wrap_delta(t->x - b->x, s->width), ry = t->y - b->y;
    float push = STIFFNESS * fmaxf(above, below) - hold.pull;
    apply_force(b, rx, ry, -2 * hold.friction * (b->vx - b->spin * ry), above > 0 ? push : -push);
    t->touches = true;
}

// Stone works like the floor
static void touch_stone(const Sim *s, Body *b, Toucher *t) {
    Contact contacts[4];
    int n = stone_contacts(s, t->x, t->y, 0.5f, contacts);
    if (n == 0) return;
    Hold hold = hold_between(s, t->touch, 0);
    float rx = wrap_delta(t->x - b->x, s->width), ry = wrap_delta(t->y - b->y, s->wrap_h);
    float vx = b->vx - b->spin * ry, vy = b->vy + b->spin * rx;
    for (int i = 0; i < n; i++) {
        Contact c = contacts[i];
        float push = STIFFNESS * at_most_one(c.depth) - hold.pull, slide = 2 * hold.friction * (vy * c.nx - vx * c.ny);
        apply_force(b, rx, ry, push * c.nx + slide * c.ny, push * c.ny - slide * c.nx);
    }
    t->touches = true;
}

#ifdef USE_SSE2
// Which of the four items from j on are closer than the root of reach2 to a position and do not belong to owner, as bits
ALWAYS_INLINE int near_four(const Sim *s, int j, __m128 x4, __m128 y4, __m128 shift_x4, __m128i owner4, __m128 reach2) {
    __m128 dx = _mm_add_ps(_mm_sub_ps(_mm_loadu_ps(&s->sorted_x[j]), x4), shift_x4);
    __m128 dy = _mm_sub_ps(_mm_loadu_ps(&s->sorted_y[j]), y4);
    __m128 near4 = _mm_cmplt_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy)), reach2);
    __m128i own = _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i *)&s->sorted_owner[j]), owner4);
    return _mm_movemask_ps(_mm_andnot_ps(_mm_castsi128_ps(own), near4));
}

// The same for the eight items from j on, of which only the first `left` count
ALWAYS_INLINE int near_eight(const Sim *s, int j, int left, __m128 x4, __m128 y4, __m128 shift_x4, __m128i owner4, __m128 reach2) {
    int hits = near_four(s, j, x4, y4, shift_x4, owner4, reach2) | near_four(s, j + 4, x4, y4, shift_x4, owner4, reach2) << 4;
    return hits & ((1 << (left < 8 ? left : 8)) - 1);
}
#endif

// Everything in one run of sorted items that a cell touches.
// Speed: the processor guesses which way each branch goes, and a wrong guess costs more than testing a
// few items. So this always tests eight items at once, whether the run has that many or not (even none):
// while nothing touches, every branch goes the same way nearly every time. Do not turn it into a loop
// that stops at the end of the run.
ALWAYS_INLINE void touch_run(Sim *s, Toucher *t, int from, int to, float shift_x, float shift_y) {
    float x = t->x, y = t->y - shift_y;  // the same as adding the shift to each distance
#ifdef USE_SSE2
    __m128 x4 = _mm_set1_ps(x), y4 = _mm_set1_ps(y), shift_x4 = _mm_set1_ps(shift_x), reach2 = _mm_set1_ps(1.0f);
    __m128i creature4 = _mm_set1_epi32(t->creature);
    int j = from;
    do {
        // Items past the end can be real neighbours from the next row and would count twice
        int hits = near_eight(s, j, to - j, x4, y4, shift_x4, creature4, reach2);
        while (hits) {
            int k = j + lowest_bit(hits);
            hits &= hits - 1;
            float hx = s->sorted_x[k] - x + shift_x, hy = s->sorted_y[k] - y;
            touch_item(s, t, s->sorted_owner[k], s->sorted_touch[k], hx, hy, hx * hx + hy * hy);
        }
        j += 8;
    } while (j < to);
#else
    for (int j = from; j < to; j++) {
        float dx = s->sorted_x[j] - x + shift_x, dy = s->sorted_y[j] - y;
        float d2 = dx * dx + dy * dy;
        if (d2 < 1.0f && s->sorted_owner[j] != t->creature) touch_item(s, t, s->sorted_owner[j], s->sorted_touch[j], dx, dy, d2);
    }
#endif
}

// For the few cells at the left and right edge of the world, or exactly between two tiles
static void touch_neighbours_anywhere(Sim *s, Toucher *t) {
    Range ranges[9];
    int n = nearby(s, t->x, t->y, 1.0f, ranges);
    for (int r = 0; r < n; r++) touch_run(s, t, ranges[r].from, ranges[r].to, ranges[r].shift_x, ranges[r].shift_y);
}

// Finds everything a cell touches.
// Speed: this is the innermost loop of the simulation. It does by hand what nearby() does, for the usual
// case of two rows of tiles that do not cross the edge of the world, and always looks at exactly two rows
// (the second may be empty), so that it runs the same way for nearly every cell. The order in which things
// are found must stay the same, because forces are added up in that order.
ALWAYS_INLINE void touch_neighbours(Sim *s, Toucher *t) {
    int w = s->grid_w, h = s->grid_h;
    float x = t->x, y = t->y;
    int tx = mini((int)x / TILE, w - 1), ty = clampi((int)y / TILE, 0, h - 1);
    float in_x = x - (float)(tx * TILE), in_y = clampf(y - (float)(ty * TILE), 0, TILE), far = 1.0f + NEAR_MARGIN;
    int x0 = tx - (in_x < far), x1 = tx + (in_x > TILE - far);
    int y0 = ty - (in_y < far), y1 = ty + (in_y > TILE - far);
    if (y0 < 0 && !s->wraps) y0 = 0;
    if (y1 > h - 1 && !s->wraps) y1 = h - 1;
    if (x0 < 0 || x1 >= w || y0 < 0 || y1 > h - 1 || y1 - y0 > 1) {
        touch_neighbours_anywhere(s, t);
        return;
    }
    const int *first = &s->tile_start[y0 * w + x0], *second = first + (y1 - y0) * w;
    int span = x1 - x0 + 1;
    touch_run(s, t, first[0], first[span], 0, 0);
    touch_run(s, t, second[0], y1 > y0 ? second[span] : second[0], 0, 0);
}

// Force of everything that touches a piece of food. Contacts between two pieces are weaker, like their
// mass. Being solid to each other also limits how many fit in a tile, which keeps this fast.
// The force of item j on a piece of food, which is at (dx, dy) from it and closer than FOOD_REACH
ALWAYS_INLINE void push_food_from(const Sim *s, const Food *f, int j, float dx, float dy, float *fx, float *fy) {
    float d2 = dx * dx + dy * dy;
    int other = s->sorted_owner[j];
    if (d2 < 1e-8f || other == EATEN) return;  // also itself
    float x, y, part = 1;
    if (other < 0) {
        const Food *o = &s->food[~other];
        if (d2 >= 4 * FOOD_RADIUS * FOOD_RADIUS) return;
        contact_force(dx, dy, d2, 2 * FOOD_RADIUS, o->vx - f->vx, o->vy - f->vy, (Hold){0}, &x, &y);
        part = FOOD_MASS;
    } else {
        const Body *b = &s->bodies[other];
        Hold hold = hold_between(s, s->sorted_touch[j], 0);
        hold.friction *= FOOD_MASS;
        float to_contact = 0.5f / FOOD_REACH;
        float rx = wrap_delta(s->sorted_x[j] - dx * to_contact - b->x, s->width);
        float ry = wrap_delta(s->sorted_y[j] - dy * to_contact - b->y, s->wrap_h);
        contact_force(dx, dy, d2, FOOD_REACH, (b->vx - b->spin * ry) - f->vx, (b->vy + b->spin * rx) - f->vy, hold, &x, &y);
    }
    *fx += x * part;
    *fy += y * part;
}

static void push_food(const Sim *s, int food, float *fx, float *fy) {
    const Food *f = &s->food[food];
    Range ranges[9];
    int n = nearby(s, f->x, f->y, FOOD_REACH, ranges);
    *fx = *fy = 0;
#ifdef USE_SSE2
    // Speed: like touch_run, eight items at a time. Most food touches nothing.
    __m128 x4 = _mm_set1_ps(f->x), y4 = _mm_set1_ps(f->y), reach2 = _mm_set1_ps(FOOD_REACH * FOOD_REACH);
    __m128i none4 = _mm_set1_epi32(EATEN);
    for (int r = 0; r < n; r++) {
        __m128 shift_x4 = _mm_set1_ps(ranges[r].shift_x);
        y4 = _mm_set1_ps(f->y - ranges[r].shift_y);
        for (int j = ranges[r].from; j < ranges[r].to; j += 8) {
            int hits = near_eight(s, j, ranges[r].to - j, x4, y4, shift_x4, none4, reach2);
            while (hits) {
                int k = j + lowest_bit(hits);
                hits &= hits - 1;
                push_food_from(s, f, k, s->sorted_x[k] - f->x + ranges[r].shift_x, s->sorted_y[k] - f->y + ranges[r].shift_y, fx, fy);
            }
        }
    }
#else
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            float dx = s->sorted_x[j] - f->x + ranges[r].shift_x, dy = s->sorted_y[j] - f->y + ranges[r].shift_y;
            if (dx * dx + dy * dy < FOOD_REACH * FOOD_REACH) push_food_from(s, f, j, dx, dy, fx, fy);
        }
#endif
}

// Runs when creatures are done looking at food, but before they move themselves
static void push_food_chunk(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++)
        if (s->food[i].energy > 0) push_food(s, i, &s->food[i].fx, &s->food[i].fy);
}

static void move_food_chunk(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        Food *f = &s->food[i];
        if (f->energy == 0) continue;
        float wx, wy;
        water_velocity(s, f->x, f->y, &wx, &wy);
        f->vx += (f->fx / FOOD_MASS + (wx - f->vx) * s->params.drag) * SIM_DT;
        f->vy += (f->fy / FOOD_MASS + (wy + s->params.sink * f->sink - f->vy) * s->params.drag) * SIM_DT;
        f->x = wrap_position(f->x + f->vx * SIM_DT, s->width);
        float y = f->y + f->vy * SIM_DT;
        f->y = s->wraps ? wrap_position(y, s->height) : clampf(y, FOOD_RADIUS, s->height - FOOD_RADIUS);
        if (f->y != y && !s->wraps) f->vy = 0;  // the surface and the floor stop it
        if (!beside_stone(s, f->x, f->y)) continue;
        Contact contacts[4];
        int n = stone_contacts(s, f->x, f->y, FOOD_RADIUS, contacts);
        for (int k = 0; k < n; k++) {  // and so does stone
            Contact c = contacts[k];
            float inward = fminf(0, f->vx * c.nx + f->vy * c.ny);
            f->x = wrap_position(f->x + c.nx * c.depth, s->width);
            f->y = s->wraps ? wrap_position(f->y + c.ny * c.depth, s->height) : clampf(f->y + c.ny * c.depth, FOOD_RADIUS, s->height - FOOD_RADIUS);
            f->vx -= inward * c.nx;
            f->vy -= inward * c.ny;
        }
    }
}

static void integrate(const Sim *s, Body *b) {
    b->vx += b->fx * b->inv_mass * SIM_DT;
    b->vy += b->fy * b->inv_mass * SIM_DT;
    b->spin += b->torque * b->inv_inertia * SIM_DT;
    float wx, wy;
    water_velocity(s, b->x, b->y, &wx, &wy);
    // A normal cell is as heavy as water. Heavier bodies sink, lighter ones rise.
    float sink = s->params.sink * (1.0f / (b->inv_mass * b->cell_count) - 1.0f);
    b->vx += (wx - b->vx) * s->params.drag * SIM_DT;
    b->vy += (wy + sink - b->vy) * s->params.drag * SIM_DT;
    b->spin *= 1.0f - s->params.spin_drag * SIM_DT;
    b->x = wrap_position(b->x + b->vx * SIM_DT, s->width);
    float y = b->y + b->vy * SIM_DT;
    b->y = s->wraps ? wrap_position(y, s->height) : clampf(y, 0, s->height);  // only a safety net, see touch_edges
    b->angle += b->spin * SIM_DT;
    if (b->angle > TAU) b->angle -= TAU;
    if (b->angle < 0) b->angle += TAU;
    b->co = cosf(b->angle);
    b->si = sinf(b->angle);
}

// --- Signals --------------------------------------------------------------
typedef struct {
    float sum[MAX_BODY_CELLS];    // of everything that arrives at a cell, weighted
    float first[MAX_BODY_CELLS];  // the part from its first wire
    float turn[MAX_BODY_CELLS];   // the same sum for the turn input
} Inputs;

// Reads only the outputs of the last step, so a signal takes one step per wire, loops are
// harmless, and the order of the cells does not matter.
static void gather_inputs(const Wiring *wiring, const Signals *signals, Inputs *in) {
    memset(in, 0, sizeof *in);
    uint32_t seen = 0;
    for (int i = 0; i < wiring->count; i++) {
        Wire w = wiring->wires[i];
        float value = wire_source(signals, w) * (float)w.weight / WEIGHT_ONE;
        if (w.input == INPUT_TURN) {
            in->turn[w.to] += value;
            continue;
        }
        in->sum[w.to] += value;
        if (!(seen >> w.to & 1)) in->first[w.to] = value;
        seen |= 1u << w.to;
    }
}

// before is what it put out in the step before
static float neuron_output(const Sim *s, const Body *b, int k, float sum, float first, bool connected, float before) {
    float result = sum, time = fmaxf(s->params.neuron_time, SIM_DT);
    switch (s->cells[b - s->bodies].of[k].setting) {
        case NEURON_RELU: result = fmaxf(0, sum); break;
        case NEURON_COS: result = cosf(sum * TAU / 2); break;
        case NEURON_TAN: result = tanf(sum * TAU / 4); break;
        case NEURON_DIVIDE: {  // the first input by all others together
            float rest = sum - first;
            result = fabsf(rest) > 1e-6f ? first / rest : 0;
            break;
        }
        case NEURON_MULTIPLY: result = 4 * first * (sum - first); break;  // two equal weights are 0.5 each, this makes up for it
        case NEURON_SIZE: result = fabsf(sum); break;
        case NEURON_SWITCH: result = sum > 0 ? 1.0f : 0.0f; break;
        case NEURON_MEMORY: result = before + (sum - before) * fminf(1, SIM_DT / time); break;
        case NEURON_RHYTHM: result = sinf(TAU * (fmodf(b->age / time, 1) + sum / 2)); break;
        case NEURON_RANDOM: {
            uint64_t moment = mix(b->id + ((uint64_t)k << 32) + ((uint64_t)(b->age / time) << 40));
            result = rnd_range(&moment, -1, 1) * (connected ? sum : 1);
            break;
        }
        case NEURON_PAIN: {  // the most damaged cell, 0 = whole, 1 = broken; an input scales it
            const Cell *cells = s->cells[b - s->bodies].of;
            float most = 0;
            for (int j = 0; j < b->cell_count; j++) most = fmaxf(most, cells[j].damage / s->params.cells[cells[j].type].toughness);
            result = most * (connected ? sum : 1);
            break;
        }
        default: break;
    }
    return clampf(result, -1, 1);
}

// --- Vision ---------------------------------------------------------------
static float turn_between(float from, float to) {  // the shorter way, -TAU / 2 to TAU / 2
    float a = fmodf(to - from, TAU);
    return a > TAU / 2 ? a - TAU : a < -TAU / 2 ? a + TAU : a;
}

// The area is the same for every view, so a narrow one reaches farther
static View view_of(const Sim *s, int creature, int eye) {
    int setting = s->cells[creature].of[eye].setting, width = eye_width(setting);
    float range = s->params.sight * sqrtf(s->traits[creature].of[TRAIT_SIGHT] * EYE_WIDTHS / width);
    return (View){.range = fminf(range, s->width / 2 - TILE),  // or it would see things twice
                  .middle = s->bodies[creature].angle + TAU / 4 * eye_faces(setting),
                  .half_width = TAU / EYE_WIDTHS / 2 * width};
}

// Goes through everything in the tiles that the view covers
// who: the owner of the nearest one
static int look_for_things(const Sim *s, int creature, const View *v, bool food, float x, float y, float *nearest, float *dx, float *dy, int *who) {
    float r = v->range, x0 = -r, x1 = r, y0 = -r, y1 = r;
    float mx = cosf(v->middle), my = sinf(v->middle), edge = cosf(v->half_width);
    bool all = v->half_width > TAU / 2 - 0.01f;
    if (!all) {  // the box around the view: the eye, both ends of the arc, and the sides of the circle that it reaches
        float across = sinf(v->half_width), ax = mx * edge - my * across, ay = my * edge + mx * across, bx = mx * edge + my * across, by = my * edge - mx * across;
        x0 = -mx >= edge ? -r : r * fminf(0, fminf(ax, bx));
        x1 = mx >= edge ? r : r * fmaxf(0, fmaxf(ax, bx));
        y0 = -my >= edge ? -r : r * fminf(0, fminf(ay, by));
        y1 = my >= edge ? r : r * fmaxf(0, fmaxf(ay, by));
    }
    int w = s->grid_w, h = s->grid_h, left = (int)floorf((x + x0) / TILE), right = (int)floorf((x + x1) / TILE);
    int top = (int)floorf((y + y0) / TILE), bottom = (int)floorf((y + y1) / TILE);
    if (!s->wraps) {
        top = clampi(top, 0, h - 1);
        bottom = clampi(bottom, 0, h - 1);
    } else if (bottom - top >= h) bottom = top + h - 1;  // each row once
    int seen = 0;
    float best = r * r;
    for (int ty = top; ty <= bottom; ty++) {
        int row = ty < 0 ? ty + h : ty >= h ? ty - h : ty;
        float from_y = ty < 0 ? y + s->height : ty >= h ? y - s->height : y;  // the eye, as seen from the copy above or below
        for (int part = -1; part <= 1; part++) {  // the world itself and its copies to the sides
            int from = left > part * w ? left - part * w : 0, to = mini(right - part * w, w - 1);
            if (from > to) continue;
            const int *start = &s->tile_start[row * w];
            float shift = part * s->width - x;
            for (int j = start[from]; j < start[to + 1]; j++) {
                int owner = s->sorted_owner[j];
                if (food ? owner >= 0 || owner == EATEN : owner < 0 || owner == creature) continue;
                float px = s->sorted_x[j] + shift, py = s->sorted_y[j] - from_y, d2 = px * px + py * py;
                if (d2 >= r * r || (!all && px * mx + py * my < edge * sqrtf(d2))) continue;
                seen++;
                if (d2 >= best) continue;
                best = d2;
                *dx = px;
                *dy = py;
                *who = owner;
            }
        }
    }
    *nearest = sqrtf(best);
    return seen;
}

static void look(Sim *s, int creature, int eye, float x, float y, float health) {
    Signals *out = &s->signals[creature];
    View v = view_of(s, creature, eye);
    float nearest = 0, dx = 0, dy = 0;
    bool food = eye_sees(s->cells[creature].of[eye].setting) == SEES_FOOD;
    int who = -1, seen = v.range > 0 ? look_for_things(s, creature, &v, food, x, y, &nearest, &dx, &dy, &who) : 0;
    out->of[eye] = health * seen / (seen + SEEN_HALF);
    out->nearness[eye] = seen ? health * (1 - nearest / v.range) : 0;
    out->angle[eye] = seen ? health * turn_between(v.middle, atan2f(dy, dx)) / (TAU / 2) : 0;
    float apart = who >= 0 ? fabsf(s->traits[who].of[TRAIT_MARK] - s->traits[creature].of[TRAIT_MARK]) : INFINITY;
    out->kin[eye] = health * above_zero(1 - apart / fmaxf(s->params.kin_range, 1e-6f));  // food and nothing: 0
}

// --- Cell behaviour -------------------------------------------------------
// Where most of the light comes from, in turns clockwise on the screen, 0 = from the right
static float light_direction(const Sim *s, float x, float y) {
    if (s->params.world == WORLD_OCEAN) return -0.25f;
    const Params *p = &s->params;
    float sum_x = 0, sum_y = 0;  // brighter ones count more
    for (int i = 0; i < p->light_count; i++) {
        const Light *l = &p->lights[i];
        float dx = wrap_delta(x - l->cx, s->width), dy = wrap_delta(y - l->cy, s->wrap_h);
        light_offset(l, &dx, &dy);  // from the nearest point of it
        dx = -dx;
        dy = -dy;
        float away = sqrtf(dx * dx + dy * dy) + 1e-6f;
        float bright = l->strength * light_left(away, p->light_depth * l->reach);
        sum_x += dx / away * bright;
        sum_y += dy / away * bright;
    }
    return atan2f(sum_y, sum_x) / TAU;
}

// Changes to the water that a thread has collected for one tile and not handed in yet.
// Speed: handing in is an atomic operation. That is slow, and it stops the processor from working on
// several cells at the same time. The cells of a creature and of its neighbours mostly lie in the same
// tile, so their changes are added up here first. The sum that arrives is the same. Whoever uses a note
// must hand it in at the end.
typedef struct { int tile; Energy change; } WaterNote;

static void hand_in_water(Sim *s, WaterNote *note) {
    if (note->change != 0) atomic_add_i32(&s->water_change[note->tile], note->change);
    note->change = 0;
}

ALWAYS_INLINE void change_water_tile(Sim *s, WaterNote *note, int tile, Energy change) {
    if (tile != note->tile) {
        hand_in_water(s, note);
        note->tile = tile;
    }
    note->change += change;
}

ALWAYS_INLINE void change_water(Sim *s, WaterNote *note, float x, float y, Energy change) {
    change_water_tile(s, note, water_at(s, x, y), change);
}

// Several mouths may touch the same food. All of them claim it first, then the closest one
// eats it. Uses the grid, which still has the positions from the start of the step.
// A mouth also takes what another mouth of its creature has claimed, anywhere in the 3 x 3 tiles around it.
static void eat_claimed_food(Sim *s, int creature, float x, float y, Energy *content, float share, WaterNote *water) {
    Range ranges[9];
    int n = nearby(s, x, y, TILE, ranges);
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            if (s->sorted_owner[j] >= 0 || s->sorted_owner[j] == EATEN) continue;
            int i = ~s->sorted_owner[j];
            uint64_t claim = s->food_claim[i];
            if (claim == NO_CLAIM || (uint32_t)claim != (uint32_t)creature) continue;
            change_water(s, water, x, y, take_in(s, content, share, &s->food[i].energy));
            s->food_claim[i] = NO_CLAIM;
        }
}

// First half of a step: reads other creatures and food, changes only its own creature
static void act_chunk(void *context, int begin, int end) {
    Sim *s = context;
    float per_damage[CELL_TYPE_COUNT];
    for (int t = 0; t < CELL_TYPE_COUNT; t++) per_damage[t] = 1 / s->params.cells[t].toughness;
    // Speed: read once. The compiler cannot know that writing to a creature leaves these numbers alone,
    // and would read and convert them again for every cell.
    const Energy mouth_full = ENERGY(s->params.mouth_size);
    const float leaf_share = s->params.leaf_rate * SIM_DT, chemo_share = s->params.chemo_rate * SIM_DT;
    // A full bladder makes the body sink as if one of its cells weighed 1 + bladder_lift. As a force at the centre of
    // mass, like the sinking itself (see integrate): drag times the mass times the speed it adds, per cell of the body.
    const float lift = s->params.sink * s->params.bladder_lift * s->params.drag;
    const bool shaded = s->shaded;
    WaterNote water = {0};
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        Cell *cells = s->cells[i].of;
        // Speed: see FETCH. Only bodies of this chunk are looked at, others are being written by other threads.
        int later = i + FETCH_AHEAD_ACT;
        FETCH(&s->cells[later]);
        if (later < end && s->bodies[later].wired) fetch_wiring(s, later);
        float *signal = s->signals[i].of;
        const float pace = b->pace;
        bool wired = b->wired;  // without wires nobody reads the signals
        uint32_t connected = wired ? s->wirings[i].connected : 0, turned = wired ? s->wirings[i].turned : 0;
        Inputs in;
        if (wired) gather_inputs(&s->wirings[i], &s->signals[i], &in);
        b->fx = b->fy = b->torque = 0;
        s->event[i] = EVENT_NONE;

        // Used energy is not lost, it dissolves in the water
        Energy used = mini(b->energy, ENERGY((b->upkeep + b->effort) * s->params.upkeep * SIM_DT));
        b->energy -= used;
        change_water(s, &water, b->x, b->y, used);

        b->reaches_food = b->injured = b->on_parent = false;
        s->bitten_by[i] = -1;
        b->effort = 0;
        int first = s->first_cell[i], count = b->cell_count;
        for (int k = 0; k < count; k++) {
            // Speed: the same as toucher(s, i, k), written out. Visual Studio builds the copy that a function
            // returns in memory first, which made the whole step a fifth slower when measured.
            float x = s->item_x[first + k], y = s->item_y[first + k];
            Toucher touch = {.creature = i, .cell = k, .x = x, .y = y, .touch = s->item_touch[first + k]};
            touch_edges(s, b, &touch);
            if (beside_stone(s, x, y)) touch_stone(s, b, &touch);
            touch.eats = cells[k].type == CELL_MOUTH && cells[k].setting < DIET_ONLY_PREY && cells[k].content < mouth_full;
            touch_neighbours(s, &touch);
            // A damaged cell does less, and its signal is weaker
            float health = health_of(cells[k].damage, per_damage[cells[k].type]);
            switch (cells[k].type) {
                case CELL_LEAF: {
                    // All leaves see the water as it was at the start of the step
                    float light = sim_light(s, x, y) * (shaded ? s->shade[s->item_tile[first + k]] : 1.0f);
                    float share = leaf_share * light * health * pace;
                    int tile = water_at(s, x, y);
                    Energy offered = (Energy)((float)s->water[tile] * share);
                    Energy taken = mini(offered, b->max_energy - b->energy);
                    b->energy += taken;
                    change_water_tile(s, &water, tile, -taken);
                    if (wired) signal[k] = health * light / (1.0f + light);
                    break;
                }
                case CELL_MOUTH: {  // what it touches is taken in later, see touch_item and finish_chunk
                    Energy *content = &cells[k].content;
                    if (touch.meets) b->effort += s->params.bite_upkeep * bite_strength(touch.touch);
                    Energy digested = mini(mini(*content, ENERGY(s->params.digest_rate * health * pace * SIM_DT)), b->max_energy - b->energy);
                    Energy cost = (Energy)((float)digested * s->params.digest_cost);
                    *content -= digested;
                    b->energy += digested - cost;
                    if (cost > 0) change_water(s, &water, x, y, cost);
                    if (wired) signal[k] = health * at_most_one(energy_value(*content) / s->params.mouth_size);
                    break;
                }
                case CELL_THRUSTER: {
                    float push = connected >> k & 1 ? clampf(in.sum[k], -1, 1) : b->push;
                    float force = s->params.thrust * push * health;
                    float dx = DX[cells[k].setting] * force, dy = DY[cells[k].setting] * force, turn = 0;
                    if (turned >> k & 1) {  // by up to half a turn either way
                        turn = clampf(in.turn[k], -1, 1);
                        float angle = TAU * (0.25f * cells[k].setting + 0.5f * turn);
                        dx = cosf(angle) * force;
                        dy = sinf(angle) * force;
                    }
                    apply_force(b, wrap_delta(x - b->x, s->width), wrap_delta(y - b->y, s->wrap_h), dx * b->co - dy * b->si, dx * b->si + dy * b->co);
                    b->effort += s->params.push_upkeep * fabsf(push);
                    if (wired) {
                        signal[k] = health * push;
                        s->signals[i].angle[k] = health * turn;
                    }
                    break;
                }
                case CELL_NEURON:
                    if (wired) signal[k] = health * neuron_output(s, b, k, in.sum[k], in.first[k], connected >> k & 1, health > 0 ? signal[k] / health : 0);
                    break;
                case CELL_SHELL: break;
                case CELL_SPIKE:  // does its damage in touch_item
                    if (wired) signal[k] = health * at_most_one(touch.pressure / (s->params.thrust + 1e-6f));
                    break;
                case CELL_EYE:
                    if (wired && (s->step + b->id) % EYE_STEPS == 0 && s->wirings[i].read >> k & 1) look(s, i, k, x, y, health);
                    break;
                case CELL_EYESPOT:
                    if (wired) {
                        float light = sim_light(s, x, y) * (shaded ? s->shade[s->item_tile[first + k]] : 1.0f);
                        float turns = light_direction(s, x, y) - 0.25f * cells[k].setting - b->angle / TAU;
                        signal[k] = health * light / (1 + light);
                        s->signals[i].angle[k] = light > 0 ? health * 2 * (turns - floorf(turns + 0.5f)) : 0;
                    }
                    break;
                case CELL_GRAB:  // holds in touch_item
                    b->effort += s->params.grip_upkeep * touch.touch / TOUCH_GRIP;
                    if (wired) signal[k] = touch.touches ? health : 0;
                    break;
                case CELL_FAT:
                    if (wired) signal[k] = health * (float)b->energy / (float)b->max_energy;
                    break;
                case CELL_CHEMO: {  // like a leaf, but warmth instead of light
                    int tile = water_at(s, x, y);
                    float heat = s->heat[tile];
                    Energy offered = (Energy)((float)s->water[tile] * chemo_share * heat * health * pace);
                    Energy taken = mini(offered, b->max_energy - b->energy);
                    b->energy += taken;
                    change_water_tile(s, &water, tile, -taken);
                    if (wired) signal[k] = health * heat / (1.0f + heat);
                    break;
                }
                case CELL_VANE:
                    if (wired) {  // the water that flows past it: its own speed minus that of the cell, which may turn with the body
                        float wx, wy, rx = wrap_delta(x - b->x, s->width), ry = wrap_delta(y - b->y, s->wrap_h);
                        water_velocity(s, wrap_position(x, s->width), wrap_y(s, y), &wx, &wy);
                        wx -= b->vx - b->spin * ry;
                        wy -= b->vy + b->spin * rx;
                        float speed = sqrtf(wx * wx + wy * wy);
                        // It comes from where the water flows from, the opposite of where it flows to
                        float turns = atan2f(-wy, -wx) / TAU - 0.25f * cells[k].setting - b->angle / TAU;
                        signal[k] = health * speed / (1 + speed);
                        s->signals[i].angle[k] = speed > 1e-3f ? health * 2 * (turns - floorf(turns + 0.5f)) : 0;
                    }
                    break;
                case CELL_BLADDER: {
                    float fill = connected >> k & 1 ? clampf(in.sum[k], -1, 1) : bladder_default(cells[k].setting);
                    apply_force(b, 0, 0, 0, lift * fill * health / (b->inv_mass * count));
                    b->effort += s->params.bladder_upkeep * fabsf(fill);
                    if (wired) signal[k] = health * fill;
                    break;
                }
            }
        }
    }
    hand_in_water(s, &water);
}

// How many of the four sides of a cell have no cell of its own body beside them
static int open_sides(const Cell *cells, int count, int k) {
    int open = 4;
    for (int j = 0; j < count; j++) open -= abs(cells[j].x - cells[k].x) + abs(cells[j].y - cells[k].y) == 1;
    return open;
}
int sim_open_sides(const Sim *s, int creature, int cell) { return open_sides(s->cells[creature].of, s->bodies[creature].cell_count, cell); }

// Light on a cell, after the shade
static float light_on(const Sim *s, int n) { return sim_light(s, s->item_x[n], s->item_y[n]) * (s->shaded ? s->shade[s->item_tile[n]] : 1.0f); }

// The water, the light and the damaged DNA wear a cell by this much per second, as wear_and_heal works it out
float sim_cell_wear(const Sim *s, int creature, int cell) {
    const Params *p = &s->params;
    const Body *b = &s->bodies[creature];
    const Cell *g = &s->cells[creature].of[cell];
    float x, y;
    body_cell_position(b, g->x, g->y, &x, &y);
    x = wrap_position(x, s->width);
    y = wrap_y(s, y);
    float rough = p->wear + p->sunburn * p->cells[g->type].sunburn * sim_light(s, x, y) * sim_shade(s, x, y);
    return b->pace * (rough * 0.25f * (float)sim_open_sides(s, creature, cell) + b->dna_damage);
}

// Cells take damage, faster with age, and heal. Young bodies stay whole; from the age at which the wear is faster
// than the healing, the damage builds up more and more quickly. Returns whether one broke.
static bool wear_and_heal(Sim *s, int i, WaterNote *water) {
    const Params *p = &s->params;
    Cell *cells = s->cells[i].of;
    Body *b = &s->bodies[i];
    float seconds = WEAR_STEPS * SIM_DT * b->pace;  // as the body feels them
    b->dna_damage += p->ageing * seconds;
    float heal = p->heal_rate * seconds;
    uint64_t rng = mix(creature_rng(s, b));
    Energy used = 0;
    bool broken = false;
    int first = s->first_cell[i];
    for (int k = 0; k < b->cell_count; k++) {
        const CellStats *cell = &p->cells[cells[k].type];
        float *damage = &cells[k].damage;
        // The water wears a cell through its open sides: one alone takes all of it, one with a cell of its own body on
        // every side none. Light burns it the same way, as much as its type minds light. What comes from the damaged DNA
        // reaches every cell.
        float rough = p->wear;
        if (p->sunburn > 0 && cell->sunburn > 0) rough += p->sunburn * cell->sunburn * light_on(s, first + k);
        float wear = (rough * 0.25f * (float)open_sides(cells, b->cell_count, k) + b->dna_damage) * seconds;
        *damage += wear * 2 * rnd(&rng);  // by chance, so that cells do not all break at once
        float healed = fminf(heal, *damage);
        Energy cost = ENERGY(healed / cell->toughness * cell->build_cost * p->heal_cost);
        if (healed > 0 && cost < b->energy) {
            *damage -= healed;
            b->energy -= cost;
            used += cost;
        }
        broken |= *damage >= cell->toughness;
    }
    if (used > 0) change_water(s, water, b->x, b->y, used);
    return broken;
}

// Second half: eats, ages and moves. Births, deaths and lost cells are only noted.
static void finish_chunk(void *context, int begin, int end) {
    Sim *s = context;
    WaterNote water = {0};
    int born = 0;
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        if (b->reaches_food) {
            for (int k = 0; k < b->cell_count; k++) {
                Cell *mouth = &s->cells[i].of[k];
                if (can_eat(s, i, k, false))
                    eat_claimed_food(s, i, s->item_x[s->first_cell[i] + k], s->item_y[s->first_cell[i] + k], &mouth->content, diet_share(mouth->setting, false), &water);
            }
        }
        b->age += SIM_DT;
        if (!b->on_parent) b->parting_from = 0;
        if (b->energy <= 0) {
            s->event[i] = EVENT_STARVED;
            continue;
        }
        bool time_to_wear = (s->step + b->id) % WEAR_STEPS == 0;
        bool worn = time_to_wear && wear_and_heal(s, i, &water);
        integrate(s, b);
        if (b->injured || worn) {
            s->event[i] = b->injured ? EVENT_INJURY : EVENT_WORN;
            continue;
        }
        if (time_to_wear && b->missing > 0 && s->traits[i].of[TRAIT_REGROW] > 0) {
            // Speed: most cannot grow anything back yet, and finding that out means reading the DNA. Here that is
            // done on all threads. Nothing that happens before regrow() changes the answer.
            BodyPlan whole;
            Wiring wiring;
            int now_at[MAX_BODY_CELLS];
            Energy cost;
            if (cell_to_regrow(s, i, &whole, &wiring, now_at, &cost) >= 0) s->event[i] = EVENT_REGROW;
            continue;
        }
        if (b->energy >= b->divide_at && (s->step + b->id) % DIVIDE_STEPS == 0) {
            Creature unkept, *child = kept_child(s, i, born);
            if (divide(s, i, child ? child : &unkept)) {
                s->event[i] = EVENT_BIRTH;
                born++;
            }
        }
    }
    hand_in_water(s, &water);
}

static void apply_water_change(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        s->water[i] += s->water_change[i];
        s->water_change[i] = 0;
    }
}

// Occasional decay and cleanup
static void update_food(Sim *s) {
    float keep = powf(0.5f, SLOW_UPDATE_STEPS * SIM_DT / s->params.food_half_life);
    int kept = 0;
    for (int i = 0; i < s->food_count; i++) {
        Food f = s->food[i];
        Energy left = (Energy)((float)f.energy * keep);
        if (left < ENERGY(FOOD_MIN)) left = 0;
        s->water[water_at(s, f.x, f.y)] += f.energy - left;  // rotting dissolves it
        if (left == 0) continue;
        f.energy = left;
        s->food[kept++] = f;
    }
    s->food_count = kept;
}

// --- Water -----------------------------------------------------------------
// Water rises in a plume above each vent and sinks slowly everywhere else. Plumes sway with time.
static float plume_sway(const Sim *s, int vent, float rise) {
    return SWAY * rise * sinf(5.0f * rise - SWAY_SPEED * (float)s->time + 2.0f * vent);
}

// In a flat world the water can turn around the first light, clockwise on the screen. It is fastest between the
// light and the nearer of the two walls and still at the walls.
static void update_whirl_rows(void *context, int begin, int end) {
    Sim *s = context;
    float middle = clampf(s->params.lights[0].y, 1, s->height - 1);
    float most = s->params.flow * (s->wraps ? 0.5f * s->height : fminf(middle, s->height - middle)) * 4 / TAU;
    for (int row = begin; row < end; row++) {
        float y = (float)(row * WATER_TILE), from_wall = sinf(TAU / 4 * (y < middle ? y / middle : (s->height - y) / (s->height - middle)));
        // Where the top and the bottom meet, it is still halfway between the light and its copies above and below
        float across = s->wraps ? most * 0.5f * (1 + cosf(TAU * (y - s->params.lights[0].y) / s->height)) : most * from_wall * from_wall;
        for (int i = 0; i < s->water_w; i++)
            s->stream[row * s->water_w + i] = across * 0.5f * (1 + cosf(TAU * (i * WATER_TILE - s->params.lights[0].x) / s->width));
    }
}

// Random currents: waves in all directions on top of each other make eddies and streams between them. The waves
// drift, so the pattern changes within minutes. Sizes are measured in the shorter side of the world.
#define CURRENT_WAVES 10
static void update_current_rows(void *context, int begin, int end) {
    Sim *s = context;
    struct { float along, down, start, height; } waves[CURRENT_WAVES];
    uint64_t rng = s->params.currents;
    float size = fminf(s->width, s->height);
    for (int n = 0; n < CURRENT_WAVES; n++) {
        float direction = rnd(&rng) * TAU, length = size * rnd_range(&rng, 0.35f, 1.1f);
        float along = TAU / s->width * roundf(s->width * cosf(direction) / length);  // whole waves, to continue across the edge
        float down = s->wraps ? TAU / s->height * roundf(s->height * sinf(direction) / length) : TAU * sinf(direction) / length;
        float start = rnd(&rng) * TAU + rnd_range(&rng, -0.02f, 0.02f) * (float)s->time;
        // All are equally fast, together half the flow on average, so the fastest places come close to the full flow
        float height = 0.5f * s->params.flow * sqrtf(2.0f / CURRENT_WAVES) / fmaxf(hypotf(along, down), 1 / size);
        waves[n].along = along, waves[n].down = down, waves[n].start = start, waves[n].height = height;
    }
    for (int row = begin; row < end; row++) {
        float *stream = &s->stream[row * s->water_w];
        float inner = 1 - 2.0f * row / s->water_h, strength = s->wraps ? 1 : 1 - inner * inner * inner * inner;  // no flow through the walls
        memset(stream, 0, sizeof(float) * s->water_w);
        for (int n = 0; n < CURRENT_WAVES; n++) {
            // Speed: turning an arrow a bit further for each tile instead of one sine each
            float angle = waves[n].start + waves[n].down * row * WATER_TILE, turn = waves[n].along * WATER_TILE;
            float x = cosf(angle), y = sinf(angle), turn_x = cosf(turn), turn_y = sinf(turn), height = strength * waves[n].height;
            for (int i = 0; i < s->water_w; i++) {
                stream[i] += height * y;
                float next = x * turn_x - y * turn_y;
                y = x * turn_y + y * turn_x;
                x = next;
            }
        }
    }
}

static void update_stream_rows(void *context, int begin, int end) {
    Sim *s = context;
    float half_plume = PLUME_WIDTH * 0.8862f;  // integral of exp(-(x / PLUME_WIDTH)^2) from 0 to infinity
    for (int row = begin; row < end; row++) {
        float *stream = &s->stream[row * s->water_w];
        float rise = 1.0f - (float)row / s->water_h;                // 0 at the floor, 1 at the surface
        float inner = 1.0f - 2.0f * rise;
        float strength = 1.0f - inner * inner * inner * inner;      // no flow through floor and surface
        memset(stream, 0, sizeof(float) * s->water_w);
        for (int v = 0; v < s->params.vent_count; v++) {
            float sway = plume_sway(s, v, rise);
            float speed = s->params.flow * s->params.vent_strength[v] * strength;
            for (int i = 0; i < s->water_w; i++) {
                float dx = remainderf(i * (float)WATER_TILE - s->params.vent_x[v] - sway, s->width);
                stream[i] += speed * half_plume * (erff(dx / PLUME_WIDTH) - 2.0f * dx / s->width);
            }
        }
    }
}

static void update_warm_light_rows(void *context, int begin, int end) {
    Sim *s = context;
    for (int row = begin; row < end; row++)
        for (int i = 0; i < s->water_w; i++) {
            float *heat = &s->heat[row * s->water_w + i];
            *heat = 0;
            for (int l = 0; l < s->params.light_count; l++) {  // the closest light decides
                float dx = wrap_delta((i + 0.5f) * WATER_TILE - s->params.lights[l].cx, s->width);
                float dy = wrap_delta((row + 0.5f) * WATER_TILE - s->params.lights[l].cy, s->wrap_h);
                light_offset(&s->params.lights[l], &dx, &dy);
                *heat = fmaxf(*heat, 1 - sqrtf(dx * dx + dy * dy) / (s->params.heat_reach + 1e-6f));
            }
        }
}

// Heat follows the plumes and fades evenly with height
static void update_heat_rows(void *context, int begin, int end) {
    Sim *s = context;
    for (int row = begin; row < end; row++) {
        float *heat = &s->heat[row * s->water_w];
        memset(heat, 0, sizeof(float) * s->water_w);
        float rise = 1.0f - (row + 0.5f) / s->water_h;
        float strength = 1.0f - rise * s->height / (s->params.heat_reach + 1e-6f);
        if (strength <= 0) continue;
        for (int v = 0; v < s->params.vent_count; v++)
            for (int i = 0; i < s->water_w; i++) {
                float dx = remainderf((i + 0.5f) * WATER_TILE - s->params.vent_x[v] - plume_sway(s, v, rise), s->width) / PLUME_WIDTH;
                if (fabsf(dx) < 2.5f) heat[i] += strength * s->params.vent_strength[v] * expf(-dx * dx);
            }
    }
}

// Heat spots add to that, strongest in their middle and gone at their edge
static void add_heat_spots(Sim *s) {
    for (int k = 0; k < s->params.heat_spot_count; k++) {
        const HeatSpot *spot = &s->params.heat_spots[k];
        float radius = fmaxf(spot->radius, 1);
        int reach = (int)(radius / WATER_TILE) + 1, column = (int)(spot->x / WATER_TILE), row = (int)(spot->y / WATER_TILE);
        for (int j = row - reach; j <= row + reach; j++) {
            if (!s->wraps && (j < 0 || j >= s->water_h)) continue;
            for (int i = column - reach; i <= column + reach && i < column - reach + s->water_w; i++) {
                float dx = (i + 0.5f) * WATER_TILE - spot->x, dy = (j + 0.5f) * WATER_TILE - spot->y;
                float warm = spot->strength * (1 - sqrtf(dx * dx + dy * dy) / radius);
                int ty = (j % s->water_h + s->water_h) % s->water_h, tx = (i % s->water_w + s->water_w) % s->water_w;  // may be far out
                if (warm > 0) s->heat[ty * s->water_w + tx] += warm;
            }
        }
    }
}

// One sweep over every second row
static void level_detour_rows(void *context, int begin, int end) {
    Sim *s = context;
    int w = s->water_w;
    for (int i = begin; i < end; i++) {
        int row = 1 + 2 * i + s->detour_row;
        if (row >= s->water_h) break;
        float *d = &s->detour[row * w];
        const int *part = &s->stone_part[row * w];
        for (int x = 0; x < w; x++)
            if (!part[x]) d[x] += 1.9f * (0.25f * (d[x - w] + d[x + w] + d[x > 0 ? x - 1 : w - 1] + d[x + 1 < w ? x + 1 : 0]) - d[x]);
    }
}

// Where the top and the bottom meet, the first row has neighbours too: the last row above it. It is worked out alone,
// after the others, and the row below the last one is a copy of it.
static void level_detour_top(Sim *s) {
    int w = s->water_w, h = s->water_h;
    float *d = s->detour;
    const float *above = &s->detour[(h - 1) * w];
    for (int x = 0; x < w; x++)
        if (!s->stone_part[x]) d[x] += 1.9f * (0.25f * (above[x] + d[x + w] + d[x > 0 ? x - 1 : w - 1] + d[x + 1 < w ? x + 1 : 0]) - d[x]);
    memcpy(&d[h * w], d, sizeof(float) * w);
}

// Water flows along lines of equal value in the stream function, so it cannot enter a piece of stone if the
// value is the same all over it: 0 for what is connected to the surface or the floor, else the average of
// what it would be there without stone. The difference fades out around the stone as smoothly as possible. It
// is kept for the next time, because the flow changes slowly, so a few sweeps are enough to keep up.
static void flow_around_stone(Sim *s, int sweeps) {
    static double sum[MAX_WATER_TILES + 2];
    static int size[MAX_WATER_TILES + 2];
    int corners = (s->water_h + 1) * s->water_w;
    memset(sum, 0, sizeof sum[0] * (s->stone_parts + 1));
    memset(size, 0, sizeof size[0] * (s->stone_parts + 1));
    for (int i = 0; i < (s->wraps ? s->water_h * s->water_w : corners); i++) {  // the row below the last one may be a copy of the first
        sum[s->stone_part[i]] += s->stream[i];
        size[s->stone_part[i]]++;
    }
#define LEVEL(PART) ((PART) == STONE_AT_WALL ? 0 : (float)(sum[PART] / size[PART]))
    for (int i = 0; i < corners; i++)
        if (s->stone_part[i]) s->detour[i] = LEVEL(s->stone_part[i]) - s->stream[i];
    for (int i = 0; i < 2 * sweeps; i++) {
        s->detour_row = i % 2;
        jobs_run(s->jobs, s->water_h / 2, 8, level_detour_rows, s);
        if (s->wraps && s->detour_row == 1) level_detour_top(s);
    }
    for (int i = 0; i < corners; i++) s->stream[i] = s->stone_part[i] ? LEVEL(s->stone_part[i]) : s->stream[i] + s->detour[i];
#undef LEVEL
}

static void update_wrap(Sim *s);
static void paint_stream(Sim *s, float *field, const Stream *st, float share);
static void paint_drawn(Sim *s);

// How much of its speed a swinging stream has now, from 1 to -1 and back
static float swing_now(const Sim *s, const Stream *st) {
    double turns = s->time / st->swing;
    return cosf((float)(TAU * (turns - floor(turns))));
}

static void update_flow(Sim *s, int sweeps) {
    bool flat = s->params.world == WORLD_FLAT;
    jobs_run(s->jobs, s->water_h + 1, 8, !flat ? update_stream_rows : s->params.currents ? update_current_rows : update_whirl_rows, s);
    jobs_run(s->jobs, s->water_h, 8, flat ? update_warm_light_rows : update_heat_rows, s);
    add_heat_spots(s);
    for (int i = 0; i < (s->water_h + 1) * s->water_w && s->has_drawn; i++) s->stream[i] += s->drawn[i];
    for (int k = 0; k < s->params.stream_count; k++)  // the steady ones are in drawn already
        if (s->params.streams[k].swing > 0) paint_stream(s, s->stream, &s->params.streams[k], swing_now(s, &s->params.streams[k]));
    // Where the top and the bottom meet, the corners below the last row are those of the first
    if (s->wraps) memcpy(&s->stream[s->water_h * s->water_w], s->stream, sizeof(float) * s->water_w);
    if (s->stone_count > 0 && (s->params.flow > 0 || s->has_drawn)) flow_around_stone(s, sweeps);
}

// Energy moving from tile a to its neighbour b when the given share of a tile flows that way
// and the share spread of their difference levels out
static Energy carried(Energy a, Energy b, float share, float spread) {
    return (Energy)(share * (float)(share > 0 ? a : b) + spread * (float)(a - b));
}

// The share that the flow carries through a side. Where stone leaves only a narrow gap, or where currents are drawn
// over each other, the water can be so fast that more would leave a tile than is in it.
static float carried_share(const Sim *s, float flow) {
    float share = flow * (WATER_STEPS * SIM_DT / (WATER_TILE * WATER_TILE));
    return s->stone_count > 0 || s->has_drawn ? clampf(share, -0.24f, 0.24f) : share;
}

// Both tiles at a side compute the same amount, so whatever leaves one enters the other
static void move_water_rows(void *context, int begin, int end) {
    Sim *s = context;
    int w = s->water_w, h = s->water_h;
    float spread = s->params.water_spread * WATER_STEPS * SIM_DT;
    for (int y = begin; y < end; y++) {
        const Energy *row = &s->water[y * w];
        const uint8_t *stone = &s->stone[y * w];
        const float *top = &s->stream[y * w], *bottom = top + w;
        // The rows above and below. Where the top and the bottom meet, the first and the last row are neighbours.
        bool has_up = y > 0 || s->wraps, has_down = y < h - 1 || s->wraps;
        int up = y > 0 ? (y - 1) * w : (h - 1) * w, down = y < h - 1 ? (y + 1) * w : 0;
        for (int x = 0; x < w; x++) {
            if (stone[x]) {
                s->water_change[y * w + x] = 0;
                continue;
            }
#define LEVELS(BESIDE) ((BESIDE) ? 0 : spread)
            int left = x > 0 ? x - 1 : w - 1, right = x + 1 < w ? x + 1 : 0;
            Energy change = carried(row[left], row[x], carried_share(s, bottom[x] - top[x]), LEVELS(stone[left])) -
                            carried(row[x], row[right], carried_share(s, bottom[right] - top[right]), LEVELS(stone[right]));
            if (has_up) change += carried(s->water[up + x], row[x], carried_share(s, top[x] - top[right]), LEVELS(s->stone[up + x]));
            if (has_down) change -= carried(row[x], s->water[down + x], carried_share(s, bottom[x] - bottom[right]), LEVELS(s->stone[down + x]));
            s->water_change[y * w + x] = change;
        }
    }
}

static void move_water(Sim *s) {
    // The middle of a body that bends around a corner can lie in stone. What it dissolves there comes out beside it.
    for (int i = 0; i < s->water_w * s->water_h && s->stone_count > 0; i++)
        if (s->stone[i] && s->water[i]) {
            s->water[s->beside_stone[i]] += s->water[i];
            s->water[i] = 0;
        }
    jobs_run(s->jobs, s->water_h, 8, move_water_rows, s);
    jobs_run(s->jobs, s->water_w * s->water_h, 8192, apply_water_change, s);
}

// --- Life from the water --------------------------------------------------
// Takes energy evenly (by share) from the 3x3 water tiles around a point
static bool water_take(Sim *s, float x, float y, Energy amount) {
    Energy *tiles[9];
    int64_t sum = 0;
    int n = 0;
    for (int i = 0; i < 9; i++) {
        int tx = wrap_index((int)x / WATER_TILE + i % 3 - 1, s->water_w), ty = (int)y / WATER_TILE + i / 3 - 1;
        if (s->wraps) ty = wrap_index(ty, s->water_h);
        if (ty < 0 || ty >= s->water_h) continue;
        tiles[n] = &s->water[ty * s->water_w + tx];
        sum += *tiles[n++];
    }
    if (sum < amount) return false;
    for (int i = 0; i < n && sum > 0; i++) {  // the last tiles make up for rounding
        Energy part = (Energy)((int64_t)*tiles[i] * amount / sum);
        sum -= *tiles[i];
        *tiles[i] -= part;
        amount -= part;
    }
    return true;
}

// Completes a creature that so far has only DNA and what follows from it. The water at this place
// pays for its cells and a half full reserve. Returns false if it cannot, or if there is no space.
static bool create_from_water(Sim *s, Creature *c, float x, float y, bool needs_space) {
    Energy energy = storage(&s->params, &c->plan) / 2;
    c->prices = prices_now(&s->params);
    c->body = body_make(&s->params, &s->rng, &c->plan, &c->wiring, x, y, energy, 0);
    c->body.y = wrap_y(s, c->body.y);
    if (needs_space && !space_is_free(s, &c->body, &c->plan)) return false;
    for (int k = 0; k < c->plan.count && s->stone_count > 0; k++) {
        float cell_x, cell_y;
        body_cell_position(&c->body, c->plan.cells[k].x, c->plan.cells[k].y, &cell_x, &cell_y);
        if (in_stone(s, wrap_position(cell_x, s->width), wrap_y(s, cell_y), 0.5f)) return false;
    }
    if (!water_take(s, x, y, build_cost(&c->prices, &c->plan) + energy)) return false;
    plan_division(s, creature_add(s, c, -1));
    return true;
}

Dna sim_basic_dna(void) {
    BodyPlan plan = {.count = 3,
                     .cells = {{0, 0, CELL_THRUSTER, 0}, {1, 0, CELL_EYE, (uint8_t)eye_setting(SEES_FOOD, 0, 90 / EYE_STEP)}, {2, 0, CELL_MOUTH, 0}},
                     .traits = {[TRAIT_DIVIDE_AT] = 0.75f, [TRAIT_PUSH] = 0.5f, [TRAIT_PACE] = 0.5f, [TRAIT_SIGHT] = 0.5f, [TRAIT_GRIP] = 1, [TRAIT_BITE] = 1,
                                [TRAIT_CHILD_SIDE] = 0.5f, [TRAIT_MUTATION_CHANCE] = 1, [TRAIT_MUTATION_IMPACT] = 0.15f, [TRAIT_MARK] = 0.5f,
                                [TRAIT_CHILD_SHARE] = 0.5f}};
    Wiring wiring = {.count = 1, .wires = {{1, 0, -WEIGHT_ONE, OUTPUT_ANGLE, INPUT_TURN}}};
    return dna_write(&plan, &wiring);
}

static int64_t chance_of_life(const Sim *s, int tile) {
    return (int64_t)((float)s->water[tile] * (1 + s->params.heat_boost * s->heat[tile]));
}

// Whether a newcomer may arise now: not when the world already has as many creatures as the limit
static bool room_for_newcomers(const Sim *s) {
    float until = s->params.new_life_until;
    return s->creature_count < MAX_CREATURES && (until < 1 || s->creature_count < (int)lroundf(until));
}

// Small creatures arise by themselves, with random cells and random connections. The chance of a place is proportional to the
// energy in the water, and heat multiplies it.
static void let_life_arise(Sim *s) {
    const Params *p = &s->params;
    if (!p->newcomers || p->new_life <= 0 || !room_for_newcomers(s)) return;
    if (!p->new_life_basic && !(p->new_life_types & ((1u << CELL_TYPE_COUNT) - 1))) return;
    int tiles = s->water_w * s->water_h;
    int64_t total = 0;
    for (int i = 0; i < tiles; i++) total += chance_of_life(s, i);
    float expected = s->params.new_life * (float)((double)total / ENERGY_ONE / 1000) * SLOW_UPDATE_STEPS * SIM_DT / 60;
    int most = clampi((int)lroundf(p->new_life_cells), 1, MAX_BODY_CELLS), least = clampi((int)lroundf(p->new_life_min_cells), 1, most);
    for (int n = (int)(expected + rnd(&s->rng)); n > 0 && room_for_newcomers(s); n--) {
        int64_t chosen = (int64_t)(rnd_u32(&s->rng) / 4294967296.0 * (double)total);
        int tile = 0;
        while (tile < tiles - 1 && (chosen -= chance_of_life(s, tile)) >= 0) tile++;
        Creature c;
        int tries = 0;
        do {
            int cells = least + rnd_int(&s->rng, most - least + 1);
            int wires = clampi((int)lroundf(cells * fmaxf(p->new_life_wiring, 0)), 0, MAX_WIRES);
            c.dna = dna_random_body(&s->rng, cells, rnd_int(&s->rng, wires + 1), p->new_life_types, p->new_life_wiring > 0);
            if (p->new_life_basic) c.dna = sim_basic_dna();  // after the random numbers, so that the next ones are the same either way
            apply_locks(p, &c.dna);
            dna_read_without(&c.dna, &c.plan, &c.wiring, p->left_out);
        } while (storage(p, &c.plan) == 0 && ++tries < 100);  // like a shell alone, or all its types are locked or left out
        if (storage(p, &c.plan) == 0) return;
        float x = wrap_position((tile % s->water_w + rnd(&s->rng)) * WATER_TILE, s->width);
        float y = (tile / s->water_w + rnd(&s->rng)) * WATER_TILE;
        s->arisen += create_from_water(s, &c, x, y, true);
    }
}

// Food springs: pieces form at random spots in each circle, out of the energy of the water there
static void let_food_form(Sim *s) {
    for (int k = 0; k < s->params.food_spring_count; k++) {
        const FoodSpring *spring = &s->params.food_springs[k];
        float expected = fmaxf(spring->rate, 0) * SLOW_UPDATE_STEPS * SIM_DT / 60;
        Energy piece = ENERGY(fmaxf(spring->piece, FOOD_MIN));
        for (int n = (int)(expected + rnd(&s->rng)); n > 0 && s->food_count < MAX_FOOD; n--) {
            float r = spring->radius * sqrtf(rnd(&s->rng)), a = TAU * rnd(&s->rng);  // evenly over the circle
            float x = wrap_position(spring->x + r * cosf(a), s->width), y = spring->y + r * sinf(a);
            if (s->wraps) y = wrap_position(y, s->height);
            else if (y < FOOD_RADIUS || y > s->height - FOOD_RADIUS) continue;
            if (in_stone(s, x, y, FOOD_RADIUS) || !water_take(s, x, y, piece)) continue;
            food_drop(s, x, y, piece, 1);
        }
    }
}

// --- Step -----------------------------------------------------------------
// The first creature from i on, and before end, that something happened to in this step. Returns end if there is none.
// Speed: nothing happens to nearly all of them, so eight are looked at together.
static int next_event(const Sim *s, int i, int end) {
    while (i < end) {
        uint64_t eight;
        memcpy(&eight, &s->event[i - i % 8], 8);
        if (i % 8 == 0 && i + 8 <= end && !eight) i += 8;
        else if (s->event[i] != EVENT_NONE) return i;
        else i++;
    }
    return end;
}

// The same backwards: the last one before end, or -1
static int last_event(const Sim *s, int end) {
    int i = end - 1;
    while (i >= 0) {
        uint64_t eight;
        memcpy(&eight, &s->event[i - i % 8], 8);
        if (i % 8 == 7 && !eight) i -= 8;
        else if (s->event[i] != EVENT_NONE) return i;
        else i--;
    }
    return -1;
}

void sim_step(Sim *s) {
    if (s->timed) s->lap = wall_seconds();
    sim_place_lights(s);
    if (memcmp(&s->params, &s->measured, sizeof s->params) != 0) {  // rare
        s->measured = s->params;
        update_wrap(s);     // the switch or the world may have been changed directly
        paint_drawn(s);     // and so may the streams
        s->shaded = false;  // the lamps or the shade itself may be different now
        for (int i = 0; i < s->creature_count; i++) remeasure(s, i);
        jobs_run(s->jobs, s->creature_count, CHUNK, plan_divisions, s);
    }
    if (s->step % SLOW_UPDATE_STEPS == 0) {
        update_food(s);
        lap(s, PART_FOOD_DECAY);
        update_flow(s, 8);
        lap(s, PART_FLOW);
    }
    if (s->step % WATER_STEPS == 0) move_water(s);
    lap(s, PART_WATER);
    if (s->step % REORDER_STEPS == 0) reorder_creatures(s);
    lap(s, PART_REORDER);

    int count = s->creature_count;  // newborns join from the next step
    index_items(s);
    bool shading = s->params.shading && s->params.shade > 0;
    if (shading && (!s->shaded || s->step % SHADE_STEPS == 0)) update_shade(s);
    s->shaded = shading;
    lap(s, PART_SHADE);
    jobs_run(s->jobs, count, FINISH_CHUNK, act_chunk, s);
    lap(s, PART_ACT);
    jobs_run(s->jobs, s->food_count, CHUNK, push_food_chunk, s);
    lap(s, PART_PUSH_FOOD);
    jobs_run(s->jobs, s->food_count, CHUNK, move_food_chunk, s);
    lap(s, PART_MOVE_FOOD);
    jobs_run(s->jobs, count, FINISH_CHUNK, finish_chunk, s);
    lap(s, PART_FINISH);
    jobs_run(s->jobs, s->water_w * s->water_h, 8192, apply_water_change, s);
    lap(s, PART_APPLY_WATER);

    // Births and deaths change the list of creatures, so they happen one after another
    for (int i = next_event(s, 0, count), born = 0, chunk = -1; i < count; i = next_event(s, i + 1, count)) {
        if (i / FINISH_CHUNK != chunk) born = 0;
        chunk = i / FINISH_CHUNK;
        if (s->event[i] == EVENT_BIRTH) carry_out_division(s, i, born++);
        else if (s->event[i] == EVENT_REGROW) regrow(s, i);
        else if (s->event[i] == EVENT_WORN && !lose_cells(s, i, -1)) s->event[i] = EVENT_AGED;
        else if (s->event[i] == EVENT_INJURY) {
            // Those that die in this step do not eat any more
            int biter = s->bitten_by[i];
            if (biter >= 0 && s->event[biter] >= EVENT_STARVED) biter = -1;
            if (lose_cells(s, i, biter)) continue;
            s->event[i] = EVENT_KILLED;
            creature_decompose(s, i, biter);
        }
    }
    jobs_run(s->jobs, s->to_plan_count, 4, plan_noted, s);
    s->to_plan_count = 0;
    // Backwards: the creature moved into the gap is already done
    for (int i = last_event(s, count); i >= 0; i = last_event(s, i))
        if (s->event[i] >= EVENT_STARVED) {
            if (s->event[i] == EVENT_STARVED) s->starved++;
            else if (s->event[i] == EVENT_AGED) s->aged++;
            else s->killed++;
            if (s->event[i] != EVENT_KILLED) creature_decompose(s, i, -1);
            creature_remove(s, i);
            s->deaths++;
        }
    lap(s, PART_EVENTS);
    if (s->step % SLOW_UPDATE_STEPS == 0) {
        let_life_arise(s);
        let_food_form(s);
    }
    lineages_sample(s->lineages, s->step, s->creature_count);
    lap(s, PART_ARISE);
    s->step++;
    s->time += SIM_DT;
}

// --- Setup and stats ------------------------------------------------------
void sim_spawn_random(Sim *s, int count) {
    for (int i = 0; i < count && s->creature_count < MAX_CREATURES; i++) {
        Creature c;
        int reads = 0;
        do {  // a few random strings describe no cells
            c.dna = dna_random(&s->rng, RANDOM_DNA_MIN + rnd_int(&s->rng, RANDOM_DNA_MAX - RANDOM_DNA_MIN + 1));
            if (s->params.new_life_basic) c.dna = sim_basic_dna();
            apply_locks(&s->params, &c.dna);
            dna_read_without(&c.dna, &c.plan, &c.wiring, s->params.left_out);
        } while (c.plan.count == 0 && ++reads < 100);
        if (c.plan.count == 0) return;  // all types are locked out
        bool done = false;
        for (int tries = s->stone_count > 0 ? 10 : 1; tries > 0 && !done; tries--) {
            float x = wrap_position(rnd(&s->rng) * s->width, s->width);
            done = create_from_water(s, &c, x, rnd_range(&s->rng, 1, s->height - 1), false);
        }
    }
}

bool sim_place(Sim *s, const Dna *dna, float x, float y, Energy energy) {
    Creature c = {.dna = *dna, .prices = prices_now(&s->params)};
    dna_read_without(dna, &c.plan, &c.wiring, s->params.left_out);
    if (c.plan.count == 0 || s->creature_count >= MAX_CREATURES) return false;
    Body *b = &c.body;
    *b = body_make(&s->params, &s->rng, &c.plan, &c.wiring, 0, 0, 0, 0);
    b->angle = b->si = 0;
    b->co = 1;
    b->x = wrap_position(x + b->com_x, s->width);
    b->y = wrap_y(s, y + b->com_y);
    b->energy = mini(energy, b->max_energy);
    plan_division(s, creature_add(s, &c, -1));
    return true;
}

void sim_drop_food(Sim *s, float x, float y, Energy energy, float weight) { food_drop(s, x, y, energy, weight); }

static void survey_stone(Sim *s);

// Works out the wrap fields of Sim from the params and the size. If whether it wraps has changed, also what follows
// from that for stone and currents.
static bool set_wrap_fields(Sim *s) {
    bool was = s->wraps;
    s->wraps = s->params.wrap_y && s->params.world == WORLD_FLAT;
    s->wrap_h = s->wraps ? s->height : 1e30f;
    s->top_edge = s->wraps ? -1e30f : 0.5f;
    s->bottom_edge = s->wraps ? 1e30f : s->height - 0.5f;
    return s->wraps != was;
}

static void update_wrap(Sim *s) {
    if (!set_wrap_fields(s)) return;
    survey_stone(s);
    paint_drawn(s);  // with or without mirror images now
    update_flow(s, 100);
}

void sim_settle_loaded(Sim *s) {
    s->grid_w = s->water_w * WATER_TILE / TILE;
    s->grid_h = s->water_h * WATER_TILE / TILE;
    s->width = (float)(s->water_w * WATER_TILE);
    s->height = (float)(s->water_h * WATER_TILE);
    s->wraps = !(s->params.wrap_y && s->params.world == WORLD_FLAT);  // so that set_wrap_fields sees a change
    set_wrap_fields(s);
    survey_stone(s);
    s->item_count = 0;
}

void sim_set_wrap(Sim *s, bool wrap) {
    s->params.wrap_y = wrap;
    update_wrap(s);
}

void sim_set_world(Sim *s, WorldKind world) {
    Params normal = sim_normal_params(world), *p = &s->params;
    p->world = world;
    p->light_depth = normal.light_depth * s->height / 400;
    p->light_count = 1;
    p->lights[0] = normal.lights[0];
    p->lights[0].x *= s->width / 640;
    p->lights[0].y *= s->height / 400;
    p->flow = normal.flow;
    p->currents = normal.currents;
    p->vent_count = normal.vent_count;
    memcpy(p->vent_strength, normal.vent_strength, sizeof p->vent_strength);
    p->heat_reach = normal.heat_reach;
    p->sink = normal.sink;
    p->left_out = (p->left_out & ~(1u << CELL_BLADDER)) | (normal.left_out & 1u << CELL_BLADDER);
    update_wrap(s);
    update_flow(s, 100);
}

// Works out everything that follows from where the stone is
static void survey_stone(Sim *s) {
    static int queue[MAX_WATER_TILES];
    static bool seen[MAX_WATER_TILES];
    int w = s->water_w, h = s->water_h, tiles = w * h, end = 0;
    bool wraps = s->wraps;
    s->stone_count = 0;
    for (int i = 0; i < tiles; i++) s->stone_count += s->stone[i];
    memset(s->near_stone, 0, sizeof s->near_stone);
    memset(s->stone_part, 0, sizeof s->stone_part);
    memset(s->detour, 0, sizeof s->detour);
    s->stone_parts = STONE_AT_WALL;
    if (s->stone_count == 0) return;

    for (int i = 0; i < tiles; i++)
        for (int k = 0; k < 9 && s->stone[i]; k++) {
            int y = i / w + k / 3 - 1;
            if (wraps) y = wrap_index(y, h);
            if (y >= 0 && y < h) s->near_stone[y * w + wrap_index(i % w + k % 3 - 1, w)] = 1;
        }

    // The closest open tile, going outwards from all of them at once
    for (int i = 0; i < tiles; i++) {
        s->beside_stone[i] = s->stone[i] ? -1 : i;
        if (!s->stone[i]) queue[end++] = i;
    }
    for (int at = 0; at < end; at++)
        for (int k = 0; k < 4; k++) {
            int y = queue[at] / w + DY[k];
            if (wraps) y = wrap_index(y, h);
            int next = y * w + wrap_index(queue[at] % w + DX[k], w);
            if (y < 0 || y >= h || s->beside_stone[next] >= 0) continue;
            s->beside_stone[next] = s->beside_stone[queue[at]];
            queue[end++] = next;
        }

    // Connected pieces. Tiles that share only a corner belong together.
    memset(seen, 0, sizeof seen);
    for (int i = 0; i < tiles; i++) {
        if (!s->stone[i] || seen[i]) continue;
        bool at_wall = false;
        end = 0;
        queue[end++] = i;
        seen[i] = true;
        for (int at = 0; at < end; at++) {
            int ty = queue[at] / w;
            at_wall |= (ty == 0 || ty == h - 1) && !wraps;
            for (int k = 0; k < 9; k++) {
                int y = ty + k / 3 - 1;
                if (wraps) y = wrap_index(y, h);
                int next = y * w + wrap_index(queue[at] % w + k % 3 - 1, w);
                if (y < 0 || y >= h || !s->stone[next] || seen[next]) continue;
                seen[next] = true;
                queue[end++] = next;
            }
        }
        int part = at_wall ? STONE_AT_WALL : ++s->stone_parts;
        for (int at = 0; at < end; at++) {
            int ty = queue[at] / w, left = queue[at] % w, right = wrap_index(left + 1, w);
            s->stone_part[ty * w + left] = s->stone_part[ty * w + right] = part;
            s->stone_part[(ty + 1) * w + left] = s->stone_part[(ty + 1) * w + right] = part;
        }
    }
    // Where the top and the bottom meet, the corners above the first row are those below the last
    if (wraps)
        for (int x = 0; x < w; x++) s->stone_part[x] = s->stone_part[h * w + x] = s->stone_part[x] ? s->stone_part[x] : s->stone_part[h * w + x];
}

// Takes the energy out of the water where stone is and spreads it, and more, evenly over the rest
static void spread_from_stone(Sim *s, int64_t energy) {
    int tiles = s->water_w * s->water_h, open = tiles - s->stone_count;
    for (int i = 0; i < tiles; i++)
        if (s->stone[i]) {
            energy += s->water[i];
            s->water[i] = 0;
        }
    for (int i = 0; i < tiles; i++)
        if (!s->stone[i]) {
            Energy part = (Energy)(energy / open--);
            s->water[i] += part;
            energy -= part;
        }
}

bool sim_set_stone(Sim *s, const uint8_t *map) {
    static uint8_t fresh[MAX_WATER_TILES];
    int tiles = s->water_w * s->water_h, count = 0;
    bool same = true;
    for (int i = 0; i < tiles; i++) {
        count += map[i] != 0;
        fresh[i] = map[i] && !s->stone[i];
        same &= (map[i] != 0) == s->stone[i];
    }
    if (count > tiles - tiles / 4) return false;
    if (same) return true;
    for (int i = 0; i < tiles; i++) s->stone[i] = map[i] != 0;
    survey_stone(s);

    int64_t energy = 0;
    for (int i = s->creature_count - 1; i >= 0; i--) {
        const Body *b = &s->bodies[i];
        const Cell *cells = s->cells[i].of;
        bool covered = false;
        for (int k = 0; k < b->cell_count; k++) {
            float x, y;
            body_cell_position(b, cells[k].x, cells[k].y, &x, &y);
            covered |= fresh[water_at(s, wrap_position(x, s->width), wrap_y(s, y))];
        }
        if (!covered) continue;
        energy += b->energy;
        for (int k = 0; k < b->cell_count; k++) energy += s->prices[i].of[cells[k].type] + cells[k].content;
        creature_remove(s, i);
        s->killed++;
        s->deaths++;
    }
    int kept = 0;
    for (int i = 0; i < s->food_count; i++) {
        if (fresh[water_at(s, s->food[i].x, s->food[i].y)]) energy += s->food[i].energy;
        else s->food[kept++] = s->food[i];
    }
    s->food_count = kept;
    spread_from_stone(s, energy);
    update_flow(s, 100);
    return true;
}

// A push to the right at the origin, as a stream function. The water returns above and below.
static float push_at(float x, float y, float dx, float dy, float radius) {
    return (dx * y - dy * x) * expf(-(x * x + y * y) / (radius * radius));
}

// The rows of corners that something drawn at this row reaches. Where the top and the bottom meet, they go on
// across the edge and stand for row % h; else they stop before the surface and the floor, which stay still.
static void drawn_rows(const Sim *s, int row, int reach, int *from, int *to) {
    int h = s->water_h;
    if (s->wraps) {
        reach = mini(reach, (h - 1) / 2);
        *from = row - reach;
        *to = row + reach;
    } else {
        *from = row - reach < 1 ? 1 : row - reach;
        *to = mini(row + reach, h - 1);
    }
}

// A line: a row of pushes along it, each a pair of whirls turning against each other, so the water between them flows
// that way and returns on both sides. Each push moves the water at its own place by its size, and the pushes of a long
// line add up to sqrt(pi) radius / their distance times that, so with this factor its middle flows at its speed.
static void paint_line(Sim *s, float *field, const Stream *st, float share) {
    int w = s->water_w, h = s->water_h;
    // From the first point to the second as they are, so a line may be longer than half the world. Its end may lie
    // outside the world: then it goes on across the edge.
    float dx = st->x1 - st->x0, dy = st->y1 - st->y0, length = sqrtf(dx * dx + dy * dy);
    if (length < 0.01f) return;  // has no direction
    float radius = fmaxf(st->width, 2 * WATER_TILE);  // the tiles cannot show anything finer
    int steps = (int)(4 * length / radius) + 1, reach = mini((int)(3 * radius / WATER_TILE) + 1, w / 2);
    float push = 0.5641896f * st->speed * share / (steps * radius), push_x = push * dx, push_y = push * dy;  // 1 / sqrt(pi)
    for (int n = 0; n < steps; n++) {
        float x = st->x0 + dx * (n + 0.5f) / steps, y = st->y0 + dy * (n + 0.5f) / steps;
        x -= floorf(x / s->width) * s->width;
        y = s->wraps ? y - floorf(y / s->height) * s->height : clampf(y, 0, s->height);
        int column = (int)(x / WATER_TILE + 0.5f), row = s->wraps ? (int)(y / WATER_TILE + 0.5f) : (int)clampf(y / WATER_TILE + 0.5f, 1, h - 1.0f);
        int from, to;
        drawn_rows(s, row, reach, &from, &to);
        for (int j = from; j <= to; j++)
            for (int i = column - reach; i <= column + reach && i < column - reach + w; i++) {
                float ox = i * WATER_TILE - x, oy = j * WATER_TILE - y;
                // Less its mirror images, so that nothing flows through the floor and the surface
                field[wrap_index(j, h) * w + wrap_index(i, w)] +=
                    s->wraps ? push_at(ox, oy, push_x, push_y, radius)
                             : push_at(ox, oy, push_x, push_y, radius) - push_at(ox, -j * WATER_TILE - y, push_x, push_y, radius) -
                                   push_at(ox, 2 * s->height - j * WATER_TILE - y, push_x, push_y, radius);
            }
    }
}

// A hill in the stream function: the water turns around its top, fastest at 0.7 radius
static float whirl_at(float x, float y, float height, float radius) { return height * expf(-(x * x + y * y) / (radius * radius)); }

static void paint_whirl(Sim *s, float *field, const Stream *st, float share) {
    int w = s->water_w, h = s->water_h;
    float radius = fmaxf(st->width, 2 * WATER_TILE), x = wrap_position(st->x0, s->width), y = st->y0;
    float height = st->speed * share * radius / 0.8578f;  // the speed at 0.7 radius is 0.8578 height / radius
    int column = (int)(x / WATER_TILE + 0.5f), row = (int)(y / WATER_TILE + 0.5f), reach = mini((int)(3 * radius / WATER_TILE) + 1, w / 2), from, to;
    drawn_rows(s, row, reach, &from, &to);
    for (int j = from; j <= to; j++)
        for (int i = column - reach; i <= column + reach && i < column - reach + w; i++) {
            float ox = i * WATER_TILE - x, oy = j * WATER_TILE - y;
            field[wrap_index(j, h) * w + wrap_index(i, w)] +=
                s->wraps ? whirl_at(ox, oy, height, radius)
                         : whirl_at(ox, oy, height, radius) - whirl_at(ox, -j * WATER_TILE - y, height, radius) -
                               whirl_at(ox, 2 * s->height - j * WATER_TILE - y, height, radius);
        }
}

static void paint_stream(Sim *s, float *field, const Stream *st, float share) {
    if (st->kind == STREAM_WHIRL) paint_whirl(s, field, st, share);
    else paint_line(s, field, st, share);
}

// The steady streams go into drawn once; the swinging ones are added in update_flow, each time as strong as they are then
static void paint_drawn(Sim *s) {
    memset(s->drawn, 0, sizeof s->drawn);
    for (int k = 0; k < s->params.stream_count; k++)
        if (s->params.streams[k].swing <= 0) paint_stream(s, s->drawn, &s->params.streams[k], 1);
    s->has_drawn = s->params.stream_count > 0;
}

void sim_streams_changed(Sim *s) {
    s->params.stream_count = clampi(s->params.stream_count, 0, MAX_STREAMS);
    paint_drawn(s);
    update_flow(s, 20);
}

static int add_stream(Sim *s, Stream st) {
    if (s->params.stream_count >= MAX_STREAMS) return -1;
    s->params.streams[s->params.stream_count++] = st;
    sim_streams_changed(s);
    return s->params.stream_count - 1;
}

int sim_add_current(Sim *s, float x0, float y0, float x1, float y1, float width, float speed) {
    return add_stream(s, (Stream){.kind = STREAM_LINE, .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1, .width = width, .speed = speed});
}

int sim_add_whirl(Sim *s, float x, float y, float radius, float speed) {
    return add_stream(s, (Stream){.kind = STREAM_WHIRL, .x0 = x, .y0 = y, .x1 = x, .y1 = y, .width = radius, .speed = speed});
}

void sim_clear_drawn(Sim *s) {
    s->params.stream_count = 0;
    memset(s->drawn, 0, sizeof s->drawn);
    s->has_drawn = false;
    update_flow(s, 100);
}

void sim_place_lights(Sim *s) {
    for (int i = 0; i < s->params.light_count; i++) {
        Light *l = &s->params.lights[i], *seen = &s->measured.lights[i];
        light_aim(l, s->time);
        // Worked out, not set: a light that moves must not look like changed params to sim_step
        seen->ux = l->ux, seen->uy = l->uy, seen->cx = l->cx, seen->cy = l->cy;
    }
    if (s->params.day > 0) {  // noon at the start, midnight after half a day
        double turns = s->time / s->params.day;
        s->daylight = 0.5f * (1 + cosf((float)(TAU * (turns - floor(turns)))));
    } else s->daylight = 1;
}

bool sim_paint_stone(Sim *s, float x0, float y0, float x1, float y1, float radius, bool stone) {
    static uint8_t map[MAX_WATER_TILES];
    memcpy(map, s->stone, s->water_w * s->water_h);
    float dx = wrap_delta(x1 - x0, s->width), dy = y1 - y0;
    int steps = (int)(sqrtf(dx * dx + dy * dy) / (WATER_TILE / 2)) + 1, reach = (int)(radius / WATER_TILE) + 1;
    for (int i = 0; i <= steps; i++) {
        float x = x0 + dx * i / steps, y = y0 + dy * i / steps;
        int tx = (int)floorf(x / WATER_TILE), ty = (int)floorf(y / WATER_TILE);
        for (int cy = ty - reach; cy <= ty + reach; cy++)
            for (int cx = tx - reach; cx <= tx + reach; cx++) {
                float far_x = (cx + 0.5f) * WATER_TILE - x, far_y = (cy + 0.5f) * WATER_TILE - y;
                if (cy < 0 || cy >= s->water_h || (far_x * far_x + far_y * far_y > radius * radius && (cx != tx || cy != ty))) continue;
                map[cy * s->water_w + ((cx % s->water_w) + s->water_w) % s->water_w] = stone;
            }
    }
    return sim_set_stone(s, map);
}

// The stone of a world with another size, stretched to this one
static void stretch_stone(Sim *s, int old_w, int old_h) {
    static uint8_t old[MAX_WATER_TILES];
    memcpy(old, s->stone, old_w * old_h);
    for (int y = 0; y < s->water_h; y++)
        for (int x = 0; x < s->water_w; x++) s->stone[y * s->water_w + x] = old[y * old_h / s->water_h * old_w + x * old_w / s->water_w];
}

void sim_reset(Sim *s, uint64_t seed, int width, int height, int creature_count) {
    int old_w = s->water_w, old_h = s->water_h;
    s->water_w = clampi(width, WORLD_MIN, WORLD_MAX_W) / WATER_TILE;
    s->water_h = clampi(height, WORLD_MIN, WORLD_MAX_H) / WATER_TILE;
    s->grid_w = s->water_w * WATER_TILE / TILE;
    s->grid_h = s->water_h * WATER_TILE / TILE;
    float old_width = s->width, old_height = s->height;
    s->width = (float)(s->water_w * WATER_TILE);
    s->height = (float)(s->water_h * WATER_TILE);
    bool wrap_changed = set_wrap_fields(s);
    s->params.light_depth *= s->height / old_height;
    float sx = s->width / old_width, sy = s->height / old_height, larger = sqrtf(sx * sy);
    for (int i = 0; i < s->params.light_count; i++) {
        Light *l = &s->params.lights[i];
        l->x *= sx;
        l->y *= sy;
        l->size *= larger;
        l->width *= larger;
        l->orbit *= larger;
    }
    for (int i = 0; i < MAX_VENTS; i++) s->params.vent_x[i] *= sx;
    for (int i = 0; i < s->params.stream_count; i++) {
        Stream *st = &s->params.streams[i];
        st->x0 *= sx, st->x1 *= sx, st->y0 *= sy, st->y1 *= sy;
        st->width *= larger;
    }
    for (int i = 0; i < s->params.heat_spot_count; i++) {
        HeatSpot *h = &s->params.heat_spots[i];
        h->x *= sx, h->y *= sy, h->radius *= larger;
    }
    for (int i = 0; i < s->params.food_spring_count; i++) {
        FoodSpring *f = &s->params.food_springs[i];
        f->x *= sx, f->y *= sy, f->radius *= larger;
    }

    s->seed = s->rng = seed;
    s->time = 0;
    s->step = 0;
    s->shaded = false;
    s->next_id = 0;
    s->arisen = s->births = s->deaths = s->cells_lost = s->starved = s->aged = s->killed = 0;
    s->creature_count = s->item_count = s->food_count = 0;
    lineages_reset(s->lineages);
    for (int i = 0; i < s->water_w * s->water_h; i++) s->water[i] = ENERGY(WATER_START);
    paint_drawn(s);
    sim_place_lights(s);
    if (s->stone_count > 0) {
        if (old_w != s->water_w || old_h != s->water_h) stretch_stone(s, old_w, old_h);
        survey_stone(s);
        spread_from_stone(s, 0);
    } else if (wrap_changed) memset(s->detour, 0, sizeof s->detour);
    update_flow(s, 100);
    sim_spawn_random(s, creature_count);
}

// Memory filled with zeros that begins where a line of memory begins, see BODY_LINE
static void *lines_alloc(size_t size) {
    void *whole = calloc(1, size + BODY_LINE + sizeof(void *));
    if (!whole) return NULL;
    uintptr_t start = ((uintptr_t)whole + sizeof(void *) + BODY_LINE - 1) / BODY_LINE * BODY_LINE;
    ((void **)start)[-1] = whole;
    return (void *)start;
}

static void lines_free(void *lines) {
    if (lines) free(((void **)lines)[-1]);
}

Sim *sim_create(uint64_t seed, int threads) {
    Sim *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->jobs = jobs_create(threads);
    s->lineages = lineages_create(MAX_CREATURES);
    s->children = calloc((MAX_CREATURES / FINISH_CHUNK + 1) * KEPT_CHILDREN, sizeof *s->children);
    bool ready = s->jobs != NULL && s->lineages != NULL && s->children != NULL;
#define X(type, name) \
    s->name = lines_alloc((MAX_CREATURES + 1) * sizeof(type)); \
    s->spare_##name = lines_alloc((MAX_CREATURES + 1) * sizeof(type)); \
    ready = ready && s->name && s->spare_##name;
    CREATURE_ARRAYS(X)
#undef X
    if (!ready) {
        sim_destroy(s);
        return NULL;
    }
    memset(s->food_claim, 0xFF, sizeof s->food_claim);  // NO_CLAIM
    s->params = sim_normal_params(WORLD_OCEAN);
    s->width = 640;
    s->height = 400;
    sim_reset(s, seed, 640, 400, 0);
    return s;
}

void sim_destroy(Sim *s) {
    if (!s) return;
    jobs_destroy(s->jobs);
    lineages_destroy(s->lineages);
    free(s->children);
#define X(type, name) lines_free(s->name); lines_free(s->spare_##name);
    CREATURE_ARRAYS(X)
#undef X
    free(s);
}

float sim_leaf_income(const Sim *s, float x, float y) {
    x = wrap_position(x, s->width);
    return energy_value(s->water[water_at(s, x, y)]) * s->params.leaf_rate * sim_light(s, x, y) * sim_shade(s, x, y);
}

float sim_input(const Sim *s, int creature, int cell, Input input) {
    Inputs in;
    gather_inputs(&s->wirings[creature], &s->signals[creature], &in);
    return clampf(input == INPUT_TURN ? in.turn[cell] : in.sum[cell], -1, 1);
}

View sim_view(const Sim *s, int creature, int eye) { return view_of(s, creature, eye); }

int sim_threads(const Sim *s) { return jobs_threads(s->jobs); }

float sim_radius(const Sim *s, int creature) {
    const Body *b = &s->bodies[creature];
    float radius = 0;
    for (int k = 0; k < b->cell_count; k++) {
        float dx = s->cells[creature].of[k].x - b->com_x, dy = s->cells[creature].of[k].y - b->com_y;
        radius = fmaxf(radius, sqrtf(dx * dx + dy * dy) + 0.71f);
    }
    return radius;
}

SimStats sim_stats(const Sim *s) {
    SimStats st = {.creatures = s->creature_count, .food = s->food_count};
    for (int i = 0; i < s->creature_count; i++) {
        const Cell *cells = s->cells[i].of;
        int n[CELL_TYPE_COUNT] = {0}, count = s->bodies[i].cell_count;
        Energy built = 0;
        for (int k = 0; k < count; k++) {
            n[cells[k].type]++;
            built += s->prices[i].of[cells[k].type];
            st.energy_living += (double)cells[k].content / ENERGY_ONE;
        }
        for (int t = 0; t < CELL_TYPE_COUNT; t++) st.cells_by_type[t] += n[t];
        st.cells += count;
        st.energy_living += (double)(s->bodies[i].energy + built) / ENERGY_ONE;
        int from_water = n[CELL_LEAF] + n[CELL_CHEMO];  // they take energy from the water themselves
        if (from_water && n[CELL_MOUTH]) st.mixed++;
        else if (from_water) st.leaf_only++;
        else if (n[CELL_MOUTH]) st.mouth_only++;
        else st.neither++;
        if (n[CELL_THRUSTER]) st.movers++;
        if (s->bodies[i].wired) st.wired++;
        st.wires += s->wirings[i].count;
        st.by_size[count <= 2 ? count - 1 : count <= 4 ? 2 : count <= 8 ? 3 : 4]++;
        for (int t = 0; t < TRAIT_COUNT; t++) st.avg_traits[t] += s->traits[i].of[t];
        if (s->bodies[i].generation > st.max_generation) st.max_generation = s->bodies[i].generation;
    }
    if (s->creature_count) st.avg_cells = (float)st.cells / s->creature_count;
    for (int t = 0; t < TRAIT_COUNT && s->creature_count; t++) st.avg_traits[t] /= s->creature_count;
    for (int i = 0; i < s->food_count; i++) st.energy_food += (double)s->food[i].energy / ENERGY_ONE;
    for (int i = 0; i < s->water_w * s->water_h; i++) st.energy_water += (double)s->water[i] / ENERGY_ONE;
    return st;
}

void sim_copy(const Sim *s, int creature, Specimen *copy) {
#define X(type, name) copy->name = s->name[creature];
    CREATURE_ARRAYS(X)
#undef X
}

void sim_exhibit(Sim *s, const Specimen *copy) {
#define X(type, name) s->name[EXHIBIT] = copy->name;
    CREATURE_ARRAYS(X)
#undef X
}

Specimen sim_newborn(const Sim *s, const Dna *dna) {
    Specimen c = {.dna = *dna, .prices = prices_now(&s->params)};
    BodyPlan plan;
    uint64_t rng = 1;
    dna_read_without(&c.dna, &plan, &c.wirings, s->params.left_out);
    c.bodies = body_make(&s->params, &rng, &plan, &c.wirings, 0, 0, 0, 0);
    for (int k = 0; k < plan.count; k++) c.cells.of[k] = new_cell(plan.cells[k]);
    memcpy(c.traits.of, plan.traits, sizeof plan.traits);
    return c;
}
