// Saving and loading a whole world. The bytes are the values as this build stores them, behind a header that names
// the version and the sizes of what follows, so that another build refuses them instead of misreading them.
// Everything that a step carries over to the next is saved; what is worked out anew in every step is not.
#include <stdlib.h>
#include <string.h>

#include "lineage.h"
#include "sim.h"

#define SAVE_VERSION 4

typedef struct {
    char magic[8];
    uint32_t version;
    uint32_t sizes[12];  // of the types below, see type_sizes
    int32_t water_w, water_h;
    int32_t creatures, food, slots, gaps, to_plan, lineage_capacity;
} SaveHeader;

static void type_sizes(uint32_t sizes[12]) {
    uint32_t list[12] = {sizeof(Params), sizeof(Body), sizeof(Traits), sizeof(Dna), sizeof(Prices), sizeof(Cells),
                         sizeof(Wiring), sizeof(Signals), sizeof(Food), sizeof(Lineage), sizeof(LineageSample), sizeof(Energy)};
    memcpy(sizes, list, sizeof list);
}

// Writes into a buffer, or only counts the bytes if it has none
typedef struct { unsigned char *at; size_t size; } Out;
static void put(Out *o, const void *data, size_t size) {
    if (o->at) memcpy(o->at + o->size, data, size);
    o->size += size;
}
#define PUT(VALUE) put(o, &(VALUE), sizeof(VALUE))

typedef struct { const unsigned char *at; size_t size, read; } In;
static void get(In *in, void *data, size_t size) {  // the size was checked before
    memcpy(data, in->at + in->read, size);
    in->read += size;
}
#define GET(VALUE) get(in, &(VALUE), sizeof(VALUE))

// The numbers that are not tied to a size, in the same order for both directions
#define COUNTERS(X) X(seed) X(rng) X(time) X(step) X(next_id) X(shaded) X(has_drawn) X(params) X(measured)

static void write_world(const Sim *s, Out *o) {
    SaveHeader h = {.magic = "LIFESIM", .version = SAVE_VERSION, .water_w = s->water_w, .water_h = s->water_h,
                    .creatures = s->creature_count, .food = s->food_count, .slots = s->lineages->slot_count,
                    .gaps = s->lineages->gap_count, .to_plan = s->to_plan_count, .lineage_capacity = s->lineages->capacity};
    type_sizes(h.sizes);
    PUT(h);
#define X(name) PUT(s->name);
    COUNTERS(X)
#undef X
    int64_t events[7] = {s->births, s->deaths, s->cells_lost, s->arisen, s->starved, s->aged, s->killed};
    PUT(events);
    int n = s->creature_count, tiles = s->water_w * s->water_h, corners = tiles + s->water_w, grid = s->grid_w * s->grid_h;
#define X(type, name) put(o, s->name, sizeof(type) * n);
    CREATURE_ARRAYS(X)
#undef X
    put(o, s->to_plan, sizeof(int) * s->to_plan_count);
    put(o, s->food, sizeof(Food) * s->food_count);
    put(o, s->food_claim, sizeof s->food_claim);  // claims can wait for a place that food takes later
    put(o, s->water, sizeof(Energy) * tiles);
    put(o, s->stone, tiles);
    put(o, s->heat, sizeof(float) * tiles);
    put(o, s->stream, sizeof(float) * corners);
    put(o, s->drawn, sizeof(float) * corners);
    put(o, s->shade, sizeof(float) * grid);
    const Lineages *l = s->lineages;
    PUT(l->living), PUT(l->most_kept), PUT(l->count), PUT(l->branches), PUT(l->extinct), PUT(l->history), PUT(l->sample_count), PUT(l->sample_steps);
    put(o, l->slots, sizeof(Lineage) * l->slot_count);
    put(o, l->gaps, sizeof(int) * l->gap_count);
    put(o, s->detour, sizeof(float) * corners);  // last: working out the stone clears it
}

void *sim_save(const Sim *s, size_t *size) {
    Out count = {0};
    write_world(s, &count);
    Out o = {malloc(count.size), 0};
    if (!o.at) return NULL;
    write_world(s, &o);
    *size = o.size;
    return o.at;
}

// How many bytes a world with this header has, or 0 if this build cannot read it
static size_t expected_size(const SaveHeader *h) {
    uint32_t sizes[12];
    type_sizes(sizes);
    if (memcmp(h->magic, "LIFESIM", 8) != 0 || h->version != SAVE_VERSION || memcmp(h->sizes, sizes, sizeof sizes) != 0) return 0;
    if (h->water_w * WATER_TILE < WORLD_MIN || h->water_w * WATER_TILE > WORLD_MAX_W || h->water_h * WATER_TILE < WORLD_MIN ||
        h->water_h * WATER_TILE > WORLD_MAX_H || h->creatures < 0 || h->creatures > MAX_CREATURES || h->food < 0 || h->food > MAX_FOOD ||
        h->to_plan < 0 || h->to_plan > MAX_CREATURES || h->slots < 0 || h->gaps < 0 || h->gaps > h->slots)
        return 0;
    Sim *none = NULL;
    Lineages *nothing = NULL;
    size_t tiles = (size_t)h->water_w * h->water_h, corners = tiles + h->water_w, grid = tiles * (WATER_TILE / TILE) * (WATER_TILE / TILE);
    size_t creature = 0;
#define X(type, name) creature += sizeof(type);
    CREATURE_ARRAYS(X)
#undef X
    size_t size = sizeof *h;
#define X(name) size += sizeof none->name;
    COUNTERS(X)
#undef X
    size += 7 * sizeof(int64_t) + creature * h->creatures + sizeof(int) * h->to_plan + sizeof(Food) * h->food + sizeof none->food_claim;
    size += tiles * (sizeof(Energy) + 1 + sizeof(float)) + 3 * corners * sizeof(float) + grid * sizeof(float);
    size += sizeof nothing->living + sizeof nothing->most_kept + sizeof nothing->count + sizeof nothing->branches + sizeof nothing->extinct +
            sizeof nothing->history + sizeof nothing->sample_count + sizeof nothing->sample_steps;
    size += sizeof(Lineage) * h->slots + sizeof(int) * h->gaps;
    return size;
}

bool sim_load(Sim *s, const void *data, size_t size) {
    SaveHeader h;
    if (size < sizeof h) return false;
    memcpy(&h, data, sizeof h);
    if (expected_size(&h) != size || h.lineage_capacity != s->lineages->capacity || h.slots > s->lineages->capacity) return false;
    In whole = {data, size, sizeof h}, *in = &whole;
    s->water_w = h.water_w;
    s->water_h = h.water_h;
    s->creature_count = h.creatures;
    s->food_count = h.food;
    s->to_plan_count = h.to_plan;
#define X(name) GET(s->name);
    COUNTERS(X)
#undef X
    int64_t events[7];
    GET(events);
    s->births = (long)events[0], s->deaths = (long)events[1], s->cells_lost = (long)events[2], s->arisen = (long)events[3];
    s->starved = (long)events[4], s->aged = (long)events[5], s->killed = (long)events[6];
    int n = h.creatures, tiles = h.water_w * h.water_h, corners = tiles + h.water_w;
    // Places for cells and wires that are not in use must stay 0, see copy_reordered
#define X(type, name) get(in, s->name, sizeof(type) * n); memset(s->name + n, 0, sizeof(type) * (MAX_CREATURES + 1 - n));
    CREATURE_ARRAYS(X)
#undef X
    get(in, s->to_plan, sizeof(int) * h.to_plan);
    get(in, s->food, sizeof(Food) * h.food);
    get(in, s->food_claim, sizeof s->food_claim);
    get(in, s->water, sizeof(Energy) * tiles);
    get(in, s->stone, tiles);
    get(in, s->heat, sizeof(float) * tiles);
    get(in, s->stream, sizeof(float) * corners);
    get(in, s->drawn, sizeof(float) * corners);
    sim_settle_loaded(s);  // the size of the grid, and all that follows from the stone
    get(in, s->shade, sizeof(float) * s->grid_w * s->grid_h);
    Lineages *l = s->lineages;
    GET(l->living), GET(l->most_kept), GET(l->count), GET(l->branches), GET(l->extinct), GET(l->history), GET(l->sample_count), GET(l->sample_steps);
    l->slot_count = h.slots;
    l->gap_count = h.gaps;
    get(in, l->slots, sizeof(Lineage) * h.slots);
    get(in, l->gaps, sizeof(int) * h.gaps);
    get(in, s->detour, sizeof(float) * corners);
    return true;
}
