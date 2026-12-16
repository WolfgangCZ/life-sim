// Checks the parts that are easy to break while making them faster:
// collisions, the energy budget, and independence from the number of threads.
#include <stdio.h>

#include "../src/sim.c"  // gives access to the internal functions

static int failures;

static void check(bool ok, const char *what, int width, int height) {
    if (!ok) failures++;
    printf("%s  %4d x %-4d  %s\n", ok ? "ok  " : "FAIL", width, height, what);
}

// Force on creature i from testing every cell in the world, without the grid
static Body touch_everything(const Sim *s, int i) {
    Body a = s->bodies[i];
    a.fx = a.fy = a.torque = 0;
    for (int k = a.first_cell; k < a.first_cell + a.cell_count; k++)
        for (int j = 0; j < s->cell_count; j++) {
            if (s->cell_owner[j] == i) continue;
            float dx = wrap_delta(s->cell_x[j] - s->cell_x[k], s->width);
            float dy = wrap_delta(s->cell_y[j] - s->cell_y[k], s->height);
            float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f && d2 >= 1e-8f)
                contact(s, &a, &s->bodies[s->cell_owner[j]], s->cell_x[k], s->cell_y[k], dx, dy, d2);
        }
    return a;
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
    double expected = (double)GROUND_START * s->ground_w * s->ground_h;
    check(st.energy_living + st.energy_food + st.energy_ground == expected, "energy total unchanged", width, height);

    index_cells(s);
    float worst = 0;
    double net_x = 0, net_y = 0;
    for (int i = 0; i < s->creature_count; i++) {
        Body *b = &s->bodies[i];
        b->fx = b->fy = b->torque = 0;
        for (int k = b->first_cell; k < b->first_cell + b->cell_count; k++)
            touch_neighbours(s, i, s->cell_x[k], s->cell_y[k]);
        Body expected_body = touch_everything(s, i);
        worst = fmaxf(worst, fabsf(b->fx - expected_body.fx));
        worst = fmaxf(worst, fabsf(b->fy - expected_body.fy));
        worst = fmaxf(worst, fabsf(b->torque - expected_body.torque));
        net_x += b->fx;
        net_y += b->fy;
    }
    check(worst < 0.01f, "grid collisions match testing every pair", width, height);
    check(fabs(net_x) < 0.01 && fabs(net_y) < 0.01, "contact forces cancel out", width, height);
    sim_destroy(s);
    sim_destroy(single);
}

int main(void) {
    // Narrow and sparse worlds matter: there, neighbouring rows are close together in memory
    test_world(64, 64, 3000);
    test_world(68, 1200, 600);
    test_world(1000, 68, 1500);
    test_world(300, 300, 3000);
    test_world(640, 400, 600);
    puts(failures ? "FAILED" : "All passed");
    return failures != 0;
}
