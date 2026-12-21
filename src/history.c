#include "history.h"

#include <string.h>

const char *const HISTORY_LABELS[H_COUNT] = {
#define X(name, label, group) label,
    HISTORY_SERIES(X)
#undef X
};

const int HISTORY_GROUP[H_COUNT] = {
#define X(name, label, group) group,
    HISTORY_SERIES(X)
#undef X
};

void history_reset(History *h) {
    memset(h, 0, sizeof *h);
    h->every = HISTORY_FIRST_EVERY;
}

// Each two samples become one, so that there is room for as many again, taken half as often
static void halve(History *h) {
    int kept = 0;
    for (int i = 0; i + 1 < h->count; i += 2, kept++) {
        HistorySample *a = &h->samples[i], *b = &h->samples[i + 1], *to = &h->samples[kept];
        HistorySample merged = *b;  // the later time; counts as they were then
        for (int k = H_BORN; k <= H_KILLED; k++) merged.value[k] = 0.5f * (a->value[k] + b->value[k]);  // rates: the average
        *to = merged;
    }
    if (h->count % 2) h->samples[kept++] = h->samples[h->count - 1];
    h->count = kept;
    h->every *= 2;
}

void history_note(History *h, const Sim *s) {
    if (s->time < h->next) return;
    if (h->count == HISTORY_SAMPLES) halve(h);
    h->next = s->time + h->every;
    SimStats st = sim_stats(s);
    HistorySample *sample = &h->samples[h->count++];
    float *v = sample->value;
    sample->time = s->time;
    v[H_CREATURES] = (float)st.creatures;
    v[H_CELLS] = (float)st.cells;
    v[H_FOOD] = (float)st.food;
    v[H_WIRES] = (float)st.wires;
    v[H_WIRED] = (float)st.wired;
    v[H_MOVERS] = (float)st.movers;
    v[H_AVG_CELLS] = st.avg_cells;
    v[H_GENERATION] = (float)st.max_generation;
    v[H_LINEAGES] = (float)s->lineages->living;
    for (int k = 0; k < 5; k++) v[H_SIZE_1 + k] = (float)st.by_size[k];
    _Static_assert(H_BLADDER == H_LEAF + CELL_BLADDER && H_CHILD_SHARE == H_DIVIDE_AT + TRAIT_CHILD_SHARE && H_COUNT == H_DIVIDE_AT + TRAIT_COUNT, "one series for each type and trait, in their order");
    for (int t = 0; t < CELL_TYPE_COUNT; t++) v[H_LEAF + t] = (float)st.cells_by_type[t];
    v[H_LIGHT_ONLY] = (float)st.leaf_only;
    v[H_FOOD_ONLY] = (float)st.mouth_only;
    v[H_BOTH] = (float)st.mixed;
    v[H_NEITHER] = (float)st.neither;
    v[H_LIVING] = (float)st.energy_living;
    v[H_IN_FOOD] = (float)st.energy_food;
    v[H_IN_WATER] = (float)st.energy_water;
    long events[5] = {s->births, s->arisen, s->starved, s->aged, s->killed};
    double minutes = (s->time - h->last_time) / 60;
    for (int k = 0; k < 5; k++) {
        v[H_BORN + k] = h->count > 1 && minutes > 0 ? (float)((double)(events[k] - h->last_events[k]) / minutes) : 0;
        h->last_events[k] = events[k];
    }
    h->last_time = s->time;
    for (int t = 0; t < TRAIT_COUNT; t++) v[H_DIVIDE_AT + t] = st.avg_traits[t];
}
