// Runs the proving grounds, then checks the parts that are easy to break while making them faster:
// DNA, collisions, the energy budget, and independence from the number of threads.
#include <stdio.h>

#include "../src/census.h"
#include "../src/grounds.h"
#include "../src/history.h"
#include "../src/terrain.h"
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
    for (int k = s->first_cell[i]; k < s->first_cell[i] + a->cell_count; k++)
        for (int j = 0; j < s->item_count; j++) {
            if (s->sorted_owner[j] == i) continue;
            float dx = wrap_delta(s->sorted_x[j] - s->item_x[k], s->width);
            float dy = wrap_delta(s->sorted_y[j] - s->item_y[k], s->wrap_h);
            float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f) {
                Toucher t = toucher(s, i, k - s->first_cell[i]);
                touch_item(s, &t, s->sorted_owner[j], s->sorted_touch[j], dx, dy, d2);
            }
        }
    Body result = *a;
    *a = saved;
    return result;
}

// All water of a ready-made world must be connected, with every light in it
static void test_maps(void) {
    static const int SIZES[][2] = {{64, 64}, {68, 1200}, {1000, 68}, {640, 400}, {1920, 1200}};
    static int reached[MAX_WATER_TILES];
    static bool seen[MAX_WATER_TILES];
    Sim *s = sim_create(1, 1);
    for (int n = 0; n < 5; n++) {
        bool ok = true;
        for (int t = TERRAIN_SEAS; t < TERRAIN_KIND_COUNT; t++) {
            sim_set_world(s, WORLD_FLAT);
            terrain_build(s, TERRAIN_OPEN);
            sim_reset(s, 5, SIZES[n][0], SIZES[n][1], 0);
            terrain_build(s, t);
            int w = s->water_w, h = s->water_h, count = 0, open = 0;
            for (int i = 0; i < w * h; i++) {
                seen[i] = s->stone[i] != 0;
                open += !seen[i];
                if (count == 0 && !seen[i]) reached[count++] = i, seen[i] = true;
            }
            for (int i = 0; i < count; i++)
                for (int k = 0; k < 4; k++) {
                    int x = (reached[i] % w + (k == 0) - (k == 1) + w) % w, y = reached[i] / w + (k == 2) - (k == 3);
                    if (y >= 0 && y < h && !seen[y * w + x]) seen[y * w + x] = true, reached[count++] = y * w + x;
                }
            ok &= count == open && s->params.light_count > 1;
            for (int i = 0; i < s->params.light_count; i++)
                ok &= !s->stone[(int)(s->params.lights[i].y / WATER_TILE) * w + (int)(s->params.lights[i].x / WATER_TILE)];
            if (count != open) printf("%s: %d of %d tiles connected\n", TERRAINS[t].name, count, open);
        }
        check(ok, "scenarios are connected and lit", SIZES[n][0], SIZES[n][1]);
    }
    sim_destroy(s);
}

// A cell that breaks has no health left for a moment. Its signals must stay numbers.
static void test_broken_neurons(void) {
    Sim *s = sim_create(1, 1);
    sim_reset(s, 5, 64, 64, 0);
    for (int f = 0; f < NEURON_FUNCTION_COUNT; f++) {
        BodyPlan plan = {.count = 3, .cells = {{0, 0, CELL_LEAF, 0}, {1, 0, CELL_NEURON, (uint8_t)f}, {2, 0, CELL_THRUSTER, 0}}, .traits = {1, 1}};
        Wiring wiring = {.count = 2, .wires = {{0, 1, WEIGHT_ONE, 0, 0}, {1, 2, WEIGHT_ONE, 0, 0}}};
        Dna dna = dna_write(&plan, &wiring);
        sim_place(s, &dna, 8, 4.0f + 5 * f, ENERGY(10));
    }
    bool ok = s->creature_count == NEURON_FUNCTION_COUNT;
    for (int i = 0; i < s->creature_count; i++) s->cells[i].of[1].damage = 100;
    for (int n = 0; n < 5; n++) {
        sim_step(s);
        for (int i = 0; i < s->creature_count; i++) ok &= isfinite(s->bodies[i].x) && isfinite(s->bodies[i].vx) && isfinite(s->signals[i].of[1]);
    }
    check(ok, "breaking neurons do no harm", 64, 64);
    sim_destroy(s);
}

static void test_newcomers(void) {
    Sim *s = sim_create(1, 1);
    long arisen[2];
    for (int on = 0; on < 2; on++) {
        sim_reset(s, 5, 320, 200, 0);
        s->params.newcomers = on;
        s->params.new_life = 1;
        for (int i = 0; i < 600; i++) sim_step(s);
        arisen[on] = s->arisen;
    }
    check(arisen[0] == 0 && arisen[1] > 0, "newcomers can be switched off", 320, 200);
    sim_destroy(s);
}

static bool wrapping;  // test_world makes the top and the bottom of flat worlds meet

static void test_world(int width, int height, int steps, TerrainKind terrain) {
    Sim *s = sim_create(1, 0), *single = sim_create(1, 1);
    int creatures = width * height / 100;
    if (terrain >= TERRAIN_WILD || wrapping) sim_set_world(s, WORLD_FLAT), sim_set_world(single, WORLD_FLAT);
    sim_set_wrap(s, wrapping);
    sim_set_wrap(single, wrapping);
    sim_reset(s, 7, width, height, 0);
    sim_reset(single, 7, width, height, 0);
    terrain_build(s, terrain);
    terrain_build(single, terrain);
    for (int i = 0; i < 12 && terrain == TERRAIN_WILD; i++) {  // strong ones, also over stone, edges and each other
        float x = width * 0.09f * i, y = height * (i % 4) / 3.0f;
        int k = sim_add_current(s, x, y, x + 40 - 7 * i, y + 30, 10.0f + i, 8);
        sim_add_current(single, x, y, x + 40 - 7 * i, y + 30, 10.0f + i, 8);
        if (i % 3 == 0) {  // and some swing
            s->params.streams[k].swing = single->params.streams[k].swing = 3.0f + i;
            sim_streams_changed(s);
            sim_streams_changed(single);
        }
    }
    sim_spawn_random(s, creatures);
    sim_spawn_random(single, creatures);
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

    bool inside = true, balanced = true, open = true, solid = true;
    for (int i = 0; i < s->creature_count; i++)
        for (int k = 0; k < s->bodies[i].cell_count && s->stone_count > 0; k++) {
            float x, y;
            Contact contact[4];
            body_cell_position(&s->bodies[i], s->cells[i].of[k].x, s->cells[i].of[k].y, &x, &y);
            x = wrap_position(x, s->width);
            if (s->stone[water_at(s, x, y)] && stone_contacts(s, x, y, 0, contact)) open &= contact[0].depth < 0.7f;
        }
    for (int i = 0; i < s->water_w * s->water_h && s->stone_count > 0; i++) {
        int x = i % s->water_w, right = (x + 1) % s->water_w - x;
        const float *stream = &s->stream[i];
        if (s->stone[i]) solid &= stream[0] == stream[right] && stream[0] == stream[s->water_w] && stream[0] == stream[s->water_w + right];
    }
    check(open, "nothing lives inside stone", width, height);
    check(solid, "no water flows through stone", width, height);
    for (int i = 0; i < s->creature_count; i++) inside &= s->bodies[i].y >= 0 && s->bodies[i].y < s->height && (wrapping || s->bodies[i].y > 0);
    for (int i = 0; i < s->water_w * s->water_h; i++) balanced &= s->water[i] >= 0;
    check(inside, "creatures stay between surface and floor", width, height);
    check(balanced, "no water tile owes energy", width, height);

    bool whole = true;
    for (int i = 0; i < s->creature_count; i++) {
        const BodyPlan plan = sim_plan(s, i), *p = &plan;
        uint32_t all = p->count == 32 ? ~0u : (1u << p->count) - 1;
        whole &= p->count > 0 && p->count == s->bodies[i].cell_count && largest_piece(p, all) == all;
        for (int w = 0; w < s->wirings[i].count; w++)
            whole &= s->wirings[i].wires[w].from < p->count && s->wirings[i].wires[w].to < p->count;
    }
    printf("      %ld cells lost in fights\n", s->cells_lost);
    check(whole, "bodies stay in one piece", width, height);

    // copy_reordered moves only what is in use and counts on the rest being 0
    static const Cells no_cells;
    static const Signals no_signals;
    static const Wiring no_wiring;
    bool empty = true;
    for (int i = 0; i < s->creature_count; i++) {
        int cells = s->bodies[i].cell_count, wires = s->wirings[i].count;
        size_t rest = (size_t)(MAX_BODY_CELLS - cells);
        empty &= !memcmp(s->cells[i].of + cells, &no_cells, rest * sizeof(Cell));
        empty &= !memcmp(s->signals[i].of + cells, &no_signals, rest * sizeof(float));
        empty &= !memcmp(s->signals[i].nearness + cells, &no_signals, rest * sizeof(float));
        empty &= !memcmp(s->signals[i].angle + cells, &no_signals, rest * sizeof(float));
        empty &= !memcmp(s->wirings[i].wires + wires, &no_wiring, (size_t)(MAX_WIRES - wires) * sizeof(Wire));
    }
    check(empty, "places for cells and wires that are not in use are empty", width, height);

    index_items(s);
    float worst = 0;
    double net_x = 0, net_y = 0;
    for (int i = 0; i < s->creature_count; i++) {
        Body *b = &s->bodies[i];
        b->fx = b->fy = b->torque = 0;
        for (int k = 0; k < b->cell_count; k++) {
            Toucher t = toucher(s, i, k);
            touch_neighbours(s, &t);
        }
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

// Random changes may do anything to the DNA, but every result must be a proper body
static bool body_is_valid(const BodyPlan *p, const Wiring *wiring) {
    bool ok = p->count >= 0 && p->count <= MAX_BODY_CELLS;
    for (int t = 0; t < TRAIT_COUNT; t++) ok &= p->traits[t] >= 0 && p->traits[t] <= 1;
    for (int i = 0; ok && i < p->count; i++) {
        bool attached = i == 0;  // to an earlier cell, which makes the whole body connected
        ok &= p->cells[i].type < CELL_TYPE_COUNT && p->cells[i].setting < (p->cells[i].type == CELL_NEURON ? NEURON_FUNCTION_COUNT : p->cells[i].type == CELL_EYE ? EYE_SETTINGS : p->cells[i].type == CELL_MOUTH ? DIET_MAX + 1 : 4);
        for (int k = 0; k < i; k++) {
            int distance = abs(p->cells[i].x - p->cells[k].x) + abs(p->cells[i].y - p->cells[k].y);
            attached |= distance == 1;
            ok &= distance > 0;
        }
        ok &= attached;
    }
    ok &= wiring->count >= 0 && wiring->count <= MAX_WIRES;
    int sum[INPUT_COUNT][MAX_BODY_CELLS] = {0};
    for (int i = 0; ok && i < wiring->count; i++) {
        Wire w = wiring->wires[i];
        ok &= w.from < p->count && w.to < p->count && has_input(p->cells[w.to].type, w.input) && w.weight != 0 && has_output(p->cells[w.from].type, w.output);
        if (ok) sum[w.input][w.to] += abs(w.weight);
    }
    for (int i = 0; ok && i < MAX_BODY_CELLS; i++)
        for (int n = 0; n < INPUT_COUNT; n++)
            ok &= (n == INPUT_TURN ? wiring->turned : wiring->connected) >> i & 1 ? abs(sum[n][i] - WEIGHT_ONE) <= MAX_WIRES : sum[n][i] == 0;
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
            dna_mutate(&rng, &d, 3, false);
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

    int types[CELL_TYPE_COUNT] = {0}, rarest = INT32_MAX, commonest = 0;
    for (int i = 0; i < 20000; i++) {
        BodyPlan plan;
        Wiring wiring;
        Dna d = dna_random(&rng, 300);
        dna_read(&d, &plan, &wiring);
        for (int k = 0; k < plan.count; k++) types[plan.cells[k].type]++;
    }
    for (int i = 0; i < CELL_TYPE_COUNT; i++) {
        if (types[i] < rarest) rarest = types[i];
        if (types[i] > commonest) commonest = types[i];
    }
    check(commonest < 1.25f * rarest, "all types of cells are about equally likely", 0, 0);
    check(clean, "DNA length stays within limits", 0, 0);
}

// leaf -> neuron -> thruster: the light must arrive after two steps, not earlier
static void test_signal_delay(void) {
    Sim *s = sim_create(1, 1);
    BodyPlan g = {.count = 3, .cells = {{0, 0, CELL_LEAF, 0}, {1, 0, CELL_NEURON, NEURON_ADD}, {2, 0, CELL_THRUSTER, 0}}, .traits = {1, 1}};
    Wiring w = {.count = 2, .wires = {{0, 1, WEIGHT_ONE}, {1, 2, WEIGHT_ONE}}};
    Dna dna = dna_write(&g, &w);
    sim_place(s, &dna, 300, 20, ENERGY(20));
    bool ok = true;
    for (int step = 0; step < 4; step++) {
        sim_step(s);
        for (int k = 0; k < 3; k++) ok &= (s->signals[0].of[k] > 0.1f) == (step >= k);
    }
    check(ok, "a signal takes one step per wire", 640, 400);
    sim_destroy(s);
}

// What is written must be read back the same
static void test_dna_write(void) {
    uint64_t rng = 9;
    int same = 0, written = 0;
    for (int i = 0; i < 2000; i++) {
        BodyPlan plan, again;
        Wiring wiring, wiring_again;
        Dna d = dna_random(&rng, 400);
        dna_read(&d, &plan, &wiring);
        Dna copy = dna_write(&plan, &wiring);
        if (copy.length == 0 || copy.length >= MAX_DNA_BITS) continue;
        dna_read(&copy, &again, &wiring_again);
        written++;
        bool traits = true;  // rounded
        for (int t = 0; t < TRAIT_COUNT; t++) traits &= fabsf(plan.traits[t] - again.traits[t]) < 0.01f;
        for (int w = 0; w < wiring.count; w++) traits &= wiring.wires[w].output == wiring_again.wires[w].output && wiring.wires[w].input == wiring_again.wires[w].input;
        same += traits && plan.count == again.count && !memcmp(plan.cells, again.cells, sizeof plan.cells) && wiring.count == wiring_again.count && wiring.connected == wiring_again.connected && wiring.turned == wiring_again.turned && wiring.read == wiring_again.read;
    }
    check(written > 1000 && same == written, "written DNA reads back the same", 0, 0);
}

static void test_grounds(void) {
    Sim *s = sim_create(1, 1);
    puts("Proving grounds");
    for (int i = 0; i < GROUND_COUNT; i++) {
        char says[200];
        const Ground *g = &GROUNDS[i];
        double energy = ground_start(s, g);
        for (int k = 0; k < g->seconds * 30; k++) sim_step(s);
        bool ok = ground_check(s, g, energy, says, sizeof says);
        if (!ok) failures++;
        printf("%s  %-15s %s\n", ok ? "ok  " : "FAIL", g->name, says);
    }
    sim_destroy(s);
}

// The middle cell breaks: the larger part lives on in the same place, with its wires
static void test_split(void) {
    Sim *s = sim_create(1, 1);
    BodyPlan g = {.count = 6, .cells = {{0, 0, CELL_LEAF, 0}, {1, 0, CELL_MOUTH, 0}, {2, 0, CELL_SHELL, 0}, {3, 0, CELL_LEAF, 0},
                                        {4, 0, CELL_NEURON, 0}, {4, 1, CELL_THRUSTER, 1}}, .traits = {1, 1}};
    Wiring w = {.count = 3, .connected = 1u << 4 | 1u << 5, .wires = {{0, 4, WEIGHT_ONE / 2}, {3, 4, -WEIGHT_ONE / 2}, {4, 5, WEIGHT_ONE}}};
    Body b = body_make(&s->params, &s->rng, &g, &w, 300, 200, ENERGY(25), 0);
    b.spin = 1;
    creature_add(s, &(Creature){.body = b, .plan = g, .wiring = w, .prices = prices_now(&s->params)}, -1);
    s->cells[0].of[1].content = ENERGY(3);
    s->cells[0].of[2].damage = 5;
    float x0, y0, x1, y1;
    body_cell_position(&s->bodies[0], g.cells[5].x, g.cells[5].y, &x0, &y0);
    SimStats before = sim_stats(s);
    bool lives = lose_cells(s, 0, -1);
    SimStats after = sim_stats(s);
    const BodyPlan plan = sim_plan(s, 0), *p = &plan;
    const Wiring *r = &s->wirings[0];
    body_cell_position(&s->bodies[0], p->cells[2].x, p->cells[2].y, &x1, &y1);
    check(lives && p->count == 3 && p->cells[0].type == CELL_LEAF && p->cells[1].type == CELL_NEURON && p->cells[2].type == CELL_THRUSTER && s->food_count == 3, "the larger part survives, the rest is food", 640, 400);
    check(fabsf(x0 - x1) < 1e-3f && fabsf(y0 - y1) < 1e-3f, "surviving cells stay in place", 640, 400);
    check(r->count == 2 && r->wires[0].from == 0 && r->wires[0].to == 1 && r->wires[0].weight == -WEIGHT_ONE && r->wires[1].from == 1 && r->wires[1].to == 2, "their wires survive, with balanced weights", 640, 400);
    check(before.energy_living + before.energy_food + before.energy_water == after.energy_living + after.energy_food + after.energy_water && s->bodies[0].energy <= s->bodies[0].max_energy, "splitting keeps all energy", 640, 400);
    sim_destroy(s);
}

static bool near_time(double a, double b) { return fabs(a - b) < 0.1; }

static void test_lineages(void) {
    Sim *s = sim_create(5, 0);
    s->params.new_life = 1;  // many lineages begin and end
    sim_reset(s, 5, 640, 400, 1500);
    static uint32_t line_of[4000000];  // by id of the creature, 0 = not seen yet
    static int living[2 * MAX_CREATURES], from[2 * MAX_CREATURES];
    const Lineages *l = s->lineages;
    double longest = 0;
    bool counts = true, stays = true, founders = true, alike = true, ancestors = true;
    for (int step = 0; step < 6000; step++) {
        sim_step(s);
        if (step % 30) continue;
        memset(living, 0, sizeof living);
        for (int i = 0; i < s->creature_count; i++) {
            const Body *b = &s->bodies[i];
            const Lineage *line = &l->slots[s->lineage_of[i]];
            living[s->lineage_of[i]]++;
            if (line_of[b->id]) stays &= line_of[b->id] == line->id;
            line_of[b->id] = line->id;
            BodyPlan born;
            Wiring wiring;
            dna_read(&s->dna[i], &born, &wiring);
            alike &= body_difference(&born, &line->first) <= s->params.branch_at;
            stays &= line->id > 0 && b->generation <= line->generations && b->age <= lineage_duration(line, s->time) + 0.1;
        }
        int alive = 0;
        for (int k = 0; k < l->slot_count; k++) {
            counts &= living[k] == (l->slots[k].id ? l->slots[k].living : 0);
            alive += l->slots[k].id && l->slots[k].living;
            from[k] = 0;
        }
        for (int k = 0; k < l->slot_count; k++) {
            const Lineage *line = &l->slots[k];
            if (!line->id || !line->from) continue;
            const Lineage *older = &l->slots[line->from_slot];
            from[line->from_slot]++;
            ancestors &= older->id == line->from && older->start <= line->start && body_difference(&older->first, &line->first) > s->params.branch_at;
        }
        for (int k = 0; k < l->slot_count; k++)
            if (l->slots[k].id) ancestors &= from[k] == l->slots[k].branches && (l->slots[k].living || from[k]);
        counts &= alive == l->living;
        founders &= s->births + l->count - l->branches == s->next_id;  // everyone is either born or begins a lineage
    }
    check(counts, "every living creature is counted in its lineage", 640, 400);
    check(stays, "creatures stay in their lineage", 640, 400);
    check(founders, "children only begin branches", 640, 400);
    check(ancestors, "ancestors are kept as long as someone descends from them", 640, 400);
    check(alike && l->branches > 0, "whoever differs too much begins a branch", 640, 400);

    const Lineage *best[4];
    bool sorted = true;
    for (int order = 0; order < LINEAGE_ORDERS; order++) {
        int n = lineages_rank(l, order, s->time, best, 4);
        sorted &= n == 4;
        for (int i = 1; i < n; i++) {
            const Lineage *a = best[i - 1], *b = best[i];
            sorted &= order == LINEAGE_BY_LIVING ? a->living >= b->living : order == LINEAGE_BY_PEAK ? a->peak >= b->peak
                    : lineage_duration(a, s->time) >= lineage_duration(b, s->time);
        }
        if (order == LINEAGE_BY_DURATION) longest = lineage_duration(best[0], s->time);
    }
    check(sorted && near_time(longest, s->time), "lineages are ranked, the longest is as old as the world", 640, 400);
    sim_destroy(s);

    // One dies out, and is remembered
    s = sim_create(1, 1);
    sim_reset(s, 1, 64, 64, 0);
    s->params.new_life = 0;
    BodyPlan plan = {.count = 1, .cells = {{0, 0, CELL_LEAF, 0}}, .traits = {[TRAIT_DIVIDE_AT] = 1, [TRAIT_PACE] = 0.5f}};
    Wiring none = {0};
    Dna dna = dna_write(&plan, &none);
    s->params.light = 0;
    s->params.upkeep = 10;
    sim_place(s, &dna, 32, 32, ENERGY(3));
    int steps = 0;
    for (; s->creature_count && steps < 3000; steps++) sim_step(s);
    int n = lineages_rank(s->lineages, LINEAGE_BY_DURATION, s->time + 100, best, 4);
    bool gone = n == 1 && best[0]->living == 0 && best[0]->id == 1 && near_time(lineage_duration(best[0], s->time + 100), steps * SIM_DT);
    for (int i = 0; i < 100000; i++) sim_step(s);
    const Lineages *e = s->lineages;
    check(gone && e->living == 0 && e->sample_count <= LINEAGE_SAMPLES && (uint64_t)(e->sample_count - 1) * e->sample_steps < s->step &&
          (uint64_t)e->sample_count * e->sample_steps >= s->step, "an extinct lineage is remembered, the history covers all time", 64, 64);
    sim_destroy(s);
}

static void test_census(void) {
    Sim *s = sim_create(5, 1);
    sim_reset(s, 5, 640, 400, 1500);
    for (int i = 0; i < 300; i++) sim_step(s);
    static Census c;
    census_take(&c, s, (Filter){0});
    SimStats st = sim_stats(s);
    int sized = 0, cells = 0, wired = 0;
    for (int n = 1; n <= MAX_BODY_CELLS; n++) sized += c.by_size[n], cells += n * c.by_size[n];
    for (int n = 1; n <= CENSUS_WIRES; n++) wired += c.by_wires[n];
    bool ok = sized == st.creatures && cells == st.cells && wired == st.wired && c.kinds > 1 && c.common_count == CENSUS_BODIES;
    ok &= !memcmp(c.cells_by_type, st.cells_by_type, sizeof c.cells_by_type);

    // Count the bodies of single cells again: they are the same if the type and its setting are
    int single[CELL_TYPE_COUNT][16] = {0}, most = 0;
    for (int i = 0; i < s->creature_count; i++) {
        Cell cell = s->cells[i].of[0];
        int kind = 0;  // the direction of a thruster does not matter, that of an eye only if it is diagonal
        if (cell.type == CELL_NEURON) kind = cell.setting;
        if (cell.type == CELL_EYE) kind = 2 * eye_sees(cell.setting) + eye_faces(cell.setting) % 2;
        if (cell.type == CELL_MOUTH) kind = (cell.setting >= DIET_BOTH) + (cell.setting >= DIET_ONLY_PREY);
        if (s->bodies[i].cell_count == 1) single[cell.type][kind]++;
    }
    for (int i = 0; i < CELL_TYPE_COUNT * 16; i++)
        if (single[i / 16][i % 16] > most) most = single[i / 16][i % 16];
    int found = 0;
    for (int i = 0; i < c.common_count; i++)
        if (c.common[i].plan.count == 1 && c.common[i].count > found) found = c.common[i].count;
    check(ok && most > 0 && found == most, "statistics agree with a plain count", 640, 400);

    // Every bar must lead to as many creatures as it shows
    static Census part;
    bool same = true;
#define SAME(KIND, VALUE, TRAIT, COUNT) (census_take(&part, s, (Filter){KIND, VALUE, TRAIT}), same &= part.matching == (COUNT))
    for (int n = 1; n <= 8; n++) SAME(FILTER_SIZE, n, 0, c.by_size[n]);
    for (int n = 0; n <= CENSUS_WIRES; n++) SAME(FILTER_WIRES, n, 0, c.by_wires[n]);
    for (int t = 0; t < CELL_TYPE_COUNT; t++) SAME(FILTER_CELL, t, 0, c.owners_by_type[t]);
    for (int b = 0; b < CENSUS_BINS; b++) SAME(FILTER_TRAIT, b, TRAIT_PACE, c.by_trait[TRAIT_PACE][b]);
    check(same, "filters find what the bars show", 640, 400);
    sim_destroy(s);
}

// A saved world goes on after loading exactly as the original does
static void test_save(void) {
    Sim *a = sim_create(9, 0), *b = sim_create(3, 0);
    sim_set_world(a, WORLD_FLAT);
    sim_set_wrap(a, true);
    sim_reset(a, 9, 260, 160, 0);
    terrain_build(a, TERRAIN_MAP);
    int whirl = sim_add_whirl(a, 60, 40, 20, 5);
    a->params.streams[whirl].swing = 4;  // what swings, how far the day is and where a moving light is must go on alike
    sim_streams_changed(a);
    a->params.day = 30;
    a->params.lights[0].orbit = 20;
    a->params.lights[0].orbit_time = 7;
    a->params.heat_spot_count = 1;
    a->params.heat_spots[0] = (HeatSpot){100, 80, 30, 1};
    sim_spawn_random(a, 500);
    for (int i = 0; i < 100; i++) sim_step(a);
    size_t size = 0;
    void *data = sim_save(a, &size);
    bool loaded = data && sim_load(b, data, size);
    bool refused = !sim_load(b, data, size - 1);  // and a broken one is refused
    for (int i = 0; i < 200; i++) {
        sim_step(a);
        sim_step(b);
    }
    bool same = loaded && a->creature_count == b->creature_count && a->rng == b->rng && a->food_count == b->food_count &&
                !memcmp(a->water, b->water, sizeof(Energy) * a->water_w * a->water_h);
    for (int i = 0; same && i < a->creature_count; i++)
        same = a->bodies[i].x == b->bodies[i].x && a->bodies[i].y == b->bodies[i].y && a->bodies[i].energy == b->bodies[i].energy;
    for (int i = 0; same && i < a->food_count; i++) same = a->food[i].x == b->food[i].x && a->food[i].energy == b->food[i].energy;
    check(same && refused, "a loaded world goes on exactly as the saved one", 260, 160);
    printf("      %.1f MB saved for %d creatures\n", size / 1e6, a->creature_count);
    free(data);
    sim_destroy(a);
    sim_destroy(b);
}

// The history keeps the whole run in its samples, however long, and in order
static void test_history(void) {
    Sim *s = sim_create(6, 1);
    sim_reset(s, 6, 320, 200, 300);
    static History h;
    history_reset(&h);
    bool ordered = true;
    for (int k = 0; k < 3000; k++) {
        if (k % 100 == 0) sim_step(s);
        s->time = k;
        history_note(&h, s);
        for (int i = 1; i < h.count; i++) ordered &= h.samples[i].time > h.samples[i - 1].time;
    }
    SimStats st = sim_stats(s);
    const HistorySample *last = &h.samples[h.count - 1];
    bool whole = h.count <= HISTORY_SAMPLES && h.samples[0].time <= 4 && last->time >= 2990 && h.every == 4;
    bool same = last->value[H_CREATURES] == st.creatures && last->value[H_CELLS] == st.cells && last->value[H_WIRES] == st.wires;
    check(ordered && whole && same, "the history keeps the whole run", 320, 200);
    sim_destroy(s);
}

int main(void) {
    test_grounds();
    puts("Building blocks");
    test_history();
    test_dna();
    test_dna_write();
    test_signal_delay();
    test_split();
    test_census();
    test_broken_neurons();
    test_newcomers();
    test_lineages();
    // Narrow and sparse worlds matter: there, neighbouring rows are close together in memory
    puts("Whole worlds");
    test_world(64, 64, 600, TERRAIN_OPEN);
    test_world(68, 1200, 300, TERRAIN_OPEN);
    test_world(1000, 68, 300, TERRAIN_OPEN);
    test_world(300, 300, 600, TERRAIN_OPEN);
    test_world(640, 400, 300, TERRAIN_OPEN);
    puts("With stone");
    test_world(260, 160, 900, TERRAIN_MAP);
    test_world(1000, 68, 300, TERRAIN_MAP);
    test_world(260, 160, 900, TERRAIN_WILD);
    test_world(68, 1000, 300, TERRAIN_WILD);
    for (int t = TERRAIN_SEAS; t < TERRAIN_KIND_COUNT; t++) test_world(260, 160, 300, t);
    test_maps();
    puts("The top and the bottom meet");
    wrapping = true;
    test_world(64, 64, 600, TERRAIN_OPEN);
    test_world(1000, 68, 300, TERRAIN_OPEN);
    test_world(260, 160, 900, TERRAIN_MAP);
    test_world(260, 160, 900, TERRAIN_WILD);
    test_world(68, 1000, 300, TERRAIN_WILD);
    wrapping = false;
    test_save();
    puts(failures ? "FAILED" : "All passed");
    return failures != 0;
}
