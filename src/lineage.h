// Lineages: everyone who descends from the same first ancestor. That one was there at the start, arose from the water,
// or was a child that had become too different from the first ancestor of its parent: then it begins a branch. Only for looking at; the simulation never uses them. Kept up to date with every birth and death,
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
    uint32_t from;     // the lineage it branched off, 0 = none
    int from_slot;     // where that one is kept
    int branches;      // how many lineages that branched off it are kept
    int living, peak;  // members now, and the most at the same time
    int members;       // all there ever were
    int first_generation, generations;  // of the first and the youngest member, counted from the first creature of all
    double start, end;  // when it began and, if nobody is left, died out
    BodyPlan first;    // body of the first ancestor, and its DNA
    Dna dna;
} Lineage;

typedef enum { LINEAGE_BY_LIVING, LINEAGE_BY_DURATION, LINEAGE_BY_PEAK, LINEAGE_ORDERS } LineageOrder;

typedef struct {
    int creatures;
    struct { uint32_t id; int living; } top[LINEAGE_TOP];
} LineageSample;

typedef struct {
    // Living ones, and extinct ones as long as a lineage that descends from them lives. With gaps; creatures refer to
    // them by index.
    Lineage *slots;
    int *gaps;
    int slot_count, gap_count, capacity, living;
    int most_kept;  // beyond that, no more branches begin
    uint32_t count, branches;  // lineages so far, and how many of them branched off another
    Lineage extinct[LINEAGE_ORDERS][LINEAGE_RECORDS];  // the best of each order, unsorted

    LineageSample history[LINEAGE_SAMPLES];  // evenly spaced; half of them are dropped when it is full
    int sample_count, sample_steps;
} Lineages;

Lineages *lineages_create(int most_creatures);
void lineages_destroy(Lineages *l);
void lineages_reset(Lineages *l);

int lineage_begin(Lineages *l, const BodyPlan *first, const Dna *dna, double now);  // returns its slot
// Returns the slot of the child, which begins a branch if more than this share of its body differs from the first one
int lineage_birth(Lineages *l, int parent_slot, const BodyPlan *child, const Dna *dna, int generation, float branch_at, double now);
// The lineages it descends from, oldest first, and itself at the end. If there are more than fit, the oldest are left out.
int lineage_history(const Lineages *l, int slot, const Lineage **chain, int most);
void lineage_death(Lineages *l, int slot, double now);
void lineages_sample(Lineages *l, uint64_t step, int creatures);  // call in every step

double lineage_duration(const Lineage *l, double now);
// The best ones first, extinct ones included unless ordered by living members. Returns how many.
int lineages_rank(const Lineages *l, LineageOrder order, double now, const Lineage **best, int most);

#endif
