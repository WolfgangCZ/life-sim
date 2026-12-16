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
            if (d2 < 1.0f) touch_item(s, &(Toucher){.creature = i, .cell = k - a->first_cell, .x = s->item_x[k], .y = s->item_y[k]},
                                      s->item_owner[j], s->item_sharp[j], dx, dy, d2);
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
    Body b = body_make(&s->rng, &g, 0, 100, 100, ENERGY(10), 0);
    b.angle = b.si = 0;
    b.co = 1;
    creature_add(s, &(Creature){.body = b, .plan = g});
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
    Body b = body_make(&s->rng, &g, 0, 100, lit ? 10.0f : 300.0f, ENERGY(2), 0);
    creature_add(s, &(Creature){.body = b, .plan = g});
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
        same = a->id == b->id && a->x == b->x && a->y == b->y && a->angle == b->angle && a->energy == b->energy &&
               !memcmp(&s->signals[i], &single->signals[i], sizeof(Signals));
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

    bool whole = true;
    for (int i = 0; i < s->creature_count; i++) {
        const BodyPlan *p = &s->plans[i];
        uint32_t all = p->count == 32 ? ~0u : (1u << p->count) - 1;
        whole &= p->count > 0 && p->count == s->bodies[i].cell_count && largest_piece(p, all) == all;
        for (int w = 0; w < s->wirings[i].count; w++)
            whole &= s->wirings[i].wires[w].from < p->count && s->wirings[i].wires[w].to < p->count;
    }
    printf("      %ld cells lost in fights\n", s->cells_lost);
    check(whole, "bodies stay in one piece", width, height);

    index_items(s);
    float worst = 0;
    double net_x = 0, net_y = 0;
    for (int i = 0; i < s->creature_count; i++) {
        Body *b = &s->bodies[i];
        b->fx = b->fy = b->torque = 0;
        for (int k = b->first_cell; k < b->first_cell + b->cell_count; k++)
            touch_neighbours(s, &(Toucher){.creature = i, .cell = k - b->first_cell, .x = s->item_x[k], .y = s->item_y[k]});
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
        push_food(s, i, &fx, &fy);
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
static bool body_is_valid(const BodyPlan *p, const Wiring *wiring) {
    bool ok = p->count >= 0 && p->count <= MAX_BODY_CELLS;
    for (int t = 0; t < TRAIT_COUNT; t++) ok &= p->traits[t] >= 0 && p->traits[t] <= 1;
    for (int i = 0; ok && i < p->count; i++) {
        bool attached = i == 0;  // to an earlier cell, which makes the whole body connected
        ok &= p->cells[i].type < CELL_TYPE_COUNT && p->cells[i].setting < (p->cells[i].type == CELL_NEURON ? NEURON_FUNCTION_COUNT : 4);
        for (int k = 0; k < i; k++) {
            int distance = abs(p->cells[i].x - p->cells[k].x) + abs(p->cells[i].y - p->cells[k].y);
            attached |= distance == 1;
            ok &= distance > 0;
        }
        ok &= attached;
    }
    ok &= wiring->count >= 0 && wiring->count <= MAX_WIRES;
    int sum[MAX_BODY_CELLS] = {0};
    for (int i = 0; ok && i < wiring->count; i++) {
        Wire w = wiring->wires[i];
        ok &= w.from < p->count && w.to < p->count && takes_input(p->cells[w.to].type) && w.weight != 0;
        if (ok) sum[w.to] += abs(w.weight);
    }
    for (int i = 0; ok && i < MAX_BODY_CELLS; i++)
        ok &= wiring->connected >> i & 1 ? abs(sum[i] - WEIGHT_ONE) <= MAX_WIRES : sum[i] == 0;
    return ok;
}

static void test_dna(void) {
    uint64_t rng = 5;
    bool valid = true, clean = true;
    int shortest = MAX_DNA_BITS, longest = 0, largest = 0, most_wires = 0, changed = 0, changes = 0;
    for (int line = 0; line < 200; line++) {
        Dna d = dna_random(&rng, 1 + rnd_int(&rng, MAX_DNA_BITS));
        struct { BodyPlan plan; Wiring wiring; } before, now;
        dna_read(&d, &before.plan, &before.wiring);
        for (int i = 0; i < 2000; i++) {
            dna_mutate(&rng, &d);
            dna_read(&d, &now.plan, &now.wiring);
            valid &= body_is_valid(&now.plan, &now.wiring);
            for (int b = d.length; b < MAX_DNA_BITS; b++) clean &= !(d.words[b >> 5] >> (b & 31) & 1);
            clean &= d.length > 0 && d.length <= MAX_DNA_BITS;
            changed += memcmp(&now, &before, sizeof now) != 0;
            changes++;
            before = now;
            if (d.length < shortest) shortest = d.length;
            if (d.length > longest) longest = d.length;
            if (now.plan.count > largest) largest = now.plan.count;
            if (now.wiring.count > most_wires) most_wires = now.wiring.count;
        }
    }
    printf("      DNA of %d to %d bits, up to %d cells and %d wires, %d %% of changes show in the body\n", shortest, longest, largest, most_wires, 100 * changed / changes);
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

static bool near_to(float a, float b) { return fabsf(a - b) < 1e-3f; }

static void test_neurons(void) {
    bool ok = near_to(neuron_output(NEURON_ADD, -0.4f, 0), -0.4f) && neuron_output(NEURON_RELU, -0.4f, 0) == 0 &&
              near_to(neuron_output(NEURON_RELU, 0.4f, 0), 0.4f) && near_to(neuron_output(NEURON_COS, 0, 0), 1) &&
              near_to(neuron_output(NEURON_COS, 1, 0), -1) && near_to(neuron_output(NEURON_TAN, 0.5f, 0), 1) &&
              fabsf(neuron_output(NEURON_TAN, 1, 0)) == 1 && near_to(neuron_output(NEURON_DIVIDE, 0.6f, 0.2f), 0.5f) &&
              neuron_output(NEURON_DIVIDE, 0.2f, 0.2f) == 0;
    check(ok, "neuron functions", 0, 0);

    // leaf 0 -> neuron 1 -> thruster 2, which pushes to the right
    for (int variant = 0; variant < 3; variant++) {  // in the light, in the dark, in the light with a negative weight
        Sim *s = sim_create(1, 1);
        s->params.flow = s->params.mutation_rate = 0;
        s->params.light_depth = 100;
        BodyPlan g = {.count = 3, .cells = {{0, 0, CELL_LEAF, 0}, {1, 0, CELL_NEURON, NEURON_ADD}, {2, 0, CELL_THRUSTER, 0}},
                      .traits = {1, 1}};
        Wiring w = {.count = 2, .connected = 1u << 1 | 1u << 2,
                    .wires = {{0, 1, WEIGHT_ONE}, {1, 2, variant == 2 ? -WEIGHT_ONE : WEIGHT_ONE}}};
        Body b = body_make(&s->rng, &g, 2, 300, variant == 1 ? 200.0f : 20.0f, ENERGY(20), 0);
        b.angle = b.si = 0;
        b.co = 1;
        creature_add(s, &(Creature){.body = b, .plan = g, .wiring = w});
        sim_step(s);
        float after_one = s->signals[0].of[1], leaf = s->signals[0].of[0];
        sim_step(s);
        float after_one_more = s->signals[0].of[1], after_two = s->signals[0].of[2];
        for (int i = 0; i < 60; i++) sim_step(s);
        float moved = s->bodies[0].x - 300;
        if (variant == 0) {
            check(leaf > 0.3f && after_one == 0 && near_to(after_one_more, leaf) && after_two == 0, "a signal takes one step per wire", 640, 400);
            check(moved > 1, "a leaf in the light drives a thruster", 640, 400);
        } else if (variant == 1) {
            check(fabsf(moved) < 1 && s->bodies[0].effort == 0, "in the dark it stands still and pays no effort", 640, 400);
        } else {
            check(moved < -1, "a negative weight drives it backwards", 640, 400);
        }
        sim_destroy(s);
    }
}

static void test_sinking(void) {
    Sim *s = sim_create(1, 1);
    s->params.flow = 0;
    food_drop(s, 100, 200, ENERGY(10));
    for (int i = 0; i < 300 * 30; i++) sim_step(s);
    check(s->food_count == 1 && fabsf(s->food[0].y - (s->height - FOOD_RADIUS)) < 0.01f, "food sinks to the floor", 640, 400);
    check(s->food_count == 1 && fabsf(energy_value(s->food[0].energy) - 5) < 0.05f, "half of it is left after its half-life", 640, 400);
    sim_reset(s, 1, 64, 64, 0);
    for (int i = 0; i < 400; i++) food_drop(s, 20 + rnd(&s->rng) * 10, 40 + rnd(&s->rng) * 10, ENERGY(10));
    for (int i = 0; i < 120 * 30; i++) sim_step(s);
    index_items(s);
    int most = 0;
    float fastest = 0;
    for (int k = 0; k < s->grid_w * s->grid_h; k++) most = most > s->tile_start[k + 1] - s->tile_start[k] ? most : s->tile_start[k + 1] - s->tile_start[k];
    for (int i = 0; i < s->food_count; i++) fastest = fmaxf(fastest, hypotf(s->food[i].vx, s->food[i].vy));
    printf("      pile of %d pieces: at most %d in a tile, fastest %.3f\n", s->food_count, most, fastest);
    check(most < 30 && fastest < 0.2f, "food piles up and comes to rest", 64, 64);
    sim_destroy(s);
}

// A mouth swallows at once, but its energy arrives bit by bit, minus the cost of digesting
static void test_digestion(void) {
    Sim *s = sim_create(1, 1);
    s->params.flow = s->params.upkeep = s->params.light = 0;
    BodyPlan g = {.count = 1, .cells = {{0, 0, CELL_MOUTH, 0}}, .traits = {1, 1}};
    creature_add(s, &(Creature){.body = body_make(&s->rng, &g, 0, 100, 100, ENERGY(1), 0), .plan = g});
    food_drop(s, 100.6f, 100, ENERGY(4));
    sim_step(s);
    Energy taken = s->contents[0].of[0];
    check(taken > ENERGY(3.9f) && s->bodies[0].energy == ENERGY(1), "food goes into the mouth first", 640, 400);
    for (int i = 0; i < 60; i++) sim_step(s);
    check(fabsf(energy_value(s->bodies[0].energy) - 2.8f) < 0.01f, "two seconds later part of it is digested", 640, 400);
    for (int i = 0; i < 90; i++) sim_step(s);
    check(s->contents[0].of[0] == 0 && fabsf(energy_value(s->bodies[0].energy - ENERGY(1)) - 0.9f * energy_value(taken)) < 0.01f, "in the end all of it, minus the cost", 640, 400);
    SimStats st = sim_stats(s);
    check(st.energy_living + st.energy_food + st.energy_water == (double)WATER_START * s->water_w * s->water_h + 9, "digesting keeps all energy", 640, 400);
    sim_destroy(s);
}

// How far one thruster moves a body in 2 s with another cell attached behind it
static float distance_with(int type) {
    Sim *s = sim_create(1, 1);
    s->params.flow = 0;
    BodyPlan g = {.count = 2, .cells = {{0, 0, CELL_THRUSTER, 0}, {-1, 0, (uint8_t)type, 0}}, .traits = {1, 1}};
    Body b = body_make(&s->rng, &g, 0, 300, 200, ENERGY(5), 0);
    b.angle = b.si = 0;
    b.co = 1;
    creature_add(s, &(Creature){.body = b, .plan = g});
    if (type == CELL_SHELL) check(b.max_energy == ENERGY(10), "a shell stores nothing", 640, 400);
    if (type == CELL_FAT) check(b.max_energy == ENERGY(50), "fat stores more", 640, 400);
    for (int i = 0; i < 60; i++) sim_step(s);
    float moved = s->bodies[0].x - 300;
    sim_destroy(s);
    return moved;
}

static void test_weight(void) {
    float normal = distance_with(CELL_NEURON), fat = distance_with(CELL_FAT), shell = distance_with(CELL_SHELL);
    check(normal > fat && fat > shell && shell > 1, "heavier bodies are slower", 640, 400);
}

// A heavy creature with a spike is driven into another one for 3 s. Returns the cells it broke off.
static int attack(int target, float speed) {
    Sim *s = sim_create(1, 1);
    s->params.flow = s->params.light = 0;
    BodyPlan spike = {.count = 2, .cells = {{0, 0, CELL_SPIKE, 0}, {-1, 0, CELL_SHELL, 0}}, .traits = {1, 1}};
    BodyPlan prey = {.count = 3, .cells = {{0, 0, (uint8_t)target, 0}, {1, 0, CELL_FAT, 0}, {2, 0, CELL_FAT, 0}}, .traits = {1, 1}};
    Body a = body_make(&s->rng, &spike, 0, 99, 200, ENERGY(5), 0), b = body_make(&s->rng, &prey, 0, 102.2f, 200, ENERGY(20), 0);
    a.angle = a.si = b.angle = b.si = 0;
    a.co = b.co = 1;
    creature_add(s, &(Creature){.body = a, .plan = spike});
    creature_add(s, &(Creature){.body = b, .plan = prey});
    SimStats before = sim_stats(s);
    for (int i = 0; i < 90; i++) {
        for (int k = 0; k < s->creature_count; k++)
            if (s->bodies[k].id == 1) s->bodies[k].vx = speed;
        sim_step(s);
    }
    SimStats after = sim_stats(s);
    check(before.energy_living + before.energy_food + before.energy_water == after.energy_living + after.energy_food + after.energy_water, "fighting keeps all energy", 640, 400);
    int lost = (int)s->cells_lost;
    sim_destroy(s);
    return lost;
}

// The middle cell breaks: the larger part lives on in the same place, with its wires
static void test_split(void) {
    Sim *s = sim_create(1, 1);
    BodyPlan g = {.count = 6, .cells = {{0, 0, CELL_LEAF, 0}, {1, 0, CELL_MOUTH, 0}, {2, 0, CELL_SHELL, 0}, {3, 0, CELL_LEAF, 0},
                                        {4, 0, CELL_NEURON, 0}, {4, 1, CELL_THRUSTER, 1}}, .traits = {1, 1}};
    Wiring w = {.count = 3, .connected = 1u << 4 | 1u << 5, .wires = {{0, 4, WEIGHT_ONE / 2}, {3, 4, -WEIGHT_ONE / 2}, {4, 5, WEIGHT_ONE}}};
    Body b = body_make(&s->rng, &g, 3, 300, 200, ENERGY(25), 0);
    b.spin = 1;
    creature_add(s, &(Creature){.body = b, .plan = g, .wiring = w});
    s->contents[0].of[1] = ENERGY(3);
    s->damage[0].of[2] = 5;
    float x0, y0, x1, y1;
    body_cell_position(&s->bodies[0], &g.cells[5], &x0, &y0);
    SimStats before = sim_stats(s);
    bool lives = lose_cells(s, 0);
    SimStats after = sim_stats(s);
    const BodyPlan *p = &s->plans[0];
    const Wiring *r = &s->wirings[0];
    body_cell_position(&s->bodies[0], &p->cells[2], &x1, &y1);
    check(lives && p->count == 3 && p->cells[0].type == CELL_LEAF && p->cells[1].type == CELL_NEURON && p->cells[2].type == CELL_THRUSTER && s->food_count == 3, "the larger part survives, the rest is food", 640, 400);
    check(fabsf(x0 - x1) < 1e-3f && fabsf(y0 - y1) < 1e-3f, "surviving cells stay in place", 640, 400);
    check(r->count == 2 && r->wires[0].from == 0 && r->wires[0].to == 1 && r->wires[0].weight == -WEIGHT_ONE && r->wires[1].from == 1 && r->wires[1].to == 2, "their wires survive, with balanced weights", 640, 400);
    check(before.energy_living + before.energy_food + before.energy_water == after.energy_living + after.energy_food + after.energy_water && s->bodies[0].energy <= s->bodies[0].max_energy, "splitting keeps all energy", 640, 400);
    sim_destroy(s);
}

static void test_damage(void) {
    int soft = attack(CELL_LEAF, 3), shell = attack(CELL_SHELL, 3), gentle = attack(CELL_LEAF, 0.2f);
    printf("      cells lost: leaf in front %d, shell in front %d, pushed gently %d\n", soft, shell, gentle);
    check(soft > 0 && shell == 0 && gentle == 0, "spikes break cells, less so shells or when slow", 640, 400);
}

int main(void) {
    test_damage();
    test_split();
    test_weight();
    test_digestion();
    test_sinking();
    test_neurons();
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
