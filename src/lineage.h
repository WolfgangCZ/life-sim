// Lineages: everyone who descends from the same first ancestor, which was there at the start or arose from
// the water. Only for looking at; the simulation never uses them. Kept up to date with every birth and death,
// so it costs nothing in between.
#ifndef LINEAGE_H
#define LINEAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "dna.h"

#define LINEAGE_RECORDS 8    // extinct lineages remembered for each order
#define LINEAGE_SAMPLES 240  // points in time in the history
#define LINEAGE_TOP 12       // largest lineages remembered for each of them
#define LINEAGE_STEPS 60     // shortest interval between two samples

typedef struct {
    uint32_t id;       // counted from 1, 0 = none
    int living, peak;  // members now, and the most at the same time
    int members;       // all there ever were
    int generations;   // of the youngest member, 0 = the first ancestor
    double start, end;  // when it began and, if nobody is left, died out
    BodyPlan first;    // body of the first ancestor
} Lineage;

typedef enum { LINEAGE_BY_LIVING, LINEAGE_BY_DURATION, LINEAGE_BY_PEAK, LINEAGE_ORDERS } LineageOrder;

typedef struct {
    int creatures;
    struct { uint32_t id; int living; } top[LINEAGE_TOP];
} LineageSample;

typedef struct {
    Lineage *slots;  // living ones, with gaps; creatures refer to them by index
    int *gaps;
    int slot_count, gap_count, capacity;
    uint32_t count;  // lineages so far
    Lineage extinct[LINEAGE_ORDERS][LINEAGE_RECORDS];  // the best of each order, unsorted

    LineageSample history[LINEAGE_SAMPLES];  // evenly spaced; half of them are dropped when it is full
    int sample_count, sample_steps;
} Lineages;

Lineages *lineages_create(int most_creatures);
void lineages_destroy(Lineages *l);
void lineages_reset(Lineages *l);

int lineage_begin(Lineages *l, const BodyPlan *first, double now);  // returns its slot
void lineage_birth(Lineages *l, int slot, int generation);
void lineage_death(Lineages *l, int slot, double now);
void lineages_sample(Lineages *l, uint64_t step, int creatures);  // call in every step

double lineage_duration(const Lineage *l, double now);
static inline int lineages_living(const Lineages *l) { return l->slot_count - l->gap_count; }
// The best ones first, extinct ones included unless ordered by living members. Returns how many.
int lineages_rank(const Lineages *l, LineageOrder order, double now, const Lineage **best, int most);

#endif
