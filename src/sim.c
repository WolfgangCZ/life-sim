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
    //                  name      upkeep build  storage weight toughness  color
    [CELL_LEAF]     = {"Leaf",     {0.06f, 4.0f, 15.0f, 1.1f, 1.0f},  70, 200,  90,
        "Takes energy from the water around it, but only in the light. Crowded leaves drain the same spot and all get less."},
    [CELL_MOUTH]    = {"Mouth",    {0.01f, 4.0f, 15.0f, 1.5f, 1.0f}, 235, 160,  60,
        "Eats food it finds and pieces it bites off other creatures. The better it is at one, the worse at the other. When full, it stops eating. Heavy enough to sink."},
    [CELL_THRUSTER] = {"Thruster", {0.06f, 4.0f, 15.0f, 1.1f, 1.0f},  90, 190, 250,
        "Pushes the body, away from its dark nozzle. Off-centre, it makes the body spin. One input sets how hard; a negative one reverses it. The other turns it."},
    [CELL_NEURON]   = {"Neuron",   {0.06f, 4.0f, 15.0f, 1.1f, 1.0f}, 200, 120, 235,
        "Combines the signals it receives with its function and passes on the result."},
    [CELL_SHELL]    = {"Shell",    {0.01f, 2.0f,  0.0f, 3.0f, 5.0f}, 150, 158, 170,
        "Withstands much more damage than other cells and costs little, but is heavy and stores no energy."},
    [CELL_FAT]      = {"Fat",      {0.03f, 4.0f, 60.0f, 0.9f, 1.0f}, 245, 228, 140,
        "Stores much more energy than other cells, and is the only one that floats. Reports how full the reserve of the creature is."},
    [CELL_SPIKE]    = {"Spike",    {0.06f, 4.0f, 15.0f, 1.1f, 1.0f}, 235,  70,  80,
        "Damages cells of other creatures. The harder it presses against them, the more. Reports how hard that is."},
    [CELL_EYE]      = {"Eye",      {0.03f, 4.0f, 15.0f, 1.1f, 1.0f}, 236, 242, 248,
        "Sees food or creatures, also through its own body. The narrower its view, the farther it sees."},
    [CELL_GRAB]     = {"Grab",     {0.03f, 4.0f, 15.0f, 1.1f, 1.0f},  20, 165, 165,
        "Holds creatures, food or the floor when it touches them. An input sets how firmly. Reports whether it touches something."},
    [CELL_EYESPOT]  = {"Eyespot",  {0.01f, 4.0f, 15.0f, 1.1f, 1.0f},  95,  90, 215,
        "Senses how bright it is, and in which direction the light comes from, measured from the side with the yellow spot. Sees nothing else."},
};

Params sim_normal_params(WorldKind world) {
    Params p = {
        .world = world, .light = 1.5f, .light_depth = 220, .lights = {{320, 200, 1, 1}}, .light_count = 1, .flow = 4.0f, .vent_x = {130, 310, 520},
        .upkeep = 1.0f, .food_half_life = 300, .mutation_chance = 1.0f, .mutation_impact = 1.0f,
        // Otherwise creatures could evolve to stop mutating
        .locked = 1u << TRAIT_MUTATION_CHANCE | 1u << TRAIT_MUTATION_IMPACT,
        .locked_traits = {[TRAIT_DIVIDE_AT] = 0.75f, [TRAIT_PUSH] = 1, [TRAIT_PACE] = 0.5f, [TRAIT_SIGHT] = 0.5f, [TRAIT_GRIP] = 1, [TRAIT_BITE] = 1,
                          [TRAIT_MUTATION_CHANCE] = 1, [TRAIT_MUTATION_IMPACT] = 0.15f},
        .neuron_time = 2.0f, .newcomers = 1, .new_life = 0.03f, .new_life_cells = 5, .heat_boost = 100.0f, .heat_reach = 80.0f, .nudges = 3.0f,
        .push_upkeep = 0.09f, .wire_upkeep = 0.01f, .divide_cost = 1.0f, .digest_cost = 0.1f,
        .digest_rate = 1.0f, .mouth_size = 10.0f, .leaf_rate = 0.012f, .water_spread = 0.1f,
        .wear = 0.004f, .ageing = 0.00012f, .heal_rate = 0.02f, .heal_cost = 0.5f,
        .pace_range = 5.0f,
        .thrust = 12.0f, .drag = 1.5f, .spin_drag = 3.0f, .food_sink = 1.0f, .sink = 1.0f, .spike_damage = 0.1f, .bite = 0.5f, .bite_upkeep = 0.5f,
        .sight = 12.0f, .sight_cost = 0.06f,
        .branch_at = 0.5f, .parting = 4.0f, .grip = 20.0f, .grip_upkeep = 0.05f,
    };
    for (int t = 0; t < CELL_TYPE_COUNT; t++) p.cells[t] = CELL_DEFS[t].normal;
    if (world == WORLD_FLAT) {
        p.light_depth = 250;
        p.flow = p.heat_reach = p.food_sink = p.sink = 0;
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
static const float VENT_STRENGTH[VENTS] = {1.0f, 0.7f, 0.85f};

// --- Random ---------------------------------------------------------------
// A separate random sequence for each creature and step, so threads never share one
static uint64_t creature_rng(const Sim *s, const Body *b) {
    return mix(s->seed ^ mix(((uint64_t)b->id << 32) + s->step));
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
    int px = mini((int)x / WATER_TILE, w - 1), py = clampi((int)floorf(y / WATER_TILE), 0, h - 1);
#define STONE(TX, TY) ((TY) >= 0 && (TY) < h && s->stone[(TY) * w + wrap_index(TX, w)])
    float left = x - px * WATER_TILE, top = y - py * WATER_TILE;  // distances to the sides of its own tile
    float to_side[4] = {WATER_TILE - left, WATER_TILE - top, left, top};
    if (STONE(px, py)) {  // its middle is inside: out through the closest open side
        int best = -1;
        for (int k = 0; k < 4; k++)
            if (!STONE(px + DX[k], py + DY[k]) && py + DY[k] >= 0 && py + DY[k] < h && (best < 0 || to_side[k] < to_side[best])) best = k;
        if (best >= 0) {
            out[0] = (Contact){(float)DX[best], (float)DY[best], to_side[best] + radius};
            return 1;
        }
        int open = s->beside_stone[py * w + px];
        float dx = wrap_delta((open % w + 0.5f) * WATER_TILE - x, s->width), dy = (open / w + 0.5f) * WATER_TILE - y, d = sqrtf(dx * dx + dy * dy) + 1e-6f;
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
    return n;
}

static bool beside_stone(const Sim *s, float x, float y) { return s->stone_count > 0 && s->near_stone[water_at(s, x, y)]; }

static bool in_stone(const Sim *s, float x, float y, float radius) {
    Contact contacts[4];
    return beside_stone(s, x, y) && stone_contacts(s, x, y, radius, contacts) > 0;
}

// A run of sorted items near a position. The shift is added to distances across an edge.
typedef struct { int from, to; float shift_x; } Range;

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
    if (y0 < 0) y0 = 0;
    if (y1 > h - 1) y1 = h - 1;
    if (x0 >= 0 && x1 < w) {  // nearly always; tiles in a row are contiguous in memory
        const int *start = &s->tile_start[y0 * w + x0];
        for (int ny = y0, span = x1 - x0 + 1; ny <= y1; ny++, start += w) out[n++] = (Range){start[0], start[span], 0};
    } else {
        for (int ny = y0; ny <= y1; ny++)
            for (int nx = x0; nx <= x1; nx++) {
                const int *start = &s->tile_start[ny * w + wrap_index(nx, w)];
                out[n++] = (Range){start[0], start[1], nx < 0 ? -s->width : nx >= w ? s->width : 0};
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
static void body_measure(const Params *p, Body *b, const BodyPlan *g, int wires) {
    b->cell_count = g->count;
    b->max_energy = storage(p, g);
    b->push = g->traits[TRAIT_PUSH];
    b->wired = wires > 0;
    b->acts_on_touch = false;
    for (int i = 0; i < g->count; i++) b->acts_on_touch |= g->cells[i].type == CELL_GRAB || g->cells[i].type == CELL_MOUTH;
    b->pace = powf(p->pace_range, 2 * g->traits[TRAIT_PACE] - 1);
    b->upkeep = p->wire_upkeep * wires;

    float mass = 0, inertia = 0;
    b->com_x = b->com_y = b->radius = 0;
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
        float r2 = dx * dx + dy * dy;
        inertia += p->cells[g->cells[i].type].mass * (r2 + 1.0f / 6.0f);
        b->radius = fmaxf(b->radius, sqrtf(r2) + 0.71f);
    }
    b->inv_mass = 1.0f / mass;
    b->inv_inertia = 1.0f / inertia;
}

static Body body_make(const Params *p, uint64_t *rng, const BodyPlan *g, int wires, float x, float y, Energy energy, int generation) {
    Body b = {.x = x, .y = y, .angle = rnd(rng) * TAU, .energy = energy, .generation = generation};
    b.co = cosf(b.angle);
    b.si = sinf(b.angle);
    body_measure(p, &b, g, wires);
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
        dna_mutate(&rng, &child->dna, fmaxf(1, 10 * traits[TRAIT_MUTATION_IMPACT] * s->params.mutation_impact));
    apply_locks(&s->params, &child->dna);
    dna_read(&child->dna, &child->plan, &child->wiring);
    child->prices = prices_now(&s->params);
    if (child->plan.count == 0) return -1;
    return build_cost(&child->prices, &child->plan) + ENERGY(s->params.divide_cost) * child->plan.count;
}

// Works out when the creature divides. Children it could never pay for are given up.
static void plan_division(Sim *s, int i) {
    Body *b = &s->bodies[i];
    for (int tries = 0; tries < 16; tries++, b->conceived++) {
        Creature child;
        Energy cost = conceive(s, i, &child);
        if (cost < 0 || cost >= b->max_energy) continue;
        b->divide_at = cost + (Energy)(s->plans[i].traits[TRAIT_DIVIDE_AT] * (float)(b->max_energy - cost));
        return;
    }
    b->divide_at = INT32_MAX;  // no chance until the numbers or the body change
}

static void plan_divisions(void *context, int begin, int end) {
    for (int i = begin; i < end; i++) plan_division(context, i);
}

// A child belongs to the lineage of its parent or a new branch of it. Without a parent (-1) a new lineage begins.
static void creature_add(Sim *s, const Creature *c, int parent) {
    int i = s->creature_count++;
    s->bodies[i] = c->body;
    s->bodies[i].id = ++s->next_id;
    s->plans[i] = c->plan;
    s->wirings[i] = c->wiring;
    s->dna[i] = c->dna;
    s->prices[i] = c->prices;
    s->signals[i] = (Signals){0};
    s->contents[i] = (Contents){0};
    s->damage[i] = (Damage){0};
    if (parent < 0) s->lineage_of[i] = lineage_begin(s->lineages, &c->plan, &c->dna, s->time);
    else s->lineage_of[i] = lineage_birth(s->lineages, s->lineage_of[parent], &c->plan, &c->dna, c->body.generation, s->params.branch_at, s->time);
    plan_division(s, i);
}

static void creature_remove(Sim *s, int i) {
    lineage_death(s->lineages, s->lineage_of[i], s->time);
    int last = --s->creature_count;
    if (i == last) return;
#define X(type, name) s->name[i] = s->name[last];
    CREATURE_ARRAYS(X)
#undef X
}

static void food_drop(Sim *s, float x, float y, Energy energy) {
    x = wrap_position(x, s->width);
    y = clampf(y, FOOD_RADIUS, s->height - FOOD_RADIUS);
    if (s->food_count >= MAX_FOOD || energy < ENERGY(FOOD_MIN)) {
        s->water[water_at(s, x, y)] += energy;
        return;
    }
    s->food[s->food_count++] = (Food){.x = x, .y = y, .energy = energy};
}

// The share of what it eats that a mouth can use, of food it finds or of prey
static float diet_share(const BodyCell *mouth, bool prey) {
    return prey ? prey_share(mouth->setting) : 1 - prey_share(mouth->setting);
}

// Whether the cell is a mouth that can use this and has space for it
static bool can_eat(const Sim *s, int i, int k, bool prey) {
    const BodyCell *cell = &s->plans[i].cells[k];
    return cell->type == CELL_MOUTH && diet_share(cell, prey) > 0 && s->contents[i].of[k] < ENERGY(s->params.mouth_size);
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
    for (int k = 0; k < s->plans[biter].count; k++) {
        if (!can_eat(s, biter, k, true)) continue;
        const Body *b = &s->bodies[biter];
        s->water[water_at(s, b->x, b->y)] += take_in(s, &s->contents[biter].of[k], diet_share(&s->plans[biter].cells[k], true), &energy);
    }
    return energy;
}

// Every cell turns into a piece of food; together they hold all of the creature's energy.
// Whoever bit it to death eats first (-1 = nobody).
static void creature_decompose(Sim *s, int i, int biter) {
    const Body *b = &s->bodies[i];
    Energy rest = b->energy;
    for (int k = 0; k < b->cell_count; k++) {
        const BodyCell *g = &s->plans[i].cells[k];
        Energy share = rest / (b->cell_count - k);
        rest -= share;
        float x, y;
        body_cell_position(b, g, &x, &y);
        food_drop(s, x, y, swallow(s, biter, s->prices[i].of[g->type] + share + s->contents[i].of[k]));
    }
}

// For a living body whose cells or numbers have changed. The centre of mass may move, but the cells stay
// where they are and keep their speed.
static void remeasure(Sim *s, int i) {
    Body *b = &s->bodies[i];
    float old_x = b->com_x, old_y = b->com_y;
    body_measure(&s->params, b, &s->plans[i], s->wirings[i].count);
    float lx = b->com_x - old_x, ly = b->com_y - old_y;
    float rx = lx * b->co - ly * b->si, ry = lx * b->si + ly * b->co;
    b->x = wrap_position(b->x + rx, s->width);
    b->y += ry;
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
    BodyPlan *plan = &s->plans[i];
    uint32_t keep = 0;
    for (int k = 0; k < plan->count; k++)
        if (s->damage[i].of[k] < s->params.cells[plan->cells[k].type].toughness) keep |= 1u << k;
    keep = largest_piece(plan, keep);
    if (keep == 0) return false;

    Energy reserve = b->energy;
    int moved_to[MAX_BODY_CELLS], kept = 0;
    for (int k = 0; k < plan->count; k++) {
        BodyCell cell = plan->cells[k];
        if (keep >> k & 1) {
            plan->cells[kept] = cell;
            move_signal(&s->signals[i], kept, &s->signals[i], k);
            s->contents[i].of[kept] = s->contents[i].of[k];
            s->damage[i].of[kept] = s->damage[i].of[k];
            moved_to[k] = kept++;
            continue;
        }
        Energy share = b->max_energy ? (Energy)((int64_t)reserve * ENERGY(s->params.cells[cell.type].storage) / b->max_energy) : 0;
        b->energy -= share;
        float x, y;
        body_cell_position(b, &cell, &x, &y);
        bool broken = s->damage[i].of[k] >= s->params.cells[cell.type].toughness;
        food_drop(s, x, y, swallow(s, broken ? biter : -1, s->prices[i].of[cell.type] + share + s->contents[i].of[k]));
        s->cells_lost++;
    }
    for (int k = kept; k < plan->count; k++) {  // unused places stay empty
        plan->cells[k] = (BodyCell){0};
        move_signal(&s->signals[i], k, &(Signals){0}, 0);
        s->damage[i].of[k] = 0;
        s->contents[i].of[k] = 0;
    }
    b->missing += plan->count - kept;
    plan->count = kept;
    s->wirings[i] = keep_wires(&s->wirings[i], keep, moved_to);
    remeasure(s, i);
    plan_division(s, i);
    return true;
}

// Whether a new cell fits at this place. Cells of the given creature do not count; EATEN means none.
static bool spot_is_free(const Sim *s, float x, float y, int creature) {
    if (y < 0.5f || y > s->height - 0.5f) return false;
    x = wrap_position(x, s->width);
    if (in_stone(s, x, y, 0.5f)) return false;
    Range ranges[9];
    int n = nearby(s, x, y, 1.0f, ranges);
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            float dx = s->sorted_x[j] - x + ranges[r].shift_x, dy = s->sorted_y[j] - y;
            int owner = s->sorted_owner[j];
            if (dx * dx + dy * dy < 1.0f && owner != EATEN && owner != creature) return false;
        }
    return true;
}

static bool space_is_free(const Sim *s, const Body *b, const BodyPlan *g) {
    for (int i = 0; i < g->count; i++) {
        float x, y;
        body_cell_position(b, &g->cells[i], &x, &y);
        if (!spot_is_free(s, x, y, EATEN)) return false;
    }
    return true;
}

// Grows back one lost cell where the DNA wants it, if the creature spends enough and there is space.
// Its connections return with it.
static void regrow(Sim *s, int i) {
    Body *b = &s->bodies[i];
    BodyPlan *plan = &s->plans[i], whole;
    Wiring wiring;
    dna_read(&s->dna[i], &whole, &wiring);

    int now_at[MAX_BODY_CELLS];  // where each cell of the whole body is in the living one, or -1
    for (int k = 0; k < whole.count; k++) {
        now_at[k] = -1;
        for (int j = 0; j < plan->count; j++)
            if (plan->cells[j].x == whole.cells[k].x && plan->cells[j].y == whole.cells[k].y) now_at[k] = j;
    }
    int grown = -1;
    Energy used = ENERGY(s->params.divide_cost), cost = 0;
    for (int k = 0; k < whole.count && grown < 0; k++) {
        const BodyCell *cell = &whole.cells[k];
        if (now_at[k] >= 0) continue;
        bool attached = false;
        for (int j = 0; j < plan->count; j++) attached |= abs(plan->cells[j].x - cell->x) + abs(plan->cells[j].y - cell->y) == 1;
        cost = s->prices[i].of[cell->type] + used;  // it will give back the same price when it is lost again
        float x, y;
        body_cell_position(b, cell, &x, &y);
        if (attached && (float)cost < plan->traits[TRAIT_REGROW] * (float)b->energy && spot_is_free(s, x, y, i)) grown = k;
    }
    if (grown < 0) return;
    b->energy -= cost;
    s->water[water_at(s, b->x, b->y)] += used;

    // Put everything in the order of the DNA again
    Signals signals = {0};
    Contents contents = {0};
    Damage damage = {0};
    uint32_t keep = 0;
    int moved_to[MAX_BODY_CELLS] = {0}, count = 0;
    for (int k = 0; k < whole.count; k++) {
        int from = now_at[k];
        if (from < 0 && k != grown) continue;
        if (from >= 0) {
            move_signal(&signals, count, &s->signals[i], from);
            contents.of[count] = s->contents[i].of[from];
            damage.of[count] = s->damage[i].of[from];
        }
        keep |= 1u << k;
        moved_to[k] = count;
        whole.cells[count++] = whole.cells[k];
    }
    for (int k = count; k < whole.count; k++) whole.cells[k] = (BodyCell){0};
    whole.count = count;
    *plan = whole;
    s->signals[i] = signals;
    s->contents[i] = contents;
    s->damage[i] = damage;
    s->wirings[i] = keep_wires(&wiring, keep, moved_to);
    b->missing--;
    remeasure(s, i);
    plan_division(s, i);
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
    child->body = body_make(&s->params, &rng, &child->plan, child->wiring.count, p->x, p->y, 0, p->generation + 1);
    Body *b = &child->body;
    b->energy = mini((p->energy - cost) / 2, b->max_energy);
    float a = p->angle + s->plans[i].traits[TRAIT_CHILD_SIDE] * TAU;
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
        body_cell_position(b, &child->plan.cells[k], &x, &y);
        out_above = fmaxf(out_above, 0.5f - y);
        out_below = fmaxf(out_below, y - (s->height - 0.5f));
    }
    b->y += out_above - out_below;
    for (int k = 0; k < child->plan.count; k++) {
        body_cell_position(b, &child->plan.cells[k], &x, &y);
        if (in_stone(s, wrap_position(x, s->width), y, 0.5f)) return false;
    }
    return true;
}

static void carry_out_division(Sim *s, int i) {
    Creature child;
    if (s->creature_count >= MAX_CREATURES || !divide(s, i, &child)) return;
    Body *p = &s->bodies[i];
    Energy used = ENERGY(s->params.divide_cost) * child.plan.count;
    p->energy -= build_cost(&child.prices, &child.plan) + used + child.body.energy;
    s->water[water_at(s, p->x, p->y)] += used;
    p->conceived++;
    plan_division(s, i);
    creature_add(s, &child, i);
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

// How strongly a cell acts that has a fixed strength unless something is connected to it, 0 to 1
static float strength_of(const Sim *s, int i, int k, float strength) {
    // Speed: most creatures have no wires. Asking the body first saves reading their (empty) wiring from memory.
    if (s->bodies[i].wired && s->wirings[i].connected >> k & 1) {
        const Wiring *wiring = &s->wirings[i];
        strength = 0;
        for (int w = 0; w < wiring->count; w++)
            if (wiring->wires[w].to == k) strength += wire_source(&s->signals[i], wiring->wires[w]) * (float)wiring->wires[w].weight / WEIGHT_ONE;
    }
    return clampf(strength, 0, 1) * health_of(s->damage[i].of[k], 1 / s->params.cells[s->plans[i].cells[k].type].toughness);
}

// What the cell does to everything that touches it, see TOUCH_GRIP
static uint8_t touch_of(const Sim *s, int i, int k) {
    switch (s->plans[i].cells[k].type) {
        case CELL_SPIKE: return TOUCH_SHARP;
        case CELL_GRAB: return (uint8_t)(TOUCH_GRIP * strength_of(s, i, k, s->plans[i].traits[TRAIT_GRIP]));
        case CELL_MOUTH: {
            if (!can_eat(s, i, k, true)) return 0;
            int bite = (int)ceilf((TOUCH_BITE - TOUCH_GRIP) * strength_of(s, i, k, s->plans[i].traits[TRAIT_BITE]) * diet_share(&s->plans[i].cells[k], true));
            return bite > 0 ? (uint8_t)(TOUCH_GRIP + bite) : 0;
        }
        default: return 0;
    }
}

static float bite_strength(int touch) {
    return touch > TOUCH_GRIP && touch <= TOUCH_BITE ? (float)(touch - TOUCH_GRIP) / (TOUCH_BITE - TOUCH_GRIP) : 0;
}

static void count_chunk_cells(void *context, int begin, int end) {
    Sim *s = context;
    int n = 0;
    for (int i = begin; i < end; i++) n += s->bodies[i].cell_count;
    s->chunk_first_item[begin / CHUNK + 1] = n;
}

static void place_chunk_cells(void *context, int begin, int end) {
    Sim *s = context;
    int n = s->chunk_first_item[begin / CHUNK];
    int *count = s->stripe_fill[begin / CHUNK];
    memset(count, 0, sizeof s->stripe_fill[0]);
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        const BodyCell *cells = s->plans[i].cells;
        // Speed: see FETCH. Only bodies of this chunk are looked at, others are being written by other threads.
        int later = i + FETCH_AHEAD_PLACE;
        FETCH(&s->plans[later]);
        if (later < end && s->bodies[later].acts_on_touch) {  // what touch_of reads
            FETCH(s->plans[later].traits);
            FETCH(&s->damage[later]);
            FETCH(&s->contents[later]);
            if (s->bodies[later].wired) fetch_wiring(s, later);
        }
        b->first_cell = n;
        for (int k = 0; k < b->cell_count; k++, n++) {
            float x, y;
            body_cell_position(b, &cells[k], &x, &y);
            x = wrap_position(x, s->width);
            int ty = clampi((int)y / TILE, 0, s->grid_h - 1);
            s->item_x[n] = x;
            s->item_y[n] = y;
            s->item_tile[n] = ty * s->grid_w + mini((int)x / TILE, s->grid_w - 1);
            s->item_owner[n] = i;
            s->item_touch[n] = touch_of(s, i, k);
            s->item_stripe[n] = (uint8_t)(ty / STRIPE_ROWS);
            count[ty / STRIPE_ROWS]++;
        }
    }
}

static void place_chunk_food(void *context, int begin, int end) {
    Sim *s = context;
    int chunk = (s->creature_count + CHUNK - 1) / CHUNK + begin / CHUNK;
    int *count = s->stripe_fill[chunk];
    memset(count, 0, sizeof s->stripe_fill[0]);
    for (int i = begin; i < end; i++) {
        const Food *f = &s->food[i];
        int n = s->cell_count + i, t = tile_at(s, f->x, f->y);
        s->item_x[n] = f->x;
        s->item_y[n] = f->y;
        s->item_tile[n] = t;
        s->item_owner[n] = f->energy > 0 ? ~i : EATEN;
        s->item_touch[n] = 0;
        s->item_stripe[n] = (uint8_t)(t / s->grid_w / STRIPE_ROWS);
        count[s->item_stripe[n]]++;
    }
}

static void hand_to_stripes(void *context, int begin, int end) {
    Sim *s = context;
    int chunk = begin;
    int *fill = s->stripe_fill[chunk];
    (void)end;
    // Speed: the stripe was noted when the item was placed. Working it out from the tile here would take
    // a division per item.
    for (int n = s->chunk_first_item[chunk]; n < s->chunk_first_item[chunk + 1]; n++)
        s->items_by_stripe[fill[s->item_stripe[n]]++] = n;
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
    int *first = s->chunk_first_item;

    jobs_run(s->jobs, s->creature_count, CHUNK, count_chunk_cells, s);
    first[0] = 0;
    for (int c = 0; c < creature_chunks; c++) first[c + 1] += first[c];
    s->cell_count = first[creature_chunks];
    s->item_count = s->cell_count + s->food_count;
    for (int c = creature_chunks; c < chunks; c++) first[c + 1] = mini(first[c] + CHUNK, s->item_count);

    jobs_run(s->jobs, s->creature_count, CHUNK, place_chunk_cells, s);
    jobs_run(s->jobs, s->food_count, CHUNK, place_chunk_food, s);
    int at = 0;
    for (int r = 0; r < stripes; r++) {
        s->stripe_start[r] = at;
        for (int c = 0; c < chunks; c++) {
            int count = s->stripe_fill[c][r];
            s->stripe_fill[c][r] = at;
            at += count;
        }
    }
    s->stripe_start[stripes] = at;
    s->tile_start[s->grid_w * s->grid_h] = at;

    jobs_run(s->jobs, chunks, 1, hand_to_stripes, s);
    jobs_run(s->jobs, stripes, 1, sort_stripe, s);
}

// Position on a Z-shaped curve: blocks close in the world are mostly close on it
static int reorder_key(const Body *b) {
    int x = (int)b->x / REORDER_BLOCK, y = (int)b->y / REORDER_BLOCK, key = 0;
    for (int bit = 0; bit < 7; bit++) key |= (x >> bit & 1) << (2 * bit) | (y >> bit & 1) << (2 * bit + 1);
    return key;
}

static void copy_reordered(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        int from = s->order[i];
#define X(type, name) s->spare_##name[i] = s->name[from];
        CREATURE_ARRAYS(X)
#undef X
    }
}

// Keeps creatures that are close in the world close in memory
static void reorder_creatures(Sim *s) {
    static const int KEYS = REORDER_KEYS;
    int start[REORDER_KEYS + 1] = {0};
    for (int i = 0; i < s->creature_count; i++) start[reorder_key(&s->bodies[i]) + 1]++;
    for (int k = 0; k < KEYS; k++) start[k + 1] += start[k];
    for (int i = 0; i < s->creature_count; i++) s->order[start[reorder_key(&s->bodies[i])]++] = i;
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
    int n = s->bodies[creature].first_cell + cell;
    return (Toucher){.creature = creature, .cell = cell, .x = s->item_x[n], .y = s->item_y[n], .touch = s->item_touch[n]};
}

// A child lies on top of its parent at first. Until they have separated, they only push each other gently apart, along
// the line between their middles: the usual contact would throw them apart, or lock large bodies into each other.
static void part_from(const Sim *s, Body *a, const Body *b) {
    float dx = wrap_delta(a->x - b->x, s->width), dy = a->y - b->y, d = sqrtf(dx * dx + dy * dy);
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
        float arx = wrap_delta(px - a->x, s->width), ary = py - a->y;
        float brx = wrap_delta(px - b->x, s->width), bry = py - b->y;
        float pressure = contact_force(dx, dy, d2, 1.0f, (b->vx - b->spin * bry) - (a->vx - a->spin * ary),
                      (b->vy + b->spin * brx) - (a->vy + a->spin * arx), hold, &fx, &fy);
        apply_force(a, arx, ary, fx, fy);
        t->pressure += pressure;
        t->touches = t->meets = true;
        if (other_touch > TOUCH_GRIP) {
            bool bitten = other_touch != TOUCH_SHARP;
            float *damage = &s->damage[t->creature].of[t->cell];
            *damage += (bitten ? bite_strength(other_touch) * s->params.bite : pressure * s->params.spike_damage) * SIM_DT;
            if (*damage >= s->params.cells[s->plans[t->creature].cells[t->cell].type].toughness) {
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
    float rx = wrap_delta(x + dx * to_contact - a->x, s->width), ry = y + dy * to_contact - a->y;
    contact_force(dx, dy, d2, FOOD_REACH, f->vx - (a->vx - a->spin * ry), f->vy - (a->vy + a->spin * rx), hold, &fx, &fy);
    t->touches = true;
    apply_force(a, rx, ry, fx, fy);
    if (t->eats) claim_food(s, ~other, t->creature, d2);
}

// The surface and the floor are solid, and can be held. They do not give way, so that can be firmer.
ALWAYS_INLINE void touch_edges(const Sim *s, Body *b, Toucher *t) {
    float above = 0.5f - t->y, below = t->y - (s->height - 0.5f);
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
    float rx = wrap_delta(t->x - b->x, s->width), ry = t->y - b->y;
    float vx = b->vx - b->spin * ry, vy = b->vy + b->spin * rx;
    for (int i = 0; i < n; i++) {
        Contact c = contacts[i];
        float push = STIFFNESS * at_most_one(c.depth) - hold.pull, slide = 2 * hold.friction * (vy * c.nx - vx * c.ny);
        apply_force(b, rx, ry, push * c.nx + slide * c.ny, push * c.ny - slide * c.nx);
    }
    t->touches = true;
}

#ifdef USE_SSE2
// Which of the four items from j on are closer than 1 to a position and belong to someone else, as bits
ALWAYS_INLINE int near_four(const Sim *s, int j, __m128 x4, __m128 y4, __m128 shift_x4, __m128i creature4) {
    __m128 dx = _mm_add_ps(_mm_sub_ps(_mm_loadu_ps(&s->sorted_x[j]), x4), shift_x4);
    __m128 dy = _mm_sub_ps(_mm_loadu_ps(&s->sorted_y[j]), y4);
    __m128 near4 = _mm_cmplt_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy)), _mm_set1_ps(1.0f));
    __m128i own = _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i *)&s->sorted_owner[j]), creature4);
    return _mm_movemask_ps(_mm_andnot_ps(_mm_castsi128_ps(own), near4));
}
#endif

// Everything in one run of sorted items that a cell touches.
// Speed: the processor guesses which way each branch goes, and a wrong guess costs more than testing a
// few items. So this always tests eight items at once, whether the run has that many or not (even none):
// while nothing touches, every branch goes the same way nearly every time. Do not turn it into a loop
// that stops at the end of the run.
ALWAYS_INLINE void touch_run(Sim *s, Toucher *t, int from, int to, float shift_x) {
    float x = t->x, y = t->y;
#ifdef USE_SSE2
    __m128 x4 = _mm_set1_ps(x), y4 = _mm_set1_ps(y), shift_x4 = _mm_set1_ps(shift_x);
    __m128i creature4 = _mm_set1_epi32(t->creature);
    int j = from;
    do {
        int left = to - j;
        int hits = near_four(s, j, x4, y4, shift_x4, creature4) | near_four(s, j + 4, x4, y4, shift_x4, creature4) << 4;
        // Items past the end can be real neighbours from the next row and would count twice
        hits &= (1 << (left < 8 ? left : 8)) - 1;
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
    for (int r = 0; r < n; r++) touch_run(s, t, ranges[r].from, ranges[r].to, ranges[r].shift_x);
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
    if (y0 < 0) y0 = 0;
    if (y1 > h - 1) y1 = h - 1;
    if (x0 < 0 || x1 >= w || y1 - y0 > 1) {
        touch_neighbours_anywhere(s, t);
        return;
    }
    const int *first = &s->tile_start[y0 * w + x0], *second = first + (y1 - y0) * w;
    int span = x1 - x0 + 1;
    touch_run(s, t, first[0], first[span], 0);
    touch_run(s, t, second[0], y1 > y0 ? second[span] : second[0], 0);
}

// Force of everything that touches a piece of food. Contacts between two pieces are weaker, like their
// mass. Being solid to each other also limits how many fit in a tile, which keeps this fast.
static void push_food(const Sim *s, int food, float *fx, float *fy) {
    const Food *f = &s->food[food];
    Range ranges[9];
    int n = nearby(s, f->x, f->y, FOOD_REACH, ranges);
    *fx = *fy = 0;
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            float dx = s->sorted_x[j] - f->x + ranges[r].shift_x, dy = s->sorted_y[j] - f->y;
            float d2 = dx * dx + dy * dy;
            int other = s->sorted_owner[j];
            if (d2 >= FOOD_REACH * FOOD_REACH || d2 < 1e-8f || other == EATEN) continue;
            float x, y, part = 1;
            if (other < 0) {
                const Food *o = &s->food[~other];
                if (d2 >= 4 * FOOD_RADIUS * FOOD_RADIUS) continue;
                contact_force(dx, dy, d2, 2 * FOOD_RADIUS, o->vx - f->vx, o->vy - f->vy, (Hold){0}, &x, &y);
                part = FOOD_MASS;
            } else {
                const Body *b = &s->bodies[other];
                Hold hold = hold_between(s, s->sorted_touch[j], 0);
                hold.friction *= FOOD_MASS;
                float to_contact = 0.5f / FOOD_REACH;
                float rx = wrap_delta(s->sorted_x[j] - dx * to_contact - b->x, s->width);
                float ry = s->sorted_y[j] - dy * to_contact - b->y;
                contact_force(dx, dy, d2, FOOD_REACH, (b->vx - b->spin * ry) - f->vx, (b->vy + b->spin * rx) - f->vy, hold, &x, &y);
            }
            *fx += x * part;
            *fy += y * part;
        }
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
        f->vy += (f->fy / FOOD_MASS + (wy + s->params.food_sink - f->vy) * s->params.drag) * SIM_DT;
        f->x = wrap_position(f->x + f->vx * SIM_DT, s->width);
        float y = f->y + f->vy * SIM_DT;
        f->y = clampf(y, FOOD_RADIUS, s->height - FOOD_RADIUS);
        if (f->y != y) f->vy = 0;  // the surface and the floor stop it
        if (!beside_stone(s, f->x, f->y)) continue;
        Contact contacts[4];
        int n = stone_contacts(s, f->x, f->y, FOOD_RADIUS, contacts);
        for (int k = 0; k < n; k++) {  // and so does stone
            Contact c = contacts[k];
            float inward = fminf(0, f->vx * c.nx + f->vy * c.ny);
            f->x = wrap_position(f->x + c.nx * c.depth, s->width);
            f->y = clampf(f->y + c.ny * c.depth, FOOD_RADIUS, s->height - FOOD_RADIUS);
            f->vx -= inward * c.nx;
            f->vy -= inward * c.ny;
        }
    }
}

static void integrate(const Sim *s, Body *b) {
    uint64_t rng = creature_rng(s, b);
    float nudges = s->params.nudges;
    b->vx += (b->fx * b->inv_mass + rnd_range(&rng, -nudges, nudges)) * SIM_DT;
    b->vy += (b->fy * b->inv_mass + rnd_range(&rng, -nudges, nudges)) * SIM_DT;
    b->spin += (b->torque * b->inv_inertia + rnd_range(&rng, -nudges, nudges)) * SIM_DT;
    float wx, wy;
    water_velocity(s, b->x, b->y, &wx, &wy);
    // A normal cell is as heavy as water. Heavier bodies sink, lighter ones rise.
    float sink = s->params.sink * (1.0f / (b->inv_mass * b->cell_count) - 1.0f);
    b->vx += (wx - b->vx) * s->params.drag * SIM_DT;
    b->vy += (wy + sink - b->vy) * s->params.drag * SIM_DT;
    b->spin *= 1.0f - s->params.spin_drag * SIM_DT;
    b->x = wrap_position(b->x + b->vx * SIM_DT, s->width);
    b->y = clampf(b->y + b->vy * SIM_DT, 0, s->height);  // only a safety net, see touch_edges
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
    switch (s->plans[b - s->bodies].cells[k].setting) {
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
    const BodyPlan *plan = &s->plans[creature];
    int setting = plan->cells[eye].setting, width = eye_width(setting);
    float range = s->params.sight * sqrtf(plan->traits[TRAIT_SIGHT] * EYE_DIRECTIONS / width);
    return (View){.range = fminf(range, s->width / 2 - TILE),  // or it would see things twice
                  .middle = s->bodies[creature].angle + TAU / EYE_DIRECTIONS * eye_faces(setting),
                  .half_width = TAU / EYE_DIRECTIONS / 2 * width};
}

// Goes through everything in the tiles that the view covers
static int look_for_things(const Sim *s, int creature, const View *v, bool food, float x, float y, float *nearest, float *dx, float *dy) {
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
    int w = s->grid_w, left = (int)floorf((x + x0) / TILE), right = (int)floorf((x + x1) / TILE);
    int top = clampi((int)floorf((y + y0) / TILE), 0, s->grid_h - 1), bottom = clampi((int)floorf((y + y1) / TILE), 0, s->grid_h - 1);
    int seen = 0;
    float best = r * r;
    for (int ty = top; ty <= bottom; ty++)
        for (int part = -1; part <= 1; part++) {  // the world itself and its copies to the sides
            int from = left > part * w ? left - part * w : 0, to = mini(right - part * w, w - 1);
            if (from > to) continue;
            const int *start = &s->tile_start[ty * w];
            float shift = part * s->width - x;
            for (int j = start[from]; j < start[to + 1]; j++) {
                int owner = s->sorted_owner[j];
                if (food ? owner >= 0 || owner == EATEN : owner < 0 || owner == creature) continue;
                float px = s->sorted_x[j] + shift, py = s->sorted_y[j] - y, d2 = px * px + py * py;
                if (d2 >= r * r || (!all && px * mx + py * my < edge * sqrtf(d2))) continue;
                seen++;
                if (d2 >= best) continue;
                best = d2;
                *dx = px;
                *dy = py;
            }
        }
    *nearest = sqrtf(best);
    return seen;
}

static void look(Sim *s, int creature, int eye, float x, float y, float health) {
    Signals *out = &s->signals[creature];
    View v = view_of(s, creature, eye);
    float nearest = 0, dx = 0, dy = 0;
    bool food = eye_sees(s->plans[creature].cells[eye].setting) == SEES_FOOD;
    int seen = v.range > 0 ? look_for_things(s, creature, &v, food, x, y, &nearest, &dx, &dy) : 0;
    out->of[eye] = health * seen / (seen + SEEN_HALF);
    out->nearness[eye] = seen ? health * (1 - nearest / v.range) : 0;
    out->angle[eye] = seen ? health * turn_between(v.middle, atan2f(dy, dx)) / (TAU / 2) : 0;
}

// --- Cell behaviour -------------------------------------------------------
// Where most of the light comes from, in turns clockwise on the screen, 0 = from the right
static float light_direction(const Sim *s, float x, float y) {
    if (s->params.world == WORLD_OCEAN) return -0.25f;
    const Params *p = &s->params;
    float sum_x = 0, sum_y = 0;  // brighter ones count more
    for (int i = 0; i < p->light_count; i++) {
        const Light *l = &p->lights[i];
        float dx = wrap_delta(l->x - x, s->width), dy = l->y - y, away = sqrtf(dx * dx + dy * dy) + 1e-6f;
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
    const float leaf_share = s->params.leaf_rate * SIM_DT;
    WaterNote water = {0};
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        const BodyCell *cells = s->plans[i].cells;
        // Speed: see FETCH. Only bodies of this chunk are looked at, others are being written by other threads.
        int later = i + FETCH_AHEAD_ACT;
        FETCH(&s->plans[later]);
        FETCH(&s->damage[later]);
        FETCH(&s->contents[later]);
        if (later < end && s->bodies[later].wired) fetch_wiring(s, later);
        float *signal = s->signals[i].of;
        const float *damage = s->damage[i].of;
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
        int first = b->first_cell, count = b->cell_count;
        for (int k = 0; k < count; k++) {
            // Speed: the same as toucher(s, i, k), written out. Visual Studio builds the copy that a function
            // returns in memory first, which made the whole step a fifth slower when measured.
            float x = s->item_x[first + k], y = s->item_y[first + k];
            Toucher touch = {.creature = i, .cell = k, .x = x, .y = y, .touch = s->item_touch[first + k]};
            touch_edges(s, b, &touch);
            if (beside_stone(s, x, y)) touch_stone(s, b, &touch);
            touch.eats = cells[k].type == CELL_MOUTH && cells[k].setting < DIET_ONLY_PREY && s->contents[i].of[k] < mouth_full;
            touch_neighbours(s, &touch);
            // A damaged cell does less, and its signal is weaker
            float health = health_of(damage[k], per_damage[cells[k].type]);
            switch (cells[k].type) {
                case CELL_LEAF: {
                    // All leaves see the water as it was at the start of the step
                    float light = sim_light(s, x, y);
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
                    Energy *content = &s->contents[i].of[k];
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
                    apply_force(b, wrap_delta(x - b->x, s->width), y - b->y, dx * b->co - dy * b->si, dx * b->si + dy * b->co);
                    b->effort += s->params.push_upkeep * fabsf(push);
                    if (wired) {
                        signal[k] = health * push;
                        s->signals[i].angle[k] = health * turn;
                    }
                    break;
                }
                case CELL_NEURON:
                    if (wired) signal[k] = health * neuron_output(s, b, k, in.sum[k], in.first[k], connected >> k & 1, signal[k] / health);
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
                        float light = sim_light(s, x, y), turns = light_direction(s, x, y) - 0.25f * cells[k].setting - b->angle / TAU;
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
            }
        }
    }
    hand_in_water(s, &water);
}

// Cells take damage, faster with age, and heal. Young bodies stay whole; from the age at which the wear is faster
// than the healing, the damage builds up more and more quickly. Returns whether one broke.
static bool wear_and_heal(Sim *s, int i, WaterNote *water) {
    const Params *p = &s->params;
    const BodyPlan *plan = &s->plans[i];
    Body *b = &s->bodies[i];
    float seconds = WEAR_STEPS * SIM_DT * b->pace;  // as the body feels them
    b->dna_damage += p->ageing * seconds;
    float wear = (p->wear + b->dna_damage) * seconds, heal = p->heal_rate * seconds;
    uint64_t rng = mix(creature_rng(s, b));
    Energy used = 0;
    bool broken = false;
    for (int k = 0; k < plan->count; k++) {
        const CellStats *cell = &p->cells[plan->cells[k].type];
        float *damage = &s->damage[i].of[k];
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
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        if (b->reaches_food) {
            for (int k = 0; k < b->cell_count; k++)
                if (can_eat(s, i, k, false))
                    eat_claimed_food(s, i, s->item_x[b->first_cell + k], s->item_y[b->first_cell + k], &s->contents[i].of[k], diet_share(&s->plans[i].cells[k], false), &water);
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
        if (time_to_wear && b->missing > 0 && s->plans[i].traits[TRAIT_REGROW] > 0) {
            s->event[i] = EVENT_REGROW;
            continue;
        }
        if (b->energy >= b->divide_at && (s->step + b->id) % DIVIDE_STEPS == 0) {
            Creature child;
            if (divide(s, i, &child)) s->event[i] = EVENT_BIRTH;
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
    float most = s->params.flow * fminf(middle, s->height - middle) * 4 / TAU;
    for (int row = begin; row < end; row++) {
        float y = (float)(row * WATER_TILE), from_wall = sinf(TAU / 4 * (y < middle ? y / middle : (s->height - y) / (s->height - middle)));
        for (int i = 0; i < s->water_w; i++)
            s->stream[row * s->water_w + i] = most * from_wall * from_wall * 0.5f * (1 + cosf(TAU * (i * WATER_TILE - s->params.lights[0].x) / s->width));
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
        float down = TAU * sinf(direction) / length;
        float start = rnd(&rng) * TAU + rnd_range(&rng, -0.02f, 0.02f) * (float)s->time;
        // All are equally fast, together half the flow on average, so the fastest places come close to the full flow
        float height = 0.5f * s->params.flow * sqrtf(2.0f / CURRENT_WAVES) / fmaxf(hypotf(along, down), 1 / size);
        waves[n].along = along, waves[n].down = down, waves[n].start = start, waves[n].height = height;
    }
    for (int row = begin; row < end; row++) {
        float *stream = &s->stream[row * s->water_w];
        float inner = 1 - 2.0f * row / s->water_h, strength = 1 - inner * inner * inner * inner;  // no flow through the walls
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
        for (int v = 0; v < VENTS; v++) {
            float sway = plume_sway(s, v, rise);
            float speed = s->params.flow * VENT_STRENGTH[v] * strength;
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
                float dx = wrap_delta((i + 0.5f) * WATER_TILE - s->params.lights[l].x, s->width), dy = (row + 0.5f) * WATER_TILE - s->params.lights[l].y;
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
        for (int v = 0; v < VENTS; v++)
            for (int i = 0; i < s->water_w; i++) {
                float dx = remainderf((i + 0.5f) * WATER_TILE - s->params.vent_x[v] - plume_sway(s, v, rise), s->width) / PLUME_WIDTH;
                if (fabsf(dx) < 2.5f) heat[i] += strength * VENT_STRENGTH[v] * expf(-dx * dx);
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
    for (int i = 0; i < corners; i++) {
        sum[s->stone_part[i]] += s->stream[i];
        size[s->stone_part[i]]++;
    }
#define LEVEL(PART) ((PART) == STONE_AT_WALL ? 0 : (float)(sum[PART] / size[PART]))
    for (int i = 0; i < corners; i++)
        if (s->stone_part[i]) s->detour[i] = LEVEL(s->stone_part[i]) - s->stream[i];
    for (int i = 0; i < 2 * sweeps; i++) {
        s->detour_row = i % 2;
        jobs_run(s->jobs, s->water_h / 2, 8, level_detour_rows, s);
    }
    for (int i = 0; i < corners; i++) s->stream[i] = s->stone_part[i] ? LEVEL(s->stone_part[i]) : s->stream[i] + s->detour[i];
#undef LEVEL
}

static void update_flow(Sim *s, int sweeps) {
    bool flat = s->params.world == WORLD_FLAT;
    jobs_run(s->jobs, s->water_h + 1, 8, !flat ? update_stream_rows : s->params.currents ? update_current_rows : update_whirl_rows, s);
    jobs_run(s->jobs, s->water_h, 8, flat ? update_warm_light_rows : update_heat_rows, s);
    for (int i = 0; i < (s->water_h + 1) * s->water_w && s->has_drawn; i++) s->stream[i] += s->drawn[i];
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
        for (int x = 0; x < w; x++) {
            if (stone[x]) {
                s->water_change[y * w + x] = 0;
                continue;
            }
#define LEVELS(BESIDE) ((BESIDE) ? 0 : spread)
            int left = x > 0 ? x - 1 : w - 1, right = x + 1 < w ? x + 1 : 0;
            Energy change = carried(row[left], row[x], carried_share(s, bottom[x] - top[x]), LEVELS(stone[left])) -
                            carried(row[x], row[right], carried_share(s, bottom[right] - top[right]), LEVELS(stone[right]));
            if (y > 0) change += carried(row[x - w], row[x], carried_share(s, top[x] - top[right]), LEVELS(stone[x - w]));
            if (y < h - 1) change -= carried(row[x], row[x + w], carried_share(s, bottom[x] - bottom[right]), LEVELS(stone[x + w]));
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
    c->body = body_make(&s->params, &s->rng, &c->plan, c->wiring.count, x, y, energy, 0);
    if (needs_space && !space_is_free(s, &c->body, &c->plan)) return false;
    for (int k = 0; k < c->plan.count && s->stone_count > 0; k++) {
        float cell_x, cell_y;
        body_cell_position(&c->body, &c->plan.cells[k], &cell_x, &cell_y);
        if (in_stone(s, wrap_position(cell_x, s->width), cell_y, 0.5f)) return false;
    }
    if (!water_take(s, x, y, build_cost(&c->prices, &c->plan) + energy)) return false;
    creature_add(s, c, -1);
    return true;
}

static int64_t chance_of_life(const Sim *s, int tile) {
    return (int64_t)((float)s->water[tile] * (1 + s->params.heat_boost * s->heat[tile]));
}

// Small creatures arise by themselves, with random cells and random connections. The chance of a place is proportional to the
// energy in the water, and heat multiplies it.
static void let_life_arise(Sim *s) {
    if (!s->params.newcomers || s->params.new_life <= 0) return;
    int tiles = s->water_w * s->water_h;
    int64_t total = 0;
    for (int i = 0; i < tiles; i++) total += chance_of_life(s, i);
    float expected = s->params.new_life * (float)((double)total / ENERGY_ONE / 1000) * SLOW_UPDATE_STEPS * SIM_DT / 60;
    for (int n = (int)(expected + rnd(&s->rng)); n > 0 && s->creature_count < MAX_CREATURES; n--) {
        int64_t chosen = (int64_t)(rnd_u32(&s->rng) / 4294967296.0 * (double)total);
        int tile = 0;
        while (tile < tiles - 1 && (chosen -= chance_of_life(s, tile)) >= 0) tile++;
        Creature c;
        do {
            int cells = 1 + rnd_int(&s->rng, clampi((int)lroundf(s->params.new_life_cells), 1, MAX_BODY_CELLS));
            c.dna = dna_random_body(&s->rng, cells, rnd_int(&s->rng, cells + 1));
            apply_locks(&s->params, &c.dna);
            dna_read(&c.dna, &c.plan, &c.wiring);
        } while (storage(&s->params, &c.plan) == 0);  // like a shell alone
        float x = wrap_position((tile % s->water_w + rnd(&s->rng)) * WATER_TILE, s->width);
        float y = (tile / s->water_w + rnd(&s->rng)) * WATER_TILE;
        s->arisen += create_from_water(s, &c, x, y, true);
    }
}

// --- Step -----------------------------------------------------------------
void sim_step(Sim *s) {
    if (memcmp(&s->params, &s->measured, sizeof s->params) != 0) {  // rare
        s->measured = s->params;
        for (int i = 0; i < s->creature_count; i++) remeasure(s, i);
        jobs_run(s->jobs, s->creature_count, CHUNK, plan_divisions, s);
    }
    if (s->step % SLOW_UPDATE_STEPS == 0) {
        update_food(s);
        update_flow(s, 8);
    }
    if (s->step % WATER_STEPS == 0) move_water(s);
    if (s->step % REORDER_STEPS == 0) reorder_creatures(s);

    int count = s->creature_count;  // newborns join from the next step
    index_items(s);
    jobs_run(s->jobs, count, CHUNK / 4, act_chunk, s);
    jobs_run(s->jobs, s->food_count, CHUNK, push_food_chunk, s);
    jobs_run(s->jobs, s->food_count, CHUNK, move_food_chunk, s);
    jobs_run(s->jobs, count, CHUNK / 4, finish_chunk, s);
    jobs_run(s->jobs, s->water_w * s->water_h, 8192, apply_water_change, s);

    // Births and deaths change the list of creatures, so they happen one after another
    for (int i = 0; i < count; i++)
        if (s->event[i] == EVENT_BIRTH) carry_out_division(s, i);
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
    for (int i = count - 1; i >= 0; i--)  // backwards: the creature moved into the gap is already done
        if (s->event[i] >= EVENT_STARVED) {
            if (s->event[i] == EVENT_STARVED) s->starved++;
            else if (s->event[i] == EVENT_AGED) s->aged++;
            else s->killed++;
            if (s->event[i] != EVENT_KILLED) creature_decompose(s, i, -1);
            creature_remove(s, i);
            s->deaths++;
        }
    if (s->step % SLOW_UPDATE_STEPS == 0) let_life_arise(s);
    lineages_sample(s->lineages, s->step, s->creature_count);
    s->step++;
    s->time += SIM_DT;
}

// --- Setup and stats ------------------------------------------------------
void sim_spawn_random(Sim *s, int count) {
    for (int i = 0; i < count && s->creature_count < MAX_CREATURES; i++) {
        Creature c;
        do {  // a few random strings describe no cells
            c.dna = dna_random(&s->rng, RANDOM_DNA_MIN + rnd_int(&s->rng, RANDOM_DNA_MAX - RANDOM_DNA_MIN + 1));
            apply_locks(&s->params, &c.dna);
            dna_read(&c.dna, &c.plan, &c.wiring);
        } while (c.plan.count == 0);
        bool done = false;
        for (int tries = s->stone_count > 0 ? 10 : 1; tries > 0 && !done; tries--) {
            float x = wrap_position(rnd(&s->rng) * s->width, s->width);
            done = create_from_water(s, &c, x, rnd_range(&s->rng, 1, s->height - 1), false);
        }
    }
}

bool sim_place(Sim *s, const Dna *dna, float x, float y, Energy energy) {
    Creature c = {.dna = *dna, .prices = prices_now(&s->params)};
    dna_read(dna, &c.plan, &c.wiring);
    if (c.plan.count == 0 || s->creature_count >= MAX_CREATURES) return false;
    Body *b = &c.body;
    *b = body_make(&s->params, &s->rng, &c.plan, c.wiring.count, 0, 0, 0, 0);
    b->angle = b->si = 0;
    b->co = 1;
    b->x = wrap_position(x + b->com_x, s->width);
    b->y = y + b->com_y;
    b->energy = mini(energy, b->max_energy);
    creature_add(s, &c, -1);
    return true;
}

void sim_drop_food(Sim *s, float x, float y, Energy energy) { food_drop(s, x, y, energy); }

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
    p->heat_reach = normal.heat_reach;
    p->food_sink = normal.food_sink;
    p->sink = normal.sink;
    update_flow(s, 100);
}

// Works out everything that follows from where the stone is
static void survey_stone(Sim *s) {
    static int queue[MAX_WATER_TILES];
    static bool seen[MAX_WATER_TILES];
    int w = s->water_w, h = s->water_h, tiles = w * h, end = 0;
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
            if (y >= 0 && y < h) s->near_stone[y * w + wrap_index(i % w + k % 3 - 1, w)] = 1;
        }

    // The closest open tile, going outwards from all of them at once
    for (int i = 0; i < tiles; i++) {
        s->beside_stone[i] = s->stone[i] ? -1 : i;
        if (!s->stone[i]) queue[end++] = i;
    }
    for (int at = 0; at < end; at++)
        for (int k = 0; k < 4; k++) {
            int y = queue[at] / w + DY[k], next = y * w + wrap_index(queue[at] % w + DX[k], w);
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
            at_wall |= ty == 0 || ty == h - 1;
            for (int k = 0; k < 9; k++) {
                int y = ty + k / 3 - 1, next = y * w + wrap_index(queue[at] % w + k % 3 - 1, w);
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
        bool covered = false;
        for (int k = 0; k < b->cell_count; k++) {
            float x, y;
            body_cell_position(b, &s->plans[i].cells[k], &x, &y);
            covered |= fresh[water_at(s, wrap_position(x, s->width), y)];
        }
        if (!covered) continue;
        energy += b->energy + build_cost(&s->prices[i], &s->plans[i]);
        for (int k = 0; k < b->cell_count; k++) energy += s->contents[i].of[k];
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

void sim_draw_current(Sim *s, float x0, float y0, float x1, float y1, float radius, float speed) {
    int w = s->water_w, h = s->water_h;
    float dx = wrap_delta(x1 - x0, s->width), dy = y1 - y0, length = sqrtf(dx * dx + dy * dy);
    if (speed > 0 && length < 0.01f) return;  // has no direction
    radius = fmaxf(radius, 2 * WATER_TILE);   // the tiles cannot show anything finer
    int steps = (int)(4 * length / radius) + 1, reach = mini((int)(3 * radius / WATER_TILE) + 1, w / 2);
    for (int n = 0; n < steps; n++) {
        float x = wrap_position(x0 + dx * (n + 0.5f) / steps, s->width), y = clampf(y0 + dy * (n + 0.5f) / steps, 0, s->height);
        int column = (int)(x / WATER_TILE + 0.5f), row = (int)clampf(y / WATER_TILE + 0.5f, 1, h - 1.0f);
        float push_x = 0, push_y = 0;
        if (speed > 0) {
            // Only what is missing to the speed is added. With this factor, one stroke just reaches it.
            const float *here = &s->drawn[row * w];
            float vx = (here[wrap_index(column, w) + w] - here[wrap_index(column, w) - w]) / (2 * WATER_TILE);
            float vy = (here[wrap_index(column - 1, w)] - here[wrap_index(column + 1, w)]) / (2 * WATER_TILE);
            float push = 1.13f * (speed - (vx * dx + vy * dy) / length) / (steps * radius);
            push_x = push * dx;
            push_y = push * dy;
        }
        for (int j = row - reach < 1 ? 1 : row - reach; j <= row + reach && j < h; j++)
            for (int i = column - reach; i <= column + reach && i < column - reach + w; i++) {
                float *drawn = &s->drawn[j * w + wrap_index(i, w)];
                float ox = i * WATER_TILE - x, oy = j * WATER_TILE - y;
                if (speed > 0)  // less its mirror images, so that nothing flows through the floor and the surface
                    *drawn += push_at(ox, oy, push_x, push_y, radius) - push_at(ox, -j * WATER_TILE - y, push_x, push_y, radius) -
                              push_at(ox, 2 * s->height - j * WATER_TILE - y, push_x, push_y, radius);
                else *drawn *= 1 - 0.3f * expf(-(ox * ox + oy * oy) / (radius * radius));
                if (fabsf(*drawn) < 0.01f) *drawn = 0;
            }
    }
    s->has_drawn = false;
    for (int i = 0; i < (h + 1) * w; i++) s->has_drawn |= s->drawn[i] != 0;
    update_flow(s, 20);
}

void sim_clear_drawn(Sim *s) {
    memset(s->drawn, 0, sizeof s->drawn);
    s->has_drawn = false;
    update_flow(s, 100);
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

static void stretch_drawn(Sim *s, int old_w, int old_h) {
    static float old[MAX_WATER_TILES + WORLD_MAX_W / WATER_TILE];
    memcpy(old, s->drawn, sizeof old);
    memset(s->drawn, 0, sizeof s->drawn);
    float larger = sqrtf((float)s->water_w / old_w * s->water_h / old_h);  // keeps the speed about the same
    for (int y = 1; y < s->water_h; y++)
        for (int x = 0; x < s->water_w; x++) s->drawn[y * s->water_w + x] = larger * old[y * old_h / s->water_h * old_w + x * old_w / s->water_w];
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
    s->params.light_depth *= s->height / old_height;
    for (int i = 0; i < s->params.light_count; i++) {
        s->params.lights[i].x *= s->width / old_width;
        s->params.lights[i].y *= s->height / old_height;
    }
    for (int i = 0; i < VENTS; i++) s->params.vent_x[i] *= s->width / old_width;

    s->seed = s->rng = seed;
    s->time = 0;
    s->step = 0;
    s->next_id = 0;
    s->arisen = s->births = s->deaths = s->cells_lost = s->starved = s->aged = s->killed = 0;
    s->creature_count = s->cell_count = s->food_count = 0;
    lineages_reset(s->lineages);
    for (int i = 0; i < s->water_w * s->water_h; i++) s->water[i] = ENERGY(WATER_START);
    if (s->has_drawn && (old_w != s->water_w || old_h != s->water_h)) stretch_drawn(s, old_w, old_h);
    if (s->stone_count > 0) {
        if (old_w != s->water_w || old_h != s->water_h) stretch_stone(s, old_w, old_h);
        survey_stone(s);
        spread_from_stone(s, 0);
    }
    update_flow(s, 100);
    sim_spawn_random(s, creature_count);
}

Sim *sim_create(uint64_t seed, int threads) {
    Sim *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->jobs = jobs_create(threads);
    s->lineages = lineages_create(MAX_CREATURES);
    bool ready = s->jobs != NULL && s->lineages != NULL;
#define X(type, name) \
    s->name = calloc(MAX_CREATURES + 1, sizeof(type)); \
    s->spare_##name = calloc(MAX_CREATURES + 1, sizeof(type)); \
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
#define X(type, name) free(s->name); free(s->spare_##name);
    CREATURE_ARRAYS(X)
#undef X
    free(s);
}

float sim_leaf_income(const Sim *s, float x, float y) {
    x = wrap_position(x, s->width);
    return energy_value(s->water[water_at(s, x, y)]) * s->params.leaf_rate * sim_light(s, x, y);
}

float sim_input(const Sim *s, int creature, int cell, Input input) {
    Inputs in;
    gather_inputs(&s->wirings[creature], &s->signals[creature], &in);
    return clampf(input == INPUT_TURN ? in.turn[cell] : in.sum[cell], -1, 1);
}

View sim_view(const Sim *s, int creature, int eye) { return view_of(s, creature, eye); }

int sim_threads(const Sim *s) { return jobs_threads(s->jobs); }

SimStats sim_stats(const Sim *s) {
    SimStats st = {.creatures = s->creature_count, .food = s->food_count};
    for (int i = 0; i < s->creature_count; i++) {
        const BodyPlan *g = &s->plans[i];
        int n[CELL_TYPE_COUNT] = {0};
        for (int k = 0; k < g->count; k++) {
            n[g->cells[k].type]++;
            st.energy_living += (double)s->contents[i].of[k] / ENERGY_ONE;
        }
        for (int t = 0; t < CELL_TYPE_COUNT; t++) st.cells_by_type[t] += n[t];
        st.cells += g->count;
        st.energy_living += (double)(s->bodies[i].energy + build_cost(&s->prices[i], g)) / ENERGY_ONE;
        if (n[CELL_LEAF] && n[CELL_MOUTH]) st.mixed++;
        else if (n[CELL_LEAF]) st.leaf_only++;
        else if (n[CELL_MOUTH]) st.mouth_only++;
        else st.neither++;
        if (n[CELL_THRUSTER]) st.movers++;
        if (s->bodies[i].wired) st.wired++;
        if (s->bodies[i].generation > st.max_generation) st.max_generation = s->bodies[i].generation;
    }
    if (s->creature_count) st.avg_cells = (float)st.cells / s->creature_count;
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
    uint64_t rng = 1;
    dna_read(&c.dna, &c.plans, &c.wirings);
    c.bodies = body_make(&s->params, &rng, &c.plans, c.wirings.count, 0, 0, 0, 0);
    return c;
}
