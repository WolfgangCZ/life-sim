#include "lineage.h"

#include <stdlib.h>
#include <string.h>

Lineages *lineages_create(int most_creatures) {
    Lineages *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    // There are never more lineages alive than creatures. The other half is for ancestors.
    l->most_kept = most_creatures;
    l->capacity = 2 * most_creatures;
    l->slots = calloc(l->capacity, sizeof *l->slots);
    l->gaps = calloc(l->capacity, sizeof *l->gaps);
    if (!l->slots || !l->gaps) {
        lineages_destroy(l);
        return NULL;
    }
    lineages_reset(l);
    return l;
}

void lineages_destroy(Lineages *l) {
    if (!l) return;
    free(l->slots);
    free(l->gaps);
    free(l);
}

void lineages_reset(Lineages *l) {
    l->slot_count = l->gap_count = l->sample_count = l->living = 0;
    l->sample_steps = LINEAGE_STEPS;
    l->count = l->branches = 0;
    memset(l->extinct, 0, sizeof l->extinct);
}

int lineage_begin(Lineages *l, const BodyPlan *first, const Dna *dna, double now) {
    int slot = l->gap_count > 0 ? l->gaps[--l->gap_count] : l->slot_count++;
    l->slots[slot] = (Lineage){.id = ++l->count, .living = 1, .peak = 1, .members = 1, .start = now, .first = *first, .dna = *dna};
    l->living++;
    return slot;
}

int lineage_birth(Lineages *l, int parent_slot, const BodyPlan *child, const Dna *dna, int generation, float branch_at, double now) {
    Lineage *line = &l->slots[parent_slot];
    if (l->slot_count - l->gap_count < l->most_kept && body_difference(child, &line->first) > branch_at) {
        int slot = lineage_begin(l, child, dna, now);
        l->slots[slot].from = line->id;
        l->slots[slot].from_slot = parent_slot;
        l->slots[slot].first_generation = l->slots[slot].generations = generation;
        line->branches++;
        l->branches++;
        return slot;
    }
    line->members++;
    if (++line->living > line->peak) line->peak = line->living;
    if (generation > line->generations) line->generations = generation;
    return parent_slot;
}

double lineage_duration(const Lineage *l, double now) { return (l->living ? now : l->end) - l->start; }

// Whether a comes before b
static bool better(const Lineage *a, const Lineage *b, LineageOrder order, double now) {
    double lasted_a = lineage_duration(a, now), lasted_b = lineage_duration(b, now);
    if (order == LINEAGE_BY_LIVING && a->living != b->living) return a->living > b->living;
    if (order == LINEAGE_BY_DURATION && lasted_a != lasted_b) return lasted_a > lasted_b;
    if (a->peak != b->peak) return a->peak > b->peak;
    if (lasted_a != lasted_b) return lasted_a > lasted_b;
    return a->id < b->id;
}

void lineage_death(Lineages *l, int slot, double now) {
    Lineage *line = &l->slots[slot];
    if (--line->living > 0) return;
    line->end = now;
    l->living--;
    for (int order = LINEAGE_BY_DURATION; order < LINEAGE_ORDERS; order++) {
        Lineage *worst = &l->extinct[order][0];
        for (int i = 1; i < LINEAGE_RECORDS && worst->id; i++) {
            Lineage *other = &l->extinct[order][i];
            if (!other->id || better(worst, other, order, now)) worst = other;
        }
        if (!worst->id || better(line, worst, order, now)) *worst = *line;
    }
    // Forget it, unless someone descends from it. Then the same for the one it came from.
    while (line->living == 0 && line->branches == 0) {
        bool branched = line->from != 0;
        line->id = 0;
        l->gaps[l->gap_count++] = slot;
        if (!branched) return;
        slot = line->from_slot;
        line = &l->slots[slot];
        line->branches--;
    }
}

int lineage_history(const Lineages *l, int slot, const Lineage **chain, int most) {
    int count = 1;
    for (const Lineage *line = &l->slots[slot]; line->from; line = &l->slots[line->from_slot]) count++;
    if (count > most) count = most;
    for (int i = count - 1; i >= 0; i--, slot = l->slots[slot].from_slot) chain[i] = &l->slots[slot];
    return count;
}

static int insert(const Lineage **best, int count, int most, const Lineage *line, LineageOrder order, double now) {
    int at = count;
    while (at > 0 && better(line, best[at - 1], order, now)) at--;
    if (at >= most) return count;
    if (count < most) count++;
    for (int i = count - 1; i > at; i--) best[i] = best[i - 1];
    best[at] = line;
    return count;
}

int lineages_rank(const Lineages *l, LineageOrder order, double now, const Lineage **best, int most) {
    int count = 0;
    for (int i = 0; i < l->slot_count; i++)
        if (l->slots[i].id && l->slots[i].living) count = insert(best, count, most, &l->slots[i], order, now);
    if (order != LINEAGE_BY_LIVING)
        for (int i = 0; i < LINEAGE_RECORDS; i++)
            if (l->extinct[order][i].id) count = insert(best, count, most, &l->extinct[order][i], order, now);
    return count;
}

void lineages_sample(Lineages *l, uint64_t step, int creatures) {
    if (step % l->sample_steps != 0) return;
    if (l->sample_count == LINEAGE_SAMPLES) {
        for (int i = 0; i < LINEAGE_SAMPLES / 2; i++) l->history[i] = l->history[2 * i];
        l->sample_count = LINEAGE_SAMPLES / 2;
        l->sample_steps *= 2;
        // LINEAGE_SAMPLES is even, so this step is also a multiple of the new interval
    }
    LineageSample *sample = &l->history[l->sample_count++];
    *sample = (LineageSample){.creatures = creatures};
    const Lineage *best[LINEAGE_TOP];
    int count = lineages_rank(l, LINEAGE_BY_LIVING, 0, best, LINEAGE_TOP);
    for (int i = 0; i < count; i++) {
        sample->top[i].id = best[i]->id;
        sample->top[i].living = best[i]->living;
    }
}
