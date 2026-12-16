#include "sim.h"
#include "jobs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define USE_SSE2
#endif

#define TAU 6.28318530718f

const CellDef CELL_DEFS[CELL_TYPE_COUNT] = {
    //                  name      mass  build  upkeep  color
    [CELL_LEAF]     = {"Leaf",     1.0f, 4.0f, 0.06f,  70, 200,  90,
        "Takes energy from the water around it, but only in the light. Crowded leaves drain the same spot and all get less."},
    [CELL_MOUTH]    = {"Mouth",    1.0f, 4.0f, 0.06f, 235, 160,  60,
        "Eats food it touches. Useless if other cells are in the way."},
    [CELL_THRUSTER] = {"Thruster", 1.0f, 4.0f, 0.15f,  90, 190, 250,
        "Always pushes the body, away from its dark nozzle. Off-centre, it makes the body spin."},
};

// --- Tuning: life ---------------------------------------------------------
static const float WATER_START = 32.0f;     // energy per water tile at the beginning
static const float WATER_SPREAD = 0.1f;      // share of a difference between tiles levelled out per second
static const float LEAF_RATE = 0.012f;       // share of the tile's energy a leaf takes per second in light 1
static const float ENERGY_PER_CELL = 10.0f;  // storage capacity
static const float CHILD_ENERGY = 2.0f;      // starting energy per child cell
static const float PARENT_RESERVE = 1.0f;    // parent keeps this much per cell
static const float FOOD_HALF_LIFE = 120.0f;  // seconds
static const float FOOD_MIN = 0.3f;          // smaller crumbs dissolve at once
#define SLOW_UPDATE_STEPS 15                 // interval of food decay and water spreading
#define WATER_STEPS 5                        // interval of moving the dissolved energy
#define MAX_OFFSET 7                         // body extent on the lattice

#define REORDER_STEPS 30      // how often creatures are sorted in memory by position
#define REORDER_BLOCK 16      // world units; creatures in the same block count as equally close
#define REORDER_KEYS (128 * 128)  // blocks in the largest world, rounded up to powers of two
#define NO_CLAIM UINT64_MAX
enum { EVENT_NONE, EVENT_BIRTH, EVENT_DEATH };

// --- Tuning: physics ------------------------------------------------------
static const float THRUST = 12.0f;
static const float DRAG = 1.5f;        // how quickly things take on the speed of the water
static const float SPIN_DRAG = 3.0f;
static const float JITTER = 3.0f;      // small random nudges, like Brownian motion
static const float STIFFNESS = 120.0f; // contact spring
static const float DAMPING = 3.0f;     // contact energy loss, stops bouncing
static const float FRICTION = 1.5f;    // resists cells sliding along each other
static const float FOOD_MASS = 0.25f;  // a cell has 1
#define FOOD_REACH (0.5f + FOOD_RADIUS)  // a cell and food touch below this distance
#define EATEN INT32_MIN                  // owner of food that is gone but not cleaned up yet

// --- Tuning: currents -----------------------------------------------------
static const float PLUME_WIDTH = 16.0f;   // half width of the rising water above a vent
static const float SWAY = 14.0f;          // how far plumes lean to the sides
static const float SWAY_SPEED = 0.25f;
static const float VENT_STRENGTH[VENTS] = {1.0f, 0.7f, 0.85f};

// --- Random ---------------------------------------------------------------
static uint64_t mix(uint64_t z) {
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static uint32_t rnd_u32(uint64_t *rng) { return (uint32_t)(mix(*rng += 0x9E3779B97F4A7C15ull) >> 32); }  // splitmix64
static float rnd(uint64_t *rng) { return (float)(rnd_u32(rng) >> 8) / 16777216.0f; }
static float rnd_range(uint64_t *rng, float a, float b) { return a + (b - a) * rnd(rng); }
static int rnd_int(uint64_t *rng, int n) { return (int)(rnd_u32(rng) % (uint32_t)n); }

// A separate random sequence for each creature and step, so threads never share one
static uint64_t creature_rng(const Sim *s, const Body *b) {
    return mix(s->seed ^ mix(((uint64_t)b->id << 32) + s->step));
}

// --- Grid helpers ---------------------------------------------------------
static int mini(int a, int b) { return a < b ? a : b; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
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

// A run of sorted items near a position. The shift is added to distances across an edge.
typedef struct { int from, to; float shift_x; } Range;

// Finds all items within 1 TILE of a position: the 3 x 3 tiles around it. Returns the number of ranges.
static int nearby(const Sim *s, float x, float y, Range out[9]) {
    int w = s->grid_w, h = s->grid_h, n = 0;
    int tx = mini((int)x / TILE, w - 1), ty = clampi((int)y / TILE, 0, h - 1);
    for (int ny = ty > 0 ? ty - 1 : 0; ny <= ty + 1 && ny < h; ny++) {
        const int *start = &s->tile_start[ny * w];
        if (tx > 0 && tx < w - 1) {  // three tiles in a row are contiguous in memory
            out[n++] = (Range){start[tx - 1], start[tx + 2], 0};
            continue;
        }
        for (int nx = tx - 1; nx <= tx + 1; nx++) {
            int t = wrap_index(nx, w);
            out[n++] = (Range){start[t], start[t + 1], nx < 0 ? -s->width : nx >= w ? s->width : 0};
        }
    }
    return n;
}

// --- Genome ---------------------------------------------------------------
static const int DX[4] = {1, 0, -1, 0};
static const int DY[4] = {0, 1, 0, -1};

static bool genome_occupied(const Genome *g, int x, int y) {
    for (int i = 0; i < g->count; i++)
        if (g->cells[i].x == x && g->cells[i].y == y) return true;
    return false;
}

static void gene_randomize(uint64_t *rng, Gene *gene) {
    gene->type = (uint8_t)rnd_int(rng, CELL_TYPE_COUNT);
    gene->dir = (uint8_t)rnd_int(rng, 4);
}

static void genome_add_cell(uint64_t *rng, Genome *g) {
    if (g->count >= MAX_BODY_CELLS) return;
    Gene gene = {0};
    if (g->count > 0) {
        bool found = false;
        for (int tries = 0; tries < 16 && !found; tries++) {
            const Gene *base = &g->cells[rnd_int(rng, g->count)];
            int d = rnd_int(rng, 4);
            int x = base->x + DX[d], y = base->y + DY[d];
            if (abs(x) > MAX_OFFSET || abs(y) > MAX_OFFSET || genome_occupied(g, x, y)) continue;
            gene.x = (int8_t)x;
            gene.y = (int8_t)y;
            found = true;
        }
        if (!found) return;
    }
    gene_randomize(rng, &gene);
    g->cells[g->count++] = gene;
}

static bool genome_connected(const Genome *g) {
    bool seen[MAX_BODY_CELLS] = {false};
    int stack[MAX_BODY_CELLS], top = 0, visited = 1;
    stack[top++] = 0;
    seen[0] = true;
    while (top > 0) {
        Gene a = g->cells[stack[--top]];
        for (int i = 0; i < g->count; i++) {
            if (seen[i] || abs(a.x - g->cells[i].x) + abs(a.y - g->cells[i].y) != 1) continue;
            seen[i] = true;
            visited++;
            stack[top++] = i;
        }
    }
    return visited == g->count;
}

static void genome_remove_cell(uint64_t *rng, Genome *g) {
    if (g->count <= 1) return;
    Genome copy = *g;
    copy.cells[rnd_int(rng, copy.count)] = copy.cells[copy.count - 1];
    copy.count--;
    if (genome_connected(&copy)) *g = copy;
}

static Genome genome_random(uint64_t *rng) {
    Genome g = {0};
    int n = 2 + rnd_int(rng, 5);
    for (int i = 0; i < n; i++) genome_add_cell(rng, &g);
    return g;
}

static Genome genome_child(uint64_t *rng, float mutation_rate, const Genome *parent) {
    Genome g = *parent;
    if (rnd(rng) < mutation_rate) {
        switch (rnd_int(rng, 3)) {
            case 0: genome_add_cell(rng, &g); break;
            case 1: gene_randomize(rng, &g.cells[rnd_int(rng, g.count)]); break;
            default: genome_remove_cell(rng, &g); break;
        }
    }
    return g;
}

static Energy genome_build_cost(const Genome *g) {
    Energy cost = 0;
    for (int i = 0; i < g->count; i++) cost += ENERGY(CELL_DEFS[g->cells[i].type].build_cost);
    return cost;
}

// --- Creatures ------------------------------------------------------------
static Body body_make(uint64_t *rng, const Genome *g, float x, float y, Energy energy, int generation) {
    Body b = {0};
    b.x = x;
    b.y = y;
    b.angle = rnd(rng) * TAU;
    b.co = cosf(b.angle);
    b.si = sinf(b.angle);
    b.energy = energy;
    b.generation = generation;
    b.cell_count = g->count;
    b.max_age = (60.0f + 8.0f * g->count) * rnd_range(rng, 0.8f, 1.2f);

    float mass = 0, inertia = 0;
    for (int i = 0; i < g->count; i++) {
        const CellDef *def = &CELL_DEFS[g->cells[i].type];
        b.com_x += g->cells[i].x * def->mass;
        b.com_y += g->cells[i].y * def->mass;
        mass += def->mass;
        b.upkeep += def->upkeep;
    }
    b.com_x /= mass;
    b.com_y /= mass;
    for (int i = 0; i < g->count; i++) {
        float dx = g->cells[i].x - b.com_x, dy = g->cells[i].y - b.com_y;
        float r2 = dx * dx + dy * dy;
        inertia += CELL_DEFS[g->cells[i].type].mass * (r2 + 1.0f / 6.0f);
        b.radius = fmaxf(b.radius, sqrtf(r2) + 0.71f);
    }
    b.inv_mass = 1.0f / mass;
    b.inv_inertia = 1.0f / inertia;
    return b;
}

static void lay_egg(Sim *s, int i) {
    Body *b = &s->bodies[i];
    Genome *egg = &s->eggs[i];
    *egg = genome_child(&s->rng, s->params.mutation_rate, &s->genomes[i]);
    b->birth_energy = genome_build_cost(egg) + ENERGY(CHILD_ENERGY) * egg->count + ENERGY(PARENT_RESERVE) * b->cell_count;
    // A tiny parent must still be able to save up for a bigger child
    Energy storage = ENERGY(ENERGY_PER_CELL) * b->cell_count;
    b->max_energy = storage > b->birth_energy ? storage : b->birth_energy;
}

static void creature_add(Sim *s, const Body *b, const Genome *g) {
    int i = s->creature_count++;
    s->bodies[i] = *b;
    s->bodies[i].id = ++s->next_id;
    s->genomes[i] = *g;
    lay_egg(s, i);
}

static void creature_remove(Sim *s, int i) {
    int last = --s->creature_count;
    if (i == last) return;
    s->bodies[i] = s->bodies[last];
    s->genomes[i] = s->genomes[last];
    s->eggs[i] = s->eggs[last];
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

// Every cell turns into a piece of food; together they hold all of the creature's energy
static void creature_decompose(Sim *s, int i) {
    const Body *b = &s->bodies[i];
    Energy rest = b->energy;
    for (int k = 0; k < b->cell_count; k++) {
        const Gene *g = &s->genomes[i].cells[k];
        Energy share = rest / (b->cell_count - k);
        rest -= share;
        float x, y;
        body_cell_position(b, g, &x, &y);
        food_drop(s, x, y, ENERGY(CELL_DEFS[g->type].build_cost) + share);
    }
}

static bool space_is_free(const Sim *s, const Body *b, const Genome *g) {
    for (int i = 0; i < g->count; i++) {
        float x, y;
        body_cell_position(b, &g->cells[i], &x, &y);
        if (y < 0.5f || y > s->height - 0.5f) return false;
        x = wrap_position(x, s->width);
        Range ranges[9];
        int n = nearby(s, x, y, ranges);
        for (int r = 0; r < n; r++)
            for (int j = ranges[r].from; j < ranges[r].to; j++) {
                float dx = s->sorted_x[j] - x + ranges[r].shift_x, dy = s->sorted_y[j] - y;
                if (dx * dx + dy * dy < 1.0f && s->sorted_owner[j] != EATEN) return false;
            }
    }
    return true;
}

// Picks a random place for the child next to its parent. Gives the same child when
// called again in the same step: first to test in parallel, then to carry it out.
static Body place_child(const Sim *s, int i) {
    const Body *p = &s->bodies[i];
    const Genome *egg = &s->eggs[i];
    uint64_t rng = creature_rng(s, p) + 1;
    Body child = body_make(&rng, egg, p->x, p->y, ENERGY(CHILD_ENERGY) * egg->count, p->generation + 1);
    float a = rnd(&rng) * TAU;
    float dist = p->radius + child.radius + rnd_range(&rng, 0.2f, 3.0f);
    child.x = wrap_position(child.x + cosf(a) * dist, s->width);
    child.y += sinf(a) * dist;
    return child;
}

static void give_birth(Sim *s, int i) {
    if (s->creature_count >= MAX_CREATURES) return;
    Body child = place_child(s, i);
    s->bodies[i].energy -= genome_build_cost(&s->eggs[i]) + child.energy;
    creature_add(s, &child, &s->eggs[i]);
    lay_egg(s, i);
    s->births++;
}

// --- Spatial index ---------------------------------------------------------
// Cells and food are sorted by tile, so that neighbours in the world are neighbours in memory.
// Each chunk of creatures or food first hands its items to stripes of tile rows, then each
// stripe is sorted on its own. Both passes run in parallel and keep a fixed order.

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
        const Gene *genes = s->genomes[i].cells;
        b->first_cell = n;
        for (int k = 0; k < b->cell_count; k++, n++) {
            float x, y;
            body_cell_position(b, &genes[k], &x, &y);
            x = wrap_position(x, s->width);
            int ty = clampi((int)y / TILE, 0, s->grid_h - 1);
            s->item_x[n] = x;
            s->item_y[n] = y;
            s->item_tile[n] = ty * s->grid_w + mini((int)x / TILE, s->grid_w - 1);
            s->item_owner[n] = i;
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
        count[t / s->grid_w / STRIPE_ROWS]++;
    }
}

static void hand_to_stripes(void *context, int begin, int end) {
    Sim *s = context;
    int chunk = begin, tiles_per_stripe = STRIPE_ROWS * s->grid_w;
    int *fill = s->stripe_fill[chunk];
    (void)end;
    for (int n = s->chunk_first_item[chunk]; n < s->chunk_first_item[chunk + 1]; n++)
        s->items_by_stripe[fill[s->item_tile[n] / tiles_per_stripe]++] = n;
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
        s->spare_bodies[i] = s->bodies[from];
        s->spare_genomes[i] = s->genomes[from];
        s->spare_eggs[i] = s->eggs[from];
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

    Body *bodies = s->bodies;
    Genome *genomes = s->genomes, *eggs = s->eggs;
    s->bodies = s->spare_bodies;
    s->genomes = s->spare_genomes;
    s->eggs = s->spare_eggs;
    s->spare_bodies = bodies;
    s->spare_genomes = genomes;
    s->spare_eggs = eggs;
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
static void contact_force(float dx, float dy, float d2, float reach, float rvx, float rvy, float *fx, float *fy) {
    float d = sqrtf(d2), nx = dx / d, ny = dy / d;
    float vn = rvx * nx + rvy * ny;
    float vt = -rvx * ny + rvy * nx;
    float fn = fmaxf(0.0f, STIFFNESS * (reach - d) - DAMPING * vn);  // contacts never pull
    float ft = -FRICTION * vt;
    *fx = ny * ft - nx * fn;
    *fy = -ny * fn - nx * ft;
}

// Closest mouth wins the food, see eat_claimed_food
static void claim_food(Sim *s, int food, int creature, float d2) {
    atomic_min_u64(&s->food_claim[food], (uint64_t)(d2 * 1e6f) << 32 | (uint32_t)creature);
    s->bodies[creature].reaches_food = true;
}

// A cell of a creature at (x, y) meets another item, which is less than 1 away
static void touch_item(Sim *s, int creature, float x, float y, bool bites, int other, float dx, float dy, float d2) {
    if (other == EATEN || d2 < 1e-8f) return;
    Body *a = &s->bodies[creature];
    float fx, fy;
    if (other >= 0) {
        const Body *b = &s->bodies[other];
        float px = x + dx * 0.5f, py = y + dy * 0.5f;
        float arx = wrap_delta(px - a->x, s->width), ary = py - a->y;
        float brx = wrap_delta(px - b->x, s->width), bry = py - b->y;
        contact_force(dx, dy, d2, 1.0f, (b->vx - b->spin * bry) - (a->vx - a->spin * ary),
                      (b->vy + b->spin * brx) - (a->vy + a->spin * arx), &fx, &fy);
        apply_force(a, arx, ary, fx, fy);
        return;
    }
    if (d2 >= FOOD_REACH * FOOD_REACH) return;
    const Food *f = &s->food[~other];
    float to_contact = 0.5f / FOOD_REACH;
    float rx = wrap_delta(x + dx * to_contact - a->x, s->width), ry = y + dy * to_contact - a->y;
    contact_force(dx, dy, d2, FOOD_REACH, f->vx - (a->vx - a->spin * ry), f->vy - (a->vy + a->spin * rx), &fx, &fy);
    apply_force(a, rx, ry, fx, fy);
    if (bites) claim_food(s, ~other, creature, d2);
}

// The surface and the floor are solid
static void touch_edges(const Sim *s, Body *b, float x, float y) {
    float above = 0.5f - y, below = y - (s->height - 0.5f);
    if (above <= 0 && below <= 0) return;
    apply_force(b, wrap_delta(x - b->x, s->width), y - b->y, 0, STIFFNESS * (above > 0 ? above : -below));
}

// Finds everything a cell touches, testing four items at once where possible
static void touch_neighbours(Sim *s, int creature, float x, float y, bool bites) {
    Range ranges[9];
    int n = nearby(s, x, y, ranges);
    for (int r = 0; r < n; r++) {
        Range range = ranges[r];
#ifdef USE_SSE2
        __m128 x4 = _mm_set1_ps(x), y4 = _mm_set1_ps(y), one = _mm_set1_ps(1.0f);
        __m128 shift_x4 = _mm_set1_ps(range.shift_x);
        __m128i creature4 = _mm_set1_epi32(creature);
        for (int j = range.from; j < range.to; j += 4) {
            __m128 dx = _mm_add_ps(_mm_sub_ps(_mm_loadu_ps(&s->sorted_x[j]), x4), shift_x4);
            __m128 dy = _mm_sub_ps(_mm_loadu_ps(&s->sorted_y[j]), y4);
            __m128 near4 = _mm_cmplt_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy)), one);
            __m128i own = _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i *)&s->sorted_owner[j]), creature4);
            int hits = _mm_movemask_ps(_mm_andnot_ps(_mm_castsi128_ps(own), near4));
            // Items past the end can be real neighbours from the next row and would count twice
            if (range.to - j < 4) hits &= (1 << (range.to - j)) - 1;
            for (int k = j; hits; k++, hits >>= 1) {
                if (!(hits & 1)) continue;
                float hx = s->sorted_x[k] - x + range.shift_x, hy = s->sorted_y[k] - y;
                touch_item(s, creature, x, y, bites, s->sorted_owner[k], hx, hy, hx * hx + hy * hy);
            }
        }
#else
        for (int j = range.from; j < range.to; j++) {
            float dx = s->sorted_x[j] - x + range.shift_x, dy = s->sorted_y[j] - y;
            float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f && s->sorted_owner[j] != creature)
                touch_item(s, creature, x, y, bites, s->sorted_owner[j], dx, dy, d2);
        }
#endif
    }
}

// Force of all touching cells on a piece of food. Pieces of food do not touch each other.
static void push_food(const Sim *s, const Food *f, float *fx, float *fy) {
    Range ranges[9];
    int n = nearby(s, f->x, f->y, ranges);
    *fx = *fy = 0;
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            float dx = s->sorted_x[j] - f->x + ranges[r].shift_x, dy = s->sorted_y[j] - f->y;
            float d2 = dx * dx + dy * dy;
            if (d2 >= FOOD_REACH * FOOD_REACH || s->sorted_owner[j] < 0 || d2 < 1e-8f) continue;
            const Body *b = &s->bodies[s->sorted_owner[j]];
            float to_contact = 0.5f / FOOD_REACH;
            float rx = wrap_delta(s->sorted_x[j] - dx * to_contact - b->x, s->width);
            float ry = s->sorted_y[j] - dy * to_contact - b->y;
            float x, y;
            contact_force(dx, dy, d2, FOOD_REACH, (b->vx - b->spin * ry) - f->vx, (b->vy + b->spin * rx) - f->vy, &x, &y);
            *fx += x;
            *fy += y;
        }
}

// Runs when creatures are done looking at food, but before they move themselves
static void move_food_chunk(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        Food *f = &s->food[i];
        if (f->energy == 0) continue;
        float fx, fy;
        push_food(s, f, &fx, &fy);
        float wx, wy;
        water_velocity(s, f->x, f->y, &wx, &wy);
        f->vx += (fx / FOOD_MASS + (wx - f->vx) * DRAG) * SIM_DT;
        f->vy += (fy / FOOD_MASS + (wy - f->vy) * DRAG) * SIM_DT;
        f->x = wrap_position(f->x + f->vx * SIM_DT, s->width);
        f->y = clampf(f->y + f->vy * SIM_DT, FOOD_RADIUS, s->height - FOOD_RADIUS);
    }
}

static void integrate(const Sim *s, Body *b) {
    uint64_t rng = creature_rng(s, b);
    b->vx += (b->fx * b->inv_mass + rnd_range(&rng, -JITTER, JITTER)) * SIM_DT;
    b->vy += (b->fy * b->inv_mass + rnd_range(&rng, -JITTER, JITTER)) * SIM_DT;
    b->spin += (b->torque * b->inv_inertia + rnd_range(&rng, -JITTER, JITTER)) * SIM_DT;
    float wx, wy;
    water_velocity(s, b->x, b->y, &wx, &wy);
    b->vx += (wx - b->vx) * DRAG * SIM_DT;
    b->vy += (wy - b->vy) * DRAG * SIM_DT;
    b->spin *= 1.0f - SPIN_DRAG * SIM_DT;
    b->x = wrap_position(b->x + b->vx * SIM_DT, s->width);
    b->y = clampf(b->y + b->vy * SIM_DT, 0, s->height);  // only a safety net, see touch_edges
    b->angle += b->spin * SIM_DT;
    if (b->angle > TAU) b->angle -= TAU;
    if (b->angle < 0) b->angle += TAU;
    b->co = cosf(b->angle);
    b->si = sinf(b->angle);
}

// --- Cell behaviour -------------------------------------------------------
// Several mouths may touch the same food. All of them claim it first, then the closest one
// eats it. Uses the grid, which still has the positions from the start of the step.
static void eat_claimed_food(Sim *s, int creature, float x, float y) {
    Body *b = &s->bodies[creature];
    Range ranges[9];
    int n = nearby(s, x, y, ranges);
    for (int r = 0; r < n; r++)
        for (int j = ranges[r].from; j < ranges[r].to; j++) {
            if (s->sorted_owner[j] >= 0 || s->sorted_owner[j] == EATEN) continue;
            int i = ~s->sorted_owner[j];
            uint64_t claim = s->food_claim[i];
            if (claim == NO_CLAIM || (uint32_t)claim != (uint32_t)creature) continue;
            Energy bite = mini(b->max_energy - b->energy, s->food[i].energy);
            s->food[i].energy -= bite;
            b->energy += bite;
            s->food_claim[i] = NO_CLAIM;
        }
}

static void change_water(Sim *s, float x, float y, Energy change) {
    atomic_add_i32(&s->water_change[water_at(s, x, y)], change);
}

// First half of a step: reads other creatures and food, changes only its own creature
static void act_chunk(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        const Gene *genes = s->genomes[i].cells;
        b->fx = b->fy = b->torque = 0;
        s->event[i] = EVENT_NONE;

        // Used energy is not lost, it dissolves in the water
        Energy used = mini(b->energy, ENERGY(b->upkeep * s->params.upkeep * SIM_DT));
        b->energy -= used;
        change_water(s, b->x, b->y, used);

        bool hungry = b->energy < b->max_energy;
        b->reaches_food = false;
        for (int k = 0; k < b->cell_count; k++) {
            float x = s->item_x[b->first_cell + k], y = s->item_y[b->first_cell + k];
            touch_edges(s, b, x, y);
            touch_neighbours(s, i, x, y, hungry && genes[k].type == CELL_MOUTH);
            switch (genes[k].type) {
                case CELL_LEAF: {
                    // All leaves see the water as it was at the start of the step
                    float share = LEAF_RATE * SIM_DT * sim_light(s, y);
                    Energy offered = (Energy)((float)s->water[water_at(s, x, y)] * share);
                    Energy taken = mini(offered, b->max_energy - b->energy);
                    b->energy += taken;
                    change_water(s, x, y, -taken);
                    break;
                }
                case CELL_MOUTH: break;  // eats what it touches, see touch_item
                case CELL_THRUSTER: {
                    float dx = (float)DX[genes[k].dir], dy = (float)DY[genes[k].dir];
                    apply_force(b, wrap_delta(x - b->x, s->width), y - b->y,
                                (dx * b->co - dy * b->si) * THRUST, (dx * b->si + dy * b->co) * THRUST);
                    break;
                }
            }
        }
    }
}

// Second half: eats, ages and moves. Births and deaths are only noted.
static void finish_chunk(void *context, int begin, int end) {
    Sim *s = context;
    for (int i = begin; i < end; i++) {
        Body *b = &s->bodies[i];
        if (b->reaches_food) {
            const Gene *genes = s->genomes[i].cells;
            for (int k = 0; k < b->cell_count; k++)
                if (genes[k].type == CELL_MOUTH)
                    eat_claimed_food(s, i, s->item_x[b->first_cell + k], s->item_y[b->first_cell + k]);
        }
        b->age += SIM_DT;
        if (b->energy <= 0 || b->age > b->max_age) {
            s->event[i] = EVENT_DEATH;
            continue;
        }
        integrate(s, b);
        if (b->energy >= b->birth_energy) {
            Body child = place_child(s, i);
            if (space_is_free(s, &child, &s->eggs[i])) s->event[i] = EVENT_BIRTH;  // else tries again next step
        }
    }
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
    float keep = powf(0.5f, SLOW_UPDATE_STEPS * SIM_DT / FOOD_HALF_LIFE);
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
            float sway = SWAY * rise * sinf(5.0f * rise - SWAY_SPEED * (float)s->time + 2.0f * v);
            float speed = s->params.flow * VENT_STRENGTH[v] * strength;
            for (int i = 0; i < s->water_w; i++) {
                float dx = remainderf(i * (float)WATER_TILE - s->params.vent_x[v] - sway, s->width);
                stream[i] += speed * half_plume * (erff(dx / PLUME_WIDTH) - 2.0f * dx / s->width);
            }
        }
    }
}

static void update_flow(Sim *s) { jobs_run(s->jobs, s->water_h + 1, 8, update_stream_rows, s); }

// Energy moving from tile a to its neighbour b when the given share of a tile flows that way
static Energy carried(Energy a, Energy b, float share) {
    float spread = WATER_SPREAD * WATER_STEPS * SIM_DT;
    return (Energy)(share * (float)(share > 0 ? a : b) + spread * (float)(a - b));
}

// Both tiles at a side compute the same amount, so whatever leaves one enters the other
static void move_water_rows(void *context, int begin, int end) {
    Sim *s = context;
    int w = s->water_w, h = s->water_h;
    float share = WATER_STEPS * SIM_DT / (WATER_TILE * WATER_TILE);
    for (int y = begin; y < end; y++) {
        const Energy *row = &s->water[y * w];
        const float *top = &s->stream[y * w], *bottom = top + w;
        for (int x = 0; x < w; x++) {
            int left = x > 0 ? x - 1 : w - 1, right = x + 1 < w ? x + 1 : 0;
            Energy change = carried(row[left], row[x], (bottom[x] - top[x]) * share) -
                            carried(row[x], row[right], (bottom[right] - top[right]) * share);
            if (y > 0) change += carried(row[x - w], row[x], (top[x] - top[right]) * share);
            if (y < h - 1) change -= carried(row[x], row[x + w], (bottom[x] - bottom[right]) * share);
            s->water_change[y * w + x] = change;
        }
    }
}

static void move_water(Sim *s) {
    jobs_run(s->jobs, s->water_h, 8, move_water_rows, s);
    jobs_run(s->jobs, s->water_w * s->water_h, 8192, apply_water_change, s);
}

// --- Step -----------------------------------------------------------------
void sim_step(Sim *s) {
    if (s->step % SLOW_UPDATE_STEPS == 0) {
        update_food(s);
        update_flow(s);
    }
    if (s->step % WATER_STEPS == 0) move_water(s);
    if (s->step % REORDER_STEPS == 0) reorder_creatures(s);

    int count = s->creature_count;  // newborns join from the next step
    index_items(s);
    jobs_run(s->jobs, count, CHUNK / 4, act_chunk, s);
    jobs_run(s->jobs, s->food_count, CHUNK, move_food_chunk, s);
    jobs_run(s->jobs, count, CHUNK / 4, finish_chunk, s);
    jobs_run(s->jobs, s->water_w * s->water_h, 8192, apply_water_change, s);

    // Births and deaths change the list of creatures, so they happen one after another
    for (int i = 0; i < count; i++)
        if (s->event[i] == EVENT_BIRTH) give_birth(s, i);
    for (int i = count - 1; i >= 0; i--)  // backwards: the creature moved into the gap is already done
        if (s->event[i] == EVENT_DEATH) {
            creature_decompose(s, i);
            creature_remove(s, i);
            s->deaths++;
        }
    s->step++;
    s->time += SIM_DT;
}

// --- Setup and stats ------------------------------------------------------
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

void sim_spawn_random(Sim *s, int count) {
    for (int i = 0; i < count && s->creature_count < MAX_CREATURES; i++) {
        Genome g = genome_random(&s->rng);
        float x = wrap_position(rnd(&s->rng) * s->width, s->width);
        float y = rnd_range(&s->rng, 1, s->height - 1);
        Energy energy = ENERGY(0.5f * ENERGY_PER_CELL) * g.count;
        if (!water_take(s, x, y, genome_build_cost(&g) + energy)) continue;
        Body b = body_make(&s->rng, &g, x, y, energy, 0);
        creature_add(s, &b, &g);
    }
}

void sim_reset(Sim *s, uint64_t seed, int width, int height, int creature_count) {
    s->water_w = clampi(width, WORLD_MIN, WORLD_MAX_W) / WATER_TILE;
    s->water_h = clampi(height, WORLD_MIN, WORLD_MAX_H) / WATER_TILE;
    s->grid_w = s->water_w * WATER_TILE / TILE;
    s->grid_h = s->water_h * WATER_TILE / TILE;
    float old_width = s->width, old_height = s->height;
    s->width = (float)(s->water_w * WATER_TILE);
    s->height = (float)(s->water_h * WATER_TILE);
    s->params.light_depth *= s->height / old_height;
    for (int i = 0; i < VENTS; i++) s->params.vent_x[i] *= s->width / old_width;

    s->seed = s->rng = seed;
    s->time = 0;
    s->step = 0;
    s->next_id = 0;
    s->births = s->deaths = 0;
    s->creature_count = s->cell_count = s->food_count = 0;
    for (int i = 0; i < s->water_w * s->water_h; i++) s->water[i] = ENERGY(WATER_START);
    update_flow(s);
    sim_spawn_random(s, creature_count);
}

Sim *sim_create(uint64_t seed, int threads) {
    Sim *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->jobs = jobs_create(threads);
    s->bodies = calloc(MAX_CREATURES, sizeof(Body));
    s->genomes = calloc(MAX_CREATURES, sizeof(Genome));
    s->eggs = calloc(MAX_CREATURES, sizeof(Genome));
    s->spare_bodies = calloc(MAX_CREATURES, sizeof(Body));
    s->spare_genomes = calloc(MAX_CREATURES, sizeof(Genome));
    s->spare_eggs = calloc(MAX_CREATURES, sizeof(Genome));
    if (!s->jobs || !s->bodies || !s->genomes || !s->eggs || !s->spare_bodies || !s->spare_genomes || !s->spare_eggs) {
        sim_destroy(s);
        return NULL;
    }
    memset(s->food_claim, 0xFF, sizeof s->food_claim);  // NO_CLAIM
    s->params = (Params){.light = 1.5f, .light_depth = 220, .flow = 4.0f, .vent_x = {130, 310, 520},
                         .upkeep = 1.0f, .mutation_rate = 0.25f};
    s->width = 640;
    s->height = 400;
    sim_reset(s, seed, 640, 400, 0);
    return s;
}

void sim_destroy(Sim *s) {
    if (!s) return;
    jobs_destroy(s->jobs);
    free(s->bodies);
    free(s->genomes);
    free(s->eggs);
    free(s->spare_bodies);
    free(s->spare_genomes);
    free(s->spare_eggs);
    free(s);
}

float sim_leaf_income(const Sim *s, float x, float y) {
    x = wrap_position(x, s->width);
    return energy_value(s->water[water_at(s, x, y)]) * LEAF_RATE * sim_light(s, y);
}

int sim_threads(const Sim *s) { return jobs_threads(s->jobs); }

SimStats sim_stats(const Sim *s) {
    SimStats st = {.creatures = s->creature_count, .food = s->food_count};
    for (int i = 0; i < s->creature_count; i++) {
        const Genome *g = &s->genomes[i];
        int n[CELL_TYPE_COUNT] = {0};
        for (int k = 0; k < g->count; k++) n[g->cells[k].type]++;
        for (int t = 0; t < CELL_TYPE_COUNT; t++) st.cells_by_type[t] += n[t];
        st.cells += g->count;
        st.energy_living += (double)(s->bodies[i].energy + genome_build_cost(g)) / ENERGY_ONE;
        if (n[CELL_LEAF] && n[CELL_MOUTH]) st.mixed++;
        else if (n[CELL_LEAF]) st.leaf_only++;
        else if (n[CELL_MOUTH]) st.mouth_only++;
        else st.neither++;
        if (n[CELL_THRUSTER]) st.movers++;
        if (s->bodies[i].generation > st.max_generation) st.max_generation = s->bodies[i].generation;
    }
    if (s->creature_count) st.avg_cells = (float)st.cells / s->creature_count;
    for (int i = 0; i < s->food_count; i++) st.energy_food += (double)s->food[i].energy / ENERGY_ONE;
    for (int i = 0; i < s->water_w * s->water_h; i++) st.energy_water += (double)s->water[i] / ENERGY_ONE;
    return st;
}
