// Runs the simulation without a window: life_headless [seconds] [seed] [creatures] [width] [height] [threads] [flat|map|wild|seas|river|oases|caves|whirls|maze]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jobs.h"
#include "sim.h"
#include "terrain.h"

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
    sim_reset(s, seed, width, height, 0);
    if (terrain) terrain_build(s, terrain);
    sim_spawn_random(s, count);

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
