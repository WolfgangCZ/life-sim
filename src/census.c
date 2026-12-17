#include "census.h"

#include <stdlib.h>
#include <string.h>

#include "random.h"

typedef struct { uint64_t key; int first, count; } Kind;  // first: a creature with this body

// The same for bodies with the same cells, in any order, anywhere on the lattice and turned in any way
static uint64_t body_key(const BodyPlan *p) {
    uint64_t lowest = UINT64_MAX;
    for (int turn = 0; turn < 4; turn++) {
        int x[MAX_BODY_CELLS], y[MAX_BODY_CELLS], x0 = INT32_MAX, y0 = INT32_MAX;
        for (int k = 0; k < p->count; k++) {
            x[k] = p->cells[k].x * DX[turn] - p->cells[k].y * DY[turn];
            y[k] = p->cells[k].x * DY[turn] + p->cells[k].y * DX[turn];
            if (x[k] < x0) x0 = x[k];
            if (y[k] < y0) y0 = y[k];
        }
        uint64_t key = 0;
        for (int k = 0; k < p->count; k++) {
            uint64_t type = p->cells[k].type, setting = 0;
            if (type == CELL_THRUSTER || type == CELL_EYESPOT || type == CELL_VANE) setting = (p->cells[k].setting + turn) % 4;
            if (type == CELL_NEURON) setting = p->cells[k].setting;
            if (type == CELL_EYE) {  // how wide it sees does not matter
                int faces = eye_faces(p->cells[k].setting) + turn * EYE_DIRECTIONS / 4;
                setting = eye_setting(eye_sees(p->cells[k].setting), faces % EYE_DIRECTIONS, 1);
            }
            if (type == CELL_MOUTH) setting = (p->cells[k].setting >= DIET_BOTH) + (p->cells[k].setting >= DIET_ONLY_PREY);  // only food, both or only prey
            key += mix(1 + (uint64_t)(x[k] - x0) + ((uint64_t)(y[k] - y0) << 8) + (type << 16) + (setting << 24));
        }
        if (key < lowest) lowest = key;
    }
    return lowest;
}

static int by_key(const void *a, const void *b) {
    const Kind *p = a, *q = b;
    return p->key != q->key ? (p->key < q->key ? -1 : 1) : p->first - q->first;
}

static int bin(float value) {
    int i = (int)(value * CENSUS_BINS);
    return i < 0 ? 0 : i >= CENSUS_BINS ? CENSUS_BINS - 1 : i;
}

static int wires_bar(int wires) { return wires < CENSUS_WIRES ? wires : CENSUS_WIRES; }

static bool passes(const Sim *s, int i, Filter f) {
    const BodyPlan plan = sim_plan(s, i), *p = &plan;
    switch (f.kind) {
        case FILTER_NONE: return true;
        case FILTER_SIZE: return p->count == f.value;
        case FILTER_WIRES: return wires_bar(s->wirings[i].count) == f.value;
        case FILTER_LINEAGE: return (int)s->lineages->slots[s->lineage_of[i]].id == f.value;
        case FILTER_TRAIT: return bin(p->traits[f.trait]) == f.value;
        default: break;
    }
    for (int k = 0; k < p->count; k++) {
        int type = p->cells[k].type, setting = p->cells[k].setting;
        if (f.kind == FILTER_CELL && type == f.value) return true;
        if (f.kind == FILTER_NEURON && type == CELL_NEURON && setting == f.value) return true;
        if (f.kind == FILTER_MOUTH && type == CELL_MOUTH && bin(prey_share(setting)) == f.value) return true;
        if (f.kind == FILTER_EYE && type == CELL_EYE && eye_sees(setting) == f.value) return true;
    }
    return false;
}

void census_take(Census *c, const Sim *s, Filter filter) {
    static Kind kinds[MAX_CREATURES];
    memset(c, 0, sizeof *c);
    int n = c->creatures = s->creature_count;
    if (n == 0) return;

    double age = 0, generation = 0, reserve = 0, bits = 0;
    for (int i = 0; i < n; i++) {
        const Body *b = &s->bodies[i];
        const BodyPlan plan = sim_plan(s, i), *p = &plan;
        unsigned types = 0;
        for (int k = 0; k < p->count; k++) {
            int type = p->cells[k].type;
            c->cells_by_type[type]++;
            types |= 1u << type;
            if (type == CELL_NEURON) c->neurons[p->cells[k].setting]++;
            if (type == CELL_MOUTH) c->mouths[bin(prey_share(p->cells[k].setting))]++;
            if (type == CELL_EYE) c->eyes[eye_sees(p->cells[k].setting)]++;
        }
        for (int t = 0; t < CELL_TYPE_COUNT; t++) c->owners_by_type[t] += types >> t & 1;
        for (int t = 0; t < TRAIT_COUNT; t++) c->by_trait[t][bin(p->traits[t])]++;
        c->by_wires[wires_bar(s->wirings[i].count)]++;
        c->by_size[p->count]++;
        c->cells += p->count;
        age += b->age;
        generation += b->generation;
        bits += s->dna[i].length;
        if (b->max_energy > 0) reserve += (double)b->energy / b->max_energy;
        if (!passes(s, i, filter)) continue;
        kinds[c->matching++] = (Kind){body_key(p), i, 1};
        c->matching_cells += p->count;
        if (p->count > c->largest.count) c->largest = *p;
    }
    c->avg_cells = (float)c->cells / n;
    c->avg_age = (float)(age / n);
    c->avg_generation = (float)(generation / n);
    c->avg_dna = (float)(bits / n);
    c->avg_reserve = (float)(reserve / n);

    qsort(kinds, c->matching, sizeof kinds[0], by_key);
    for (int i = 0; i < c->matching; i++) {
        if (c->kinds && kinds[c->kinds - 1].key == kinds[i].key) kinds[c->kinds - 1].count++;
        else kinds[c->kinds++] = kinds[i];
    }
    for (; c->common_count < CENSUS_BODIES && c->common_count < c->kinds; c->common_count++) {
        int best = 0;
        for (int i = 1; i < c->kinds; i++)
            if (kinds[i].count > kinds[best].count) best = i;
        c->common[c->common_count].plan = sim_plan(s, kinds[best].first);
        c->common[c->common_count].count = kinds[best].count;
        kinds[best].count = 0;
    }
}

int census_find(const Sim *s, const BodyPlan *body, Filter filter, uint64_t *rng) {
    uint64_t key = body_key(body);
    int found = -1, count = 0;
    for (int i = 0; i < s->creature_count; i++) {
        if (s->bodies[i].cell_count != body->count) continue;
        BodyPlan plan = sim_plan(s, i);
        if (body_key(&plan) == key && passes(s, i, filter) && rnd_int(rng, ++count) == 0) found = i;
    }
    return found;
}
