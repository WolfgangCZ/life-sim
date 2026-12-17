// Runs the simulation without a window: life_headless [seconds] [seed] [creatures] [width] [height] [threads] [flat|map|wild|seas|river|oases|caves|whirls|maze] [wrap]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jobs.h"
#include "sim.h"
#include "terrain.h"

// One number for the whole state of the world. Two programs that print the same one after the same run work out
// the same world, so a change that is only meant to be faster can be checked with it. It goes through the values one
// by one, so it does not depend on how they are stored.
static uint64_t sum;
static void add_bytes(const void *data, size_t size) {
    const unsigned char *bytes = data;
    for (size_t i = 0; i < size; i++) sum = (sum ^ bytes[i]) * 0x100000001B3ull;
}
#define ADD(value) add_bytes(&(value), sizeof(value))

static uint64_t checksum(const Sim *s) {
    sum = 0xCBF29CE484222325ull;
    ADD(s->creature_count), ADD(s->step), ADD(s->rng), ADD(s->next_id);
    ADD(s->births), ADD(s->deaths), ADD(s->cells_lost), ADD(s->arisen), ADD(s->starved), ADD(s->aged), ADD(s->killed);
    for (int i = 0; i < s->creature_count; i++) {
        const Body *b = &s->bodies[i];
        const Cell *cells = s->cells[i].of;
        const Wiring *wiring = &s->wirings[i];
        float radius = sim_radius(s, i);
        int cell_count = b->cell_count, missing = b->missing;
        ADD(b->x), ADD(b->y), ADD(b->angle), ADD(b->co), ADD(b->si), ADD(b->vx), ADD(b->vy), ADD(b->spin);
        ADD(b->inv_mass), ADD(b->inv_inertia), ADD(b->com_x), ADD(b->com_y), ADD(radius);
        ADD(b->energy), ADD(b->max_energy), ADD(b->divide_at), ADD(b->conceived), ADD(b->push), ADD(b->upkeep), ADD(b->effort);
        ADD(b->age), ADD(b->pace), ADD(b->dna_damage), ADD(cell_count), ADD(missing), ADD(b->generation), ADD(b->id);
        ADD(b->parting_from), ADD(b->wired);
        ADD(cell_count), ADD(s->traits[i].of);
        for (int k = 0; k < cell_count; k++) {
            ADD(cells[k].x), ADD(cells[k].y), ADD(cells[k].type), ADD(cells[k].setting);
            ADD(cells[k].damage), ADD(cells[k].content);
            ADD(s->signals[i].of[k]), ADD(s->signals[i].nearness[k]), ADD(s->signals[i].angle[k]);
        }
        ADD(wiring->count), ADD(wiring->connected), ADD(wiring->turned), ADD(wiring->read);
        for (int w = 0; w < wiring->count; w++) {
            const Wire *wire = &wiring->wires[w];
            ADD(wire->from), ADD(wire->to), ADD(wire->weight), ADD(wire->output), ADD(wire->input);
        }
        ADD(s->dna[i].length), ADD(s->dna[i].words), ADD(s->dna[i].traits), ADD(s->prices[i].of), ADD(s->lineage_of[i]);
    }
    int food = 0;
    for (int i = 0; i < s->food_count; i++) {
        const Food *f = &s->food[i];
        if (f->energy == 0) continue;  // eaten, and only waiting to be cleaned up
        ADD(f->x), ADD(f->y), ADD(f->vx), ADD(f->vy), ADD(f->energy), ADD(f->sink);
        food++;
    }
    ADD(food);
    add_bytes(s->water, sizeof s->water[0] * s->water_w * s->water_h);
    return sum;
}

int main(int argc, char **argv) {
    int seconds = argc > 1 ? atoi(argv[1]) : 1200;
    uint64_t seed = argc > 2 ? strtoull(argv[2], NULL, 10) : 1;
    int count = argc > 3 ? atoi(argv[3]) : 1500;

    int width = argc > 4 ? atoi(argv[4]) : 640;
    int height = argc > 5 ? atoi(argv[5]) : 400;
    int threads = argc > 6 ? atoi(argv[6]) : 0;

    Sim *s = sim_create(seed, threads);
    if (!s) return 1;
    int terrain = TERRAIN_OPEN;
    for (int i = 1; i < TERRAIN_KIND_COUNT && argc > 7; i++) {
        const char *name = TERRAINS[i].name;
        if (argv[7][0] == name[0] + 'a' - 'A' && strcmp(argv[7] + 1, name + 1) == 0) terrain = i;
    }
    if (argc > 7) sim_set_world(s, WORLD_FLAT);
    if (argc > 8 && strcmp(argv[8], "wrap") == 0) sim_set_wrap(s, true);  // the top and the bottom meet
    sim_reset(s, seed, width, height, 0);
    if (terrain) terrain_build(s, terrain);
    sim_spawn_random(s, count);
    s->timed = true;

    int report = seconds > 12 ? seconds / 12 : 1;
    double last = wall_seconds();
    printf("%d threads\n", sim_threads(s));
    printf("  time creat  cells   food  size  gen |  leaf mouth mixed  none movers  wired | living  food  water   total | ms/step\n");
    for (int t = 0; t <= seconds; t++) {
        if (t % report == 0) {
            double now = wall_seconds();
            double ms = t ? (now - last) * 1000.0 / (30.0 * report) : 0;
            SimStats st = sim_stats(s);
            double total = st.energy_living + st.energy_food + st.energy_water;
            printf("%6d %5d %6d %6d %5.2f %4d | %5d %5d %5d %5d %6d %6d | %5.1f%% %4.1f%% %5.1f%% %7.0f | %.3f\n", t, st.creatures, st.cells, st.food,
                   st.avg_cells, st.max_generation, st.leaf_only, st.mouth_only, st.mixed, st.neither, st.movers, st.wired,
                   100 * st.energy_living / total, 100 * st.energy_food / total, 100 * st.energy_water / total, total, ms);
            last = now;
        }
        for (int i = 0; i < 30; i++) sim_step(s);
    }
    printf("births %ld, deaths %ld, cells lost %ld\n", s->births, s->deaths, s->cells_lost);
    printf("checksum %016llx\n", (unsigned long long)checksum(s));

    double all = 0;
    for (int part = 0; part < STEP_PART_COUNT; part++) all += s->part_seconds[part];
    printf("Where the steps went, in ms per step:\n");
    for (int part = 0; part < STEP_PART_COUNT; part++)
        printf("  %7.4f %5.1f%%  %s\n", 1000 * s->part_seconds[part] / (double)s->step, 100 * s->part_seconds[part] / all, STEP_PART_NAMES[part]);
    printf("  %7.4f         all\n", 1000 * all / (double)s->step);

    static const char *const TITLES[LINEAGE_ORDERS] = {"Largest lineages now", "Longest", "Largest ever"};
    printf("%u lineages so far, %d alive\n", s->lineages->count, s->lineages->living);
    for (int order = 0; order < LINEAGE_ORDERS; order++) {
        const Lineage *best[3];
        int n = lineages_rank(s->lineages, order, s->time, best, 3);
        printf("%s:", TITLES[order]);
        for (int i = 0; i < n; i++)
            printf("  #%u: %d alive, %d at most, lasted %.0f s, %d generations;", best[i]->id, best[i]->living, best[i]->peak,
                   lineage_duration(best[i], s->time), best[i]->generations);
        printf("\n");
    }
    sim_destroy(s);
    return 0;
}
