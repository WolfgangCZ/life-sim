// Checks the parts that are easy to break while making them faster:
// collisions, the energy budget, and independence from the number of threads.
#include <stdio.h>

#include "../src/sim.c"  // gives access to the internal functions

static int failures;

static void check(bool ok, const char *what, int width, int height) {
    if (!ok) failures++;
    printf("%s  %4d x %-4d  %s\n", ok ? "ok  " : "FAIL", width, height, what);
}

// Force on creature i from testing every item in the world, without the grid
static Body touch_everything(Sim *s, int i) {
    Body saved = s->bodies[i];
    Body *a = &s->bodies[i];
    a->fx = a->fy = a->torque = 0;
    for (int k = a->first_cell; k < a->first_cell + a->cell_count; k++)
        for (int j = 0; j < s->item_count; j++) {
            if (s->item_owner[j] == i) continue;
            float dx = wrap_delta(s->item_x[j] - s->item_x[k], s->width);
            float dy = s->item_y[j] - s->item_y[k];
            float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f) touch_item(s, i, s->item_x[k], s->item_y[k], false, s->item_owner[j], dx, dy, d2);
        }
    Body result = *a;
    *a = saved;
    return result;
}

// Food pushed against a body must only be eaten if a mouth is on that side
static void test_mouth_side(int mouth_first) {
    Sim *s = sim_create(1, 1);
    s->params.flow = 0;
    BodyPlan g = {.count = 2, .cells = {{0, 0, CELL_LEAF, 0}, {1, 0, CELL_LEAF, 0}}};
    g.cells[mouth_first ? 0 : 1].type = CELL_MOUTH;
    Body b = body_make(&s->rng, &g, 100, 100, ENERGY(10), 0);
    b.angle = b.si = 0;
    b.co = 1;
    creature_add(s, &b, &g, &(Dna){0});
    s->bodies[0].max_energy = ENERGY(1000);
    food_drop(s, 98, 100, ENERGY(5));  // left of the first cell
    for (int i = 0; i < 60; i++) {
        s->bodies[0].vx = -4;  // drive into it
        s->bodies[0].vy = s->bodies[0].spin = 0;
        sim_step(s);
    }
    bool eaten = s->food_count == 0 || s->food[0].energy == 0;
    check(eaten == (mouth_first != 0), mouth_first ? "mouth in front eats" : "mouth behind does not eat", 640, 400);
    check(eaten || s->food[0].x < 97, eaten ? "food is gone" : "food is pushed ahead", 640, 400);
    sim_destroy(s);
}

// The same leaf must live in the light and starve in the dark
static void test_light(bool lit) {
    Sim *s = sim_create(1, 1);
    s->params.mutation_rate = 0;
    s->params.light_depth = 100;
    s->params.flow = 0;
    BodyPlan g = {.count = 1, .cells = {{0, 0, CELL_LEAF, 0}}};
    Body b = body_make(&s->rng, &g, 100, lit ? 10.0f : 300.0f, ENERGY(2), 0);
    creature_add(s, &b, &g, &(Dna){0});
    for (int i = 0; i < 45 * 30; i++) sim_step(s);
    check((s->creature_count > 0) == lit, lit ? "leaf lives in the light" : "leaf starves in the dark", 640, 400);
    sim_destroy(s);
}

static void test_world(int width, int height, int steps) {
    Sim *s = sim_create(1, 0), *single = sim_create(1, 1);
    int creatures = width * height / 100;
    sim_reset(s, 7, width, height, creatures);
    sim_reset(single, 7, width, height, creatures);
    for (int i = 0; i < steps; i++) {
        sim_step(s);
        sim_step(single);
    }

    bool same = s->creature_count == single->creature_count;
    for (int i = 0; same && i < s->creature_count; i++) {
        const Body *a = &s->bodies[i], *b = &single->bodies[i];
        same = a->id == b->id && a->x == b->x && a->y == b->y && a->angle == b->angle && a->energy == b->energy;
    }
    check(same, "same result with one and all threads", width, height);

    SimStats st = sim_stats(s);
    double expected = (double)WATER_START * s->water_w * s->water_h;
    check(st.energy_living + st.energy_food + st.energy_water == expected, "energy total unchanged", width, height);

    bool inside = true, balanced = true;
    for (int i = 0; i < s->creature_count; i++) inside &= s->bodies[i].y > 0 && s->bodies[i].y < s->height;
    for (int i = 0; i < s->water_w * s->water_h; i++) balanced &= s->water[i] >= 0;
    check(inside, "creatures stay between surface and floor", width, height);
    check(balanced, "no water tile owes energy", width, height);

    index_items(s);
    float worst = 0;
    double net_x = 0, net_y = 0;
    for (int i = 0; i < s->creature_count; i++) {
        Body *b = &s->bodies[i];
        b->fx = b->fy = b->torque = 0;
        for (int k = b->first_cell; k < b->first_cell + b->cell_count; k++)
            touch_neighbours(s, i, s->item_x[k], s->item_y[k], false);
        Body expected_body = touch_everything(s, i);
        worst = fmaxf(worst, fabsf(b->fx - expected_body.fx));
        worst = fmaxf(worst, fabsf(b->fy - expected_body.fy));
        worst = fmaxf(worst, fabsf(b->torque - expected_body.torque));
        net_x += b->fx;
        net_y += b->fy;
    }
    for (int i = 0; i < s->food_count; i++) {
        float fx, fy;
        if (s->food[i].energy == 0) continue;
        push_food(s, &s->food[i], &fx, &fy);
        net_x += fx;
        net_y += fy;
    }
    check(worst < 0.01f, "grid collisions match testing every pair", width, height);
    check(fabs(net_x) < 0.01 && fabs(net_y) < 0.01, "contact forces cancel out", width, height);
    sim_destroy(s);
    sim_destroy(single);
}

// Water must carry things up above a vent, also at the strongest flow
static void test_flow(void) {
    Sim *s = sim_create(1, 0);
    s->params.flow = 8;
    sim_reset(s, 1, 640, 400, 0);
    float vx, vy;
    water_velocity(s, s->params.vent_x[0], 380, &vx, &vy);
    check(vy < -2, "water rises above a vent", 640, 400);
    food_drop(s, s->params.vent_x[0], 380, ENERGY(10));
    for (int i = 0; i < 20 * 30; i++) sim_step(s);
    check(s->food_count == 1 && s->food[0].y < 330, "food is carried up", 640, 400);
    bool positive = true;
    int64_t total = s->food[0].energy;
    for (int i = 0; i < s->water_w * s->water_h; i++) {
        positive &= s->water[i] >= 0;
        total += s->water[i];
    }
    check(positive && total == (int64_t)ENERGY(WATER_START) * s->water_w * s->water_h + ENERGY(10), "flow keeps all energy", 640, 400);
    sim_destroy(s);
}

// Random changes may do anything to the DNA, but every result must be a proper body
static bool body_is_valid(const BodyPlan *p) {
    bool ok = p->count >= 0 && p->count <= MAX_BODY_CELLS;
    for (int t = 0; t < TRAIT_COUNT; t++) ok &= p->traits[t] >= 0 && p->traits[t] <= 1;
    for (int i = 0; ok && i < p->count; i++) {
        bool attached = i == 0;  // to an earlier cell, which makes the whole body connected
        ok &= p->cells[i].type < CELL_TYPE_COUNT && p->cells[i].dir < 4;
        for (int k = 0; k < i; k++) {
            int distance = abs(p->cells[i].x - p->cells[k].x) + abs(p->cells[i].y - p->cells[k].y);
            attached |= distance == 1;
            ok &= distance > 0;
        }
        ok &= attached;
    }
    return ok;
}

static void test_dna(void) {
    uint64_t rng = 5;
    bool valid = true, clean = true;
    int shortest = MAX_DNA_BITS, longest = 0, largest = 0, changed = 0, changes = 0;
    for (int line = 0; line < 200; line++) {
        Dna d = dna_random(&rng, 1 + rnd_int(&rng, MAX_DNA_BITS));
        BodyPlan before = dna_read(&d);
        for (int i = 0; i < 2000; i++) {
            dna_mutate(&rng, &d);
            BodyPlan p = dna_read(&d);
            valid &= body_is_valid(&p);
            for (int b = d.length; b < MAX_DNA_BITS; b++) clean &= !(d.words[b >> 5] >> (b & 31) & 1);
            clean &= d.length > 0 && d.length <= MAX_DNA_BITS;
            changed += memcmp(&p, &before, sizeof p) != 0;
            changes++;
            before = p;
            if (d.length < shortest) shortest = d.length;
            if (d.length > longest) longest = d.length;
            if (p.count > largest) largest = p.count;
        }
    }
    printf("      DNA of %d to %d bits, up to %d cells, %d %% of changes show in the body\n", shortest, longest, largest, 100 * changed / changes);
    check(valid, "any DNA gives a valid body", 0, 0);
    check(clean, "DNA length stays within limits", 0, 0);
}

// Without mutation the new creature is an exact copy, and the two share what is left
static void test_division(void) {
    Sim *s = sim_create(3, 1);
    s->params.mutation_rate = 0;
    s->params.upkeep = 0;
    s->params.light = 0;
    while (s->creature_count == 0) sim_spawn_random(s, 1);
    Body *b = &s->bodies[0];
    b->energy = b->max_energy;
    b->divide_at = b->max_energy;
    Energy water = 0, start = b->energy, used = ENERGY(DIVIDE_COST) * b->cell_count, body = build_cost(&s->plans[0]);
    for (int i = 0; i < s->water_w * s->water_h; i++) water += s->water[i] - ENERGY(WATER_START);
    for (int i = 0; i < 300 && s->creature_count < 2; i++) sim_step(s);
    Energy water_after = 0;
    for (int i = 0; i < s->water_w * s->water_h; i++) water_after += s->water[i] - ENERGY(WATER_START);
    bool two = s->creature_count == 2;
    check(two, "a full creature divides", 640, 400);
    check(two && !memcmp(&s->dna[0], &s->dna[1], sizeof(Dna)) && !memcmp(&s->plans[0], &s->plans[1], sizeof(BodyPlan)), "without mutation both are the same", 640, 400);
    check(two && s->bodies[0].energy + s->bodies[1].energy == start - used - body && abs(s->bodies[0].energy - s->bodies[1].energy) <= 1, "they share the remaining energy", 640, 400);
    check(water_after - water == used, "the cost of dividing dissolves in the water", 640, 400);
    sim_destroy(s);
}

int main(void) {
    test_dna();
    test_division();
    test_flow();
    test_mouth_side(1);
    test_mouth_side(0);
    test_light(true);
    test_light(false);
    // Narrow and sparse worlds matter: there, neighbouring rows are close together in memory
    test_world(64, 64, 3000);
    test_world(68, 1200, 600);
    test_world(1000, 68, 1500);
    test_world(300, 300, 3000);
    test_world(640, 400, 600);
    puts(failures ? "FAILED" : "All passed");
    return failures != 0;
}
