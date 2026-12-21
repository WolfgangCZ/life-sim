#include "grounds.h"

#include "terrain.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- Building -------------------------------------------------------------
// A creature drawn with letters, rows separated by '/', '.' is a gap:
//   L leaf  M mouth for food, H for prey, B for both  F fat  # shell  S spike  > v < ^ thruster  a r c t d m z w y h n p neuron, in the order of NeuronFunction
//   f e eye (food, creatures)  l u eyespot (facing right, up)  g grab  C chemo  V U vane (facing right, up)  b x bladder (empty, full)
// Each letter after the first must touch an earlier one. (x, y) is the place of the first cell.
typedef struct {
    const char *shape;
    float x, y, energy;
    float divide_at, push;  // 0 means the default here: 1
    float regrow;
    float pace;   // the trait; 0 means 0.5, which is normal
    float sight;  // 0 means 0.5
    float bite;   // 0 means 1
    float child_side;
    float child_share;  // 0 means 0.5: they share equally
    float mark;   // the trait
    int faces, view;  // of all its eyes, in degrees: clockwise from the right in quarter turns, and how wide (0 means 360)
    bool limp;    // grab cells do not hold unless something is connected
    struct { int from, to; float weight; int output, input; } wires[4];  // ends at the first one without a weight
} Spec;

// Creatures are numbered 1, 2, 3... in the order in which they are placed
static void put(Sim *s, Spec spec) {
    static const char LETTERS[] = "LM#FS>v<^arctdmzwyhnpfelugHBCVUbx";
    static const uint8_t TYPES[] = {CELL_LEAF, CELL_MOUTH, CELL_SHELL, CELL_FAT, CELL_SPIKE, CELL_THRUSTER, CELL_THRUSTER,
                                    CELL_THRUSTER, CELL_THRUSTER, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON, CELL_NEURON,
                                    CELL_NEURON, CELL_EYE, CELL_EYE, CELL_EYESPOT, CELL_EYESPOT, CELL_GRAB, CELL_MOUTH, CELL_MOUTH,
                                    CELL_CHEMO, CELL_VANE, CELL_VANE, CELL_BLADDER, CELL_BLADDER};
    static const uint8_t SETTINGS[] = {0, 0, 0, 0, 0, 0, 1, 2, 3, NEURON_ADD, NEURON_RELU, NEURON_COS, NEURON_TAN, NEURON_DIVIDE,
                                       NEURON_MULTIPLY, NEURON_SIZE, NEURON_SWITCH, NEURON_MEMORY, NEURON_RHYTHM, NEURON_RANDOM, NEURON_PAIN,
                                       SEES_FOOD, SEES_CREATURES, 0, 3, 0, DIET_MAX, DIET_MAX / 2, 0, 0, 3, 0, 3};
    _Static_assert(sizeof LETTERS - 1 == sizeof TYPES && sizeof TYPES == sizeof SETTINGS, "one type and setting for each letter");
    BodyPlan plan = {.traits = {[TRAIT_DIVIDE_AT] = spec.divide_at ? spec.divide_at : 1, [TRAIT_PUSH] = spec.push ? spec.push : 1,
                                [TRAIT_PACE] = spec.pace ? spec.pace : 0.5f, [TRAIT_REGROW] = spec.regrow,
                                [TRAIT_SIGHT] = spec.sight ? spec.sight : 0.5f, [TRAIT_GRIP] = !spec.limp, [TRAIT_BITE] = spec.bite ? spec.bite : 1,
                                [TRAIT_CHILD_SIDE] = spec.child_side, [TRAIT_MUTATION_CHANCE] = 1, [TRAIT_MUTATION_IMPACT] = 0.2f,
                                [TRAIT_MARK] = spec.mark, [TRAIT_CHILD_SHARE] = spec.child_share ? spec.child_share : 0.5f}};
    int x = 0, y = 0;
    for (const char *c = spec.shape; *c; c++, x++) {
        if (*c == '/') {
            x = -1;
            y++;
        } else if (*c != '.') {
            int letter = (int)(strchr(LETTERS, *c) - LETTERS);
            uint8_t setting = SETTINGS[letter];
            if (TYPES[letter] == CELL_EYE) setting = (uint8_t)eye_setting(setting, spec.faces / 90, spec.view ? spec.view / EYE_STEP : EYE_WIDTHS);
            plan.cells[plan.count++] = (BodyCell){(int8_t)x, (int8_t)y, TYPES[letter], setting};
        }
    }
    Wiring wiring = {0};
    for (int i = 0; i < 4 && spec.wires[i].weight != 0; i++)
        wiring.wires[wiring.count++] = (Wire){(uint8_t)spec.wires[i].from, (uint8_t)spec.wires[i].to,
                                             (int16_t)(spec.wires[i].weight * WEIGHT_ONE), (uint8_t)spec.wires[i].output, (uint8_t)spec.wires[i].input};
    Dna dna = dna_write(&plan, &wiring);
    sim_place(s, &dna, spec.x, spec.y, ENERGY(spec.energy));
}

#define PUT(SHAPE, X, Y, ENERGY, ...) put(s, (Spec){.shape = SHAPE, .x = X, .y = Y, .energy = ENERGY, __VA_ARGS__})

// Food twice as heavy as water: where things sink, it falls 1 per second
static void feed(Sim *s, float x, float y, float energy) { sim_drop_food(s, x, y, ENERGY(energy), 2); }

// --- Looking --------------------------------------------------------------
static int find(const Sim *s, uint32_t id) {
    for (int i = 0; i < s->creature_count; i++)
        if (s->bodies[i].id == id) return i;
    return -1;
}
static bool alive(const Sim *s, uint32_t id) { return find(s, id) >= 0; }

// These return 0 for dead creatures
static const Body *body(const Sim *s, uint32_t id) {
    static const Body NOBODY = {0};
    int i = find(s, id);
    return i < 0 ? &NOBODY : &s->bodies[i];
}
static float reserve(const Sim *s, uint32_t id) { return energy_value(body(s, id)->energy); }
static float signal_of(const Sim *s, uint32_t id, int cell) {
    int i = find(s, id);
    return i < 0 ? 0 : s->signals[i].of[cell];
}
static float in_mouth(const Sim *s, uint32_t id, int cell) {
    int i = find(s, id);
    return i < 0 ? 0 : energy_value(s->cells[i].of[cell].content);
}
static float damage_of(const Sim *s, uint32_t id, int cell) {
    int i = find(s, id);
    return i < 0 ? 0 : s->cells[i].of[cell].damage;
}
static float food_energy(const Sim *s) {
    float sum = 0;
    for (int i = 0; i < s->food_count; i++) sum += energy_value(s->food[i].energy);
    return sum;
}
static bool near_to(float value, float expected, float tolerance) { return fabsf(value - expected) <= tolerance; }

// --- Energy ---------------------------------------------------------------
static void setup_light(Sim *s) {
    s->params.light = 2;
    s->params.light_depth = 30;
    s->params.upkeep = 1;
    PUT("L", 32, 6, 2);
    PUT("L", 32, 50, 2);
}
static bool check_light(const Sim *s, char *says, int size) {
    snprintf(says, size, "in the light: %s, in the dark: %s", alive(s, 1) ? "alive" : "dead", alive(s, 2) ? "alive" : "dead");
    return alive(s, 1) && !alive(s, 2);
}

static void setup_crowd(Sim *s) {
    s->params.light = 1;
    PUT("L", 13, 21, 1);
    PUT("LLL/LLL/LLL", 41, 21, 1);
}
static bool check_crowd(const Sim *s, char *says, int size) {
    float alone = reserve(s, 1) - 1, crowded = (reserve(s, 2) - 1) / 9;
    snprintf(says, size, "a leaf alone gained %.2f, each of nine together %.2f", alone, crowded);
    return alone > 1 && crowded > 0 && crowded < 0.9f * alone;
}

// The same leaf five times at the same depth: under open water, 4 below one fat cell, 4 below a layer of them, 36 below
// such a layer, and below three layers. Without fading the numbers would be 89, 80, 80 and 51 %.
static void setup_shade(Sim *s) {
    s->params.light = 1;
    s->params.shading = 1;
    s->params.shade = 0.2f;
    s->params.shade_reach = 16;
    PUT("L", 7, 41, 1);
    PUT("L", 19, 41, 1);
    PUT("F", 19, 37, 5);
    PUT("L", 31, 41, 1);
    PUT("FF", 30.5f, 37, 5);
    PUT("L", 43, 41, 1);
    PUT("FF", 42.5f, 5, 5);
    PUT("L", 55, 41, 1);
    for (int i = 0; i < 3; i++) PUT("FF", 54.5f, 29 + 4.0f * i, 5);
}
static bool check_shade(const Sim *s, char *says, int size) {
    float open = reserve(s, 1) - 1, cell = (reserve(s, 2) - 1) / open, layer = (reserve(s, 4) - 1) / open, far = (reserve(s, 6) - 1) / open;
    float three = (reserve(s, 8) - 1) / open;
    snprintf(says, size, "a leaf in the open gained %.2f; of that, under one cell %.0f %%, under a layer of cells %.0f %%, under three layers %.0f %%; under a layer far above %.0f %%",
             open, 100 * cell, 100 * layer, 100 * three, 100 * far);
    return open > 1 && near_to(cell, 0.911f, 0.02f) && near_to(layer, 0.832f, 0.02f) && near_to(three, 0.643f, 0.03f) && near_to(far, 0.958f, 0.02f);
}

// Flat world with the lamp in the middle. Three leaves are equally far from it: one in the open, one 10 behind a layer
// of fat cells, one 10 behind a wall two cells thick. Without fading the numbers would be 80 and 64 %.
static void setup_lamp_shade(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.light = 1;
    s->params.shading = 1;
    s->params.shade = 0.2f;
    s->params.shade_reach = 16;
    PUT("L", 69, 49, 1);
    PUT("L", 49, 27, 1);
    PUT("FF", 48.5f, 37.5f, 5);
    PUT("L", 27, 49, 1);
    PUT("FF/FF", 36.5f, 48.5f, 5);
}
static bool check_lamp_shade(const Sim *s, char *says, int size) {
    float open = reserve(s, 1) - 1, layer = (reserve(s, 2) - 1) / open, wall = (reserve(s, 4) - 1) / open;
    snprintf(says, size, "a leaf 21 from the lamp gained %.2f; of that, behind a layer of cells %.0f %%, behind two layers %.0f %%", open, 100 * layer, 100 * wall);
    return open > 1 && near_to(layer, 0.87f, 0.02f) && near_to(wall, 0.767f, 0.02f);
}

static void setup_mouth(Sim *s) {
    PUT("M<", 40, 63.5f, 5);
    PUT("<M", 88, 63.5f, 5);
    feed(s, 30, 63.7f, 4);
    feed(s, 78, 63.7f, 4);
}
static bool check_mouth(const Sim *s, char *says, int size) {
    float front = reserve(s, 1) + in_mouth(s, 1, 0) - 5, back = reserve(s, 2) + in_mouth(s, 2, 1) - 5;
    snprintf(says, size, "mouth in front got %.1f of 4, mouth behind %.1f", front, back);
    return front > 3.5f && back == 0 && s->food_count == 1 && s->food[0].x < 76;
}

static void setup_rivals(Sim *s) {
    PUT("M", 30, 32, 5);
    PUT("M", 31.56f, 32, 5);
    feed(s, 30.77f, 32, 4);
}
static bool check_rivals(const Sim *s, char *says, int size) {
    float closer = reserve(s, 1) + in_mouth(s, 1, 0) - 5, farther = reserve(s, 2) + in_mouth(s, 2, 0) - 5;
    snprintf(says, size, "closer mouth got %.1f of 4, the other %.1f", closer, farther);
    return closer > 3.5f && farther == 0;
}

static void setup_digestion(Sim *s) {
    PUT("M", 32, 16, 1);
    feed(s, 32.7f, 16, 4);
    PUT("M", 32, 44, 1);
    feed(s, 32.7f, 44, 8);
    feed(s, 31.3f, 44, 8);
}
static bool check_digestion(const Sim *s, char *says, int size) {
    float gained = reserve(s, 1) - 1, left = in_mouth(s, 1, 0);
    snprintf(says, size, "after 2 s: %.2f digested, %.2f still in the mouth, %.1f of 16 did not fit", gained, left, food_energy(s));
    return near_to(gained, 1.8f, 0.1f) && near_to(left, 2, 0.1f) && food_energy(s) > 4 && in_mouth(s, 2, 0) <= s->params.mouth_size;
}

static void setup_rotting(Sim *s) {
    s->params.food_half_life = 20;
    feed(s, 32, 60, 8);
}
static bool check_rotting(const Sim *s, char *says, int size) {
    snprintf(says, size, "%.2f of 8 left after one half-life", food_energy(s));
    return near_to(food_energy(s), 4, 0.05f);
}

static void setup_death(Sim *s) {
    s->params.upkeep = 1;
    s->params.wear = 0.05f;
    PUT("La", 20, 60, 1);
    PUT("F", 44, 60, 39);
}
static bool check_death(const Sim *s, char *says, int size) {
    snprintf(says, size, "starved: %s, worn out: %s, left behind: %d pieces with %.0f energy", alive(s, 1) ? "no" : "yes",
             alive(s, 2) ? "no" : "yes", s->food_count, food_energy(s));
    return s->creature_count == 0 && s->starved == 1 && s->aged == 1 && s->food_count == 3 && food_energy(s) > 48 && food_energy(s) < 51;
}

static void setup_division(Sim *s) {
    // Holds 30. The new cells cost 10 and dividing 1, so it can pay from 11 on.
    PUT("LM#", 32, 12, 30);
    PUT("LM#", 32, 32, 22);
    PUT("LM#", 32, 52, 22, .divide_at = 0.5f);
    PUT("L", 12, 32, 15);  // its one new cell costs 4, and dividing 1 as well
}
static bool check_division(const Sim *s, char *says, int size) {
    // What is gone after paying for the cells, from both halves together
    float three = 30 - 10 - 2 * reserve(s, 1), one = 15 - 4 - 2 * reserve(s, 4);
    snprintf(says, size, "full: %.1f left of 30, not full yet: %.1f of 22, half is enough: %.1f of 22; dividing used up %.1f for three cells, %.1f for one; %ld born",
             reserve(s, 1), reserve(s, 2), reserve(s, 3), three, one, s->births);
    bool copies = true;
    for (int i = 0; i < s->creature_count; i++)
        if (s->bodies[i].generation == 1 && sim_plan(s, i).count == 3) {
            BodyPlan child = sim_plan(s, i), parent = sim_plan(s, find(s, 1));
            copies &= child.count == parent.count && !memcmp(child.cells, parent.cells, sizeof child.cells);
        }
    return s->births == 3 && copies && near_to(reserve(s, 1), 9.5f, 0.01f) && reserve(s, 2) == 22 && near_to(reserve(s, 3), 5.5f, 0.01f) &&
           near_to(three, 1, 0.01f) && near_to(one, 1, 0.01f);
}

// The spike and the mouth would hurt the other one if they could
static void setup_parting(Sim *s) {
    PUT("LLL/FHF/LSL", 20, 32, 225);
    PUT("L", 48, 32, 15);
}
static bool check_parting(const Sim *s, char *says, int size) {
    float large = 0, small = 0, damage = 0;
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        for (int k = 0; k < b->cell_count; k++) damage = fmaxf(damage, s->cells[i].of[k].damage);
        if (b->parting_from) return false;
        if (b->generation == 0) continue;
        const Body *parent = body(s, b->cell_count > 1 ? 1 : 2);
        *(b->cell_count > 1 ? &large : &small) = hypotf(b->x - parent->x, b->y - parent->y);
    }
    snprintf(says, size, "parents and children are %.1f (9 cells) and %.1f (1 cell) apart, damage %.2f", large, small, damage);
    return s->births == 2 && large > 2.9f && large < 12 && small > 0.9f && small < 4 && damage == 0;
}

// Two fat cells with a full reserve divide at once. The left one gives its child a fifth of what is left, the right one four fifths.
static void setup_child_share(Sim *s) {
    PUT("F", 16, 32, 60, .child_share = 0.2f);
    PUT("F", 48, 32, 60, .child_share = 0.8f);
}
static bool check_child_share(const Sim *s, char *says, int size) {
    float share[2] = {0};
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        if (b->generation != 1) continue;
        int right = b->x > 32;
        float child = energy_value(b->energy), parent = energy_value(body(s, right ? 2 : 1)->energy);
        share[right] = child / (child + parent);
    }
    snprintf(says, size, "the children got %.0f %% and %.0f %% of what was left", 100 * share[0], 100 * share[1]);
    return s->births == 2 && fabsf(share[0] - 0.2f) < 0.03f && fabsf(share[1] - 0.8f) < 0.03f;
}

static void setup_child_side(Sim *s) {
    PUT("L", 16, 32, 15);
    PUT("L", 48, 32, 15, .child_side = 0.25f);
}
static bool check_child_side(const Sim *s, char *says, int size) {
    float x[2] = {0}, y[2] = {0};
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        if (b->generation == 0) continue;
        int right = b->x > 32;
        const Body *parent = body(s, right ? 2 : 1);
        x[right] = b->x - parent->x;
        y[right] = b->y - parent->y;
    }
    snprintf(says, size, "left: child %.1f to the right and %.1f down, right: %.1f and %.1f", x[0], y[0], x[1], y[1]);
    return s->births == 2 && x[0] > 0.9f && fabsf(y[0]) < 0.2f && y[1] > 0.9f && fabsf(x[1]) < 0.2f;
}

// Both are packed in: the left one by food, the right one by creatures that cannot divide themselves
static void setup_crowded_birth(Sim *s) {
    PUT("L", 16, 32, 15);
    PUT("L", 48, 32, 15);
    for (int y = -3; y <= 3; y++)
        for (int x = -3; x <= 3; x++)
            if (x || y) feed(s, 16 + 0.8f * x, 32 + 0.8f * y, 1);
    for (int y = -2; y <= 2; y++)
        for (int x = -2; x <= 2; x++)
            if (x || y) PUT("L", 48.0f + x, 32.0f + y, 8);
}
static bool check_crowded_birth(const Sim *s, char *says, int size) {
    bool in_food = false, in_crowd = false;
    float closest = 9;
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        if (b->generation) *(b->x < 32 ? &in_food : &in_crowd) = true;
        for (int j = 0; j < i; j++) closest = fminf(closest, hypotf(b->x - s->bodies[j].x, b->y - s->bodies[j].y));
    }
    snprintf(says, size, "born in food: %s, in a crowd: %s; the closest two are %.2f apart", in_food ? "yes" : "no", in_crowd ? "yes" : "no", closest);
    return s->births == 2 && in_food && in_crowd && closest > 0.8f;
}

// A single cell must be able to have larger children, or evolution gets stuck at one cell
static void setup_growing(Sim *s) {
    s->params.mutation_chance = 1;
    for (int i = 0; i < 36; i++) PUT("L", 6 + (i % 6) * 10.0f, 6 + (i / 6) * 10.0f, 15);
}
static bool check_growing(const Sim *s, char *says, int size) {
    int one = 0, more = 0;
    for (int i = 0; i < s->creature_count; i++) {
        int normal = 0;
        for (int k = 0; k < s->bodies[i].cell_count; k++) normal += s->cells[i].of[k].type != CELL_SHELL;
        if (s->bodies[i].generation == 1) *(normal > 1 ? &more : &one) += 1;
    }
    snprintf(says, size, "36 single leaves had %d children with one normal cell and %d with more", one, more);
    return one > 0 && more >= 3;
}

// Thrusters take connections, so whatever a new cell is, it can be connected to the one it grew from
static void setup_wired_in(Sim *s) {
    s->params.mutation_chance = 1;
    s->params.thrust = 0;  // or they swim into each other
    for (int i = 0; i < 400; i++) PUT(">", 4 + (i % 20) * 8.0f, 4 + (i / 20) * 8.0f, 15);
}
static bool check_wired_in(const Sim *s, char *says, int size) {
    int larger = 0, wired = 0;
    for (int i = 0; i < s->creature_count; i++) {
        if (s->bodies[i].generation != 1 || s->bodies[i].cell_count < 2) continue;
        larger++;
        wired += s->wirings[i].count > 0;
    }
    snprintf(says, size, "of %d children that grew a new cell, %d came with a connection", larger, wired);
    return larger >= 20 && wired * 6 >= larger;
}

// The water above the first vent is normal, above the second empty, above the third it has three times the energy
static void setup_new_life(Sim *s) {
    s->params.new_life = 10;
    s->params.new_life_cells = 3;
    s->params.heat_boost = 20;
    s->params.heat_reach = 32;
    s->params.water_spread = 0;
    s->params.thrust = 0;  // or they swim elsewhere
    for (int i = 0; i < s->water_w * s->water_h; i++) s->water[i] *= (int[]){1, 0, 3}[(i % s->water_w) * 3 / s->water_w];
}
static bool check_new_life(const Sim *s, char *says, int size) {
    int arisen[3] = {0}, warm = 0, cold = 0, types = 0, sizes[4] = {0}, wired = 0;
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        if (b->generation > 0) continue;
        arisen[(int)(b->x / WATER_TILE) * 3 / s->water_w]++;
        *(b->y > s->height / 2 ? &warm : &cold) += 1;
        sizes[s->bodies[i].cell_count < 4 ? s->bodies[i].cell_count : 0]++;
        wired += s->wirings[i].count > 0;
        types |= 1 << s->cells[i].of[0].type;
    }
    snprintf(says, size, "%d in normal water, %d in empty, %d with three times the energy; %d in the warm half below, %d in the cold half above; %d, %d and %d with 1, 2 and 3 cells, %d with connections", arisen[0], arisen[1], arisen[2], warm, cold, sizes[1],
             sizes[2], sizes[3], wired);
    return arisen[0] > 8 && arisen[1] <= 2 && arisen[2] > 1.5f * arisen[0] && cold > 5 && warm > 1.8f * cold && !sizes[0] && sizes[1] && sizes[2] && sizes[3] && wired && (types & (types - 1));
}

// With the option, everything that arises is the basic creature: a thruster, an eye and a mouth, the eye turning the thruster
static void setup_basic(Sim *s) {
    s->params.new_life = 20;
    s->params.new_life_basic = 1;
    sim_spawn_random(s, 5);
}
static bool check_basic(const Sim *s, char *says, int size) {
    int basic = 0, other = 0;
    for (int i = 0; i < s->creature_count; i++) {
        if (s->bodies[i].generation > 0) continue;
        const Cell *c = s->cells[i].of;
        const Wire *w = s->wirings[i].wires;
        bool same = s->bodies[i].cell_count == 3 && c[0].type == CELL_THRUSTER && c[1].type == CELL_EYE && eye_sees(c[1].setting) == SEES_FOOD &&
                    c[2].type == CELL_MOUTH && c[2].setting == 0 && s->wirings[i].count == 1 && w[0].from == 1 && w[0].to == 0 &&
                    w[0].weight < 0 && w[0].output == OUTPUT_ANGLE && w[0].input == INPUT_TURN;
        *(same ? &basic : &other) += 1;
    }
    snprintf(says, size, "%d arose or were placed as the basic creature, %d as something else", basic, other);
    return basic > 10 && other == 0;
}

// Enough water for about a hundred newcomers in this time, but the limit is 25. Nobody divides or dies.
static void setup_newcomer_limit(Sim *s) {
    s->params.new_life = 100;
    s->params.new_life_until = 25;
    s->params.thrust = 0;
    s->params.locked |= 1u << TRAIT_DIVIDE_AT;  // a full reserve, which none of them reaches without light
    s->params.locked_traits[TRAIT_DIVIDE_AT] = 1;
}
static bool check_newcomer_limit(const Sim *s, char *says, int size) {
    snprintf(says, size, "%ld arose, %d creatures now, limit 25", s->arisen, s->creature_count);
    return s->arisen == 25 && s->creature_count == 25;
}

// Only leaves and thrusters, of 2 to 4 cells, without any connection
static void setup_newcomer_kinds(Sim *s) {
    s->params.new_life = 100;
    s->params.new_life_min_cells = 2;
    s->params.new_life_cells = 4;
    s->params.new_life_wiring = 0;
    s->params.new_life_types = 1u << CELL_LEAF | 1u << CELL_THRUSTER;
    s->params.thrust = 0;
}
static bool check_newcomer_kinds(const Sim *s, char *says, int size) {
    int sizes[MAX_BODY_CELLS + 1] = {0}, wired = 0, others = 0, leaves = 0, thrusters = 0;
    for (int i = 0; i < s->creature_count; i++) {
        sizes[s->bodies[i].cell_count]++;
        wired += s->wirings[i].count > 0;
        for (int k = 0; k < s->bodies[i].cell_count; k++) {
            int type = s->cells[i].of[k].type;
            leaves += type == CELL_LEAF;
            thrusters += type == CELL_THRUSTER;
            others += type != CELL_LEAF && type != CELL_THRUSTER;
        }
    }
    int outside = s->creature_count - sizes[2] - sizes[3] - sizes[4];
    snprintf(says, size, "%d arose: %d, %d and %d with 2, 3 and 4 cells, %d of another size; %d leaves, %d thrusters, %d other cells; %d with connections",
             s->creature_count, sizes[2], sizes[3], sizes[4], outside, leaves, thrusters, others, wired);
    return s->creature_count > 30 && sizes[2] && sizes[3] && sizes[4] && !outside && leaves && thrusters && !others && !wired;
}

// --- Movement -------------------------------------------------------------
static void setup_weight(Sim *s) {
    PUT("a>", 8, 12, 5);
    PUT("F>", 8, 32, 5);
    PUT("#>", 8, 52, 5);
}
static bool check_weight(const Sim *s, char *says, int size) {
    float normal = body(s, 1)->x - 8, fat = body(s, 2)->x - 8, shell = body(s, 3)->x - 8;
    snprintf(says, size, "with a neuron %.0f far, with fat %.0f, with a shell %.0f", normal, fat, shell);
    return fat > normal && normal > shell + 4 && shell > 2;
}

static void setup_push(Sim *s) {
    s->params.upkeep = 1;
    PUT("a>", 8, 16, 5);
    PUT("a>", 8, 48, 5, .push = 0.5f);
}
static bool check_push(const Sim *s, char *says, int size) {
    float far = body(s, 1)->x - 8, half = body(s, 2)->x - 8, far_cost = 5 - reserve(s, 1), half_cost = 5 - reserve(s, 2);
    snprintf(says, size, "full push: %.0f far for %.2f energy, half push: %.0f far for %.2f", far, far_cost, half, half_cost);
    return near_to(half * 2, far, 2) && near_to(far_cost, 1.8f, 0.04f) && near_to(half_cost, 1.35f, 0.04f);
}

static void setup_spin(Sim *s) {
    PUT("a>", 8, 14, 5);
    PUT("a/>", 32, 42, 5);
}
static bool check_spin(const Sim *s, char *says, int size) {
    snprintf(says, size, "thruster in line: spin %.2f, beside: %.2f", body(s, 1)->spin, body(s, 2)->spin);
    return fabsf(body(s, 1)->spin) < 0.001f && fabsf(body(s, 2)->spin) > 0.5f;
}

static void setup_collision(Sim *s) {
    PUT("a>", 20, 32, 5);
    PUT("<a", 44, 32, 5);
}
static bool check_collision(const Sim *s, char *says, int size) {
    float gap = body(s, 2)->x - body(s, 1)->x - 1, middle = (body(s, 1)->x + body(s, 2)->x) / 2;
    snprintf(says, size, "the cells that meet are %.2f apart, the middle moved by %.3f", gap, middle - 32.5f);
    return gap > 0.85f && gap < 1.01f && near_to(middle, 32.5f, 0.01f);
}

static void setup_edges(Sim *s) {
    PUT("M<", 10, 63.5f, 5);
    feed(s, 60, 63.7f, 4);
    PUT("^", 32, 10, 5);
    PUT("v", 32, 54, 5);
}
static bool check_edges(const Sim *s, char *says, int size) {
    float eaten = reserve(s, 1) + in_mouth(s, 1, 0) - 5, up = body(s, 2)->y, down = s->height - body(s, 3)->y;
    snprintf(says, size, "eaten across the side: %.1f of 4; %.2f from the surface, %.2f from the floor", eaten, up, down);
    return eaten > 3.5f && up > 0.35f && up < 1 && down > 0.35f && down < 1;
}

static void setup_flow(Sim *s) {
    s->params.flow = 2;
    s->params.sink = 1;
    for (int i = 0; i < s->params.vent_count; i++) s->params.vent_x[i] = 48;
    feed(s, 48, 85, 4);
    PUT("aa", 49, 78, 5);
    feed(s, 4, 40, 4);
}
static bool check_flow(const Sim *s, char *says, int size) {
    float above = s->food[0].y, creature = body(s, 1)->y, aside = s->food[1].y;
    snprintf(says, size, "food above the vent: from 85 to %.0f, creature: from 78 to %.0f, food aside: from 40 to %.0f", above, creature, aside);
    return above < 75 && creature < 68 && aside > 45;
}

static void setup_sinking(Sim *s) {
    s->params.sink = 1;
    feed(s, 56, 10, 4);
    PUT("aa", 8, 10, 5);
    PUT("Ma", 24, 10, 5);
    PUT("#a", 40, 10, 5);
    PUT("FF", 8, 40, 5);
}
static bool check_sinking(const Sim *s, char *says, int size) {
    float normal = body(s, 1)->y - 10, mouth = body(s, 2)->y - 10, shell = body(s, 3)->y - 10, food = s->food[0].y - 10, fat = 40 - body(s, 4)->y;
    snprintf(says, size, "sank by: two neurons %.1f, with a mouth %.1f, with a shell %.1f, food %.1f; two fat cells rose by %.1f", normal, mouth, shell, food, fat);
    return near_to(normal, 2, 0.3f) && near_to(mouth, 6, 0.5f) && near_to(shell, 20, 1) && near_to(food, 20, 1) && near_to(fat, 2, 0.3f);
}

// The same body three times. One lives, one breaks all at once, one only loses its shell.
static void setup_remains(Sim *s) {
    s->params.sink = 1;
    PUT("LM#F", 8, 20, 20);
    PUT("LM#F", 28, 20, 20);
    PUT("F#", 48, 20, 20);
    for (int k = 0; k < 4; k++) s->cells[1].of[k].damage = 5;
    s->cells[2].of[1].damage = 5;
}
// How far the piece of food in this column sank, or -99 if there is none
static float sank_at(const Sim *s, float x) {
    for (int i = 0; i < s->food_count; i++)
        if (fabsf(s->food[i].x - x) < 0.3f) return s->food[i].y - 20;
    return -99;
}
static bool check_remains(const Sim *s, char *says, int size) {
    float leaf = sank_at(s, 28), mouth = sank_at(s, 29), shell = sank_at(s, 30), fat = -sank_at(s, 31), whole = body(s, 1)->y - 20;
    float shed = sank_at(s, 49), lighter = 20 - body(s, 3)->y;
    snprintf(says, size, "what is left sank by: leaf %.1f, mouth %.1f, shell %.1f, fat rose %.1f; the same body alive sank %.1f; a shell that broke off sank %.1f, the fat it left rose %.1f",
             leaf, mouth, shell, fat, whole, shed, lighter);
    // Until they break, in the first second, the bodies sink as one. That is why the fat rose a little less than the leaf sank.
    return s->food_count == 5 && near_to(leaf, 2, 0.4f) && near_to(mouth, 9.6f, 0.8f) && near_to(shell, 38, 2) && near_to(fat, 1.6f, 0.4f) &&
           near_to(whole, 12, 1) && near_to(shed, 38, 2) && lighter > 0.5f && body(s, 3)->cell_count == 1;
}

// Two patches of food on the floor, a mouth above one and a leaf above the other. The last mouth finds nothing.
static void setup_seabed(Sim *s) {
    s->params.sink = s->params.upkeep = 1;
    for (int i = 0; i < 24; i++) {
        feed(s, 12 + (i % 12) * 0.7f, 62.9f + (i / 12) * 0.7f, 4);
        feed(s, 44 + (i % 12) * 0.7f, 62.9f + (i / 12) * 0.7f, 4);
    }
    PUT("M", 16, 44, 7.5f, .divide_at = 0.75f);
    PUT("L", 48, 44, 7.5f, .divide_at = 0.75f);
    PUT("M", 32, 44, 7.5f, .divide_at = 0.75f);
}
static bool check_seabed(const Sim *s, char *says, int size) {
    int mouths = 0;
    for (int i = 0; i < s->creature_count; i++) mouths += s->cells[i].of[0].type == CELL_MOUTH && s->bodies[i].x < 28;
    float hungry = 7.5f - reserve(s, 3), leaf = 7.5f - reserve(s, 2);
    snprintf(says, size, "one mouth became %d; without food a mouth used %.1f energy, a leaf %.1f", mouths, hungry, leaf);
    return mouths >= 4 && near_to(body(s, 2)->y, 53, 1) && body(s, 3)->y > 63 && hungry < leaf / 3;
}

static void setup_pile(Sim *s) {
    s->params.sink = 1;
    for (int i = 0; i < 240; i++) feed(s, 29 + (i % 8) * 0.75f + (i / 8 % 3) * 0.1f, 10 + (i / 8) * 0.9f, 4);
}
static bool check_pile(const Sim *s, char *says, int size) {
    float closest = 9, top = 99, fastest = 0;
    for (int i = 0; i < s->food_count; i++) {
        const Food *a = &s->food[i];
        top = fminf(top, a->y);
        fastest = fmaxf(fastest, hypotf(a->vx, a->vy));
        for (int k = 0; k < i; k++) closest = fminf(closest, hypotf(a->x - s->food[k].x, a->y - s->food[k].y));
    }
    snprintf(says, size, "pile %.1f high, closest pieces %.2f apart (0.6 wide), fastest %.2f", s->height - top, closest, fastest);
    return s->food_count == 240 && s->height - top > 1 && closest > 0.35f && fastest < 0.2f;
}

// --- Signals --------------------------------------------------------------
static void setup_wires(Sim *s) {
    s->params.light = 2;
    s->params.light_depth = 30;
    PUT("L>", 10, 6, 5, .wires = {{0, 1, 1}});
    PUT("L>", 50, 6, 5, .wires = {{0, 1, -1}});
    PUT("L>", 32, 50, 5, .wires = {{0, 1, 1}});
}
static bool check_wires(const Sim *s, char *says, int size) {
    float plus = body(s, 1)->x - 10.5f, minus = body(s, 2)->x - 50.5f, dark = body(s, 3)->x - 32.5f;
    snprintf(says, size, "weight +1: moved %+.1f, weight -1: %+.1f, in the dark: %+.1f", plus, minus, dark);
    return plus > 3 && minus < -3 && dark == 0;
}

static void setup_senses(Sim *s) {
    s->params.light = 1;
    s->params.light_depth = 32;
    PUT("La", 10, 16, 5, .wires = {{0, 1, 1}});                // light 0.5 here
    PUT("Ma", 40, 44, 5, .wires = {{0, 1, 1}});
    feed(s, 39.3f, 44, 6);
    PUT("Fa", 10, 44, 45, .wires = {{0, 1, 1}});               // holds 75
    PUT("S>a", 40, 22, 5, .push = 0.5f, .wires = {{1, 2, 1}});  // moves away from everything
}
static bool check_senses(const Sim *s, char *says, int size) {
    float leaf = signal_of(s, 1, 0), mouth = signal_of(s, 2, 0), fat = signal_of(s, 3, 0), thruster = signal_of(s, 4, 1);
    snprintf(says, size, "leaf at light 0.5: %.2f, mouth with 5 of 10: %.2f, fat with 45 of 75: %.2f, thruster at half: %.2f", leaf, mouth, fat, thruster);
    return near_to(leaf, 0.333f, 0.01f) && near_to(mouth, 0.5f, 0.02f) && near_to(fat, 0.6f, 0.01f) && near_to(thruster, 0.5f, 0.01f);
}

// Fat that is half full gives each neuron the input 0.5
static void setup_neurons(Sim *s) {
    PUT("Fa", 8, 12, 37.5f, .wires = {{0, 1, 1}});
    PUT("Fr", 24, 12, 37.5f, .wires = {{0, 1, 1}});
    PUT("Fr", 40, 12, 37.5f, .wires = {{0, 1, -1}});
    PUT("Fc", 8, 36, 37.5f, .wires = {{0, 1, 1}});
    PUT("Ft", 24, 36, 37.5f, .wires = {{0, 1, 1}});
    PUT("FdF", 40, 36, 67.5f, .wires = {{0, 1, 0.5f}, {2, 1, -0.5f}});
    PUT("FmF", 8, 52, 67.5f, .wires = {{0, 1, 0.5f}, {2, 1, -0.5f}});
    PUT("Fz", 24, 52, 37.5f, .wires = {{0, 1, -1}});
    PUT("Fw", 40, 52, 37.5f, .wires = {{0, 1, 1}});
    PUT("Fw", 54, 52, 37.5f, .wires = {{0, 1, -1}});
}
static bool check_neurons(const Sim *s, char *says, int size) {
    static const float EXPECTED[10] = {0.5f, 0.5f, 0, 0, 1, -1, -0.25f, 0.5f, 1, 0};
    float v[10];
    bool ok = true;
    for (int i = 0; i < 10; i++) ok &= near_to(v[i] = signal_of(s, i + 1, 1), EXPECTED[i], 0.01f);
    snprintf(says, size, "add %.2f, ReLU %.2f, ReLU of -0.5: %.2f, cos %.2f, tan %.2f, 0.25 divided by -0.25: %.2f, 0.5 times -0.5: %.2f, size of -0.5: %.2f, switch %.0f, of -0.5: %.0f",
             v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]);
    return ok;
}

// Looked at after one second, a quarter of the neuron time
static void setup_neuron_time(Sim *s) {
    s->params.neuron_time = 4;
    PUT("Fy", 8, 12, 37.5f, .wires = {{0, 1, 1}});
    PUT("ah", 24, 12, 5, .wires = {{1, 0, 1}});
    PUT("Fh", 40, 12, 37.5f, .wires = {{0, 1, 1}});
    for (int i = 0; i < 3; i++) PUT("an", 8 + 16.0f * i, 36, 5, .wires = {{1, 0, 1}});
}
static bool check_neuron_time(const Sim *s, char *says, int size) {
    float v[6];
    for (int i = 0; i < 6; i++) v[i] = signal_of(s, i + 1, 1);
    snprintf(says, size, "memory of 0.5: %.2f so far, rhythm %.2f, shifted by an input of 0.5: %.2f, random %.2f, %.2f and %.2f", v[0], v[1], v[2], v[3], v[4], v[5]);
    return near_to(v[0], 0.11f, 0.01f) && v[1] > 0.95f && near_to(v[2], 0, 0.15f) && fabsf(v[3] - v[4]) > 0.01f && fabsf(v[4] - v[5]) > 0.01f;
}

// --- Vision ---------------------------------------------------------------
// They look all around, so they reach 8.5 far
static void setup_vision(Sim *s) {
    PUT("fa", 20, 20, 5, .wires = {{0, 1, 1}});
    feed(s, 20, 14, 4);  // above, 6 away
    PUT("fa", 60, 20, 5, .wires = {{0, 1, 1}});
    feed(s, 66, 20, 4);  // on the other side of its own neuron
    PUT("ea", 20, 60, 5, .wires = {{0, 1, 1}});
    feed(s, 20, 54, 4);  // not a creature
    PUT("F", 20, 65, 5);
    PUT("fa", 60, 60, 5, .wires = {{0, 1, 1}});
    for (int i = 0; i < 3; i++) feed(s, 54, 59.0f + i, 4);
}
static bool check_vision(const Sim *s, char *says, int size) {
    const Signals *above = &s->signals[find(s, 1)], *through = &s->signals[find(s, 2)], *creature = &s->signals[find(s, 3)], *three = &s->signals[find(s, 5)];
    snprintf(says, size, "food above: %.2f, near %.2f, angle %.2f; through its body: %.2f, angle %.2f; creature: %.2f, near %.2f, angle %.2f; three pieces: %.2f",
             above->of[0], above->nearness[0], above->angle[0], through->of[0], through->angle[0], creature->of[0], creature->nearness[0], creature->angle[0], three->of[0]);
    return near_to(above->of[0], 0.25f, 0.01f) && near_to(above->nearness[0], 1 - 6 / 8.5f, 0.02f) && near_to(above->angle[0], -0.5f, 0.02f) &&
           near_to(through->of[0], 0.25f, 0.01f) && near_to(through->angle[0], 0, 0.02f) && near_to(creature->of[0], 0.25f, 0.01f) && near_to(creature->nearness[0], 1 - 5 / 8.5f, 0.02f) &&
           near_to(creature->angle[0], 0.5f, 0.02f) && near_to(three->of[0], 0.5f, 0.01f);
}

// One creature with an eye of each type and an eyespot around a neuron
static void setup_mixed(Sim *s) {
    s->params.light = 1;
    s->params.light_depth = 64;
    PUT("f/ae/l", 32, 30, 10, .wires = {{0, 1, 1}, {2, 1, 1}, {3, 1, 1}});
    feed(s, 30, 24, 4);
    PUT("F", 38, 32, 5);
    PUT("F", 38, 30, 5);
}
static bool check_mixed(const Sim *s, char *says, int size) {
    float food = signal_of(s, 1, 0), creatures = signal_of(s, 1, 2), light = signal_of(s, 1, 3);
    snprintf(says, size, "one creature senses food: %.2f (1 piece), creatures: %.2f (2 cells), light: %.2f", food, creatures, light);
    return near_to(food, 0.25f, 0.01f) && near_to(creatures, 0.4f, 0.01f) && near_to(light, 0.33f, 0.01f);
}

// All around, and 45 degrees wide straight down
static void setup_narrow(Sim *s) {
    s->params.upkeep = 1;
    PUT("fa", 72, 14, 20, .wires = {{0, 1, 1}});
    feed(s, 72, 34, 4);  // too far
    feed(s, 66, 14, 4);
    PUT("fa", 72, 60, 20, .faces = 90, .view = 45, .wires = {{0, 1, 1}});
    feed(s, 72, 80, 4);  // 20 away
    feed(s, 66, 60, 4);  // near, but beside the view
    feed(s, 66, 66, 4);
}
static bool check_narrow(const Sim *s, char *says, int size) {
    View wide = sim_view(s, find(s, 1), 0), narrow = sim_view(s, find(s, 2), 0);
    float near_cost = 20 - reserve(s, 1), far_cost = 20 - reserve(s, 2), near_seen = signal_of(s, 1, 0), far_seen = signal_of(s, 2, 0);
    snprintf(says, size, "%.0f degrees reach %.1f, %.0f degrees reach %.1f and see only the food 20 away: %.2f and %.2f, for the same cost: %.2f and %.2f",
             114.6f * wide.half_width, wide.range, 114.6f * narrow.half_width, narrow.range, near_seen, far_seen, near_cost, far_cost);
    return near_to(wide.range, 8.5f, 0.1f) && near_to(narrow.range, 24, 0.1f) && near_to(near_seen, 0.25f, 0.01f) && near_to(far_seen, 0.25f, 0.01f) &&
           near_to(s->signals[find(s, 2)].angle[0], 0, 0.03f) && near_to(near_cost, far_cost, 0.01f);
}

static void setup_watching(Sim *s) {
    PUT("f<", 50, 20, 5, .wires = {{0, 1, 1, OUTPUT_NEAR}});
    feed(s, 43, 20, 4);
    PUT("f<", 50, 50, 5, .wires = {{0, 1, 1, OUTPUT_NEAR}});
}
static bool check_watching(const Sim *s, char *says, int size) {
    float moved = 50.5f - body(s, 1)->x, idle = 50.5f - body(s, 2)->x;
    snprintf(says, size, "with food in sight moved %.1f, without %.1f", moved, idle);
    return moved > 2 && idle == 0;
}

static void setup_eyespot(Sim *s) {
    s->params.light = 1;
    s->params.light_depth = 41;
    PUT("la", 10, 20, 5, .wires = {{0, 1, 1}});
    PUT("ua", 30, 20, 5, .wires = {{0, 1, 1}});
    PUT("La/al/aa", 50, 19, 5, .wires = {{0, 1, 1}});  // has cells around it
    PUT("la", 10, 56, 5, .wires = {{0, 1, 1}});
}
static bool check_eyespot(const Sim *s, char *says, int size) {
    const Signals *right = &s->signals[find(s, 1)], *up = &s->signals[find(s, 2)], *inside = &s->signals[find(s, 3)], *dark = &s->signals[find(s, 4)];
    snprintf(says, size, "facing right: light %.2f at angle %.2f, facing up: %.2f, covered by cells: %.2f, in the dark: %.2f at %.2f", right->of[0], right->angle[0],
             up->angle[0], inside->angle[3], dark->of[0], dark->angle[0]);
    return near_to(right->of[0], 0.33f, 0.01f) && near_to(right->angle[0], -0.5f, 0.01f) && near_to(up->angle[0], 0, 0.01f) &&
           near_to(inside->angle[3], -0.5f, 0.01f) && dark->of[0] == 0 && dark->angle[0] == 0;
}

// A heat spot on the left, no light anywhere. The same chemo cell in it and far from it, and a leaf in it.
static void setup_chemo(Sim *s) {
    s->params.heat_spot_count = 1;
    s->params.heat_spots[0] = (HeatSpot){.x = 16, .y = 32, .radius = 16, .strength = 1};
    PUT("Ca", 16, 32, 1, .wires = {{0, 1, 1}});
    PUT("C", 48, 32, 1);
    PUT("L", 16, 38, 1);
}
static bool check_chemo(const Sim *s, char *says, int size) {
    float warm = reserve(s, 1) - 1, cold = reserve(s, 2) - 1, leaf = reserve(s, 3) - 1, felt = signal_of(s, 1, 0);
    snprintf(says, size, "a chemo cell gained %.2f in the warm water and reports %.2f, %.2f in cold water; a leaf in the warm dark %.2f", warm, felt, cold, leaf);
    return warm > 2 && felt > 0.3f && felt <= 0.5f && cold == 0 && leaf == 0;
}

// Still water, apart from a current at the bottom. Two swim to the right with a vane in front, facing right or up.
static void setup_vane(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    PUT(">Va", 10, 12, 20, .wires = {{1, 2, 1}});
    PUT(">Ua", 10, 36, 20, .wires = {{1, 2, 1}});
    PUT("Va", 10, 60, 5, .wires = {{0, 1, 1}});
    sim_add_current(s, 4, 84, 92, 84, 8, 4);
    PUT("Va", 20, 84, 5, .wires = {{0, 1, 1}});
}
static bool check_vane(const Sim *s, char *says, int size) {
    const Signals *ahead = &s->signals[find(s, 1)], *up = &s->signals[find(s, 2)], *still = &s->signals[find(s, 3)], *drift = &s->signals[find(s, 4)];
    snprintf(says, size, "swimming, facing ahead: flow %.2f from angle %.2f; facing up: %.2f from %.2f; in still water: %.3f at %.2f; drifting in a current: %.2f",
             ahead->of[1], ahead->angle[1], up->of[1], up->angle[1], still->of[0], still->angle[0], drift->of[0]);
    return ahead->of[1] > 0.6f && near_to(ahead->angle[1], 0, 0.05f) && near_to(up->of[1], ahead->of[1], 0.02f) && near_to(up->angle[1], 0.5f, 0.05f) &&
           still->of[0] < 0.01f && drift->of[0] < 0.15f;  // the current below makes the water above flow back a little
}

// Things sink here. Empty, full, no bladder, and full by its DNA but emptied by an input.
static void setup_bladder(Sim *s) {
    s->params.sink = 1;
    PUT("ab", 12, 32, 5);
    PUT("ax", 28, 32, 5);
    PUT("aa", 44, 32, 5);
    PUT("cx", 56, 32, 5, .wires = {{0, 1, -1}});
}
static bool check_bladder(const Sim *s, char *says, int size) {
    float empty = 32 - body(s, 1)->y, full = body(s, 2)->y - 32, none = body(s, 3)->y - 32, emptied = 32 - body(s, 4)->y;
    snprintf(says, size, "with an empty bladder rose %.1f, with a full one sank %.1f, without one sank %.1f; a full one emptied by its input rose %.1f",
             empty, full, none, emptied);
    // In still water the speeds would be 0.45, 0.55 and 0.1; it takes a moment to reach them
    return near_to(empty, 4.2f, 0.4f) && near_to(full, 5.1f, 0.4f) && near_to(none, 0.95f, 0.15f) && near_to(emptied, empty, 0.1f);
}

// Each eye sees one creature: with the same mark, half the kin range away, far away, and none
static void setup_kin(Sim *s) {
    static const float OTHER[3] = {0.5f, 0.55f, 0.9f};
    for (int i = 0; i < 3; i++) {
        PUT("ea", 12 + 32.0f * i, 16, 5, .mark = 0.5f, .wires = {{0, 1, 1, OUTPUT_KIN}});
        PUT("F", 18 + 32.0f * i, 16, 5, .mark = OTHER[i]);
    }
    PUT("ea", 12, 48, 5, .mark = 0.5f, .wires = {{0, 1, 1, OUTPUT_KIN}});
}
static bool check_kin(const Sim *s, char *says, int size) {
    float same = s->signals[find(s, 1)].kin[0], close = s->signals[find(s, 3)].kin[0], far = s->signals[find(s, 5)].kin[0], nobody = s->signals[find(s, 7)].kin[0];
    snprintf(says, size, "alike: with the same mark %.2f, half the kin range apart %.2f, far apart %.2f, nobody in sight %.2f", same, close, far, nobody);
    return near_to(same, 1, 0.01f) && near_to(close, 0.5f, 0.02f) && far == 0 && nobody == 0;
}

// The same body whole, with a half broken leaf, with a shell at a fifth, and half broken again with the input -1
static void setup_pain(Sim *s) {
    PUT("Lpa", 8, 12, 5, .wires = {{1, 2, 1}});
    PUT("Lpa", 8, 26, 5, .wires = {{1, 2, 1}});
    PUT("#pa", 8, 40, 5, .wires = {{1, 2, 1}});
    PUT("Lpa/.c", 8, 52, 5, .wires = {{1, 2, 1}, {3, 1, -1}});
    s->cells[1].of[0].damage = 0.5f;
    s->cells[2].of[0].damage = 1;
    s->cells[3].of[0].damage = 0.5f;
}
static bool check_pain(const Sim *s, char *says, int size) {
    float whole = signal_of(s, 1, 1), half = signal_of(s, 2, 1), shell = signal_of(s, 3, 1), turned = signal_of(s, 4, 1);
    snprintf(says, size, "pain of a whole body %.2f, with a half broken leaf %.2f, with a shell at a fifth %.2f; with the input -1: %.2f", whole, half, shell, turned);
    return whole == 0 && near_to(half, 0.5f, 0.01f) && near_to(shell, 0.2f, 0.01f) && near_to(turned, -0.5f, 0.01f);
}

// The light fades as slowly as in the normal world. The rear thruster turns the nose, where the eyespot is.
static void setup_steering(Sim *s) {
    s->params.light_depth = 220;
    s->params.light = 1;
    PUT("v>l", 12, 48, 20, .wires = {{2, 0, -1, OUTPUT_ANGLE}});
    PUT("v>l", 44, 48, 20, .wires = {{2, 0, 1, OUTPUT_ANGLE}});
    PUT(".>l", 76, 48, 20);
}
static bool check_steering(const Sim *s, char *says, int size) {
    float up = 48 - body(s, 1)->y, down = body(s, 2)->y - 48, straight = fabsf(48 - body(s, 3)->y);
    snprintf(says, size, "towards the light: %.0f up, away from it: %.0f down, without steering: %.1f", up, down, straight);
    return up > 18 && down > 18 && straight < 1;
}

// Eye and thruster face the same way, so one connection points the thruster at what the eye sees
static void setup_turning(Sim *s) {
    s->params.light_depth = 220;
    s->params.light = 1;
    PUT(">l", 12, 48, 20, .wires = {{1, 0, 1, OUTPUT_ANGLE, INPUT_TURN}});
    PUT(">l", 36, 48, 20, .wires = {{1, 0, 1, OUTPUT_ANGLE}});  // to the other input: only sets how hard it pushes
    PUT(">f", 70, 22, 20, .push = 0.3f, .wires = {{1, 0, 1, OUTPUT_ANGLE, INPUT_TURN}});
    feed(s, 70, 29, 4);
    PUT(">f", 70, 66, 20, .push = 0.3f);
    feed(s, 70, 73, 4);
}
static bool check_turning(const Sim *s, char *says, int size) {
    float up = 48 - body(s, 1)->y, other = 48 - body(s, 2)->y, turn = s->signals[find(s, 1)].angle[0];
    float reached = hypotf(body(s, 3)->x - s->food[0].x, body(s, 3)->y - s->food[0].y), missed = hypotf(body(s, 4)->x - s->food[1].x, body(s, 4)->y - s->food[1].y);
    snprintf(says, size, "towards the light %.0f, turned by %.2f, without turning %.0f; food beside it is %.1f away, without turning %.1f", up, turn, other, reached, missed);
    return up > 18 && fabsf(other) < 12 && s->food_count == 2 && reached < 4 && missed > 8;
}

// Mouth in front, an eye that looks through it, and a thruster at the back that works like an outboard motor:
// it turns the opposite way, so the mouth swings to the food
static void setup_following(Sim *s) {
    for (int i = 0; i < 2; i++) {
        float y = 24 + 48.0f * i;
        PUT(">fM", 12, y, 20, .view = 90, .wires = {{1, 0, i ? 0.0f : -1.0f, OUTPUT_ANGLE, INPUT_TURN}});
        feed(s, 23, y + 6, 4);
        feed(s, 34, y + 8, 4);
        feed(s, 46, y + 3, 4);
    }
}
static bool check_following(const Sim *s, char *says, int size) {
    float steered = reserve(s, 1) + in_mouth(s, 1, 2) - 20, straight = reserve(s, 2) + in_mouth(s, 2, 2) - 20;
    snprintf(says, size, "ate %.1f of 12 while steering by its eye, %.1f while swimming straight", steered, straight);
    return steered > 7 && straight < 1;
}

// Each swims to the light that is brighter where it is
static void setup_lights(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.light = 1;
    s->params.light_depth = 60;
    s->params.light_count = 2;
    s->params.lights[0] = (Light){.x = 20, .y = 48, .strength = 1, .reach = 1};
    s->params.lights[1] = (Light){.x = 76, .y = 48, .strength = 0.5f, .reach = 1};
    PUT(">l", 38, 60, 20, .push = 0.3f, .wires = {{1, 0, 1, OUTPUT_ANGLE, INPUT_TURN}});
    PUT(">l", 66, 60, 20, .push = 0.3f, .wires = {{1, 0, 1, OUTPUT_ANGLE, INPUT_TURN}});
    PUT("L", 20, 36, 1);
    PUT("L", 76, 36, 1);
}
static bool check_lights(const Sim *s, char *says, int size) {
    float first = hypotf(body(s, 1)->x - 20, body(s, 1)->y - 48), second = hypotf(body(s, 2)->x - 76, body(s, 2)->y - 48);
    float strong = reserve(s, 3) - 1, weak = reserve(s, 4) - 1;
    snprintf(says, size, "%.0f away from the left light, %.0f from the right; leaves gained %.2f at the strong light, %.2f at the weak one", first, second, strong, weak);
    return first < 10 && second < 10 && strong > 1.2f * weak && weak > 0.2f;
}

// The same steering as above, from three sides
static void setup_flat(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.light = 1;
    PUT("v>l", 80, 20, 20, .wires = {{2, 0, -1, OUTPUT_ANGLE}});
    PUT("v>l", 12, 24, 20, .wires = {{2, 0, -1, OUTPUT_ANGLE}});
    PUT("v>l", 48, 90, 20, .wires = {{2, 0, -1, OUTPUT_ANGLE}});
    PUT("#F", 8, 70, 5);
    feed(s, 8, 76, 4);
}
static bool check_flat(const Sim *s, char *says, int size) {
    float farthest = 0;
    for (uint32_t id = 1; id <= 3; id++) farthest = fmaxf(farthest, hypotf(body(s, id)->x - 48, body(s, id)->y - 48));
    float heavy = body(s, 4)->y - 70, food = s->food_count == 1 ? s->food[0].y - 76 : 99;
    snprintf(says, size, "at most %.0f away from the light, at first 41 to 45; a heavy body sank %.1f, food %.1f", farthest, heavy, food);
    return farthest < 15 && near_to(heavy, 0, 0.01f) && near_to(food, 0, 0.01f);
}

static void setup_whirl(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 4;
    feed(s, 48, 24, 4);
    feed(s, 48, 72, 4);
}
static bool check_whirl(const Sim *s, char *says, int size) {
    if (s->food_count != 2) return false;
    float above = s->food[0].x - 48, below = s->food[1].x - 48;
    snprintf(says, size, "food above the light moved %+.1f, below it %+.1f", above, below);
    return above > 5 && below < -5;
}

// A bar shines from a line and a ring from a circle: what lies on them gets full light, the middle of the ring less
static void setup_light_shapes(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    s->params.light = 1;
    s->params.light_depth = 20;
    s->params.light_count = 2;
    s->params.lights[0] = (Light){.x = 48, .y = 14, .strength = 1, .reach = 1, .shape = LIGHT_BAR, .size = 60};
    s->params.lights[1] = (Light){.x = 48, .y = 72, .strength = 1, .reach = 1, .shape = LIGHT_RING, .size = 16};
    PUT("L", 76, 14, 1);  // on the bar, 28 from its middle
    PUT("L", 48, 26, 1);  // 12 beside the bar
    PUT("L", 64, 72, 1);  // on the ring
    PUT("L", 48, 72, 1);  // in the middle of the ring
}
static bool check_light_shapes(const Sim *s, char *says, int size) {
    float bar = reserve(s, 1) - 1, beside = reserve(s, 2) - 1, ring = reserve(s, 3) - 1, middle = reserve(s, 4) - 1;
    snprintf(says, size, "leaves gained %.2f on the bar and %.2f beside it, %.2f on the ring and %.2f in its middle", bar, beside, ring, middle);
    return bar > 0.1f && near_to(bar, ring, 0.15f * bar) && beside > 0.25f * bar && beside < 0.6f * bar && middle > 0.05f * ring && middle < 0.35f * ring;
}

// The left whirl turns clockwise, the right one the other way
static void setup_whirls(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    sim_add_whirl(s, 28, 48, 12, 4);
    sim_add_whirl(s, 68, 48, 12, -4);
    feed(s, 28, 40, 4);
    feed(s, 68, 40, 4);
}
static bool check_whirls(const Sim *s, char *says, int size) {
    if (s->food_count != 2) return false;
    float turned[2], away[2];
    for (int i = 0; i < 2; i++) {
        float dx = s->food[i].x - (i ? 68 : 28), dy = s->food[i].y - 48;
        turned[i] = remainderf(atan2f(dy, dx) + 1.5707963f, 6.2831853f);  // clockwise on the screen is positive
        away[i] = hypotf(dx, dy);
    }
    snprintf(says, size, "food went %.0f degrees clockwise around the left whirl, %.0f the other way around the right one, now %.1f and %.1f from their middles",
             turned[0] * 57.29578f, -turned[1] * 57.29578f, away[0], away[1]);
    return turned[0] > 0.8f && turned[1] < -0.8f && fabsf(away[0] - 8) < 3 && fabsf(away[1] - 8) < 3;
}

// Four vents of different strength: the water rises above each as strongly as its vent says
static void setup_vents(Sim *s) {
    s->params.flow = 3;
    s->params.vent_count = 4;
    static const float STRENGTH[4] = {1, 0, 0.5f, 1};
    for (int i = 0; i < 4; i++) {
        s->params.vent_x[i] = 24 + 48.0f * i;
        s->params.vent_strength[i] = STRENGTH[i];
        feed(s, 24 + 48.0f * i, 76, 4);
    }
}
static bool check_vents(const Sim *s, char *says, int size) {
    if (s->food_count != 4) return false;
    float rose[4];
    for (int i = 0; i < 4; i++) rose[i] = 76 - s->food[i].y;
    snprintf(says, size, "food rose %.1f above the vent of strength 1, %.1f above 0, %.1f above 0.5 and %.1f above the fourth vent, again 1",
             rose[0], rose[1], rose[2], rose[3]);
    float half = (rose[2] - rose[1]) / (rose[0] - rose[1]);  // between the plumes the water sinks, so all are measured from the vent of strength 0
    return rose[0] > 3 && near_to(rose[3], rose[0], 0.2f * rose[0]) && rose[1] < 0 && half > 0.3f && half < 0.7f;
}

// The top and the bottom meet: a swimmer leaves at the top and comes back at the bottom, two shells touch across the
// edge, and a lamp near the top lights a leaf near the bottom
static void setup_wrap(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    sim_set_wrap(s, true);
    s->params.flow = 0;
    s->params.light = 1;
    s->params.light_depth = 20;
    s->params.lights[0] = (Light){.x = 32, .y = 2, .strength = 1, .reach = 1};
    PUT("L^L", 12, 10, 10);  // pushes through its middle, so it does not turn
    PUT("L", 48, 0.3f, 1);  // a shell alone could store no energy
    PUT("L", 48, 63.8f, 1);
    PUT("L", 32, 58, 1);  // 8 from the lamp across the edge
    PUT("L", 20, 24, 1);  // farther than it reaches
}
static bool check_wrap(const Sim *s, char *says, int size) {
    float swum = body(s, 1)->y, apart = fabsf(wrap_delta(body(s, 2)->y - body(s, 3)->y, s->height)), lit = reserve(s, 4) - 1, dark = reserve(s, 5) - 1;
    snprintf(says, size, "the swimmer is at y %.0f after starting at 10 and swimming up; two leaves that overlapped across the edge are %.2f apart; "
             "leaves gained %.2f across the edge from the lamp, %.2f far from it", swum, apart, lit, dark);
    return swum > 32 && apart > 0.9f && apart < 8 && lit > 0.1f && dark < 0.01f;
}

// The same world without random currents has a single eddy
static void setup_currents(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 4;
    s->params.currents = 1;
    for (int i = 0; i < 16; i++) feed(s, 12 + 24.0f * (i % 4), 12 + 24.0f * (i / 4), 4);
}
static bool check_currents(const Sim *s, char *says, int size) {
    int eddies = 0, w = s->water_w;
    for (int y = 1; y < s->water_h; y++)
        for (int x = 0; x < w; x++) {
            float here = s->stream[y * w + x];
            int above = 0, below = 0;
            for (int k = 0; k < 9; k++) {
                float beside = s->stream[(y + k / 3 - 1) * w + (x + k % 3 - 1 + w) % w];
                above += beside > here;
                below += beside < here;
            }
            eddies += above == 8 || below == 8;
        }
    float fastest = 0, left = 0, right = 0;
    for (int i = 0; i < s->food_count; i++) {
        const Food *f = &s->food[i];
        fastest = fmaxf(fastest, hypotf(f->vx, f->vy));
        left = fminf(left, f->vx);
        right = fmaxf(right, f->vx);
    }
    snprintf(says, size, "%d eddies; food drifts up to %.1f to the left and %.1f to the right, at most %.1f fast", eddies, -left, right, fastest);
    return eddies >= 4 && left < -0.5f && right > 0.5f && fastest < 8;
}

// Nothing flows here by itself. The third current was removed again, the fourth made twice as fast after it was drawn.
static void setup_drawn(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    sim_add_current(s, 30, 10, 76, 10, 8, 4);
    sim_add_current(s, 66, 34, 20, 34, 8, 4);
    sim_add_current(s, 66, 58, 20, 58, 8, 4);
    int changed = sim_add_current(s, 30, 82, 76, 82, 8, 4);
    s->params.streams[2] = s->params.streams[--s->params.stream_count];  // removed: the last one takes its place
    s->params.streams[changed == 3 ? 2 : changed].speed = 8;
    sim_streams_changed(s);
    for (int i = 0; i < 4; i++) feed(s, 48, 10 + 24.0f * i, 4);
}
static bool check_drawn(const Sim *s, char *says, int size) {
    if (s->food_count != 4) return false;
    float right = s->food[0].x - 48, left = s->food[1].x - 48, removed = s->food[2].x - 48, faster = s->food[3].x - 48;
    snprintf(says, size, "food moved %+.1f to the right, %+.1f to the left, %+.1f where a current was removed, %+.1f where one was made twice as fast",
             right, left, removed, faster);
    return right > 12 && right < 24 && left < -12 && left > -24 && fabsf(removed) < 1 && faster > 1.4f * right;
}

// The same current twice, longer than half the world, and the lower one swings: it turns around and back every 2
// seconds, so its food goes nowhere
static void setup_swing(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    sim_add_current(s, 16, 24, 80, 24, 8, 4);
    int k = sim_add_current(s, 16, 72, 80, 72, 8, 4);
    s->params.streams[k].swing = 2;
    sim_streams_changed(s);
    feed(s, 32, 24, 4);
    feed(s, 32, 72, 4);
}
static bool check_swing(const Sim *s, char *says, int size) {
    if (s->food_count != 2) return false;
    float steady = s->food[0].x - 32, swinging = s->food[1].x - 32;
    snprintf(says, size, "food moved %+.1f along the steady current, %+.1f along the swinging one", steady, swinging);
    return steady > 8 && fabsf(swinging) < 0.3f * steady;
}

// A heat spot on the left: newcomers arise more often there, as above warm vents
static void setup_heat_spot(Sim *s) {
    s->params.new_life = 10;
    s->params.new_life_cells = 1;
    s->params.heat_boost = 10;
    s->params.water_spread = 0;
    s->params.thrust = 0;
    s->params.heat_spot_count = 1;
    s->params.heat_spots[0] = (HeatSpot){.x = 32, .y = 32, .radius = 28, .strength = 1};
}
static bool check_heat_spot(const Sim *s, char *says, int size) {
    int near = 0, far = 0;
    for (int i = 0; i < s->creature_count; i++) *(s->bodies[i].x < s->width / 2 ? &near : &far) += 1;
    snprintf(says, size, "%d arose in the half with the heat spot, %d in the other half", near, far);
    return far > 5 && near > 1.8f * far;
}

// Two food springs, alike, in still water. The water under the right one is empty, so food forms only in the left one.
static void setup_food_spring(Sim *s) {
    s->params.flow = 0;
    s->params.water_spread = 0;
    s->params.food_springs[0] = (FoodSpring){.x = 32, .y = 32, .radius = 12, .rate = 120, .piece = 2};
    s->params.food_springs[1] = (FoodSpring){.x = 96, .y = 32, .radius = 12, .rate = 120, .piece = 2};
    s->params.food_spring_count = 2;
    for (int i = 0; i < s->water_w * s->water_h; i++)
        if (i % s->water_w >= s->water_w / 2) s->water[i] = 0;
}
static bool check_food_spring(const Sim *s, char *says, int size) {
    int inside = 0, outside = 0, right = 0;
    for (int i = 0; i < s->food_count; i++) {
        const Food *f = &s->food[i];
        if (f->x >= s->width / 2) right++;
        else if (hypotf(f->x - 32, f->y - 32) < 12 + 1) inside++;
        else outside++;
    }
    snprintf(says, size, "%d pieces formed in the left circle, %d outside it, %d over the empty water", inside, outside, right);
    return inside > 10 && outside == 0 && right == 0;
}

// A light goes around a circle. The leaf on the circle is lit when it passes, the one in its middle never.
static void setup_orbit(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    s->params.light = 1;
    s->params.light_depth = 10;
    s->params.lights[0] = (Light){.x = 48, .y = 48, .strength = 1, .reach = 1, .orbit = 24, .orbit_time = 4};
    PUT("L", 72, 48, 1);
    PUT("L", 48, 48, 1);
}
static bool check_orbit(const Sim *s, char *says, int size) {
    float on = reserve(s, 1) - 1, middle = reserve(s, 2) - 1;
    snprintf(says, size, "the leaf on the circle gained %.2f, the one in its middle %.2f", on, middle);
    return on > 0.1f && middle < 0.01f;
}

// A box shines evenly from all of it: leaves at its corner and in its middle get the same, beside it less
static void setup_box(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 0;
    s->params.light = 1;
    s->params.light_depth = 16;
    s->params.lights[0] = (Light){.x = 48, .y = 48, .strength = 1, .reach = 1, .shape = LIGHT_BOX, .size = 40, .width = 20, .angle = 0};
    PUT("L", 48, 48, 1);
    PUT("L", 31, 41, 1);  // near a corner, inside
    PUT("L", 48, 66, 1);  // 8 below its edge
}
static bool check_box(const Sim *s, char *says, int size) {
    float middle = reserve(s, 1) - 1, corner = reserve(s, 2) - 1, beside = reserve(s, 3) - 1;
    snprintf(says, size, "leaves gained %.2f in the middle of the box, %.2f in its corner, %.2f beside it", middle, corner, beside);
    return middle > 0.1f && near_to(corner, middle, 0.1f * middle) && beside > 0.2f * middle && beside < 0.8f * middle;
}

// Days of 20 seconds, after 10 it is midnight. The leaf gains about half of what it would in a day without night.
static void setup_day(Sim *s) {
    s->params.light = 1;
    s->params.day = 20;
    PUT("L", 32, 4, 1);
}
static bool check_day(const Sim *s, char *says, int size) {
    // What it would take in 10 s at noon, from the water as it was at the start
    const Params *p = &s->params;
    float gained = reserve(s, 1) - 1, all_day = p->leaf_rate * p->light * light_left(body(s, 1)->y, p->light_depth) * 32 * 10;
    snprintf(says, size, "light now %.2f of noon; the leaf gained %.2f, about %.2f in a day without night", s->daylight, gained, all_day);
    return s->daylight < 0.02f && gained > 0.3f * all_day && gained < 0.7f * all_day;
}

// --- Holding --------------------------------------------------------------
static void setup_towing(Sim *s) {
    s->params.upkeep = 1;
    PUT("<g", 50, 12, 10);
    PUT("La", 51.95f, 12, 10);
    PUT("<g", 50, 32, 10, .limp = true);
    PUT("La", 51.95f, 32, 10);
    PUT("<g", 50, 52, 10);
    PUT("a>>>>", 51.95f, 52, 10);  // stronger than the grip
}
static bool check_towing(const Sim *s, char *says, int size) {
    float towed = 52.45f - body(s, 2)->x, left = 52.45f - body(s, 4)->x, gap = fabsf(body(s, 6)->x - body(s, 5)->x), cost = reserve(s, 3) - reserve(s, 1);
    snprintf(says, size, "towed %.1f far, without holding %.1f, holding cost %.2f; four thrusters tore loose: %.0f apart", towed, left, cost, gap);
    return towed > 5 && fabsf(left) < 1 && near_to(cost, 4 * 0.05f, 0.02f) && gap > 8;
}

static void setup_anchor(Sim *s) {
    PUT("<g", 50, 12, 10);
    feed(s, 51.75f, 12, 4);
    PUT("<g", 50, 28, 10, .limp = true);
    feed(s, 51.75f, 28, 4);
    PUT("g>", 8, 63.6f, 10);
    PUT("g>", 36, 63.6f, 10, .limp = true);
}
static bool check_anchor(const Sim *s, char *says, int size) {
    float held = s->food[0].x - body(s, 1)->x, limp = s->food[1].x - body(s, 2)->x, anchored = body(s, 3)->x - 8.5f, loose = body(s, 4)->x - 36.5f;
    snprintf(says, size, "food is %.1f behind, without holding %.1f; on the floor a thruster moves it %.1f, without holding %.1f", held, limp, anchored, loose);
    return held < 1.6f && limp > 5 && anchored < 0.3f * loose && loose > 5;
}

// Cos without input is always 1: the weight decides whether the cell holds
static void setup_release(Sim *s) {
    PUT("c<g", 49, 16, 10, .limp = true, .wires = {{0, 2, 1}});
    PUT("La", 51.95f, 16, 10);
    PUT("c<g", 49, 48, 10, .wires = {{0, 2, -1}});
    PUT("La", 51.95f, 48, 10);
}
static bool check_release(const Sim *s, char *says, int size) {
    float held = body(s, 2)->x - body(s, 1)->x, released = body(s, 4)->x - body(s, 3)->x;
    snprintf(says, size, "input 1: still %.1f apart, reports touch %.0f; input -1: %.1f apart, touch %.0f", held, signal_of(s, 1, 2), released, signal_of(s, 3, 2));
    return held < 3 && released > 5 && signal_of(s, 1, 2) == 1 && signal_of(s, 3, 2) == 0;
}

// --- Stone ----------------------------------------------------------------
static void setup_stone(Sim *s) {
    s->params.sink = 1;  // the two bodies are as heavy as water
    sim_paint_stone(s, 6, 42, 22, 42, 0, true);
    feed(s, 12, 34, 4);
    feed(s, 32, 34, 4);
    sim_paint_stone(s, 58, 50, 58, 58, 0, true);
    PUT("F>", 44, 54, 20);
    PUT("F>", 44, 14, 20);
}
static bool check_stone(const Sim *s, char *says, int size) {
    if (s->food_count != 2) return false;
    float stopped = body(s, 1)->x - 44.5f, passed = body(s, 2)->x - 44.5f + (body(s, 2)->x < 44 ? s->width : 0), rests = 40 - s->food[0].y, sank = s->food[1].y - 34;
    snprintf(says, size, "food rests %.1f above the ledge, beside it sank %.0f; swam %.1f to a wall 11 away, without a wall %.1f", rests, sank, stopped, passed);
    return rests > 0 && rests < 1 && sank > 8 && stopped > 9 && stopped < 11.3f && passed > 13;
}

static void setup_climb(Sim *s) {
    sim_paint_stone(s, 2, 34, 32, 34, 0, true);  // in two halves, or it would go the short way around
    sim_paint_stone(s, 32, 34, 62, 34, 0, true);
    PUT("g>", 8, 31.6f, 10);
    PUT("g>", 36, 31.6f, 10, .limp = true);
}
static bool check_climb(const Sim *s, char *says, int size) {
    float held = body(s, 1)->x - 8.5f, loose = body(s, 2)->x - 36.5f;
    snprintf(says, size, "a thruster moves the one that holds %.1f, the other %.1f", held, loose);
    return held < 0.3f * loose && loose > 5;
}

static void setup_around(Sim *s) {
    sim_set_world(s, WORLD_FLAT);
    s->params.flow = 4;
    sim_paint_stone(s, 48, 24, 48, 24, 6, true);
    feed(s, 34, 22, 4);
    feed(s, 34, 26, 4);
}
static bool check_around(const Sim *s, char *says, int size) {
    if (s->food_count != 2) return false;
    float into = 0, along = 0, vx, vy;
    for (int i = 0; i < 9; i++) {
        water_velocity(s, 44.5f + 0.875f * i, 24, &vx, &vy);
        into = fmaxf(into, hypotf(vx, vy));
    }
    water_velocity(s, 48, 14, &vx, &vy);
    along = hypotf(vx, vy);
    snprintf(says, size, "in the stone the water moves at %.1f, beside it at %.1f; food that came from the left is now %.0f and %.0f to the right", into, along,
             s->food[0].x - 48, s->food[1].x - 48);
    return into < 0.01f && along > 1 && s->food[0].x > 56 && s->food[1].x > 56;
}

// --- Damage ---------------------------------------------------------------
static void setup_spike(Sim *s) {
    PUT(">S", 10, 12, 5);
    PUT("La", 20, 12, 5);
    PUT(">S", 10, 32, 5);
    PUT("#a", 20, 32, 5);
    PUT(">a", 10, 52, 5);
    PUT("La", 20, 52, 5);
}
static bool check_spike(const Sim *s, char *says, int size) {
    snprintf(says, size, "leaf against spike: %d of 2 cells left, shell: %d (damage %.1f of 5), without a spike: damage %.1f",
             body(s, 2)->cell_count, body(s, 4)->cell_count, damage_of(s, 4, 0), damage_of(s, 6, 0));
    return body(s, 2)->cell_count < 2 && body(s, 4)->cell_count == 2 && damage_of(s, 4, 0) > 0.5f && body(s, 6)->cell_count == 2 &&
           damage_of(s, 6, 0) == 0;
}

static void setup_split(Sim *s) {
    PUT(">S", 10, 32, 5);
    PUT("L/L/L/L/L", 18, 30, 20);
}
static bool check_split(const Sim *s, char *says, int size) {
    snprintf(says, size, "%d of 5 cells live on, %d became food with %.0f energy", body(s, 2)->cell_count, s->food_count, food_energy(s));
    return body(s, 2)->cell_count == 2 && s->food_count == 3 && near_to(food_energy(s), 24, 0.1f) && near_to(reserve(s, 2), 8, 0.1f);
}

// The thrusters keep both together. Only mouths that eat creatures bite.
static void setup_hunt(Sim *s) {
    s->params.upkeep = 1;
    PUT(">H", 8, 8, 10, .push = 0.1f);
    PUT("L", 10.5f, 8, 6);
    PUT(">H", 8, 24, 10, .push = 0.1f);
    PUT("#a", 10.5f, 24, 6);
    PUT(">M", 8, 40, 10, .push = 0.1f);
    PUT("L", 10.5f, 40, 6);
    PUT("H", 8, 56, 10);
    feed(s, 8.75f, 56, 4);
}
static bool check_hunt(const Sim *s, char *says, int size) {
    float gain = reserve(s, 1) + in_mouth(s, 1, 1) - 10, shell = reserve(s, 3) + in_mouth(s, 3, 1) - 10;
    snprintf(says, size, "biting a leaf: %+.1f energy, a shell: %+.1f (damage %.1f of 5), the other mouth: leaf %s; loose food left: %.0f of 4",
             gain, shell, damage_of(s, 4, 0), alive(s, 6) ? "unhurt" : "dead", food_energy(s));
    return !alive(s, 2) && gain > 6 && body(s, 4)->cell_count == 2 && damage_of(s, 4, 0) > 1 && shell < -1 && alive(s, 6) &&
           damage_of(s, 6, 0) == 0 && near_to(food_energy(s), 4, 0.01f);
}

// The same food and the same leaf for a mouth made for food, for both and for creatures
static void setup_diet(Sim *s) {
    static const char *const FINDS[3] = {"M", "B", "H"}, *const HUNTS[3] = {">M", ">B", ">H"};
    for (int i = 0; i < 3; i++) {
        PUT(FINDS[i], 12, 12 + 20.0f * i, 5);
        feed(s, 12.75f, 12 + 20.0f * i, 4);
        PUT(HUNTS[i], 40, 12 + 20.0f * i, 5, .push = 0.1f);
        PUT("L", 41.98f, 12 + 20.0f * i, 4);
    }
    s->params.digest_cost = 0;
}
static bool check_diet(const Sim *s, char *says, int size) {
    float food[3], prey[3];
    for (int i = 0; i < 3; i++) {
        food[i] = reserve(s, 3 * i + 1) + in_mouth(s, 3 * i + 1, 0) - 5;
        prey[i] = reserve(s, 3 * i + 2) + in_mouth(s, 3 * i + 2, 1) - 5;
    }
    snprintf(says, size, "from 4 food and a leaf with 8: made for food %.1f and %.1f, for both %.1f and %.1f, for creatures %.1f and %.1f",
             food[0], prey[0], food[1], prey[1], food[2], prey[2]);
    return near_to(food[0], 4, 0.01f) && near_to(food[1], 2, 0.1f) && food[2] == 0 && prey[0] == 0 && near_to(prey[1], 4, 0.2f) && near_to(prey[2], 8, 0.01f);
}

static void setup_bite_size(Sim *s) {
    PUT(">H", 8, 16, 10, .push = 0.1f);
    PUT("L", 9.98f, 16, 6);
    PUT(">H", 8, 44, 10, .push = 0.1f);
    PUT("LLL", 9.98f, 44, 18);
}
static bool check_bite_size(const Sim *s, char *says, int size) {
    snprintf(says, size, "after one bite each: single leaf %s, %d of 3 leaves live on; eaten %.1f and %.1f", alive(s, 2) ? "alive" : "dead",
             body(s, 4)->cell_count, in_mouth(s, 1, 1) + reserve(s, 1) - 10, in_mouth(s, 3, 1) + reserve(s, 3) - 10);
    return !alive(s, 2) && body(s, 4)->cell_count == 2;
}

// Cos without input is always 1: the weight decides whether the mouth bites
static void setup_bite_control(Sim *s) {
    PUT(">H/.c", 8, 12, 10, .push = 0.1f, .bite = 0.01f, .wires = {{2, 1, 1}});
    PUT("L", 9.98f, 12, 6);
    PUT(">H/.c", 8, 32, 10, .push = 0.1f, .wires = {{2, 1, -1}});
    PUT("L", 9.98f, 32, 6);
    PUT(">H", 8, 52, 10, .push = 0.1f, .bite = 0.5f);
    PUT("L", 9.98f, 52, 6);
}
static bool check_bite_control(const Sim *s, char *says, int size) {
    snprintf(says, size, "damage with input 1: %.2f, input -1: %.2f, without input at half strength: %.2f", damage_of(s, 2, 0), damage_of(s, 4, 0), damage_of(s, 6, 0));
    return damage_of(s, 2, 0) > 0.5f && damage_of(s, 4, 0) == 0 && near_to(damage_of(s, 6, 0) * 2, damage_of(s, 2, 0), 0.15f);
}

// --- Wear and repair ------------------------------------------------------
static void setup_ageing(Sim *s) {
    Params normal = sim_normal_params(WORLD_OCEAN);
    s->params.upkeep = 1;
    s->params.wear = normal.wear;
    s->params.ageing = normal.ageing;
    s->params.heal_rate = normal.heal_rate;
    PUT("F", 12, 32, 45, .pace = 0.8f);
    PUT("F", 32, 32, 45);
    PUT("F", 52, 32, 45, .pace = 0.2f);
}
static bool check_ageing(const Sim *s, char *says, int size) {
    bool fast = alive(s, 1), normal = alive(s, 2), slow = alive(s, 3);
    float normal_damage = normal ? damage_of(s, 2, 0) : 1, slow_damage = slow ? damage_of(s, 3, 0) : 1;
    snprintf(says, size, "fast: %s, normal: %.0f %% damaged, slow: %.0f %% damaged", fast ? "alive" : "dead", 100 * normal_damage, 100 * slow_damage);
    return !fast && s->aged == 1 && normal && slow && normal_damage > 0.1f && slow_damage < 0.05f;
}

static void setup_lock(Sim *s) {
    s->params.mutation_chance = 1;
    s->params.locked = 1u << TRAIT_PACE;
    s->params.locked_traits[TRAIT_PACE] = 0.25f;
    for (int i = 0; i < 36; i++) PUT("L", 6 + (i % 6) * 10.0f, 6 + (i / 6) * 10.0f, 15);
}
static bool check_lock(const Sim *s, char *says, int size) {
    int born = 0, locked = 0, moved = 0;
    for (int i = 0; i < s->creature_count; i++) {
        if (s->bodies[i].generation == 0) continue;
        born++;
        locked += s->traits[i].of[TRAIT_PACE] == 0.25f;
        for (int t = 0; t < TRAIT_COUNT; t++)
            if (t != TRAIT_PACE) moved += s->traits[i].of[t] != s->traits[find(s, 1)].of[t];
    }
    snprintf(says, size, "%d born, %d with the locked pace, %d other traits changed", born, locked, moved);
    return born > 20 && locked == born && moved > 3;
}

// The parents were built with their spikes, before the type was locked out. Their children are exact copies.
static void setup_lock_type(Sim *s) {
    for (int i = 0; i < 36; i++) PUT("LS", 6 + (i % 6) * 10.0f, 6 + (i / 6) * 10.0f, 30);
    s->params.left_out = 1u << CELL_SPIKE;
}
static bool check_lock_type(const Sim *s, char *says, int size) {
    int born = 0, spiked_children = 0, spiked_parents = 0, leaves = 0;
    for (int i = 0; i < s->creature_count; i++)
        for (int k = 0; k < s->bodies[i].cell_count; k++) {
            int type = s->cells[i].of[k].type;
            bool child = s->bodies[i].generation > 0;
            born += child && k == 0;
            spiked_children += child && type == CELL_SPIKE;
            spiked_parents += !child && type == CELL_SPIKE;
            leaves += child && type == CELL_LEAF;
        }
    snprintf(says, size, "%d born with %d leaves and %d spikes; the 36 parents still have %d spikes", born, leaves, spiked_children, spiked_parents);
    return born > 20 && leaves == born && spiked_children == 0 && spiked_parents == 36;
}

// Children of a locked body are changed as often and as much as before, but only in their traits
static void setup_lock_body(Sim *s) {
    s->params.mutation_chance = 1;
    s->params.locked = 0;
    s->params.body_kept = 1;
    for (int i = 0; i < 36; i++) PUT("L", 6 + (i % 6) * 10.0f, 6 + (i / 6) * 10.0f, 15);
}
static bool check_lock_body(const Sim *s, char *says, int size) {
    int born = 0, same = 0, moved = 0;
    const Dna *first = &s->dna[find(s, 1)];
    for (int i = 0; i < s->creature_count; i++) {
        if (s->bodies[i].generation == 0) continue;
        born++;
        same += s->dna[i].length == first->length && !memcmp(s->dna[i].words, first->words, sizeof first->words);
        for (int t = 0; t < TRAIT_COUNT; t++) moved += s->dna[i].traits[t] != first->traits[t];
    }
    snprintf(says, size, "%d born, %d with the string of their parent, %d traits changed", born, same, moved);
    return born > 20 && same == born && moved > born;
}

// Each leaf lives off the water tile it is in. Above, the tiles are full, below nearly empty.
static void setup_pace(Sim *s) {
    s->params.light = s->params.upkeep = 1;
    s->params.light_depth = 1e6f;
    s->params.water_spread = 0;
    for (int tile = 0; tile < s->water_w * s->water_h; tile++) s->water[tile] = ENERGY(tile < s->water_w * s->water_h / 2 ? 30 : 4);
    PUT("L", 18, 18, 5, .pace = 0.8f);
    PUT("L", 46, 18, 5, .pace = 0.2f);
    PUT("L", 18, 46, 5, .pace = 0.8f);
    PUT("L", 46, 46, 5, .pace = 0.2f);
}
static bool check_pace(const Sim *s, char *says, int size) {
    float fast_rich = reserve(s, 1), slow_rich = reserve(s, 2), fast_poor = reserve(s, 3), slow_poor = reserve(s, 4);
    snprintf(says, size, "of 5 at the start, in rich water: fast %.1f, slow %.1f; in poor water: fast %.1f, slow %.1f", fast_rich, slow_rich, fast_poor, slow_poor);
    return fast_rich > slow_rich + 1 && slow_rich > 5 && fast_poor < 4.5f && slow_poor >= 5;
}

static void setup_worn(Sim *s) {
    s->params.light = 1;
    PUT("L", 10, 10, 1);
    PUT("L", 50, 10, 1);
    PUT("a>", 8, 30, 5);
    PUT("a>", 8, 50, 5);
    s->cells[1].of[0].damage = 0.5f;
    s->cells[3].of[1].damage = 0.5f;
}
static bool check_worn(const Sim *s, char *says, int size) {
    float leaf = reserve(s, 1) - 1, worn_leaf = reserve(s, 2) - 1, far = body(s, 3)->x - 8.5f, worn_far = body(s, 4)->x - 8.5f;
    snprintf(says, size, "leaf gained %.2f, half broken %.2f; thruster moved %.1f, half broken %.1f", leaf, worn_leaf, far, worn_far);
    return leaf > 0.5f && near_to(worn_leaf / leaf, 0.75f, 0.05f) && near_to(worn_far / far, 0.75f, 0.02f);
}

// Each loses its neuron at the start, and the thruster behind it with it
static void setup_regrowth(Sim *s) {
    s->params.sink = 5;  // what is left of the lost cells sinks away quickly. While it lies there, the place is not free.
    PUT("LFa/..v", 10, 20, 70, .regrow = 1, .wires = {{0, 2, 1}, {2, 3, 1}});
    PUT("LFa/..v", 30, 20, 70, .wires = {{0, 2, 1}, {2, 3, 1}});
    PUT("LFa/..v", 50, 20, 70, .regrow = 0.05f, .wires = {{0, 2, 1}, {2, 3, 1}});
    for (int i = 0; i < 3; i++) s->cells[i].of[2].damage = 1;
}
static bool check_regrowth(const Sim *s, char *says, int size) {
    int i = find(s, 1);
    snprintf(says, size, "of 4 cells: %d with regrowth (%d of 2 connections, paid %.1f), %d without, %d when it spends too little", body(s, 1)->cell_count,
             i < 0 ? 0 : s->wirings[i].count, 50 - reserve(s, 1), body(s, 2)->cell_count, body(s, 3)->cell_count);
    // Two lost cells take 20 of the 70 along. Each new one costs 4 and 1 for growing.
    return body(s, 1)->cell_count == 4 && s->wirings[i].count == 2 && body(s, 1)->missing == 0 && near_to(reserve(s, 1), 40, 0.1f) &&
           s->cells[i].of[3].type == CELL_THRUSTER && body(s, 2)->cell_count == 2 && body(s, 3)->cell_count == 2;
}

// The same leaf alone, in a pair, and in blocks of nine: among leaves and in a coat of shells
static void setup_exposure(Sim *s) {
    s->params.wear = 0.02f;
    PUT("L", 8, 12, 5);
    PUT("LL", 24, 12, 5);
    PUT("LLL/LLL/LLL", 40, 12, 5);
    PUT("###/#L#/###", 40, 36, 5);
}
// Average damage of some cells of a creature
static float damage_of_cells(const Sim *s, uint32_t id, const int *which, int count) {
    float sum = 0;
    for (int i = 0; i < count; i++) sum += damage_of(s, id, which[i]);
    return sum / (float)count;
}
static bool check_exposure(const Sim *s, char *says, int size) {
    static const int BOTH[] = {0, 1}, CORNERS[] = {0, 2, 6, 8}, SIDES[] = {1, 3, 5, 7};
    float alone = damage_of(s, 1, 0), pair = damage_of_cells(s, 2, BOTH, 2), corner = damage_of_cells(s, 3, CORNERS, 4);
    float side = damage_of_cells(s, 3, SIDES, 4), middle = damage_of(s, 3, 4), coat = damage_of_cells(s, 4, CORNERS, 4), coated = damage_of(s, 4, 4);
    // What healing all of it would cost, for each cell of the body
    const Params *p = &s->params;
    float leaf = p->cells[CELL_LEAF].build_cost * p->heal_cost, shell = p->cells[CELL_SHELL].build_cost * p->heal_cost / p->cells[CELL_SHELL].toughness;
    float cost_alone = alone * leaf, cost_block = (4 * corner + 4 * side + middle) * leaf / 9;
    float cost_coat = (4 * coat + 4 * damage_of_cells(s, 4, SIDES, 4)) * shell / 9;
    snprintf(says, size, "damage in 30 s: alone %.2f, pair %.2f, of nine: corner %.2f, side %.2f, middle %.2f; in shells %.2f, a shell %.2f of 5; healing per cell: alone %.2f, nine %.2f, in shells %.3f",
             alone, pair, corner, side, middle, coated, coat, cost_alone, cost_block, cost_coat);
    return near_to(alone, 0.6f, 0.2f) && near_to(pair, 0.45f, 0.1f) && near_to(corner, 0.3f, 0.08f) && near_to(side, 0.15f, 0.05f) && middle == 0 &&
           coated == 0 && near_to(coat, 0.3f, 0.08f) && cost_block < 0.5f * cost_alone && cost_coat < 0.2f * cost_block;
}

// The same neuron in the light, in the dark and inside a ring of leaves, and a leaf in the light. Only the light wears.
static void setup_sunburn(Sim *s) {
    s->params.light = 1;
    s->params.light_depth = 30;  // dark from 30 down
    s->params.sunburn = 0.03f;
    PUT("a", 6, 4, 5);
    PUT("a", 6, 50, 5);
    PUT("L", 16, 4, 5);
    PUT("LLL/LaL/LLL", 34, 4, 5);
    PUT("u", 24, 4, 5);
}
static bool check_sunburn(const Sim *s, char *says, int size) {
    float lit = damage_of(s, 1, 0), dark = damage_of(s, 2, 0), leaf = damage_of(s, 3, 0), inside = damage_of(s, 4, 4), spot = damage_of(s, 5, 0), ring = 0;
    for (int k = 0; k < 9; k++) ring += k == 4 ? 0 : damage_of(s, 4, k);
    snprintf(says, size, "damage in 20 s of a neuron: in the light %.2f, in the dark %.2f, inside leaves %.2f; in the light of a leaf %.2f, an eyespot %.2f, the leaves around %.2f",
             lit, dark, inside, leaf, spot, ring);
    // Light about 0.85 where they are: 0.03 * 0.85 * 20 s
    return near_to(lit, 0.5f, 0.2f) && dark == 0 && inside == 0 && leaf == 0 && spot == 0 && ring == 0;
}

// The costs are changed while a creature lives
static void setup_costs(Sim *s) {
    put(s, (Spec){.shape = "LF#", .x = 32, .y = 60, .energy = 50});
    sim_step(s);
    s->params.cells[CELL_LEAF].build_cost = 20;
    s->params.cells[CELL_FAT].storage = 20;
    s->params.cells[CELL_SHELL].mass = 9;
    s->params.upkeep = 1;
    s->params.cells[CELL_FAT].upkeep = 2;
}
static bool check_costs(const Sim *s, char *says, int size) {
    snprintf(says, size, "built for 10, now %d pieces of food hold %.1f, the water gained the rest", s->food_count, food_energy(s));
    return s->creature_count == 0 && s->food_count == 3 && near_to(food_energy(s), 10, 0.3f);
}

// --- List -----------------------------------------------------------------
const Ground GROUNDS[] = {
    {"Light", "The leaf in the light lives, the one in the dark starves.", 64, 64, 40, setup_light, check_light},
    {"Crowded leaves", "Leaves that share a spot get less each than a leaf alone.", 64, 64, 30, setup_crowd, check_crowd},
    {"Shade", "Cells take light from what lies below them: more cells take more, and far below them the light is back.", 64, 64, 30, setup_shade, check_shade},
    {"Lamp shade", "In a flat world the shade falls away from the lamp.", 96, 96, 20, setup_lamp_shade, check_lamp_shade},
    {"Mouth side", "A mouth in front eats the food. A mouth behind only pushes it ahead.", 96, 64, 5, setup_mouth, check_mouth},
    {"Rival mouths", "Two mouths reach the same food: the closer one gets it.", 64, 64, 1, setup_rivals, check_rivals},
    {"Digestion", "Energy arrives bit by bit, minus 10 %. A full mouth leaves the rest.", 64, 64, 2, setup_digestion, check_digestion},
    {"Rotting", "Food loses half its energy to the water in its half-life.", 64, 64, 20, setup_rotting, check_rotting},
    {"Death", "One starves, one wears out. Both leave all their energy as food.", 64, 64, 40, setup_death, check_death},
    {"Division", "The full one and the one that needs less divide and share what is left.", 64, 64, 2, setup_division, check_division},
    {"Parting", "A child starts on top of its parent. They push each other gently apart, unharmed.", 64, 64, 5, setup_parting, check_parting},
    {"Child share", "The DNA says how much of the reserve a child gets: here a fifth and four fifths.", 64, 64, 1, setup_child_share, check_child_share},
    {"Child side", "The DNA says to which side a child leaves: here right and down.", 64, 64, 3, setup_child_side, check_child_side},
    {"Crowded birth", "Parents packed in by food or others still divide, and everyone moves aside.", 64, 64, 10, setup_crowded_birth, check_crowded_birth},
    {"Changing costs", "Costs rise while a creature lives. It starves, but no energy appears or vanishes.", 64, 64, 20, setup_costs, check_costs},
    {"Growing", "Mutated children of single cells can be larger than their parents.", 64, 64, 1, setup_growing, check_growing},
    {"Wired in", "A new cell often comes with a connection to the cell it grew from.", 160, 160, 1, setup_wired_in, check_wired_in},
    {"New life", "Small random creatures arise by themselves, more where the water is rich or warm.", 192, 64, 10, setup_new_life, check_new_life},
    {"Basic creature", "With the option, all that arise are the basic creature, which steers its mouth to food by its eye.", 96, 64, 5, setup_basic, check_basic},
    {"Newcomer limit", "Newcomers stop arising when the world has as many creatures as the limit.", 96, 64, 5, setup_newcomer_limit, check_newcomer_limit},
    {"Newcomer kinds", "Newcomers have only the sizes, connections and cell types that were chosen.", 128, 64, 5, setup_newcomer_kinds, check_newcomer_kinds},
    {"Weight", "The same thruster moves heavier bodies more slowly.", 64, 64, 5, setup_weight, check_weight},
    {"Push", "Half the push moves half as far and costs less.", 64, 64, 10, setup_push, check_push},
    {"Spin", "A thruster beside the centre of mass makes the body spin.", 64, 64, 4, setup_spin, check_spin},
    {"Collision", "Two equal creatures run into each other and hold each other in place.", 64, 64, 8, setup_collision, check_collision},
    {"Edges", "The sides are connected. The surface and the floor are solid.", 64, 64, 6, setup_edges, check_edges},
    {"Water flow", "Water above a vent lifts food and creatures. Elsewhere food sinks.", 96, 96, 15, setup_flow, check_flow},
    {"Sinking", "Bodies that are heavier than water sink, and food of the same weight just as fast. Fat rises.", 64, 64, 20, setup_sinking, check_sinking},
    {"Remains", "What is left of a cell sinks like the cell did: a shell fast, a leaf slowly, and fat rises.", 64, 64, 20, setup_remains, check_remains},
    {"Life on the floor", "A mouth sinks to the food and multiplies. A leaf sinks too slowly to get there.", 64, 64, 90, setup_seabed, check_seabed},
    {"Piles", "Pieces of food rest on each other instead of merging.", 64, 64, 90, setup_pile, check_pile},
    {"Connections", "Light drives the thruster, a negative weight reverses it, darkness stops it.", 64, 64, 4, setup_wires, check_wires},
    {"Senses", "Each cell reports what it should.", 64, 64, 1, setup_senses, check_senses},
    {"Neurons", "Each function turns the input 0.5 into the right output.", 64, 64, 1, setup_neurons, check_neurons},
    {"Neurons and time", "A memory follows slowly, a rhythm swings by itself, random ones differ.", 64, 64, 1, setup_neuron_time, check_neuron_time},
    {"Vision", "Eyes report how much they see, how near and where, also through their own body.", 80, 80, 1, setup_vision, check_vision},
    {"Mixed eyes", "One creature can have eyes for food and creatures and sense light at the same time.", 64, 64, 1, setup_mixed, check_mixed},
    {"Narrow view", "A narrow view covers the same area for the same cost, so it reaches farther, but only where it faces.", 96, 96, 4, setup_narrow, check_narrow},
    {"Watching", "An eye starts the thruster when it sees food.", 64, 64, 4, setup_watching, check_watching},
    {"Eyespot", "It senses how bright it is and where the light comes from, also between other cells.", 64, 64, 1, setup_eyespot, check_eyespot},
    {"Chemo", "A chemo cell gains energy where the water is warm, also in the dark. In cold water it gains nothing, and neither does a leaf in the warm dark.", 64, 64, 10, setup_chemo, check_chemo},
    {"Vane", "A vane senses the water flowing past: when swimming, from the front, or from the side if it faces up. Drifting with a current it feels nothing.", 96, 96, 4, setup_vane, check_vane},
    {"Bladder", "An empty bladder makes a body rise, a full one sink. An input overrides what the DNA says.", 64, 64, 10, setup_bladder, check_bladder},
    {"Kin", "Eyes tell how alike the nearest creature is: the same mark, a slightly different one, a very different one, nobody.", 128, 64, 1, setup_kin, check_kin},
    {"Pain", "A pain neuron reports how damaged the most damaged cell of its body is, and an input scales it.", 64, 64, 1, setup_pain, check_pain},
    {"Towards the light", "An eyespot steers one creature up and, connected the other way, one down.", 96, 96, 12, setup_steering, check_steering},
    {"Turning thruster", "One connection from an eyespot or eye points the thruster at the light or at food.", 96, 96, 12, setup_turning, check_turning},
    {"Following food", "Mouth in front, eye behind it, a thruster turned by the eye at the back: it swims from food to food.", 96, 96, 24, setup_following, check_following},
    {"Two lights", "Creatures that steer by light find the one that is brighter where they are.", 96, 96, 15, setup_lights, check_lights},
    {"Flat world", "One light in the middle attracts those that steer by it. Nothing sinks.", 96, 96, 20, setup_flat, check_flat},
    {"Whirl", "In a flat world the water can turn around the light.", 96, 96, 5, setup_whirl, check_whirl},
    {"Random currents", "In a flat world there can be many eddies instead, which slowly change.", 96, 96, 8, setup_currents, check_currents},
    {"Drawn currents", "Water flows where a current was drawn, at its speed, and stops when it is removed. It can be changed later.", 96, 96, 5, setup_drawn, check_drawn},
    {"Drawn whirls", "The water turns around a whirl that was drawn, each the way it was drawn.", 96, 96, 3, setup_whirls, check_whirls},
    {"Swinging current", "A swinging current turns around and back again, so what it carries stays where it was.", 96, 96, 4, setup_swing, check_swing},
    {"Heat spot", "Newcomers arise more often around a heat spot.", 128, 64, 10, setup_heat_spot, check_heat_spot},
    {"Food spring", "Food forms by itself in a food spring, paid for by the water there. Over empty water none forms.", 128, 64, 10, setup_food_spring, check_food_spring},
    {"Light shapes", "A bar shines from a line, a ring from a circle. In the middle of the ring it is darker.", 96, 96, 2, setup_light_shapes, check_light_shapes},
    {"Light box", "A box shines evenly from all of it, so its corner is as bright as its middle.", 96, 96, 2, setup_box, check_box},
    {"Moving light", "A light that goes around a circle lights what is on the circle, not its middle.", 96, 96, 8, setup_orbit, check_orbit},
    {"Day and night", "With days of 20 seconds it is midnight after 10, and a leaf gets about half the light.", 64, 64, 10, setup_day, check_day},
    {"Vents", "Any number of vents, each as strong as it is set.", 192, 96, 4, setup_vents, check_vents},
    {"Top and bottom", "Where the top and the bottom meet, bodies, contacts and light go across, as at the sides.", 64, 64, 8, setup_wrap, check_wrap},
    {"Towing", "A grab cell pulls another creature along, until something pulls harder.", 64, 64, 4, setup_towing, check_towing},
    {"Holding on", "Grab cells carry food and hold on to the floor.", 64, 64, 4, setup_anchor, check_anchor},
    {"Letting go", "The input decides whether a grab cell holds.", 64, 64, 4, setup_release, check_release},
    {"Stone", "Food rests on it, and it stops those who swim against it.", 64, 64, 12, setup_stone, check_stone},
    {"Holding on to stone", "Grab cells hold on to stone.", 64, 64, 4, setup_climb, check_climb},
    {"Around stone", "The water flows around stone and takes food along.", 96, 96, 14, setup_around, check_around},
    {"Spikes", "A spike breaks a leaf. A shell holds. Without a spike nothing is hurt.", 64, 64, 6, setup_spike, check_spike},
    {"Hunting", "A mouth for creatures bites a leaf to death and eats it. A shell costs more than it brings.", 64, 64, 6, setup_hunt, check_hunt},
    {"Diet", "A mouth for both gets half of each. The others get all of one and nothing of the other.", 64, 64, 8, setup_diet, check_diet},
    {"Safety in size", "A bite kills a single cell, but a larger body lives on.", 64, 64, 3, setup_bite_size, check_bite_size},
    {"Biting on command", "An input or the trait decides how hard a mouth bites.", 64, 64, 2, setup_bite_control, check_bite_control},
    {"Falling apart", "When the middle breaks, one side lives on and the rest becomes food.", 64, 64, 8, setup_split, check_split},
    {"Ageing", "Of the same age, the fast one is dead, the normal one is getting old, the slow one is still young.", 64, 64, 200, setup_ageing, check_ageing},
    {"Pace", "Fast bodies win where there is plenty, slow ones where there is little.", 64, 64, 10, setup_pace, check_pace},
    {"Locked trait", "All children get the locked pace. Their other traits still change.", 64, 64, 2, setup_lock, check_lock},
    {"Locked cell type", "Spikes are locked out: the parents keep theirs, but their children grow none.", 64, 64, 2, setup_lock_type, check_lock_type},
    {"Locked body", "With the body locked, children get the DNA string of their parent. Only their traits change.", 64, 64, 2, setup_lock_body, check_lock_body},
    {"Worn cells", "Cells that are half broken still do three quarters of their work.", 64, 64, 5, setup_worn, check_worn},
    {"Exposure", "The water wears a cell through its open sides. Covered by its own body it is safe, and a shell outside hardly minds.", 64, 64, 30, setup_exposure, check_exposure},
    {"Sunburn", "Light burns a cell through its open sides. Leaves and eyespots soak it up, and cells inside them are safe.", 64, 64, 20, setup_sunburn, check_sunburn},
    {"Regrowth", "Lost cells grow back with their connections, if the DNA says so.", 64, 64, 12, setup_regrowth, check_regrowth},
};
const int GROUND_COUNT = sizeof GROUNDS / sizeof GROUNDS[0];

static double total_energy(const Sim *s) {
    SimStats st = sim_stats(s);
    return st.energy_living + st.energy_food + st.energy_water;
}

double ground_start(Sim *s, const Ground *g) {
    terrain_build(s, TERRAIN_OPEN);
    sim_reset(s, 1, g->width, g->height, 0);
    // Everything is off until the setup switches it on
    s->params = sim_normal_params(WORLD_OCEAN);
    sim_set_wrap(s, false);
    s->params.light = s->params.flow = s->params.upkeep = s->params.mutation_chance = 0;
    s->params.shading = 0;
    s->params.wear = s->params.ageing = s->params.heal_rate = s->params.new_life = s->params.heat_reach = s->params.sink = 0;
    s->params.light_depth = s->height;
    s->params.food_half_life = 1e6f;
    for (int i = 0; i < s->params.vent_count; i++) s->params.vent_x[i] = s->width * (i + 0.5f) / s->params.vent_count;
    g->setup(s);
    return total_energy(s);
}

bool ground_check(const Sim *s, const Ground *g, double start_energy, char *says, int size) {
    if (total_energy(s) != start_energy) {
        snprintf(says, size, "the total energy changed by %g", total_energy(s) - start_energy);
        return false;
    }
    return g->check(s, says, size);
}
